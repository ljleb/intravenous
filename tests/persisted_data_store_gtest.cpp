#include <intravenous/execution/background/background_evaluation_transaction.h>
#include <intravenous/execution/storage/persisted_data_store.h>
#include <intravenous/execution/storage/project_audio_recording.h>
#include <intravenous/execution/storage/realtime_produced_record.h>
#include <intravenous/execution/storage/realtime_persisted_state.h>
#include <intravenous/execution/tick_invocation_frame.h>
#include <intravenous/wav.h>

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

iv::GlobalIndex index(std::int64_t value)
{
    return iv::GlobalIndex::from_signed(value);
}

iv::GlobalIndexRange range(std::int64_t begin, std::uint64_t extent)
{
    return {.begin = index(begin), .extent = extent};
}

iv::ContinuousValueStorageGeometry sample_geometry()
{
    return *iv::continuous_value_storage_geometry(
        iv::ContinuousValueTypeId::sample, std::nullopt);
}

iv::PersistedOutputId stable_output(iv::PortKind kind, char const* name)
{
    return iv::graph_jit::StableOutputPortId{
        .node = {
            .graph = "project",
            .symbolic_node = "source",
            .direct_member = 0,
        },
        .kind = kind,
        .port_name = name,
        .port_index = 0,
    };
}

iv::PersistedOutputId local_output(
    iv::PortKind kind,
    iv::graph_jit::BackgroundPortIndex port)
{
    return iv::GenerationLocalPersistedOutputId{
        .generation = 1,
        .port = port,
        .kind = kind,
    };
}

iv::ReflectedContinuousPortStorageBinding sample_storage_binding(
    std::span<iv::Sample> samples,
    iv::ChannelLayout layout = iv::mono_planar_channel_layout)
{
    auto const geometry = iv::continuous_value_storage_geometry(
        iv::ContinuousValueTypeId::sample, std::nullopt);
    IV_ASSERT(geometry.has_value(),
        "Sample must have a registered continuous storage geometry");
    iv::ReflectedContinuousPortStorageBinding result{
        .geometry = *geometry,
        .value_capacity = samples.size(),
        .channel_layout = layout,
    };
    result.channels[0] = {
        .storage = reinterpret_cast<std::byte*>(samples.data()),
        .value_capacity = samples.size(),
        .value_stride_bytes = sizeof(iv::Sample),
    };
    return result;
}

iv::ReflectedContinuousOutputPortBinding sample_output_binding(
    std::span<iv::Sample> samples,
    std::size_t history,
    std::size_t latency,
    iv::OutputDisposition disposition,
    iv::ChannelLayout layout = iv::mono_planar_channel_layout)
{
    return {
        .storage = sample_storage_binding(samples, layout),
        .history = history,
        .latency = latency,
        .disposition = disposition,
    };
}

iv::PersistedSampleRegion sample_region(
    iv::PersistedOutputHandle output,
    iv::GlobalIndexRange selected,
    float first,
    iv::ChannelLayout layout = iv::mono_interleaved_channel_layout)
{
    std::vector<iv::Sample> values;
    values.reserve(static_cast<std::size_t>(selected.extent));
    for (std::uint64_t offset = 0; offset < selected.extent; ++offset) {
        values.push_back(first + static_cast<float>(offset));
    }
    return {
        .output = output,
        .range = selected,
        .layout = layout,
        .values = std::move(values),
    };
}

iv::PersistedEventChunk event_chunk(
    iv::PersistedOutputHandle output,
    iv::GlobalIndexRange selected,
    std::initializer_list<std::int64_t> times)
{
    iv::PersistedEventChunk result{
        .output = output,
        .range = selected,
        .type = iv::EventTypeId::trigger,
    };
    for (auto time : times) {
        result.events.push_back({
            .time = index(time),
            .value = iv::TriggerEvent{},
        });
    }
    return result;
}

TEST(PersistedDataStore, ReusedOutputKeepsRegionStorageAndDoesNotRollBackAnotherOutput)
{
    using namespace iv;
    PersistedDataStore store;
    auto const samples = store.resolve_output(stable_output(PortKind::sample, "reused"));
    auto const events = store.resolve_output(stable_output(PortKind::event, "unchanged-events"));
    auto const recording = store.resolve_output(stable_output(PortKind::sample, "recording"));
    auto seed = store.begin_candidate(1);
    seed.overwrite(sample_region(samples, range(0, 4), 2.0f));
    seed.overwrite(event_chunk(events, range(0, 4), {1, 3}));
    seed.overwrite(sample_region(recording, range(0, 4), 5.0f));
    ASSERT_EQ(store.publish(std::move(seed)), PersistedDataPublishResult::published);
    auto reader = store.register_reader();
    auto old = reader.pin();
    auto const* region = old->find_sample_region(samples, index(1));
    ASSERT_NE(region, nullptr);
    auto const* data = region->storage_data();

    auto edit = store.begin_candidate(2);
    edit.overwrite(sample_region(samples, range(0, 4), 9.0f));
    edit.overwrite(sample_region(recording, range(0, 4), 6.0f));
    edit.erase_output(events);
    ASSERT_EQ(store.publish(std::move(edit)), PersistedDataPublishResult::published);
    auto reuse = store.begin_candidate(2);
    EXPECT_FALSE(reuse.working_snapshot().shares_output_with(old.snapshot(), samples));
    reuse.reuse_output(old.snapshot(), samples);
    reuse.reuse_output(old.snapshot(), events);
    EXPECT_TRUE(reuse.working_snapshot().shares_output_with(old.snapshot(), samples));
    EXPECT_TRUE(reuse.working_snapshot().shares_output_with(old.snapshot(), events));
    EXPECT_FALSE(reuse.working_snapshot().shares_output_with(old.snapshot(), recording));
    auto const* retained = reuse.working_snapshot().find_sample_region(samples, index(1));
    ASSERT_NE(retained, nullptr);
    EXPECT_EQ(retained, region);
    EXPECT_EQ(retained->storage_data(), data);
    ASSERT_NE(reuse.working_snapshot().find_sample_region(recording, index(1)), nullptr);
    EXPECT_EQ(reuse.working_snapshot().find_sample_region(recording, index(1))->at(index(1), 0), Sample{7.0f});
    auto const* covered = reuse.working_snapshot().find_event_coverage(events, EventTypeId::trigger);
    ASSERT_NE(covered, nullptr);
    EXPECT_EQ(*covered, (IndexCoverage{range(0, 4)}));
    ASSERT_EQ(store.publish(std::move(reuse)), PersistedDataPublishResult::published);
    // The old root still observes its original recording while the successor
    // keeps the more recent recording and shares the restored output pages.
    EXPECT_EQ(old->find_sample_region(recording, index(1))->at(index(1), 0), Sample{6.0f});
    PersistedDataStore foreign;
    auto const foreign_output = foreign.resolve_output(stable_output(PortKind::sample, "foreign"));
    auto wrong = foreign.begin_candidate(2);
    EXPECT_THROW(wrong.reuse_output(old.snapshot(), samples), std::invalid_argument);
    EXPECT_FALSE(old->shares_output_with(old.snapshot(), foreign_output));
}

TEST(TickMaterializationSnapshot,
     CarryForwardSharesOnlyRetainedRegionsNotReplacedByNewMaterialization)
{
    auto previous_sample = iv::make_tick_materialized_sample_input(
        1,
        iv::mono_interleaved_channel_layout,
        {0},
        std::vector<iv::GlobalIndexRange>{
            range(0, 3), range(3, 2), range(5, 3)},
        {0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f});
    auto previous_event = iv::make_tick_materialized_event_input(
        2,
        iv::EventTypeId::trigger,
        std::vector<iv::GlobalIndexRange>{
            range(0, 3), range(3, 2), range(5, 3)},
        {
            {{.time = index(1), .value = iv::TriggerEvent{}}},
            {{.time = index(3), .value = iv::TriggerEvent{}}},
            {
                {.time = index(5), .value = iv::TriggerEvent{}},
                {.time = index(7), .value = iv::TriggerEvent{}},
            },
        },
        {});
    iv::TickMaterializationSnapshot previous{
        4,
        1,
        {},
        {std::move(previous_sample)},
        {std::move(previous_event)},
    };

    auto replacement_sample = iv::make_tick_materialized_sample_input(
        1,
        iv::mono_interleaved_channel_layout,
        {0},
        std::vector<iv::GlobalIndexRange>{range(3, 2)},
        {30.0f, 40.0f});
    auto replacement_event = iv::make_tick_materialized_event_input(
        2,
        iv::EventTypeId::trigger,
        std::vector<iv::GlobalIndexRange>{range(3, 2)},
        {{{.time = index(4), .value = iv::TriggerEvent{}}}},
        {});
    iv::TickMaterializationSnapshot current{
        4,
        2,
        {},
        {std::move(replacement_sample)},
        {std::move(replacement_event)},
    };
    iv::IndexCoverage retained_coverage{range(0, 3)};
    retained_coverage.include(range(5, 3));
    std::array realization{
        iv::TickMaterializationRetention{
            .port = 1,
            .retained = retained_coverage,
            .logical_regions = {range(0, 3), range(3, 2), range(5, 3)},
            .input_access = iv::InputAccessKind::coverage,
        },
        iv::TickMaterializationRetention{
            .port = 2,
            .retained = retained_coverage,
            .logical_regions = {range(0, 3), range(3, 2), range(5, 3)},
            .input_access = iv::InputAccessKind::coverage,
        },
    };

    current.carry_forward(previous, realization);

    auto const* sample = current.find_sample(1);
    ASSERT_NE(sample, nullptr);
    EXPECT_FLOAT_EQ(sample->at(index(2), 0).value, 2.0f);
    EXPECT_FLOAT_EQ(sample->at(index(3), 0).value, 30.0f);
    EXPECT_FLOAT_EQ(sample->at(index(4), 0).value, 40.0f);
    EXPECT_FLOAT_EQ(sample->at(index(5), 0).value, 5.0f);
    auto const* event = current.find_event(2);
    ASSERT_NE(event, nullptr);
    std::vector<std::int64_t> times;
    event->for_each(
        range(0, 8),
        &times,
        [](void* opaque, iv::TimedEvent const& value) {
            static_cast<std::vector<std::int64_t>*>(opaque)->push_back(
                value.time.signed_value());
        });
    EXPECT_EQ(times, (std::vector<std::int64_t>{1, 4, 5, 7}));
}

TEST(TickMaterializationSnapshot,
     CarryForwardUsesCurrentLogicalOrderForNonAdjacentReplacements)
{
    auto const first = range(0, 2);
    auto const retained_middle = range(10, 2);
    auto previous_sample = iv::make_tick_materialized_sample_input(
        1,
        iv::mono_planar_channel_layout,
        {0},
        std::vector<iv::GlobalIndexRange>{
            first, retained_middle, first},
        {1.0f, 1.0f, 3.0f, 3.0f, 2.0f, 2.0f});
    auto previous_event = iv::make_tick_materialized_event_input(
        2,
        iv::EventTypeId::trigger,
        std::vector<iv::GlobalIndexRange>{
            first, retained_middle, first},
        {
            {{.time = index(0), .value = iv::TriggerEvent{}}},
            {{.time = index(10), .value = iv::TriggerEvent{}}},
            {{.time = index(1), .value = iv::TriggerEvent{}}},
        },
        {});
    iv::TickMaterializationSnapshot previous{
        4,
        1,
        {},
        {std::move(previous_sample)},
        {std::move(previous_event)},
    };

    auto replacement_sample = iv::make_tick_materialized_sample_input(
        1,
        iv::mono_planar_channel_layout,
        {0},
        std::vector<iv::GlobalIndexRange>{first, first},
        {10.0f, 10.0f, 20.0f, 20.0f});
    auto replacement_event = iv::make_tick_materialized_event_input(
        2,
        iv::EventTypeId::trigger,
        std::vector<iv::GlobalIndexRange>{first, first},
        {
            {{.time = index(0), .value = iv::TriggerEvent{}}},
            {{.time = index(1), .value = iv::TriggerEvent{}}},
        },
        {});
    iv::TickMaterializationSnapshot current{
        4,
        2,
        {},
        {std::move(replacement_sample)},
        {std::move(replacement_event)},
    };
    std::array realization{
        iv::TickMaterializationRetention{
            .port = 1,
            .retained = iv::IndexCoverage{retained_middle},
            .logical_regions = {first, retained_middle, first},
            .input_access = iv::InputAccessKind::coverage,
        },
        iv::TickMaterializationRetention{
            .port = 2,
            .retained = iv::IndexCoverage{retained_middle},
            .logical_regions = {first, retained_middle, first},
            .input_access = iv::InputAccessKind::coverage,
        },
    };

    current.carry_forward(previous, realization);

    auto const* sample = current.find_sample(1);
    ASSERT_NE(sample, nullptr);
    ASSERT_EQ(sample->regions.size(), 3u);
    EXPECT_EQ(sample->regions[0].range, first);
    EXPECT_EQ(sample->regions[1].range, retained_middle);
    EXPECT_EQ(sample->regions[2].range, first);
    EXPECT_FLOAT_EQ(sample->regions[0].values->front().value, 10.0f);
    EXPECT_FLOAT_EQ(sample->regions[1].values->front().value, 3.0f);
    EXPECT_FLOAT_EQ(sample->regions[2].values->front().value, 20.0f);

    auto const* event = current.find_event(2);
    ASSERT_NE(event, nullptr);
    ASSERT_EQ(event->chunks.size(), 3u);
    EXPECT_EQ(event->chunks[0].range, first);
    EXPECT_EQ(event->chunks[1].range, retained_middle);
    EXPECT_EQ(event->chunks[2].range, first);
    EXPECT_EQ(event->chunks[0].events->front().time, index(0));
    EXPECT_EQ(event->chunks[1].events->front().time, index(10));
    EXPECT_EQ(event->chunks[2].events->front().time, index(1));
}

TEST(TickMaterializationSnapshot,
     CarryForwardReplacesContentWindowWithoutClippingItsLogicalRegion)
{
    auto previous_sample = iv::make_tick_materialized_sample_input(
        1,
        iv::mono_planar_channel_layout,
        {0},
        std::vector<iv::GlobalIndexRange>{range(0, 8)},
        {0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f});
    previous_sample.logical_regions = {range(0, 8)};
    previous_sample.regions[0].logical_region_index = 0;
    iv::TickMaterializationSnapshot previous{
        4,
        1,
        {},
        {std::move(previous_sample)},
        {},
    };

    auto replacement_sample = iv::make_tick_materialized_sample_input(
        1,
        iv::mono_planar_channel_layout,
        {0},
        std::vector<iv::GlobalIndexRange>{range(3, 2)},
        {30.0f, 40.0f});
    replacement_sample.logical_regions = {range(0, 8)};
    replacement_sample.regions[0].logical_region_index = 0;
    iv::TickMaterializationSnapshot current{
        4,
        2,
        {},
        {std::move(replacement_sample)},
        {},
    };
    std::array realization{iv::TickMaterializationRetention{
        .port = 1,
        .retained = iv::IndexCoverage{range(0, 8)},
        .logical_regions = {range(0, 8)},
        .input_access = iv::InputAccessKind::coverage,
    }};

    current.carry_forward(previous, realization);
    auto const* input = current.find_sample(1);
    ASSERT_NE(input, nullptr);
    ASSERT_EQ(input->region_views.size(), 1u);
    EXPECT_EQ(input->region_views.front().range, range(0, 8));
    EXPECT_EQ(input->coverage, iv::IndexCoverage{range(0, 8)});
    std::array<float, 8> const expected{0, 1, 2, 30, 40, 5, 6, 7};
    for (std::size_t frame = 0; frame < expected.size(); ++frame)
        EXPECT_FLOAT_EQ(input->at(index(static_cast<std::int64_t>(frame)), 0).value, expected[frame]);
    ASSERT_EQ(input->regions.size(), 3u);
    EXPECT_EQ(input->regions[1].values, previous.find_sample(1)->regions[0].values);
    EXPECT_EQ(input->regions[2].values, previous.find_sample(1)->regions[0].values);
}

TEST(TickMaterializationSnapshot, CarriesPreparedWindowsByLogicalRegionIdentityAfterReordering)
{
    auto source = iv::make_tick_materialized_sample_input(1, iv::mono_planar_channel_layout,
        {0}, std::vector{range(1, 2), range(21, 2)}, {1.0f, 2.0f, 21.0f, 22.0f});
    source.logical_regions = {range(0, 10), range(20, 10)};
    source.regions[0].logical_region_index = 0;
    source.regions[1].logical_region_index = 1;
    iv::TickMaterializationSnapshot previous{4, 1, {}, {std::move(source)}, {}};
    auto replacement = iv::make_tick_materialized_sample_input(1, iv::mono_planar_channel_layout,
        {0}, std::vector{range(23, 1)}, {123.0f});
    replacement.logical_regions = {range(20, 10), range(0, 10)};
    replacement.regions[0].logical_region_index = 0;
    iv::TickMaterializationSnapshot current{4, 2, {}, {std::move(replacement)}, {}};
    std::array retention{iv::TickMaterializationRetention{.port = 1,
        .retained = iv::IndexCoverage{range(1, 2), range(21, 2)},
        .logical_regions = {range(20, 10), range(0, 10)},
        .input_access = iv::InputAccessKind::coverage,
    }};
    current.carry_forward(previous, retention);
    auto const* input = current.find_sample(1);
    ASSERT_NE(input, nullptr);
    ASSERT_EQ(input->region_views.size(), 2u);
    EXPECT_EQ(input->region_views[0].range, range(20, 10));
    EXPECT_EQ(input->region_views[1].range, range(0, 10));
    EXPECT_FLOAT_EQ(iv::ContinuousRegion<iv::Sample>{input->region_views[0]}.at(index(21)).value, 21.0f);
    EXPECT_FLOAT_EQ(iv::ContinuousRegion<iv::Sample>{input->region_views[0]}.at(index(23)).value, 123.0f);
    EXPECT_FLOAT_EQ(iv::ContinuousRegion<iv::Sample>{input->region_views[1]}.at(index(1)).value, 1.0f);
    EXPECT_EQ(input->regions.back().values, previous.find_sample(1)->regions[0].values);
}

TEST(TickMaterializationSnapshot,
     CarryForwardRetainsACompleteOverlappingLogicalRegion)
{
    auto previous_sample = iv::make_tick_materialized_sample_input(
        1,
        iv::mono_planar_channel_layout,
        {0},
        std::vector<iv::GlobalIndexRange>{range(0, 8)},
        {0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f});
    iv::TickMaterializationSnapshot previous{
        4,
        1,
        {},
        {std::move(previous_sample)},
        {},
    };
    iv::TickMaterializationSnapshot current{4, 2, {}, {}, {}};
    std::array realization{iv::TickMaterializationRetention{
        .port = 1,
        .retained = iv::IndexCoverage{range(0, 8)},
        .logical_regions = {range(0, 8)},
        .input_access = iv::InputAccessKind::coverage,
    }};

    current.carry_forward(previous, realization);

    auto const* sample = current.find_sample(1);
    ASSERT_NE(sample, nullptr);
    ASSERT_EQ(sample->regions.size(), 1u);
    EXPECT_EQ(sample->regions.front().range, range(0, 8));
    EXPECT_FLOAT_EQ(sample->at(index(6), 0).value, 6.0f);
}

