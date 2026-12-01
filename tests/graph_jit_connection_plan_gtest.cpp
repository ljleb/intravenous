#include <intravenous/dsl.h>
#include <intravenous/graph_jit/background_storage_plan.h>
#include <intravenous/graph_jit/bundle_migration.h>
#include <intravenous/graph_jit/connection_plan.h>
#include <intravenous/graph_jit/coverage_manual_control.h>
#include <intravenous/graph_jit/lowering.h>
#include <intravenous/graph_jit/lowering/event_port_plan.h>
#include <intravenous/graph_jit/lowering/graph_analysis.h>
#include <intravenous/graph_jit/module_input_resolution.h>
#include <intravenous/graph_jit/sample_storage_plan.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace {

void mark_sample_wires_as_project(iv::ConfiguredGraph& graph, iv::NodeBundleHandle bundle)
{
    auto const configured = graph.connections.configured_sample_connections();
    std::vector samples(configured.begin(), configured.end());
    for (auto& wire : samples) {
        if (!std::ranges::contains(wire.target_channels, bundle, &iv::SampleInputChannelId::bundle)) continue;
        wire.source_owned = false;
        wire.target_symbolic_node.reset();
    }
    graph.connections = iv::GraphBuilderConnections::from_configured_connections(
        samples, graph.connections.configured_event_connections());
}

iv::ConfiguredGraph graph_with_ordered_memberships(
    std::initializer_list<std::initializer_list<std::string_view>> bundles)
{
    iv::ConfiguredGraph graph;
    graph.identity = iv::GraphBuilderIdentity("memberships");
    for (auto const& memberships : bundles) {
        auto const bundle = graph.node_bundles.append_concrete({});
        for (auto const symbol : memberships) {
            auto const record = graph.symbolic_nodes.create(symbol, graph.node_bundles.bundle(bundle).type_identity());
            graph.symbolic_nodes.attach_bundle_member(graph.node_bundles, record, bundle, nullptr);
        }
    }
    return graph;
}

TEST(GraphJitBundleMigration, OldPrimaryMembershipWinsAcrossRegrouping)
{
    auto const before = graph_with_ordered_memberships({{"vocal", "fx1"}, {"drums", "fx2"}});
    auto const after = graph_with_ordered_memberships({{"fx1", "drums"}, {"fx2", "vocal"}});
    auto const prior = iv::graph_jit::assign_bundle_migration_identities(before, {1, 2});
    auto const next = iv::graph_jit::assign_bundle_migration_identities(after, {2, 2}, &before, &prior);
    ASSERT_EQ(next.size(), 2u);
    EXPECT_EQ(next[0], prior[1]);
    EXPECT_EQ(next[1], prior[0]);
}

TEST(GraphJitBundleMigration, NewMembershipPriorityArbitratesCompetingOldBundles)
{
    auto const before = graph_with_ordered_memberships({{"b"}, {"a", "fallback"}});
    auto const after = graph_with_ordered_memberships({{"b", "a"}, {"fallback"}});
    auto const prior = iv::graph_jit::assign_bundle_migration_identities(before, {1, 2});
    auto const next = iv::graph_jit::assign_bundle_migration_identities(after, {2, 2}, &before, &prior);
    EXPECT_EQ(next[0], prior[0]);
    EXPECT_EQ(next[1], prior[1]);
}

TEST(GraphJitBundleMigration, ANewBundleRanksTheCounterpartByItsOwnEarliestSharedMembership)
{
    auto const before = graph_with_ordered_memberships({{"a", "shared", "fallback"}, {"b"}});
    auto const after = graph_with_ordered_memberships({{"shared", "b", "a"}, {"fallback"}});
    auto const prior = iv::graph_jit::assign_bundle_migration_identities(before, {1, 2});
    auto const next = iv::graph_jit::assign_bundle_migration_identities(after, {2, 2}, &before, &prior);
    EXPECT_EQ(next[0], prior[0]);
    ASSERT_TRUE(next[1]);
    EXPECT_NE(next[1], prior[0]);
    EXPECT_NE(next[1], prior[1]);
}

TEST(GraphJitBundleMigration, AReusedMembershipDoesNotDuplicateAnInheritedIdentity)
{
    auto const first = graph_with_ordered_memberships({{"primary", "alias"}});
    auto const second = graph_with_ordered_memberships({{"alias"}});
    auto const third = graph_with_ordered_memberships({{"primary"}, {"alias"}});
    auto const initial = iv::graph_jit::assign_bundle_migration_identities(first, {1, 1});
    auto const inherited = iv::graph_jit::assign_bundle_migration_identities(second, {2, 1}, &first, &initial);
    auto const next = iv::graph_jit::assign_bundle_migration_identities(third, {3, 2}, &second, &inherited);
    EXPECT_EQ(inherited[0], initial[0]);
    EXPECT_EQ(next[1], inherited[0]);
    ASSERT_TRUE(next[0]);
    EXPECT_NE(next[0], next[1]);
}

TEST(GraphJitBundleMigration, ReusedInvocationsKeepImplicitBundlesWhenTheirRootHandlesMove)
{
    auto before = graph_with_ordered_memberships({{}, {"voice"}, {}, {}});
    before.project_invocations = {{{.instance_id = "saw"}, {0, 2, 1, 1}}, {{.instance_id = "curve"}, {2, 2, 1, 2}}};
    auto after = graph_with_ordered_memberships({{}, {}, {}, {"voice"}, {}, {}});
    after.project_invocations = {
        {{.instance_id = "curve"}, {0, 2, 2, 3}},
        {{.instance_id = "saw"}, {2, 2, 1, 1}},
        {{.instance_id = "otherSaw"}, {4, 2, 2, 1}},
    };
    auto const prior = iv::graph_jit::assign_bundle_migration_identities(before, {1, 4});
    auto const next = iv::graph_jit::assign_bundle_migration_identities(after, {2, 6}, &before, &prior);
    ASSERT_TRUE(prior[0]);
    ASSERT_TRUE(prior[1]);
    EXPECT_EQ(next[2], prior[0]);
    EXPECT_EQ(next[3], prior[1]);
    EXPECT_NE(next[0], prior[2]);
    EXPECT_NE(next[1], prior[3]);
    EXPECT_NE(next[4], next[2]);
    EXPECT_NE(next[5], next[3]);
}

TEST(GraphJitBundleMigration, ReusedSiblingKeepsItsImplicitBundlesWhenTheParentIsRebuilt)
{
    iv::NodeAddress const parent{.instance_id = "rack"};
    iv::NodeAddress const sibling{.instance_id = "rack", .path = {
        iv::ProjectSymbolicNodeSelector{.source_identity = "sibling"},
        iv::ProjectSymbolicMemberSelector{.index = 0},
    }};
    auto before = graph_with_ordered_memberships({{}, {}, {}, {}});
    before.project_invocations = {{parent, {0, 4, 1, 1}}, {sibling, {2, 2, 1, 2}}};
    auto after = graph_with_ordered_memberships({{}, {}, {}, {}, {}});
    after.project_invocations = {{parent, {0, 5, 2, 3}}, {sibling, {3, 2, 1, 2}}};

    auto const prior = iv::graph_jit::assign_bundle_migration_identities(before, {1, 4});
    auto const next = iv::graph_jit::assign_bundle_migration_identities(after, {2, 5}, &before, &prior);
    ASSERT_TRUE(prior[2] && prior[3]);
    EXPECT_NE(next[0], prior[0]);
    EXPECT_EQ(next[3], prior[2]);
    EXPECT_EQ(next[4], prior[3]);
}

std::vector<std::byte> sample_value_bytes(iv::Sample value)
{
    std::vector<std::byte> result(sizeof(value));
    std::memcpy(result.data(), &value, sizeof(value));
    return result;
}

struct TimedSamplePass {
    static constexpr auto inputs()
    {
        return std::array{
            iv::input<iv::Sample>({"in", "In"}, iv::InputAccess::sequential),
        };
    }

    static constexpr auto outputs()
    {
        return std::array{
            iv::output<iv::Sample>({"out", "Out"}, iv::OutputProduction::sequential),
        };
    }

    void constrain_ports(iv::ConstrainPortsContext<TimedSamplePass>& ctx) const
    {
        ctx.input<"in">().history() = 5;
        ctx.output<"out">().history() = 3;
        ctx.output<"out">().latency() = 2;
    }

    void tick_block(iv::TickBlockContext<TimedSamplePass> const&) const {}
};

template<bool InsertEarlierPorts>
struct TimedStereoStateNodeWithPorts {
    static constexpr auto inputs()
    {
        auto const ports = std::tuple{
            iv::input<iv::Sample>({"in", "In"}, iv::InputAccess::sequential,
                {
                    .channel_layout = iv::ChannelLayout{
                        .channel_type = iv::ChannelTypeId::stereo,
                        .sample_layout = iv::SampleStreamLayout::planar,
                    },
                }),
            iv::event_input({"events_in", "Events in"}, iv::EventTypeId::trigger, iv::InputAccess::sequential),
        };
        if constexpr (InsertEarlierPorts) {
            return std::tuple_cat(std::tuple{
                iv::input<iv::Sample>({"sidechain", "Sidechain"}, iv::InputAccess::sequential),
                iv::event_input({"other_events_in", "Other events in"}, iv::EventTypeId::trigger, iv::InputAccess::sequential),
            }, ports);
        } else return ports;
    }

    static constexpr auto outputs()
    {
        auto const ports = std::tuple{
            iv::output<iv::Sample>({"out", "Out"}, iv::OutputProduction::sequential,
                {
                    .channel_layout = iv::ChannelLayout{
                        .channel_type = iv::ChannelTypeId::stereo,
                        .sample_layout = iv::SampleStreamLayout::planar,
                    },
                }),
            iv::event_output({"events_out", "Events out"}, iv::EventTypeId::trigger, iv::OutputProduction::sequential),
        };
        if constexpr (InsertEarlierPorts) {
            return std::tuple_cat(std::tuple{
                iv::output<iv::Sample>({"aux", "Aux"}, iv::OutputProduction::sequential),
                iv::event_output({"other_events_out", "Other events out"}, iv::EventTypeId::trigger, iv::OutputProduction::sequential),
            }, ports);
        } else return ports;
    }

    void constrain_ports(
        iv::ConstrainPortsContext<TimedStereoStateNodeWithPorts>& ctx) const
    {
        ctx.template input<"in">().history() = 5;
        ctx.template input<"events_in">().history() = 7;
        ctx.template output<"out">().history() = 3;
        ctx.template output<"out">().latency() = 2;
        ctx.template output<"events_out">().history() = 11;
        ctx.template output<"events_out">().latency() = 13;
    }

    void tick_block(iv::TickBlockContext<TimedStereoStateNodeWithPorts> const&) const {}
};

using TimedStereoStateNode = TimedStereoStateNodeWithPorts<false>;

struct PlainSamplePass {
    static constexpr auto inputs()
    {
        return std::array{iv::input<iv::Sample>({"in", "In"}, iv::InputAccess::sequential)};
    }

    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>({"out", "Out"}, iv::OutputProduction::sequential)};
    }

    void tick_block(iv::TickBlockContext<PlainSamplePass> const&) const {}
};

struct PersistedSccPass {
    static constexpr auto inputs()
    {
        return std::array{iv::input<iv::Sample>({"in", "In"}, iv::InputAccess::sequential)};
    }

    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>(
            {"out", "Out"}, iv::OutputProduction::sequential,
            iv::OutputRealization::buffered)};
    }

    void tick_block(iv::TickBlockContext<PersistedSccPass> const&) const {}
};

struct NeutralSamplePass {
    static constexpr auto inputs()
    {
        return std::array{iv::input<iv::Sample>(
            {"in", "In"}, iv::InputAccess::sequential, {.neutral_value = 0.375f})};
    }

    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>({"out", "Out"}, iv::OutputProduction::sequential)};
    }

    void tick_block(iv::TickBlockContext<NeutralSamplePass> const&) const {}
};

struct PlainEventPass {
    static constexpr auto inputs()
    {
        return std::array{
            iv::event_input({"in", "In"}, iv::EventTypeId::trigger, iv::InputAccess::sequential),
        };
    }

    static constexpr auto outputs()
    {
        return std::array{iv::event_output({"out", "Out"}, iv::EventTypeId::trigger, iv::OutputProduction::sequential, {.max_events_per_index = 0.25})};
    }

    void tick_block(iv::TickBlockContext<PlainEventPass> const&) const {}
};

struct StatefulSamplePass {
    struct State { iv::Sample previous{}; };

    static constexpr auto inputs() { return PlainSamplePass::inputs(); }
    static constexpr auto outputs() { return PlainSamplePass::outputs(); }

    void tick_block(iv::TickBlockContext<StatefulSamplePass> const& ctx) const
    {
        auto& state = ctx.state();
        auto output = ctx.output<"out">();
        for (auto sample : ctx.input<"in">().block())
            output.push(std::exchange(state.previous, sample));
    }
};

struct LiveSamplePass {
    static constexpr bool is_live = true;
    static constexpr auto inputs() { return PlainSamplePass::inputs(); }
    static constexpr auto outputs() { return PlainSamplePass::outputs(); }
    void tick_block(iv::TickBlockContext<LiveSamplePass> const&) const {}
};

struct LiveEventPass {
    static constexpr bool is_live = true;
    static constexpr auto inputs() { return PlainEventPass::inputs(); }
    static constexpr auto outputs() { return PlainEventPass::outputs(); }
    void tick_block(iv::TickBlockContext<LiveEventPass> const&) const {}
};

struct LiveBufferedSamplePass {
    static constexpr bool is_live = true;
    static constexpr auto inputs() { return PersistedSccPass::inputs(); }
    static constexpr auto outputs() { return PersistedSccPass::outputs(); }
    void tick_block(iv::TickBlockContext<LiveBufferedSamplePass> const&) const {}
};

struct TickRecordingReader {
    static constexpr auto inputs()
    {
        return std::array{iv::input<iv::Sample>(
            {"in", "In"}, iv::InputAccess::coverage, iv::InputContentAccess::complete_buffer)};
    }
    static constexpr auto outputs() { return PlainSamplePass::outputs(); }
    void tick_block(iv::TickBlockContext<TickRecordingReader> const&) const {}
};

struct PersistedTickEventSource {
    static constexpr auto inputs()
    {
        return std::tuple{};
    }

    static constexpr auto outputs()
    {
        return std::array{iv::event_output({"out", "Out"}, iv::EventTypeId::trigger, iv::OutputProduction::sequential, iv::OutputRealization::buffered, {.max_events_per_index = 0.25})};
    }

    void constrain_ports(
        iv::ConstrainPortsContext<PersistedTickEventSource>& ctx) const
    {
        ctx.output<"out">().history() = 3;
        ctx.output<"out">().latency() = 2;
    }

    void tick_block(
        iv::TickBlockContext<PersistedTickEventSource> const&) const {}
};

struct TickMidiEventSource {
    static constexpr auto inputs()
    {
        return std::tuple{};
    }

    static constexpr auto outputs()
    {
        return std::array{iv::event_output(
            {"out", "Out"},
            iv::EventTypeId::midi,
            iv::OutputProduction::sequential,
            {.max_events_per_index = 0.25})};
    }

    void tick_block(iv::TickBlockContext<TickMidiEventSource> const&) const {}
};

template<std::size_t History>
struct TriggerEventSink {
    static constexpr auto inputs()
    {
        return std::array{
            iv::event_input({"in", "In"}, iv::EventTypeId::trigger, iv::InputAccess::sequential),
        };
    }

    static constexpr auto outputs()
    {
        return std::tuple{};
    }

    void constrain_ports(iv::ConstrainPortsContext<TriggerEventSink>& ctx) const
    {
        ctx.template input<"in">().history() = History;
    }

    void tick_block(iv::TickBlockContext<TriggerEventSink> const&) const {}
};

struct MonoSource {
    static constexpr auto inputs()
    {
        return std::tuple{};
    }

    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>({"out", "Out"}, iv::OutputProduction::sequential)};
    }

    void tick_block(iv::TickBlockContext<MonoSource> const&) const {}
};

struct PersistedStereoSource {
    static constexpr auto inputs()
    {
        return std::tuple{};
    }

    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>(
            {"out", "Out"},
            iv::OutputProduction::sequential,
            iv::OutputRealization::buffered,
            {
                .channel_layout = iv::ChannelLayout{
                    .channel_type = iv::ChannelTypeId::stereo,
                    .sample_layout = iv::SampleStreamLayout::planar,
                },
            })};
    }

    void tick_block(iv::TickBlockContext<PersistedStereoSource> const&) const {}
};

struct LimitedMonoSource {
    static constexpr auto inputs()
    {
        return std::tuple{};
    }

    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>({"out", "Out"}, iv::OutputProduction::sequential)};
    }

    constexpr std::size_t max_block_size() const { return 16; }

    void tick_block(iv::TickBlockContext<LimitedMonoSource> const&) const {}
};

struct StereoSink {
    static constexpr auto inputs()
    {
        return std::array{
            iv::input<iv::Sample>({"in", "In"}, iv::InputAccess::sequential,
                {
                    .channel_layout = iv::ChannelLayout{
                        .channel_type = iv::ChannelTypeId::stereo,
                        .sample_layout = iv::SampleStreamLayout::planar,
                    },
                }),
        };
    }

    static constexpr auto outputs()
    {
        return std::tuple{};
    }

    void tick_block(iv::TickBlockContext<StereoSink> const&) const {}
};

struct BackgroundSource {
    static constexpr auto inputs()
    {
        return std::tuple{};
    }

    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>({"out", "Out"}, iv::OutputProduction::coverage, iv::OutputRealization::buffered)};
    }

    void tock_coverage(iv::TockCoverageContext<BackgroundSource>&) const {}
    void propagate_forward_coverage(
        iv::PropagateForwardCoverageContext<BackgroundSource>& context) const
    {
        context.template output<"out">().publish(
            std::span<iv::GlobalIndexRange const>{});
    }
};

struct ComputedBackgroundSource {
    static constexpr auto inputs()
    {
        return std::tuple{};
    }

    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>({"out", "Out"}, iv::OutputProduction::coverage)};
    }

    void tock_coverage(iv::TockCoverageContext<ComputedBackgroundSource>&) const {}
    void propagate_forward_coverage(
        iv::PropagateForwardCoverageContext<ComputedBackgroundSource>& context) const
    {
        context.output<"out">().publish(
            std::span<iv::GlobalIndexRange const>{});
    }
};

struct BackgroundRegionSource {
    static constexpr auto inputs()
    {
        return std::tuple{};
    }

    static constexpr auto outputs()
    {
        return std::array{
            iv::output<iv::Sample>({"out", "Out"}, iv::OutputProduction::region, iv::OutputRealization::buffered),
        };
    }

    void tock_coverage(
        iv::TockCoverageContext<BackgroundRegionSource>&) const {}
    void propagate_forward_coverage(
        iv::PropagateForwardCoverageContext<BackgroundRegionSource>& context)
        const
    {
        context.template output<"out">().publish({
            .begin = iv::GlobalIndex::from_signed(0),
            .extent = 1,
        });
    }
};

struct BackgroundStereoSource {
    static constexpr auto inputs()
    {
        return std::tuple{};
    }

    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>({"out", "Out"}, iv::OutputProduction::coverage, iv::OutputRealization::buffered,
            {
                .channel_layout = iv::ChannelLayout{
                    .channel_type = iv::ChannelTypeId::stereo,
                    .sample_layout = iv::SampleStreamLayout::planar,
                },
            })};
    }

    void tock_coverage(iv::TockCoverageContext<BackgroundStereoSource>&) const {}
    void propagate_forward_coverage(
        iv::PropagateForwardCoverageContext<BackgroundStereoSource>& context) const
    {
        context.template output<"out">().publish(
            std::span<iv::GlobalIndexRange const>{});
    }
};

struct BackgroundSamplePass {
    static constexpr auto inputs()
    {
        return std::array{iv::input<iv::Sample>({"in", "In"}, iv::InputAccess::coverage)};
    }

    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>({"out", "Out"}, iv::OutputProduction::coverage)};
    }

    void tock_coverage(iv::TockCoverageContext<BackgroundSamplePass>&) const {}
    void propagate_forward_coverage(
        iv::PropagateForwardCoverageContext<BackgroundSamplePass>& context) const
    {
        context.template output<"out">().publish(
            context.template input<"in">().regions());
    }
};

template<bool TimestampOnly>
struct BackgroundTriggerPass {
    static constexpr auto inputs()
    {
        if constexpr (TimestampOnly) {
            return std::array{iv::event_timestamp_input({"in", "In"})};
        } else {
            return std::array{iv::event_input(
                {"in", "In"}, iv::EventTypeId::trigger, iv::InputAccess::coverage)};
        }
    }

    static constexpr auto outputs()
    {
        return std::array{
            iv::event_output({"out", "Out"}, iv::EventTypeId::trigger, iv::OutputProduction::coverage),
        };
    }

    void tock_coverage(iv::TockCoverageContext<BackgroundTriggerPass>&) const {}
    void propagate_forward_coverage(
        iv::PropagateForwardCoverageContext<BackgroundTriggerPass>& context) const
    {
        context.template output<"out">().publish(
            context.template input<"in">().regions());
    }
};

using BackgroundEventPass = BackgroundTriggerPass<false>;

struct BackgroundEventRegionSource {
    static constexpr auto inputs() { return std::tuple{}; }

    static constexpr auto outputs()
    {
        return std::array{iv::event_output(
            {"out", "Out"},
            iv::EventTypeId::trigger,
            iv::OutputProduction::region, iv::OutputRealization::buffered)};
    }

    void tock_coverage(
        iv::TockCoverageContext<BackgroundEventRegionSource>&) const {}

    void propagate_forward_coverage(
        iv::PropagateForwardCoverageContext<
            BackgroundEventRegionSource>& context) const
    {
        context.template output<"out">().publish({
            .begin = iv::GlobalIndex::from_signed(0),
            .extent = 1,
        });
    }
};

struct BackgroundEventRegionSink {
    static constexpr auto inputs()
    {
        return std::array{iv::event_input(
            {"in", "In"}, iv::EventTypeId::trigger, iv::InputAccess::region, iv::InputContentAccess::complete_buffer)};
    }

    static constexpr auto outputs() { return std::tuple{}; }

    void tick_block(
        iv::TickBlockContext<BackgroundEventRegionSink> const&) const {}
};

struct BackgroundMidiSource {
    static constexpr auto inputs()
    {
        return std::tuple{};
    }

    static constexpr auto outputs()
    {
        return std::array{
            iv::event_output({"out", "Out"}, iv::EventTypeId::midi, iv::OutputProduction::coverage),
        };
    }

    void tock_coverage(iv::TockCoverageContext<BackgroundMidiSource>&) const {}
    void propagate_forward_coverage(
        iv::PropagateForwardCoverageContext<BackgroundMidiSource>&) const {}
};

struct TockTriggerSource {
    static constexpr auto inputs()
    {
        return std::tuple{};
    }

    static constexpr auto outputs()
    {
        return std::array{iv::event_output({"out", "Out"}, iv::EventTypeId::trigger, iv::OutputProduction::coverage, iv::OutputRealization::buffered, {.max_events_per_index = 0.5})};
    }

    void tock_coverage(iv::TockCoverageContext<TockTriggerSource>&) const {}
    void propagate_forward_coverage(
        iv::PropagateForwardCoverageContext<TockTriggerSource>&) const {}
};

struct ComputedTockTriggerSource {
    static constexpr auto inputs()
    {
        return std::tuple{};
    }

    static constexpr auto outputs()
    {
        return std::array{iv::event_output({"out", "Out"}, iv::EventTypeId::trigger, iv::OutputProduction::coverage, {.max_events_per_index = 0.5})};
    }

    void tock_coverage(iv::TockCoverageContext<ComputedTockTriggerSource>&) const {}
    void propagate_forward_coverage(
        iv::PropagateForwardCoverageContext<ComputedTockTriggerSource>&) const {}
};

struct BackgroundSink {
    static constexpr auto inputs()
    {
        return std::array{iv::input<iv::Sample>({"in", "In"}, iv::InputAccess::coverage, iv::InputContentAccess::complete_buffer)};
    }

    static constexpr auto outputs()
    {
        return std::tuple{};
    }

    void tick_block(iv::TickBlockContext<BackgroundSink> const&) const {}
};

struct BackgroundStereoSink {
    static constexpr auto inputs()
    {
        return std::array{iv::input<iv::Sample>(
            {"in", "In"},
            iv::InputAccess::coverage, iv::InputContentAccess::complete_buffer,
            {
                .channel_layout = iv::ChannelLayout{
                    .channel_type = iv::ChannelTypeId::stereo,
                    .sample_layout = iv::SampleStreamLayout::planar,
                },
            })};
    }

    static constexpr auto outputs()
    {
        return std::tuple{};
    }

    void tick_block(iv::TickBlockContext<BackgroundStereoSink> const&) const {}
};

struct BackgroundRegionSink {
    static constexpr auto inputs()
    {
        return std::array{
            iv::input<iv::Sample>({"in", "In"}, iv::InputAccess::region, iv::InputContentAccess::complete_buffer),
        };
    }

    static constexpr auto outputs()
    {
        return std::tuple{};
    }

    void tick_block(iv::TickBlockContext<BackgroundRegionSink> const&) const {}
};

struct BackgroundStereoRegionSink {
    static constexpr auto inputs()
    {
        return std::array{iv::input<iv::Sample>(
            {"in", "In"},
            iv::InputAccess::region, iv::InputContentAccess::complete_buffer,
            {
                .channel_layout = iv::ChannelLayout{
                    .channel_type = iv::ChannelTypeId::stereo,
                    .sample_layout = iv::SampleStreamLayout::planar,
                },
            })};
    }

    static constexpr auto outputs()
    {
        return std::tuple{};
    }

    void tick_block(iv::TickBlockContext<BackgroundStereoRegionSink> const&)
        const
    {}
};

struct BackgroundTwoInputPass {
    static constexpr auto inputs()
    {
        return std::array{
            iv::input<iv::Sample>({"a", "A"}, iv::InputAccess::coverage),
            iv::input<iv::Sample>({"b", "B"}, iv::InputAccess::coverage),
        };
    }

    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>({"out", "Out"}, iv::OutputProduction::coverage)};
    }

    void tock_coverage(iv::TockCoverageContext<BackgroundTwoInputPass>&) const {}
    void propagate_forward_coverage(
        iv::PropagateForwardCoverageContext<BackgroundTwoInputPass>&) const {}
};

struct RealtimeOutputRealizationModes {
    static constexpr auto inputs()
    {
        return std::tuple{};
    }

    static constexpr auto outputs()
    {
        return std::tuple{
            iv::output<iv::Sample>({"realtime_ephemeral", "Realtime ephemeral"}, iv::OutputProduction::sequential, iv::OutputRealization::computed),
            iv::output<iv::Sample>({"realtime_persisted", "Realtime persisted"}, iv::OutputProduction::sequential, iv::OutputRealization::buffered),
        };
    }

    void constrain_ports(
        iv::ConstrainPortsContext<RealtimeOutputRealizationModes>& ctx) const
    {
        ctx.output<"realtime_persisted">().history() = 3;
        ctx.output<"realtime_persisted">().latency() = 2;
    }

    void tick_block(
        iv::TickBlockContext<RealtimeOutputRealizationModes> const&) const {}
};

struct BackgroundOutputRealizationModes {
    static constexpr auto inputs()
    {
        return std::tuple{};
    }

    static constexpr auto outputs()
    {
        return std::tuple{
            iv::output<iv::Sample>({"background_ephemeral", "Background ephemeral"}, iv::OutputProduction::coverage, iv::OutputRealization::computed),
            iv::output<iv::Sample>({"background_persisted", "Background persisted"}, iv::OutputProduction::coverage, iv::OutputRealization::buffered),
            iv::event_output({"background_persisted_events", "Background persisted events"}, iv::EventTypeId::trigger, iv::OutputProduction::coverage, iv::OutputRealization::buffered, {.max_events_per_index = 0.25}),
        };
    }

    void tock_coverage(
        iv::TockCoverageContext<BackgroundOutputRealizationModes>&) const {}
    void propagate_forward_coverage(
        iv::PropagateForwardCoverageContext<BackgroundOutputRealizationModes>&) const {}
};

struct RealtimeSink {
    static constexpr auto inputs()
    {
        return std::array{iv::input<iv::Sample>({"in", "In"}, iv::InputAccess::sequential)};
    }

    static constexpr auto outputs()
    {
        return std::tuple{};
    }

    void tick_block(iv::TickBlockContext<RealtimeSink> const&) const {}
};

struct ReplayableSource {
    static constexpr iv::TickReplayMode replay_mode = iv::TickReplayMode::enabled;

    static constexpr auto inputs()
    {
        return std::tuple{};
    }

    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>({"out", "Out"}, iv::OutputProduction::sequential)};
    }

    void tick(iv::TickSampleContext<ReplayableSource> const&) const {}
};

struct ReplayableFFTSource {
    static constexpr iv::TickReplayMode replay_mode = iv::TickReplayMode::enabled;

    static constexpr auto inputs() { return std::tuple{}; }

    static constexpr auto outputs()
    {
        return std::array{
            iv::output<iv::FFTBlock>({"out", "Out"}, iv::OutputProduction::sequential),
        };
    }

    void constrain_ports(
        iv::ConstrainPortsContext<ReplayableFFTSource>& ctx) const
    {
        ctx.output<"out">().size() = 513;
    }

    void tick(iv::TickSampleContext<ReplayableFFTSource> const&) const {}
};

struct ReplayableFastSampleSource {
    static constexpr iv::TickReplayMode replay_mode = iv::TickReplayMode::enabled;

    static constexpr auto inputs() { return std::tuple{}; }

