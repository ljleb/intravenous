#pragma once

namespace iv {
struct ConfiguredGraph;
}

namespace iv::graph_jit::detail {
void classify_output_gain_consumers(ConfiguredGraph& graph);
} // namespace iv::graph_jit::detail
