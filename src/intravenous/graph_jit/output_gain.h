#pragma once

#include <intravenous/graph/configured_graph.hpp>
#include <intravenous/basic_nodes/output_gain.h>
#include <intravenous/packages/node_definition_types.h>

#include <map>

namespace iv::graph_jit::detail {
struct OutputGainConfiguration {
    Sample gain = 1.0f;
};

void tock_output_gain(void const* data, ReflectedNodeTockCoverageContext const& context);

struct OutputGainStage {
    NodeBundleHandle bundle = 0;
    NodeBundlePortId source{};
    bool tick = false;
    std::shared_ptr<OutputGainConfiguration const> configuration{};
    std::optional<NodeBundlePortId> upstream{};
    std::string route_identity{};
};
struct SymbolicOutputGain {
    NodeBundlePortId live{};
    std::optional<NodeBundlePortId> historical{};
};
struct OutputGainExpansion {
    std::vector<OutputGainStage> stages{};
    std::map<NodeBundlePortId, NodeBundlePortId, NodeBundlePortIdLess> outputs{};
    // A recording's random-access reads use its retained bytes, not the live
    // Tick gain's current Sequential timeline.
    std::map<NodeBundlePortId, NodeBundlePortId, NodeBundlePortIdLess> background_outputs{};
    std::map<NodeBundlePortId, std::map<std::size_t, SymbolicOutputGain>, NodeBundlePortIdLess> symbolic_outputs{};

    // Keep an aggregate port's gain distinct from a gain on one tiled child.
    // Opening a tiled route only when necessary preserves channel positions
    // while making a selected child's gain visible to aggregate consumers.
    [[nodiscard]] SampleOutputChannelId routed_source(GraphBuilderNodeBundles const& bundles,
        SampleOutputChannelId source, bool random_access = false,
        std::optional<NodeBundlePortId> raw_ingress = std::nullopt,
        std::optional<std::size_t> occurrence = std::nullopt) const;
};

OutputGainExpansion expand_output_gains(ConfiguredGraph& graph, NodeDefinitionsSnapshot const& definitions,
    std::span<SampleOutputRoute const> observed_outputs = {});

} // namespace iv::graph_jit::detail