    static constexpr auto outputs()
    {
        return std::array{
            iv::output<iv::Sample>({"out", "Out"}, iv::OutputProduction::sequential),
        };
    }

    void constrain_ports(
        iv::ConstrainPortsContext<ReplayableFastSampleSource>& ctx) const
    {
        ctx.output<"out">().pace().absolute() = 2;
    }

    void tick(iv::TickSampleContext<ReplayableFastSampleSource> const&) const {}
};

struct BackgroundFFTSink {
    static constexpr auto inputs() {
        return std::array{iv::input<iv::FFTBlock>({"in", "In"}, iv::InputAccess::coverage)};
    }
    static constexpr auto outputs() {
        return std::array{iv::output<iv::FFTBlock>({"out", "Out"}, iv::OutputProduction::coverage)};
    }
    void tock_coverage(iv::TockCoverageContext<BackgroundFFTSink>&) const {}
    void propagate_forward_coverage(iv::PropagateForwardCoverageContext<BackgroundFFTSink>&) const {}
    void constrain_ports(iv::ConstrainPortsContext<BackgroundFFTSink>& ctx) const {
        ctx.output<"out">().size() = 513;
    }

};

struct ReplayablePass {
    static constexpr iv::TickReplayMode replay_mode = iv::TickReplayMode::enabled;

    static constexpr auto inputs()
    {
        return std::array{iv::input<iv::Sample>({"in", "In"}, iv::InputAccess::sequential)};
    }

    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>({"out", "Out"}, iv::OutputProduction::sequential)};
    }

    void tick(iv::TickSampleContext<ReplayablePass> const&) const {}
    void propagate_forward_coverage(iv::PropagateForwardCoverageContext<ReplayablePass>& ctx) const
    {
        ctx.output<"out">().publish(ctx.input<"in">().coverage());
    }
};

struct ReplayablePair {
    static constexpr iv::TickReplayMode replay_mode = iv::TickReplayMode::enabled;
    static constexpr auto inputs() {
        return std::array{iv::input<iv::Sample>({"signal", "Signal"}), iv::input<iv::Sample>({"feedback", "Feedback"})};
    }
    static constexpr auto outputs() { return std::array{iv::output<iv::Sample>({"out", "Out"})}; }
    void tick(iv::TickSampleContext<ReplayablePair> const&) const {}
    void propagate_forward_coverage(iv::PropagateForwardCoverageContext<ReplayablePair>& ctx) const
    {
        ctx.output<"out">().publish(ctx.input<"signal">().coverage() | ctx.input<"feedback">().coverage());
    }
};

struct PersistedTickPass {
    static constexpr auto inputs()
    {
        return std::array{iv::input<iv::Sample>({"in", "In"}, iv::InputAccess::sequential)};
    }

    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>({"out", "Out"}, iv::OutputProduction::sequential, iv::OutputRealization::buffered)};
    }

    void tick_block(iv::TickBlockContext<PersistedTickPass> const&) const {}
};

struct LatentPersistedTickSource {
    static constexpr auto outputs() {
        return std::array{iv::output<iv::Sample>({"out", "Out"}, iv::OutputRealization::buffered)};
    }
    void constrain_ports(iv::ConstrainPortsContext<LatentPersistedTickSource>& ctx) const {
        ctx.output<"out">().latency() = 2;
    }
    void tick_block(iv::TickBlockContext<LatentPersistedTickSource> const&) const {}
};

struct LatentSamplePass {
    static constexpr auto inputs()
    {
        return std::array{iv::input<iv::Sample>({"in", "In"}, iv::InputAccess::sequential)};
    }

    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>({"out", "Out"}, iv::OutputProduction::sequential)};
    }

    void constrain_ports(iv::ConstrainPortsContext<LatentSamplePass>& ctx) const
    {
        ctx.output<"out">().latency() = 2;
    }

    constexpr std::size_t internal_latency() const { return 5; }

    void tick_block(iv::TickBlockContext<LatentSamplePass> const&) const {}
};

struct TwoInputSink {
    static constexpr auto inputs()
    {
        return std::array{
            iv::input<iv::Sample>({"fast", "Fast"}, iv::InputAccess::sequential),
            iv::input<iv::Sample>({"slow", "Slow"}, iv::InputAccess::sequential),
        };
    }

    static constexpr auto outputs()
    {
        return std::tuple{};
    }

    void tick_block(iv::TickBlockContext<TwoInputSink> const&) const {}
};

struct LatentTwoInputPass {
    static constexpr auto inputs()
    {
        return std::array{
            iv::input<iv::Sample>({"fast", "Fast"}, iv::InputAccess::sequential),
            iv::input<iv::Sample>({"slow", "Slow"}, iv::InputAccess::sequential),
        };
    }

    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>({"out", "Out"}, iv::OutputProduction::sequential)};
    }

    void constrain_ports(
        iv::ConstrainPortsContext<LatentTwoInputPass>& ctx) const
    {
        ctx.output<"out">().latency() = 4;
    }

    constexpr std::size_t internal_latency() const { return 3; }

    void tick_block(iv::TickBlockContext<LatentTwoInputPass> const&) const {}
};

struct MediumLatencySamplePass {
    static constexpr auto inputs()
    {
        return std::array{iv::input<iv::Sample>({"in", "In"}, iv::InputAccess::sequential)};
    }

    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>({"out", "Out"}, iv::OutputProduction::sequential)};
    }

    void constrain_ports(
        iv::ConstrainPortsContext<MediumLatencySamplePass>& ctx) const
    {
        ctx.output<"out">().latency() = 1;
    }

    constexpr std::size_t internal_latency() const { return 9; }

    void tick_block(iv::TickBlockContext<MediumLatencySamplePass> const&) const {}
};

std::expected<iv::graph_jit::detail::ConnectionAnalysisPlan, std::string>
build_connection_analysis_plan(
    iv::ConfiguredGraph const& graph,
    std::size_t kernel_block_size,
    std::span<std::size_t const> callback_batch_classes = {},
    std::span<iv::NodeBundleHandle const> callback_elision_candidates = {})
{
    auto port_realization = iv::graph_jit::resolve_port_realization(graph, kernel_block_size);
    if (!port_realization) {
        return std::unexpected(std::move(port_realization.error()));
    }
    return iv::graph_jit::detail::build_connection_analysis_plan(
        graph,
        *port_realization,
        kernel_block_size,
        callback_batch_classes,
        callback_elision_candidates);
}

} // namespace

TEST(GraphJitConnectionPlan,
     RejectsConfiguredPlanarPersistedTickContinuousOutput)
{
    iv::ConfiguredGraph graph;
    iv::ReflectedNodeDescription description{
        .type_name = "archived-planar-persisted-tick-source",
    };
    description.ports.output_configs.emplace_back(
        "out",
        iv::ContinuousOutputProperties{
            .channel_layout = iv::mono_planar_channel_layout,
            .production = iv::SequentialContinuousOutputProperties{},
        },
        iv::OutputRealization::buffered);
    graph.node_bundles.append_concrete(
        iv::GraphBuilderNodeBundles::make_concrete_node(
            std::move(description)));

    auto const plan = iv::graph_jit::detail::build_connection_analysis_plan(
        graph,
        iv::graph_jit::ResolvedPortRealization{},
        64);
    ASSERT_FALSE(plan.has_value());
    EXPECT_NE(
        plan.error().find("must use interleaved storage"),
        std::string::npos);
}

TEST(GraphJitConnectionPlan, InventoriesStableNodeOwnedRealtimePortState)
{
    using namespace iv;
    GraphBuilder graph;
    auto node = details::configure_concrete_node<TimedStereoStateNode>(graph);
    auto const bundle = node.node_bundle_handle();
    _annotate_node_source_info(node.node_ref(), "timed");
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    auto const& states = plan->realtime_port_states.states;
    // Two sample-input channels, two sample-output channels, and two event
    // states. An output of either stream kind owns one window: a sample
    // output one per channel, an event output one for its stream.
    ASSERT_EQ(states.size(), 6u);

    auto find_state = [&](graph_jit::PortDirection direction,
                          graph_jit::RealtimePortStateRole role,
                          std::size_t channel)
        -> graph_jit::RealtimePortStateRequirement const* {
        auto const found = std::ranges::find_if(
            states,
            [&](graph_jit::RealtimePortStateRequirement const& state) {
                return state.direction == direction
                    && state.role == role
                    && state.channel == channel;
            });
        return found == states.end() ? nullptr : std::addressof(*found);
    };

    for (std::size_t channel = 0; channel < 2; ++channel) {
        auto const* input = find_state(
            graph_jit::PortDirection::input,
            graph_jit::RealtimePortStateRole::sequential_input_history,
            channel);
        ASSERT_NE(input, nullptr);
        EXPECT_EQ(
            input->configured_port,
            (NodeBundlePortId{bundle, PortKind::sample, 0}));
        EXPECT_EQ(input->extent_samples, 5u);
        ASSERT_TRUE(input->stable_identity);
        EXPECT_EQ(
            input->stable_identity->direction,
            graph_jit::PortDirection::input);
        EXPECT_EQ(input->stable_identity->kind, PortKind::sample);
        EXPECT_EQ(input->stable_identity->port_name, "in");
        EXPECT_FALSE(input->stable_identity->port_index.has_value());
        EXPECT_EQ(input->stable_identity->channel, channel);
        EXPECT_EQ(
            input->stable_identity->role,
            graph_jit::RealtimePortStateRole::sequential_input_history);

        auto const* history = find_state(
            graph_jit::PortDirection::output,
            graph_jit::RealtimePortStateRole::tick_output_history,
            channel);
        ASSERT_NE(history, nullptr);
        // history 3 + latency 2: latency marks the newest two authored values
        // as revisable; it does not add state at or after the next tick.
        EXPECT_EQ(history->extent_samples, 5u);
        ASSERT_TRUE(history->stable_identity);
        EXPECT_EQ(history->stable_identity->port_name, "out");

        EXPECT_EQ(history->stable_identity->channel, channel);
    }

    auto find_event_state = [&](graph_jit::PortDirection direction,
                                graph_jit::RealtimePortStateRole role)
        -> graph_jit::RealtimePortStateRequirement const* {
        auto const found = std::ranges::find_if(
            states,
            [&](graph_jit::RealtimePortStateRequirement const& state) {
                return state.configured_port.port_kind == PortKind::event
                    && state.direction == direction
                    && state.role == role;
            });
        return found == states.end() ? nullptr : std::addressof(*found);
    };

    auto const* event_input = find_event_state(
        graph_jit::PortDirection::input,
        graph_jit::RealtimePortStateRole::sequential_input_history);
    ASSERT_NE(event_input, nullptr);
    EXPECT_FALSE(event_input->channel);
    EXPECT_EQ(event_input->extent_samples, 7u);
    ASSERT_TRUE(event_input->stable_identity);
    EXPECT_FALSE(event_input->stable_identity->channel);
    EXPECT_EQ(event_input->stable_identity->port_name, "events_in");

    auto const* event_history = find_event_state(
        graph_jit::PortDirection::output,
        graph_jit::RealtimePortStateRole::tick_output_history);
    ASSERT_NE(event_history, nullptr);
    // history 11 + latency 13: like a sample output, an event output owns one
    // window, its last history + latency positions before its next tick.
    EXPECT_EQ(event_history->extent_samples, 24u);
    ASSERT_TRUE(event_history->stable_identity);
    EXPECT_EQ(event_history->stable_identity->port_name, "events_out");
    EXPECT_EQ(
        std::ranges::count_if(
            states,
            [](graph_jit::RealtimePortStateRequirement const& state) {
                return state.configured_port.port_kind == PortKind::event
                    && state.direction == graph_jit::PortDirection::output;
            }),
        1);
}

TEST(GraphJitConnectionPlan, NamedPortsKeepTheirMigrationIdentityWhenIndicesMove)
{
    using namespace iv;
    auto const make_plan = []<bool InsertEarlierPorts>()
        -> std::expected<graph_jit::detail::ConnectionAnalysisPlan, std::string> {
        GraphBuilder builder;
        auto const node = details::configure_concrete_node<TimedStereoStateNodeWithPorts<InsertEarlierPorts>>(builder);
        auto const bundle = node.node_bundle_handle();
        builder.outputs();
        auto const graph = std::move(builder).finish();
        auto const realization = graph_jit::resolve_port_realization(graph);
        if (!realization) return std::unexpected(realization.error());
        graph_jit::BundleMigrationIdentities identities(graph.node_bundles.size());
        identities[bundle] = graph_jit::StableConcreteNodeId{.project_instance = "timed"};
        auto topology = graph_jit::detail::ConnectionTopology::build(
            graph, *realization, 64, {}, {}, identities);
        if (!topology) return std::unexpected(topology.error());
        auto scheduled = std::move(*topology).schedule_tick({}, {});
        if (!scheduled) return std::unexpected(scheduled.error());
        return graph_jit::detail::plan_background_bindings(std::move(*scheduled));
    };
    auto const before = make_plan.operator()<false>();
    ASSERT_TRUE(before) << before.error();
    auto const after = make_plan.operator()<true>();
    ASSERT_TRUE(after) << after.error();
    auto const& previous = before->realtime_port_states.states;
    auto const& current = after->realtime_port_states.states;
    ASSERT_EQ(previous.size(), 6u);
    ASSERT_EQ(current.size(), previous.size());
    for (auto const& state : previous) {
        ASSERT_TRUE(state.stable_identity);
        auto const match = std::ranges::find(current, state.stable_identity,
            &graph_jit::RealtimePortStateRequirement::stable_identity);
        ASSERT_NE(match, current.end());
        EXPECT_EQ(state.configured_port.port_index, 0u);
        EXPECT_EQ(match->configured_port.port_index, 1u);
    }
    auto const& old_input = previous.front().configured_port;
    auto const new_input = NodeBundlePortId{old_input.node_bundle_handle, old_input.port_kind, 1};
    graph_jit::detail::InputTimelineIdentities old_ids(
        before->realtime_port_states);
    graph_jit::detail::InputTimelineIdentities new_ids(
        after->realtime_port_states);
    auto const old_timeline = old_ids.get(old_input);
    auto const new_timeline = new_ids.get(new_input);
    ASSERT_TRUE(old_timeline) << old_timeline.error();
    ASSERT_TRUE(new_timeline) << new_timeline.error();
    EXPECT_FALSE(old_timeline->empty());
    EXPECT_EQ(*old_timeline, *new_timeline);
}

TEST(GraphJitConnectionPlan, AmbiguousAndUnnamedPortsKeepTheirConfiguredIndices)
{
    using namespace iv;
    ConfiguredGraph graph;
    ConcreteNode node;
    node.ports.input_configs = {InputConfig{"audio"}, InputConfig{"audio"}, InputConfig{""}};
    auto const bundle = graph.node_bundles.append_concrete(std::move(node));
    for (std::size_t index = 0; index < 3; ++index) {
        EXPECT_EQ(graph_jit::detail::port_migration_index(graph, {bundle, PortKind::sample, index},
            graph_jit::PortDirection::input, index == 2 ? "" : "audio"), index);
    }
}

TEST(GraphJitConnectionPlan, KeepsAnonymousRealtimePortStateGenerationLocal)
{
    using namespace iv;
    GraphBuilder graph;
    details::configure_concrete_node<TimedSamplePass>(graph);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    // One input-history window and one output window (history 3 + latency 2).
    ASSERT_EQ(plan->realtime_port_states.states.size(), 2u);
    EXPECT_TRUE(std::ranges::all_of(
        plan->realtime_port_states.states,
        [](graph_jit::RealtimePortStateRequirement const& state) {
            return !state.stable_identity.has_value();
        }));
}

TEST(GraphJitConnectionPlan, DerivesScheduleTemporalRequirementsAndProducerPolicy)
{
    using namespace iv;
    GraphBuilder graph;
    auto input = iv::programmatic::declare_input(graph, "in", {"In"});
    auto first = details::configure_concrete_node<TimedSamplePass>(graph);
    auto second = details::configure_concrete_node<TimedSamplePass>(graph);
    auto const first_handle = first.node_bundle_handle();
    auto const second_handle = second.node_bundle_handle();
    first(input);
    second(first);
    graph.outputs("out"_P.with_display_name("Out") = second);

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    ASSERT_EQ(plan->nodes.size(), 2u);
    ASSERT_EQ(plan->dependencies.size(), 1u);
    EXPECT_EQ(plan->dependencies[0].source_bundle, first_handle);
    EXPECT_EQ(plan->dependencies[0].target_bundle, second_handle);
    EXPECT_EQ(
        plan->dependencies[0].data,
        graph_jit::detail::PlannedConnectionData::sample);

    ASSERT_EQ(plan->schedule.topology.regions.size(), 2u);
    ASSERT_EQ(plan->schedule.callback_order.region_order.size(), 2u);
    EXPECT_FALSE(plan->schedule.topology.regions[plan->schedule.callback_order.region_order[0]].cyclic);
    EXPECT_FALSE(plan->schedule.topology.regions[plan->schedule.callback_order.region_order[1]].cyclic);
    ASSERT_TRUE(plan->schedule.callback_order.bundle_execution_position[first_handle]);
    ASSERT_TRUE(plan->schedule.callback_order.bundle_execution_position[second_handle]);
    EXPECT_LT(
        *plan->schedule.callback_order.bundle_execution_position[first_handle],
        *plan->schedule.callback_order.bundle_execution_position[second_handle]);

    auto const internal = std::ranges::find_if(
        plan->sample_connections,
        [&](graph_jit::detail::SampleConnectionPlan const& connection) {
            return connection.target_port.node_bundle_handle == second_handle;
        });
    ASSERT_NE(internal, plan->sample_connections.end());
    EXPECT_EQ(internal->source_history, 3u);
    EXPECT_EQ(internal->source_latency, 2u);
    EXPECT_EQ(internal->read_latency, 2u);
    EXPECT_EQ(internal->target_history, 5u);
    EXPECT_EQ(
        internal->destination_access,
        graph_jit::PlannedDestinationAccess::sequential);
    ASSERT_FALSE(internal->source_channel_timings.empty());
    EXPECT_TRUE(std::ranges::all_of(
        internal->source_channel_timings,
        [](graph_jit::detail::SampleSourceChannelTimingPlan const& source) {
            return source.delivery
                == graph_jit::PlannedDeliveryMechanism::tick_to_sequential;
        }));
    EXPECT_FALSE(internal->requires_conversion);
    EXPECT_FALSE(internal->external_boundary);
    EXPECT_FALSE(internal->detach.has_value());

    auto const group = std::ranges::find_if(
        plan->sample_producer_groups,
        [&](graph_jit::detail::SampleProducerGroupPlan const& candidate) {
            return !candidate.source_channels.empty()
                && candidate.source_channels.front().bundle == first_handle;
        });
    ASSERT_NE(group, plan->sample_producer_groups.end());
    EXPECT_TRUE(group->has_realtime_connections);
    EXPECT_EQ(group->storage_requirements.retained_frames, 7u);
    ASSERT_FALSE(group->external_boundary);
    EXPECT_EQ(
        iv::choose_sample_connection_storage_plan(
            group->storage_requirements).kind,
        RealtimeBufferStorageKind::stack_with_persistent_carry);

    EXPECT_EQ(group->storage_requirements.current_block_frames, 64u);
    auto const group_index = static_cast<std::size_t>(std::distance(
        plan->sample_producer_groups.begin(), group));
    EXPECT_TRUE(plan->schedule.callback_order
        .sample_producer_lifetimes.at(group_index).crosses_kernel_invocations);
}

TEST(GraphJitConnectionPlan, GroupsOneCompatibleReadyFrontierWithoutHidingDependencies)
{
    using namespace iv;
    GraphBuilder graph;
    auto input = iv::programmatic::declare_input(graph, "in", {"In"});
    auto first_source = details::configure_concrete_node<PlainSamplePass>(graph);
    auto first_target = details::configure_concrete_node<PlainSamplePass>(graph);
    auto second_source = details::configure_concrete_node<PlainSamplePass>(graph);
    auto second_target = details::configure_concrete_node<PlainSamplePass>(graph);
    auto const first_source_handle = first_source.node_bundle_handle();
    auto const second_source_handle = second_source.node_bundle_handle();
    auto const first_target_handle = first_target.node_bundle_handle();
    auto const second_target_handle = second_target.node_bundle_handle();
    first_source(input);
    second_source(input);
    first_target(first_source);
    second_target(second_source);
    graph.outputs(
        "first"_P.with_display_name("First") = first_target,
        "second"_P.with_display_name("Second") = second_target);

    auto configured = std::move(graph).finish();
    std::vector<std::size_t> classes(
        configured.node_bundles.size(),
        std::numeric_limits<std::size_t>::max());
    classes[first_source_handle] = 0;
    classes[second_source_handle] = 0;
    classes[first_target_handle] = 1;
    classes[second_target_handle] = 1;
    auto plan = build_connection_analysis_plan(
        configured, 64, std::span<std::size_t const>{classes});
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    ASSERT_EQ(plan->schedule.callback_order.ready_groups.size(), 2u);
    ASSERT_EQ(plan->schedule.callback_order.ready_groups[0].size(), 2u);
    ASSERT_EQ(plan->schedule.callback_order.ready_groups[1].size(), 2u);
    auto bundles_in = [&](std::vector<std::size_t> const& group) {
        std::vector<NodeBundleHandle> result;
        for (auto const region : group) {
            EXPECT_LT(region, plan->schedule.topology.regions.size());
            if (region >= plan->schedule.topology.regions.size()) continue;
            EXPECT_EQ(plan->schedule.topology.regions[region].execution_order.size(), 1u);
            if (plan->schedule.topology.regions[region].execution_order.empty()) continue;
            result.push_back(
                plan->schedule.topology.regions[region].execution_order.front());
        }
        std::ranges::sort(result);
        return result;
    };
    EXPECT_EQ(
        bundles_in(plan->schedule.callback_order.ready_groups[0]),
        (std::vector<NodeBundleHandle>{
            first_source_handle, second_source_handle}));
    EXPECT_EQ(
        bundles_in(plan->schedule.callback_order.ready_groups[1]),
        (std::vector<NodeBundleHandle>{
            first_target_handle, second_target_handle}));

    auto const connections = plan->sample_connections.data();
    auto const regions = plan->schedule.topology.regions.data();
    auto const dependencies = plan->schedule.topology.region_successors.data();
    auto const& groups = plan->sample_producer_groups;
    auto producer = std::ranges::find_if(groups, [&](auto const& group) {
        return group.source_port && group.source_port->node_bundle_handle == first_source_handle;
    });
    ASSERT_NE(producer, groups.end());
    auto const producer_index = static_cast<std::size_t>(std::distance(groups.begin(), producer));
    auto const& batched_order = plan->schedule.callback_order;
    auto const batched_lifetime = batched_order.sample_producer_lifetimes.at(producer_index);
    auto const scalar = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(scalar) << scalar.error();

    auto candidate = graph_jit::detail::plan_tick_callback_order(plan->schedule.topology, {});
    ASSERT_TRUE(candidate) << candidate.error();
    EXPECT_TRUE(candidate->sample_producer_lifetimes.empty());
    graph_jit::detail::plan_producer_live_intervals(*plan, *candidate);

    auto const& scalar_order = scalar->schedule.callback_order;
    EXPECT_EQ(candidate->ready_groups, scalar_order.ready_groups);
    EXPECT_EQ(candidate->bundle_execution_position, scalar_order.bundle_execution_position);
    EXPECT_EQ(candidate->execution_step_count, scalar_order.execution_step_count);
    EXPECT_EQ(plan->sample_connections.data(), connections);
    EXPECT_EQ(plan->schedule.topology.regions.data(), regions);
    EXPECT_EQ(plan->schedule.topology.region_successors.data(), dependencies);
    EXPECT_LT(candidate->sample_producer_lifetimes.at(producer_index).end, batched_lifetime.end);
    EXPECT_EQ(batched_order.sample_producer_lifetimes.at(producer_index).end, batched_lifetime.end);
}