TEST(TickMaterializationSnapshot, SequentialWindowsRetainPartialSamplesAndEventsWithoutCopyingPayloads)
{
    auto samples = iv::make_tick_materialized_sample_input(1, iv::mono_planar_channel_layout,
        {0}, std::vector{range(0, 8)}, {0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f});
    auto events = iv::make_tick_materialized_event_input(2, iv::EventTypeId::trigger,
        iv::IndexCoverage{range(0, 8)},
        {{.time = index(1), .value = iv::TriggerEvent{}}, {.time = index(3), .value = iv::TriggerEvent{}},
         {.time = index(5), .value = iv::TriggerEvent{}}, {.time = index(6), .value = iv::TriggerEvent{}},
         {.time = index(7), .value = iv::TriggerEvent{}}}, {1, 3, 5, 6, 7});
    iv::TickMaterializationSnapshot previous{4, 1, {}, {std::move(samples)}, {std::move(events)}};
    auto replacement = iv::make_tick_materialized_sample_input(1, iv::mono_planar_channel_layout,
        {0}, std::vector{range(6, 4)}, {60.0f, 70.0f, 80.0f, 90.0f});
    auto replacement_events = iv::make_tick_materialized_event_input(2, iv::EventTypeId::trigger,
        iv::IndexCoverage{range(6, 4)},
        {{.time = index(6), .value = iv::TriggerEvent{}}, {.time = index(9), .value = iv::TriggerEvent{}}}, {60, 90});
    iv::TickMaterializationSnapshot current{4, 2, {}, {std::move(replacement)}, {std::move(replacement_events)}};
    std::array retention{
        iv::TickMaterializationRetention{.port = 1, .retained = iv::IndexCoverage{range(2, 6)},
            .input_access = iv::InputAccessKind::sequential},
        iv::TickMaterializationRetention{.port = 2, .retained = iv::IndexCoverage{range(2, 6)},
            .input_access = iv::InputAccessKind::sequential}};
    current.carry_forward(previous, retention);
    auto const* actual = current.find_sample(1);
    ASSERT_NE(actual, nullptr);
    EXPECT_EQ(actual->coverage, iv::IndexCoverage{range(2, 8)});
    std::array<float, 8> const expected{2, 3, 4, 5, 60, 70, 80, 90};
    for (std::size_t i = 0; i < expected.size(); ++i)
        EXPECT_FLOAT_EQ(actual->at(index(static_cast<std::int64_t>(i + 2)), 0).value, expected[i]);
    ASSERT_EQ(actual->regions.size(), 2u);
    EXPECT_EQ(actual->regions.front().values, previous.find_sample(1)->regions.front().values);
    EXPECT_EQ(actual->regions.front().first_frame, 2u);
    auto const* actual_events = current.find_event(2);
    ASSERT_NE(actual_events, nullptr);
    EXPECT_EQ(actual_events->coverage, iv::IndexCoverage{range(2, 8)});
    std::vector<std::pair<std::int64_t, std::size_t>> observed;
    actual_events->for_each_indexed(range(2, 8), &observed,
        +[](void* data, iv::TimedEvent const& event, std::size_t source) {
            static_cast<decltype(observed)*>(data)->emplace_back(event.time.signed_value(), source);
        });
    EXPECT_EQ(observed, (decltype(observed){{3, 3}, {5, 5}, {6, 60}, {9, 90}}));
    ASSERT_EQ(actual_events->chunks.size(), 2u);
    EXPECT_EQ(actual_events->chunks.front().events, previous.find_event(2)->chunks.front().events);
}

TEST(TickMaterializationSnapshot, SequentialEmptyEventWindowsRetainKnownCoverageAcrossPartialReplacement)
{
    auto events = iv::make_tick_materialized_event_input(2, iv::EventTypeId::trigger,
        iv::IndexCoverage{range(0, 8)}, {}, {});
    iv::TickMaterializationSnapshot previous{4, 1, {}, {}, {std::move(events)}};
    auto replacement = iv::make_tick_materialized_event_input(2, iv::EventTypeId::trigger,
        iv::IndexCoverage{range(4, 4)}, {}, {});
    iv::TickMaterializationSnapshot current{4, 2, {}, {}, {std::move(replacement)}};
    std::array retention{iv::TickMaterializationRetention{.port = 2,
        .retained = iv::IndexCoverage{range(0, 6)}, .input_access = iv::InputAccessKind::sequential}};
    current.carry_forward(previous, retention);
    auto const* input = current.find_event(2);
    ASSERT_NE(input, nullptr);
    EXPECT_EQ(input->coverage, iv::IndexCoverage{range(0, 8)});
    ASSERT_NE(input->merged_events, nullptr);
    EXPECT_TRUE(input->merged_events->empty());
}

std::vector<std::byte> queued_bytes(iv::PinnedBlockPrefix const& prefix)
{
    std::vector<std::byte> result;
    prefix.for_each([&](iv::AsyncQueueBlock const& block) {
        result.insert(
            result.end(),
            block.used_storage().begin(),
            block.used_storage().end());
    });
    return result;
}

void no_op_background(
    iv::graph_jit::BackgroundEvaluationCall*)
{}

iv::CompiledGraph queued_persisted_graph(
    iv::PortKind kind,
    iv::ContinuousValueStorageGeometry geometry = sample_geometry())
{
    using namespace iv::graph_jit;
    iv::CompiledGraph graph;
    graph.project_generation = 1;
    graph.specialization.sample_rate = 48000;
    graph.specialization.block_size = 4;
    auto& plan = graph.background_evaluation_plan;
    plan.nodes = {{
        .outputs = {0},
        .accumulators = {
            .output_change_begin = 0,
            .output_change_count = 1,
            .output_requirement_begin = 0,
            .output_requirement_count = 1,
        },
    }};
    plan.ports = {{
        .node = 0,
        .configured_port = {0, kind, 0},
        .kind = kind,
        .direction = PortDirection::output,
        .persisted_tick_output = true,
        .realization = iv::OutputRealization::buffered,
        .sample_layout = iv::mono_interleaved_channel_layout,
        .continuous_geometry = kind == iv::PortKind::sample
            ? geometry
            : iv::ContinuousValueStorageGeometry{},
        .event_type = iv::EventTypeId::trigger,
        .accumulators = {
            .output_change = 0,
            .output_requirement = 0,
        },
    }};
    plan.storage.ports = {{
        .kind = kind,
        .storage = PortStorageKind::persisted_data,
        .source_port = iv::NodeBundlePortId{0, kind, 0},
        .output_port = 0,
        .sample_layout = iv::mono_interleaved_channel_layout,
        .continuous_geometry = kind == iv::PortKind::sample
            ? geometry
            : iv::ContinuousValueStorageGeometry{},
        .sample_channels = kind == iv::PortKind::sample
            ? std::vector<std::size_t>{0}
            : std::vector<std::size_t>{},
        .event_type = iv::EventTypeId::trigger,
    }};
    plan.runtime.node_operations.resize(1);
    plan.runtime.node_replay_invocations.resize(1);
    plan.runtime.port_bindings.resize(1);
    plan.accumulators = {
        .output_change_count = 1,
        .output_requirement_count = 1,
    };
    graph.background_operations = {
        .propagate_forward = &no_op_background,
        .propagate_reverse = &no_op_background,
        .evaluate = &no_op_background,
    };
    return graph;
}

iv::graph_jit::BackgroundEvaluationPlan direct_tick_plan(
    iv::PortKind kind,
    iv::ContinuousValueStorageGeometry geometry = sample_geometry(),
    std::int32_t absolute_pace_exponent = 0)
{
    using namespace iv::graph_jit;
    BackgroundEvaluationPlan plan;
    plan.nodes = {
        BackgroundNodePlan{.outputs = {0}},
        BackgroundNodePlan{.inputs = {1}},
    };
    plan.ports = {
        BackgroundPortPlan{
            .node = 0,
            .configured_port = {0, kind, 0},
            .kind = kind,
            .direction = PortDirection::output,
            .persisted_tick_output = true,
            // Individual capture cases set latency when they exercise finalization.
            .output_history = 1,
            .output_latency = 0,
            .realization = iv::OutputRealization::buffered,
            .sample_layout = iv::mono_interleaved_channel_layout,
            .continuous_geometry = kind == iv::PortKind::sample
                ? geometry
                : iv::ContinuousValueStorageGeometry{},
            .absolute_pace_exponent = kind == iv::PortKind::sample
                ? absolute_pace_exponent
                : 0,
            .event_type = iv::EventTypeId::trigger,
            .max_events_per_index = 1.0,
        },
        BackgroundPortPlan{
            .node = 1,
            .configured_port = {1, kind, 0},
            .kind = kind,
            .direction = PortDirection::input,
            .input_access = iv::InputAccessKind::coverage,
            .random_access_input = true,
            .sample_layout = iv::mono_interleaved_channel_layout,
            .continuous_geometry = kind == iv::PortKind::sample
                ? geometry
                : iv::ContinuousValueStorageGeometry{},
            .absolute_pace_exponent = kind == iv::PortKind::sample
                ? absolute_pace_exponent
                : 0,
            .event_type = iv::EventTypeId::trigger,
        },
    };
    plan.storage.ports = {{
        .kind = kind,
        .storage = PortStorageKind::persisted_data,
        .source_port = iv::NodeBundlePortId{0, kind, 0},
        .output_port = 0,
        .sample_layout = iv::mono_interleaved_channel_layout,
        .continuous_geometry = kind == iv::PortKind::sample
            ? geometry
            : iv::ContinuousValueStorageGeometry{},
        .sample_channels = kind == iv::PortKind::sample
            ? std::vector<std::size_t>{0}
            : std::vector<std::size_t>{},
        .event_type = iv::EventTypeId::trigger,
    }};
    if (kind == iv::PortKind::sample) {
        plan.sample_target_subsets = {{
            .port = {1, kind, 0},
            .target_layout = iv::mono_interleaved_channel_layout,
            .access = PlannedDestinationAccess::random_access,
            .channels = {{1, 0, 0}},
        }};
        plan.storage.ports[0].source_subsets = {0};
        plan.storage.ports[0].target_subsets = {0};
        plan.storage.sample_target_storage = {{0}};
        plan.storage.direct_samples = {{
            .target_subset = 0,
            .target_channel = 0,
            .source_subset = 0,
            .source_channel = 0,
            .storage = 0,
            .delivery =
                PlannedDeliveryMechanism::persisted_tick_to_random_access,
        }};
        plan.tick_runtime.random_access_sample_inputs = {{
            .port = 1,
            .reads = {{.storage = 0, .direct = true}},
            .direct_persisted_storage = 0,
        }};
        plan.tick_runtime.sample_captures = {{
            .port = 0,
            .maximum_block_size = 4,
            .maximum_invocations_per_callback = 1,
        }};
        plan.tick_runtime.nodes = {
            TickNodeInvocationPlan{
                .sample_capture_begin = 0,
                .sample_capture_count = 1,
            },
            TickNodeInvocationPlan{
                .random_access_sample_begin = 0,
                .random_access_sample_count = 1,
                .sample_capture_begin = 1,
            },
        };
    } else {
        plan.event_target_subsets = {{
            .port = {1, 0},
            .type = iv::EventTypeId::trigger,
            .access = PlannedDestinationAccess::random_access,
        }};
        plan.storage.direct_events = {{
            .target_subset = 0,
            .storage = 0,
        }};
        plan.tick_runtime.random_access_event_inputs = {{
            .port = 1,
            .reads = {{.storage = 0, .direct = true}},
            .direct_persisted_storage = 0,
        }};
        plan.tick_runtime.event_captures = {{
            .port = 0,
            .maximum_block_size = 4,
            .maximum_invocations_per_callback = 1,
            .event_acceptance_capacity = 8,
        }};
        plan.tick_runtime.nodes = {
            TickNodeInvocationPlan{
                .event_capture_begin = 0,
                .event_capture_count = 1,
            },
            TickNodeInvocationPlan{
                .random_access_event_begin = 0,
                .random_access_event_count = 1,
                .event_capture_begin = 1,
            },
        };
    }
    return plan;
}

iv::graph_jit::BackgroundEvaluationPlan sequential_tick_sample_plan()
{
    auto plan = direct_tick_plan(iv::PortKind::sample);
    auto& input = plan.ports[1];
    input.random_access_input = false;
    input.tick_sequential_input = true;
    input.sample_neutral_value = -0.25f;
    input.sequential_history = 2;

    auto& storage = plan.storage.ports[0];
    storage.storage = iv::graph_jit::PortStorageKind::tick_random_access;
    storage.output_port.reset();
    plan.storage.direct_samples[0].delivery =
        iv::graph_jit::PlannedDeliveryMechanism::tock_to_sequential;
    plan.tick_runtime.random_access_sample_inputs.clear();
    plan.tick_runtime.sample_captures.clear();
    plan.tick_runtime.sequential_sample_inputs = {{
        .port = 1,
        .reads = {{.storage = 0, .direct = true}},
    }};
    plan.tick_runtime.nodes[0] = {};
    plan.tick_runtime.nodes[1] = {
        .sequential_sample_begin = 0,
        .sequential_sample_count = 1,
    };
    return plan;
}

iv::graph_jit::BackgroundEvaluationPlan sequential_tick_fft_plan()
{
    auto plan = sequential_tick_sample_plan();
    auto const geometry = *iv::continuous_value_storage_geometry(
        iv::ContinuousValueTypeId::fft_block, std::size_t{2});
    plan.ports[0].continuous_geometry = geometry;
    plan.ports[1].continuous_geometry = geometry;
    plan.storage.ports[0].continuous_geometry = geometry;
    plan.sample_target_subsets[0].geometry = geometry;
    return plan;
}

bool initialize_fft_sequential_values(
    iv::graph_jit::BackgroundPortIndex port,
    std::byte* destination,
    std::size_t byte_count)
{
    if (port != 1 || byte_count % sizeof(iv::FFTBin) != 0) return false;
    auto values = std::span{
        reinterpret_cast<iv::FFTBin*>(destination),
        byte_count / sizeof(iv::FFTBin)};
    std::ranges::fill(values, iv::FFTBin{1.0f, 2.0f});
    return true;
}

bool combine_fft_sequential_values(
    iv::graph_jit::BackgroundPortIndex port,
    std::byte* destination,
    std::byte const* source,
    std::size_t byte_count)
{
    if (port != 1 || byte_count % sizeof(iv::FFTBin) != 0) return false;
    auto output = std::span{
        reinterpret_cast<iv::FFTBin*>(destination),
        byte_count / sizeof(iv::FFTBin)};
    auto input = std::span{
        reinterpret_cast<iv::FFTBin const*>(source), output.size()};
    for (std::size_t index = 0; index < output.size(); ++index) {
        output[index] += input[index];
    }
    return true;
}

// Reads frame offset of the current window exactly as generated execution
// addresses a Sequential binding: from the binding's own sequential begin
// index.
iv::Sample sequential_sample_at(
    iv::ReflectedContinuousInputPortBinding const& binding,
    std::size_t offset,
    std::size_t channel = 0)
{
    auto const& selected = binding.storage.channels[channel];
    auto const index = binding.sequential_begin_index + offset
        - selected.value_delay;
    auto const slot = static_cast<std::size_t>(
        index & (selected.value_capacity - 1));
    auto const* value = reinterpret_cast<iv::Sample const*>(
        selected.storage + slot * selected.value_stride_bytes);
    return *value;
}

std::span<iv::FFTBin const> sequential_fft_at(
    iv::ReflectedContinuousInputPortBinding const& binding,
    std::size_t offset,
    std::size_t channel = 0)
{
    auto const& selected = binding.storage.channels[channel];
    auto const index = binding.sequential_begin_index + offset
        - selected.value_delay;
    auto const slot = static_cast<std::size_t>(
        index & (selected.value_capacity - 1));
    auto const* value = reinterpret_cast<iv::FFTBin const*>(
        selected.storage + slot * selected.value_stride_bytes);
    return {value, binding.storage.geometry.elements_per_value};
}

void append_record(
    iv::ProducerReserve& reserve,
    iv::ProducedBlockChain& chain,
    iv::ProducedBlockWriter& writer,
    iv::RealtimeProducedRecordHeader header,
    std::span<std::byte const> payload = {})
{
    ASSERT_TRUE(writer.ensure_capacity(chain, reserve, sizeof(header) + payload.size()));
    ASSERT_TRUE(writer.append(std::as_bytes(std::span{&header, 1u})));
    if (!payload.empty()) ASSERT_TRUE(writer.append(payload));
}

void publish_record(
    iv::ProducerReserve& reserve,
    iv::PendingQueue& pending,
    iv::RealtimeProducedRecordHeader header,
    std::span<std::byte const> payload = {})
{
    iv::ProducedBlockChain chain;
    iv::ProducedBlockWriter writer;
    append_record(reserve, chain, writer, header, payload);
    ASSERT_TRUE(pending.publish(std::move(chain)));
}

static_assert(noexcept(
    std::declval<iv::PersistedDataStore::ReaderSlot&>().pin()));
static_assert(std::is_nothrow_destructible_v<
    iv::PersistedDataStore::ReaderPin>);
static_assert(std::is_nothrow_constructible_v<
    iv::TickInvocationFrame,
    iv::PersistedDataStore::ReaderSlot&,
    iv::TickMaterializationStore::ReaderSlot&,
    iv::TickInvocationWorkspace&,
    iv::GlobalIndex,
    std::size_t>);

TEST(PersistedDataStore, ResolvesStableTypedStoreLocalHandles)
{
    iv::PersistedDataStore first;
    auto const sample_id = stable_output(iv::PortKind::sample, "samples");
    auto const event_id = stable_output(iv::PortKind::event, "events");

    auto const sample = first.resolve_output(sample_id);
    auto const event = first.resolve_output(event_id);
    EXPECT_TRUE(sample.valid());
    EXPECT_TRUE(event.valid());
    EXPECT_EQ(sample.kind(), iv::PortKind::sample);
    EXPECT_EQ(event.kind(), iv::PortKind::event);
    EXPECT_EQ(first.resolve_output(sample_id), sample);
    EXPECT_NE(sample, event);

    iv::PersistedDataStore second;
    EXPECT_NE(second.resolve_output(sample_id), sample);
}

TEST(PersistedDataStore,
     SampleRegionBatchPreservesOrderOverlapAndExactDuplicates)
{
    iv::PersistedDataStore store;
    auto const output = store.resolve_output(
        stable_output(iv::PortKind::sample, "regions"));
    auto const first = range(10, 3);
    auto const overlap = range(11, 3);
    auto candidate = store.begin_candidate(1);
    candidate.replace_sample_regions(
        output,
        iv::mono_planar_channel_layout,
        *iv::continuous_value_storage_geometry(
            iv::continuous_value_type_id_v<iv::Sample>, std::nullopt),
        iv::IndexCoverage{range(10, 4)},
        std::array{first, overlap, first},
        {
            {0, sample_region(output, first, 1.0f, iv::mono_planar_channel_layout)},
            {1, sample_region(output, overlap, 10.0f, iv::mono_planar_channel_layout)},
            {2, sample_region(output, first, 100.0f, iv::mono_planar_channel_layout)},
        });
    ASSERT_EQ(store.publish(std::move(candidate)),
        iv::PersistedDataPublishResult::published);

    auto reader = store.register_reader();
    auto pinned = reader.pin();
    auto const regions = pinned->sample_regions(
        output, iv::mono_planar_channel_layout);
    auto const views = pinned->sample_region_views(
        output,
        iv::mono_planar_channel_layout,
        *iv::continuous_value_storage_geometry(
            iv::continuous_value_type_id_v<iv::Sample>, std::nullopt));
    ASSERT_EQ(regions.size(), 3u);
    ASSERT_EQ(views.size(), 3u);
    EXPECT_EQ(regions[0].range, first);
    EXPECT_EQ(regions[1].range, overlap);
    EXPECT_EQ(regions[2].range, first);
    EXPECT_FLOAT_EQ(regions[0].at(index(11), 0).value, 2.0f);
    EXPECT_FLOAT_EQ(regions[1].at(index(11), 0).value, 10.0f);
    EXPECT_FLOAT_EQ(regions[2].at(index(11), 0).value, 101.0f);
    EXPECT_NE(views[0].storage, views[1].storage);
    EXPECT_NE(views[0].storage, views[2].storage);
    EXPECT_NE(views[1].storage, views[2].storage);
    EXPECT_EQ(pinned->sample_region_count(), 3u);

    auto selected = store.begin_candidate(1);
    iv::PersistedSampleRegion patch{.output = output, .range = first,
        .layout = iv::mono_planar_channel_layout, .geometry = sample_geometry()};
    patch.set_prepared_windows({
        sample_region(output, range(11, 1), 200.0f, iv::mono_planar_channel_layout)});
    selected.replace_sample_regions(output, iv::mono_planar_channel_layout, sample_geometry(),
        {}, std::array{first, overlap, first}, {{2, std::move(patch)}});
    ASSERT_EQ(store.publish(std::move(selected)), iv::PersistedDataPublishResult::published);
    {
        auto selected_reader = store.register_reader();
        auto update = selected_reader.pin();
        auto const selected_regions = update->sample_regions(output, iv::mono_planar_channel_layout);
        ASSERT_EQ(selected_regions.size(), 3u);
        EXPECT_FLOAT_EQ(selected_regions[0].at(index(11), 0).value, 2.0f);
        EXPECT_FLOAT_EQ(selected_regions[1].at(index(11), 0).value, 10.0f);
        EXPECT_FLOAT_EQ(selected_regions[2].at(index(11), 0).value, 200.0f);
        EXPECT_FLOAT_EQ(selected_regions[2].at(index(12), 0).value, 102.0f);
    }

    auto clipped = store.begin_candidate(2);
    clipped.replace_sample_regions(output, iv::mono_planar_channel_layout,
        sample_geometry(), iv::IndexCoverage{range(11, 1)},
        std::array{first, overlap, first}, {});
    ASSERT_EQ(store.publish(std::move(clipped)), iv::PersistedDataPublishResult::published);
    auto updated_reader = store.register_reader();
    auto updated = updated_reader.pin();
    EXPECT_EQ(updated->sample_regions(output, iv::mono_planar_channel_layout).size(), 3u);
    EXPECT_FALSE(updated->find_sample_coverage(output, iv::mono_planar_channel_layout)->contains(index(11)));
    EXPECT_TRUE(pinned->find_sample_coverage(output, iv::mono_planar_channel_layout)->contains(index(11)));
}

