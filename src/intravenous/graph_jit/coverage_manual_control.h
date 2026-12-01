#pragma once

#include <intravenous/graph/configured_graph.hpp>

namespace iv::graph_jit::detail {

struct CoverageManualSource {
    NodeBundleHandle bundle;
    std::shared_ptr<Sample const> value;
};

std::vector<CoverageManualSource> expand_coverage_manual_controls(ConfiguredGraph& graph);

} // namespace iv::graph_jit::detail
