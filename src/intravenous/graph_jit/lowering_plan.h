#pragma once

#include <intravenous/graph/reflected_node_operations.h>
#include <intravenous/graph_jit/lowering/event_port_plan.h>
#include <intravenous/graph_jit/lowering/sample_port_plan.h>
#include <intravenous/node/layout.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace iv::graph_jit::detail {

struct ContinuousActivityChannelStatePlan {
    std::size_t frontier = 0;
};

struct ContinuousInputActivityPlan {
    // A compiler-owned immutable representation is unchanged by definition and
    // therefore owns no remembered-value state or runtime scan.
    bool static_constant = false;
    // A transition-only suffix can expose an old value followed by the new
    // immutable value. Keep the primitive awake for that transition without
    // adding remembered-value storage to the steady plan.
    bool changed_during_transition = false;
    std::vector<ContinuousActivityChannelStatePlan> channels{};
};

struct PrimitiveActivityPlan {
    std::size_t ttl_samples = 0;
    std::vector<ContinuousInputActivityPlan> continuous_inputs{};
    // Compact realtime-output order, matching the reflected callback ABI.
    std::vector<std::size_t> continuous_output_channel_counts{};
    NodeLayout::RegionHandle region{};
    std::size_t storage_offset = 0;
    std::size_t storage_size = 0;
    std::size_t storage_alignment = 1;
};

// Equal ordinary realtime fanout channels share one persistent comparison
// value. The realtime root also shares the compact fact while the source
// representation and invocation window remain unchanged.
struct ContinuousActivityFrontierPlan {
    std::size_t representation = no_sample_representation;
    std::size_t representation_channel = 0;
    std::size_t frame_delay = 0;
    std::int32_t absolute_pace_exponent = 0;
    std::size_t read_latency = 0;
    ContinuousValueStorageGeometry geometry{};
    std::size_t owner_primitive = 0;
    std::size_t remembered_valid_relative_offset = 0;
    std::size_t remembered_value_relative_offset = 0;
    std::size_t remembered_valid_storage_offset = 0;
    std::size_t remembered_value_storage_offset = 0;
};

struct LiveTickCoverageHistoryPlan {
    std::size_t output_change = 0;
    std::size_t primitive = 0;
    std::int32_t pace = 0;
    std::size_t capacity = 0;
    NodeLayout::RegionHandle region{};
    std::size_t storage_offset = 0;
    std::vector<iv::details::TickCoverageTerm> terms{};
    NodeLayout::RegionHandle evaluation_region{};
    std::size_t evaluation_offset = 0;
};

struct PrimitiveExecutionStep {
    NodeBundleHandle bundle = 0;
    std::size_t configuration_index = 0;
    std::size_t storage_index = 0;
    std::size_t region = 0;
    // Maximum block size accepted by this primitive. The realtime root uses
    // this as the single invocation-slicing boundary for both tick and skip.
    std::size_t maximum_block_size = 0;
    // Explicit sample storage operations surrounding this producer. A carry
    // whose endpoints share one cyclic region belongs to ExecutionRegionPlan
    // instead. These are storage-plan indices, not OutputPort behavior or
    // runtime objects.
    std::vector<std::size_t> sample_carry_restores_before{};
    std::vector<std::size_t> sample_materializations_before{};
    std::vector<std::size_t> sample_compositions_before{};
    // Transition-root materializations that must observe this step's
    // sample_compositions_before and run before its callback reads them.
    std::vector<std::size_t> sample_transition_materializations_before{};
    std::vector<std::size_t> sample_feedback_writes_after{};
    std::vector<std::size_t> sample_materializations_after{};
    std::vector<std::size_t> sample_compositions_after{};
    // Transition-root mirrors that must observe feedback/composition writes
    // completed by this step. Ordinary materializations stay earlier so
    // authored consumers retain their established ordering.
    std::vector<std::size_t> sample_transition_materializations_after{};
    std::vector<std::size_t> sample_carry_commits_after{};

    std::vector<EventOperationRef> event_operations_before{};
    std::vector<EventOperationRef> event_operations_after{};

    [[nodiscard]] bool has_port_operations() const noexcept
    {
        return !sample_carry_restores_before.empty()
            || !sample_materializations_before.empty()
            || !sample_compositions_before.empty()
            || !sample_transition_materializations_before.empty()
            || !sample_feedback_writes_after.empty()
            || !sample_materializations_after.empty()
            || !sample_compositions_after.empty()
            || !sample_transition_materializations_after.empty()
            || !sample_carry_commits_after.empty()
            || !event_operations_before.empty()
            || !event_operations_after.empty();
    }
};

struct ExecutionRegionPlan {
    std::vector<std::size_t> primitive_steps{};
    // A compact sample carry crosses complete root calls. When both of its
    // execution positions belong to this cyclic region, restore and commit
    // surround the complete sliced invocation rather than every slice.
    std::vector<std::size_t> sample_carry_restores_before{};
    std::vector<std::size_t> sample_carry_commits_after{};
    std::vector<EventOperationRef> event_operations_before{};
    std::vector<EventOperationRef> event_operations_after{};
    bool cyclic = false;
    std::size_t maximum_block_size = 0;
    std::size_t scc_feedback_latency = 0;
};

struct ExecutionReadyGroupPlan {
    // A multi-step entry is one compatible antichain discovered from one
    // scheduler ready-frontier snapshot. Planning keeps a multi-step entry
    // only when the realtime root can run it as one native batch; otherwise its
    // members return to the scalar schedule. Cyclic SCC execution is
    // represented by cyclic_regions. Its primitive_steps are phase-major:
    // one contiguous lane set per corresponding cyclic-region step.
    std::vector<std::size_t> primitive_steps{};
    std::vector<std::size_t> cyclic_regions{};
    bool run_ahead = false;
    // Finalized after the root installs its native region specializations.
    bool run_independent_regions = false;
};

struct ExecutionPlan {
    // Ordered root execution sequence. For disconnected zero-port primitives this
    // is configured-bundle order; connection-aware scheduling will later replace
    // that provisional order without changing the realtime-root boundary.
    std::vector<PrimitiveExecutionStep> primitive_steps{};
    // Region membership and region-scoped operations are identical in steady
    // and cutover plans, including when cutover splits a ready group.
    std::shared_ptr<std::vector<ExecutionRegionPlan> const> region_storage{};
    std::vector<ExecutionReadyGroupPlan> ready_groups{};

    /// View the accepted execution regions in schedule order.
    [[nodiscard]] std::span<ExecutionRegionPlan const> regions() const noexcept
    {
        if (!region_storage) return {};
        return *region_storage;
    }
};


struct RootStackBufferPlan {
    struct CrossingRepresentation {
        PortKind kind = PortKind::sample;
        std::size_t representation = 0;
        std::size_t scratch_offset = 0;
        std::size_t transfer_offset = 0;
        std::size_t size_bytes = 0;
        std::size_t alignment = 1;
    };

    std::size_t size_bytes = 0;
    std::size_t alignment = 1;
    std::size_t sample_offset = 0;
    std::size_t event_offset = 0;
    // Only transient representations still needed after the early groups.
    // Their lifetimes can include compiler-generated conversion and carry
    // operations, so this is derived after port storage planning.
    std::vector<CrossingRepresentation> early_to_foreground{};
    std::size_t transfer_size_bytes = 0;
    std::size_t transfer_alignment = 1;
};

} // namespace iv::graph_jit::detail