TEST(PersistedDataStore, HugeLogicalRegionSharesPreparedViewsOnUnchangedPagesAcrossRevisions)
{
    iv::PersistedDataStore store;
    auto const output = store.resolve_output(stable_output(iv::PortKind::sample, "huge"));
    auto const logical = range(0, std::uint64_t{1} << 50);
    // Separate pages let the first mapping remain shared. A same-page fill
    // needs copy-on-write; SharedBufferedStorage covers that ownership case.
    auto const later = range(static_cast<std::int64_t>(store.buffered_storage_usage().page_size / sizeof(iv::Sample)) + 100, 2);
    auto fill = [&](std::uint64_t revision, iv::GlobalIndexRange window, float value) {
        iv::PersistedSampleRegion region{.output = output, .range = logical,
            .layout = iv::mono_planar_channel_layout, .geometry = sample_geometry()};
        region.set_prepared_windows({sample_region(output, window, value, iv::mono_planar_channel_layout)});
        auto candidate = store.begin_candidate(revision);
        candidate.replace_sample_regions(output, iv::mono_planar_channel_layout,
            sample_geometry(), {}, std::array{logical}, {{0, std::move(region)}});
        return store.publish(std::move(candidate));
    };
    ASSERT_EQ(fill(1, range(40, 3), 4.0f), iv::PersistedDataPublishResult::published);
    auto reader = store.register_reader();
    auto old = reader.pin();
    auto old_regions = old->sample_regions(output, iv::mono_planar_channel_layout);
    std::weak_ptr<void const> old_version = old->sample_output_owner(output);
    ASSERT_EQ(old_regions.size(), 1u);
    ASSERT_NE(old_regions.front().windows, nullptr);
    auto const* first_storage = old_regions.front().windows->front().storage_data();
    ASSERT_EQ(fill(2, later, 10.0f), iv::PersistedDataPublishResult::published);
    auto current_reader = store.register_reader();
    auto current = current_reader.pin();
    auto regions = current->sample_regions(output, iv::mono_planar_channel_layout);
    ASSERT_EQ(regions.size(), 1u);
    EXPECT_EQ(regions.front().range, logical);
    ASSERT_EQ(regions.front().windows->size(), 2u);
    EXPECT_EQ(regions.front().windows->front().storage_data(), first_storage);
    EXPECT_FLOAT_EQ(regions.front().at(index(41), 0).value, 5.0f);
    EXPECT_FLOAT_EQ(regions.front().at(later.begin, 0).value, 10.0f);
    EXPECT_EQ(*current->find_sample_logical_coverage(output), iv::IndexCoverage{logical});
    EXPECT_EQ(*current->find_sample_coverage(output, iv::mono_planar_channel_layout),
        (iv::IndexCoverage{range(40, 3), later}));
    EXPECT_EQ(*old->find_sample_coverage(output, iv::mono_planar_channel_layout), iv::IndexCoverage{range(40, 3)});
    EXPECT_EQ(old_regions.front().windows->size(), 1u);
    old = {};
    (void)store.reclaim_retired();
    EXPECT_TRUE(old_version.expired());
    EXPECT_EQ(regions.front().windows->front().storage_data(), first_storage);
}

TEST(PersistedDataStore,
     GrowingLogicalRegionKeepsCompletedPagesMappedAcrossShortAppends)
{
    iv::PersistedDataStore store;
    auto const output = store.resolve_output(stable_output(iv::PortKind::sample, "growing"));
    auto const page_frames = store.buffered_storage_usage().page_size / sizeof(iv::Sample);
    auto const logical = range(0, page_frames * 8);
    auto const layout = iv::mono_planar_channel_layout;
    auto append = [&](std::uint64_t revision, iv::GlobalIndexRange window, float value) {
        iv::PersistedSampleRegion write{.output = output, .range = logical,
            .layout = layout, .geometry = sample_geometry()};
        write.set_prepared_windows({sample_region(output, window, value, layout)});
        auto candidate = store.begin_candidate(revision);
        candidate.replace_sample_regions(output, layout, sample_geometry(), {}, std::array{logical},
            {{0, std::move(write)}});
        return store.publish(std::move(candidate));
    };

    auto const tail_begin = static_cast<std::int64_t>(2 * page_frames);
    ASSERT_EQ(append(1, range(0, 2 * page_frames + 1), 1.0f), iv::PersistedDataPublishResult::published);
    auto previous_reader = store.register_reader();
    auto previous = previous_reader.pin();
    auto const& initial = previous->sample_regions(output, layout).front();
    auto const* prefix = initial.prepared_window(index(0));
    ASSERT_NE(prefix, nullptr);
    ASSERT_NE(prefix->storage_data(), nullptr);
    EXPECT_EQ(prefix->range, range(0, 2 * page_frames));

    ASSERT_EQ(append(2, range(tail_begin + 1, 2), 7.0f), iv::PersistedDataPublishResult::published);
    auto reader = store.register_reader();
    auto current = reader.pin();
    auto const& updated = current->sample_regions(output, layout).front();
    ASSERT_EQ(updated.range, logical);
    ASSERT_NE(updated.prepared_window(index(0)), nullptr);
    EXPECT_EQ(updated.prepared_window(index(0))->storage_data(), prefix->storage_data());
    EXPECT_EQ(updated.materialized_coverage(), iv::IndexCoverage{range(0, 2 * page_frames + 3)});
    EXPECT_EQ(initial.materialized_coverage(), iv::IndexCoverage{range(0, 2 * page_frames + 1)});
    EXPECT_FLOAT_EQ(updated.at(index(tail_begin), 0).value, initial.at(index(tail_begin), 0).value);
    EXPECT_FLOAT_EQ(updated.at(index(tail_begin + 1), 0).value, 7.0f);
    EXPECT_FLOAT_EQ(updated.at(index(tail_begin + 2), 0).value, 8.0f);
}

TEST(PersistedDataStore,
     DisjointPartialRegionBatchesConvergeToPublishedLogicalOrder)
{
    iv::PersistedDataStore store;
    auto const output = store.resolve_output(
        stable_output(iv::PortKind::sample, "partially-published-regions"));
    auto const late = range(20, 22);
    auto const early = range(0, 2);
    std::array const logical_order{late, early};

    auto first = store.begin_candidate(1);
    first.replace_sample_regions(
        output,
        iv::mono_planar_channel_layout,
        *iv::continuous_value_storage_geometry(
            iv::continuous_value_type_id_v<iv::Sample>, std::nullopt),
        {},
        logical_order,
        {{1, sample_region(
            output, early, 1.0f, iv::mono_planar_channel_layout)}});
    ASSERT_EQ(store.publish(std::move(first)),
        iv::PersistedDataPublishResult::published);

    auto second = store.begin_candidate(1);
    second.replace_sample_regions(
        output,
        iv::mono_planar_channel_layout,
        *iv::continuous_value_storage_geometry(
            iv::continuous_value_type_id_v<iv::Sample>, std::nullopt),
        {},
        logical_order,
        {{0, sample_region(
            output, late, 20.0f, iv::mono_planar_channel_layout)}});
    ASSERT_EQ(store.publish(std::move(second)),
        iv::PersistedDataPublishResult::published);

    auto reader = store.register_reader();
    auto pinned = reader.pin();
    auto const regions = pinned->sample_regions(
        output, iv::mono_planar_channel_layout);
    ASSERT_EQ(regions.size(), 2u);
    EXPECT_EQ(regions[0].range, late);
    EXPECT_EQ(regions[1].range, early);
    EXPECT_FLOAT_EQ(regions[0].at(index(20), 0).value, 20.0f);
    EXPECT_FLOAT_EQ(regions[1].at(index(0), 0).value, 1.0f);
}

TEST(PersistedDataStore,
     EventRegionBatchPreservesOrderOverlapExactDuplicatesAndMergedTimeline)
{
    iv::PersistedDataStore store;
    auto const output = store.resolve_output(
        stable_output(iv::PortKind::event, "event-regions"));
    auto const first = range(10, 3);
    auto const overlap = range(11, 3);
    auto candidate = store.begin_candidate(1);
    candidate.replace_event_regions(
        output,
        iv::EventTypeId::trigger,
        iv::IndexCoverage{range(10, 4)},
        std::array{first, overlap, first},
        {
            {0, event_chunk(output, first, {10, 12})},
            {1, event_chunk(output, overlap, {11})},
            {2, event_chunk(output, first, {11, 12})},
        });
    ASSERT_EQ(store.publish(std::move(candidate)),
        iv::PersistedDataPublishResult::published);

    auto reader = store.register_reader();
    auto pinned = reader.pin();
    auto const regions = pinned->event_regions(
        output, iv::EventTypeId::trigger);
    auto const ranges = pinned->event_region_ranges(
        output, iv::EventTypeId::trigger);
    ASSERT_EQ(regions.size(), 3u);
    ASSERT_EQ(ranges.size(), 3u);
    EXPECT_EQ(ranges[0], first);
    EXPECT_EQ(ranges[1], overlap);
    EXPECT_EQ(ranges[2], first);
    EXPECT_EQ(regions[0].events.size(), 2u);
    EXPECT_EQ(regions[1].events.size(), 1u);
    EXPECT_EQ(regions[2].events.size(), 2u);

    std::vector<std::int64_t> timeline;
    for (auto const& event : pinned->event_timeline(
             output, iv::EventTypeId::trigger)) {
        timeline.push_back(event.time.signed_value());
    }
    EXPECT_EQ(timeline,
        (std::vector<std::int64_t>{10, 11, 11, 12, 12}));

    auto selected = store.begin_candidate(1);
    selected.replace_event_regions(output, iv::EventTypeId::trigger, {},
        std::array{first, overlap, first}, {{2, {
            .output = output,
            .range = first,
            .type = iv::EventTypeId::trigger,
            .prepared_coverage = iv::IndexCoverage{range(12, 1)},
        }}});
    ASSERT_EQ(store.publish(std::move(selected)), iv::PersistedDataPublishResult::published);
    {
        auto selected_reader = store.register_reader();
        auto update = selected_reader.pin();
        auto const selected_regions = update->event_regions(output, iv::EventTypeId::trigger);
        ASSERT_EQ(selected_regions.size(), 3u);
        ASSERT_EQ(selected_regions[0].events.size(), 2u);
        EXPECT_EQ(selected_regions[0].events.back().time, index(12));
        ASSERT_EQ(selected_regions[2].events.size(), 1u);
        EXPECT_EQ(selected_regions[2].events.front().time, index(11));
        EXPECT_TRUE(selected_regions[2].materialized_coverage().contains(index(12)));
    }

    auto clipped = store.begin_candidate(2);
    clipped.replace_event_regions(output, iv::EventTypeId::trigger,
        iv::IndexCoverage{range(11, 1)}, std::array{first, overlap, first}, {});
    ASSERT_EQ(store.publish(std::move(clipped)), iv::PersistedDataPublishResult::published);
    auto updated_reader = store.register_reader();
    auto updated = updated_reader.pin();
    EXPECT_EQ(updated->event_region_ranges(output, iv::EventTypeId::trigger).size(), 3u);
    EXPECT_FALSE(updated->find_event_coverage(output, iv::EventTypeId::trigger)->contains(index(11)));
    EXPECT_TRUE(pinned->find_event_coverage(output, iv::EventTypeId::trigger)->contains(index(11)));
}

TEST(PersistedDataStore, EmptyPreparedEventWindowIsDistinctFromUnpreparedLogicalCoverage)
{
    iv::PersistedDataStore store;
    auto output = store.resolve_output(stable_output(iv::PortKind::event, "huge-empty-events"));
    auto const logical = range(0, std::uint64_t{1} << 50);
    auto const prepared = iv::IndexCoverage{range(40, 3)};
    auto candidate = store.begin_candidate(1);
    candidate.replace_event_regions(output, iv::EventTypeId::trigger, {}, std::array{logical},
        {{0, {.output = output, .range = logical, .type = iv::EventTypeId::trigger,
              .prepared_coverage = prepared}}});
    ASSERT_EQ(store.publish(std::move(candidate)), iv::PersistedDataPublishResult::published);
    auto reader = store.register_reader();
    auto pinned = reader.pin();
    EXPECT_EQ(*pinned->find_event_logical_coverage(output), iv::IndexCoverage{logical});
    EXPECT_EQ(*pinned->find_event_coverage(output, iv::EventTypeId::trigger), prepared);
    EXPECT_NE(pinned->find_event_chunk(output, index(41)), nullptr);
    EXPECT_EQ(pinned->find_event_chunk(output, index(100)), nullptr);
    ASSERT_EQ(pinned->event_regions(output, iv::EventTypeId::trigger).size(), 1u);
    EXPECT_TRUE(pinned->event_regions(output, iv::EventTypeId::trigger).front().events.empty());
}

TEST(PersistedDataStore,
     AdjacentEventRecordingChunksExposeOneCanonicalRegion)
{
    iv::PersistedDataStore store;
    auto const output = store.resolve_output(
        stable_output(iv::PortKind::event, "recorded-events"));
    auto candidate = store.begin_candidate(1);
    candidate.overwrite(event_chunk(output, range(0, 4), {1, 3}));
    candidate.overwrite(event_chunk(output, range(4, 4), {4, 7}));
    ASSERT_EQ(store.publish(std::move(candidate)),
        iv::PersistedDataPublishResult::published);

    auto reader = store.register_reader();
    auto pinned = reader.pin();
    auto const regions = pinned->event_region_ranges(
        output, iv::EventTypeId::trigger);
    ASSERT_EQ(regions.size(), 1u);
    EXPECT_EQ(regions.front(), range(0, 8));

    std::vector<std::int64_t> events;
    pinned->for_each_event_region(
        output,
        iv::EventTypeId::trigger,
        0,
        regions.front(),
        [&](iv::TimedEvent const& event) {
            events.push_back(event.time.signed_value());
        });
    EXPECT_EQ(events, (std::vector<std::int64_t>{1, 3, 4, 7}));
}

TEST(PersistedDataStore,
     EventRecordingEraseAndRefillSplitsThenRejoinsCanonicalRegions)
{
    iv::PersistedDataStore store;
    auto const output = store.resolve_output(
        stable_output(iv::PortKind::event, "recorded-event-gap"));

    auto seed = store.begin_candidate(1);
    seed.overwrite(event_chunk(output, range(0, 8), {1, 3, 5, 7}));
    ASSERT_EQ(store.publish(std::move(seed)),
        iv::PersistedDataPublishResult::published);

    auto erase = store.begin_candidate(2);
    erase.erase_events(
        output, range(2, 4), iv::EventTypeId::trigger);
    ASSERT_EQ(store.publish(std::move(erase)),
        iv::PersistedDataPublishResult::published);

    auto split_reader = store.register_reader();
    auto split = split_reader.pin();
    auto const split_regions = split->event_region_ranges(
        output, iv::EventTypeId::trigger);
    ASSERT_EQ(split_regions.size(), 2u);
    EXPECT_EQ(split_regions[0], range(0, 2));
    EXPECT_EQ(split_regions[1], range(6, 2));
    std::vector<std::int64_t> split_events;
    for (std::size_t region = 0; region < split_regions.size(); ++region) {
        split->for_each_event_region(
            output,
            iv::EventTypeId::trigger,
            region,
            split_regions[region],
            [&](iv::TimedEvent const& event) {
                split_events.push_back(event.time.signed_value());
            });
    }
    EXPECT_EQ(split_events, (std::vector<std::int64_t>{1, 7}));

    auto refill = store.begin_candidate(3);
    refill.overwrite(event_chunk(output, range(2, 4), {2, 5}));
    ASSERT_EQ(store.publish(std::move(refill)),
        iv::PersistedDataPublishResult::published);

    auto joined_reader = store.register_reader();
    auto joined = joined_reader.pin();
    auto const joined_regions = joined->event_region_ranges(
        output, iv::EventTypeId::trigger);
    ASSERT_EQ(joined_regions.size(), 1u);
    EXPECT_EQ(joined_regions.front(), range(0, 8));
    std::vector<std::int64_t> joined_events;
    joined->for_each_event_region(
        output,
        iv::EventTypeId::trigger,
        0,
        joined_regions.front(),
        [&](iv::TimedEvent const& event) {
            joined_events.push_back(event.time.signed_value());
        });
    EXPECT_EQ(joined_events, (std::vector<std::int64_t>{1, 2, 5, 7}));

    // The snapshot pinned before the refill remains immutable.
    EXPECT_EQ(split->event_region_ranges(
        output, iv::EventTypeId::trigger).size(), 2u);
}

TEST(TickMaterializationSnapshot,
     EventRegionsRemainIndependentAndFlatVisitUsesMergedTimeline)
{
    auto const first = range(10, 3);
    auto const overlap = range(11, 3);
    auto event = [](std::int64_t time) {
        return iv::TimedEvent{
            .time = index(time),
            .value = iv::TriggerEvent{},
        };
    };
    auto input = iv::make_tick_materialized_event_input(
        7,
        iv::EventTypeId::trigger,
        std::vector<iv::GlobalIndexRange>{first, overlap, first},
        std::vector<std::vector<iv::TimedEvent>>{
            {event(10), event(12)},
            {event(11)},
            {event(11), event(12)},
        },
        {});

    std::array<std::vector<iv::GlobalIndex>, 3> region_times;
    for (std::size_t region = 0; region < region_times.size(); ++region) {
        input.for_each_region(
            region,
            input.region_ranges[region],
            &region_times[region],
            +[](void* opaque, iv::TimedEvent const& selected) {
                static_cast<std::vector<iv::GlobalIndex>*>(opaque)
                    ->push_back(selected.time);
            });
    }
    EXPECT_EQ(region_times[0],
        (std::vector<iv::GlobalIndex>{index(10), index(12)}));
    EXPECT_EQ(region_times[1],
        (std::vector<iv::GlobalIndex>{index(11)}));
    EXPECT_EQ(region_times[2],
        (std::vector<iv::GlobalIndex>{index(11), index(12)}));

    std::vector<iv::GlobalIndex> merged_times;
    input.for_each(
        range(10, 4),
        &merged_times,
        +[](void* opaque, iv::TimedEvent const& selected) {
            static_cast<std::vector<iv::GlobalIndex>*>(opaque)
                ->push_back(selected.time);
        });
    EXPECT_EQ(merged_times,
        (std::vector<iv::GlobalIndex>{
            index(10), index(11), index(11), index(12), index(12)}));
}

TEST(TickMaterializationSnapshot,
     EventRegionUsesForwardOrderAcrossTheSignedOrderingSeam)
{
    auto const begin = iv::GlobalIndex::from_signed(
        std::numeric_limits<std::int64_t>::max() - 1);
    auto const region = iv::GlobalIndexRange{.begin = begin, .extent = 4};
    std::vector<iv::TimedEvent> events;
    for (std::uint64_t offset = 0; offset < region.extent; ++offset) {
        events.push_back({
            .time = begin.advanced_by(offset),
            .value = iv::TriggerEvent{},
        });
    }
    auto input = iv::make_tick_materialized_event_input(
        8,
        iv::EventTypeId::trigger,
        std::vector<iv::GlobalIndexRange>{region},
        std::vector<std::vector<iv::TimedEvent>>{std::move(events)},
        {});

    std::vector<iv::GlobalIndex> times;
    input.for_each_region(
        0,
        region,
        &times,
        +[](void* opaque, iv::TimedEvent const& selected) {
            static_cast<std::vector<iv::GlobalIndex>*>(opaque)
                ->push_back(selected.time);
        });
    ASSERT_EQ(times.size(), 4u);
    for (std::uint64_t offset = 0; offset < region.extent; ++offset) {
        EXPECT_EQ(times[offset], begin.advanced_by(offset));
    }

    times.clear();
    input.for_each(
        region,
        &times,
        +[](void* opaque, iv::TimedEvent const& selected) {
            static_cast<std::vector<iv::GlobalIndex>*>(opaque)
                ->push_back(selected.time);
        });
    ASSERT_EQ(times.size(), 4u);
    for (std::uint64_t offset = 0; offset < region.extent; ++offset) {
        EXPECT_EQ(times[offset], begin.advanced_by(offset));
    }
}