TEST(GraphJitConnectionPlan, EarlyTickKeepsIndependentBranchesAndSharesTransferredOutputs)
{
    using namespace iv;
    GraphBuilder graph;
    auto independent_live = details::configure_concrete_node<LiveSamplePass>(graph);
    auto background = details::configure_concrete_node<BackgroundRegionSource>(graph);
    auto early = details::configure_concrete_node<StatefulSamplePass>(graph);
    auto early_tail = details::configure_concrete_node<StatefulSamplePass>(graph);
    auto live = details::configure_concrete_node<LiveSamplePass>(graph);
    auto live_other = details::configure_concrete_node<LiveSamplePass>(graph);
    auto follows_live = details::configure_concrete_node<StatefulSamplePass>(graph);
    auto follows_indirectly = details::configure_concrete_node<StatefulSamplePass>(graph);
    early(background);
    early_tail(early);
    live(early_tail);
    live_other(early_tail);
    follows_live(live);
    follows_indirectly(follows_live);

    auto background_events = details::configure_concrete_node<TockTriggerSource>(graph);
    auto early_events = details::configure_concrete_node<PlainEventPass>(graph);
    auto live_events = details::configure_concrete_node<LiveEventPass>(graph);
    auto live_other_events = details::configure_concrete_node<LiveEventPass>(graph);
    auto follows_live_events = details::configure_concrete_node<PlainEventPass>(graph);
    early_events.connect_event_input(0, background_events.event_port());
    live_events.connect_event_input(0, early_events.event_port());
    live_other_events.connect_event_input(0, early_events.event_port());
    follows_live_events.connect_event_input(0, live_events.event_port());
    graph.outputs();

    auto plan = build_connection_analysis_plan(std::move(graph).finish(), 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    auto const& schedule = plan->schedule;
    auto runs_ahead = [&](auto const& ref) {
        return schedule.topology.regions[schedule.topology.bundle_to_region[ref.node_bundle_handle()].value()].run_ahead;
    };
    EXPECT_TRUE(runs_ahead(early));
    EXPECT_TRUE(runs_ahead(early_tail));
    EXPECT_TRUE(runs_ahead(early_events));
    EXPECT_FALSE(runs_ahead(live));
    EXPECT_FALSE(runs_ahead(independent_live));
    EXPECT_FALSE(runs_ahead(follows_live));
    EXPECT_FALSE(runs_ahead(follows_indirectly));
    EXPECT_FALSE(runs_ahead(follows_live_events));
    EXPECT_EQ(schedule.early_sample_outputs,
        (std::vector<SampleOutputChannelId>{{early_tail.node_bundle_handle(), 0, 0}}));
    EXPECT_EQ(schedule.early_event_outputs,
        (std::vector<EventOutputPortId>{{early_events.node_bundle_handle(), 0}}));
    ASSERT_LT(schedule.callback_order.early_ready_groups, schedule.callback_order.ready_groups.size());
    EXPECT_EQ(schedule.callback_order.early_execution_steps, 3u);
    for (std::size_t group = 0; group < schedule.callback_order.ready_groups.size(); ++group) {
        for (auto const region : schedule.callback_order.ready_groups[group])
            EXPECT_EQ(schedule.topology.regions[region].run_ahead, group < schedule.callback_order.early_ready_groups);
    }
    EXPECT_LT(schedule.callback_order.bundle_execution_position[early_tail.node_bundle_handle()].value(),
        schedule.callback_order.early_execution_steps);
    EXPECT_GE(schedule.callback_order.bundle_execution_position[independent_live.node_bundle_handle()].value(),
        schedule.callback_order.early_execution_steps);
}

TEST(GraphJitConnectionPlan, LiveRequirementFollowsRecordingsTockAndFeedback)
{
    using namespace iv;
    GraphBuilder graph;
    auto input = iv::programmatic::declare_input(graph, "input", {"Input"});
    auto writer = details::configure_concrete_node<PersistedSccPass>(graph);
    writer(input);
    auto reader = details::configure_concrete_node<TickRecordingReader>(graph);
    reader(writer);
    auto live_writer = details::configure_concrete_node<LiveBufferedSamplePass>(graph);
    auto live_reader = details::configure_concrete_node<TickRecordingReader>(graph);
    live_reader(live_writer);
    auto tock = details::configure_concrete_node<BackgroundSamplePass>(graph);
    tock(live_writer);
    auto follows_tock = details::configure_concrete_node<StatefulSamplePass>(graph);
    follows_tock(tock);
    auto controlled = details::configure_concrete_node<StatefulSamplePass>(graph);
    auto downstream = details::configure_concrete_node<StatefulSamplePass>(graph);
    downstream(controlled);
    auto feedback_head = details::configure_concrete_node<StatefulSamplePass>(graph);
    auto feedback_tail = details::configure_concrete_node<LiveSamplePass>(graph);
    feedback_head(static_cast<SamplePortRef>(feedback_tail).detach(1));
    feedback_tail(feedback_head);
    graph.outputs();

    auto configured = std::move(graph).finish();
    configured.manual_controls.push_back({
        .id = {.node = {.instance_id = "controlled"}, .port_name = "in"},
        .input = {controlled.node_bundle_handle(), PortKind::sample, 0},
        .dynamic = true,
    });
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    auto const& schedule = plan->schedule;
    auto region = [&](auto const& ref) -> auto const& {
        return schedule.topology.regions[schedule.topology.bundle_to_region[ref.node_bundle_handle()].value()];
    };
    EXPECT_TRUE(region(reader).run_ahead);
    EXPECT_TRUE(region(writer).run_ahead);
    EXPECT_FALSE(region(live_writer).run_ahead);
    EXPECT_FALSE(region(live_reader).run_ahead);
    EXPECT_FALSE(region(follows_tock).run_ahead);
    EXPECT_TRUE(region(controlled).run_ahead);
    EXPECT_TRUE(region(downstream).run_ahead);
    EXPECT_TRUE(region(feedback_head).cyclic);
    EXPECT_EQ(&region(feedback_head), &region(feedback_tail));
    EXPECT_FALSE(region(feedback_head).run_ahead);
    EXPECT_TRUE(schedule.early_sample_outputs.empty());
}

TEST(GraphJitConnectionPlan, GroupsCompatibleCyclicRegionsInExecutionPhaseOrder)
{
    using namespace iv;
    GraphBuilder graph;
    auto first_head = details::configure_concrete_node<PlainSamplePass>(graph);
    auto first_tail = details::configure_concrete_node<PlainSamplePass>(graph);
    auto second_head = details::configure_concrete_node<PlainSamplePass>(graph);
    auto second_tail = details::configure_concrete_node<PlainSamplePass>(graph);
    auto const first_head_handle = first_head.node_bundle_handle();
    auto const first_tail_handle = first_tail.node_bundle_handle();
    auto const second_head_handle = second_head.node_bundle_handle();
    auto const second_tail_handle = second_tail.node_bundle_handle();

    first_head(static_cast<SamplePortRef>(first_tail).detach(1));
    first_tail(first_head);
    second_head(static_cast<SamplePortRef>(second_tail).detach(1));
    second_tail(second_head);
    graph.outputs(
        "first"_P.with_display_name("First") = first_tail,
        "second"_P.with_display_name("Second") = second_tail);

    auto configured = std::move(graph).finish();
    std::vector<std::size_t> classes(
        configured.node_bundles.size(),
        std::numeric_limits<std::size_t>::max());
    classes[first_head_handle] = 0;
    classes[second_head_handle] = 0;
    classes[first_tail_handle] = 1;
    classes[second_tail_handle] = 1;
    auto plan = build_connection_analysis_plan(
        configured, 64, std::span<std::size_t const>{classes});
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    ASSERT_EQ(plan->schedule.topology.regions.size(), 2u);
    ASSERT_EQ(plan->schedule.callback_order.ready_groups.size(), 1u);
    ASSERT_EQ(plan->schedule.callback_order.ready_groups.front().size(), 2u);
    for (auto const region_index : plan->schedule.callback_order.ready_groups.front()) {
        ASSERT_LT(region_index, plan->schedule.topology.regions.size());
        auto const& region = plan->schedule.topology.regions[region_index];
        EXPECT_TRUE(region.cyclic);
        EXPECT_TRUE(region.run_ahead);
        EXPECT_EQ(region.maximum_block_size, 1u);
        EXPECT_EQ(region.scc_feedback_latency, 1u);
        ASSERT_EQ(region.execution_order.size(), 2u);
    }

    ASSERT_TRUE(plan->schedule.callback_order.bundle_execution_position[first_head_handle]);
    ASSERT_TRUE(plan->schedule.callback_order.bundle_execution_position[second_head_handle]);
    ASSERT_TRUE(plan->schedule.callback_order.bundle_execution_position[first_tail_handle]);
    ASSERT_TRUE(plan->schedule.callback_order.bundle_execution_position[second_tail_handle]);
    EXPECT_EQ(
        *plan->schedule.callback_order.bundle_execution_position[first_head_handle], 0u);
    EXPECT_EQ(
        *plan->schedule.callback_order.bundle_execution_position[second_head_handle], 1u);
    EXPECT_EQ(
        *plan->schedule.callback_order.bundle_execution_position[first_tail_handle], 2u);
    EXPECT_EQ(
        *plan->schedule.callback_order.bundle_execution_position[second_tail_handle], 3u);
}

TEST(GraphJitConnectionPlan, FeedbackCarryIsScopedToItsCyclicRegion)
{
    using namespace iv;
    GraphBuilder graph;
    auto head = details::configure_concrete_node<PlainSamplePass>(graph);
    auto tail = details::configure_concrete_node<PlainSamplePass>(graph);
    // Lowering resolves an unauthored detach initial value to the target
    // input's neutral value before storage planning. Connection analysis
    // alone does not, so the test authors that same zero.
    head(static_cast<SamplePortRef>(tail).detach(1, Sample{0.0f}));
    tail(head);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    ASSERT_EQ(plan->schedule.topology.regions.size(), 1u);
    ASSERT_TRUE(plan->schedule.topology.regions.front().cyclic);

    // The scheduler's own SchedulePlan, not a hand-built one, must give the
    // feedback carry its region scope. Otherwise the carry silently restores
    // and commits once per one-sample slice.
    auto storage = graph_jit::detail::build_sample_storage_plan({*plan}, 64);
    ASSERT_TRUE(storage.has_value())
        << (storage ? std::string{} : storage.error());
    ASSERT_FALSE(storage->carry_operations.empty());
    for (auto const& carry : storage->carry_operations) {
        ASSERT_TRUE(carry.cyclic_region_scope);
        EXPECT_EQ(*carry.cyclic_region_scope, 0u);
    }
}

TEST(GraphJitConnectionPlan, FusesSampleConversionsAcrossASubgraphInput)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<PersistedStereoSource>(graph);
    auto const source_handle = source.node_bundle_handle();
    NodeBundleHandle sink_handle = 0;
    auto nested = graph.subgraph([&](SubgraphBuilder& boundary) {
        auto input = iv::programmatic::declare_input(boundary, "in", {"In"});
        auto sink = details::configure_concrete_node<StereoSink>(graph);
        sink_handle = sink.node_bundle_handle();
        sink(input);
        boundary.outputs();
    }, "sample-conversion-boundary");
    nested(source);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    ASSERT_EQ(plan->nodes.size(), 2u);
    ASSERT_EQ(plan->dependencies.size(), 1u);
    EXPECT_EQ(plan->dependencies.front().source_bundle, source_handle);
    EXPECT_EQ(plan->dependencies.front().target_bundle, sink_handle);

    auto const route = std::ranges::find_if(
        plan->sample_connections,
        [&](graph_jit::detail::SampleConnectionPlan const& connection) {
            return connection.target_port.node_bundle_handle == sink_handle;
        });
    ASSERT_NE(route, plan->sample_connections.end());
    ASSERT_EQ(route->projection_contributions.size(), 1u);
    auto const& transform = route->projection_contributions.front().transform;
    EXPECT_EQ(transform.source_channel_count, 2u);
    EXPECT_EQ(transform.target_channel_count, 2u);
    ASSERT_EQ(transform.coefficients.size(), 4u);
    EXPECT_FLOAT_EQ(transform.coefficients[0], 0.5f);
    EXPECT_FLOAT_EQ(transform.coefficients[1], 0.5f);
    EXPECT_FLOAT_EQ(transform.coefficients[2], 0.5f);
    EXPECT_FLOAT_EQ(transform.coefficients[3], 0.5f);
}

TEST(GraphJitConnectionPlan, RepeatedModuleOutputsSumMoreSourcesThanAChannelLayout)
{
    using namespace iv;
    GraphBuilder graph;
    auto voices = graph.subgraph([&](SubgraphBuilder& boundary) {
        for (std::size_t voice = 0; voice < 17; ++voice) {
            auto source = details::configure_concrete_node<PersistedStereoSource>(graph);
            boundary.outputs(source);
        }
    }, "summed-voices");
    auto sink = details::configure_concrete_node<RealtimeSink>(graph);
    sink(voices);
    graph.outputs();
    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan) << plan.error();
    ASSERT_EQ(plan->sample_connections.size(), 1u);
    auto const& connection = plan->sample_connections.front();
    EXPECT_EQ(connection.target_port.node_bundle_handle, sink.node_bundle_handle());
    ASSERT_EQ(connection.source_channel_timings.size(), 34u);
    ASSERT_EQ(connection.projection_contributions.size(), 1u);
    auto const& transform = connection.projection_contributions.front().transform;
    EXPECT_EQ(transform.source_channel_count, 34u);
    EXPECT_EQ(transform.target_channel_count, 1u);
    ASSERT_EQ(transform.coefficients.size(), 34u);
    for (auto const coefficient : transform.coefficients)
        EXPECT_FLOAT_EQ(coefficient, .5f);
}

TEST(GraphJitConnectionPlan, ModuleInputFanInPreservesConversionsAndManualControlPolicy)
{
    using namespace iv;
    GraphBuilder graph;
    auto mono = details::configure_concrete_node<MonoSource>(graph);
    auto stereo_source = details::configure_concrete_node<PersistedStereoSource>(graph);
    auto module = graph.subgraph([&](SubgraphBuilder& boundary) {
        auto input = iv::programmatic::declare_input(boundary, "in", {"In"});
        auto sink = details::configure_concrete_node<StereoSink>(graph);
        sink(input);
        boundary.outputs();
    }, "input-fan-in");
    module(mono);
    module(stereo_source);
    graph.outputs();
    auto configured = std::move(graph).finish();
    mark_sample_wires_as_project(configured, module.node_bundle_handle());
    configured.manual_controls.push_back({
        .id = {.node = {.instance_id = "module"}, .port_name = "in"},
        .input = {module.node_bundle_handle(), PortKind::sample, 0},
        .settled_value = .25f,
    });
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan) << plan.error();
    EXPECT_TRUE(plan->manual_sample_routes.empty());
    ASSERT_EQ(plan->sample_connections.size(), 1u);
    auto const& connection = plan->sample_connections.front();
    ASSERT_EQ(connection.projection_contributions.size(), 1u);
    auto const& transform = connection.projection_contributions.front().transform;
    EXPECT_EQ(transform.source_channel_count, 3u);
    EXPECT_EQ(transform.target_channel_count, 2u);
    EXPECT_EQ(transform.coefficients, (std::vector<float>{1, .5f, .5f, 1, .5f, .5f}));

    configured.manual_controls[0].participation =
        ManualControlParticipation::participate_with_connections;
    auto combined = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(combined) << combined.error();
    ASSERT_EQ(combined->manual_sample_routes.size(), 2u);
    for (auto const& route : combined->manual_sample_routes)
        EXPECT_FLOAT_EQ(route.coefficient, 1);
    EXPECT_FALSE(combined->sample_connections.empty());

    configured.manual_controls[0].override_connections = true;
    auto overridden = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(overridden) << overridden.error();
    EXPECT_TRUE(overridden->sample_connections.empty());
    EXPECT_EQ(overridden->manual_sample_routes.size(), 2u);
}

TEST(GraphJitConnectionPlan, ExpandsTiledSampleInputsAfterSemanticConversion)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<PersistedStereoSource>(graph);
    auto tiled = details::configure_concrete_tiled_node<PlainSamplePass, stereo>(
        graph);
    auto const tiled_handle = tiled.node_bundle_handle();
    tiled(source);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto const member_span =
        configured.node_bundles.bundle(tiled_handle).tiled_members();
    std::vector<NodeBundleHandle> const members{
        member_span.begin(), member_span.end()};
    ASSERT_EQ(members.size(), 2u);
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    for (std::size_t channel = 0; channel < members.size(); ++channel) {
        auto const route = std::ranges::find_if(
            plan->sample_connections,
            [&](graph_jit::detail::SampleConnectionPlan const& connection) {
                return connection.target_port.node_bundle_handle
                    == members[channel];
            });
        ASSERT_NE(route, plan->sample_connections.end());
        ASSERT_EQ(route->projection_contributions.size(), 1u);
        auto const& transform = route->projection_contributions.front().transform;
        ASSERT_EQ(transform.coefficients.size(), 2u);
        EXPECT_FLOAT_EQ(transform.coefficients[channel], 1.0f);
        EXPECT_FLOAT_EQ(transform.coefficients[1 - channel], 0.0f);
    }
}

TEST(GraphJitConnectionPlan, ComposesEventConversionsAcrossASubgraphInput)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<BackgroundMidiSource>(graph);
    NodeBundleHandle sink_handle = 0;
    auto nested = graph.subgraph([&](SubgraphBuilder& boundary) {
        auto input = iv::programmatic::declare_event_input(boundary, "in", {"In"}, EventTypeId::boundary);
        auto sink = details::configure_concrete_node<PlainEventPass>(graph);
        sink_handle = sink.node_bundle_handle();
        sink.connect_event_input(0, input);
        boundary.outputs();
    }, "event-conversion-boundary");
    nested.connect_event_input(0, source.event_port());
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    auto const route = std::ranges::find_if(
        plan->event_connections,
        [&](graph_jit::detail::EventConnectionPlan const& connection) {
            return std::ranges::any_of(
                connection.targets,
                [&](EventInputPortId target) {
                    return target.bundle == sink_handle;
                });
        });
    ASSERT_NE(route, plan->event_connections.end());
    ASSERT_EQ(route->source_plans.size(), 1u);
    ASSERT_EQ(route->source_plans.front().conversion.step_count, 1u);
    EXPECT_EQ(
        route->source_plans.front().conversion.steps[0],
        EventConversionStepId::midi_to_boundary);
    ASSERT_EQ(route->conversion.step_count, 1u);
    EXPECT_EQ(
        route->conversion.steps[0],
        EventConversionStepId::boundary_to_trigger);
}

TEST(GraphJitConnectionPlan,
     KeepsDifferentStructuralSourceConversionsInOneEventFanIn)
{
    using namespace iv;
    GraphBuilder graph;
    NodeBundleHandle midi_source_handle = 0;
    auto midi_branch = graph.subgraph([&](SubgraphBuilder& boundary) {
        auto source = details::configure_concrete_node<TickMidiEventSource>(graph);
        midi_source_handle = source.node_bundle_handle();
        auto raw = source.event_port();
        EventPortRef converted{
            graph, EventTypeId::trigger, raw.sources()};
        boundary.event_outputs(converted);
    }, "midi-trigger-source");

    NodeBundleHandle trigger_source_handle = 0;
    auto trigger_branch = graph.subgraph([&](SubgraphBuilder& boundary) {
        auto source =
            details::configure_concrete_node<PersistedTickEventSource>(graph);
        trigger_source_handle = source.node_bundle_handle();
        boundary.event_outputs(source.event_port());
    }, "trigger-source");

    auto sink = details::configure_concrete_node<PlainEventPass>(graph);
    auto const sink_handle = sink.node_bundle_handle();
    std::array<EventPortRef, 2> sources{
        midi_branch.event_port(), trigger_branch.event_port()};
    sink.connect_event_input(
        0, EventPortRef{graph, std::span<EventPortRef const>{sources}});
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    auto const route = std::ranges::find_if(
        plan->event_connections,
        [&](graph_jit::detail::EventConnectionPlan const& connection) {
            return connection.targets
                == std::vector{EventInputPortId{sink_handle, 0}};
        });
    ASSERT_NE(route, plan->event_connections.end());
    ASSERT_EQ(route->source_plans.size(), 2u);
    EXPECT_EQ(route->source_type, EventTypeId::trigger);
    EXPECT_EQ(route->conversion.step_count, 0u);
    EXPECT_EQ(route->source_plans[0].source.bundle, midi_source_handle);
    EXPECT_EQ(route->source_plans[0].source_type, EventTypeId::midi);
    ASSERT_EQ(route->source_plans[0].conversion.step_count, 1u);
    EXPECT_EQ(
        route->source_plans[0].conversion.steps[0],
        EventConversionStepId::midi_to_trigger);
    EXPECT_EQ(route->source_plans[1].source.bundle, trigger_source_handle);
    EXPECT_EQ(route->source_plans[1].source_type, EventTypeId::trigger);
    EXPECT_EQ(route->source_plans[1].conversion.step_count, 0u);
    ASSERT_EQ(plan->event_producer_groups.size(), 1u);
    EXPECT_EQ(
        plan->event_producer_groups.front().source_conversions.size(), 2u);
}

TEST(GraphJitConnectionPlan, EqualizesFeedForwardSamplePathsAtConvergence)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<MonoSource>(graph);
    auto latent = details::configure_concrete_node<LatentSamplePass>(graph);
    auto sink = details::configure_concrete_node<TwoInputSink>(graph);
    auto const source_handle = source.node_bundle_handle();
    auto const latent_handle = latent.node_bundle_handle();
    auto const sink_handle = sink.node_bundle_handle();

    latent(source);
    sink("fast"_P = source, "slow"_P = latent);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    auto connection_to = [&](NodeBundleHandle source_bundle,
                             std::size_t target_port)
        -> graph_jit::detail::SampleConnectionPlan const* {
        auto const found = std::ranges::find_if(
            plan->sample_connections,
            [&](graph_jit::detail::SampleConnectionPlan const& connection) {
                return connection.target_port.node_bundle_handle == sink_handle
                    && connection.target_port.port_index == target_port
                    && connection.canonical_source_port
                    && connection.canonical_source_port->node_bundle_handle
                        == source_bundle;
            });
        return found == plan->sample_connections.end() ? nullptr : &*found;
    };

    auto const* fast = connection_to(source_handle, 0);
    auto const* slow = connection_to(latent_handle, 1);
    ASSERT_NE(fast, nullptr);
    ASSERT_NE(slow, nullptr);

    // The slow path reaches the sink at 5 samples of node latency plus the
    // latent node's authored 2-sample output latency. The direct sibling must
    // therefore read seven samples behind while the slow path keeps only its
    // authored output latency.
    EXPECT_EQ(fast->source_latency, 0u);
    EXPECT_EQ(fast->read_latency, 7u);
    EXPECT_EQ(slow->source_latency, 2u);
    EXPECT_EQ(slow->read_latency, 2u);

    auto const source_group = std::ranges::find_if(
        plan->sample_producer_groups,
        [&](graph_jit::detail::SampleProducerGroupPlan const& group) {
            return !group.source_channels.empty()
                && group.source_channels.front().bundle == source_handle;
        });
    ASSERT_NE(source_group, plan->sample_producer_groups.end());
    EXPECT_EQ(source_group->storage_requirements.retained_frames, 7u);
    ASSERT_FALSE(source_group->external_boundary);
    EXPECT_EQ(
        iv::choose_sample_connection_storage_plan(
            source_group->storage_requirements).kind,
        RealtimeBufferStorageKind::stack_with_persistent_carry);
}

TEST(GraphJitConnectionPlan, ConstantProducerUsesImmutableStorageAcrossInputHistory)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<MonoSource>(graph);
    auto sink = details::configure_concrete_node<TimedSamplePass>(graph);
    auto const source_handle = source.node_bundle_handle();
    auto const sink_handle = sink.node_bundle_handle();
    sink(source);
    graph.outputs();

    auto configured = std::move(graph).finish();
    std::array callback_elision_candidates{source_handle};
    auto connections = build_connection_analysis_plan(
        configured, 64, {}, callback_elision_candidates);
    ASSERT_TRUE(connections.has_value())
        << (connections ? std::string{} : connections.error());
    ASSERT_EQ(connections->sample_connections.size(), 1u);
    ASSERT_EQ(
        connections->schedule.topology.callback_elided.size(),
        configured.node_bundles.size());
    EXPECT_EQ(connections->schedule.topology.callback_elided[source_handle], 1u);
    EXPECT_FALSE(
        connections->schedule.callback_order.bundle_execution_position[source_handle]);
    ASSERT_TRUE(connections->schedule.callback_order.bundle_execution_position[sink_handle]);
    EXPECT_EQ(
        *connections->schedule.callback_order.bundle_execution_position[sink_handle], 0u);

    auto const group = std::ranges::find_if(
        connections->sample_producer_groups,
        [&](graph_jit::detail::SampleProducerGroupPlan const& candidate) {
            return candidate.source_port
                && candidate.source_port->node_bundle_handle == source_handle;
        });
    ASSERT_NE(group, connections->sample_producer_groups.end());
    auto const group_index = static_cast<std::size_t>(std::distance(
        connections->sample_producer_groups.begin(), group));
    auto const& live = connections->schedule.callback_order.sample_producer_lifetimes.at(group_index);
    EXPECT_EQ(live.begin, 0u);
    EXPECT_EQ(live.end, 0u);
    auto const value = sample_value_bytes(Sample{0.375f});
    std::array constant_producers{
        graph_jit::detail::SampleConstantProducerRequest{
            .producer_group_index = group_index,
            .value = value,
        },
    };

    auto storage = graph_jit::detail::build_sample_storage_plan(
        {*connections},
        64,
        {},
        {},
        {},
        {},
        constant_producers);
    ASSERT_TRUE(storage.has_value())
        << (storage ? std::string{} : storage.error());
    ASSERT_TRUE(storage->producer_groups[group_index]);
    auto const representation = storage->producer_groups[group_index]
        ->canonical_representation;
    ASSERT_LT(representation, storage->representations.size());
    auto const& planned = storage->representations[representation];
    ASSERT_TRUE(planned.constant_value);
    EXPECT_EQ(*planned.constant_value, value);
    EXPECT_EQ(
        planned.transient_allocation,
        graph_jit::detail::no_sample_transient_allocation);
    EXPECT_EQ(
        planned.persistent_allocation,
        graph_jit::detail::no_sample_persistent_allocation);
    EXPECT_GE(planned.frame_capacity, 64u + 5u);
    EXPECT_TRUE(storage->transient_allocations.empty());
    EXPECT_TRUE(storage->persistent_allocations.empty());

    auto const& connection = connections->sample_connections.front();
    EXPECT_EQ(connection.target_port.node_bundle_handle, sink_handle);
    ASSERT_TRUE(storage->connection_representations.front());
    EXPECT_EQ(*storage->connection_representations.front(), representation);
}

TEST(GraphJitConnectionPlan, BackgroundConsumerKeepsStaticProducerCallbackScheduled)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<ReplayableSource>(graph);
    auto realtime = details::configure_concrete_node<TimedSamplePass>(graph);
    auto background = details::configure_concrete_node<BackgroundSamplePass>(graph);
    auto const source_handle = source.node_bundle_handle();
    realtime(source);
    background(source);
    graph.outputs();

    auto configured = std::move(graph).finish();
    std::array callback_elision_candidates{source_handle};
    auto connections = build_connection_analysis_plan(
        configured, 64, {}, callback_elision_candidates);
    ASSERT_TRUE(connections.has_value())
        << (connections ? std::string{} : connections.error());
    ASSERT_EQ(
        connections->schedule.topology.callback_elided.size(),
        configured.node_bundles.size());
    EXPECT_EQ(connections->schedule.topology.callback_elided[source_handle], 0u);
    EXPECT_TRUE(
        connections->schedule.callback_order.bundle_execution_position[source_handle]);
}

TEST(GraphJitConnectionPlan, EqualizesChannelsInsideComposedSampleInput)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<MonoSource>(graph);
    auto latent = details::configure_concrete_node<LatentSamplePass>(graph);
    auto sink = details::configure_concrete_node<StereoSink>(graph);
    auto const source_handle = source.node_bundle_handle();
    auto const latent_handle = latent.node_bundle_handle();
    auto const sink_handle = sink.node_bundle_handle();

    latent(source);
    sink(graph.tile<stereo>(source, latent));
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    auto const connection = std::ranges::find_if(
        plan->sample_connections,
        [&](graph_jit::detail::SampleConnectionPlan const& candidate) {
            return candidate.target_port.node_bundle_handle == sink_handle;
        });
    ASSERT_NE(connection, plan->sample_connections.end());
    EXPECT_FALSE(connection->canonical_source_port.has_value());
    ASSERT_EQ(connection->source_channel_timings.size(), 2u);

    auto const& fast = connection->source_channel_timings[0];
    auto const& slow = connection->source_channel_timings[1];
    EXPECT_EQ(fast.source.bundle, source_handle);
    EXPECT_EQ(slow.source.bundle, latent_handle);

    // The left channel comes directly from the zero-latency source. The right
    // channel comes from a node with 5 samples of internal latency and 2
    // samples of authored output latency. Both channels belong to one stereo
    // input connection, but they still require independent temporal reads.
    EXPECT_EQ(fast.source_latency, 0u);
    EXPECT_EQ(fast.read_latency, 7u);
    EXPECT_EQ(slow.source_latency, 2u);
    EXPECT_EQ(slow.read_latency, 2u);

    // The scalar is only a conservative compatibility value for the current
    // whole-port storage planner. Storage channel composition must consume
    // the per-channel timings above instead of applying this value uniformly.
    EXPECT_EQ(connection->source_latency, 2u);
    EXPECT_EQ(connection->read_latency, 7u);

    auto const source_group = std::ranges::find_if(
        plan->sample_producer_groups,
        [&](graph_jit::detail::SampleProducerGroupPlan const& group) {
            return group.source_port
                && group.source_port->node_bundle_handle == source_handle;
        });
    auto const latent_group = std::ranges::find_if(
        plan->sample_producer_groups,
        [&](graph_jit::detail::SampleProducerGroupPlan const& group) {
            return group.source_port
                && group.source_port->node_bundle_handle == latent_handle;
        });
    ASSERT_NE(source_group, plan->sample_producer_groups.end());
    ASSERT_NE(latent_group, plan->sample_producer_groups.end());
    EXPECT_EQ(source_group->storage_requirements.retained_frames, 7u);
    EXPECT_EQ(latent_group->storage_requirements.retained_frames, 2u);

    auto storage = graph_jit::detail::build_sample_storage_plan({*plan}, 64);
    ASSERT_TRUE(storage.has_value())
        << (storage ? std::string{} : storage.error());
    EXPECT_TRUE(storage->compositions.empty());
    auto const connection_index = static_cast<std::size_t>(std::distance(
        plan->sample_connections.begin(), connection));
    ASSERT_LT(connection_index, storage->connection_representations.size());
    ASSERT_LT(connection_index, storage->connection_channel_bindings.size());
    EXPECT_FALSE(storage->connection_representations[connection_index].has_value());
    ASSERT_TRUE(storage->connection_channel_bindings[connection_index].has_value());

    auto const& aliases =
        *storage->connection_channel_bindings[connection_index];
    ASSERT_EQ(aliases.size(), 2u);
    auto const source_group_index = static_cast<std::size_t>(std::distance(
        plan->sample_producer_groups.begin(), source_group));
    auto const latent_group_index = static_cast<std::size_t>(std::distance(
        plan->sample_producer_groups.begin(), latent_group));
    ASSERT_TRUE(storage->producer_groups[source_group_index].has_value());
    ASSERT_TRUE(storage->producer_groups[latent_group_index].has_value());
    EXPECT_EQ(
        aliases[0].representation,
        storage->producer_groups[source_group_index]->canonical_representation);
    EXPECT_EQ(aliases[0].representation_channel, 0u);
    EXPECT_EQ(aliases[0].frame_delay, 7u);
    EXPECT_EQ(
        aliases[1].representation,
        storage->producer_groups[latent_group_index]->canonical_representation);
    EXPECT_EQ(aliases[1].representation_channel, 0u);
    EXPECT_EQ(aliases[1].frame_delay, 2u);

    ASSERT_LT(sink_handle, plan->schedule.callback_order.bundle_execution_position.size());
    ASSERT_TRUE(plan->schedule.callback_order.bundle_execution_position[sink_handle].has_value());
    auto const sink_position =
        *plan->schedule.callback_order.bundle_execution_position[sink_handle];
    EXPECT_GE(
        storage->representations[aliases[0].representation].live_interval.end,
        sink_position);
    EXPECT_GE(
        storage->representations[aliases[1].representation].live_interval.end,
        sink_position);
}

TEST(GraphJitConnectionPlan, PropagatesAlignedLatencyAcrossMultipleConvergences)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<MonoSource>(graph);
    auto first_slow = details::configure_concrete_node<LatentSamplePass>(graph);
    auto first_join = details::configure_concrete_node<LatentTwoInputPass>(graph);
    auto second_path = details::configure_concrete_node<MediumLatencySamplePass>(graph);
    auto sink = details::configure_concrete_node<TwoInputSink>(graph);

    auto const source_handle = source.node_bundle_handle();
    auto const first_slow_handle = first_slow.node_bundle_handle();
    auto const first_join_handle = first_join.node_bundle_handle();
    auto const second_path_handle = second_path.node_bundle_handle();
    auto const sink_handle = sink.node_bundle_handle();

    first_slow(source);
    first_join("fast"_P = source, "slow"_P = first_slow);
    second_path(source);
    sink("fast"_P = second_path, "slow"_P = first_join);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    auto connection_to = [&](NodeBundleHandle target_bundle,
                             std::size_t target_port,
                             NodeBundleHandle source_bundle)
        -> graph_jit::detail::SampleConnectionPlan const* {
        auto const found = std::ranges::find_if(
            plan->sample_connections,
            [&](graph_jit::detail::SampleConnectionPlan const& connection) {
                return connection.target_port.node_bundle_handle == target_bundle
                    && connection.target_port.port_index == target_port
                    && connection.canonical_source_port
                    && connection.canonical_source_port->node_bundle_handle
                        == source_bundle;
            });
        return found == plan->sample_connections.end() ? nullptr : &*found;
    };

    auto const* first_fast = connection_to(first_join_handle, 0, source_handle);
    auto const* first_slow_connection =
        connection_to(first_join_handle, 1, first_slow_handle);
    auto const* second_fast = connection_to(sink_handle, 0, second_path_handle);
    auto const* second_slow = connection_to(sink_handle, 1, first_join_handle);
    ASSERT_NE(first_fast, nullptr);
    ASSERT_NE(first_slow_connection, nullptr);
    ASSERT_NE(second_fast, nullptr);
    ASSERT_NE(second_slow, nullptr);

    // First convergence: the LatentSamplePass path arrives at 5 internal + 2
    // authored output = 7 samples, so the direct source is delayed by 7.
    EXPECT_EQ(first_fast->source_latency, 0u);
    EXPECT_EQ(first_fast->read_latency, 7u);
    EXPECT_EQ(first_slow_connection->source_latency, 2u);
    EXPECT_EQ(first_slow_connection->read_latency, 2u);

    // The aligned first join therefore starts at path latency 7, adds its own
    // 3 samples of internal latency, then its authored output contributes 4
    // more at the second convergence: 7 + 3 + 4 = 14. The independent path
    // arrives at 9 internal + 1 authored output = 10, so only that path needs
    // four additional samples of compensation. Crucially, this proves the
    // first join propagates its aligned latency rather than resetting to its
    // local internal/output latency.
    EXPECT_EQ(second_slow->source_latency, 4u);
    EXPECT_EQ(second_slow->read_latency, 4u);
    EXPECT_EQ(second_fast->source_latency, 1u);
    EXPECT_EQ(second_fast->read_latency, 5u);

    auto const second_path_group = std::ranges::find_if(
        plan->sample_producer_groups,
        [&](graph_jit::detail::SampleProducerGroupPlan const& group) {
            return !group.source_channels.empty()
                && group.source_channels.front().bundle == second_path_handle;
        });
    ASSERT_NE(second_path_group, plan->sample_producer_groups.end());
    EXPECT_EQ(second_path_group->storage_requirements.retained_frames, 5u);
    ASSERT_FALSE(second_path_group->external_boundary);
    EXPECT_EQ(
        iv::choose_sample_connection_storage_plan(
            second_path_group->storage_requirements).kind,
        RealtimeBufferStorageKind::stack_with_persistent_carry);
}

