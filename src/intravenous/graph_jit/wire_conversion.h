#pragma once

#include <intravenous/graph/configured_graph.hpp>
#include <intravenous/graph_jit/port_realization.h>
#include <intravenous/node/lifecycle.h>

namespace iv::graph_jit::detail {

template<class Source, class Target>
struct WireConversionNode {
    static constexpr auto replay_mode = TickReplayMode::enabled;

    static constexpr auto inputs() { return std::array{input<Source>("in")}; }
    static constexpr auto outputs() { return std::array{output<Target>("out")}; }

    void constrain_ports(ConstrainPortsContext<WireConversionNode>& ctx) const
    {
        ctx.template input<"in">().pace() = ctx.template output<"out">().pace();
    }

    void propagate_forward_coverage(PropagateForwardCoverageContext<WireConversionNode>& ctx) const
    {
        ctx.template output<"out">().publish(ctx.template input<"in">().coverage());
    }

    void tick(TickSampleContext<WireConversionNode> const& ctx) const
    {
        ctx.template output<"out">().push(ContinuousValueType<Target>::convert_wire_value(
            std::type_identity<Source>{}, ctx.template input<"in">().get()));
    }
};

struct WireConversionStage {
    NodeBundleHandle bundle;
    iv::details::NodeCompilerOperations operations;
    std::shared_ptr<void const> storage;
    NodeCodeKey code_key;
    std::size_t connection_index;
    std::size_t source_group;
    std::size_t incoming_connection_index;
};

// Keep every original connection in place. Each source layout is routed to
// mono in its original value type, then converted before the contributions
// are combined at the destination. Detach remains on the source side.
inline auto expand_wire_conversions(ConfiguredGraph& graph,
    ResolvedGraphPorts const& resolved)
    -> std::vector<WireConversionStage>
{
    std::vector<WireConversionStage> stages;
    if (resolved.wire_conversions.empty()) return stages;

    auto const configured = graph.connections.configured_sample_connections();
    std::vector<ConfiguredSampleConnection> connections(configured.begin(), configured.end());
    for (auto const& conversion : resolved.wire_conversions) {
        auto const& wire = configured[conversion.connection_index];
        auto const width = channel_count(wire.source_type);
        auto const groups = wire.source_channels.size() / width;
        auto const found = visit_continuous_wire_conversion(conversion.source, conversion.target,
            [&]<class Source, class Target> {
                using Node = WireConversionNode<Source, Target>;
                static auto const prototype = GraphBuilderNodeBundles::make_concrete_node<Node>();
                std::vector<ConfiguredSampleConnectionSource> converted;
                converted.reserve(groups);
                for (std::size_t group = 0; group < groups; ++group) {
                    auto const first = wire.source_channels.begin() + group * width;
                    auto const source = first->channel;
                    auto stage = prototype;
                    // Keep the original graph's pace when the converter runs on
                    // a slower lattice than its endpoints.
                    stage.port_constraints.absolute_pace_anchors.push_back({
                        .port = {PortConstraintDirection::output, PortKind::sample, 0},
                        .value = resolved.ports.output(source.bundle, source.port).absolute_pace,
                    });
                    auto const bundle = graph.node_bundles.append_concrete(std::move(stage));
                    auto const incoming_index = connections.size();
                    connections.push_back({
                        .source_type = wire.source_type,
                        .source_channels = {first, first + width},
                        .target_type = ChannelTypeId::mono,
                        .target_channels = {{bundle, 0, 0}},
                    });
                    converted.push_back({.channel = {bundle, 0, 0}});
                    stages.push_back({bundle, iv::details::node_compiler_operations<Node>(),
                        prototype.node_storage, prototype.code_key, conversion.connection_index, group, incoming_index});
                }
                auto& target = connections[conversion.connection_index];
                target.source_type = ChannelTypeId::mono;
                target.source_channels = std::move(converted);
                return true;
            });
        IV_ASSERT(found, "resolved continuous wire conversion is absent from the registry");
    }
    graph.connections = GraphBuilderConnections::from_configured_connections(connections,
        graph.connections.configured_event_connections());
    return stages;
}

} // namespace iv::graph_jit::detail