TEST(PersistedDataStore, PublishesSamplesAndAuthoritativeEmptyEventsTogether)
{
    iv::PersistedDataStore store;
    auto const samples = store.resolve_output(
        stable_output(iv::PortKind::sample, "samples"));
    auto const events = store.resolve_output(
        stable_output(iv::PortKind::event, "events"));
    auto reader = store.register_reader();
    auto before = reader.pin();

    auto candidate = store.begin_candidate(12);
    candidate.overwrite(sample_region(samples, range(-2, 4), 1.0f));
    candidate.overwrite(event_chunk(events, range(-2, 4), {}));
    EXPECT_EQ(store.publish(std::move(candidate)),
        iv::PersistedDataPublishResult::published);

    auto current_reader = store.register_reader();
    auto current = current_reader.pin();
    EXPECT_EQ(before->version(), (iv::PersistedDataVersion{}));
    EXPECT_EQ(current->version(),
        (iv::PersistedDataVersion{.semantic = 12, .revision = 1}));
    EXPECT_EQ(current->sample_region_count(), 1u);
    EXPECT_EQ(current->event_chunk_count(), 1u);

    auto const* sample = current->find_sample_region(samples, index(0));
    ASSERT_NE(sample, nullptr);
    EXPECT_FLOAT_EQ(sample->at(index(-2), 0), 1.0f);
    EXPECT_FLOAT_EQ(sample->at(index(1), 0), 4.0f);

    auto const* empty = current->find_event_chunk(events, index(0));
    ASSERT_NE(empty, nullptr);
    EXPECT_TRUE(empty->events.empty());
    auto const* event_coverage = current->find_event_coverage(
        events, iv::EventTypeId::trigger);
    ASSERT_NE(event_coverage, nullptr);
    EXPECT_TRUE(event_coverage->contains(range(-2, 4)));
}

TEST(PersistedDataStore, OverwriteKeepsOneCanonicalConnectedSampleRegion)
{
    iv::PersistedDataStore store;
    auto const output = store.resolve_output(
        stable_output(iv::PortKind::sample, "samples"));
    auto first = store.begin_candidate(1);
    first.overwrite(sample_region(output, range(-8, 16), 0.0f));
    ASSERT_EQ(store.publish(std::move(first)),
        iv::PersistedDataPublishResult::published);

    auto old_reader = store.register_reader();
    auto old = old_reader.pin();
    auto const* old_record = old->find_sample_region(output, index(-8));
    ASSERT_NE(old_record, nullptr);

    auto replacement = store.begin_candidate(2);
    replacement.overwrite(sample_region(output, range(-2, 4), 100.0f));
    ASSERT_EQ(store.publish(std::move(replacement)),
        iv::PersistedDataPublishResult::published);

    auto reader = store.register_reader();
    auto current = reader.pin();
    EXPECT_EQ(current->sample_region_count(), 1u);
    EXPECT_FLOAT_EQ(
        current->find_sample_region(output, index(-3))->at(index(-3), 0),
        5.0f);
    EXPECT_FLOAT_EQ(
        current->find_sample_region(output, index(-2))->at(index(-2), 0),
        100.0f);
    EXPECT_FLOAT_EQ(
        current->find_sample_region(output, index(1))->at(index(1), 0),
        103.0f);
    EXPECT_FLOAT_EQ(
        current->find_sample_region(output, index(2))->at(index(2), 0),
        10.0f);
    EXPECT_EQ(old->find_sample_region(output, index(-8)), old_record);
    EXPECT_FLOAT_EQ(old_record->at(index(-2), 0), 6.0f);
}

TEST(PersistedDataStore, AdjacentRecordingBlocksCanBeReadAsOneContiguousRegion)
{
    iv::PersistedDataStore store;
    auto const output = store.resolve_output(
        stable_output(iv::PortKind::sample, "adjacent-recording"));

    auto first = store.begin_candidate(1);
    first.overwrite(sample_region(output, range(0, 4), 1.0f));
    ASSERT_EQ(store.publish(std::move(first)),
        iv::PersistedDataPublishResult::published);

    auto second = store.begin_candidate(2);
    second.overwrite(sample_region(output, range(4, 4), 5.0f));
    ASSERT_EQ(store.publish(std::move(second)),
        iv::PersistedDataPublishResult::published);

    auto reader = store.register_reader();
    auto snapshot = reader.pin();
    auto const regions = snapshot->sample_region_views(
        output,
        iv::mono_interleaved_channel_layout,
        *iv::continuous_value_storage_geometry(
            iv::continuous_value_type_id_v<iv::Sample>, std::nullopt));
    ASSERT_EQ(regions.size(), 1u);
    EXPECT_EQ(regions.front().range, range(0, 8));
    EXPECT_EQ(regions.front().storage, nullptr);
    auto const selected = snapshot->sample_regions(output, iv::mono_interleaved_channel_layout)
        .front().contiguous_view();
    for (std::size_t frame = 0; frame < 8; ++frame) {
        EXPECT_FLOAT_EQ(
            selected.at(index(static_cast<std::int64_t>(frame)), 0).value,
            static_cast<float>(frame + 1));
    }
}

TEST(PersistedDataStore,
     MiddleOverwriteMapsSplitPhysicalRunsAsOneContiguousRegion)
{
    iv::PersistedDataStore store;
    auto const output = store.resolve_output(
        stable_output(iv::PortKind::sample, "split-page-runs"));

    auto seed = store.begin_candidate(1);
    seed.overwrite(sample_region(output, range(0, 4096), 1.0f));
    ASSERT_EQ(store.publish(std::move(seed)),
        iv::PersistedDataPublishResult::published);
    auto old_reader = store.register_reader();
    auto old = old_reader.pin();

    auto replacement = store.begin_candidate(2);
    replacement.overwrite(sample_region(
        output, range(2048, 16), 10000.0f));
    ASSERT_EQ(store.publish(std::move(replacement)),
        iv::PersistedDataPublishResult::published);

    auto reader = store.register_reader();
    auto snapshot = reader.pin();
    auto const regions = snapshot->sample_regions(
        output, iv::mono_interleaved_channel_layout);
    ASSERT_EQ(regions.size(), 1u);
    EXPECT_EQ(regions.front().range, range(0, 4096));
    EXPECT_FLOAT_EQ(regions.front().at(index(2047), 0).value, 2048.0f);
    EXPECT_FLOAT_EQ(regions.front().at(index(2048), 0).value, 10000.0f);
    EXPECT_FLOAT_EQ(regions.front().at(index(2063), 0).value, 10015.0f);
    EXPECT_FLOAT_EQ(regions.front().at(index(2064), 0).value, 2065.0f);

    auto const* old_region = old->find_sample_region(output, index(2048));
    ASSERT_NE(old_region, nullptr);
    EXPECT_FLOAT_EQ(old_region->at(index(2048), 0).value, 2049.0f);
}

TEST(PersistedDataStore,
     FillingASparseRecordingGapMapsOneContiguousRegionInTimelineOrder)
{
    iv::PersistedDataStore store;
    auto const output = store.resolve_output(
        stable_output(iv::PortKind::sample, "filled-recording-gap"));

    auto separated = store.begin_candidate(1);
    separated.overwrite(sample_region(output, range(0, 2048), 1.0f));
    separated.overwrite(sample_region(output, range(4096, 2048), 4097.0f));
    ASSERT_EQ(store.publish(std::move(separated)),
        iv::PersistedDataPublishResult::published);

    auto old_reader = store.register_reader();
    auto old = old_reader.pin();
    ASSERT_EQ(old->sample_region_views(
        output,
        iv::mono_interleaved_channel_layout,
        *iv::continuous_value_storage_geometry(
            iv::continuous_value_type_id_v<iv::Sample>, std::nullopt)).size(),
        2u);

    auto fill = store.begin_candidate(2);
    fill.overwrite(sample_region(output, range(2048, 2048), 2049.0f));
    ASSERT_EQ(store.publish(std::move(fill)),
        iv::PersistedDataPublishResult::published);

    auto reader = store.register_reader();
    auto current = reader.pin();
    auto const views = current->sample_region_views(
        output,
        iv::mono_interleaved_channel_layout,
        *iv::continuous_value_storage_geometry(
            iv::continuous_value_type_id_v<iv::Sample>, std::nullopt));
    ASSERT_EQ(views.size(), 1u);
    EXPECT_EQ(views.front().range, range(0, 6144));
    EXPECT_EQ(views.front().storage, nullptr);
    auto const selected = current->sample_regions(output, iv::mono_interleaved_channel_layout)
        .front().contiguous_view();
    for (auto const frame : {0, 2047, 2048, 4095, 4096, 6143})
        EXPECT_FLOAT_EQ(selected.at(index(frame), 0).value, frame + 1.0f);

    EXPECT_EQ(old->sample_region_views(
        output,
        iv::mono_interleaved_channel_layout,
        *iv::continuous_value_storage_geometry(
            iv::continuous_value_type_id_v<iv::Sample>, std::nullopt)).size(),
        2u);
}

TEST(PersistedDataStore, PositionalSampleRecordingRejectsPlanarStorage)
{
    iv::PersistedDataStore store;
    auto const output = store.resolve_output(
        stable_output(iv::PortKind::sample, "planar-recording"));
    auto record = sample_region(output, range(0, 4), 1.0f);
    record.layout = iv::mono_planar_channel_layout;
    auto candidate = store.begin_candidate(1);
    EXPECT_THROW(candidate.overwrite(std::move(record)), std::invalid_argument);
}

TEST(PersistedDataStore, DistantRecordingRangesRemainSeparateSparseRegions)
{
    iv::PersistedDataStore store;
    auto const output = store.resolve_output(
        stable_output(iv::PortKind::sample, "sparse-recording"));
    auto candidate = store.begin_candidate(1);
    candidate.overwrite(sample_region(
        output,
        {iv::GlobalIndex::from_signed(
             std::numeric_limits<std::int64_t>::min()), 1},
        1.0f));
    candidate.overwrite(sample_region(
        output,
        {iv::GlobalIndex::from_signed(
             std::numeric_limits<std::int64_t>::max()), 1},
        2.0f));
    ASSERT_EQ(store.publish(std::move(candidate)),
        iv::PersistedDataPublishResult::published);

    auto reader = store.register_reader();
    auto snapshot = reader.pin();
    auto const regions = snapshot->sample_regions(
        output, iv::mono_interleaved_channel_layout);
    ASSERT_EQ(regions.size(), 2u);
    EXPECT_FLOAT_EQ(
        regions[0].at(iv::GlobalIndex::from_signed(
            std::numeric_limits<std::int64_t>::min()), 0).value,
        1.0f);
    EXPECT_FLOAT_EQ(
        regions[1].at(iv::GlobalIndex::from_signed(
            std::numeric_limits<std::int64_t>::max()), 0).value,
        2.0f);
}

TEST(PersistedDataStore, StereoRecordingRegionKeepsInterleavedFrameOrder)
{
    iv::PersistedDataStore store;
    auto const output = store.resolve_output(
        stable_output(iv::PortKind::sample, "stereo-recording"));
    auto candidate = store.begin_candidate(1);
    candidate.overwrite(iv::PersistedSampleRegion{
        .output = output,
        .range = range(10, 3),
        .layout = {
            .channel_type = iv::ChannelTypeId::stereo,
            .sample_layout = iv::SampleStreamLayout::interleaved,
        },
        .values = {1.0f, 10.0f, 2.0f, 20.0f, 3.0f, 30.0f},
    });
    ASSERT_EQ(store.publish(std::move(candidate)),
        iv::PersistedDataPublishResult::published);

    auto reader = store.register_reader();
    auto snapshot = reader.pin();
    auto const* region = snapshot->find_sample_region(output, index(11));
    ASSERT_NE(region, nullptr);
    EXPECT_FLOAT_EQ(region->at(index(10), 0).value, 1.0f);
    EXPECT_FLOAT_EQ(region->at(index(10), 1).value, 10.0f);
    EXPECT_FLOAT_EQ(region->at(index(12), 0).value, 3.0f);
    EXPECT_FLOAT_EQ(region->at(index(12), 1).value, 30.0f);
}

TEST(PersistedDataStore, UnchangedOutputsShareRecordsAcrossPublishedRoots)
{
    iv::PersistedDataStore store;
    auto const samples = store.resolve_output(
        stable_output(iv::PortKind::sample, "samples"));
    auto const events = store.resolve_output(
        stable_output(iv::PortKind::event, "events"));
    auto seed = store.begin_candidate(7);
    seed.overwrite(sample_region(samples, range(0, 4), 2.0f));
    ASSERT_EQ(store.publish(std::move(seed)),
        iv::PersistedDataPublishResult::published);
    auto old_reader = store.register_reader();
    auto old = old_reader.pin();
    auto const* shared = old->find_sample_region(samples, index(0));
    ASSERT_NE(shared, nullptr);

    auto successor = store.begin_candidate(7);
    successor.overwrite(event_chunk(events, range(0, 4), {1, 3}));
    ASSERT_EQ(store.publish(std::move(successor)),
        iv::PersistedDataPublishResult::published);
    auto current_reader = store.register_reader();
    auto current = current_reader.pin();
    EXPECT_EQ(current->find_sample_region(samples, index(0)), shared);
    EXPECT_EQ(old->find_event_chunk(events, index(1)), nullptr);
    EXPECT_NE(current->find_event_chunk(events, index(1)), nullptr);
}

TEST(PersistedDataStore, CircularOverwriteSplitsAtSignedOrderingSeam)
{
    iv::PersistedDataStore store;
    auto const output = store.resolve_output(
        stable_output(iv::PortKind::sample, "samples"));
    auto const begin = iv::GlobalIndex::from_signed(
        std::numeric_limits<std::int64_t>::max() - 1);
    auto candidate = store.begin_candidate(1);
    candidate.overwrite(sample_region(output, {begin, 4}, 10.0f));
    ASSERT_EQ(store.publish(std::move(candidate)),
        iv::PersistedDataPublishResult::published);

    auto reader = store.register_reader();
    auto snapshot = reader.pin();
    EXPECT_EQ(snapshot->sample_region_count(), 2u);
    for (std::uint64_t offset = 0; offset < 4; ++offset) {
        auto const position = begin.advanced_by(offset);
        auto const* selected = snapshot->find_sample_region(output, position);
        ASSERT_NE(selected, nullptr);
        EXPECT_FLOAT_EQ(
            selected->at(position, 0), 10.0f + static_cast<float>(offset));
    }

    std::vector<iv::GlobalIndexRange> intersections;
    snapshot->for_each_sample_region(
        output,
        {begin, 4},
        [&](iv::PersistedSampleRegion const&, iv::GlobalIndexRange selected) {
            intersections.push_back(selected);
        });
    ASSERT_EQ(intersections.size(), 2u);
    EXPECT_EQ(intersections[0],
        (iv::GlobalIndexRange{iv::GlobalIndex::from_signed(
             std::numeric_limits<std::int64_t>::min()), 2}));
    EXPECT_EQ(intersections[1], (iv::GlobalIndexRange{begin, 2}));
}

TEST(PersistedDataStore, EventIterationIsClippedAndRangeRelative)
{
    iv::PersistedDataStore store;
    auto const output = store.resolve_output(
        stable_output(iv::PortKind::event, "events"));
    auto candidate = store.begin_candidate(1);
    candidate.overwrite(event_chunk(output, range(-4, 8), {-4, -1, 0, 3}));
    ASSERT_EQ(store.publish(std::move(candidate)),
        iv::PersistedDataPublishResult::published);
    auto reader = store.register_reader();
    auto snapshot = reader.pin();

    std::vector<std::int64_t> observed;
    snapshot->for_each_event_chunk(
        output,
        range(-1, 3),
        [&](iv::PersistedEventChunk const& chunk,
            iv::GlobalIndexRange selected) {
            for (auto const& event : chunk.events) {
                if (selected.contains(event.time)) {
                    observed.push_back(event.time.signed_value());
                }
            }
        });
    EXPECT_EQ(observed, (std::vector<std::int64_t>{-1, 0}));
}

TEST(PersistedDataStore, ErasureSplitsRetainedDataAndCoverageExactly)
{
    iv::PersistedDataStore store;
    auto const output = store.resolve_output(
        stable_output(iv::PortKind::sample, "samples"));
    auto seed = store.begin_candidate(1);
    seed.overwrite(sample_region(output, range(0, 10), 0.0f));
    ASSERT_EQ(store.publish(std::move(seed)),
        iv::PersistedDataPublishResult::published);

    auto erased = store.begin_candidate(2);
    erased.erase_sample(
        output, range(3, 4), iv::mono_interleaved_channel_layout);
    ASSERT_EQ(store.publish(std::move(erased)),
        iv::PersistedDataPublishResult::published);
    auto reader = store.register_reader();
    auto snapshot = reader.pin();
    EXPECT_EQ(snapshot->sample_region_count(), 2u);
    EXPECT_NE(snapshot->find_sample_region(output, index(2)), nullptr);
    EXPECT_EQ(snapshot->find_sample_region(output, index(3)), nullptr);
    EXPECT_EQ(snapshot->find_sample_region(output, index(6)), nullptr);
    EXPECT_NE(snapshot->find_sample_region(output, index(7)), nullptr);
    auto const* coverage = snapshot->find_sample_coverage(
        output, iv::mono_interleaved_channel_layout);
    ASSERT_NE(coverage, nullptr);
    EXPECT_TRUE(coverage->contains(range(0, 3)));
    EXPECT_TRUE(coverage->contains(range(7, 3)));
    EXPECT_FALSE(coverage->contains(index(3)));
}

TEST(PersistedDataStore, RejectsInvalidPayloadsAndForeignHandles)
{
    iv::PersistedDataStore store;
    iv::PersistedDataStore foreign;
    auto const output = store.resolve_output(
        stable_output(iv::PortKind::sample, "samples"));
    auto const foreign_output = foreign.resolve_output(
        stable_output(iv::PortKind::sample, "samples"));
    auto candidate = store.begin_candidate(1);
    auto wrong_size = sample_region(output, range(0, 4), 0.0f);
    wrong_size.values.pop_back();
    EXPECT_THROW(candidate.overwrite(std::move(wrong_size)),
        std::invalid_argument);
    EXPECT_THROW(
        candidate.overwrite(sample_region(foreign_output, range(0, 4), 0.0f)),
        std::invalid_argument);
}

TEST(PersistedDataStore, UnpublishedCandidatesHaveDistinctVersions)
{
    iv::PersistedDataStore store;
    auto reader = store.register_reader();
    auto current_reader = store.register_reader();
    auto initial = reader.pin();
    auto preview = store.begin_candidate(4);
    auto discarded = store.begin_candidate(4);
    auto published = store.begin_candidate(4);
    auto const published_version = published.target_version();
    EXPECT_NE(preview.target_version(), discarded.target_version());
    EXPECT_NE(preview.target_version(), published_version);
    EXPECT_NE(discarded.target_version(), published_version);
    EXPECT_EQ(store.publish(std::move(published)),
        iv::PersistedDataPublishResult::published);
    auto current = current_reader.pin();
    EXPECT_EQ(current->version(), published_version);
    EXPECT_EQ(initial->version(), (iv::PersistedDataVersion{}));
    auto next = store.begin_candidate(4);
    EXPECT_GT(next.target_version().revision, published_version.revision);
    EXPECT_NE(next.target_version(), preview.target_version());
}

TEST(PersistedDataStore, RejectsSecondCandidateFromTheSameBaseAsStale)
{
    iv::PersistedDataStore store;
    auto const output = store.resolve_output(
        stable_output(iv::PortKind::sample, "samples"));
    auto first = store.begin_candidate(4);
    auto stale = store.begin_candidate(4);
    first.overwrite(sample_region(output, range(0, 4), 10.0f));
    stale.overwrite(sample_region(output, range(0, 4), 20.0f));
    EXPECT_EQ(store.publish(std::move(first)),
        iv::PersistedDataPublishResult::published);
    EXPECT_EQ(store.publish(std::move(stale)),
        iv::PersistedDataPublishResult::stale_base);
}

TEST(PersistedDataStore, ReaderPinsDeferRetiredRootReclamation)
{
    iv::PersistedDataStore store;
    auto const output = store.resolve_output(
        stable_output(iv::PortKind::sample, "samples"));
    auto reader = store.register_reader();
    {
        auto pinned = reader.pin();
        auto candidate = store.begin_candidate(1);
        candidate.overwrite(sample_region(output, range(0, 4), 1.0f));
        ASSERT_EQ(store.publish(std::move(candidate)),
            iv::PersistedDataPublishResult::published);
        EXPECT_EQ(store.reclaim_retired(), 0u);
        EXPECT_EQ(pinned->version(), (iv::PersistedDataVersion{}));
    }
    EXPECT_EQ(store.reclaim_retired(), 1u);
}