TEST(GraphJitConnectionPlan, RejectsImplicitCycles)
{
    using namespace iv;
    GraphBuilder graph;
    auto first = details::configure_concrete_node<PlainSamplePass>(graph);
    auto second = details::configure_concrete_node<PlainSamplePass>(graph);
    first(second);
    second(first);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_FALSE(plan.has_value());
    EXPECT_NE(plan.error().find("implicit cycle"), std::string::npos);

    // The effective Sample routes would be acyclic with the cable replaced.
    // The authored feedback still requires an explicit detach.
    std::vector samples(configured.connections.configured_sample_connections().begin(),
        configured.connections.configured_sample_connections().end());
    samples.front().source_owned = false;
    configured.connections = GraphBuilderConnections::from_configured_connections(
        samples, configured.connections.configured_event_connections());
    configured.manual_controls.push_back({
        .id = {.node = {.instance_id = "first"}, .port_name = "in"},
        .input = {first.node_bundle_handle(), PortKind::sample, 0},
        .settled_value = .25f,
        .dynamic = true,
        .override_connections = true,
    });
    auto ports = graph_jit::resolve_port_realization(configured);
    ASSERT_TRUE(ports);
    std::vector<GraphJitConnectionReference> feedback;
    auto overridden = graph_jit::detail::ConnectionTopology::build(
        configured, *ports, 64, {}, {}, {}, &feedback);
    ASSERT_FALSE(overridden);
    EXPECT_EQ(overridden.error(), plan.error());
    EXPECT_EQ(feedback, (std::vector<GraphJitConnectionReference>{
        {PortKind::sample, 0}, {PortKind::sample, 1}}));

    GraphBuilder event_graph;
    auto event_first = details::configure_concrete_node<PlainEventPass>(event_graph);
    auto event_second = details::configure_concrete_node<PlainEventPass>(event_graph);
    event_first.connect_event_input(0, event_second.event_port());
    event_second.connect_event_input(0, event_first.event_port());
    event_graph.outputs();

    auto event_configured = std::move(event_graph).finish();
    auto event_ports = graph_jit::resolve_port_realization(event_configured);
    ASSERT_TRUE(event_ports);
    auto event_plan = graph_jit::detail::ConnectionTopology::build(
        event_configured, *event_ports, 64, {}, {}, {}, &feedback);
    ASSERT_FALSE(event_plan.has_value());
    EXPECT_NE(event_plan.error().find("implicit cycle"), std::string::npos);
    EXPECT_EQ(feedback, (std::vector<GraphJitConnectionReference>{
        {PortKind::event, 0}, {PortKind::event, 1}}));
}

TEST(GraphJitConnectionPlan, RejectsDetachThatDoesNotBreakCycle)
{
    using namespace iv;
    GraphBuilder sample_graph;
    auto sample_source = details::configure_concrete_node<MonoSource>(sample_graph);
    auto sample_sink = details::configure_concrete_node<RealtimeSink>(sample_graph);
    sample_sink(static_cast<SamplePortRef>(sample_source).detach(5));
    sample_graph.outputs();

    auto sample_configured = std::move(sample_graph).finish();
    auto sample_plan = build_connection_analysis_plan(
        sample_configured, 64);
    ASSERT_FALSE(sample_plan.has_value());
    EXPECT_NE(
        sample_plan.error().find("breaks an acyclic dependency"),
        std::string::npos);

    GraphBuilder event_graph;
    auto event_source = details::configure_concrete_node<PlainEventPass>(event_graph);
    auto event_sink = details::configure_concrete_node<PlainEventPass>(event_graph);
    event_sink.connect_event_input(0, event_source.event_port().detach(7));
    event_graph.outputs();

    auto event_configured = std::move(event_graph).finish();
    auto event_plan = build_connection_analysis_plan(
        event_configured, 64);
    ASSERT_FALSE(event_plan.has_value());
    EXPECT_NE(
        event_plan.error().find("breaks an acyclic dependency"),
        std::string::npos);
}

TEST(GraphBuilder, RejectsRepeatedDetachOnTheSameExpression)
{
    using namespace iv;

    GraphBuilder sample_graph;
    auto sample_source =
        details::configure_concrete_node<MonoSource>(sample_graph);
    auto const detached_sample =
        static_cast<SamplePortRef>(sample_source).detach(5);
    EXPECT_THROW((void)detached_sample.detach(5), std::logic_error);
    EXPECT_THROW((void)detached_sample.detach(7), std::logic_error);

    GraphBuilder event_graph;
    auto event_source =
        details::configure_concrete_node<PlainEventPass>(event_graph);
    auto const detached_event = event_source.event_port().detach(5);
    EXPECT_THROW((void)detached_event.detach(5), std::logic_error);
    EXPECT_THROW((void)detached_event.detach(7), std::logic_error);
}

TEST(GraphJitConnectionPlan, RejectsSerialDetachesAcrossSubgraphBoundaries)
{
    using namespace iv;

    GraphBuilder sample_graph;
    auto sample_source =
        details::configure_concrete_node<MonoSource>(sample_graph);
    auto sample_subgraph = sample_graph.subgraph(
        [&](SubgraphBuilder& boundary) {
            auto input = iv::programmatic::declare_input(boundary, "in", {"In"});
            boundary.outputs(
                static_cast<SamplePortRef>(input).detach(3));
        },
        "serial-sample-detach");
    sample_subgraph(
        static_cast<SamplePortRef>(sample_source).detach(5));
    auto sample_sink =
        details::configure_concrete_node<RealtimeSink>(sample_graph);
    sample_sink(sample_subgraph);
    sample_graph.outputs();

    auto sample_configured = std::move(sample_graph).finish();
    auto sample_plan = build_connection_analysis_plan(
        sample_configured, 64);
    ASSERT_FALSE(sample_plan.has_value());
    EXPECT_NE(
        sample_plan.error().find(
            "structural sample route contains two serial detach operations"),
        std::string::npos);

    GraphBuilder event_graph;
    auto event_source =
        details::configure_concrete_node<PlainEventPass>(event_graph);
    auto event_subgraph = event_graph.subgraph(
        [&](SubgraphBuilder& boundary) {
            auto input = iv::programmatic::declare_event_input(boundary, "in", {"In"}, EventTypeId::trigger);
            boundary.event_outputs(
                static_cast<EventPortRef>(input).detach(3));
        },
        "serial-event-detach");
    event_subgraph.connect_event_input(
        0, event_source.event_port().detach(5));
    auto event_sink =
        details::configure_concrete_node<PlainEventPass>(event_graph);
    event_sink.connect_event_input(0, event_subgraph.event_port());
    event_graph.outputs();

    auto event_configured = std::move(event_graph).finish();
    auto event_plan = build_connection_analysis_plan(event_configured, 64);
    ASSERT_FALSE(event_plan.has_value());
    EXPECT_NE(
        event_plan.error().find(
            "structural event route contains two serial detach operations"),
        std::string::npos);
}

TEST(GraphJitConnectionPlan,
     RejectsOneUnnecessaryDetachInAPerSourceConnection)
{
    using namespace iv;

    GraphBuilder sample_graph;
    auto sample_state =
        details::configure_concrete_node<TimedStereoStateNode>(sample_graph);
    auto sample_acyclic =
        details::configure_concrete_node<MonoSource>(sample_graph);
    sample_state(sample_graph.tile<stereo>(
        static_cast<SamplePortRef>(sample_state[stereo::left]).detach(3),
        static_cast<SamplePortRef>(sample_acyclic).detach(7)));
    sample_graph.outputs();

    auto sample_configured = std::move(sample_graph).finish();
    auto sample_plan = build_connection_analysis_plan(
        sample_configured, 64);
    ASSERT_FALSE(sample_plan.has_value());
    EXPECT_NE(
        sample_plan.error().find("breaks an acyclic dependency"),
        std::string::npos);

    GraphBuilder event_graph;
    auto feedback_source =
        details::configure_concrete_node<PlainEventPass>(event_graph);
    auto acyclic_source =
        details::configure_concrete_node<PlainEventPass>(event_graph);
    auto target =
        details::configure_concrete_node<PlainEventPass>(event_graph);
    feedback_source.connect_event_input(0, target.event_port());
    std::array event_sources{
        feedback_source.event_port().detach(3),
        acyclic_source.event_port().detach(7),
    };
    target.connect_event_input(0, EventPortRef(event_graph, event_sources));
    event_graph.outputs();

    auto event_configured = std::move(event_graph).finish();
    auto event_plan = build_connection_analysis_plan(event_configured, 64);
    ASSERT_FALSE(event_plan.has_value());
    EXPECT_NE(
        event_plan.error().find("breaks an acyclic dependency"),
        std::string::npos);
}

TEST(GraphBuilder, StoresEventDetachOnTheTiledOutputPort)
{
    using namespace iv;
    GraphBuilder graph;
    auto tiled = details::configure_concrete_tiled_node<PlainEventPass, stereo>(
        graph);
    auto sink = details::configure_concrete_node<PlainEventPass>(graph);
    auto const sink_handle = sink.node_bundle_handle();
    sink.connect_event_input(0, tiled.event_port().detach(5));
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto const connection = std::ranges::find_if(
        configured.connections.configured_event_connections(),
        [&](ConfiguredEventConnection const& candidate) {
            return candidate.targets
                == std::vector<EventInputPortId>{{sink_handle, 0}};
        });
    ASSERT_NE(
        connection,
        configured.connections.configured_event_connections().end());
    ASSERT_EQ(connection->sources.size(), 1u);
    ASSERT_TRUE(connection->sources.front().detach.has_value());
    EXPECT_EQ(connection->sources.front().detach->loop_extra_latency, 5u);
}

TEST(GraphJitConnectionPlan, PreservesMixedDetachedAndOrdinaryTiledSources)
{
    using namespace iv;

    GraphBuilder graph;
    auto state = details::configure_concrete_node<TimedStereoStateNode>(graph);
    auto ordinary = details::configure_concrete_node<MonoSource>(graph);
    auto const state_handle = state.node_bundle_handle();
    auto const ordinary_handle = ordinary.node_bundle_handle();
    state(graph.tile<stereo>(
        static_cast<SamplePortRef>(state[stereo::left]).detach(
            3, Sample{-0.25f}),
        ordinary));
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto analysis = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(analysis.has_value())
        << (analysis ? std::string{} : analysis.error());
    auto const connection = std::ranges::find_if(
        analysis->sample_connections,
        [&](graph_jit::detail::SampleConnectionPlan const& candidate) {
            return candidate.target_port.node_bundle_handle == state_handle;
        });
    ASSERT_NE(connection, analysis->sample_connections.end());
    ASSERT_EQ(connection->routed_contributions.size(), 2u);
    EXPECT_EQ(
        std::ranges::count_if(
            connection->routed_contributions,
            [](auto const& contribution) {
                return contribution.detach.has_value();
            }),
        1u);
    EXPECT_TRUE(std::ranges::any_of(
        analysis->dependencies,
        [&](graph_jit::detail::DependencyEdgePlan const& dependency) {
            return dependency.source_bundle == ordinary_handle
                && dependency.target_bundle == state_handle;
        }));

    auto storage = graph_jit::detail::build_sample_storage_plan({*analysis}, 64);
    ASSERT_TRUE(storage.has_value())
        << (storage ? std::string{} : storage.error());
    ASSERT_EQ(storage->feedback_timelines.size(), 1u);
    ASSERT_EQ(storage->compositions.size(), 1u);
    ASSERT_TRUE(storage->compositions.front().before_execution_position);
    ASSERT_LT(state_handle, analysis->schedule.callback_order.bundle_execution_position.size());
    ASSERT_TRUE(analysis->schedule.callback_order.bundle_execution_position[state_handle]);
    EXPECT_EQ(
        *storage->compositions.front().before_execution_position,
        *analysis->schedule.callback_order.bundle_execution_position[state_handle]);
}

TEST(GraphJitConnectionPlan, PreservesDifferentDetachLatenciesPerTiledChannel)
{
    using namespace iv;

    GraphBuilder graph;
    auto state = details::configure_concrete_node<TimedStereoStateNode>(graph);
    auto const state_handle = state.node_bundle_handle();
    state(graph.tile<stereo>(
        static_cast<SamplePortRef>(state[stereo::left]).detach(
            3, Sample{-0.25f}),
        static_cast<SamplePortRef>(state[stereo::right]).detach(
            7, Sample{0.5f})));
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto analysis = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(analysis.has_value())
        << (analysis ? std::string{} : analysis.error());
    auto const connection = std::ranges::find_if(
        analysis->sample_connections,
        [&](graph_jit::detail::SampleConnectionPlan const& candidate) {
            return candidate.target_port.node_bundle_handle == state_handle;
        });
    ASSERT_NE(connection, analysis->sample_connections.end());
    ASSERT_EQ(connection->routed_contributions.size(), 2u);
    std::vector<std::size_t> detach_latencies;
    for (auto const& contribution : connection->routed_contributions) {
        ASSERT_TRUE(contribution.detach.has_value());
        detach_latencies.push_back(
            contribution.detach->loop_extra_latency);
    }
    std::ranges::sort(detach_latencies);
    EXPECT_EQ(detach_latencies, (std::vector<std::size_t>{3u, 7u}));

    auto const region = analysis->schedule.topology.bundle_to_region[state_handle];
    ASSERT_TRUE(region.has_value());
    ASSERT_LT(*region, analysis->schedule.topology.regions.size());
    EXPECT_EQ(analysis->schedule.topology.regions[*region].maximum_block_size, 2u);

    auto storage = graph_jit::detail::build_sample_storage_plan({*analysis}, 64);
    ASSERT_TRUE(storage.has_value())
        << (storage ? std::string{} : storage.error());
    ASSERT_EQ(storage->feedback_timelines.size(), 2u);
    std::vector<std::size_t> timeline_latencies;
    for (auto const& timeline : storage->feedback_timelines)
        timeline_latencies.push_back(timeline.loop_extra_latency);
    std::ranges::sort(timeline_latencies);
    EXPECT_EQ(timeline_latencies, (std::vector<std::size_t>{3u, 7u}));
}

TEST(GraphJitConnectionPlan, RejectsBackgroundEdgesInWholeSemanticScc)
{
    using namespace iv;
    GraphBuilder sample_graph;
    auto sample_first =
        details::configure_concrete_node<BackgroundSamplePass>(sample_graph);
    auto sample_second =
        details::configure_concrete_node<BackgroundSamplePass>(sample_graph);
    sample_first(sample_second);
    sample_second(static_cast<SamplePortRef>(sample_first).detach(5));
    sample_graph.outputs();

    auto sample_configured = std::move(sample_graph).finish();
    auto sample_plan = build_connection_analysis_plan(
        sample_configured, 64);
    ASSERT_FALSE(sample_plan.has_value());
    EXPECT_NE(sample_plan.error().find("background sample connection"),
        std::string::npos);
    EXPECT_NE(sample_plan.error().find("semantic SCC"), std::string::npos);

    GraphBuilder event_graph;
    auto event_first =
        details::configure_concrete_node<BackgroundEventPass>(event_graph);
    auto event_second =
        details::configure_concrete_node<BackgroundEventPass>(event_graph);
    event_first.connect_event_input(0, event_second.event_port());
    event_second.connect_event_input(0, event_first.event_port().detach(7));
    event_graph.outputs();

    auto event_configured = std::move(event_graph).finish();
    auto event_ports = graph_jit::resolve_port_realization(event_configured);
    ASSERT_TRUE(event_ports);
    std::vector<GraphJitConnectionReference> feedback;
    auto event_plan = graph_jit::detail::ConnectionTopology::build(
        event_configured, *event_ports, 64, {}, {}, {}, &feedback);
    ASSERT_FALSE(event_plan.has_value());
    EXPECT_NE(event_plan.error().find("background event connection"),
        std::string::npos);
    EXPECT_NE(event_plan.error().find("semantic SCC"), std::string::npos);
    EXPECT_EQ(feedback, (std::vector<GraphJitConnectionReference>{
        {PortKind::event, 0}, {PortKind::event, 1}}));
}

TEST(GraphJitConnectionPlan, ReportsFeedbackThroughModulePortsWithoutMarkingIngressOrFanout)
{
    using namespace iv;
    GraphBuilder graph;
    auto outside = details::configure_concrete_node<BackgroundSamplePass>(graph);
    auto source = details::configure_concrete_node<BackgroundSamplePass>(graph);
    auto sink = details::configure_concrete_node<BackgroundSamplePass>(graph);
    auto module = graph.subgraph([&](SubgraphBuilder& boundary) {
        auto input = iv::programmatic::declare_input(boundary, "in", {"In"});
        auto inside = details::configure_concrete_node<BackgroundSamplePass>(graph);
        inside(input);
        boundary.outputs(inside);
    });
    module(outside);
    outside(module);
    module(source);
    sink(module);
    graph.outputs();
    auto configured = std::move(graph).finish();
    ASSERT_EQ(configured.connections.sample_connection_count(), 6u);
    auto ports = graph_jit::resolve_port_realization(configured);
    ASSERT_TRUE(ports);
    std::vector<GraphJitConnectionReference> feedback;
    auto topology = graph_jit::detail::ConnectionTopology::build(configured, *ports, 64, {}, {}, {}, &feedback);
    ASSERT_FALSE(topology);
    EXPECT_NE(topology.error().find("semantic SCC"), std::string::npos);
    EXPECT_EQ(feedback, (std::vector<GraphJitConnectionReference>{
        {PortKind::sample, 0}, {PortKind::sample, 1}, {PortKind::sample, 2}, {PortKind::sample, 3}}));
}

TEST(GraphJitConnectionPlan, RejectsBackgroundSemanticSelfLoop)
{
    using namespace iv;
    GraphBuilder graph;
    auto node = details::configure_concrete_node<BackgroundSamplePass>(graph);
    node(static_cast<SamplePortRef>(node).detach(3));
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_FALSE(plan.has_value());
    EXPECT_NE(plan.error().find("background sample connection"),
        std::string::npos);
    EXPECT_NE(plan.error().find("semantic SCC"), std::string::npos);
}

TEST(GraphJitConnectionPlan, AllowsRealtimeSccToExposePersistedDataToBackground)
{
    using namespace iv;
    GraphBuilder graph;
    auto first = details::configure_concrete_node<PersistedSccPass>(graph);
    auto second = details::configure_concrete_node<PlainSamplePass>(graph);
    auto background_sink = details::configure_concrete_node<BackgroundSink>(graph);
    auto const first_handle = first.node_bundle_handle();
    auto const second_handle = second.node_bundle_handle();
    auto const background_sink_handle = background_sink.node_bundle_handle();
    first(second);
    second(first["out"].detach(5));
    background_sink(first["out"]);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    EXPECT_TRUE(std::ranges::any_of(
        plan->sample_connections,
        [](graph_jit::detail::SampleConnectionPlan const& connection) {
            return std::ranges::any_of(
                connection.source_channel_timings,
                [](graph_jit::detail::SampleSourceChannelTimingPlan const& source) {
                    return source.delivery
                        == graph_jit::PlannedDeliveryMechanism::persisted_tick_to_random_access;
                });
        }));
    ASSERT_TRUE(plan->background.bundle_to_semantic_node[first_handle]);
    ASSERT_TRUE(plan->background.bundle_to_semantic_node[second_handle]);
    ASSERT_TRUE(plan->background.bundle_to_semantic_node[background_sink_handle]);
    auto const first_semantic =
        *plan->background.bundle_to_semantic_node[first_handle];
    auto const second_semantic =
        *plan->background.bundle_to_semantic_node[second_handle];
    auto const sink_semantic =
        *plan->background.bundle_to_semantic_node[background_sink_handle];
    EXPECT_EQ(
        plan->background.semantic_nodes[first_semantic].scc,
        plan->background.semantic_nodes[second_semantic].scc);
    EXPECT_NE(
        plan->background.semantic_nodes[first_semantic].scc,
        plan->background.semantic_nodes[sink_semantic].scc);
    EXPECT_LT(
        plan->background.semantic_nodes[first_semantic].scc,
        plan->background.semantic_nodes[sink_semantic].scc);
    EXPECT_TRUE(plan->background.semantic_sccs[
        plan->background.semantic_nodes[first_semantic].scc].cyclic);
}

TEST(GraphJitConnectionPlan, DerivesSampleDetachExecutionRegion)
{
    using namespace iv;
    GraphBuilder graph;
    auto first = details::configure_concrete_node<PlainSamplePass>(graph);
    auto second = details::configure_concrete_node<NeutralSamplePass>(graph);
    auto const first_handle = first.node_bundle_handle();
    auto const second_handle = second.node_bundle_handle();
    first(second);
    second(static_cast<SamplePortRef>(first).detach(6));
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    auto const detached = std::ranges::find_if(
        plan->sample_connections,
        [](graph_jit::detail::SampleConnectionPlan const& connection) { return connection.detach.has_value(); });
    ASSERT_NE(detached, plan->sample_connections.end());
    EXPECT_EQ(
        std::ranges::count_if(
            plan->sample_connections,
            [](graph_jit::detail::SampleConnectionPlan const& connection) { return connection.detach.has_value(); }),
        1);
    ASSERT_TRUE(detached->detach.has_value());
    EXPECT_EQ(detached->detach->loop_extra_latency, 6u);
    EXPECT_FALSE(detached->detach->initial_value_override.has_value());
    // Type-owned neutral bytes require the target node implementation and are
    // materialized during lowering, after connection analysis has selected the
    // resolved value geometry.
    EXPECT_FALSE(detached->detach_initial_value.has_value());
    ASSERT_TRUE(detached->detach_region.has_value());
    ASSERT_LT(*detached->detach_region, plan->schedule.topology.regions.size());
    auto const& region = plan->schedule.topology.regions[*detached->detach_region];
    EXPECT_TRUE(region.cyclic);
    EXPECT_EQ(region.maximum_block_size, 4u);
    EXPECT_EQ(region.scc_feedback_latency, 4u);
    ASSERT_EQ(region.nodes.size(), 2u);
    EXPECT_TRUE(std::ranges::contains(region.nodes, first_handle));
    EXPECT_TRUE(std::ranges::contains(region.nodes, second_handle));

    auto const position = [&](NodeBundleHandle bundle) {
        auto const found = std::ranges::find(region.execution_order, bundle);
        EXPECT_NE(found, region.execution_order.end());
        return static_cast<std::size_t>(
            std::distance(region.execution_order.begin(), found));
    };
    EXPECT_LT(position(second_handle), position(first_handle));
}

TEST(GraphJitConnectionPlan, RetainsPersistedCaptureSccInvocationBounds)
{
    using namespace iv;
    GraphBuilder graph;
    auto persisted = details::configure_concrete_node<PersistedTickPass>(graph);
    auto ordinary = details::configure_concrete_node<PlainSamplePass>(graph);
    auto const persisted_handle = persisted.node_bundle_handle();
    persisted(ordinary);
    ordinary(static_cast<SamplePortRef>(persisted).detach(6));
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    ASSERT_LT(persisted_handle, plan->schedule.topology.bundle_to_region.size());
    ASSERT_TRUE(plan->schedule.topology.bundle_to_region[persisted_handle]);
    auto const& region = plan->schedule.topology.regions[
        *plan->schedule.topology.bundle_to_region[persisted_handle]];
    ASSERT_TRUE(region.cyclic);
    EXPECT_EQ(region.maximum_block_size, 4u);

    ASSERT_LT(
        persisted_handle,
        plan->background.bundle_to_background_node.size());
    ASSERT_TRUE(
        plan->background.bundle_to_background_node[persisted_handle]);
    auto const node =
        *plan->background.bundle_to_background_node[persisted_handle];
    ASSERT_LT(node, plan->background.tick_runtime.nodes.size());
    auto const& invocation = plan->background.tick_runtime.nodes[node];
    ASSERT_EQ(invocation.sample_capture_count, 1u);
    ASSERT_LT(
        invocation.sample_capture_begin,
        plan->background.tick_runtime.sample_captures.size());
    auto const& capture = plan->background.tick_runtime.sample_captures[
        invocation.sample_capture_begin];
    EXPECT_EQ(capture.maximum_block_size, 4u);
    EXPECT_EQ(capture.maximum_invocations_per_callback, 16u);
}

TEST(GraphJitConnectionPlan, SampleDetachInitialValueOverrideWins)
{
    using namespace iv;
    GraphBuilder graph;
    auto first = details::configure_concrete_node<PlainSamplePass>(graph);
    auto second = details::configure_concrete_node<NeutralSamplePass>(graph);
    first(second);
    second(static_cast<SamplePortRef>(first).detach(6, Sample{-0.625f}));
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    auto const detached = std::ranges::find_if(
        plan->sample_connections,
        [](graph_jit::detail::SampleConnectionPlan const& connection) { return connection.detach.has_value(); });
    ASSERT_NE(detached, plan->sample_connections.end());
    ASSERT_TRUE(detached->detach.has_value());
    ASSERT_TRUE(detached->detach->initial_value_override.has_value());
    EXPECT_FLOAT_EQ(
        static_cast<float>(*detached->detach->initial_value_override), -0.625f);
    ASSERT_TRUE(detached->detach_initial_value.has_value());
    ASSERT_EQ(detached->detach_initial_value->size(), sizeof(Sample));
    Sample detached_initial_value{};
    std::memcpy(
        &detached_initial_value,
        detached->detach_initial_value->data(),
        sizeof(detached_initial_value));
    EXPECT_FLOAT_EQ(static_cast<float>(detached_initial_value), -0.625f);
}

TEST(GraphJitConnectionPlan, DerivesEventDetachExecutionRegion)
{
    using namespace iv;
    GraphBuilder graph;
    auto first = details::configure_concrete_node<PlainEventPass>(graph);
    auto second = details::configure_concrete_node<PlainEventPass>(graph);
    auto const first_handle = first.node_bundle_handle();
    auto const second_handle = second.node_bundle_handle();
    first.connect_event_input(0, second.event_port());
    second.connect_event_input(0, first.event_port().detach(10));
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    auto const detached = std::ranges::find_if(
        plan->event_connections,
        [](graph_jit::detail::EventConnectionPlan const& connection) { return connection.detach.has_value(); });
    ASSERT_NE(detached, plan->event_connections.end());
    EXPECT_EQ(
        std::ranges::count_if(
            plan->event_connections,
            [](graph_jit::detail::EventConnectionPlan const& connection) { return connection.detach.has_value(); }),
        1);
    EXPECT_EQ(detached->source_type, EventTypeId::trigger);
    ASSERT_TRUE(detached->detach.has_value());
    EXPECT_EQ(detached->detach->loop_extra_latency, 10u);
    ASSERT_TRUE(detached->detach_region.has_value());
    ASSERT_LT(*detached->detach_region, plan->schedule.topology.regions.size());
    auto const& region = plan->schedule.topology.regions[*detached->detach_region];
    EXPECT_TRUE(region.cyclic);
    EXPECT_EQ(region.maximum_block_size, 8u);
    EXPECT_EQ(region.scc_feedback_latency, 8u);
    ASSERT_EQ(region.nodes.size(), 2u);
    EXPECT_TRUE(std::ranges::contains(region.nodes, first_handle));
    EXPECT_TRUE(std::ranges::contains(region.nodes, second_handle));

    auto const position = [&](NodeBundleHandle bundle) {
        auto const found = std::ranges::find(region.execution_order, bundle);
        EXPECT_NE(found, region.execution_order.end());
        return static_cast<std::size_t>(
            std::distance(region.execution_order.begin(), found));
    };
    EXPECT_LT(position(second_handle), position(first_handle));
}

TEST(GraphJitConnectionPlan, PreservesMixedDetachedAndOrdinaryEventSources)
{
    using namespace iv;
    GraphBuilder graph;
    auto feedback_source =
        details::configure_concrete_node<PlainEventPass>(graph);
    auto ordinary_source =
        details::configure_concrete_node<PlainEventPass>(graph);
    auto target = details::configure_concrete_node<PlainEventPass>(graph);
    auto const feedback_handle = feedback_source.node_bundle_handle();
    auto const ordinary_handle = ordinary_source.node_bundle_handle();
    auto const target_handle = target.node_bundle_handle();
    feedback_source.connect_event_input(0, target.event_port());
    std::array sources{
        feedback_source.event_port().detach(3),
        ordinary_source.event_port(),
    };
    target.connect_event_input(0, EventPortRef(graph, sources));
    graph.outputs();

    auto configured = std::move(graph).finish();

    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    auto const mixed = std::ranges::find_if(
        plan->event_connections,
        [&](graph_jit::detail::EventConnectionPlan const& connection) {
            return connection.targets
                    == std::vector<EventInputPortId>{{target_handle, 0}}
                && connection.sources.size() == 2;
        });
    ASSERT_NE(mixed, plan->event_connections.end());
    EXPECT_TRUE(mixed->requires_source_composition);
    EXPECT_FALSE(mixed->detach.has_value());
    ASSERT_EQ(mixed->source_plans.size(), 2u);
    EXPECT_EQ(mixed->source_plans[0].source.bundle, feedback_handle);
    ASSERT_TRUE(mixed->source_plans[0].detach.has_value());
    EXPECT_EQ(mixed->source_plans[0].detach->loop_extra_latency, 3u);
    ASSERT_TRUE(mixed->source_plans[0].detach_region.has_value());
    EXPECT_EQ(mixed->source_plans[1].source.bundle, ordinary_handle);
    EXPECT_FALSE(mixed->source_plans[1].detach.has_value());
    auto const region = *mixed->source_plans[0].detach_region;
    ASSERT_LT(region, plan->schedule.topology.regions.size());
    EXPECT_TRUE(plan->schedule.topology.regions[region].cyclic);
    EXPECT_EQ(plan->schedule.topology.regions[region].maximum_block_size, 2u);
}

