#pragma once

#include <intravenous/graph/configured_graph.hpp>
#include <intravenous/graph_jit/port_realization.h>

namespace iv::graph_jit::detail {

class StructuralSampleRoutes;

struct WireConversionStage {
    NodeBundleHandle bundle;
    iv::details::NodeCompilerOperations operations;
    std::shared_ptr<void const> storage;
    NodeCodeKey code_key;
    std::size_t connection_index;
    std::size_t source_group;
    std::size_t incoming_connection_index;
};

struct ResolvedExpandedGraphPorts {
    ResolvedPortRealization ports;
    std::vector<WireConversionStage> wire_conversions;
};

// Resolve authored types, insert any typed conversions, and finish realizing
// the final port contracts. Preserve original cable indices and detach.
std::expected<ResolvedExpandedGraphPorts, std::string>
resolve_and_expand_wire_conversions(ConfiguredGraph& graph,
    std::size_t kernel_block_size, StructuralSampleRoutes* routes = nullptr);

} // namespace iv::graph_jit::detail