TEST(PersistedDataStore, RadixDirectoryKeepsManyOutputSlotsDistinct)
{
    iv::PersistedDataStore store;
    std::vector<iv::PersistedOutputHandle> outputs;
    constexpr std::size_t output_count = 300;
    constexpr std::size_t ranges_per_output = 4;
    outputs.reserve(output_count);

    auto candidate = store.begin_candidate(1);
    for (std::size_t output = 0; output < output_count; ++output) {
        auto const handle = store.resolve_output(local_output(
            iv::PortKind::sample,
            static_cast<iv::graph_jit::BackgroundPortIndex>(output)));
        outputs.push_back(handle);
        for (std::size_t region = 0; region < ranges_per_output; ++region) {
            auto const begin = static_cast<std::int64_t>(
                output * 1000 + region * 4);
            candidate.overwrite(sample_region(
                handle,
                range(begin, 2),
                static_cast<float>(output * 100 + region)));
        }
    }
    ASSERT_EQ(store.publish(std::move(candidate)),
        iv::PersistedDataPublishResult::published);

    auto old_reader = store.register_reader();
    auto old = old_reader.pin();
    EXPECT_EQ(
        old->sample_region_count(), output_count * ranges_per_output);
    auto const* unchanged = old->find_sample_region(outputs[299], index(299000));
    ASSERT_NE(unchanged, nullptr);

    auto replacement = store.begin_candidate(2);
    replacement.overwrite(
        sample_region(outputs[117], range(117000, 2), 9000.0f));
    replacement.erase_output(outputs[231]);
    ASSERT_EQ(store.publish(std::move(replacement)),
        iv::PersistedDataPublishResult::published);

    auto current_reader = store.register_reader();
    auto current = current_reader.pin();
    EXPECT_EQ(
        current->find_sample_region(outputs[299], index(299000)), unchanged);
    EXPECT_EQ(
        current->find_sample_region(outputs[231], index(231000)), nullptr);
    auto const* replaced =
        current->find_sample_region(outputs[117], index(117000));
    ASSERT_NE(replaced, nullptr);
    EXPECT_FLOAT_EQ(replaced->at(index(117000), 0).value, 9000.0f);
    EXPECT_NE(
        old->find_sample_region(outputs[231], index(231000)), nullptr);
}

TEST(TickInvocationWorkspace, FramePinsOnePersistedDataRootForItsLifetime)
{
    iv::PersistedDataStore data;
    auto reader = data.register_reader();
    iv::TickMaterializationStore materializations;
    auto materialization_reader = materializations.register_reader();
    iv::graph_jit::BackgroundEvaluationPlan plan;
    iv::TickInvocationWorkspace workspace{plan, 1, data};

    {
        iv::TickInvocationFrame frame{
            reader, materialization_reader, workspace};
        EXPECT_EQ(frame.published_data().version(),
            (iv::PersistedDataVersion{}));

        auto candidate = data.begin_candidate(1);
        ASSERT_EQ(data.publish(std::move(candidate)),
            iv::PersistedDataPublishResult::published);
        EXPECT_EQ(data.retired_snapshot_count(), 1u);
        EXPECT_EQ(data.reclaim_retired(), 0u);
        EXPECT_EQ(frame.published_data().version(),
            (iv::PersistedDataVersion{}));
    }

    EXPECT_EQ(data.reclaim_retired(), 1u);
}

TEST(TickInvocationWorkspace, RejectsAnInvalidRetainedSlotPlanBeforeRealtimeUse)
{
    iv::PersistedDataStore data;
    iv::graph_jit::BackgroundEvaluationPlan plan;
    plan.tick_runtime.nodes.push_back(
        iv::graph_jit::TickNodeInvocationPlan{
            .sequential_sample_begin = 1,
        });

    EXPECT_THROW(
        (iv::TickInvocationWorkspace{plan, 1, data}),
        std::invalid_argument);
}

std::unique_ptr<iv::RealtimePersistedState> prepare_recorded_tick(
    iv::PersistedDataStore& data, iv::graph_jit::BackgroundEvaluationPlan const& plan,
    iv::IndexCoverage const& playback)
{
    auto reader = data.register_reader();
    auto snapshot = std::make_shared<iv::PersistedDataStore::Snapshot>(reader.pin().snapshot());
    auto const version = snapshot->version();
    auto materialization = std::make_shared<iv::TickMaterializationSnapshot>(
        1, version.semantic, version, std::vector<iv::TickMaterializedSampleInput>{},
        std::vector<iv::TickMaterializedEventInput>{});
    auto state = iv::RealtimePersistedState::prepare_owned(1, std::move(snapshot), std::move(materialization));
    auto prepared = state->select_payload(plan, data, playback);
    if (!prepared) throw std::runtime_error(prepared.error());
    return state;
}

TEST(TickInvocationWorkspace,
     RandomAccessSampleViewReadsARegionAcrossTheSignedOrderingSeam)
{
    auto plan = direct_tick_plan(iv::PortKind::sample);
    iv::PersistedDataStore data;
    auto const output = data.resolve_output(
        local_output(iv::PortKind::sample, 0));
    auto const begin = iv::GlobalIndex::from_signed(
        std::numeric_limits<std::int64_t>::max() - 1);
    auto candidate = data.begin_candidate(3);
    candidate.overwrite(sample_region(output, {begin, 4}, 10.0f));
    ASSERT_EQ(data.publish(std::move(candidate)),
        iv::PersistedDataPublishResult::published);

    iv::TickInvocationWorkspace workspace{plan, 1, data, 4};
    auto prepared = prepare_recorded_tick(data, plan, iv::IndexCoverage{{begin, 4}});
    iv::TickInvocationFrame frame{*prepared, workspace};
    auto const inputs = static_cast<
        std::span<iv::RandomAccessContinuousInputPort const>>(
        frame.call().random_access_sample_inputs);
    ASSERT_EQ(inputs.size(), 1u);
    EXPECT_TRUE(inputs[0].coverage().contains(
        iv::GlobalIndexRange{begin, 4}));
    ASSERT_EQ(inputs[0].region_views().size(), 2u);
    for (std::uint64_t offset = 0; offset < 4; ++offset) {
        auto const position = begin.advanced_by(offset);
        auto const selected = std::ranges::find_if(
            inputs[0].region_views(),
            [&](iv::ContinuousRegionStorageView const& region) {
                return region.range.contains(position);
            });
        ASSERT_NE(selected, inputs[0].region_views().end());
        auto const region = iv::ContinuousRegion<iv::Sample>{*selected};
        EXPECT_FLOAT_EQ(
            region.at(position, 0).value,
            10.0f + static_cast<float>(offset));
    }
}

TEST(TickInvocationWorkspace,
     RandomAccessEventViewVisitsSeveralChunksInTimelineOrder)
{
    auto plan = direct_tick_plan(iv::PortKind::event);
    iv::PersistedDataStore data;
    auto reader = data.register_reader();
    iv::TickMaterializationStore materializations;
    auto materialization_reader = materializations.register_reader();
    auto const output = data.resolve_output(
        local_output(iv::PortKind::event, 0));
    auto candidate = data.begin_candidate(3);
    candidate.overwrite(event_chunk(output, range(0, 4), {2}));
    candidate.overwrite(event_chunk(output, range(4, 4), {4, 7}));
    ASSERT_EQ(data.publish(std::move(candidate)),
        iv::PersistedDataPublishResult::published);

    iv::TickInvocationWorkspace workspace{plan, 1, data, 4};
    iv::TickInvocationFrame frame{
        reader, materialization_reader, workspace};
    auto const inputs = static_cast<
        std::span<iv::RandomAccessEventInputPort const>>(
        frame.call().random_access_event_inputs);
    ASSERT_EQ(inputs.size(), 1u);
    ASSERT_EQ(inputs[0].regions().size(), 1u);
    EXPECT_EQ(inputs[0].regions()[0], range(0, 8));
    std::vector<iv::GlobalIndex> times;
    inputs[0].for_each(0, range(1, 7), [&](iv::TimedEvent const& event) {
        times.push_back(event.time);
    });
    EXPECT_EQ(times, (std::vector<iv::GlobalIndex>{
        index(2), index(4), index(7)}));
}

TEST(TickInvocationWorkspace,
     SequentialSampleViewCopiesTheSelectedMaterializationAndFillsNeutral)
{
    auto plan = sequential_tick_sample_plan();
    iv::PersistedDataStore data;
    auto reader = data.register_reader();
    iv::TickMaterializationStore materializations;
    auto materialization_reader = materializations.register_reader();
    (void)materializations.promote(
        std::make_unique<iv::TickMaterializationSnapshot>(
            1,
            1,
            iv::PersistedDataVersion{},
            std::vector<iv::TickMaterializedSampleInput>{
                iv::make_tick_materialized_sample_input(
                    1,
                    plan.ports[1].sample_layout,
                    {0},
                    iv::IndexCoverage{range(4, 3)},
                    {40.0f, 50.0f, 60.0f}),
            },
            std::vector<iv::TickMaterializedEventInput>{}));

    iv::TickInvocationWorkspace workspace{plan, 1, data, 4};
    iv::TickInvocationFrame frame{
        reader,
        materialization_reader,
        workspace,
        index(5),
        3};
    auto const inputs = static_cast<
        std::span<iv::ReflectedContinuousInputPortBinding const>>(
        frame.call().sequential_sample_inputs);
    ASSERT_EQ(inputs.size(), 1u);
    // The slot carries only the current window [5, 8); the consumer's two
    // history values are its own realtime state. Covered values start at the
    // configured neutral value and then receive the selected materialization
    // through the configured additive combiner.
    EXPECT_EQ(inputs[0].history, 0u);
    EXPECT_EQ(inputs[0].sequential_begin_index, 0u);
    EXPECT_FLOAT_EQ(sequential_sample_at(inputs[0], 0).value, 49.75f);
    EXPECT_FLOAT_EQ(sequential_sample_at(inputs[0], 1).value, 59.75f);
    EXPECT_FLOAT_EQ(sequential_sample_at(inputs[0], 2).value, -0.25f);
}

TEST(TickInvocationWorkspace, PauseHoldsCoveredSamplesAndUsesNeutralForAnUncoveredPosition)
{
    auto plan = sequential_tick_sample_plan();
    iv::PersistedDataStore data;
    auto reader = data.register_reader();
    iv::TickMaterializationStore materializations;
    auto materialization_reader = materializations.register_reader();
    auto snapshot = std::make_unique<iv::TickMaterializationSnapshot>(1, 1, iv::PersistedDataVersion{},
        std::vector<iv::TickMaterializedSampleInput>{iv::make_tick_materialized_sample_input(
            1, plan.ports[1].sample_layout, {0}, iv::IndexCoverage{range(4, 3)}, {40.0f, 50.0f, 60.0f})},
        std::vector<iv::TickMaterializedEventInput>{});
    std::array<iv::IndexCoverage, 1> position_coverage{iv::IndexCoverage{range(4, 3)}};
    snapshot->set_output_coverages(position_coverage);
    (void)materializations.promote(std::move(snapshot));
    iv::TickInvocationWorkspace workspace{plan, 1, data, 4};
    for (auto held : {std::optional<iv::GlobalIndex>{}, std::optional{index(5)}, std::optional{index(7)}}) {
        iv::TickInvocationFrame frame{reader, materialization_reader, workspace,
            index(held ? 100 : 4), 3, {.held_position = held}};
        auto inputs = static_cast<std::span<iv::ReflectedContinuousInputPortBinding const>>(frame.call().sequential_sample_inputs);
        ASSERT_EQ(inputs.size(), 1u);
        if (held) {
            for (std::size_t sample = 0; sample < 3; ++sample)
                EXPECT_FLOAT_EQ(sequential_sample_at(inputs[0], sample).value, *held == index(5) ? 49.75f : -.25f);
        } else {
            EXPECT_FLOAT_EQ(sequential_sample_at(inputs[0], 0).value, 39.75f);
        }
        auto coverage = static_cast<std::span<iv::IndexCoverage const>>(frame.call().output_coverages);
        ASSERT_EQ(coverage.size(), 1u);
        EXPECT_EQ(coverage[0], position_coverage[0]);
    }
}

TEST(TickInvocationWorkspace, PauseKeepsRandomAccessSampleAndEventViewsPositionAddressed)
{
    for (auto kind : {iv::PortKind::sample, iv::PortKind::event}) {
        SCOPED_TRACE(kind == iv::PortKind::sample ? "sample" : "event");
        auto plan = direct_tick_plan(kind);
        iv::PersistedDataStore data;
        auto output = data.resolve_output(local_output(kind, 0));
        auto candidate = data.begin_candidate(1);
        if (kind == iv::PortKind::sample) candidate.overwrite(sample_region(output, range(0, 4), 10));
        else candidate.overwrite(iv::PersistedEventChunk{.output = output, .range = range(0, 4),
            .type = iv::EventTypeId::trigger, .events = {{.time = index(1), .value = iv::TriggerEvent{}}}});
        ASSERT_EQ(data.publish(std::move(candidate)), iv::PersistedDataPublishResult::published);
        auto reader = data.register_reader();
        iv::TickMaterializationStore materializations;
        auto materialization_reader = materializations.register_reader();
        iv::TickInvocationWorkspace workspace{plan, 1, data, 4};
        for (bool hold : {false, true, false}) {
            iv::TickInvocationFrame frame{reader, materialization_reader, workspace, index(0), 4,
                {.held_position = hold ? std::optional{index(100)} : std::nullopt}};
            if (kind == iv::PortKind::sample) {
                auto inputs = static_cast<std::span<iv::RandomAccessContinuousInputPort const>>(frame.call().random_access_sample_inputs);
                ASSERT_EQ(inputs.size(), 1u);
                EXPECT_EQ(inputs[0].coverage(), iv::IndexCoverage{range(0, 4)});
                EXPECT_FALSE(inputs[0].region_views().empty());
            } else {
                auto inputs = static_cast<std::span<iv::RandomAccessEventInputPort const>>(frame.call().random_access_event_inputs);
                ASSERT_EQ(inputs.size(), 1u);
                EXPECT_EQ(inputs[0].coverage(), iv::IndexCoverage{range(0, 4)});
                EXPECT_FALSE(inputs[0].regions().empty());
            }
        }
    }
}

TEST(TickInvocationWorkspace, PausedEventAuditionRebasesOccurrencesWithoutChangingCoverage)
{
    using namespace iv;
    using namespace iv::graph_jit;
    auto plan = direct_tick_plan(PortKind::event);
    plan.ports[1].input_access = InputAccessKind::sequential;
    plan.ports[1].random_access_input = false;
    plan.ports[1].tick_sequential_input = true;
    plan.storage.ports[0].max_events_per_index = 2;
    plan.tick_runtime.random_access_event_inputs.clear();
    plan.tick_runtime.sequential_event_inputs = {{
        .port = 1,
        .reads = {{.storage = 0, .direct = true}},
        .direct_persisted_storage = 0,
    }};
    plan.tick_runtime.nodes[1] = {.sequential_event_count = 1, .event_capture_begin = 1};
    PersistedDataStore data;
    auto output = data.resolve_output(local_output(PortKind::event, 0));
    auto candidate = data.begin_candidate(1);
    candidate.overwrite(PersistedEventChunk{.output = output, .range = range(4, 3),
        .type = EventTypeId::trigger, .events = {{.time = index(5), .value = TriggerEvent{}}}});
    ASSERT_EQ(data.publish(std::move(candidate)), PersistedDataPublishResult::published);
    auto reader = data.register_reader();
    TickMaterializationStore materializations;
    auto materialization_reader = materializations.register_reader();
    auto snapshot = std::make_unique<TickMaterializationSnapshot>(1, 1, reader.pin()->version(),
        std::vector<TickMaterializedSampleInput>{}, std::vector<TickMaterializedEventInput>{});
    std::array<IndexCoverage, 1> position_coverage{IndexCoverage{range(4, 3)}};
    snapshot->set_output_coverages(position_coverage);
    (void)materializations.promote(std::move(snapshot));
    TickInvocationWorkspace workspace{plan, 1, data, 4};
    auto check = [&](GlobalIndex held, GlobalIndex execution, bool audition, std::size_t expected) {
        TickInvocationFrame frame{reader, materialization_reader, workspace, execution, 4,
            {.held_position = held, .audition = audition}};
        auto bindings = std::span<ReflectedEventInputPortBinding const>(frame.call().sequential_event_inputs);
        ASSERT_EQ(bindings.size(), 1u);
        auto const& storage = bindings[0].storage;
        ASSERT_EQ(*reinterpret_cast<std::size_t const*>(storage.storage + storage.count_offset), expected);
        if (expected != 0) {
            auto const* occurrence = reinterpret_cast<TimedEvent const*>(storage.storage + storage.events_offset);
            EXPECT_EQ(occurrence->time, execution);
        }
        auto coverage = std::span<IndexCoverage const>(frame.call().output_coverages);
        ASSERT_EQ(coverage.size(), 1u);
        EXPECT_EQ(coverage.front(), position_coverage[0]);
        EXPECT_TRUE(coverage.front().contains(held));
        EXPECT_FALSE(coverage.front().contains(execution));
    };
    check(index(5), index(100), true, 1);
    check(index(5), index(104), false, 0);
    check(index(5), index(108), true, 1);
    check(index(6), index(112), true, 0);
}

TEST(TickInvocationWorkspace, SemanticCoverageIsIndependentOfMaterializedRegions)
{
    auto plan = sequential_tick_sample_plan();
    iv::PersistedDataStore data;
    auto reader = data.register_reader();
    iv::TickMaterializationStore materializations;
    auto materialization_reader = materializations.register_reader();
    auto snapshot = std::make_unique<iv::TickMaterializationSnapshot>(
        1, 1, iv::PersistedDataVersion{},
        std::vector<iv::TickMaterializedSampleInput>{
            iv::make_tick_materialized_sample_input(
                1, plan.ports[1].sample_layout, {0},
                iv::IndexCoverage{range(4, 3)}, {40.0f, 50.0f, 60.0f})},
        std::vector<iv::TickMaterializedEventInput>{});
    std::array<iv::IndexCoverage, 2> exact{iv::IndexCoverage{range(4, 8)}, {}};
    snapshot->set_output_coverages(exact);
    EXPECT_FALSE(snapshot->find_sample(1)->coverage.contains(index(10)));
    (void)materializations.promote(std::move(snapshot));
    (void)materializations.reclaim_retired();

    iv::TickInvocationWorkspace workspace{plan, 1, data, 4};
    {
        iv::TickInvocationFrame frame{
            reader, materialization_reader, workspace, index(10), 1};
        auto const coverage = static_cast<std::span<iv::IndexCoverage const>>(
            frame.call().output_coverages);
        ASSERT_EQ(coverage.size(), 2u);
        EXPECT_EQ(coverage[0], exact[0]);
        EXPECT_TRUE(coverage[0].contains(index(10)));
        EXPECT_TRUE(coverage[1].empty());
        // The selected data cannot supply this covered position. The coverage
        // record must still report it as covered, rather than a fallback gap.
        auto const inputs = static_cast<std::span<iv::ReflectedContinuousInputPortBinding const>>(
            frame.call().sequential_sample_inputs);
        ASSERT_EQ(inputs.size(), 1u);
        EXPECT_FLOAT_EQ(sequential_sample_at(inputs[0], 0).value, -0.25f);

        auto replacement = std::make_unique<iv::TickMaterializationSnapshot>(
            1, 1, iv::PersistedDataVersion{},
            std::vector<iv::TickMaterializedSampleInput>{},
            std::vector<iv::TickMaterializedEventInput>{});
        std::array<iv::IndexCoverage, 2> changed{iv::IndexCoverage{range(20, 3)}, {}};
        replacement->set_output_coverages(changed);
        (void)materializations.promote(std::move(replacement));
        EXPECT_EQ(materializations.reclaim_retired(), 0u);
        EXPECT_EQ(coverage[0], exact[0]);
    }
    {
        iv::TickInvocationFrame frame{
            reader, materialization_reader, workspace, index(10), 1};
        auto const coverage = static_cast<std::span<iv::IndexCoverage const>>(
            frame.call().output_coverages);
        ASSERT_EQ(coverage.size(), 2u);
        EXPECT_EQ(coverage[0], iv::IndexCoverage{range(20, 3)});
    }
}

TEST(TickInvocationWorkspace, UnknownOrMismatchedCoverageIsNotKnownEmpty)
{
    auto plan = sequential_tick_sample_plan();
    iv::PersistedDataStore data;
    auto reader = data.register_reader();
    iv::TickMaterializationStore materializations;
    auto materialization_reader = materializations.register_reader();
    iv::TickInvocationWorkspace workspace{plan, 1, data, 4};
    {
        iv::TickInvocationFrame initial{
            reader, materialization_reader, workspace, index(0), 1};
        EXPECT_EQ(initial.call().output_coverages.size(), 0u);
    }
    auto check = [&](std::uint64_t generation, iv::PersistedDataVersion version) {
        auto snapshot = std::make_unique<iv::TickMaterializationSnapshot>(
            generation, version.semantic, version,
            std::vector<iv::TickMaterializedSampleInput>{},
            std::vector<iv::TickMaterializedEventInput>{});
        std::array<iv::IndexCoverage, 1> known_empty{};
        snapshot->set_output_coverages(known_empty);
        (void)materializations.promote(std::move(snapshot));
        iv::TickInvocationFrame frame{
            reader, materialization_reader, workspace, index(0), 1};
        EXPECT_EQ(frame.call().output_coverages.size(), 0u);
    };
    check(2, {});
    check(1, {.semantic = 0, .revision = 1});
}