TEST(GraphJitConnectionPlan, PreservesDifferentEventDetachLatenciesPerSource)
{
    using namespace iv;
    GraphBuilder graph;
    auto first_source =
        details::configure_concrete_node<PlainEventPass>(graph);
    auto second_source =
        details::configure_concrete_node<PlainEventPass>(graph);
    auto target = details::configure_concrete_node<PlainEventPass>(graph);
    auto const target_handle = target.node_bundle_handle();
    first_source.connect_event_input(0, target.event_port());
    second_source.connect_event_input(0, target.event_port());
    std::array sources{
        first_source.event_port().detach(3),
        second_source.event_port().detach(7),
    };
    target.connect_event_input(0, EventPortRef(graph, sources));
    graph.outputs();

    auto configured = std::move(graph).finish();

    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    auto const detached = std::ranges::find_if(
        plan->event_connections,
        [&](graph_jit::detail::EventConnectionPlan const& connection) {
            return connection.targets
                    == std::vector<EventInputPortId>{{target_handle, 0}}
                && connection.sources.size() == 2;
        });
    ASSERT_NE(detached, plan->event_connections.end());
    EXPECT_TRUE(detached->requires_source_composition);
    EXPECT_FALSE(detached->detach.has_value());
    ASSERT_EQ(detached->source_plans.size(), 2u);
    ASSERT_TRUE(detached->source_plans[0].detach.has_value());
    ASSERT_TRUE(detached->source_plans[1].detach.has_value());
    EXPECT_EQ(
        detached->source_plans[0].detach->loop_extra_latency, 3u);
    EXPECT_EQ(
        detached->source_plans[1].detach->loop_extra_latency, 7u);
    ASSERT_TRUE(detached->source_plans[0].detach_region.has_value());
    ASSERT_TRUE(detached->source_plans[1].detach_region.has_value());
    EXPECT_EQ(
        detached->source_plans[0].detach_region,
        detached->source_plans[1].detach_region);
    auto const region = *detached->source_plans[0].detach_region;
    ASSERT_LT(region, plan->schedule.topology.regions.size());
    EXPECT_TRUE(plan->schedule.topology.regions[region].cyclic);
    EXPECT_EQ(plan->schedule.topology.regions[region].maximum_block_size, 2u);
}

TEST(GraphJitConnectionPlan, SimpleRealtimeSampleEdgeChoosesDirect)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<MonoSource>(graph);
    auto sink = details::configure_concrete_node<RealtimeSink>(graph);
    sink(source);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    EXPECT_TRUE(std::ranges::all_of(
        plan->nodes,
        [](graph_jit::detail::PlannedGraphNode const& node) {
            return !node.stable_identity.has_value();
        }));

    ASSERT_EQ(plan->sample_connections.size(), 1u);
    EXPECT_FALSE(plan->sample_connections[0].requires_conversion);
    EXPECT_FALSE(plan->sample_connections[0].requires_block_materialization);
    ASSERT_EQ(plan->sample_producer_groups.size(), 1u);
    auto const& group = plan->sample_producer_groups[0];
    EXPECT_EQ(group.storage_requirements.retained_frames, 0u);
    ASSERT_FALSE(group.external_boundary);
    auto const& connections = *plan;
    auto initial = graph_jit::detail::build_sample_storage_plan({connections}, 64);
    ASSERT_TRUE(initial) << initial.error();
    ASSERT_TRUE(initial->producer_groups.at(0));
    EXPECT_EQ(
        initial->producer_groups[0]->storage_plan.kind,
        RealtimeBufferStorageKind::transient_stack);

    // Stack pressure changes storage placement for the same schedule.
    auto pressured = graph_jit::detail::build_sample_storage_plan(
        {connections}, 64, {}, {},
        RealtimeStorageCostModel{.stack_footprint_byte_weight = 4});
    ASSERT_TRUE(pressured) << pressured.error();
    ASSERT_TRUE(pressured->producer_groups.at(0));
    EXPECT_EQ(
        pressured->producer_groups[0]->storage_plan.kind,
        RealtimeBufferStorageKind::full_node_storage);
    EXPECT_LT(pressured->transient_arena_size, initial->transient_arena_size);

    auto restored = graph_jit::detail::build_sample_storage_plan({connections}, 64);
    ASSERT_TRUE(restored) << restored.error();
    ASSERT_TRUE(restored->producer_groups.at(0));
    EXPECT_EQ(
        restored->producer_groups[0]->storage_plan.kind,
        RealtimeBufferStorageKind::transient_stack);
    EXPECT_EQ(restored->transient_arena_size, initial->transient_arena_size);
}

TEST(GraphJitConnectionPlan, PartitionsOverlappingSamplePortUsesIntoPortAtoms)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<PersistedStereoSource>(graph);
    auto sequential = details::configure_concrete_node<RealtimeSink>(graph);
    auto random_access = details::configure_concrete_node<BackgroundSink>(graph);
    auto const source_handle = source.node_bundle_handle();
    auto const random_access_handle = random_access.node_bundle_handle();
    sequential(source[stereo::left]);
    random_access(source[stereo::right]);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    auto const& subsets = plan->background.sample_source_subsets;
    ASSERT_EQ(subsets.size(), 2u);
    auto const atom_for_channel = [&](std::size_t channel)
        -> graph_jit::SampleSourcePortSubsetPlan const* {
        auto const found = std::ranges::find_if(
            subsets,
            [&](graph_jit::SampleSourcePortSubsetPlan const& subset) {
                return subset.port.node_bundle_handle == source_handle
                    && subset.channels.size() == 1
                    && subset.channels.front().channel == channel;
            });
        return found == subsets.end() ? nullptr : &*found;
    };
    auto const* left = atom_for_channel(stereo::left.channel_index);
    auto const* right = atom_for_channel(stereo::right.channel_index);
    ASSERT_NE(left, nullptr);
    ASSERT_NE(right, nullptr);
    EXPECT_EQ(left->source_layout.sample_layout,
        SampleStreamLayout::interleaved);
    EXPECT_EQ(right->source_layout.sample_layout,
        SampleStreamLayout::interleaved);
    EXPECT_TRUE(left->storage.current_tick);
    EXPECT_FALSE(right->storage.current_tick);
    EXPECT_TRUE(left->storage.capture);
    EXPECT_TRUE(right->storage.capture);
    EXPECT_TRUE(left->storage.persisted_data);
    EXPECT_TRUE(right->storage.persisted_data);
    EXPECT_EQ(left->connection_indices.size(), 1u);
    EXPECT_EQ(right->connection_indices.size(), 1u);
    EXPECT_NE(left->connection_indices, right->connection_indices);

    auto const random_access_connection = std::ranges::find_if(
        plan->sample_connections,
        [&](graph_jit::detail::SampleConnectionPlan const& connection) {
            return connection.target_port.node_bundle_handle
                == random_access_handle;
        });
    ASSERT_NE(random_access_connection, plan->sample_connections.end());
    // This connection selects one channel from a stereo output, so it is not
    // a canonical whole-port source. The source subset above remains the
    // authoritative source-layout fact.
    EXPECT_FALSE(random_access_connection->canonical_source_layout.has_value());
    EXPECT_EQ(
        random_access_connection->target_layout.sample_layout,
        SampleStreamLayout::planar);
    EXPECT_TRUE(random_access_connection->requires_conversion);

    ASSERT_EQ(plan->sample_producer_groups.size(), 1u);
    EXPECT_EQ(plan->sample_producer_groups.front().source_atom_indices.size(), 2u);
    ASSERT_EQ(plan->background.connections.size(), 1u);
    ASSERT_EQ(plan->background.connections.front().source_subsets.size(), 1u);
    EXPECT_EQ(
        plan->background.connections.front().source_subsets.front(),
        static_cast<graph_jit::PortSubsetIndex>(
            right - subsets.data()));

    auto const& storage = plan->background.storage;
    ASSERT_EQ(storage.sample_source_storage.size(), subsets.size());
    auto const left_index = static_cast<graph_jit::PortSubsetIndex>(
        left - subsets.data());
    auto const right_index = static_cast<graph_jit::PortSubsetIndex>(
        right - subsets.data());
    auto canonical_for = [&](graph_jit::PortSubsetIndex subset) {
        return std::ranges::find_if(
            storage.sample_source_storage[subset],
            [&](graph_jit::PortStorageIndex port_index) {
                return storage.ports[port_index].storage
                    == graph_jit::PortStorageKind::
                        persisted_data;
            });
    };
    auto const left_canonical = canonical_for(left_index);
    auto const right_canonical = canonical_for(right_index);
    ASSERT_NE(
        left_canonical,
        storage.sample_source_storage[left_index].end());
    ASSERT_NE(
        right_canonical,
        storage.sample_source_storage[right_index].end());
    EXPECT_EQ(*left_canonical, *right_canonical);
    EXPECT_EQ(
        storage.ports[*left_canonical].sample_channels,
        (std::vector<std::size_t>{0, 1}));
}

TEST(GraphJitConnectionPlan, ConversionUsesTransientMaterialization)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<MonoSource>(graph);
    auto sink = details::configure_concrete_node<StereoSink>(graph);
    auto const source_handle = source.node_bundle_handle();
    auto const sink_handle = sink.node_bundle_handle();
    sink(source);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 128);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    ASSERT_EQ(plan->sample_connections.size(), 1u);
    EXPECT_TRUE(plan->sample_connections[0].requires_conversion);
    EXPECT_EQ(plan->sample_connections[0].source_type, ChannelTypeId::mono);
    EXPECT_EQ(plan->sample_connections[0].target_type, ChannelTypeId::stereo);

    ASSERT_EQ(plan->sample_producer_groups.size(), 1u);
    auto const& group = plan->sample_producer_groups[0];
    EXPECT_EQ(group.storage_requirements.retained_frames, 0u);
    ASSERT_FALSE(group.external_boundary);
    EXPECT_EQ(
        iv::choose_sample_connection_storage_plan(
            group.storage_requirements).kind,
        RealtimeBufferStorageKind::transient_stack);

    EXPECT_EQ(group.storage_requirements.current_block_frames, 128u);
    ASSERT_TRUE(plan->schedule.callback_order.bundle_execution_position[source_handle]);
    ASSERT_TRUE(plan->schedule.callback_order.bundle_execution_position[sink_handle]);
    auto const& live = plan->schedule.callback_order.sample_producer_lifetimes.at(0);
    EXPECT_EQ(
        live.begin,
        *plan->schedule.callback_order.bundle_execution_position[source_handle]);
    EXPECT_EQ(
        live.end,
        *plan->schedule.callback_order.bundle_execution_position[sink_handle]);
}

TEST(GraphJitConnectionPlan, SharesEventConversionAcrossCompatibleHistoryWindows)
{
    using namespace iv;
    using namespace iv::graph_jit::detail;
    constexpr std::size_t block_size = 64;

    GraphBuilder graph;
    auto source = details::configure_concrete_node<TickMidiEventSource>(graph);
    auto whole = details::configure_concrete_node<TriggerEventSink<0>>(graph);
    auto narrow = details::configure_concrete_node<TriggerEventSink<8>>(graph);
    auto wide = details::configure_concrete_node<TriggerEventSink<16>>(graph);
    whole.connect_event_input("in", source.event_port());
    narrow.connect_event_input("in", source.event_port());
    wide.connect_event_input("in", source.event_port());
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto realization = graph_jit::resolve_port_realization(configured);
    ASSERT_TRUE(realization) << realization.error();
    auto connections = build_connection_analysis_plan(configured, *realization, block_size);
    ASSERT_TRUE(connections) << connections.error();
    ASSERT_EQ(connections->event_connections.size(), 3u);
    ASSERT_EQ(connections->event_producer_groups.size(), 1u);

    // Event planning uses the resolved Tick callback presence and block size.
    graph_jit::NodeImplementation tick{.tick_block = "tick"};
    GraphAnalysis analysis;
    for (auto const bundle : {source.node_bundle_handle(), whole.node_bundle_handle(),
             narrow.node_bundle_handle(), wide.node_bundle_handle()}) {
        analysis.primitives.push_back({
            .bundle = {.node_bundle = bundle, .maximum_block_size = block_size},
            .implementation = &tick,
        });
    }
    auto ports = plan_event_ports(
        configured, block_size, analysis, *connections, *realization, {});
    ASSERT_TRUE(ports) << ports.error();
    ASSERT_EQ(ports->materializations.size(), 2u);

    auto const whole_storage = ports->primitives[1].inputs[0].storage;
    auto const narrow_storage = ports->primitives[2].inputs[0].storage;
    auto const wide_storage = ports->primitives[3].inputs[0].storage;
    ASSERT_TRUE(whole_storage);
    ASSERT_TRUE(wide_storage);
    EXPECT_NE(whole_storage, wide_storage);
    EXPECT_EQ(narrow_storage, wide_storage);

    auto const windowed = std::ranges::find_if(
        ports->materializations, &EventMaterializationPlan::select_invocation_window);
    ASSERT_NE(windowed, ports->materializations.end());
    EXPECT_EQ(windowed->target_representation, *wide_storage);
    EXPECT_EQ(windowed->history_samples, 16u);
    EXPECT_EQ(windowed->maximum_output_event_count, 20u);
}

TEST(GraphJitConnectionPlan, ExternalEventsUseBoundaryPolicy)
{
    using namespace iv;
    GraphBuilder graph;
    auto event = iv::programmatic::declare_event_input(graph, "event", {"Event"}, EventTypeId::trigger);
    graph.event_outputs("event"_F.with_display_name("Event") = event);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    ASSERT_EQ(plan->event_connections.size(), 1u);
    EXPECT_TRUE(plan->event_connections[0].external_boundary);
    ASSERT_EQ(plan->event_connections[0].deliveries.size(), 1u);
    EXPECT_EQ(
        plan->event_connections[0].deliveries[0].mechanism,
        graph_jit::PlannedDeliveryMechanism::tick_to_sequential);
    ASSERT_EQ(plan->event_producer_groups.size(), 1u);
    auto const& group = plan->event_producer_groups[0];
    EXPECT_TRUE(group.external_boundary);
}

TEST(GraphJitConnectionPlan, BlockSliceMismatchRequiresMaterialization)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<LimitedMonoSource>(graph);
    auto sink = details::configure_concrete_node<RealtimeSink>(graph);
    sink(source);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    ASSERT_EQ(plan->sample_connections.size(), 1u);
    EXPECT_TRUE(plan->sample_connections[0].requires_block_materialization);
    ASSERT_EQ(plan->sample_producer_groups.size(), 1u);
    auto const& group = plan->sample_producer_groups[0];
    ASSERT_FALSE(group.external_boundary);
    EXPECT_EQ(
        iv::choose_sample_connection_storage_plan(
            group.storage_requirements).kind,
        RealtimeBufferStorageKind::transient_stack);
}

TEST(GraphJitConnectionPlan, BackgroundConnectionsDoNotUseRealtimeStoragePolicy)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<BackgroundSource>(graph);
    auto sink = details::configure_concrete_node<BackgroundSink>(graph);
    auto const source_handle = source.node_bundle_handle();
    auto const sink_handle = sink.node_bundle_handle();
    sink(source);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    ASSERT_EQ(plan->sample_connections.size(), 1u);
    ASSERT_EQ(plan->sample_connections[0].source_channel_timings.size(), 1u);
    EXPECT_EQ(
        plan->sample_connections[0].source_channel_timings[0].delivery,
        graph_jit::PlannedDeliveryMechanism::tock_to_random_access);
    ASSERT_EQ(plan->dependencies.size(), 1u);
    EXPECT_FALSE(plan->dependencies[0].sequential_tick_dependency);
    ASSERT_EQ(plan->sample_producer_groups.size(), 1u);
    EXPECT_FALSE(plan->sample_producer_groups[0].has_realtime_connections);
    EXPECT_TRUE(plan->sample_producer_groups[0].has_background_connections);
    ASSERT_LT(source_handle, plan->schedule.callback_order.bundle_execution_position.size());
    ASSERT_LT(sink_handle, plan->schedule.callback_order.bundle_execution_position.size());
    EXPECT_FALSE(plan->schedule.callback_order.bundle_execution_position[source_handle]);
    EXPECT_TRUE(plan->schedule.callback_order.bundle_execution_position[sink_handle]);
    ASSERT_EQ(plan->background.sample_source_subsets.size(), 1u);
    EXPECT_TRUE(plan->background.sample_source_subsets.front()
        .storage.persisted_data);
    EXPECT_FALSE(plan->background.sample_source_subsets.front()
        .storage.current_tick);
    ASSERT_EQ(plan->background.requestable_outputs.size(), 1u);
    EXPECT_FALSE(plan->background.ports[
        plan->background.requestable_outputs.front()].stable_identity);
}

TEST(GraphJitConnectionPlan, RetainsCompleteBackgroundTopologyAndRetention)
{
    using namespace iv;
    GraphBuilder graph;
    auto realtime_source =
        details::configure_concrete_node<RealtimeOutputRealizationModes>(graph);
    auto source =
        details::configure_concrete_node<BackgroundOutputRealizationModes>(graph);
    auto left = details::configure_concrete_node<BackgroundSamplePass>(graph);
    auto right = details::configure_concrete_node<BackgroundSamplePass>(graph);
    auto join = details::configure_concrete_node<BackgroundTwoInputPass>(graph);
    auto const source_handle = source.node_bundle_handle();
    auto const realtime_source_handle = realtime_source.node_bundle_handle();
    _annotate_node_source_info(source.node_ref(), "source");
    _annotate_node_source_info(realtime_source.node_ref(), "realtime-source");
    _annotate_node_source_info(left.node_ref(), "left");
    _annotate_node_source_info(right.node_ref(), "right");
    _annotate_node_source_info(join.node_ref(), "join");

    left(source["background_ephemeral"]);
    right(source["background_ephemeral"]);
    join("a"_P = left, "b"_P = right);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto built = build_connection_analysis_plan(
        configured, 64);
    ASSERT_TRUE(built.has_value()) << (built ? std::string{} : built.error());
    auto const planned_source = std::ranges::find_if(
        built->nodes,
        [&](graph_jit::detail::PlannedGraphNode const& node) {
            return node.bundle == source_handle;
        });
    ASSERT_NE(planned_source, built->nodes.end());
    ASSERT_TRUE(planned_source->stable_identity);
    EXPECT_EQ(planned_source->stable_identity->graph, "root");
    EXPECT_TRUE(planned_source->stable_identity->symbolic_node
        .starts_with("source#type:"));
    EXPECT_EQ(planned_source->stable_identity->direct_member, 0u);
    auto const& plan = built->background;

    // Tock's Region/Coverage readers belong to background callbacks. Adding
    // them to the Tick runtime would demand whole outputs before activation.
    ASSERT_EQ(plan.tick_runtime.nodes.size(), plan.nodes.size());
    EXPECT_TRUE(plan.tick_runtime.random_access_sample_inputs.empty());
    EXPECT_TRUE(plan.tick_runtime.random_access_event_inputs.empty());
    for (std::size_t node = 0; node < plan.nodes.size(); ++node) {
        if (!plan.nodes[node].authored_tock_execution) continue;
        EXPECT_EQ(plan.tick_runtime.nodes[node].random_access_sample_count, 0u);
        EXPECT_EQ(plan.tick_runtime.nodes[node].random_access_event_count, 0u);
    }

    ASSERT_EQ(plan.nodes.size(), 5u);
    ASSERT_EQ(plan.connections.size(), 4u);
    ASSERT_EQ(plan.components.size(), 2u);
    ASSERT_TRUE(plan.bundle_to_background_node[source_handle]);
    auto const source_node = *plan.bundle_to_background_node[source_handle];
    auto const component = std::ranges::find_if(
        plan.components,
        [&](graph_jit::BackgroundComponentPlan const& candidate) {
            return std::ranges::contains(candidate.nodes, source_node);
        });
    ASSERT_NE(component, plan.components.end());
    ASSERT_EQ(component->forward_order.size(), 4u);
    EXPECT_EQ(component->tock_order, component->forward_order);
    auto expected_reverse = component->forward_order;
    std::ranges::reverse(expected_reverse);
    EXPECT_EQ(component->reverse_order, expected_reverse);
    EXPECT_EQ(component->connections.size(), 4u);

    EXPECT_EQ(plan.accumulators.input_change_count, 4u);
    EXPECT_EQ(plan.accumulators.input_requirement_count, 4u);
    EXPECT_EQ(plan.accumulators.output_change_count, 7u);
    EXPECT_EQ(plan.accumulators.output_requirement_count, 7u);
    EXPECT_EQ(plan.requestable_outputs.size(), 7u);
    EXPECT_TRUE(std::ranges::all_of(
        plan.ports,
        [](graph_jit::BackgroundPortPlan const& port) {
            return port.realization.has_value()
                == (port.direction
                    == graph_jit::PortDirection::output);
        }));

    auto port_named = [&](std::string_view name)
        -> graph_jit::BackgroundPortPlan const* {
        auto const found = std::ranges::find_if(
            plan.ports,
            [&](graph_jit::BackgroundPortPlan const& port) {
                return port.name == name;
            });
        return found == plan.ports.end() ? nullptr : &*found;
    };
    auto const* background_ephemeral = port_named("background_ephemeral");
    auto const* background_persisted = port_named("background_persisted");
    auto const* background_persisted_events =
        port_named("background_persisted_events");
    auto const* realtime_persisted = port_named("realtime_persisted");
    EXPECT_EQ(port_named("realtime_ephemeral"), nullptr);
    ASSERT_NE(realtime_persisted, nullptr);
    EXPECT_TRUE(realtime_persisted->persisted_tick_output);
    ASSERT_TRUE(realtime_persisted->realization.has_value());
    EXPECT_EQ(*realtime_persisted->realization, OutputRealization::buffered);
    ASSERT_EQ(plan.tick_runtime.sample_captures.size(), 1u);
    EXPECT_TRUE(plan.tick_runtime.event_captures.empty());
    EXPECT_EQ(
        plan.ports[plan.tick_runtime.sample_captures.front().port].name,
        "realtime_persisted");
    EXPECT_EQ(
        plan.tick_runtime.sample_captures.front().maximum_block_size,
        64u);
    EXPECT_EQ(
        plan.tick_runtime.sample_captures.front()
            .maximum_invocations_per_callback,
        1u);
    ASSERT_NE(background_ephemeral, nullptr);
    ASSERT_NE(background_persisted, nullptr);
    ASSERT_NE(background_persisted_events, nullptr);
    ASSERT_TRUE(background_ephemeral->realization.has_value());
    ASSERT_TRUE(background_persisted->realization.has_value());
    ASSERT_TRUE(background_persisted_events->realization.has_value());
    EXPECT_EQ(
        *background_ephemeral->realization, OutputRealization::computed);
    EXPECT_EQ(
        *background_persisted->realization, OutputRealization::buffered);
    EXPECT_EQ(
        *background_persisted_events->realization, OutputRealization::buffered);
    ASSERT_TRUE(background_ephemeral->stable_identity);
    EXPECT_EQ(background_ephemeral->stable_identity->node.graph, "root");
    EXPECT_TRUE(background_ephemeral->stable_identity->node.symbolic_node
        .starts_with("source#type:"));
    EXPECT_EQ(
        background_ephemeral->stable_identity->port_name, "background_ephemeral");
    EXPECT_EQ(background_ephemeral->outgoing_connections.size(), 2u);

    auto sample_atom_for_port = [&](std::size_t port)
        -> graph_jit::SampleSourcePortSubsetPlan const* {
        auto const found = std::ranges::find_if(
            plan.sample_source_subsets,
            [&](graph_jit::SampleSourcePortSubsetPlan const& subset) {
                return subset.port.node_bundle_handle == source_handle
                    && subset.port.port_index == port;
            });
        return found == plan.sample_source_subsets.end() ? nullptr : &*found;
    };
    auto sample_atom_for_realtime_port = [&](std::size_t port)
        -> graph_jit::SampleSourcePortSubsetPlan const* {
        auto const found = std::ranges::find_if(
            plan.sample_source_subsets,
            [&](graph_jit::SampleSourcePortSubsetPlan const& subset) {
                return subset.port.node_bundle_handle == realtime_source_handle
                    && subset.port.port_index == port;
            });
        return found == plan.sample_source_subsets.end() ? nullptr : &*found;
    };
    auto const* tick_ephemeral_atom = sample_atom_for_realtime_port(0);
    auto const* tick_persisted_atom = sample_atom_for_realtime_port(1);
    auto const* tock_ephemeral_atom = sample_atom_for_port(0);
    auto const* tock_persisted_atom = sample_atom_for_port(1);
    ASSERT_NE(tick_ephemeral_atom, nullptr);
    ASSERT_NE(tick_persisted_atom, nullptr);
    ASSERT_NE(tock_ephemeral_atom, nullptr);
    ASSERT_NE(tock_persisted_atom, nullptr);
    EXPECT_TRUE(tick_ephemeral_atom->connection_indices.empty());
    EXPECT_TRUE(tick_persisted_atom->storage.capture);
    EXPECT_TRUE(tick_persisted_atom->storage.persisted_data);
    EXPECT_TRUE(tock_ephemeral_atom->storage.tick_random_access);
    EXPECT_TRUE(tock_ephemeral_atom->storage.background_random_access);
    EXPECT_TRUE(tock_persisted_atom->connection_indices.empty());
    EXPECT_FALSE(tock_persisted_atom->storage.capture);
    EXPECT_TRUE(tock_persisted_atom->storage.persisted_data);

    auto const persisted_event_atom = std::ranges::find_if(
        plan.event_source_subsets,
        [&](graph_jit::EventSourcePortSubsetPlan const& subset) {
            return subset.port.bundle == source_handle && subset.port.port == 0;
        });
    ASSERT_NE(persisted_event_atom, plan.event_source_subsets.end());
    EXPECT_TRUE(persisted_event_atom->connection_indices.empty());
    EXPECT_TRUE(
        persisted_event_atom->storage.persisted_data);
}

TEST(GraphJitConnectionPlan, RetainsBackgroundEventConversion)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<BackgroundMidiSource>(graph);
    auto target = details::configure_concrete_node<BackgroundEventPass>(graph);
    auto const source_handle = source.node_bundle_handle();
    auto const target_handle = target.node_bundle_handle();
    target.connect_event_input(0, source.event_port());
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto built = build_connection_analysis_plan(
        configured, 64);
    ASSERT_TRUE(built.has_value()) << (built ? std::string{} : built.error());
    ASSERT_EQ(built->background.connections.size(), 1u);
    auto const& connection = built->background.connections.front();
    EXPECT_EQ(connection.kind, PortKind::event);
    EXPECT_EQ(connection.event_source_type, EventTypeId::midi);
    EXPECT_EQ(connection.event_target_type, EventTypeId::trigger);
    EXPECT_TRUE(connection.requires_conversion);
    EXPECT_GT(connection.event_conversion.size(), 0u);
    ASSERT_EQ(connection.source_coverage_ports.size(), 1u);
    ASSERT_EQ(connection.target_coverage_ports.size(), 1u);
    EXPECT_EQ(
        built->background.ports[connection.source_coverage_ports.front()]
            .outgoing_connections,
        (std::vector<graph_jit::BackgroundConnectionIndex>{0}));
    EXPECT_EQ(
        built->background.ports[connection.target_coverage_ports.front()]
            .incoming_connections,
        (std::vector<graph_jit::BackgroundConnectionIndex>{0}));

    auto const& storage = built->background.storage;
    ASSERT_EQ(storage.connections.size(), 1u);
    EXPECT_TRUE(storage.connections.front().direct_events.empty());
    ASSERT_EQ(
        storage.connections.front().event_materializations.size(), 2u);
    std::vector<graph_jit::PortStorageKind> storage_kinds;
    for (auto const materialization :
         storage.connections.front().event_materializations) {
        ASSERT_LT(materialization, storage.event_materializations.size());
        storage_kinds.push_back(
            storage.event_materializations[materialization].storage);
    }
    EXPECT_TRUE(std::ranges::contains(
        storage_kinds,
        graph_jit::PortStorageKind::tick_random_access));
    EXPECT_TRUE(std::ranges::contains(
        storage_kinds,
        graph_jit::PortStorageKind::
            background));

    auto const source_node =
        *built->background.bundle_to_background_node[source_handle];
    auto const target_node =
        *built->background.bundle_to_background_node[target_handle];
    auto const& runtime = built->background.runtime;
    ASSERT_EQ(runtime.node_operations.size(), built->background.nodes.size());
    EXPECT_TRUE(runtime.node_operations[source_node].before.empty());
    ASSERT_EQ(runtime.node_operations[target_node].before.size(), 1u);
    auto const operation =
        runtime.node_operations[target_node].before.front();
    ASSERT_LT(operation, runtime.operations.size());
    EXPECT_EQ(
        runtime.operations[operation].kind,
        graph_jit::BackgroundRuntimeOperationKind::event_materialization);
}

