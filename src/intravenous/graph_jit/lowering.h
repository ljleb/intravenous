#pragma once

#include <intravenous/graph/reflected_node_operations.h>
#include <intravenous/graph/configured_graph.hpp>
#include <intravenous/node/layout.h>
#include <intravenous/node/tick_replay_mode.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace iv {
struct PackageRevision;
}

namespace iv::graph_jit {

struct PackageCode;

struct NodeImplementation {
    std::size_t node_bundle = 0;
    std::optional<NodeBundlePortId> resolved_module_input{};
    std::optional<std::size_t> observation_slot{};
    bool native_intrinsic = false;
    ContinuousInputConfig const* module_input_config = nullptr;
    RegisteredNodeTypeIdentity identity{};
    NodeCodeKey code_key{};
    std::shared_ptr<PackageRevision const> revision{};
    std::uint64_t provider_version = 0;
    NodeConfigurationIdentity configuration_identity{};
    PackageCode const* package = nullptr;

    std::size_t state_size = 0;
    std::size_t state_alignment = 1;
    std::size_t background_state_size = 0;
    std::size_t background_state_alignment = 1;
    TickReplayMode replay_mode = TickReplayMode::disabled;
    bool pointwise_tick = false;
    bool block_input_access = false;

    // Host declaration data is part of lowering because the canonical
    // realtime NodeLayout must be finalized before final LLVM is emitted. That
    // lets generated code embed State/raw-region offsets as constants. The
    // separately retained TockState metadata creates background sidecars.
    void const* node_data = nullptr;
    NodeStateStructures const* state_structures = nullptr;
    std::size_t (*declare_node)(
        void const*,
        NodeStateStructures const*,
        NodeLayoutBuilder&,
        ReflectedNodePortRealization const&) = nullptr;

    // Node-code symbols of the runtime/compiler callbacks the project module
    // may import. Empty means the node has no such callback.
    std::string tick_block{};
    std::string tick_block_batch{};
    std::string skip_block{};
    std::string skip_block_batch{};
    std::string tock_coverage{};
    std::string tock_coverage_batch{};
    std::string propagate_forward_coverage{};
    std::string propagate_forward_coverage_batch{};
    std::string propagate_reverse_coverage{};
    std::string propagate_reverse_coverage_batch{};
    std::string initialize_sequential_input{};
    std::string combine_sequential_input_values{};

    // Native node-code callbacks that the realtime root calls by address. The
    // symbol fields above are the import names of the generated background
    // roots. A name and its address identify the same callback in the pinned
    // PackageRevision.
    details::NodeCompilerOperations native_operations{};

    bool (*host_initialize_sequential_input)(
        std::size_t,
        ContinuousValueTypeId,
        iv::details::SequentialInputInitialization,
        std::byte*,
        std::size_t,
        std::size_t) = nullptr;
};

} // namespace iv::graph_jit