TEST(TickInvocationWorkspace,
     SequentialFFTBlockViewCombinesOverlappingRegionsAndFillsNeutral)
{
    auto plan = sequential_tick_fft_plan();
    auto const geometry = plan.ports[1].continuous_geometry;
    iv::PersistedDataStore data;
    auto reader = data.register_reader();
    iv::TickMaterializationStore materializations;
    auto materialization_reader = materializations.register_reader();

    std::vector<iv::FFTBin> values{
        {3.0f, 5.0f}, {7.0f, 11.0f},
        {13.0f, 17.0f}, {19.0f, 23.0f},
        {29.0f, 31.0f}, {37.0f, 41.0f},
        {43.0f, 47.0f}, {53.0f, 59.0f},
    };
    std::vector<std::byte> bytes(values.size() * sizeof(iv::FFTBin));
    std::memcpy(bytes.data(), values.data(), bytes.size());
    (void)materializations.promote(
        std::make_unique<iv::TickMaterializationSnapshot>(
            1,
            1,
            iv::PersistedDataVersion{},
            std::vector<iv::TickMaterializedSampleInput>{
                iv::make_tick_materialized_continuous_input(
                    1,
                    plan.ports[1].sample_layout,
                    geometry,
                    {0},
                    {range(4, 2), range(5, 2)},
                    std::move(bytes)),
            },
            std::vector<iv::TickMaterializedEventInput>{}));

    iv::TickInvocationWorkspace workspace{
        plan,
        1,
        data,
        4,
        &combine_fft_sequential_values,
        &initialize_fft_sequential_values};
    iv::TickInvocationFrame frame{
        reader,
        materialization_reader,
        workspace,
        index(4),
        3};
    auto const inputs = static_cast<
        std::span<iv::ReflectedContinuousInputPortBinding const>>(
        frame.call().sequential_sample_inputs);
    ASSERT_EQ(inputs.size(), 1u);
    EXPECT_EQ(inputs[0].storage.geometry, geometry);

    auto const first = sequential_fft_at(inputs[0], 0);
    ASSERT_EQ(first.size(), 2u);
    EXPECT_EQ(first[0], iv::FFTBin(4.0f, 7.0f));
    EXPECT_EQ(first[1], iv::FFTBin(8.0f, 13.0f));

    auto const overlap = sequential_fft_at(inputs[0], 1);
    ASSERT_EQ(overlap.size(), 2u);
    EXPECT_EQ(overlap[0], iv::FFTBin(43.0f, 50.0f));
    EXPECT_EQ(overlap[1], iv::FFTBin(57.0f, 66.0f));

    auto const last = sequential_fft_at(inputs[0], 2);
    ASSERT_EQ(last.size(), 2u);
    EXPECT_EQ(last[0], iv::FFTBin(44.0f, 49.0f));
    EXPECT_EQ(last[1], iv::FFTBin(54.0f, 61.0f));
}

TEST(TickInvocationWorkspace,
     UntouchedSamplesPlayRecordingAndWrittenSamplesPublishFromTheSameRing)
{
    auto plan = direct_tick_plan(iv::PortKind::sample);
    plan.tick_runtime.random_access_sample_inputs.clear();
    plan.tick_runtime.nodes.back().random_access_sample_count = 0;
    iv::PersistedDataStore data;
    iv::TickInvocationWorkspace workspace{plan, 1, data, 4};
    iv::ProducerReserve reserve{iv::realtime_produced_block_storage_size};
    iv::AsyncCapacityManager manager{1};
    iv::AsyncWorkSignal work_signal;
    iv::PendingQueue pending{reserve, work_signal};
    std::atomic<bool> reservation_failed{false};
    ASSERT_EQ(manager.maintain(reserve, {1, 1, 2}), 2u);
    workspace.bind_producer_endpoint(
        0, reserve, pending, reservation_failed);

    std::array<iv::Sample, 8> source{};
    auto binding = sample_output_binding(
        std::span{source},
        1,
        0,
        iv::OutputDisposition::untouched,
        iv::mono_interleaved_channel_layout);
    binding.sequential_begin_index = 6;
    auto const begin = index(std::numeric_limits<std::int64_t>::max() - 1);
    auto const output = workspace.producer_requirements().front().output;
    auto seed = data.begin_candidate(1);
    seed.overwrite(sample_region(output, {begin, 1}, 7.0f));
    seed.overwrite(sample_region(output, {begin.advanced_by(2), 2}, 9.0f));
    seed.overwrite(sample_region(output, range(100, 4), 17.0f));
    ASSERT_EQ(data.publish(std::move(seed)), iv::PersistedDataPublishResult::published);

    auto prepared = prepare_recorded_tick(data, plan, iv::IndexCoverage{{begin, 4}});
    EXPECT_EQ(prepared->data().find_sample_region(output, index(100)), nullptr);
    {
        iv::TickInvocationFrame frame{*prepared, workspace, begin, 4};
        auto const& operation = frame.call().sample_captures.data()[0];
        ASSERT_NE(operation.context, nullptr);
        ASSERT_NE(operation.capture, nullptr);
        operation.capture(operation.context, &binding, begin, 4);
        EXPECT_EQ(source[6], iv::Sample{7.0f});
        EXPECT_EQ(source[7], iv::Sample{0.0f});
        EXPECT_EQ(source[0], iv::Sample{9.0f});
        EXPECT_EQ(source[1], iv::Sample{10.0f});
    }
    EXPECT_TRUE(pending.pin().empty());

    {
        iv::TickInvocationFrame frame{
            *prepared, workspace, index(40), 4,
            {.held_position = begin.advanced_by(2)}};
        auto const& operation = frame.call().sample_captures.data()[0];
        operation.capture(operation.context, &binding, index(40), 4);
        for (auto slot : {6u, 7u, 0u, 1u}) EXPECT_EQ(source[slot], iv::Sample{9.0f});
    }
    EXPECT_TRUE(pending.pin().empty());

    {
        iv::TickInvocationFrame frame{*prepared, workspace, begin, 4};
        auto const& operation = frame.call().sample_captures.data()[0];
        source = {100.0f, 101.0f, 102.0f, 103.0f, 104.0f, 105.0f, 106.0f, 107.0f};
        binding.disposition = iv::OutputDisposition::written;
        operation.capture(operation.context, &binding, begin, 4);
        EXPECT_TRUE(pending.pin().empty());
    }

    EXPECT_FALSE(reservation_failed.load());
    auto selected = pending.pin();
    ASSERT_FALSE(selected.empty());
    auto const bytes = queued_bytes(selected);
    ASSERT_GE(bytes.size(), sizeof(iv::RealtimeProducedRecordHeader));
    iv::RealtimeProducedRecordHeader header;
    std::memcpy(&header, bytes.data(), sizeof(header));
    EXPECT_EQ(header.payload_kind,
        iv::RealtimeProducedPayloadKind::continuous_values);
    EXPECT_EQ(header.begin, begin);
    EXPECT_EQ(header.range_extent, 4u);
    EXPECT_EQ(header.continuous_layout, iv::mono_interleaved_channel_layout);
    EXPECT_EQ(
        header.continuous_geometry,
        *iv::continuous_value_storage_geometry(
            iv::ContinuousValueTypeId::sample, std::nullopt));
    std::vector<iv::Sample> captured(header.range_extent);
    ASSERT_EQ(bytes.size(), sizeof(header) + header.payload_size);
    std::memcpy(
        captured.data(), bytes.data() + sizeof(header), header.payload_size);
    EXPECT_EQ(captured, (std::vector<iv::Sample>{
        106.0f, 107.0f, 100.0f, 101.0f}));
}

TEST(TickInvocationWorkspace,
     WrittenSampleTailFinalizesAtItsOriginalAddressAfterDisarmingAndSeeking)
{
    auto plan = direct_tick_plan(iv::PortKind::sample);
    plan.ports[0].output_latency = 2;
    iv::PersistedDataStore data;
    auto data_reader = data.register_reader();
    iv::TickMaterializationStore materializations;
    auto materialization_reader = materializations.register_reader();
    iv::TickInvocationWorkspace workspace{plan, 1, data, 4};
    iv::ProducerReserve reserve{iv::realtime_produced_block_storage_size};
    iv::AsyncCapacityManager manager{1};
    iv::AsyncWorkSignal work_signal;
    iv::PendingQueue pending{reserve, work_signal};
    std::atomic<bool> reservation_failed{false};
    ASSERT_EQ(manager.maintain(reserve, {1, 1, 2}), 2u);
    workspace.bind_producer_endpoint(0, reserve, pending, reservation_failed);

    std::array<iv::Sample, 8> source{10, 11, 12, 13, 20, 21, 22, 23};
    auto capture = [&](iv::GlobalIndex begin, std::size_t sequential_begin,
                       iv::OutputDisposition disposition) {
        iv::TickInvocationFrame frame{
            data_reader, materialization_reader, workspace, begin, 4};
        auto binding = sample_output_binding(source, 1, 2, disposition,
            iv::mono_interleaved_channel_layout);
        binding.sequential_begin_index = sequential_begin;
        auto const& operation = frame.call().sample_captures.data()[0];
        operation.capture(operation.context, &binding, begin, 4);
    };
    capture(index(100), 0, iv::OutputDisposition::written);
    capture(index(500), 4, iv::OutputDisposition::untouched);

    EXPECT_FALSE(reservation_failed.load());
    auto const bytes = queued_bytes(pending.pin());
    constexpr auto record_size = sizeof(iv::RealtimeProducedRecordHeader) + 2 * sizeof(iv::Sample);
    ASSERT_EQ(bytes.size(), 2 * record_size);
    for (std::size_t record = 0; record < 2; ++record) {
        auto const* start = bytes.data() + record * record_size;
        iv::RealtimeProducedRecordHeader header;
        std::memcpy(&header, start, sizeof(header));
        EXPECT_EQ(header.payload_kind, iv::RealtimeProducedPayloadKind::continuous_values);
        EXPECT_EQ(header.begin, index(100 + 2 * record));
        EXPECT_EQ(header.range_extent, 2u);
        ASSERT_EQ(header.payload_size, 2 * sizeof(iv::Sample));
        std::array<iv::Sample, 2> values{};
        std::memcpy(values.data(), start + sizeof(header), header.payload_size);
        EXPECT_EQ(values[0], source[2 * record]);
        EXPECT_EQ(values[1], source[2 * record + 1]);
    }
}

TEST(TickInvocationWorkspace,
     ZeroCapacityEventOutputFinalizesEmptyWrittenTailAfterDisarmingAndSeeking)
{
    auto plan = direct_tick_plan(iv::PortKind::event);
    plan.ports[0].output_latency = 2;
    plan.ports[0].max_events_per_index = 0;
    plan.tick_runtime.event_captures[0].event_acceptance_capacity = 0;
    iv::PersistedDataStore data;
    auto data_reader = data.register_reader();
    iv::TickMaterializationStore materializations;
    auto materialization_reader = materializations.register_reader();
    iv::TickInvocationWorkspace workspace{plan, 1, data, 4};
    iv::ProducerReserve reserve{iv::realtime_produced_block_storage_size};
    iv::AsyncCapacityManager manager{1};
    iv::AsyncWorkSignal work_signal;
    iv::PendingQueue pending{reserve, work_signal};
    std::atomic<bool> reservation_failed{false};
    ASSERT_EQ(manager.maintain(reserve, {1, 1, 2}), 2u);
    workspace.bind_producer_endpoint(
        0, reserve, pending, reservation_failed);

    iv::ReflectedEventOutputPortBinding binding{
        .storage = {.type = iv::EventTypeId::trigger},
        .source_type = iv::EventTypeId::trigger,
        .history = 1,
        .latency = 2,
        .disposition = iv::OutputDisposition::written,
    };

    {
        iv::TickInvocationFrame frame{
            data_reader, materialization_reader, workspace, index(-2), 4};
        auto const& operation = frame.call().event_captures.data()[0];
        operation.capture(operation.context, &binding, index(-2), 4);
        EXPECT_TRUE(pending.pin().empty());
    }
    {
        iv::TickInvocationFrame frame{
            data_reader, materialization_reader, workspace, index(500), 4};
        auto const& operation = frame.call().event_captures.data()[0];
        binding.disposition = iv::OutputDisposition::untouched;
        operation.capture(operation.context, &binding, index(500), 4);
    }

    EXPECT_FALSE(reservation_failed.load());
    auto selected = pending.pin();
    auto const bytes = queued_bytes(selected);
    ASSERT_EQ(bytes.size(), 2 * sizeof(iv::RealtimeProducedRecordHeader));
    iv::RealtimeProducedRecordHeader header;
    std::memcpy(&header, bytes.data(), sizeof(header));
    EXPECT_EQ(header.payload_kind,
        iv::RealtimeProducedPayloadKind::events);
    EXPECT_EQ(header.payload_size, 0u);
    EXPECT_EQ(header.begin, index(-2));
    EXPECT_EQ(header.range_extent, 2u);
    EXPECT_EQ(header.event_count, 0u);
    std::memcpy(&header, bytes.data() + sizeof(header), sizeof(header));
    EXPECT_EQ(header.payload_kind, iv::RealtimeProducedPayloadKind::events);
    EXPECT_EQ(header.begin, index(0));
    EXPECT_EQ(header.range_extent, 2u);
    EXPECT_EQ(header.payload_size, 0u);
    EXPECT_EQ(header.event_count, 0u);
}

TEST(TickInvocationWorkspace, EventFinalizationKeepsEveryAcceptedEqualTimeWriteInOrder)
{
    using namespace iv;
    auto plan = direct_tick_plan(PortKind::event);
    plan.ports[0].output_latency = 4;
    for (auto& port : plan.ports) port.event_type = EventTypeId::sample;
    plan.storage.ports[0].event_type = EventTypeId::sample;
    plan.event_target_subsets[0].type = EventTypeId::sample;
    PersistedDataStore data;
    auto data_reader = data.register_reader();
    TickMaterializationStore materializations;
    auto materialization_reader = materializations.register_reader();
    TickInvocationWorkspace workspace{plan, 1, data, 4};
    ProducerReserve reserve{realtime_produced_block_storage_size};
    AsyncCapacityManager manager{1};
    AsyncWorkSignal work_signal;
    PendingQueue pending{reserve, work_signal};
    std::atomic<bool> reservation_failed{false};
    ASSERT_EQ(manager.maintain(reserve, {1, 1, 2}), 2u);
    workspace.bind_producer_endpoint(0, reserve, pending, reservation_failed);
    struct EventStorage {
        std::size_t count = 0;
        std::array<TimedEvent, 8> events{};
    } storage;
    ReflectedEventOutputPortBinding binding{
        .storage = {
            .storage = reinterpret_cast<std::byte*>(&storage),
            .count_offset = offsetof(EventStorage, count),
            .events_offset = offsetof(EventStorage, events),
            .event_capacity = storage.events.size(), .type = EventTypeId::sample},
        .source_type = EventTypeId::sample, .history = 1, .latency = 4,
        .disposition = OutputDisposition::written,
    };
    std::array<std::int64_t, 5> const starts{100, 500, 1000, 1500, 2000};
    for (std::size_t invocation = 0; invocation < starts.size(); ++invocation) {
        auto const start = index(starts[invocation]);
        storage.count = storage.events.size();
        for (std::size_t event = 0; event < storage.count; ++event) {
            storage.events[event] = {start.retreated_by(invocation),
                SampleEvent{Sample{static_cast<float>(invocation * storage.count + event)}}};
        }
        TickInvocationFrame frame{data_reader, materialization_reader, workspace, start, 1};
        auto const& capture = frame.call().event_captures.data()[0];
        capture.capture(capture.context, &binding, start, 1);
    }
    {
        // This callback finalizes four disjoint written ranges with no occurrences.
        auto const start = index(2500);
        TickInvocationFrame frame{data_reader, materialization_reader, workspace, start, 4};
        auto const& capture = frame.call().event_captures.data()[0];
        binding.disposition = OutputDisposition::untouched;
        capture.capture(capture.context, &binding, start, 4);
    }
    EXPECT_FALSE(reservation_failed.load());
    auto const bytes = queued_bytes(pending.pin());
    constexpr auto event_payload_size = 40 * sizeof(TimedEvent);
    ASSERT_EQ(bytes.size(), starts.size() * sizeof(RealtimeProducedRecordHeader) + event_payload_size);
    RealtimeProducedRecordHeader header;
    std::memcpy(&header, bytes.data(), sizeof(header));
    EXPECT_EQ(header.begin, index(100));
    EXPECT_EQ(header.range_extent, 1u);
    ASSERT_EQ(header.event_count, 40u);
    ASSERT_EQ(header.payload_size, event_payload_size);
    for (std::size_t event = 0; event < header.event_count; ++event) {
        TimedEvent occurrence;
        std::memcpy(&occurrence, bytes.data() + sizeof(header) + event * sizeof(TimedEvent), sizeof(occurrence));
        EXPECT_EQ(occurrence.time, index(100));
        EXPECT_FLOAT_EQ(std::get<SampleEvent>(occurrence.value).value.value, static_cast<float>(event));
    }
    for (std::size_t range_index = 1; range_index < starts.size(); ++range_index) {
        auto const offset = range_index * sizeof(header) + event_payload_size;
        std::memcpy(&header, bytes.data() + offset, sizeof(header));
        EXPECT_EQ(header.payload_kind, RealtimeProducedPayloadKind::events);
        EXPECT_EQ(header.begin, index(starts[range_index]));
        EXPECT_EQ(header.range_extent, 1u);
        EXPECT_EQ(header.event_count, 0u);
        EXPECT_EQ(header.payload_size, 0u);
    }
}

TEST(TickInvocationWorkspace,
     ContinuousCaptureUsesResolvedGeometryAndValueLatticeCoordinates)
{
    auto const geometry = *iv::continuous_value_storage_geometry(
        iv::ContinuousValueTypeId::fft_block, std::size_t{3});
    auto plan = direct_tick_plan(iv::PortKind::sample, geometry, 1);
    iv::PersistedDataStore data;
    auto data_reader = data.register_reader();
    iv::TickMaterializationStore materializations;
    auto materialization_reader = materializations.register_reader();
    iv::TickInvocationWorkspace workspace{plan, 1, data, 4};
    iv::ProducerReserve reserve{iv::realtime_produced_block_storage_size};
    iv::AsyncCapacityManager manager{1};
    iv::AsyncWorkSignal work_signal;
    iv::PendingQueue pending{reserve, work_signal};
    std::atomic<bool> reservation_failed{false};
    ASSERT_EQ(manager.maintain(reserve, {1, 1, 2}), 2u);
    workspace.bind_producer_endpoint(
        0, reserve, pending, reservation_failed);

    constexpr std::size_t value_capacity = 16;
    constexpr std::size_t bins_per_value = 3;
    std::array<iv::FFTBin, value_capacity * bins_per_value> source{};
    for (std::size_t value = 0; value < value_capacity; ++value) {
        for (std::size_t bin = 0; bin < bins_per_value; ++bin) {
            source[value * bins_per_value + bin] = iv::FFTBin{
                static_cast<float>(100 * value + bin),
                static_cast<float>(1000 + 100 * value + bin)};
        }
    }
    iv::ReflectedContinuousOutputPortBinding binding{
        .storage = {
            .geometry = geometry,
            .value_capacity = value_capacity,
            .channel_layout = iv::mono_interleaved_channel_layout,
        },
        .history = 1,
        .latency = 0,
        .absolute_pace_exponent = 1,
        .sequential_begin_index = 14,
        .disposition = iv::OutputDisposition::written,
    };
    binding.storage.channels[0] = {
        .storage = reinterpret_cast<std::byte*>(source.data()),
        .value_capacity = value_capacity,
        .value_stride_bytes = geometry.value_size_bytes,
    };

    {
        iv::TickInvocationFrame frame{
            data_reader, materialization_reader, workspace, index(5), 4};
        auto const& operation = frame.call().sample_captures.data()[0];
        operation.capture(operation.context, &binding, index(5), 4);
    }

    EXPECT_FALSE(reservation_failed.load());
    auto const bytes = queued_bytes(pending.pin());
    ASSERT_GE(bytes.size(), sizeof(iv::RealtimeProducedRecordHeader));
    iv::RealtimeProducedRecordHeader header;
    std::memcpy(&header, bytes.data(), sizeof(header));
    EXPECT_EQ(header.payload_kind,
        iv::RealtimeProducedPayloadKind::continuous_values);
    EXPECT_EQ(header.begin, iv::GlobalIndex::from_bits(10));
    EXPECT_EQ(header.range_extent, 8u);
    EXPECT_EQ(header.continuous_layout, iv::mono_interleaved_channel_layout);
    EXPECT_EQ(header.continuous_geometry, geometry);

    std::vector<iv::FFTBin> captured(
        static_cast<std::size_t>(header.range_extent) * bins_per_value);
    ASSERT_EQ(
        bytes.size(), sizeof(header) + captured.size() * sizeof(iv::FFTBin));
    std::memcpy(
        captured.data(), bytes.data() + sizeof(header), header.payload_size);
    std::vector<iv::FFTBin> expected;
    for (auto const value : {14u, 15u, 0u, 1u, 2u, 3u, 4u, 5u}) {
        auto const begin = source.begin() + value * bins_per_value;
        expected.insert(expected.end(), begin, begin + bins_per_value);
    }
    EXPECT_EQ(captured, expected);
}