TEST(EventConversionRegistry, TimestampProjectionPreservesEveryOccurrence)
{
    using namespace iv;
    std::array<std::pair<EventTypeId, Event>, 8> const occurrences{{
        {EventTypeId::midi, MidiEvent{.bytes = {0x80, 60, 0}, .size = 3}},
        {EventTypeId::midi, MidiEvent{.bytes = {0xB0, 10, 50}, .size = 3}},
        {EventTypeId::boundary, BoundaryEvent{.is_begin = false}},
        {EventTypeId::empty, EmptyEvent{}},
        {EventTypeId::sample, SampleEvent{}},
        {EventTypeId::curve_point, CurvePointEvent{}},
        {EventTypeId::beat, BeatEvent{.depth = 3}},
        {EventTypeId::trigger, TriggerEvent{}},
    }};
    auto const time = GlobalIndex::from_signed(-7);
    for (auto const& [type, value] : occurrences) {
        SCOPED_TRACE(static_cast<unsigned>(type));
        auto const plan = EventConversionRegistry::plan_timestamp_projection(type);
        EXPECT_EQ(plan.target_type, EventTypeId::trigger);
        EXPECT_TRUE(EventConversionRegistry::is_nonexpanding(plan));
        std::size_t count = 0;
        EventConversionRegistry::convert(
            plan, TimedEvent{.time = time, .value = value},
            [&](TimedEvent const& projected) {
                EXPECT_EQ(projected.time, time);
                EXPECT_TRUE(std::holds_alternative<TriggerEvent>(projected.value));
                ++count;
            });
        EXPECT_EQ(count, 1u);
    }
}

TEST(EventConversionRegistry, BeatToTriggerPreservesSubdivisionOccurrence)
{
    using namespace iv;
    auto const plan = EventConversionRegistry::plan(EventTypeId::beat, EventTypeId::trigger);
    auto const time = GlobalIndex::from_signed(-7);
    std::size_t count = 0;
    EventConversionRegistry::convert(plan, TimedEvent{.time = time, .value = BeatEvent{.depth = 3}},
        [&](TimedEvent const& trigger) {
            EXPECT_EQ(trigger.time, time);
            EXPECT_TRUE(std::holds_alternative<TriggerEvent>(trigger.value));
            ++count;
        });
    EXPECT_EQ(count, 1u);
}

TEST(GraphJitConnectionPlan, TimestampInputUsesItsOwnBackgroundEventConversion)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<BackgroundMidiSource>(graph);
    auto ordinary = details::configure_concrete_node<BackgroundEventPass>(graph);
    auto timestamps = details::configure_concrete_node<BackgroundTriggerPass<true>>(graph);
    ordinary.connect_event_input(0, source.event_port());
    timestamps.connect_event_input(0, source.event_port());
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto built = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(built.has_value()) << (built ? std::string{} : built.error());
    auto const& connections = built->background.connections;
    ASSERT_EQ(connections.size(), 2u);
    ASSERT_EQ(connections[0].event_conversion.size(), 1u);
    ASSERT_EQ(connections[1].event_conversion.size(), 1u);
    EXPECT_EQ(connections[0].event_conversion[0], EventConversionStepId::midi_to_trigger);
    EXPECT_EQ(connections[1].event_conversion[0], EventConversionStepId::timestamp_to_trigger);

    auto const& storage = built->background.storage;
    ASSERT_EQ(storage.connections.size(), 2u);
    EXPECT_TRUE(std::ranges::none_of(
        storage.connections[0].event_materializations, [&](auto materialization) {
            return std::ranges::contains(
                storage.connections[1].event_materializations, materialization);
        }));
}

TEST(GraphJitConnectionPlan, SharesEquivalentBackgroundEventMaterializations)
{
    using namespace iv;

    GraphBuilder graph;
    auto source = details::configure_concrete_node<BackgroundMidiSource>(graph);
    auto left = details::configure_concrete_node<BackgroundEventPass>(graph);
    auto right = details::configure_concrete_node<BackgroundEventPass>(graph);
    left.connect_event_input(0, source.event_port());
    right.connect_event_input(0, source.event_port());
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    ASSERT_EQ(plan->background.connections.size(), 2u);

    auto const& storage = plan->background.storage;
    ASSERT_EQ(storage.connections.size(), 2u);
    ASSERT_EQ(storage.event_materializations.size(), 2u);
    ASSERT_TRUE(std::ranges::all_of(
        storage.connections,
        [](graph_jit::ConnectionStoragePlan const& connection) {
            return connection.event_materializations.size() == 2;
        }));
    EXPECT_EQ(
        storage.connections[0].event_materializations,
        storage.connections[1].event_materializations);
    for (auto const& materialization : storage.event_materializations) {
        EXPECT_EQ(materialization.connections.size(), 2u);
        EXPECT_EQ(materialization.target_subsets.size(), 2u);
    }
}

TEST(GraphJitConnectionPlan, AddressableEventMaterializationSubsumesSequential)
{
    using namespace iv;

    GraphBuilder graph;
    auto source = details::configure_concrete_node<BackgroundMidiSource>(graph);
    auto sequential = details::configure_concrete_node<PlainEventPass>(graph);
    auto random_access = details::configure_concrete_node<BackgroundEventPass>(graph);
    auto const sequential_handle = sequential.node_bundle_handle();
    auto const random_access_handle = random_access.node_bundle_handle();
    sequential.connect_event_input(0, source.event_port());
    random_access.connect_event_input(0, source.event_port());
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    ASSERT_EQ(plan->background.connections.size(), 2u);

    auto const& storage = plan->background.storage;
    ASSERT_EQ(storage.event_materializations.size(), 2u);
    ASSERT_EQ(storage.connections[0].event_materializations.size(), 1u);
    ASSERT_EQ(storage.connections[1].event_materializations.size(), 2u);
    auto const materialization = storage.connections[0].event_materializations.front();
    EXPECT_TRUE(std::ranges::contains(
        storage.connections[1].event_materializations, materialization));
    EXPECT_EQ(
        storage.event_materializations[materialization].storage,
        graph_jit::PortStorageKind::tick_random_access);
    ASSERT_TRUE(
        storage.event_materializations[materialization].target_port.has_value());
    EXPECT_EQ(
        plan->background.ports[
            *storage.event_materializations[materialization].target_port]
            .configured_port,
        (NodeBundlePortId{random_access_handle, PortKind::event, 0}));

    auto const& tick_runtime = plan->background.tick_runtime;
    ASSERT_EQ(tick_runtime.sequential_event_inputs.size(), 1u);
    auto const& binding = tick_runtime.sequential_event_inputs.front();
    ASSERT_LT(binding.port, plan->background.ports.size());
    EXPECT_EQ(
        plan->background.ports[binding.port].configured_port,
        (NodeBundlePortId{sequential_handle, PortKind::event, 0}));
    ASSERT_EQ(binding.reads.size(), 1u);
    EXPECT_EQ(binding.reads.front().storage,
        storage.event_materializations[materialization].output);
    EXPECT_FALSE(binding.reads.front().direct);
    auto const sequential_node =
        *plan->background.bundle_to_background_node[sequential_handle];
    EXPECT_EQ(
        tick_runtime.nodes[sequential_node].sequential_event_count, 1u);
}

TEST(GraphJitConnectionPlan, ExactEventFanoutAliasesPreparedRepresentations)
{
    using namespace iv;

    GraphBuilder graph;
    auto source = details::configure_concrete_node<ComputedTockTriggerSource>(graph);
    auto sequential = details::configure_concrete_node<PlainEventPass>(graph);
    auto random_access = details::configure_concrete_node<BackgroundEventPass>(graph);
    sequential.connect_event_input(0, source.event_port());
    random_access.connect_event_input(0, source.event_port());
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    ASSERT_EQ(plan->background.connections.size(), 2u);

    auto const& storage = plan->background.storage;
    EXPECT_TRUE(storage.event_materializations.empty());
    ASSERT_EQ(storage.connections[0].direct_events.size(), 1u);
    ASSERT_EQ(storage.connections[1].direct_events.size(), 2u);
    auto const sequential_binding =
        storage.connections[0].direct_events.front();
    auto const sequential_representation =
        storage.direct_events[sequential_binding].storage;
    EXPECT_EQ(
        storage.ports[sequential_representation].storage,
        graph_jit::PortStorageKind::tick_random_access);
    EXPECT_TRUE(std::ranges::any_of(
        storage.connections[1].direct_events,
        [&](std::size_t direct_index) {
            return storage.direct_events[direct_index].storage
                == sequential_representation;
        }));
}

TEST(GraphJitConnectionPlan, TockToSequentialUsesPreparedBackgroundDelivery)
{
    using namespace iv;

    GraphBuilder graph;
    auto source = details::configure_concrete_node<ComputedBackgroundSource>(graph);
    auto sink = details::configure_concrete_node<NeutralSamplePass>(graph);
    auto const source_handle = source.node_bundle_handle();
    auto const sink_handle = sink.node_bundle_handle();
    sink(source);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    ASSERT_EQ(plan->sample_connections.size(), 1u);
    ASSERT_EQ(plan->sample_connections[0].source_channel_timings.size(), 1u);
    EXPECT_EQ(
        plan->sample_connections[0].source_channel_timings[0].delivery,
        graph_jit::PlannedDeliveryMechanism::tock_to_sequential);
    ASSERT_EQ(plan->dependencies.size(), 1u);
    EXPECT_FALSE(plan->dependencies[0].sequential_tick_dependency);
    ASSERT_EQ(plan->sample_producer_groups.size(), 1u);
    EXPECT_FALSE(plan->sample_producer_groups[0].has_realtime_connections);
    EXPECT_TRUE(plan->sample_producer_groups[0].has_background_connections);

    auto const source_subset = std::ranges::find_if(
        plan->background.sample_source_subsets,
        [&](graph_jit::SampleSourcePortSubsetPlan const& subset) {
            return subset.port.node_bundle_handle == source_handle;
        });
    ASSERT_NE(source_subset, plan->background.sample_source_subsets.end());
    EXPECT_TRUE(source_subset->storage.tick_sequential);
    EXPECT_FALSE(source_subset->storage.tick_random_access);

    ASSERT_EQ(plan->background.tick_sequential_inputs.size(), 1u);
    auto const& port = plan->background.ports[
        plan->background.tick_sequential_inputs.front()];
    EXPECT_TRUE(port.tick_sequential_input);
    EXPECT_FALSE(port.random_access_input);
    EXPECT_FLOAT_EQ(static_cast<float>(port.sample_neutral_value), 0.375f);

    auto const& tick_runtime = plan->background.tick_runtime;
    ASSERT_EQ(tick_runtime.sequential_sample_inputs.size(), 1u);
    auto const& binding = tick_runtime.sequential_sample_inputs.front();
    EXPECT_EQ(
        plan->background.ports[binding.port].configured_port,
        (NodeBundlePortId{sink_handle, PortKind::sample, 0}));
    ASSERT_EQ(binding.reads.size(), 1u);
    EXPECT_TRUE(binding.reads.front().direct);
    EXPECT_EQ(binding.reads.front().source_channel, 0u);
    EXPECT_EQ(binding.reads.front().target_channel, 0u);
    EXPECT_EQ(
        plan->background.storage.ports[binding.reads.front().storage].storage,
        graph_jit::PortStorageKind::tick_sequential);
    auto const sink_node =
        *plan->background.bundle_to_background_node[sink_handle];
    EXPECT_EQ(
        tick_runtime.nodes[sink_node].sequential_sample_count, 1u);

    auto malformed = plan->background;
    malformed.tick_runtime.nodes[sink_node].sequential_sample_begin =
        malformed.tick_runtime.sequential_sample_inputs.size() + 1;
    EXPECT_FALSE(
        graph_jit::detail::validate_tick_runtime_plan(malformed).has_value());
}

TEST(GraphJitConnectionPlan, AddressableAtomSubsumesSequentialWindow)
{
    using namespace iv;

    GraphBuilder graph;
    auto source = details::configure_concrete_node<BackgroundSource>(graph);
    auto sequential = details::configure_concrete_node<RealtimeSink>(graph);
    auto random_access = details::configure_concrete_node<BackgroundSink>(graph);
    auto const source_handle = source.node_bundle_handle();
    sequential(source);
    random_access(source);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    auto const subset = std::ranges::find_if(
        plan->background.sample_source_subsets,
        [&](graph_jit::SampleSourcePortSubsetPlan const& candidate) {
            return candidate.port.node_bundle_handle == source_handle;
        });
    ASSERT_NE(subset, plan->background.sample_source_subsets.end());
    EXPECT_EQ(subset->connection_indices.size(), 2u);
    EXPECT_TRUE(subset->storage.persisted_data);
    EXPECT_FALSE(subset->storage.current_tick);
    EXPECT_FALSE(subset->storage.tick_sequential);

    auto const atom_index = static_cast<graph_jit::PortSubsetIndex>(
        std::distance(plan->background.sample_source_subsets.begin(), subset));
    auto const& storage = plan->background.storage;
    ASSERT_EQ(storage.sample_source_storage[atom_index].size(), 1u);
    std::vector<graph_jit::PortStorageKind> storage_kinds;
    for (auto const port_index :
         storage.sample_source_storage[atom_index]) {
        storage_kinds.push_back(storage.ports[port_index].storage);
    }
    EXPECT_EQ(storage_kinds, (std::vector{graph_jit::PortStorageKind::persisted_data}));
    EXPECT_FALSE(std::ranges::contains(
        storage_kinds,
        graph_jit::PortStorageKind::tick_sequential));
    ASSERT_EQ(storage.connections.size(), 2u);
    EXPECT_TRUE(std::ranges::all_of(
        storage.connections,
        [](graph_jit::ConnectionStoragePlan const& connection) {
            return !connection.direct_samples.empty()
                && connection.sample_materializations.empty();
        }));
}

TEST(GraphJitConnectionPlan,
     RandomAccessSampleTileMaterializesOneCompleteTargetLayout)
{
    using namespace iv;

    GraphBuilder graph;
    auto left = details::configure_concrete_node<BackgroundSource>(graph);
    auto right = details::configure_concrete_node<BackgroundSource>(graph);
    auto sink =
        details::configure_concrete_node<BackgroundStereoSink>(graph);
    auto const sink_handle = sink.node_bundle_handle();
    sink(graph.tile<stereo>(left, right));
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    ASSERT_EQ(plan->sample_connections.size(), 1u);
    EXPECT_TRUE(plan->sample_connections.front().requires_conversion);
    std::vector<graph_jit::PortSubsetIndex> target_subsets;
    for (graph_jit::PortSubsetIndex index = 0;
         index < plan->background.sample_target_subsets.size(); ++index) {
        auto const& subset = plan->background.sample_target_subsets[index];
        if (subset.port.node_bundle_handle == sink_handle) {
            target_subsets.push_back(index);
        }
    }
    ASSERT_EQ(target_subsets.size(), 2u);

    auto const& storage = plan->background.storage;
    ASSERT_EQ(storage.connections.size(), 1u);
    EXPECT_TRUE(storage.connections.front().direct_samples.empty());
    ASSERT_FALSE(
        storage.connections.front().sample_materializations.empty());
    for (auto const materialization_index :
         storage.connections.front().sample_materializations) {
        ASSERT_LT(materialization_index, storage.sample_materializations.size());
        auto const& materialization =
            storage.sample_materializations[materialization_index];
        EXPECT_EQ(
            materialization.target_layout.channel_type,
            ChannelTypeId::stereo);
        EXPECT_EQ(
            materialization.target_channels,
            (std::vector<std::size_t>{0u, 1u}));
        EXPECT_EQ(materialization.source_channels.size(), 2u);
        EXPECT_EQ(materialization.target_subsets, target_subsets);
        ASSERT_LT(materialization.output, storage.ports.size());
        EXPECT_EQ(
            storage.ports[materialization.output].sample_channels,
            (std::vector<std::size_t>{0u, 1u}));
        for (auto const target_subset : target_subsets) {
            ASSERT_LT(target_subset, storage.sample_target_storage.size());
            EXPECT_TRUE(std::ranges::contains(
                storage.sample_target_storage[target_subset],
                materialization.output));
        }
    }
}

TEST(GraphJitConnectionPlan,
     ExactRandomAccessStereoSourceKeepsDirectTargetLayoutView)
{
    using namespace iv;

    GraphBuilder graph;
    auto source =
        details::configure_concrete_node<BackgroundStereoSource>(graph);
    auto sink =
        details::configure_concrete_node<BackgroundStereoSink>(graph);
    sink(source);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    ASSERT_EQ(plan->sample_connections.size(), 1u);
    EXPECT_FALSE(plan->sample_connections.front().requires_conversion);

    auto const& storage = plan->background.storage;
    ASSERT_EQ(storage.connections.size(), 1u);
    EXPECT_FALSE(storage.connections.front().direct_samples.empty());
    EXPECT_TRUE(
        storage.connections.front().sample_materializations.empty());
}

TEST(GraphJitConnectionPlan, SharesEquivalentBackgroundSampleMaterializations)
{
    using namespace iv;

    GraphBuilder graph;
    auto source = details::configure_concrete_node<BackgroundStereoSource>(graph);
    auto left = details::configure_concrete_node<RealtimeSink>(graph);
    auto right = details::configure_concrete_node<RealtimeSink>(graph);
    left(source);
    right(source);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    ASSERT_EQ(plan->background.connections.size(), 2u);

    auto const& storage = plan->background.storage;
    ASSERT_EQ(storage.connections.size(), 2u);
    ASSERT_EQ(storage.sample_materializations.size(), 1u);
    ASSERT_TRUE(std::ranges::all_of(
        storage.connections,
        [](graph_jit::ConnectionStoragePlan const& connection) {
            return connection.direct_samples.empty()
                && connection.sample_materializations.size() == 1;
        }));
    EXPECT_EQ(
        storage.connections[0].sample_materializations,
        storage.connections[1].sample_materializations);
    auto const& materialization = storage.sample_materializations.front();
    EXPECT_EQ(
        materialization.storage,
        graph_jit::PortStorageKind::tick_sequential);
    EXPECT_EQ(materialization.connections.size(), 2u);
    EXPECT_EQ(materialization.target_subsets.size(), 2u);
    EXPECT_EQ(materialization.source_channels.size(), 2u);
}

TEST(GraphJitConnectionPlan, AddressableSampleMaterializationSubsumesSequential)
{
    using namespace iv;

    GraphBuilder graph;
    auto source = details::configure_concrete_node<BackgroundStereoSource>(graph);
    auto sequential = details::configure_concrete_node<RealtimeSink>(graph);
    auto random_access = details::configure_concrete_node<BackgroundSamplePass>(graph);
    sequential(source);
    random_access(source);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    ASSERT_EQ(plan->background.connections.size(), 2u);

    auto const& storage = plan->background.storage;
    ASSERT_EQ(storage.sample_materializations.size(), 2u);
    ASSERT_EQ(storage.connections[0].sample_materializations.size(), 1u);
    ASSERT_EQ(storage.connections[1].sample_materializations.size(), 2u);
    auto const materialization = storage.connections[0].sample_materializations.front();
    EXPECT_TRUE(std::ranges::contains(
        storage.connections[1].sample_materializations, materialization));
    EXPECT_EQ(
        storage.sample_materializations[materialization].storage,
        graph_jit::PortStorageKind::tick_random_access);
}

TEST(GraphJitConnectionPlan, BackgroundSampleMaterializationIsTargetAtomLocal)
{
    using namespace iv;

    GraphBuilder graph;
    auto mono = details::configure_concrete_node<MonoSource>(graph);
    auto stereo_source =
        details::configure_concrete_node<BackgroundStereoSource>(graph);
    auto sink = details::configure_concrete_node<StereoSink>(graph);
    auto const mono_handle = mono.node_bundle_handle();
    auto const stereo_handle = stereo_source.node_bundle_handle();
    auto const sink_handle = sink.node_bundle_handle();

    // Give the builder an ordinary connection, then replace the lossless
    // configured form with the projection composition we need to exercise:
    // left is a direct Tick mono alias while right is an unrelated Tock
    // stereo -> mono conversion.
    sink(graph.tile<stereo>(mono, mono));
    graph.outputs();
    auto configured = std::move(graph).finish();
    std::array<ConfiguredSampleConnection, 2> connections{
        ConfiguredSampleConnection{
            .source_type = ChannelTypeId::mono,
            .source_channels = {
                ConfiguredSampleConnectionSource{
                    .channel = {mono_handle, 0u, 0u},
                },
            },
            .target_type = ChannelTypeId::mono,
            .target_channels = {
                SampleInputChannelId{sink_handle, 0u, 0u},
            },
        },
        ConfiguredSampleConnection{
            .source_type = ChannelTypeId::stereo,
            .source_channels = {
                ConfiguredSampleConnectionSource{
                    .channel = {stereo_handle, 0u, 0u},
                },
                ConfiguredSampleConnectionSource{
                    .channel = {stereo_handle, 0u, 1u},
                },
            },
            .target_type = ChannelTypeId::mono,
            .target_channels = {
                SampleInputChannelId{sink_handle, 0u, 1u},
            },
        },
    };
    configured.connections = GraphBuilderConnections::from_configured_connections(
        connections,
        std::span<ConfiguredEventConnection const>{});

    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    ASSERT_EQ(plan->sample_connections.size(), 1u);
    ASSERT_EQ(plan->sample_connections.front().projection_contributions.size(), 2u);
    ASSERT_EQ(plan->background.connections.size(), 1u);

    auto const& storage = plan->background.storage;
    ASSERT_EQ(storage.connections.size(), 1u);
    ASSERT_EQ(storage.connections.front().direct_samples.size(), 1u);
    ASSERT_EQ(storage.connections.front().sample_materializations.size(), 1u);
    ASSERT_EQ(storage.sample_materializations.size(), 1u);

    auto const& direct = storage.direct_samples[
        storage.connections.front().direct_samples.front()];
    EXPECT_EQ(direct.target_channel, 0u);
    EXPECT_EQ(
        storage.ports[direct.storage].storage,
        graph_jit::PortStorageKind::current_tick);

    auto const& materialization = storage.sample_materializations[
        storage.connections.front().sample_materializations.front()];
    EXPECT_EQ(
        materialization.storage,
        graph_jit::PortStorageKind::tick_sequential);
    EXPECT_EQ(materialization.target_channels, (std::vector<std::size_t>{1u}));
    ASSERT_EQ(materialization.source_channels.size(), 2u);
    EXPECT_TRUE(std::ranges::all_of(
        materialization.source_channels,
        [&](SampleOutputChannelId channel) {
            return channel.bundle == stereo_handle;
        }));
    ASSERT_EQ(materialization.projections.size(), 1u);
    EXPECT_EQ(
        materialization.projections.front().source_type,
        ChannelTypeId::stereo);
    EXPECT_EQ(
        materialization.projections.front().target_type,
        ChannelTypeId::mono);
    EXPECT_EQ(
        materialization.projections.front().source_channel_indices,
        (std::vector<std::size_t>{0u, 1u}));
    EXPECT_EQ(
        materialization.projections.front().target_channels,
        (std::vector<std::size_t>{1u}));
}

TEST(GraphJitConnectionPlan, MixedTickAndTockSampleTilePlansPerSourceChannel)
{
    using namespace iv;

    GraphBuilder graph;
    auto tick = details::configure_concrete_node<MonoSource>(graph);
    auto tock = details::configure_concrete_node<ComputedBackgroundSource>(graph);
    auto sink = details::configure_concrete_node<StereoSink>(graph);
    auto const tick_handle = tick.node_bundle_handle();
    auto const tock_handle = tock.node_bundle_handle();
    auto const sink_handle = sink.node_bundle_handle();
    sink(graph.tile<stereo>(tick, tock));
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    ASSERT_EQ(plan->sample_connections.size(), 1u);
    auto const& connection = plan->sample_connections.front();
    ASSERT_EQ(connection.source_channel_timings.size(), 2u);
    EXPECT_EQ(connection.source_channel_timings[0].source.bundle, tick_handle);
    EXPECT_EQ(
        connection.source_channel_timings[0].delivery,
        graph_jit::PlannedDeliveryMechanism::tick_to_sequential);
    EXPECT_EQ(connection.source_channel_timings[1].source.bundle, tock_handle);
    EXPECT_EQ(
        connection.source_channel_timings[1].delivery,
        graph_jit::PlannedDeliveryMechanism::tock_to_sequential);

    std::vector<graph_jit::SampleTargetPortSubsetPlan const*> target_subsets;
    for (auto const& subset : plan->background.sample_target_subsets) {
        if (subset.port.node_bundle_handle == sink_handle) {
            target_subsets.push_back(&subset);
        }
    }
    ASSERT_EQ(target_subsets.size(), 2u);
    EXPECT_TRUE(std::ranges::any_of(
        target_subsets,
        [](graph_jit::SampleTargetPortSubsetPlan const* subset) {
            return subset->channels.size() == 1
                && subset->storage.current_tick;
        }));
    EXPECT_TRUE(std::ranges::any_of(
        target_subsets,
        [](graph_jit::SampleTargetPortSubsetPlan const* subset) {
            return subset->channels.size() == 1
                && subset->storage.tick_sequential;
        }));

    auto const tick_group = std::ranges::find_if(
        plan->sample_producer_groups,
        [&](graph_jit::detail::SampleProducerGroupPlan const& group) {
            return group.source_port
                && group.source_port->node_bundle_handle == tick_handle;
        });
    auto const tock_group = std::ranges::find_if(
        plan->sample_producer_groups,
        [&](graph_jit::detail::SampleProducerGroupPlan const& group) {
            return group.source_port
                && group.source_port->node_bundle_handle == tock_handle;
        });
    ASSERT_NE(tick_group, plan->sample_producer_groups.end());
    ASSERT_NE(tock_group, plan->sample_producer_groups.end());
    EXPECT_TRUE(tick_group->has_realtime_connections);
    EXPECT_FALSE(tick_group->has_background_connections);
    EXPECT_FALSE(tock_group->has_realtime_connections);
    EXPECT_TRUE(tock_group->has_background_connections);

    auto storage = graph_jit::detail::build_sample_storage_plan({*plan}, 64);
    ASSERT_TRUE(storage.has_value())
        << (storage ? std::string{} : storage.error());
    auto const tick_group_index = static_cast<std::size_t>(
        std::distance(plan->sample_producer_groups.begin(), tick_group));
    auto const tock_group_index = static_cast<std::size_t>(
        std::distance(plan->sample_producer_groups.begin(), tock_group));
    ASSERT_TRUE(storage->producer_groups[tick_group_index].has_value());
    EXPECT_FALSE(storage->producer_groups[tock_group_index].has_value());
    ASSERT_EQ(storage->connection_representations.size(), 1u);
    EXPECT_FALSE(storage->connection_representations[0].has_value());
}

