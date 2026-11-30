#pragma once

#include <intravenous/graph/configured_graph.hpp>

namespace iv::graph_jit::detail {

// Compiler-private graph expansion. Authored bundles keep their handles and
// identities. One independently scheduled producer resolves each Sequential
// public input before its internal routing, conversion, and fan-out.
// Region and Coverage interfaces remain structural aliases.
ConfiguredGraph resolve_module_inputs(ConfiguredGraph graph);

} // namespace iv::graph_jit::detail
