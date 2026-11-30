#pragma once

#include <intravenous/graph/configured_graph.hpp>
#include <intravenous/graph_jit/port_realization.h>

namespace iv::graph_jit::detail {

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
auto expand_wire_conversions(ConfiguredGraph& graph,
    ResolvedGraphPorts const& resolved)
    -> std::vector<WireConversionStage>;

} // namespace iv::graph_jit::detail