TEST(GraphJitConnectionPlan, MixedTickAndTockEventFanInPlansPerSource)
{
    using namespace iv;

    GraphBuilder graph;
    auto tick = details::configure_concrete_node<PlainEventPass>(graph);
    auto tock = details::configure_concrete_node<ComputedTockTriggerSource>(graph);
    auto sink = details::configure_concrete_node<PlainEventPass>(graph);
    auto const tick_handle = tick.node_bundle_handle();
    auto const tock_handle = tock.node_bundle_handle();
    auto const sink_handle = sink.node_bundle_handle();
    auto tick_port = tick.event_port();
    auto tock_port = tock.event_port();
    std::array<EventOutputPortId, 2> sources{
        tick_port.sources().front(),
        tock_port.sources().front(),
    };
    sink.connect_event_input(
        0, graph.make_event_port(EventTypeId::trigger, sources));
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    ASSERT_EQ(plan->event_connections.size(), 1u);
    auto const& connection = plan->event_connections.front();
    ASSERT_EQ(connection.deliveries.size(), 2u);
    EXPECT_TRUE(std::ranges::any_of(
        connection.deliveries,
        [&](graph_jit::detail::EventDeliveryPlan const& delivery) {
            auto const& source = connection.source_plans[delivery.source_index];
            return source.source.bundle == tick_handle
                && delivery.mechanism
                    == graph_jit::PlannedDeliveryMechanism::tick_to_sequential;
        }));
    EXPECT_TRUE(std::ranges::any_of(
        connection.deliveries,
        [&](graph_jit::detail::EventDeliveryPlan const& delivery) {
            auto const& source = connection.source_plans[delivery.source_index];
            return source.source.bundle == tock_handle
                && delivery.mechanism
                    == graph_jit::PlannedDeliveryMechanism::tock_to_sequential;
        }));

    ASSERT_EQ(plan->event_producer_groups.size(), 1u);
    auto const& group = plan->event_producer_groups.front();
    EXPECT_TRUE(group.has_realtime_connections);
    EXPECT_TRUE(group.has_background_connections);
    EXPECT_EQ(group.realtime_sources.size(), 1u);
    EXPECT_EQ(group.background_sources.size(), 1u);
    EXPECT_EQ(group.realtime_sources.front().bundle, tick_handle);
    EXPECT_EQ(group.background_sources.front().bundle, tock_handle);
    EXPECT_DOUBLE_EQ(group.max_events_per_index, 0.25);
    ASSERT_EQ(group.source_atom_indices.size(), 2u);
    ASSERT_EQ(group.target_atom_indices.size(), 1u);
    ASSERT_GE(plan->background.event_source_subsets.size(), 2u);
    ASSERT_GE(plan->background.event_target_subsets.size(), 2u);
    auto const sink_target_atom = std::ranges::find_if(
        plan->background.event_target_subsets,
        [&](graph_jit::EventTargetPortSubsetPlan const& subset) {
            return subset.port.bundle == sink_handle;
        });
    ASSERT_NE(sink_target_atom, plan->background.event_target_subsets.end());
    EXPECT_EQ(sink_target_atom->source_subsets.size(), 2u);
    EXPECT_TRUE(sink_target_atom->storage.current_tick);
    EXPECT_TRUE(sink_target_atom->storage.tick_sequential);
    auto const disconnected_tick_target_atom = std::ranges::find_if(
        plan->background.event_target_subsets,
        [&](graph_jit::EventTargetPortSubsetPlan const& subset) {
            return subset.port.bundle == tick_handle;
        });
    ASSERT_NE(
        disconnected_tick_target_atom,
        plan->background.event_target_subsets.end());
    EXPECT_TRUE(disconnected_tick_target_atom->source_subsets.empty());
    EXPECT_TRUE(disconnected_tick_target_atom->connection_indices.empty());
    auto const tick_atom = std::ranges::find_if(
        plan->background.event_source_subsets,
        [&](graph_jit::EventSourcePortSubsetPlan const& subset) {
            return subset.port.bundle == tick_handle;
        });
    auto const tock_atom = std::ranges::find_if(
        plan->background.event_source_subsets,
        [&](graph_jit::EventSourcePortSubsetPlan const& subset) {
            return subset.port.bundle == tock_handle;
        });
    ASSERT_NE(tick_atom, plan->background.event_source_subsets.end());
    ASSERT_NE(tock_atom, plan->background.event_source_subsets.end());
    EXPECT_TRUE(tick_atom->storage.current_tick);
    EXPECT_TRUE(tock_atom->storage.tick_sequential);

    auto const& storage = plan->background.storage;
    ASSERT_EQ(storage.connections.size(), 1u);
    EXPECT_TRUE(storage.connections.front().direct_events.empty());
    ASSERT_EQ(
        storage.connections.front().event_materializations.size(), 1u);
    auto const materialization_index =
        storage.connections.front().event_materializations.front();
    ASSERT_LT(
        materialization_index, storage.event_materializations.size());
    auto const& materialization =
        storage.event_materializations[materialization_index];
    EXPECT_EQ(
        materialization.storage,
        graph_jit::PortStorageKind::tick_sequential);
    ASSERT_EQ(materialization.inputs.size(), 1u);
    ASSERT_EQ(materialization.semantic_source_indices.size(), 1u);
    EXPECT_EQ(materialization.semantic_source_indices.front(), 1u);
    EXPECT_EQ(
        storage.ports[materialization.inputs.front()].storage,
        graph_jit::PortStorageKind::tick_sequential);
    EXPECT_DOUBLE_EQ(
        storage.ports[materialization.output]
            .max_events_per_index,
        0.5);

    auto const& tick_runtime = plan->background.tick_runtime;
    ASSERT_EQ(tick_runtime.sequential_event_inputs.size(), 1u);
    auto const& binding = tick_runtime.sequential_event_inputs.front();
    ASSERT_LT(binding.port, plan->background.ports.size());
    EXPECT_EQ(
        plan->background.ports[binding.port].configured_port,
        (NodeBundlePortId{sink_handle, PortKind::event, 0}));
    ASSERT_EQ(binding.reads.size(), 1u);
    EXPECT_EQ(binding.reads.front().storage, materialization.output);
    auto const sink_node =
        *plan->background.bundle_to_background_node[sink_handle];
    EXPECT_EQ(
        tick_runtime.nodes[sink_node].sequential_event_count, 1u);
}

TEST(GraphJitConnectionPlan, PersistedTickToRandomAccessUsesStoredBoundary)
{
    using namespace iv;

    GraphBuilder graph;
    auto source = details::configure_concrete_node<RealtimeOutputRealizationModes>(graph);
    auto sink = details::configure_concrete_node<BackgroundSink>(graph);
    auto const source_handle = source.node_bundle_handle();
    auto const sink_handle = sink.node_bundle_handle();
    sink(source["realtime_persisted"]);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    ASSERT_EQ(plan->sample_connections.size(), 1u);
    ASSERT_EQ(plan->sample_connections[0].source_channel_timings.size(), 1u);
    EXPECT_EQ(
        plan->sample_connections[0].source_channel_timings[0].delivery,
        graph_jit::PlannedDeliveryMechanism::persisted_tick_to_random_access);
    ASSERT_TRUE(plan->background.bundle_to_background_node[source_handle]);
    auto const source_node = *plan->background.bundle_to_background_node[source_handle];
    auto const port = std::ranges::find_if(
        plan->background.ports,
        [&](graph_jit::BackgroundPortPlan const& candidate) {
            return candidate.node == source_node
                && candidate.name == "realtime_persisted";
        });
    ASSERT_NE(port, plan->background.ports.end());
    EXPECT_TRUE(port->persisted_tick_output);
    EXPECT_FALSE(port->replayed_tick_output);
    EXPECT_EQ(port->output_history, 3u);
    EXPECT_EQ(port->output_latency, 2u);

    auto const source_subset = std::ranges::find_if(
        plan->background.sample_source_subsets,
        [&](graph_jit::SampleSourcePortSubsetPlan const& subset) {
            return subset.port.node_bundle_handle == source_handle
                && subset.port.port_index == 1;
        });
    ASSERT_NE(source_subset, plan->background.sample_source_subsets.end());
    EXPECT_TRUE(source_subset->storage.capture);
    EXPECT_TRUE(source_subset->storage.persisted_data);
    EXPECT_FALSE(source_subset->storage.current_tick);
    auto const target_subset = std::ranges::find_if(
        plan->background.sample_target_subsets,
        [&](graph_jit::SampleTargetPortSubsetPlan const& subset) {
            return subset.port.node_bundle_handle == sink_handle;
        });
    ASSERT_NE(target_subset, plan->background.sample_target_subsets.end());
    EXPECT_FALSE(target_subset->storage.capture);
    EXPECT_TRUE(target_subset->storage.persisted_data);

    auto const& tick_runtime = plan->background.tick_runtime;
    ASSERT_EQ(tick_runtime.random_access_sample_inputs.size(), 1u);
    ASSERT_EQ(tick_runtime.sample_captures.size(), 1u);
    EXPECT_TRUE(tick_runtime.event_captures.empty());
    EXPECT_EQ(tick_runtime.sample_captures.front().port,
        static_cast<graph_jit::BackgroundPortIndex>(
            std::distance(plan->background.ports.begin(), port)));
    EXPECT_EQ(
        tick_runtime.sample_captures.front().maximum_block_size,
        64u);
    EXPECT_EQ(
        tick_runtime.sample_captures.front()
            .maximum_invocations_per_callback,
        1u);
    auto const& source_invocation = tick_runtime.nodes[source_node];
    EXPECT_EQ(source_invocation.sample_capture_begin, 0u);
    EXPECT_EQ(source_invocation.sample_capture_count, 1u);
    EXPECT_EQ(source_invocation.event_capture_count, 0u);
    auto const& binding = tick_runtime.random_access_sample_inputs.front();
    ASSERT_LT(binding.port, plan->background.ports.size());
    EXPECT_EQ(
        plan->background.ports[binding.port].configured_port,
        (NodeBundlePortId{sink_handle, PortKind::sample, 0}));
    ASSERT_EQ(binding.reads.size(), 1u);
    ASSERT_LT(binding.reads.front().storage, plan->background.storage.ports.size());
    EXPECT_FALSE(binding.reads.front().direct);
    EXPECT_FALSE(binding.direct_persisted_storage.has_value());
    auto const& playback_storage =
        plan->background.storage.ports[binding.reads.front().storage];
    EXPECT_EQ(
        playback_storage.storage,
        graph_jit::PortStorageKind::tick_random_access);
    ASSERT_EQ(playback_storage.inputs.size(), 1u);
    ASSERT_LT(
        playback_storage.inputs.front(),
        plan->background.storage.ports.size());
    EXPECT_EQ(
        plan->background.storage.ports[playback_storage.inputs.front()].storage,
        graph_jit::PortStorageKind::persisted_data);
    auto const sink_node =
        *plan->background.bundle_to_background_node[sink_handle];
    ASSERT_LT(sink_node, tick_runtime.nodes.size());
    EXPECT_EQ(tick_runtime.nodes[sink_node].random_access_sample_count, 1u);

    auto malformed = plan->background;
    malformed.tick_runtime.nodes[sink_node].random_access_sample_begin =
        malformed.tick_runtime.random_access_sample_inputs.size() + 1;
    auto const validated =
        graph_jit::detail::validate_tick_runtime_plan(malformed);
    EXPECT_FALSE(validated.has_value());

    malformed = plan->background;
    malformed.tick_runtime.sample_captures.front().port = binding.port;
    auto const capture_validated =
        graph_jit::detail::validate_tick_runtime_plan(malformed);
    EXPECT_FALSE(capture_validated.has_value());

    malformed = plan->background;
    malformed.tick_runtime.sample_captures.front()
        .maximum_invocations_per_callback = 0;
    auto const invocation_bounds_validated =
        graph_jit::detail::validate_tick_runtime_plan(malformed);
    EXPECT_FALSE(invocation_bounds_validated.has_value());
}

TEST(GraphJitConnectionPlan, PlansTypedCaptureForPersistedTickEvents)
{
    using namespace iv;

    GraphBuilder graph;
    auto source = details::configure_concrete_node<PersistedTickEventSource>(graph);
    auto sink = details::configure_concrete_node<BackgroundEventPass>(graph);
    auto const source_handle = source.node_bundle_handle();
    sink.connect_event_input(0, source.event_port());
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());

    auto const source_node =
        *plan->background.bundle_to_background_node[source_handle];
    auto const& runtime = plan->background.tick_runtime;
    EXPECT_TRUE(runtime.sample_captures.empty());
    ASSERT_EQ(runtime.event_captures.size(), 1u);
    ASSERT_LT(runtime.event_captures.front().port,
        plan->background.ports.size());
    auto const& captured = plan->background.ports[
        runtime.event_captures.front().port];
    EXPECT_EQ(captured.node, source_node);
    EXPECT_EQ(captured.kind, PortKind::event);
    EXPECT_TRUE(captured.persisted_tick_output);
    EXPECT_EQ(captured.event_type, EventTypeId::trigger);
    EXPECT_EQ(captured.output_history, 3u);
    EXPECT_EQ(captured.output_latency, 2u);
    EXPECT_EQ(runtime.event_captures.front().maximum_block_size, 64u);
    EXPECT_EQ(
        runtime.event_captures.front().maximum_invocations_per_callback,
        1u);
    auto const& invocation = runtime.nodes[source_node];
    EXPECT_EQ(invocation.sample_capture_count, 0u);
    EXPECT_EQ(invocation.event_capture_begin, 0u);
    EXPECT_EQ(invocation.event_capture_count, 1u);
}

TEST(GraphJitConnectionPlan, IntrinsicTickReplaySuppliesRandomAccess)
{
    using namespace iv;

    GraphBuilder graph;
    auto source = details::configure_concrete_node<ReplayableSource>(graph);
    auto sink = details::configure_concrete_node<BackgroundSamplePass>(graph);
    auto const source_handle = source.node_bundle_handle();
    sink(source);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    ASSERT_EQ(plan->sample_connections.size(), 1u);
    auto const& timing = plan->sample_connections[0].source_channel_timings[0];
    EXPECT_EQ(
        timing.delivery,
        graph_jit::PlannedDeliveryMechanism::replayed_tick_to_random_access);
    EXPECT_TRUE(timing.contextually_replayable);
    EXPECT_TRUE(std::ranges::contains(
        plan->background.intrinsic_replay_candidates, source_handle));

    ASSERT_TRUE(plan->background.bundle_to_background_node[source_handle]);
    auto const source_node = *plan->background.bundle_to_background_node[source_handle];
    EXPECT_TRUE(plan->background.nodes[source_node].replays_tick);
    EXPECT_TRUE(plan->background.nodes[source_node].uses_tick_forward_coverage);
    EXPECT_TRUE(plan->background.nodes[source_node].uses_replay_reverse_coverage);
    EXPECT_TRUE(plan->background.nodes[source_node].uses_imported_tick_block_for_replay);
}

TEST(GraphJitConnectionPlan, ReplayReadsSamePositionDespiteLiveAlignment)
{
    using namespace iv;

    GraphBuilder graph;
    auto source = details::configure_concrete_node<ReplayableSource>(graph);
    auto recording = details::configure_concrete_node<LatentPersistedTickSource>(graph);
    auto pair = details::configure_concrete_node<ReplayablePair>(graph);
    auto sink = details::configure_concrete_node<BackgroundSamplePass>(graph);
    auto const pair_bundle = pair.node_bundle_handle();
    pair(source, recording);
    sink(pair);
    graph.outputs();

    auto plan = build_connection_analysis_plan(std::move(graph).finish(), 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    std::size_t live_paths = 0;
    for (auto const& connection : plan->sample_connections) {
        if (connection.target_port.node_bundle_handle != pair_bundle) continue;
        ASSERT_EQ(connection.source_channel_timings.size(), 1u);
        EXPECT_EQ(connection.source_channel_timings.front().read_latency, 2u);
        ++live_paths;
    }
    EXPECT_EQ(live_paths, 2u);
    std::size_t replay_paths = 0;
    for (auto const& route : plan->background.storage.direct_samples) {
        auto const& target = plan->background.sample_target_subsets[route.target_subset];
        if (target.port.node_bundle_handle != pair_bundle
            || plan->background.storage.ports[route.storage].storage == graph_jit::PortStorageKind::current_tick)
            continue;
        EXPECT_EQ(route.read_latency, 0u);
        EXPECT_EQ(plan->background.connections[route.connection].sample_read_latencies,
            (std::vector<std::size_t>{0}));
        ++replay_paths;
    }
    EXPECT_EQ(replay_paths, 2u);
}

TEST(GraphJitConnectionPlan, RejectsNonSampleContextualReplayAtReplayBoundary)
{
    using namespace iv;

    GraphBuilder graph;
    auto source = details::configure_concrete_node<ReplayableFFTSource>(graph);
    auto sink = details::configure_concrete_node<BackgroundFFTSink>(graph);
    sink(source);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_FALSE(plan.has_value());
    EXPECT_NE(
        plan.error().find(
            "background Tick replay does not yet support continuous type 'FFTBlock'"),
        std::string::npos) << plan.error();
}

TEST(GraphJitConnectionPlan, RejectsNonProjectRateContextualReplayAtReplayBoundary)
{
    using namespace iv;

    GraphBuilder graph;
    auto source =
        details::configure_concrete_node<ReplayableFastSampleSource>(graph);
    auto sink = details::configure_concrete_node<BackgroundSamplePass>(graph);
    sink(source);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_FALSE(plan.has_value());
    EXPECT_NE(
        plan.error().find(
            "background Tick replay does not yet support a non-project-rate continuous port"),
        std::string::npos);
}

TEST(GraphJitConnectionPlan, ContextualReplayTraversesSequentialDependencies)
{
    using namespace iv;

    GraphBuilder graph;
    auto source = details::configure_concrete_node<ReplayableSource>(graph);
    auto pass = details::configure_concrete_node<ReplayablePass>(graph);
    auto sink = details::configure_concrete_node<BackgroundSamplePass>(graph);
    auto const source_handle = source.node_bundle_handle();
    auto const pass_handle = pass.node_bundle_handle();
    pass(source);
    sink(pass);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    auto const source_node = *plan->background.bundle_to_background_node[source_handle];
    auto const pass_node = *plan->background.bundle_to_background_node[pass_handle];
    EXPECT_TRUE(plan->background.nodes[source_node].replays_tick);
    EXPECT_TRUE(plan->background.nodes[pass_node].replays_tick);
    ASSERT_EQ(plan->background.background_evaluation_order.size(), 3u);
    auto const source_position = std::ranges::find(
        plan->background.background_evaluation_order, source_node);
    auto const pass_position = std::ranges::find(
        plan->background.background_evaluation_order, pass_node);
    ASSERT_NE(source_position, plan->background.background_evaluation_order.end());
    ASSERT_NE(pass_position, plan->background.background_evaluation_order.end());
    EXPECT_LT(source_position, pass_position);
    EXPECT_TRUE(std::ranges::any_of(
        plan->background.background_dependencies,
        [&](graph_jit::BackgroundDependencyPlan const& dependency) {
            return dependency.source_node == source_node
                && dependency.target_node == pass_node
                && dependency.kind
                    == graph_jit::BackgroundDependencyKind::replay_sequential;
        }));

    auto const replay_connection = std::ranges::find_if(
        plan->background.connections,
        [&](graph_jit::BackgroundConnectionPlan const& connection) {
            return connection.kind == PortKind::sample
                && std::ranges::any_of(
                    connection.sample_target_channels,
                    [&](SampleInputChannelId channel) {
                        return channel.bundle == pass_handle;
                    });
        });
    ASSERT_NE(replay_connection, plan->background.connections.end());
    auto const replay_connection_index = static_cast<std::size_t>(
        std::distance(plan->background.connections.begin(), replay_connection));
    auto const& storage = plan->background.storage;
    ASSERT_LT(replay_connection_index, storage.connections.size());
    auto const& storage_connection =
        storage.connections[replay_connection_index];
    ASSERT_EQ(storage_connection.direct_samples.size(), 2u);
    std::vector<graph_jit::PortStorageKind> storage_kinds;
    for (auto const direct_index : storage_connection.direct_samples) {
        ASSERT_LT(direct_index, storage.direct_samples.size());
        storage_kinds.push_back(storage.ports[
            storage.direct_samples[direct_index].storage].storage);
    }
    EXPECT_TRUE(std::ranges::contains(
        storage_kinds,
        graph_jit::PortStorageKind::current_tick));
    EXPECT_TRUE(std::ranges::contains(
        storage_kinds,
        graph_jit::PortStorageKind::
            background));

    auto const& runtime = plan->background.runtime;
    ASSERT_EQ(runtime.replay_invocations.size(), 2u);
    ASSERT_TRUE(runtime.node_replay_invocations[source_node]);
    ASSERT_TRUE(runtime.node_replay_invocations[pass_node]);
    auto const& source_replay = runtime.replay_invocations[
        *runtime.node_replay_invocations[source_node]];
    auto const& pass_replay = runtime.replay_invocations[
        *runtime.node_replay_invocations[pass_node]];
    EXPECT_EQ(source_replay.maximum_block_size, 64u);
    EXPECT_EQ(pass_replay.maximum_block_size, 64u);
    EXPECT_TRUE(source_replay.input_bindings.empty());
    EXPECT_FALSE(source_replay.output_bindings.empty());
    EXPECT_FALSE(pass_replay.input_bindings.empty());
    EXPECT_FALSE(pass_replay.output_bindings.empty());
    ASSERT_FALSE(runtime.node_operations[pass_node].before.empty());
    EXPECT_TRUE(std::ranges::any_of(
        runtime.node_operations[pass_node].before,
        [&](graph_jit::BackgroundRuntimeOperationIndex operation) {
            return operation < runtime.operations.size()
                && runtime.operations[operation].kind
                    == graph_jit::BackgroundRuntimeOperationKind::direct_sample;
        }));
}

TEST(GraphJitConnectionPlan, RejectsInvalidBackgroundRuntimeIndicesAndPlacement)
{
    using namespace iv;

    GraphBuilder graph;
    auto source = details::configure_concrete_node<ReplayableSource>(graph);
    auto pass = details::configure_concrete_node<ReplayablePass>(graph);
    auto sink = details::configure_concrete_node<BackgroundSamplePass>(graph);
    auto const source_handle = source.node_bundle_handle();
    auto const pass_handle = pass.node_bundle_handle();
    pass(source);
    sink(pass);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    auto const source_node =
        *plan->background.bundle_to_background_node[source_handle];
    auto const pass_node =
        *plan->background.bundle_to_background_node[pass_handle];

    auto invalid_binding = plan->background;
    ASSERT_FALSE(invalid_binding.runtime.bindings.empty());
    ASSERT_FALSE(invalid_binding.runtime.bindings.front().storage.empty());
    invalid_binding.runtime.bindings.front().storage.front() =
        invalid_binding.storage.ports.size();
    auto binding_validation =
        graph_jit::detail::validate_background_runtime_plan(invalid_binding);
    ASSERT_FALSE(binding_validation.has_value());
    EXPECT_NE(binding_validation.error().find("incompatible storage"),
        std::string::npos);

    auto invalid_replay = plan->background;
    ASSERT_FALSE(invalid_replay.runtime.replay_invocations.empty());
    invalid_replay.runtime.replay_invocations.front().maximum_block_size = 0;
    auto replay_validation =
        graph_jit::detail::validate_background_runtime_plan(invalid_replay);
    ASSERT_FALSE(replay_validation.has_value());
    EXPECT_NE(replay_validation.error().find("block constraint"),
        std::string::npos);

    auto invalid_placement = plan->background;
    ASSERT_FALSE(
        invalid_placement.runtime.node_operations[pass_node].before.empty());
    auto const operation =
        invalid_placement.runtime.node_operations[pass_node].before.front();
    invalid_placement.runtime.node_operations[pass_node].before.erase(
        invalid_placement.runtime.node_operations[pass_node].before.begin());
    invalid_placement.runtime.node_operations[source_node].before.push_back(
        operation);
    auto placement_validation =
        graph_jit::detail::validate_background_runtime_plan(invalid_placement);
    ASSERT_FALSE(placement_validation.has_value());
    EXPECT_NE(placement_validation.error().find("before its producer"),
        std::string::npos);
}

TEST(GraphJitConnectionPlan, TockDependencyCanFeedSynthesizedReplay)
{
    using namespace iv;

    GraphBuilder graph;
    auto source = details::configure_concrete_node<ComputedBackgroundSource>(graph);
    auto pass = details::configure_concrete_node<ReplayablePass>(graph);
    auto sink = details::configure_concrete_node<BackgroundSamplePass>(graph);
    auto const source_handle = source.node_bundle_handle();
    auto const pass_handle = pass.node_bundle_handle();
    pass(source);
    sink(pass);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    auto const source_node = *plan->background.bundle_to_background_node[source_handle];
    auto const pass_node = *plan->background.bundle_to_background_node[pass_handle];
    EXPECT_TRUE(plan->background.nodes[source_node].authored_tock_execution);
    EXPECT_TRUE(plan->background.nodes[pass_node].replays_tick);
    auto const source_position = std::ranges::find(
        plan->background.background_evaluation_order, source_node);
    auto const pass_position = std::ranges::find(
        plan->background.background_evaluation_order, pass_node);
    ASSERT_NE(source_position, plan->background.background_evaluation_order.end());
    ASSERT_NE(pass_position, plan->background.background_evaluation_order.end());
    EXPECT_LT(source_position, pass_position);

    auto const replay_connection = std::ranges::find_if(
        plan->background.connections,
        [&](graph_jit::BackgroundConnectionPlan const& connection) {
            return connection.kind == PortKind::sample
                && std::ranges::any_of(
                    connection.sample_target_channels,
                    [&](SampleInputChannelId channel) {
                        return channel.bundle == pass_handle;
                    });
        });
    ASSERT_NE(replay_connection, plan->background.connections.end());
    auto const replay_connection_index = static_cast<std::size_t>(
        std::distance(plan->background.connections.begin(), replay_connection));
    auto const& storage = plan->background.storage;
    auto const& storage_connection =
        storage.connections[replay_connection_index];
    ASSERT_EQ(storage_connection.direct_samples.size(), 2u);
    std::vector<graph_jit::PortStorageKind> storage_kinds;
    for (auto const direct_index : storage_connection.direct_samples) {
        storage_kinds.push_back(storage.ports[
            storage.direct_samples[direct_index].storage].storage);
    }
    EXPECT_TRUE(std::ranges::contains(
        storage_kinds,
        graph_jit::PortStorageKind::tick_sequential));
    EXPECT_TRUE(std::ranges::contains(
        storage_kinds,
        graph_jit::PortStorageKind::
            background));
}

TEST(GraphJitConnectionPlan, PersistedTickBoundaryStopsContextualReplayTraversal)
{
    using namespace iv;

    GraphBuilder graph;
    auto live = details::configure_concrete_node<MonoSource>(graph);
    auto recorder = details::configure_concrete_node<PersistedTickPass>(graph);
    auto replay = details::configure_concrete_node<ReplayablePass>(graph);
    auto sink = details::configure_concrete_node<BackgroundSamplePass>(graph);
    auto const recorder_handle = recorder.node_bundle_handle();
    auto const replay_handle = replay.node_bundle_handle();
    recorder(live);
    replay(recorder);
    sink(replay);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    auto const recorder_node = *plan->background.bundle_to_background_node[recorder_handle];
    auto const replay_node = *plan->background.bundle_to_background_node[replay_handle];
    EXPECT_FALSE(plan->background.nodes[recorder_node].replays_tick);
    EXPECT_TRUE(plan->background.nodes[replay_node].replays_tick);
    EXPECT_TRUE(std::ranges::any_of(
        plan->background.background_dependencies,
        [&](graph_jit::BackgroundDependencyPlan const& dependency) {
            return dependency.source_node == recorder_node
                && dependency.target_node == replay_node
                && dependency.source_is_stored_boundary;
        }));
}

TEST(GraphJitConnectionPlan, RejectsUnreproducibleTickEphemeralRandomAccess)
{
    using namespace iv;

    GraphBuilder sample_graph;
    auto sample_source = details::configure_concrete_node<MonoSource>(sample_graph);
    auto sample_sink = details::configure_concrete_node<BackgroundSink>(sample_graph);
    sample_sink(sample_source);
    sample_graph.outputs();
    auto sample_configured = std::move(sample_graph).finish();
    auto sample_plan = build_connection_analysis_plan(
        sample_configured, 64);
    ASSERT_FALSE(sample_plan.has_value());
    EXPECT_NE(sample_plan.error().find("unreproducible Tick/ephemeral"),
        std::string::npos);
    EXPECT_NE(sample_plan.error().find("explicit recorder"), std::string::npos);

    GraphBuilder event_graph;
    auto event_source = details::configure_concrete_node<PlainEventPass>(event_graph);
    auto event_sink = details::configure_concrete_node<BackgroundEventPass>(event_graph);
    event_sink.connect_event_input(0, event_source.event_port());
    event_graph.outputs();
    auto event_configured = std::move(event_graph).finish();
    auto event_plan = build_connection_analysis_plan(
        event_configured, 64);
    ASSERT_FALSE(event_plan.has_value());
    EXPECT_NE(event_plan.error().find("unreproducible Tick/ephemeral"),
        std::string::npos);
    EXPECT_NE(event_plan.error().find("explicit recorder"), std::string::npos);
}

TEST(GraphJitConnectionPlan, RegionInputAcceptsRegionOutputButRejectsCoverage)
{
    using namespace iv;

    GraphBuilder accepted_graph;
    auto region_source =
        details::configure_concrete_node<BackgroundRegionSource>(accepted_graph);
    auto region_sink =
        details::configure_concrete_node<BackgroundRegionSink>(accepted_graph);
    region_sink(region_source);
    accepted_graph.outputs();
    auto accepted_configured = std::move(accepted_graph).finish();
    auto accepted = build_connection_analysis_plan(accepted_configured, 64);
    ASSERT_TRUE(accepted.has_value())
        << (accepted ? std::string{} : accepted.error());

    GraphBuilder rejected_graph;
    auto coverage_source =
        details::configure_concrete_node<BackgroundSource>(rejected_graph);
    auto rejected_sink =
        details::configure_concrete_node<BackgroundRegionSink>(rejected_graph);
    rejected_sink(coverage_source);
    rejected_graph.outputs();
    auto rejected_configured = std::move(rejected_graph).finish();
    auto rejected = build_connection_analysis_plan(rejected_configured, 64);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_NE(
        rejected.error().find(
            "GraphJit Region input requires a Region output"),
        std::string::npos);
}

TEST(GraphJitConnectionPlan,
     RegionInputRejectsPersistedTickRecordingOutputs)
{
    using namespace iv;

    GraphBuilder sample_graph;
    auto sample_source = details::configure_concrete_node<
        RealtimeOutputRealizationModes>(sample_graph);
    auto sample_sink = details::configure_concrete_node<
        BackgroundRegionSink>(sample_graph);
    sample_sink(sample_source["realtime_persisted"]);
    sample_graph.outputs();
    auto sample_plan = build_connection_analysis_plan(
        std::move(sample_graph).finish(), 64);
    ASSERT_FALSE(sample_plan.has_value());
    EXPECT_NE(
        sample_plan.error().find(
            "GraphJit Region input requires a Region output"),
        std::string::npos);

    GraphBuilder event_graph;
    auto event_source = details::configure_concrete_node<
        PersistedTickEventSource>(event_graph);
    auto event_sink = details::configure_concrete_node<
        BackgroundEventRegionSink>(event_graph);
    event_sink.connect_event_input(0, event_source.event_port());
    event_graph.outputs();
    auto event_plan = build_connection_analysis_plan(
        std::move(event_graph).finish(), 64);
    ASSERT_FALSE(event_plan.has_value());
    EXPECT_NE(
        event_plan.error().find(
            "GraphJit event Region input requires a Region output"),
        std::string::npos);
}

TEST(GraphJitConnectionPlan, EventRegionInputAcceptsOneEventRegionOutput)
{
    using namespace iv;

    GraphBuilder accepted_graph;
    auto region_source = details::configure_concrete_node<
        BackgroundEventRegionSource>(accepted_graph);
    auto region_sink = details::configure_concrete_node<
        BackgroundEventRegionSink>(accepted_graph);
    region_sink.connect_event_input(0, region_source.event_port());
    accepted_graph.outputs();
    auto accepted = build_connection_analysis_plan(
        std::move(accepted_graph).finish(), 64);
    ASSERT_TRUE(accepted.has_value())
        << (accepted ? std::string{} : accepted.error());

    GraphBuilder coverage_graph;
    auto coverage_source =
        details::configure_concrete_node<TockTriggerSource>(coverage_graph);
    auto rejected_sink = details::configure_concrete_node<
        BackgroundEventRegionSink>(coverage_graph);
    rejected_sink.connect_event_input(0, coverage_source.event_port());
    coverage_graph.outputs();
    auto rejected = build_connection_analysis_plan(
        std::move(coverage_graph).finish(), 64);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_NE(
        rejected.error().find(
            "GraphJit event Region input requires a Region output"),
        std::string::npos);
}

TEST(GraphJitConnectionPlan, EventRegionInputRejectsEventFanIn)
{
    using namespace iv;

    GraphBuilder graph;
    auto first = details::configure_concrete_node<
        BackgroundEventRegionSource>(graph);
    auto second = details::configure_concrete_node<
        BackgroundEventRegionSource>(graph);
    auto sink = details::configure_concrete_node<
        BackgroundEventRegionSink>(graph);
    std::array sources{first.event_port(), second.event_port()};
    sink.connect_event_input(0, graph.make_event_port(sources));
    graph.outputs();

    auto rejected = build_connection_analysis_plan(
        std::move(graph).finish(), 64);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_NE(
        rejected.error().find(
            "GraphJit event Region input must have exactly one incoming event contribution"),
        std::string::npos);
}

TEST(GraphJitConnectionPlan,
     RegionInputAcceptsOneChannelCompleteProjectionFromSeveralSources)
{
    using namespace iv;

    GraphBuilder graph;
    auto left = details::configure_concrete_node<BackgroundRegionSource>(graph);
    auto right = details::configure_concrete_node<BackgroundRegionSource>(graph);
    auto sink =
        details::configure_concrete_node<BackgroundStereoRegionSink>(graph);
    sink(graph.tile<stereo>(left, right));
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan.has_value()) << (plan ? std::string{} : plan.error());
    ASSERT_EQ(plan->sample_connections.size(), 1u);
    ASSERT_EQ(
        plan->sample_connections.front().projection_contributions.size(),
        1u);
    EXPECT_EQ(
        plan->sample_connections.front().projection_contributions.front()
            .source_channel_indices,
        (std::vector<std::size_t>{0u, 1u}));
}