TEST(TickInvocationWorkspace,
     ContinuousVoidCaptureSkipsEmptySlowLatticeWindows)
{
    auto plan = direct_tick_plan(
        iv::PortKind::sample, sample_geometry(), -1);
    iv::PersistedDataStore data;
    auto data_reader = data.register_reader();
    iv::TickMaterializationStore materializations;
    auto materialization_reader = materializations.register_reader();
    iv::TickInvocationWorkspace workspace{plan, 1, data, 4};
    iv::ProducerReserve reserve{iv::realtime_produced_block_storage_size};
    iv::AsyncCapacityManager manager{1};
    iv::AsyncWorkSignal work_signal;
    iv::PendingQueue pending{reserve, work_signal};
    std::atomic<bool> reservation_failed{false};
    ASSERT_EQ(manager.maintain(reserve, {1, 1, 2}), 2u);
    workspace.bind_producer_endpoint(
        0, reserve, pending, reservation_failed);

    std::array<iv::Sample, 8> source{};
    auto binding = sample_output_binding(
        std::span{source},
        1,
        0,
        iv::OutputDisposition::voided,
        iv::mono_interleaved_channel_layout);
    binding.absolute_pace_exponent = -1;

    {
        iv::TickInvocationFrame frame{
            data_reader, materialization_reader, workspace, index(1), 1};
        auto const& operation = frame.call().sample_captures.data()[0];
        operation.capture(operation.context, &binding, index(1), 1);
    }
    EXPECT_TRUE(pending.pin().empty());

    {
        iv::TickInvocationFrame frame{
            data_reader, materialization_reader, workspace, index(2), 1};
        auto const& operation = frame.call().sample_captures.data()[0];
        operation.capture(operation.context, &binding, index(2), 1);
    }

    EXPECT_FALSE(reservation_failed.load());
    auto const bytes = queued_bytes(pending.pin());
    ASSERT_EQ(bytes.size(), sizeof(iv::RealtimeProducedRecordHeader));
    iv::RealtimeProducedRecordHeader header;
    std::memcpy(&header, bytes.data(), sizeof(header));
    EXPECT_EQ(header.payload_kind,
        iv::RealtimeProducedPayloadKind::void_value);
    EXPECT_EQ(header.begin, iv::GlobalIndex::from_bits(1));
    EXPECT_EQ(header.range_extent, 1u);
    EXPECT_EQ(header.continuous_layout, iv::mono_interleaved_channel_layout);
    EXPECT_EQ(header.continuous_geometry, sample_geometry());
}

TEST(TickInvocationWorkspace,
     SampleCaptureReserveExhaustionIsStickyAndPublishesNothing)
{
    auto plan = direct_tick_plan(iv::PortKind::sample);
    iv::PersistedDataStore data;
    auto data_reader = data.register_reader();
    iv::TickMaterializationStore materializations;
    auto materialization_reader = materializations.register_reader();
    iv::TickInvocationWorkspace workspace{plan, 1, data, 4};
    iv::ProducerReserve reserve{iv::realtime_produced_block_storage_size};
    iv::AsyncWorkSignal work_signal;
    iv::PendingQueue pending{reserve, work_signal};
    std::atomic<bool> reservation_failed{false};
    workspace.bind_producer_endpoint(
        0, reserve, pending, reservation_failed);

    std::array<iv::Sample, 8> source{};
    auto binding = sample_output_binding(
        std::span{source},
        1,
        0,
        iv::OutputDisposition::written,
        iv::mono_interleaved_channel_layout);

    {
        iv::TickInvocationFrame frame{
            data_reader, materialization_reader, workspace, index(8), 4};
        auto const& operation = frame.call().sample_captures.data()[0];
        operation.capture(operation.context, &binding, index(8), 4);
    }

    EXPECT_TRUE(reservation_failed.load());
    EXPECT_TRUE(pending.pin().empty());
}

TEST(TickInvocationWorkspace,
     VoidedSampleBlockPublishesOneHeaderOnlyEraseRecord)
{
    auto plan = direct_tick_plan(iv::PortKind::sample);
    iv::PersistedDataStore data;
    auto data_reader = data.register_reader();
    iv::TickMaterializationStore materializations;
    auto materialization_reader = materializations.register_reader();
    iv::TickInvocationWorkspace workspace{plan, 1, data, 4};
    iv::ProducerReserve reserve{iv::realtime_produced_block_storage_size};
    iv::AsyncCapacityManager manager{1};
    iv::AsyncWorkSignal work_signal;
    iv::PendingQueue pending{reserve, work_signal};
    std::atomic<bool> reservation_failed{false};
    ASSERT_EQ(manager.maintain(reserve, {1, 1, 2}), 2u);
    workspace.bind_producer_endpoint(
        0, reserve, pending, reservation_failed);

    std::array<iv::Sample, 8> source{};
    auto binding = sample_output_binding(
        std::span{source},
        1,
        0,
        iv::OutputDisposition::voided,
        iv::mono_interleaved_channel_layout);

    {
        iv::TickInvocationFrame frame{
            data_reader, materialization_reader, workspace, index(-4), 4};
        auto const& operation = frame.call().sample_captures.data()[0];
        operation.capture(operation.context, &binding, index(-4), 4);
    }

    EXPECT_FALSE(reservation_failed.load());
    auto const bytes = queued_bytes(pending.pin());
    ASSERT_EQ(bytes.size(), sizeof(iv::RealtimeProducedRecordHeader));
    iv::RealtimeProducedRecordHeader header;
    std::memcpy(&header, bytes.data(), sizeof(header));
    EXPECT_EQ(header.payload_kind,
        iv::RealtimeProducedPayloadKind::void_value);
    EXPECT_EQ(header.payload_size, 0u);
    EXPECT_EQ(header.begin, index(-4));
    EXPECT_EQ(header.range_extent, 4u);
    EXPECT_EQ(header.continuous_layout, iv::mono_interleaved_channel_layout);
    EXPECT_EQ(
        header.continuous_geometry,
        *iv::continuous_value_storage_geometry(
            iv::ContinuousValueTypeId::sample, std::nullopt));
}

TEST(BackgroundEvaluationTransaction,
     AppliesOverlappingSampleRecordsPackedAcrossPhysicalBlocksInOrder)
{
    auto graph = queued_persisted_graph(iv::PortKind::sample);
    iv::ResourceContext resources;
    auto tock_states = graph.tock_state_layout.create_storage(resources);
    tock_states.initialize();
    iv::BackgroundCoverageState coverage{1};
    iv::BackgroundPropagationWorkspace propagation{
        graph.background_evaluation_plan, graph.specialization.sample_rate};
    iv::PersistedDataStore data;
    auto reader = data.register_reader();
    iv::TickMaterializationStore materializations;
    iv::ProducerReserve reserve{64};
    iv::AsyncCapacityManager manager{1};
    iv::AsyncWorkSignal work_signal;
    iv::PendingQueue pending{reserve, work_signal};
    ASSERT_EQ(manager.maintain(reserve, {4, 4, 8}), 8u);

    std::array<iv::Sample, 4> first{10.0f, 11.0f, 12.0f, 13.0f};
    iv::ProducedBlockChain chain;
    iv::ProducedBlockWriter writer;
    append_record(
        reserve,
        chain, writer,
        {
            .payload_kind = iv::RealtimeProducedPayloadKind::continuous_values,
            .payload_size = sizeof(first),
            .begin = index(2),
            .range_extent = first.size(),
            .continuous_layout = iv::mono_interleaved_channel_layout,
            .continuous_geometry = *iv::continuous_value_storage_geometry(
                iv::ContinuousValueTypeId::sample, std::nullopt),
        },
        std::as_bytes(std::span{first}));
    std::array<iv::Sample, 2> second{30.0f, 31.0f};
    append_record(
        reserve,
        chain, writer,
        {
            .payload_kind = iv::RealtimeProducedPayloadKind::continuous_values,
            .payload_size = sizeof(second),
            .begin = index(3),
            .range_extent = second.size(),
            .continuous_layout = iv::mono_interleaved_channel_layout,
            .continuous_geometry = *iv::continuous_value_storage_geometry(
                iv::ContinuousValueTypeId::sample, std::nullopt),
        },
        std::as_bytes(std::span{second}));
    ASSERT_TRUE(pending.publish(std::move(chain)));

    auto const output = data.resolve_output(
        local_output(iv::PortKind::sample, 0));
    struct RecordedPrefixes {
        std::array<iv::GlobalIndex, 2> positions{};
        std::array<std::size_t, 2> sizes{};
        std::size_t count = 0;
    } recorded;
    std::array routes{iv::BackgroundProducedInputRoute{
        .output = output,
        .port = 0,
        .kind = iv::PortKind::sample,
        .recording = {&recorded, +[](void* target, iv::GlobalIndex begin, std::vector<std::byte>&& bytes) noexcept {
            auto& prefixes = *static_cast<RecordedPrefixes*>(target);
            if (prefixes.count < prefixes.positions.size()) {
                prefixes.positions[prefixes.count] = begin;
                prefixes.sizes[prefixes.count] = bytes.size();
            }
            ++prefixes.count;
        }},
    }};
    std::array selections{pending.pin()};
    iv::BackgroundEvaluationTransaction transaction{
        graph,
        tock_states,
        coverage,
        propagation,
        data,
        materializations,
        {},
        routes,
        selections,
    };
    auto result = transaction.execute();
    ASSERT_TRUE(result.has_value()) << result.error();
    ASSERT_EQ(result->status, iv::BackgroundEvaluationStatus::committed);
    ASSERT_TRUE(result->published_data.has_value());
    EXPECT_EQ(recorded.count, 2u);
    EXPECT_EQ(recorded.positions, (std::array{index(2), index(3)}));
    EXPECT_EQ(recorded.sizes, (std::array{sizeof(first), sizeof(second)}));

    auto published = reader.pin();
    EXPECT_EQ(published->sample_region_count(), 1u);
    std::array expected{10.0f, 30.0f, 31.0f, 13.0f};
    for (std::size_t offset = 0; offset < expected.size(); ++offset) {
        auto const position = index(2).advanced_by(offset);
        auto const* region =
            published->find_sample_region(output, position);
        ASSERT_NE(region, nullptr);
        EXPECT_FLOAT_EQ(region->at(position, 0).value, expected[offset]);
    }
}

TEST(ProjectAudioRecording, AppendsAcrossBlocksAndOverwritesBySamplePosition)
{
    namespace fs = std::filesystem;
    auto const root = fs::temp_directory_path() / ("iv-recording-" + std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(fs::create_directory(root));
    struct RemoveDirectory {
        fs::path path;
        ~RemoveDirectory() { std::error_code ignored; fs::remove_all(path, ignored); }
    } cleanup{root};

    {
        iv::ProjectAudioRecording recording(root);
        auto resource = recording.resources();
        EXPECT_THROW(resource.bind_fn(resource.owner, "../elsewhere", 1, 48000, 1), std::invalid_argument);
        auto binding = resource.bind_fn(resource.owner, "recordings", 1, 48000, 1);
        auto submit = [&](std::int64_t begin, std::initializer_list<float> samples) {
            auto const bytes = std::as_bytes(std::span{samples.begin(), samples.size()});
            binding.submit_fn(binding.target, index(begin), std::vector<std::byte>(bytes.begin(), bytes.end()));
        };
        submit(-2, {1.0f, 2.0f});
        submit(0, {3.0f, 4.0f});
        submit(8, {5.0f, 6.0f});
        submit(-1, {10.0f, 11.0f});
    }

    std::vector<fs::path> takes;
    for (auto const& take : fs::directory_iterator(root / "recordings")) takes.push_back(take.path());
    ASSERT_EQ(takes.size(), 1u);
    auto check_part = [&](char const* name, std::initializer_list<float> expected) {
        std::ifstream file(takes.front() / name, std::ios::binary);
        ASSERT_TRUE(file);
        file.seekg(52); // Float WAV data chunk length, immediately before its samples.
        EXPECT_EQ(iv::details::read_u32_le(file), expected.size() * sizeof(float));
        for (float value : expected) {
            auto const bits = iv::details::read_u32_le(file);
            ASSERT_TRUE(bits);
            EXPECT_FLOAT_EQ(std::bit_cast<float>(*bits), value);
        }
        EXPECT_EQ(file.peek(), std::char_traits<char>::eof());
    };
    check_part("region--2.wav", {1.0f, 10.0f, 11.0f, 4.0f});
    check_part("region-8.wav", {5.0f, 6.0f});
}

TEST(BackgroundEvaluationTransaction,
     BufferedBackingPressureRetainsQueuedRecordingForRetry)
{
    auto graph = queued_persisted_graph(iv::PortKind::sample);
    iv::ResourceContext resources;
    auto states = graph.tock_state_layout.create_storage(resources);
    states.initialize();
    iv::BackgroundCoverageState coverage{1};
    iv::BackgroundPropagationWorkspace propagation{
        graph.background_evaluation_plan, graph.specialization.sample_rate};
    iv::PersistedDataStore probe;
    iv::BufferedStorageLimits limits;
    limits.max_backing_bytes = 2 * probe.buffered_storage_usage().page_size;
    iv::PersistedDataStore data{limits};
    auto const output = data.resolve_output(local_output(iv::PortKind::sample, 0));
    auto seed = data.begin_candidate(1);
    seed.overwrite(sample_region(output, range(0, 4), 10));
    ASSERT_EQ(data.publish(std::move(seed)), iv::PersistedDataPublishResult::published);
    auto old_reader = data.register_reader();
    auto old = old_reader.pin();
    auto current = data.begin_candidate(2);
    current.overwrite(sample_region(output, range(0, 4), 20));
    ASSERT_EQ(data.publish(std::move(current)), iv::PersistedDataPublishResult::published);
    auto reader = data.register_reader();
    auto const version = reader.pin()->version();

    iv::TickMaterializationStore materializations;
    iv::ProducerReserve reserve{iv::realtime_produced_block_storage_size};
    iv::AsyncCapacityManager manager{1};
    iv::AsyncWorkSignal work_signal;
    iv::PendingQueue pending{reserve, work_signal};
    ASSERT_EQ(manager.maintain(reserve, {1, 1, 2}), 2u);
    std::array<iv::Sample, 4> payload{30, 31, 32, 33};
    publish_record(reserve, pending, {
        .payload_kind = iv::RealtimeProducedPayloadKind::continuous_values,
        .payload_size = sizeof(payload),
        .begin = index(0),
        .range_extent = 4,
        .continuous_layout = iv::mono_interleaved_channel_layout,
        .continuous_geometry = sample_geometry(),
    }, std::as_bytes(std::span{payload}));
    auto const bytes = queued_bytes(pending.pin());
    std::array routes{iv::BackgroundProducedInputRoute{.output = output, .port = 0, .kind = iv::PortKind::sample}};
    std::array selections{pending.pin()};
    iv::BackgroundEvaluationTransaction failed{graph, states, coverage, propagation,
        data, materializations, {.semantic_version = 3}, routes, selections};
    auto failure = failed.execute();
    ASSERT_FALSE(failure.has_value());
    EXPECT_NE(failure.error().find("backing limit"), std::string::npos);
    EXPECT_EQ(reader.pin()->version(), version);
    EXPECT_EQ(queued_bytes(pending.pin()), bytes);
    EXPECT_FLOAT_EQ(old->find_sample_region(output, index(0))->at(index(0), 0).value, 10);

    old = {};
    (void)data.reclaim_retired();
    iv::BackgroundEvaluationTransaction retry{graph, states, coverage, propagation,
        data, materializations, {.semantic_version = 3}, routes, selections};
    auto accepted = retry.execute();
    ASSERT_TRUE(accepted.has_value()) << accepted.error();
    EXPECT_EQ(accepted->status, iv::BackgroundEvaluationStatus::committed);
    auto published = reader.pin();
    EXPECT_FLOAT_EQ(published->find_sample_region(output, index(0))->at(index(0), 0).value, 30);
}

TEST(BackgroundEvaluationTransaction,
     PublishesQueuedDynamicContinuousValuesIntoCanonicalRegions)
{
    auto const geometry = *iv::continuous_value_storage_geometry(
        iv::ContinuousValueTypeId::fft_block, std::size_t{3});
    auto graph = queued_persisted_graph(iv::PortKind::sample, geometry);
    iv::ResourceContext resources;
    auto tock_states = graph.tock_state_layout.create_storage(resources);
    tock_states.initialize();
    iv::BackgroundCoverageState coverage{1};
    iv::BackgroundPropagationWorkspace propagation{
        graph.background_evaluation_plan, graph.specialization.sample_rate};
    iv::PersistedDataStore data;
    auto reader = data.register_reader();
    iv::TickMaterializationStore materializations;
    iv::ProducerReserve reserve{iv::realtime_produced_block_storage_size};
    iv::AsyncCapacityManager manager{1};
    iv::AsyncWorkSignal work_signal;
    iv::PendingQueue pending{reserve, work_signal};
    ASSERT_EQ(manager.maintain(reserve, {1, 1, 2}), 2u);

    std::array<iv::FFTBin, 6> values{
        iv::FFTBin{1.0f, 2.0f},
        iv::FFTBin{3.0f, 4.0f},
        iv::FFTBin{5.0f, 6.0f},
        iv::FFTBin{7.0f, 8.0f},
        iv::FFTBin{9.0f, 10.0f},
        iv::FFTBin{11.0f, 12.0f},
    };
    publish_record(
        reserve,
        pending,
        {
            .payload_kind =
                iv::RealtimeProducedPayloadKind::continuous_values,
            .payload_size = sizeof(values),
            .begin = index(20),
            .range_extent = 2,
            .continuous_layout = iv::mono_interleaved_channel_layout,
            .continuous_geometry = geometry,
        },
        std::as_bytes(std::span{values}));

    auto const output = data.resolve_output(
        local_output(iv::PortKind::sample, 0));
    std::array routes{iv::BackgroundProducedInputRoute{
        .output = output,
        .port = 0,
        .kind = iv::PortKind::sample,
    }};
    std::array selections{pending.pin()};
    iv::BackgroundEvaluationTransaction transaction{
        graph,
        tock_states,
        coverage,
        propagation,
        data,
        materializations,
        {},
        routes,
        selections,
    };
    auto result = transaction.execute();
    ASSERT_TRUE(result.has_value()) << result.error();
    ASSERT_EQ(result->status, iv::BackgroundEvaluationStatus::committed);

    auto published = reader.pin();
    auto const regions = published->sample_regions(
        output, iv::mono_interleaved_channel_layout);
    ASSERT_EQ(regions.size(), 1u);
    EXPECT_EQ(regions.front().range, range(20, 2));
    auto selected = regions.front().selected_view(range(20, 2));
    iv::ContinuousRegionStorageView view{
        .storage = selected.storage_data(), .range = selected.range, .geometry = geometry,
        .channel_layout = selected.layout};
    iv::ContinuousRegion<iv::FFTBlock> region{view};
    for (std::size_t frame = 0; frame < 2; ++frame) {
        auto const block = region.value(frame);
        ASSERT_EQ(block.size(), 3u);
        for (std::size_t bin = 0; bin < block.size(); ++bin) {
            EXPECT_EQ(block[bin], values[frame * 3 + bin]);
        }
    }
}

TEST(BackgroundEvaluationTransaction,
     RetiresADisappearedDestinationInTheSuccessorReconciliationCommit)
{
    iv::CompiledGraph graph;
    graph.project_generation = 2;
    graph.specialization.sample_rate = 48000;
    iv::ResourceContext resources;
    auto tock_states = graph.tock_state_layout.create_storage(resources);
    tock_states.initialize();
    iv::BackgroundCoverageState coverage{0};
    iv::BackgroundPropagationWorkspace propagation{
        graph.background_evaluation_plan, graph.specialization.sample_rate};
    iv::PersistedDataStore data;
    auto reader = data.register_reader();
    auto const output = data.resolve_output(
        local_output(iv::PortKind::sample, 0));
    auto initial = data.begin_candidate(1);
    initial.overwrite(iv::PersistedSampleRegion{
        .output = output,
        .range = range(2, 2),
        .layout = iv::mono_interleaved_channel_layout,
        .values = {iv::Sample{10.0f}, iv::Sample{11.0f}},
    });
    ASSERT_EQ(
        data.publish(std::move(initial)),
        iv::PersistedDataPublishResult::published);

    iv::TickMaterializationStore materializations;
    std::array retired{output};
    iv::BackgroundEvaluationTransaction transaction{
        graph,
        tock_states,
        coverage,
        propagation,
        data,
        materializations,
        iv::BackgroundTransactionInputs{
            .retired_outputs = retired,
        },
        {},
        {},
    };
    auto result = transaction.execute();
    ASSERT_TRUE(result.has_value()) << result.error();
    ASSERT_EQ(result->status, iv::BackgroundEvaluationStatus::committed);
    ASSERT_TRUE(result->published_data.has_value());
    ASSERT_TRUE(result->promoted_tick_materialization.has_value());

    auto published = reader.pin();
    EXPECT_EQ(published->sample_region_count(), 0u);
    EXPECT_EQ(published->find_sample_region(output, index(2)), nullptr);
}

TEST(BackgroundEvaluationTransaction,
     RetiresInheritedDestinationBeforeApplyingSuccessorWrites)
{
    auto graph = queued_persisted_graph(iv::PortKind::sample);
    iv::ResourceContext resources;
    auto tock_states = graph.tock_state_layout.create_storage(resources);
    tock_states.initialize();
    iv::BackgroundCoverageState coverage{1};
    iv::BackgroundPropagationWorkspace propagation{
        graph.background_evaluation_plan, graph.specialization.sample_rate};
    iv::PersistedDataStore data;
    auto reader = data.register_reader();
    auto const output = data.resolve_output(
        local_output(iv::PortKind::sample, 0));
    auto initial = data.begin_candidate(1);
    initial.overwrite(iv::PersistedSampleRegion{
        .output = output,
        .range = range(2, 2),
        .layout = iv::mono_interleaved_channel_layout,
        .values = {iv::Sample{10.0f}, iv::Sample{11.0f}},
    });
    ASSERT_EQ(
        data.publish(std::move(initial)),
        iv::PersistedDataPublishResult::published);

    iv::ProducerReserve reserve{iv::realtime_produced_block_storage_size};
    iv::AsyncCapacityManager manager{1};
    iv::AsyncWorkSignal work_signal;
    iv::PendingQueue pending{reserve, work_signal};
    ASSERT_EQ(manager.maintain(reserve, {1, 1, 2}), 2u);
    std::array<iv::Sample, 2> successor_values{40.0f, 41.0f};
    publish_record(
        reserve,
        pending,
        {
            .payload_kind = iv::RealtimeProducedPayloadKind::continuous_values,
            .payload_size = sizeof(successor_values),
            .begin = index(10),
            .range_extent = successor_values.size(),
            .continuous_layout = iv::mono_interleaved_channel_layout,
            .continuous_geometry = *iv::continuous_value_storage_geometry(
                iv::ContinuousValueTypeId::sample, std::nullopt),
        },
        std::as_bytes(std::span{successor_values}));

    iv::TickMaterializationStore materializations;
    std::array retired{output};
    std::array routes{iv::BackgroundProducedInputRoute{
        .output = output,
        .port = 0,
        .kind = iv::PortKind::sample,
    }};
    std::array selections{pending.pin()};
    iv::BackgroundEvaluationTransaction transaction{
        graph,
        tock_states,
        coverage,
        propagation,
        data,
        materializations,
        iv::BackgroundTransactionInputs{
            .retired_outputs = retired,
        },
        routes,
        selections,
    };
    auto result = transaction.execute();
    ASSERT_TRUE(result.has_value()) << result.error();
    ASSERT_EQ(result->status, iv::BackgroundEvaluationStatus::committed);

    auto published = reader.pin();
    EXPECT_EQ(published->find_sample_region(output, index(2)), nullptr);
    auto const* successor =
        published->find_sample_region(output, index(10));
    ASSERT_NE(successor, nullptr);
    EXPECT_FLOAT_EQ(successor->at(index(10), 0).value, 40.0f);
    EXPECT_FLOAT_EQ(successor->at(index(11), 0).value, 41.0f);
}

TEST(BackgroundEvaluationTransaction,
     EmptyQueuedEventWindowAuthoritativelyReplacesExistingEvents)
{
    auto graph = queued_persisted_graph(iv::PortKind::event);
    iv::ResourceContext resources;
    auto tock_states = graph.tock_state_layout.create_storage(resources);
    tock_states.initialize();
    iv::BackgroundCoverageState coverage{1};
    iv::BackgroundPropagationWorkspace propagation{
        graph.background_evaluation_plan, graph.specialization.sample_rate};
    iv::PersistedDataStore data;
    auto reader = data.register_reader();
    auto const output = data.resolve_output(
        local_output(iv::PortKind::event, 0));
    auto seed = data.begin_candidate(1);
    seed.overwrite(event_chunk(output, range(0, 4), {1}));
    ASSERT_EQ(data.publish(std::move(seed)),
        iv::PersistedDataPublishResult::published);

    iv::TickMaterializationStore materializations;
    iv::ProducerReserve reserve{iv::realtime_produced_block_storage_size};
    iv::AsyncCapacityManager manager{1};
    iv::AsyncWorkSignal work_signal;
    iv::PendingQueue pending{reserve, work_signal};
    ASSERT_EQ(manager.maintain(reserve, {1, 1, 2}), 2u);
    publish_record(reserve, pending, {
        .payload_kind = iv::RealtimeProducedPayloadKind::events,
        .payload_size = 0,
        .begin = index(0),
        .range_extent = 4,
        .event_type = iv::EventTypeId::trigger,
        .event_count = 0,
    });

    std::array routes{iv::BackgroundProducedInputRoute{
        .output = output,
        .port = 0,
        .kind = iv::PortKind::event,
    }};
    std::array selections{pending.pin()};
    iv::BackgroundEvaluationTransaction transaction{
        graph,
        tock_states,
        coverage,
        propagation,
        data,
        materializations,
        {.semantic_version = 2},
        routes,
        selections,
    };
    auto result = transaction.execute();
    ASSERT_TRUE(result.has_value()) << result.error();
    ASSERT_EQ(result->status, iv::BackgroundEvaluationStatus::committed);

    auto published = reader.pin();
    auto const* emptied = published->find_event_chunk(output, index(1));
    ASSERT_NE(emptied, nullptr);
    EXPECT_EQ(emptied->range, range(0, 4));
    EXPECT_TRUE(emptied->events.empty());
}

TEST(BackgroundEvaluationTransaction,
     AppendingEventsFillsRecordingGapsAndKeepsEarlierQueuedEvents)
{
    auto graph = queued_persisted_graph(iv::PortKind::event);
    iv::ResourceContext resources;
    auto tock_states = graph.tock_state_layout.create_storage(resources);
    tock_states.initialize();
    iv::BackgroundCoverageState coverage{1};
    iv::BackgroundPropagationWorkspace propagation{
        graph.background_evaluation_plan, graph.specialization.sample_rate};
    iv::PersistedDataStore data;
    auto reader = data.register_reader();
    auto const output = data.resolve_output(local_output(iv::PortKind::event, 0));
    auto seed = data.begin_candidate(1);
    seed.overwrite(event_chunk(output, range(2, 4), {3}));
    ASSERT_EQ(data.publish(std::move(seed)), iv::PersistedDataPublishResult::published);

    iv::ProducerReserve reserve{iv::realtime_produced_block_storage_size};
    iv::AsyncCapacityManager manager{1};
    iv::AsyncWorkSignal work_signal;
    iv::PendingQueue pending{reserve, work_signal};
    ASSERT_EQ(manager.maintain(reserve, {1, 1, 2}), 2u);
    iv::ProducedBlockChain chain;
    iv::ProducedBlockWriter writer;
    auto append = [&](std::int64_t begin, std::size_t extent, std::span<iv::TimedEvent const> events) {
        append_record(reserve, chain, writer, {
            .payload_kind = iv::RealtimeProducedPayloadKind::append_events_in_gaps,
            .payload_size = events.size_bytes(),
            .begin = index(begin),
            .range_extent = extent,
            .event_type = iv::EventTypeId::trigger,
            .event_count = events.size(),
        }, std::as_bytes(events));
    };
    std::array const first{iv::TimedEvent{index(1), iv::TriggerEvent{}},
        iv::TimedEvent{index(4), iv::TriggerEvent{}}, iv::TimedEvent{index(7), iv::TriggerEvent{}}};
    std::array const second{iv::TimedEvent{index(6), iv::TriggerEvent{}},
        iv::TimedEvent{index(8), iv::TriggerEvent{}}, iv::TimedEvent{index(9), iv::TriggerEvent{}}};
    std::array const third{iv::TimedEvent{index(3), iv::TriggerEvent{}}};
    append(0, 8, first);
    append(6, 4, second);
    append(3, 1, third);
    ASSERT_TRUE(pending.publish(std::move(chain)));

    iv::TickMaterializationStore materializations;
    std::array routes{iv::BackgroundProducedInputRoute{.output = output, .port = 0, .kind = iv::PortKind::event}};
    std::array selections{pending.pin()};
    iv::BackgroundEvaluationTransaction transaction{
        graph, tock_states, coverage, propagation, data, materializations,
        {.semantic_version = 2}, routes, selections,
    };
    auto result = transaction.execute();
    ASSERT_TRUE(result.has_value()) << result.error();
    ASSERT_EQ(result->status, iv::BackgroundEvaluationStatus::committed);

    auto published = reader.pin();
    auto const timeline = published->event_timeline(output, iv::EventTypeId::trigger);
    std::vector<iv::GlobalIndex> indices;
    for (auto const& event : timeline) indices.push_back(event.time);
    EXPECT_EQ(indices, (std::vector{index(1), index(3), index(7), index(8), index(9)}));
    auto const* recorded = published->find_event_coverage(output, iv::EventTypeId::trigger);
    ASSERT_NE(recorded, nullptr);
    EXPECT_EQ(*recorded, iv::IndexCoverage{range(0, 10)});
}

TEST(BackgroundEvaluationTransaction,
     QueuedSampleVoidErasesOnlyItsAddressedPersistedRange)
{
    auto graph = queued_persisted_graph(iv::PortKind::sample);
    iv::ResourceContext resources;
    auto tock_states = graph.tock_state_layout.create_storage(resources);
    tock_states.initialize();
    iv::BackgroundCoverageState coverage{1};
    iv::BackgroundPropagationWorkspace propagation{
        graph.background_evaluation_plan, graph.specialization.sample_rate};
    iv::PersistedDataStore data;
    auto reader = data.register_reader();
    auto const output = data.resolve_output(
        local_output(iv::PortKind::sample, 0));
    auto seed = data.begin_candidate(1);
    seed.overwrite(sample_region(output, range(0, 8), 1.0f));
    ASSERT_EQ(data.publish(std::move(seed)),
        iv::PersistedDataPublishResult::published);

    iv::TickMaterializationStore materializations;
    iv::ProducerReserve reserve{iv::realtime_produced_block_storage_size};
    iv::AsyncCapacityManager manager{1};
    iv::AsyncWorkSignal work_signal;
    iv::PendingQueue pending{reserve, work_signal};
    ASSERT_EQ(manager.maintain(reserve, {1, 1, 2}), 2u);
    publish_record(reserve, pending, {
        .payload_kind = iv::RealtimeProducedPayloadKind::void_value,
        .payload_size = 0,
        .begin = index(2),
        .range_extent = 4,
        .continuous_layout = iv::mono_interleaved_channel_layout,
        .continuous_geometry = *iv::continuous_value_storage_geometry(
            iv::ContinuousValueTypeId::sample, std::nullopt),
    });

    std::array routes{iv::BackgroundProducedInputRoute{
        .output = output,
        .port = 0,
        .kind = iv::PortKind::sample,
    }};
    std::array selections{pending.pin()};
    iv::BackgroundEvaluationTransaction transaction{
        graph,
        tock_states,
        coverage,
        propagation,
        data,
        materializations,
        {.semantic_version = 2},
        routes,
        selections,
    };
    auto result = transaction.execute();
    ASSERT_TRUE(result.has_value()) << result.error();
    ASSERT_EQ(result->status, iv::BackgroundEvaluationStatus::committed);

    auto published = reader.pin();
    EXPECT_EQ(published->sample_region_count(), 2u);
    EXPECT_NE(published->find_sample_region(output, index(1)), nullptr);
    EXPECT_EQ(published->find_sample_region(output, index(2)), nullptr);
    EXPECT_EQ(published->find_sample_region(output, index(5)), nullptr);
    EXPECT_NE(published->find_sample_region(output, index(6)), nullptr);
}

TEST(BackgroundEvaluationTransaction,
     QueuedEventVoidErasesOnlyItsAddressedPersistedRange)
{
    auto graph = queued_persisted_graph(iv::PortKind::event);
    iv::ResourceContext resources;
    auto tock_states = graph.tock_state_layout.create_storage(resources);
    tock_states.initialize();
    iv::BackgroundCoverageState coverage{1};
    iv::BackgroundPropagationWorkspace propagation{
        graph.background_evaluation_plan, graph.specialization.sample_rate};
    iv::PersistedDataStore data;
    auto reader = data.register_reader();
    auto const output = data.resolve_output(
        local_output(iv::PortKind::event, 0));
    auto seed = data.begin_candidate(1);
    seed.overwrite(event_chunk(output, range(0, 8), {1, 3, 5, 7}));
    ASSERT_EQ(data.publish(std::move(seed)),
        iv::PersistedDataPublishResult::published);

    iv::TickMaterializationStore materializations;
    iv::ProducerReserve reserve{iv::realtime_produced_block_storage_size};
    iv::AsyncCapacityManager manager{1};
    iv::AsyncWorkSignal work_signal;
    iv::PendingQueue pending{reserve, work_signal};
    ASSERT_EQ(manager.maintain(reserve, {1, 1, 2}), 2u);
    publish_record(reserve, pending, {
        .payload_kind = iv::RealtimeProducedPayloadKind::void_value,
        .payload_size = 0,
        .begin = index(2),
        .range_extent = 4,
        .event_type = iv::EventTypeId::trigger,
        .event_count = 0,
    });

    std::array routes{iv::BackgroundProducedInputRoute{
        .output = output,
        .port = 0,
        .kind = iv::PortKind::event,
    }};
    std::array selections{pending.pin()};
    iv::BackgroundEvaluationTransaction transaction{
        graph,
        tock_states,
        coverage,
        propagation,
        data,
        materializations,
        {.semantic_version = 2},
        routes,
        selections,
    };
    auto result = transaction.execute();
    ASSERT_TRUE(result.has_value()) << result.error();
    ASSERT_EQ(result->status, iv::BackgroundEvaluationStatus::committed);

    auto published = reader.pin();
    auto const* prefix = published->find_event_chunk(output, index(1));
    auto const* suffix = published->find_event_chunk(output, index(7));
    ASSERT_NE(prefix, nullptr);
    ASSERT_NE(suffix, nullptr);
    ASSERT_EQ(prefix->events.size(), 1u);
    ASSERT_EQ(suffix->events.size(), 1u);
    EXPECT_EQ(prefix->events[0].time, index(1));
    EXPECT_EQ(suffix->events[0].time, index(7));
    EXPECT_EQ(published->find_event_chunk(output, index(3)), nullptr);
    EXPECT_EQ(published->find_event_chunk(output, index(5)), nullptr);
}

TEST(RealtimePersistedState, CapturesCoherentDataAndMaterializationVersions)
{
    iv::PersistedDataStore data;
    iv::TickMaterializationStore materializations;
    auto const output = data.resolve_output(
        stable_output(iv::PortKind::sample, "samples"));
    auto candidate = data.begin_candidate(2);
    candidate.overwrite(sample_region(output, range(0, 4), 30.0f));
    ASSERT_EQ(data.publish(std::move(candidate)),
        iv::PersistedDataPublishResult::published);
    auto materialization = std::make_unique<iv::TickMaterializationSnapshot>(
        5,
        2,
        iv::PersistedDataVersion{.semantic = 2, .revision = 1},
        std::vector<iv::TickMaterializedSampleInput>{},
        std::vector<iv::TickMaterializedEventInput>{});
    (void)materializations.promote(std::move(materialization));

    auto state = iv::RealtimePersistedState::prepare(
        5, data, materializations);
    ASSERT_TRUE(state->capture_current().has_value());
    EXPECT_EQ(state->data().version(), state->materialization().data_version());
    EXPECT_NE(state->data().find_sample_region(output, index(0)), nullptr);
}

TEST(RealtimePersistedStateMailbox,
     AdoptsOnlyTheNewestCoherentDataAndMaterializationPair)
{
    iv::PersistedDataStore data;
    iv::TickMaterializationStore materializations;
    iv::RealtimePersistedStateMailbox mailbox;
    auto const output = data.resolve_output(
        local_output(iv::PortKind::sample, 0));

    auto initial = iv::RealtimePersistedState::prepare_initial(3, data);
    ASSERT_TRUE(initial->capture_initial());
    mailbox.activate_generation(std::move(initial));
    auto const* initial_active = mailbox.adopt(3);
    ASSERT_NE(initial_active, nullptr);
    EXPECT_EQ(initial_active->data().version(), (iv::PersistedDataVersion{}));
    EXPECT_EQ(initial_active->materialization().generation(), 3u);

    auto publish_pair = [&](std::uint64_t semantic, float first) {
        auto state = iv::RealtimePersistedState::prepare(
            3, data, materializations);
        auto candidate = data.begin_candidate(semantic);
        candidate.overwrite(sample_region(output, range(0, 4), first));
        ASSERT_EQ(data.publish(std::move(candidate)),
            iv::PersistedDataPublishResult::published);
        auto reader = data.register_reader();
        auto pinned = reader.pin();
        (void)materializations.promote(
            std::make_unique<iv::TickMaterializationSnapshot>(
                3,
                semantic,
                pinned->version(),
                std::vector<iv::TickMaterializedSampleInput>{},
                std::vector<iv::TickMaterializedEventInput>{}));
        auto captured = state->capture_current();
        ASSERT_TRUE(captured.has_value()) << captured.error();
        mailbox.publish(std::move(state));
    };

    publish_pair(1, 10.0f);
    publish_pair(2, 20.0f);

    auto const* adopted = mailbox.adopt(3);
    ASSERT_NE(adopted, nullptr);
    EXPECT_EQ(adopted->data().version(),
        (iv::PersistedDataVersion{.semantic = 2, .revision = 2}));
    EXPECT_EQ(
        adopted->materialization().data_version(),
        adopted->data().version());
    auto const* region = adopted->data().find_sample_region(output, index(0));
    ASSERT_NE(region, nullptr);
    EXPECT_FLOAT_EQ(region->at(index(0), 0).value, 20.0f);

    EXPECT_EQ(mailbox.reclaim_returned(), 2u);
    EXPECT_EQ(data.reclaim_retired(), 2u);
    EXPECT_EQ(materializations.reclaim_retired(), 2u);
}

TEST(RealtimePersistedStateMailbox,
     InitialStateSelectsTheActivationVersionWithoutPinningUnrequestedPayload)
{
    iv::PersistedDataStore data;
    auto initial = iv::RealtimePersistedState::prepare_initial(4, data);
    auto const output = data.resolve_output(
        stable_output(iv::PortKind::sample, "late-data"));

    auto candidate = data.begin_candidate(7);
    candidate.overwrite(sample_region(output, range(0, 4), 30.0f));
    ASSERT_EQ(data.publish(std::move(candidate)),
        iv::PersistedDataPublishResult::published);

    ASSERT_TRUE(initial->capture_initial());
    EXPECT_FALSE(initial->capture_initial());
    EXPECT_EQ(initial->data().version(),
        (iv::PersistedDataVersion{.semantic = 7, .revision = 1}));
    EXPECT_EQ(initial->data().find_sample_region(output, index(0)), nullptr);
    EXPECT_EQ(initial->materialization().generation(), 4u);
    EXPECT_EQ(
        initial->materialization().data_version(), initial->data().version());
}

TEST(RealtimePersistedStateMailbox,
     RejectsAStateForAnotherExecutionGeneration)
{
    iv::PersistedDataStore data;
    iv::RealtimePersistedStateMailbox mailbox;
    auto initial = iv::RealtimePersistedState::prepare_initial(3, data);
    ASSERT_TRUE(initial->capture_initial());
    mailbox.activate_generation(std::move(initial));
    auto const* active = mailbox.adopt(3);
    ASSERT_NE(active, nullptr);

    auto successor = iv::RealtimePersistedState::prepare_initial(4, data);
    ASSERT_TRUE(successor->capture_initial());
    mailbox.publish(std::move(successor));
    EXPECT_EQ(mailbox.adopt(3), active);
    EXPECT_EQ(mailbox.reclaim_returned(), 1u);
}

TEST(RealtimePersistedStateMailbox,
     GenerationActivationRejectsLateOldGenerationPublication)
{
    iv::PersistedDataStore data;
    iv::RealtimePersistedStateMailbox mailbox;
    auto capture_initial = [&](std::uint64_t generation) {
        auto state = iv::RealtimePersistedState::prepare_initial(
            generation, data);
        EXPECT_TRUE(state->capture_initial());
        return state;
    };

    mailbox.activate_generation(capture_initial(3));
    mailbox.publish(capture_initial(3));
    mailbox.activate_generation(capture_initial(4));
    mailbox.publish(capture_initial(3));

    auto const* active = mailbox.adopt(4);
    ASSERT_NE(active, nullptr);
    EXPECT_EQ(active->generation(), 4u);
    EXPECT_EQ(mailbox.reclaim_returned(), 3u);
}

} // namespace