TEST(GraphJitConnectionPlan, RejectsUnreproducibleUpstreamDuringTransitiveReplay)
{
    using namespace iv;

    GraphBuilder graph;
    auto live = details::configure_concrete_node<MonoSource>(graph);
    auto replay = details::configure_concrete_node<ReplayablePass>(graph);
    auto sink = details::configure_concrete_node<BackgroundSamplePass>(graph);
    replay(live);
    sink(replay);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_FALSE(plan.has_value());
    EXPECT_NE(plan.error().find("unreproducible Tick/ephemeral"),
        std::string::npos);
    EXPECT_NE(plan.error().find("explicit recorder"), std::string::npos);
}

TEST(GraphJitConnectionPlan, RejectsUnavailableBoundarySourceDuringTransitiveReplay)
{
    using namespace iv;

    GraphBuilder graph;
    auto input = iv::programmatic::declare_input(graph, "in", {"In"});
    auto replay = details::configure_concrete_node<ReplayablePass>(graph);
    auto sink = details::configure_concrete_node<BackgroundSamplePass>(graph);
    replay(input);
    sink(replay);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_FALSE(plan.has_value());
    EXPECT_NE(plan.error().find("unavailable live sample connection"),
        std::string::npos);
    EXPECT_NE(plan.error().find("explicit recorder"), std::string::npos);
}

TEST(GraphJitConnectionPlan, LiveSequentialFeedbackHasFullCoverageWithoutBackgroundPropagation)
{
    using namespace iv;
    GraphBuilder graph;
    auto full = details::configure_concrete_node<PlainSamplePass>(graph);
    auto follows = details::configure_concrete_node<ReplayablePass>(graph);
    auto const full_bundle = full.node_bundle_handle();
    auto const follows_bundle = follows.node_bundle_handle();
    full(follows);
    follows(static_cast<SamplePortRef>(full).detach(3));
    graph.outputs();
    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan) << plan.error();
    for (auto bundle : {full_bundle, follows_bundle}) {
        auto node = std::ranges::find(plan->nodes, bundle, &graph_jit::detail::PlannedGraphNode::bundle);
        ASSERT_NE(node, plan->nodes.end());
        EXPECT_TRUE(node->full_live_tick_coverage);
        EXPECT_FALSE(node->contextually_replayable);
    }
    EXPECT_FALSE(plan->background.requires_live_tick_coverage);
}

TEST(GraphJitConnectionPlan, LiveSequentialFeedbackCoverageDoesNotDependOnReplayEligibility)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<ReplayableSource>(graph);
    auto first = details::configure_concrete_node<ReplayablePair>(graph);
    auto second = details::configure_concrete_node<ReplayablePass>(graph);
    auto const first_bundle = first.node_bundle_handle();
    auto const second_bundle = second.node_bundle_handle();
    first(source, static_cast<SamplePortRef>(second).detach(3));
    second(first);
    graph.outputs();
    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan) << plan.error();
    for (auto bundle : {first_bundle, second_bundle}) {
        auto node = std::ranges::find(plan->nodes, bundle, &graph_jit::detail::PlannedGraphNode::bundle);
        ASSERT_NE(node, plan->nodes.end());
        EXPECT_TRUE(node->full_live_tick_coverage);
    }
    EXPECT_FALSE(plan->background.requires_live_tick_coverage);
}

TEST(GraphJitConnectionPlan, FullLiveSequentialCoverageDoesNotMakeFeedbackValuesReplayable)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<ReplayableSource>(graph);
    auto first = details::configure_concrete_node<ReplayablePair>(graph);
    auto second = details::configure_concrete_node<ReplayablePass>(graph);
    auto reader = details::configure_concrete_node<BackgroundSamplePass>(graph);
    first(source, static_cast<SamplePortRef>(second).detach(3));
    second(first);
    reader(first);
    graph.outputs();
    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_FALSE(plan);
    EXPECT_NE(plan.error().find("feedback SCC"), std::string::npos);
}

TEST(GraphJitConnectionPlan, RejectsContextualReplayCycles)
{
    using namespace iv;

    GraphBuilder graph;
    auto first = details::configure_concrete_node<ReplayablePass>(graph);
    auto second = details::configure_concrete_node<ReplayablePass>(graph);
    auto sink = details::configure_concrete_node<BackgroundSamplePass>(graph);
    first(second);
    second(static_cast<SamplePortRef>(first).detach(3));
    sink(first);
    graph.outputs();

    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_FALSE(plan.has_value());
    EXPECT_NE(plan.error().find("feedback SCC"),
        std::string::npos);
}

TEST(GraphJitConnectionPlan, ModuleManualInputKeepsItsInternalChannelConversion)
{
    using namespace iv;
    GraphBuilder graph;
    NodeBundleHandle sink_handle = 0;
    auto module = graph.subgraph([&](SubgraphBuilder& boundary) {
        auto input = iv::programmatic::declare_input<stereo>(boundary, "gain", {"Gain"});
        auto sink = details::configure_concrete_node<PlainSamplePass>(graph);
        sink_handle = sink.node_bundle_handle();
        sink(input);
        boundary.outputs();
    }, "manual-module");
    graph.outputs();
    auto configured = std::move(graph).finish();
    configured.manual_controls.push_back({
        .id = {.node = {.instance_id = "module"}, .port_name = "gain"},
        .input = {module.node_bundle_handle(), PortKind::sample, 0},
        .settled_value = .5f,
    });
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan) << plan.error();
    EXPECT_EQ(plan->nodes.size(), 1u); // No synthetic authored control node.
    EXPECT_TRUE(plan->sample_connections.empty());
    ASSERT_EQ(plan->manual_sample_routes.size(), 2u);
    for (auto const& route : plan->manual_sample_routes) {
        EXPECT_EQ(route.target.node_bundle_handle, sink_handle);
        EXPECT_EQ(route.target_channel, 0u);
        EXPECT_FLOAT_EQ(route.coefficient, .5f); // Stereo averaging, not two full copies.
    }
}

TEST(GraphJitConnectionPlan, ProjectInputTakesOverCppWiring)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<PlainSamplePass>(graph);
    auto source_owned = details::configure_concrete_node<PlainSamplePass>(graph);
    auto selected = details::configure_concrete_node<PlainSamplePass>(graph);
    auto other = details::configure_concrete_node<PlainSamplePass>(graph);
    selected(source);
    selected(source_owned);
    other(source);
    graph.outputs();
    auto configured = std::move(graph).finish();
    std::vector samples(configured.connections.configured_sample_connections().begin(),
        configured.connections.configured_sample_connections().end());
    samples.front().source_owned = false;
    configured.manual_controls.push_back({
        .id = {.node = {.instance_id = "selected"}, .port_name = "in"},
        .input = {selected.node_bundle_handle(), PortKind::sample, 0},
        .settled_value = .25f,
    });
    auto wire_to_selected = [&](auto const& wire) {
        return wire.target_port.node_bundle_handle == selected.node_bundle_handle();
    };
    struct Case {
        bool project_cable, enabled, editing;
        std::optional<NodeBundleHandle> expected_source;
    };
    for (auto const test : {Case{false, false, false, source_owned.node_bundle_handle()},
             Case{false, true, false, {}}, Case{false, false, true, {}},
             Case{true, false, false, source.node_bundle_handle()},
             Case{true, true, false, source.node_bundle_handle()}, Case{true, true, true, {}}}) {
        auto graph = configured;
        graph.connections = GraphBuilderConnections::from_configured_connections(
            std::span{samples}.subspan(test.project_cable ? 0 : 1), configured.connections.configured_event_connections());
        auto& control = graph.manual_controls.front();
        control.enabled = test.enabled;
        control.dynamic = control.override_connections = test.editing;
        auto const plan = build_connection_analysis_plan(graph, 64);
        ASSERT_TRUE(plan) << plan.error();
        EXPECT_EQ(plan->sample_connections.size(), test.expected_source ? 2u : 1u);
        auto const selected_input = std::ranges::find_if(plan->sample_connections, wire_to_selected);
        if (test.expected_source) {
            ASSERT_NE(selected_input, plan->sample_connections.end());
            ASSERT_EQ(selected_input->source_channels.size(), 1u);
            EXPECT_EQ(selected_input->source_channels.front().bundle, *test.expected_source);
        } else EXPECT_EQ(selected_input, plan->sample_connections.end());
    }
}

TEST(GraphJitConnectionPlan, SymbolicGestureAndConcreteFallbackKeepTheDirectProjectCable)
{
    using namespace iv;
    GraphBuilder graph;
    auto direct = details::configure_concrete_node<PlainSamplePass>(graph);
    auto staged = details::configure_concrete_node<PlainSamplePass>(graph);
    auto target = details::configure_concrete_node<PlainSamplePass>(graph);
    target(direct);
    target(staged);
    graph.outputs();
    auto configured = std::move(graph).finish();
    auto const target_bundle = target.node_bundle_handle();
    auto const symbol = configured.symbolic_nodes.create("target", configured.node_bundles.bundle(target_bundle).type_identity());
    configured.symbolic_nodes.attach_bundle_member(configured.node_bundles, symbol, target_bundle);
    auto const wires = configured.connections.configured_sample_connections();
    ASSERT_EQ(wires.size(), 2u);
    std::vector samples(wires.begin(), wires.end());
    for (auto& wire : samples) {
        wire.source_owned = false;
        if (wire.source_channels.front().channel.bundle == staged.node_bundle_handle())
            wire.target_symbolic_node = symbol;
    }
    configured.connections = GraphBuilderConnections::from_configured_connections(
        samples, configured.connections.configured_event_connections());
    configured.manual_controls.push_back({
        .id = {.node = {.instance_id = "module", .path = {ProjectSymbolicNodeSelector{.source_identity = "target"}}},
            .port_name = "in"},
        .input = {target_bundle, PortKind::sample, 0},
        .settled_value = .25f,
        .dynamic = true,
        .override_connections = true,
        .input_symbolic_node = symbol,
        .enabled = false,
    });
    auto const plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan) << plan.error();
    ASSERT_EQ(plan->sample_connections.size(), 1u);
    auto const& sources = plan->sample_connections.front().source_channels;
    ASSERT_EQ(sources.size(), 1u);
    EXPECT_EQ(sources.front().bundle, direct.node_bundle_handle());

    auto& knob = configured.manual_controls.front();
    knob.id.node.path.push_back(ProjectSymbolicMemberSelector{.index = 0});
    knob.input_symbolic_node.reset();
    knob.dynamic = knob.override_connections = false;
    knob.enabled = true;
    auto const settled = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(settled) << settled.error();
    ASSERT_EQ(settled->sample_connections.size(), 1u);
    auto const& settled_sources = settled->sample_connections.front().source_channels;
    ASSERT_EQ(settled_sources.size(), 1u);
    EXPECT_EQ(settled_sources.front().bundle, direct.node_bundle_handle());
}

TEST(GraphJitConnectionPlan, KnobTakeoverPreservesADetachWhenItOpensACppFeedbackLoop)
{
    using namespace iv;
    GraphBuilder graph;
    auto first = details::configure_concrete_node<PlainSamplePass>(graph);
    auto second = details::configure_concrete_node<PlainSamplePass>(graph);
    first(static_cast<SamplePortRef>(second).detach(3));
    second(first);
    graph.outputs();
    auto configured = std::move(graph).finish();
    auto const before = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(before) << before.error();
    ASSERT_EQ(before->sample_connections.size(), 2u);

    configured.manual_controls.push_back({
        .id = {.node = {.instance_id = "second"}, .port_name = "in"},
        .input = {second.node_bundle_handle(), PortKind::sample, 0},
        .settled_value = .25f,
    });
    auto const after = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(after) << after.error();
    ASSERT_EQ(after->sample_connections.size(), 1u);
    auto const& retained = after->sample_connections.front();
    ASSERT_TRUE(retained.detach);
    EXPECT_EQ(retained.detach->loop_extra_latency, 3u);
    EXPECT_EQ(retained.target_port.node_bundle_handle, first.node_bundle_handle());
    EXPECT_FALSE(retained.detach_region);
    EXPECT_LT(after->schedule.callback_order.bundle_execution_position[second.node_bundle_handle()],
        after->schedule.callback_order.bundle_execution_position[first.node_bundle_handle()]);
}

TEST(GraphJitConnectionPlan, ReusingCoverageOverrideTopologyKeepsAuthoredValidationSeparate)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<BackgroundSource>(graph);
    auto target = details::configure_concrete_node<BackgroundSamplePass>(graph);
    target(source);
    auto event_source = details::configure_concrete_node<BackgroundMidiSource>(graph);
    auto event_target = details::configure_concrete_node<BackgroundEventPass>(graph);
    event_target.connect_event_input(0, event_source.event_port());
    graph.outputs();
    auto configured = std::move(graph).finish();
    ASSERT_EQ(configured.connections.configured_sample_connections().size(), 1u);
    auto sample = configured.connections.configured_sample_connections().front();
    sample.source_owned = false;
    configured.connections = GraphBuilderConnections::from_configured_connections(
        std::span{&sample, 1}, configured.connections.configured_event_connections());
    configured.manual_controls.push_back({
        .id = {.node = {.instance_id = "target"}, .port_name = "in"},
        .input = {target.node_bundle_handle(), PortKind::sample, 0},
        .settled_value = .25f,
        .dynamic = true,
        .override_connections = true,
    });
    auto const manual = graph_jit::detail::expand_coverage_manual_controls(configured);
    ASSERT_EQ(manual.size(), 1u);
    auto first = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(first) << first.error();
    ASSERT_EQ(first->sample_connections.size(), 1u);
    ASSERT_EQ(first->sample_connections.front().source_channels.size(), 1u);
    EXPECT_EQ(first->sample_connections.front().source_channels.front().bundle, manual.front().bundle);
    ASSERT_EQ(first->background.connections.size(), 2u);
    ASSERT_FALSE(first->background.storage.event_materializations.empty());
    auto realization = graph_jit::resolve_port_realization(configured);
    ASSERT_TRUE(realization) << realization.error();
    auto topology = graph_jit::detail::ConnectionTopology::build(
        configured, *realization, 64, {});
    ASSERT_TRUE(topology) << topology.error();
    auto initial = *topology;
    auto scheduled = std::move(initial).schedule_tick({}, {});
    ASSERT_TRUE(scheduled) << scheduled.error();
    EXPECT_EQ(scheduled->plan.background.connections, first->background.connections);
    EXPECT_TRUE(scheduled->plan.background.storage.ports.empty());
    EXPECT_TRUE(scheduled->plan.background.runtime.bindings.empty());
    EXPECT_TRUE(scheduled->plan.background.tick_runtime.nodes.empty());
    auto initial_plan = graph_jit::detail::plan_background_bindings(std::move(*scheduled));
    ASSERT_TRUE(initial_plan) << initial_plan.error();
    auto rescheduled = std::move(*topology).schedule_tick({}, {});
    ASSERT_TRUE(rescheduled) << rescheduled.error();
    auto reused = graph_jit::detail::plan_background_bindings(std::move(*rescheduled));
    ASSERT_TRUE(reused) << reused.error();
    EXPECT_EQ(initial_plan->background.connections, first->background.connections);
    EXPECT_EQ(reused->background.connections, first->background.connections);
    EXPECT_EQ(reused->background.storage.sample_target_storage,
        first->background.storage.sample_target_storage);
    EXPECT_EQ(reused->background.storage.event_target_storage,
        first->background.storage.event_target_storage);
    EXPECT_EQ(reused->background.tick_runtime, first->background.tick_runtime);

    auto const effective_wires = configured.connections.configured_sample_connections();
    std::vector cpp_wires(effective_wires.begin(), effective_wires.end());
    cpp_wires.front().source_owned = true;
    configured.connections = GraphBuilderConnections::from_configured_connections(
        cpp_wires, configured.connections.configured_event_connections());
    auto override_cpp = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(override_cpp) << override_cpp.error();
    ASSERT_EQ(override_cpp->sample_connections.size(), 1u);
    auto const& sources = override_cpp->sample_connections.front().source_channels;
    ASSERT_EQ(sources.size(), 1u);
    EXPECT_EQ(sources.front().bundle, manual.front().bundle);
}

TEST(GraphJitConnectionPlan, ModuleManualFanoutPreservesDetachAndOrdinarySourcePolicy)
{
    using namespace iv;
    GraphBuilder graph;
    NodeBundleHandle delayed_handle = 0;
    auto module = graph.subgraph([&](SubgraphBuilder& boundary) {
        auto input = iv::programmatic::declare_input(boundary, "gain", {"Gain"});
        auto direct = details::configure_concrete_node<PlainSamplePass>(graph);
        auto delayed = details::configure_concrete_node<PlainSamplePass>(graph);
        delayed_handle = delayed.node_bundle_handle();
        direct(input);
        delayed(static_cast<SamplePortRef>(input).detach(3, Sample{-1}));
        boundary.outputs("feedback"_P.with_display_name("Feedback") = delayed);
    }, "manual-fanout");
    auto source = details::configure_concrete_node<PlainSamplePass>(graph);
    module(source);
    source(module); // The detached route closes delayed -> source -> module -> delayed.
    graph.outputs();
    auto configured = std::move(graph).finish();
    mark_sample_wires_as_project(configured, module.node_bundle_handle());
    configured.manual_controls.push_back({
        .id = {.node = {.instance_id = "module"}, .port_name = "gain"},
        .input = {module.node_bundle_handle(), PortKind::sample, 0}, .settled_value = .5f,
    });
    auto disconnected_only = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(disconnected_only) << disconnected_only.error();
    EXPECT_TRUE(disconnected_only->manual_sample_routes.empty());
    configured.manual_controls[0].participation = ManualControlParticipation::participate_with_connections;
    auto combined = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(combined) << combined.error();
    ASSERT_EQ(combined->manual_sample_routes.size(), 2u);
    auto delayed = std::ranges::find_if(combined->manual_sample_routes,
        [&](auto const& route) { return route.target.node_bundle_handle == delayed_handle; });
    ASSERT_NE(delayed, combined->manual_sample_routes.end());
    EXPECT_EQ(delayed->delay, 3u);
    // The ordinary detached expression already owns the one initial override.
    EXPECT_FLOAT_EQ(delayed->initial_coefficient, 0.f);
    EXPECT_FALSE(combined->sample_connections.empty());
    configured.manual_controls[0].participation = ManualControlParticipation::disconnected_only;
    configured.manual_controls[0].dynamic = true;
    configured.manual_controls[0].override_connections = true;
    auto overridden = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(overridden) << overridden.error();
    ASSERT_EQ(overridden->manual_sample_routes.size(), 2u);
    auto overridden_delay = std::ranges::find_if(overridden->manual_sample_routes,
        [&](auto const& route) { return route.target.node_bundle_handle == delayed_handle; });
    ASSERT_NE(overridden_delay, overridden->manual_sample_routes.end());
    EXPECT_EQ(overridden_delay->delay, 3u);
    // With the project source replaced, the manual route owns the initial value.
    EXPECT_FLOAT_EQ(overridden_delay->initial_coefficient, 1.f);
}

TEST(GraphJitConnectionPlan, RejectsAcyclicDetachOfAModuleManualInput)
{
    using namespace iv;
    GraphBuilder graph;
    auto module = graph.subgraph([&](SubgraphBuilder& boundary) {
        auto input = iv::programmatic::declare_input(boundary, "gain", {"Gain"});
        auto sink = details::configure_concrete_node<PlainSamplePass>(graph);
        sink(static_cast<SamplePortRef>(input).detach(3));
        boundary.outputs();
    }, "acyclic-manual-detach");
    auto const handle = module.node_bundle_handle();
    graph.outputs();
    auto configured = std::move(graph).finish();
    configured.manual_controls.push_back({
        .id = {.node = {.instance_id = "module"}, .port_name = "gain"},
        .input = {handle, PortKind::sample, 0}, .settled_value = .5f,
    });
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_FALSE(plan);
    EXPECT_NE(plan.error().find("breaks an acyclic dependency"), std::string::npos);
    configured.manual_controls[0].dynamic = true;
    configured.manual_controls[0].override_connections = true;
    auto overridden = build_connection_analysis_plan(configured, 64);
    ASSERT_FALSE(overridden);
    EXPECT_NE(overridden.error().find("breaks an acyclic dependency"), std::string::npos);
}

TEST(GraphJitConnectionPlan, SequentialModuleEventResolutionPreservesNestedFanInCapacity)
{
    using namespace iv;
    GraphBuilder graph;
    auto first = details::configure_concrete_node<PlainEventPass>(graph);
    auto second = details::configure_concrete_node<PlainEventPass>(graph);
    auto outer = graph.subgraph([&](SubgraphBuilder& boundary) {
        auto input = iv::programmatic::declare_event_input(boundary, "events", {"Events"}, EventTypeId::trigger);
        auto inner = graph.subgraph([&](SubgraphBuilder& child) {
            auto nested_input = iv::programmatic::declare_event_input(child, "events", {"Events"}, EventTypeId::trigger);
            auto sink = details::configure_concrete_node<PlainEventPass>(graph);
            sink.connect_event_input(0, nested_input);
            child.outputs();
        }, "inner");
        inner.connect_event_input(0, input);
        boundary.outputs();
    }, "outer");
    outer.connect_event_input(0, first.event_port());
    outer.connect_event_input(0, second.event_port());
    graph.outputs();
    auto authored = std::move(graph).finish();
    auto const original_size = authored.node_bundles.size();
    auto resolved = graph_jit::detail::resolve_module_inputs(authored);
    EXPECT_EQ(authored.node_bundles.size(), original_size);
    std::size_t stages = 0;
    for (NodeBundleHandle bundle = original_size; bundle < resolved.node_bundles.size(); ++bundle) {
        auto const& stage = resolved.node_bundles.bundle(bundle);
        ASSERT_TRUE(stage.resolved_module_input());
        ASSERT_EQ(stage.resolved_module_input()->port_kind, PortKind::event);
        auto const output = stage.event_output_config(0);
        EXPECT_DOUBLE_EQ(output.max_events_per_index, 0.5);
        EXPECT_FALSE(output.max_event_count);
        ++stages;
    }
    EXPECT_EQ(stages, 2u);
}

TEST(GraphJitConnectionPlan, ModuleBoundaryFeedsCoverageWithOrWithoutAnUpstreamWire)
{
    using namespace iv;
    using namespace iv::graph_jit;
    for (bool const connected : {false, true}) {
        SCOPED_TRACE(connected);
        GraphBuilder graph;
        auto source = details::configure_concrete_node<ComputedBackgroundSource>(graph);
        auto module = graph.subgraph([&](SubgraphBuilder& boundary) {
            auto input = iv::programmatic::declare_input<mono>(boundary, "freq", {"Frequency"});
            auto sink = details::configure_concrete_node<PlainSamplePass>(graph);
            sink(input);
            boundary.outputs();
        }, "oscillator");
        if (connected) module(source);
        auto bounds = details::configure_concrete_node<BackgroundSamplePass>(graph);
        graph.outputs();
        auto authored = std::move(graph).finish();

        NodeBundlePortId const public_input{module.node_bundle_handle(), PortKind::sample, 0};
        if (connected) mark_sample_wires_as_project(authored, public_input.node_bundle_handle);
        auto const boundary = authored.node_bundles.bundle(public_input.node_bundle_handle)
            .subgraph_boundary_handle();
        ASSERT_TRUE(boundary);
        auto const existing = authored.connections.configured_sample_connections();
        std::vector<ConfiguredSampleConnection> samples(existing.begin(), existing.end());
        samples.push_back({
            .source_type = ChannelTypeId::mono,
            .source_channels = {{.channel = {*boundary, 0, 0}}},
            .target_type = ChannelTypeId::mono,
            .target_channels = {{bounds.node_bundle_handle(), 0, 0}},
        });
        authored.connections = GraphBuilderConnections::from_configured_connections(
            samples, authored.connections.configured_event_connections());
        authored.manual_controls.push_back({
            .id = {.node = {.instance_id = "oscillator"}, .port_name = "freq"},
            .input = public_input, .settled_value = 300.0f,
        });

        auto const resolved = iv::graph_jit::detail::resolve_module_inputs(authored);
        auto const stage = authored.node_bundles.size();
        ASSERT_EQ(resolved.node_bundles.size(), stage + 1);
        ASSERT_EQ(resolved.node_bundles.bundle(stage).resolved_module_input(), public_input);
        auto const plan = build_connection_analysis_plan(resolved, 64);
        ASSERT_TRUE(plan) << plan.error();
        auto const& background = plan->background;
        auto input_binding = [&](NodeBundleHandle bundle) {
            return std::ranges::find_if(background.runtime.bindings, [&](auto const& binding) {
                return binding.direction == PortDirection::input
                    && background.ports[binding.port].configured_port.node_bundle_handle == bundle;
            });
        };
        auto const stage_binding = input_binding(stage);
        ASSERT_NE(stage_binding, background.runtime.bindings.end());
        EXPECT_TRUE(background.ports[stage_binding->port].replay_sequential_input);
        EXPECT_EQ(background.ports[stage_binding->port].sample_fallback_value, Sample{300.0f});
        EXPECT_EQ(stage_binding->storage.empty(), !connected);

        auto const bounds_binding = input_binding(bounds.node_bundle_handle());
        ASSERT_NE(bounds_binding, background.runtime.bindings.end());
        EXPECT_FALSE(bounds_binding->storage.empty());
    }
}


TEST(GraphJitConnectionPlan, AcyclicInputUnionTracksCoverageWithoutBecomingFull)
{
    using namespace iv;
    GraphBuilder graph;
    auto source = details::configure_concrete_node<BackgroundSource>(graph);
    auto gain = details::configure_concrete_node<ReplayablePass>(graph);
    auto sink = details::configure_concrete_node<RealtimeSink>(graph);
    auto const bundle = gain.node_bundle_handle();
    gain(source);
    sink(gain);
    graph.outputs();
    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan) << plan.error();
    auto node = std::ranges::find(plan->nodes, bundle, &graph_jit::detail::PlannedGraphNode::bundle);
    ASSERT_NE(node, plan->nodes.end());
    EXPECT_EQ(node->replay_mode, TickReplayMode::enabled);
    ASSERT_EQ(node->tick_output_coverage.size(), 1u);
    EXPECT_FALSE(node->full_live_tick_coverage);
    EXPECT_FALSE(node->contextually_replayable); // Live coverage needs no value replay.
    auto background = plan->background.bundle_to_background_node[bundle];
    ASSERT_TRUE(background);
    EXPECT_TRUE(plan->background.nodes[*background].tracks_live_tick_coverage);
    EXPECT_TRUE(plan->background.requires_live_tick_coverage);
}

TEST(GraphJitConnectionPlan, EntirelyInputUnionFeedbackKeepsItsDeclarationsAndHasFullLiveCoverage)
{
    using namespace iv;
    GraphBuilder graph;
    auto first = details::configure_concrete_node<ReplayablePass>(graph);
    auto second = details::configure_concrete_node<ReplayablePass>(graph);
    auto const bundles = std::array{first.node_bundle_handle(), second.node_bundle_handle()};
    first(second);
    second(static_cast<SamplePortRef>(first).detach(1));
    graph.outputs();
    auto configured = std::move(graph).finish();
    auto plan = build_connection_analysis_plan(configured, 64);
    ASSERT_TRUE(plan) << plan.error();
    for (auto bundle : bundles) {
        auto node = std::ranges::find(plan->nodes, bundle, &graph_jit::detail::PlannedGraphNode::bundle);
        ASSERT_NE(node, plan->nodes.end());
        EXPECT_EQ(node->replay_mode, TickReplayMode::enabled);
        EXPECT_EQ(node->tick_output_coverage.size(), 1u);
        EXPECT_TRUE(node->full_live_tick_coverage);
        EXPECT_FALSE(node->contextually_replayable);
    }
    EXPECT_FALSE(plan->background.requires_live_tick_coverage);
}
