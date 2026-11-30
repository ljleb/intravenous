#include <intravenous/execution/graph_executor.h>

#include <intravenous/node/layout.h>
#include <intravenous/graph_jit/background_storage_plan.h>
#include <intravenous/graph_jit/realtime_code_compatibility.h>
#include <intravenous/graph_jit/realtime_root.h>
#include <intravenous/graph_jit/sequential_coverage.h>
#include <intravenous/observations/observation_window.h>
#include <intravenous/observations/event_observation_window.h>
#include <intravenous/observations/observation_resolution.h>
#include <intravenous/execution/background/background_evaluation_call_frame.h>
#include <intravenous/execution/playback_preparation_metrics.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstring>
#include <limits>
#include <span>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace iv {

namespace {

std::optional<std::string> unavailable_sample_cutover(
    graph_jit::RealtimePortStateTransitionPlan const& plan,
    CompiledGraph const& previous, CompiledGraph const& current)
{
    using namespace graph_jit;
    auto const unavailable = [](RealtimePortStateTransition const& state) {
        return state.inherited_state_realization
            == InheritedRealtimePortStateRealization::predecessor_state_unavailable;
    };
    auto const missing = std::ranges::find_if(plan.sample_states, unavailable);
    if (missing == plan.sample_states.end()) return std::nullopt;

    auto const access_name = [](SampleRealtimePortStateAccess access) {
        switch (access) {
        case SampleRealtimePortStateAccess::immutable_constant: return "immutable_constant";
        case SampleRealtimePortStateAccess::direct: return "direct";
        case SampleRealtimePortStateAccess::materialized: return "materialized";
        case SampleRealtimePortStateAccess::composed: return "composed";
        case SampleRealtimePortStateAccess::callback_only: return "callback_only";
        }
        return "unknown";
    };
    bool const from_transition = current.cutover && previous.cutover
        && current.cutover->predecessor_phase == CompiledGraphRealtimePhase::transition;
    auto const& previous_realizations = from_transition
        ? previous.cutover->transition_realizations : previous.realtime_port_state_realizations;

    std::ostringstream message;
    message << "sample state is unavailable from the active predecessor"
        << " (generation " << previous.project_generation
        << " to " << current.project_generation
        << ", predecessor phase " << (from_transition ? "transition" : "steady") << ')';
    auto const count = std::ranges::count_if(plan.sample_states, unavailable);
    if (count > 1) message << ". " << count << " sample channels could not be transferred";
    message << "\n  Inherited sample window [" << missing->inherited_begin
        << ", " << missing->inherited_end << "), successor window ["
        << missing->target_begin << ", " << missing->target_end << ')';
    auto describe = [&](char const* label, CompiledGraph const& graph,
                         RealtimePortStateRealizations const& realizations,
                         std::size_t requirement_index, std::size_t realization_index) {
        auto const& requirements = graph.realtime_port_state_requirements.states;
        if (requirement_index >= requirements.size()) return;
        auto const& port = requirements[requirement_index];
        message << "\n  " << label << ' '
            << (port.direction == PortDirection::input ? "input" : "output");
        if (auto const& id = port.stable_identity) {
            message << " '" << id->port_name << '\'';
            if (!id->node.project_instance.empty()) {
                message << " on " << id->node.project_leaf_type << " instance " << id->node.project_instance;
            } else {
                message << " on " << id->node.symbolic_node << " member " << id->node.direct_member
                    << " in " << id->node.graph;
            }
        }
        message << " (bundle " << port.configured_port.node_bundle_handle
            << ", port " << port.configured_port.port_index;
        if (port.channel) message << ", channel " << *port.channel;
        message << ") has history " << port.extent_samples << " and in-flight " << port.in_flight_samples;
        if (realization_index >= realizations.sample_states.size()) return;
        auto const& view = realizations.sample_states[realization_index];
        message << ", access " << access_name(view.retained_access)
            << ", read offset " << view.authored_storage.timeline_offset_frames
            << ", retained sources " << view.retained_sources.size()
            << ", composition sources " << view.composition_sources.size();
    };
    describe("Predecessor", previous, previous_realizations,
        missing->previous_requirement_index, missing->previous_realization_index);
    describe("Successor", current, current.realtime_port_state_realizations,
        missing->current_requirement_index, missing->current_realization_index);
    return std::move(message).str();
}

ProducerCapacityPolicy producer_capacity_policy(
    std::size_t maximum_blocks_per_callback,
    RealtimeProducerCapacityConfig const& config)
{
    if (maximum_blocks_per_callback == 0) return {};
    if (maximum_blocks_per_callback
            > std::numeric_limits<std::size_t>::max()
                / config.high_watermark_callbacks) {
        throw std::length_error(
            "Realtime producer capacity watermarks are too large");
    }
    return {
        .maximum_burst = maximum_blocks_per_callback,
        .low_watermark = maximum_blocks_per_callback
            * config.low_watermark_callbacks,
        .high_watermark = maximum_blocks_per_callback
            * config.high_watermark_callbacks,
    };
}

bool write_manual_control_target(
    CompiledGraph const& graph,
    NodeStorage& node_storage,
    ManualControlId const& id,
    Sample value)
{
    auto storage = node_storage.buffer();
    auto const bits = std::bit_cast<std::uint32_t>(value.value);
    bool updated = false;
    for (auto const& binding : graph.manual_controls) {
        if (binding.configured.id != id) continue;
        if (binding.configured.requires_preparation) continue;
        auto const offset = binding.state_storage_offset
            + offsetof(ManualControlRuntimeState, target_bits);
        if (offset > storage.size()
            || sizeof(std::uint32_t) > storage.size() - offset
            || reinterpret_cast<std::uintptr_t>(storage.data() + offset)
                % alignof(std::uint32_t) != 0) {
            throw std::logic_error(
                "GraphExecutor manual-control state lies outside NodeStorage");
        }
        auto& target = *reinterpret_cast<std::uint32_t*>(
            storage.data() + offset);
        std::atomic_ref<std::uint32_t>(target).store(
            bits, std::memory_order_relaxed);
        updated = true;
    }
    return updated;
}

bool requires_prepared_playback(CompiledGraph const& graph) noexcept
{
    auto const& plan = graph.background_evaluation_plan;
    return plan.requires_live_tick_coverage || !plan.tick_sequential_inputs.empty()
        || !plan.tick_runtime.random_access_sample_inputs.empty()
        || !plan.tick_runtime.random_access_event_inputs.empty();
}

bool uses_playback_windows(graph_jit::BackgroundEvaluationPlan const& plan) noexcept
{
    return !plan.tick_sequential_inputs.empty()
        || std::ranges::any_of(plan.tick_runtime.sample_captures, [&](auto const& capture) {
            return plan.ports[capture.port].continuous_geometry.value_type == continuous_value_type_id_v<Sample>;
        });
}

bool prepare_before_activation(CompiledGraph const& graph) noexcept
{
    return requires_prepared_playback(graph)
        || (graph.reset_state && graph.background_operations.valid());
}

bool reset_playback_reads_recordings(
    CompiledGraph const& graph, std::span<BackgroundProducedInputRoute const> old_outputs,
    PersistedDataStore& data)
{
    if (old_outputs.empty()) return false;
    auto const& plan = graph.background_evaluation_plan;
    auto const& tick = plan.tick_runtime;
    std::vector<graph_jit::BackgroundPortIndex> roots;
    auto append = [&](auto const& bindings) {
        for (auto const& binding : bindings) {
            if (std::ranges::any_of(binding.reads, [&](auto const& read) {
                    return plan.storage.ports[read.storage].storage != graph_jit::PortStorageKind::current_tick;
                })) roots.push_back(binding.port);
        }
    };
    append(tick.sequential_sample_inputs);
    append(tick.sequential_event_inputs);
    append(tick.random_access_sample_inputs);
    append(tick.random_access_event_inputs);
    for (auto const& capture : tick.sample_captures) {
        if (plan.ports[capture.port].continuous_geometry.value_type == continuous_value_type_id_v<Sample>)
            roots.push_back(capture.port);
    }
    if (roots.empty()) return false;

    auto const dependencies = background_recording_dependencies(graph, roots, data);
    return std::ranges::any_of(old_outputs, [&](auto const& route) {
        return std::ranges::binary_search(dependencies, route.output);
    });
}

std::vector<PersistedOutputHandle> retired_persisted_outputs(
    CompiledGraph const& current,
    CompiledGraph const& previous,
    PersistedDataStore& data)
{
    std::vector<PersistedOutputHandle> result;
    auto const& current_plan = current.background_evaluation_plan;
    auto const& previous_plan = previous.background_evaluation_plan;
    for (graph_jit::PortStorageIndex previous_storage = 0;
         previous_storage < previous_plan.storage.ports.size();
         ++previous_storage) {
        auto const& prior = previous_plan.storage.ports[previous_storage];
        if (!uses_output_cache(previous_plan, prior, true)) {
            continue;
        }
        auto const identity = persisted_output_id(
            previous_plan, previous_storage, previous.project_generation);
        auto const survives = [&] {
            for (graph_jit::PortStorageIndex current_storage = 0;
                 current_storage < current_plan.storage.ports.size();
                 ++current_storage) {
                auto const& candidate =
                    current_plan.storage.ports[current_storage];
                if (!uses_output_cache(current_plan, candidate, true)
                    || !graph_jit::persisted_storage_is_compatible(
                        current_plan,
                        current_storage,
                        previous_plan,
                        previous_storage)) {
                    continue;
                }
                if (persisted_output_id(
                        current_plan,
                        current_storage,
                        current.project_generation)
                    == identity) {
                    return true;
                }
            }
            return false;
        }();
        if (survives) continue;
        auto const handle = data.resolve_output(identity);
        if (!std::ranges::contains(result, handle)) {
            result.push_back(handle);
        }
    }
    return result;
}

void append_reset_output_caches(CompiledGraph const& graph, PersistedDataStore& data,
    std::vector<PersistedOutputHandle>& outputs)
{
    auto const& plan = graph.background_evaluation_plan;
    for (graph_jit::PortStorageIndex index = 0; index < plan.storage.ports.size(); ++index) {
        auto const& storage = plan.storage.ports[index];
        if (!uses_output_cache(plan, storage, true) || !storage.output_port) continue;
        auto const& port = plan.ports[*storage.output_port];
        // A generation-local cache key cannot have any entries at startup.
        if (port.persisted_tick_output || !port.stable_identity) continue;
        auto const handle = data.resolve_output(persisted_output_id(plan, index, graph.project_generation));
        if (!std::ranges::contains(outputs, handle)) outputs.push_back(handle);
    }
}

void append_tick_materialization_demands(
    graph_jit::BackgroundEvaluationPlan const& plan,
    IndexCoverage const& playback,
    CoveragePropagationRequest& roots)
{
    auto demand_complete = [&](auto const& bindings) {
        for (auto const& binding : bindings) {
            if (plan.ports[binding.port].deferred_tick_lead) continue;
            auto existing = std::ranges::find(roots.input_demands, binding.port, &InputCoverageRequest::port);
            if (existing == roots.input_demands.end()) roots.input_demands.push_back({
                .port = binding.port, .required = graph_jit::full_index_coverage()});
            else existing->required = graph_jit::full_index_coverage();
        }
    };
    demand_complete(plan.tick_runtime.random_access_sample_inputs);
    demand_complete(plan.tick_runtime.random_access_event_inputs);
    if (playback.empty()) return;
    for (auto const port_index : plan.tick_sequential_inputs) {
        if (port_index >= plan.ports.size()) {
            throw std::invalid_argument(
                "Tick materialization demand references a missing input port");
        }
        // Playback delivers only each callback's current block. Earlier
        // positions are the consumer's node-owned Sequential history.
        auto required = playback;
        auto existing = std::ranges::find(
            roots.input_demands, port_index, &InputCoverageRequest::port);
        if (existing == roots.input_demands.end()) {
            roots.input_demands.push_back({
                .port = port_index,
                .required = std::move(required),
            });
        } else {
            existing->required.include(required);
        }
    }
}

} // namespace

GraphExecutor::RealtimeGeneration::RealtimeGeneration(
    CompiledGraph const& graph,
    ResourceContext const& resources,
    PersistedDataStore& data)
    : storage(graph.node_layout.create_storage(resources))
    , tick_invocation(
        graph.background_evaluation_plan,
        graph.project_generation,
        data,
        graph.specialization.block_size,
        graph.root_operations.combine_sequential_input,
        graph.root_operations.initialize_sequential_input)
{
    auto const& plan = graph.background_evaluation_plan;
    std::size_t largest_lead = 0;
    std::size_t deferred_ports = 0;
    for (auto const& binding : plan.tick_runtime.random_access_sample_inputs) {
        auto const lead = plan.ports[binding.port].deferred_tick_lead;
        if (lead == 0) continue;
        deferred_input_lead = std::min(deferred_input_lead, lead);
        largest_lead = std::max(largest_lead, lead);
        ++deferred_ports;
    }
    if (deferred_ports) {
        auto const max_capacity = std::bit_floor(std::numeric_limits<std::size_t>::max());
        auto const block = graph.specialization.block_size;
        if (largest_lead > max_capacity / 4 || block > max_capacity / 4
            || largest_lead + block * 2 > max_capacity / 4 / deferred_ports) {
            throw std::length_error("deferred Tick input reserve is too large");
        }
        auto const samples = largest_lead + block * 2;
        auto const requests = std::bit_ceil(samples * deferred_ports);
        // A split callback can publish once per root only if each root has
        // a requesting port. Request and position limits remain shared.
        auto const callbacks = std::bit_ceil(samples * std::min(deferred_ports, std::size_t{2}));
        deferred_inputs = std::make_unique<DeferredTickInputRequests>(graph.project_generation,
            DeferredTickInputRequests::Capacity{.callbacks = callbacks,
                .requests = requests, .runs = requests * 4, .positions = requests * 4,
                .ports = plan.ports.size()});
    }
    auto const requirements = tick_invocation.producer_requirements();
    for (auto& batch : early_recordings) batch = TickRecordingBatch{requirements.size()};
    producer_reserves.reserve(requirements.size());
    for (std::size_t index = 0; index < requirements.size(); ++index) {
        producer_reserves.push_back(std::make_unique<ProducerReserve>(
            realtime_produced_block_storage_size));
    }
}

bool GraphExecutor::RealtimeGeneration::begin_deferred_input_callback(
    RealtimePersistedState const& inputs, GlobalIndexRange range, bool separate_foreground,
    std::optional<GlobalIndex> next_preparation_boundary) noexcept
{
    auto* const requests = deferred_inputs.get();
    if (!requests) return true;
    return requests->adopt(inputs.deferred_input_ticket(), inputs.inherited_deferred_materialization() != nullptr)
        && requests->ready_until(range.end())
        && requests->begin_callback(range, separate_foreground ? 2 : 1, next_preparation_boundary);
}

void GraphExecutor::RealtimeGeneration::provision_producers(
    AsyncCapacityManager& capacity_manager,
    RealtimeProducerCapacityConfig const& capacity_policy)
{
    auto const requirements = tick_invocation.producer_requirements();
    capacity_registrations.reserve(requirements.size());
    for (std::size_t index = 0; index < requirements.size(); ++index) {
        capacity_registrations.push_back(capacity_manager.register_producer(
            *producer_reserves[index],
            producer_capacity_policy(
                requirements[index].maximum_blocks_per_callback, capacity_policy)));
    }
}

GraphExecutor::BackgroundGeneration::BackgroundGeneration(
    CompiledGraph const& graph,
    ResourceContext const& resources,
    RealtimeGeneration& realtime,
    AsyncWorkSignal& work_signal)
    : tock_states(graph.tock_state_layout.create_storage(resources))
    , coverage(graph.background_evaluation_plan.accumulators.output_change_count)
    , propagation(
        graph.background_evaluation_plan,
        graph.specialization.sample_rate)
{
    auto const requirements =
        realtime.tick_invocation.producer_requirements();
    pending_inputs.reserve(requirements.size());
    input_routes.reserve(requirements.size());
    input_selections.resize(requirements.size());
    for (std::size_t index = 0; index < requirements.size(); ++index) {
        auto pending = std::make_unique<PendingQueue>(
            *realtime.producer_reserves[index], work_signal);
        auto const& requirement = requirements[index];
        auto const& port = graph.background_evaluation_plan.ports[requirement.port];
        SampleRecordingBinding recording;
        if (!port.recording_directory.empty() && resources.sample_recording.bind_fn) {
            recording = resources.sample_recording.bind_fn(resources.sample_recording.owner,
                port.recording_directory, requirement.output.token(), graph.specialization.sample_rate,
                channel_count(port.sample_layout.channel_type));
        }
        input_routes.push_back({
            .output = requirement.output,
            .port = requirement.port,
            .kind = requirement.kind,
            .recording = recording,
        });
        pending_inputs.push_back(std::move(pending));
    }
}

void GraphExecutor::BackgroundGeneration::close_inputs() noexcept
{
    for (auto& input : pending_inputs) input->close();
}

void GraphExecutor::BackgroundGeneration::select_inputs()
{
    if (input_selection_active) return;
    for (std::size_t index = 0; index < pending_inputs.size(); ++index) {
        input_selections[index] = pending_inputs[index]->pin();
    }
    input_selection_active = true;
}

void GraphExecutor::BackgroundGeneration::discard_empty_selection() noexcept
{
    if (!input_selection_active || has_selected_inputs()) return;
    input_selection_active = false;
}

bool GraphExecutor::BackgroundGeneration::has_selected_inputs() const noexcept
{
    return std::ranges::any_of(
        input_selections,
        [](PinnedBlockPrefix const& prefix) { return !prefix.empty(); });
}

bool GraphExecutor::BackgroundGeneration::inputs_closed_and_drained()
    const noexcept
{
    return std::ranges::all_of(
        pending_inputs,
        [](auto const& input) { return input->is_closed_and_drained(); });
}

bool GraphExecutor::BackgroundGeneration::release_closed_input_sentinels(
    ReleasedBlockQueue& released) noexcept
{
    return std::ranges::all_of(
        pending_inputs,
        [&](auto const& input) {
            return input->release_closed_sentinel(released);
        });
}

GraphExecutor::ExecutionGeneration::ExecutionGeneration(
    std::shared_ptr<CompiledGraph const> compiled_graph,
    ResourceContext const& resources,
    PersistedDataStore& data,
    std::atomic<bool>& production_reservation_failed,
    AsyncWorkSignal& background_work_signal)
    : graph(std::move(compiled_graph))
    , realtime(*graph, resources, data)
    , background(*graph, resources, realtime, background_work_signal)
{
    static_assert(std::atomic<ExecutionGeneration*>::is_always_lock_free);
    static_assert(
        std::atomic<CompiledGraphRealtimePhase>::is_always_lock_free);
    for (auto const& binding : graph->manual_controls) {
        if (!binding.configured.dynamic
            || std::ranges::any_of(manual_control_targets,
                [&](auto const& target) {
                    return target.first == binding.configured.id;
                })) {
            continue;
        }
        // The successor's desired value is authoritative, including undo
        // while a released knob stays dynamic. Later live target updates
        // replace this seed before or after activation in the usual way.
        manual_control_targets.emplace_back(
            binding.configured.id, binding.configured.settled_value);
    }
    if (graph->cutover) {
        auto const& expiry =
            graph->cutover->state_transition.sample_expiry_cursors;
        transition_cursor_progress.reserve(expiry.size());
        for (auto const& cursor : expiry) {
            if (cursor.value_count == 0
                || cursor.node_storage_offset
                    > realtime.storage.buffer().size()
                || sizeof(std::uint64_t)
                    > realtime.storage.buffer().size()
                        - cursor.node_storage_offset) {
                throw std::invalid_argument(
                    "GraphExecutor cutover has an invalid Sequential expiry cursor");
            }
            transition_cursor_progress.push_back({.expiry = cursor});
        }
    }
    for (std::size_t producer = 0;
         producer < realtime.producer_reserves.size(); ++producer) {
        realtime.tick_invocation.bind_producer_endpoint(
            producer,
            *realtime.producer_reserves[producer],
            *background.pending_inputs[producer],
            production_reservation_failed);
    }
}

// A first generation whose cutover starts from the empty graph writes its fresh
// values once its storage is initialized, before it is published to the audio
// thread, and starts in its transition phase when it has a transition root.
void GraphExecutor::ExecutionGeneration::initialize_first_generation()
{
    realtime.storage.initialize();
    if (graph->cutover) {
        if (!graph->cutover->from_empty_graph) {
            throw std::logic_error(
                "GraphExecutor first generation carries a predecessor cutover");
        }
        if ((!graph->cutover->state_transition.sample_expiry_cursors.empty()
                || graph->cutover->state_transition.event_expiry_samples != 0)
            && !graph->root_operations.transition_tick_block) {
            throw std::runtime_error(
                "GraphExecutor transition cutover has no transition root");
        }
        auto prepared = graph_jit::prepare_realtime_port_state_transfers(
            graph->cutover->state_transition, {}, realtime.storage.buffer());
        if (!prepared) {
            throw std::runtime_error(
                "GraphExecutor could not prepare the first generation's fresh values: "
                + std::move(prepared.error()));
        }
        graph_jit::execute_realtime_port_state_transfers(
            *prepared, {}, realtime.storage.buffer(), GlobalIndex{});
        auto const storage = realtime.storage.buffer();
        for (auto& progress : transition_cursor_progress) {
            std::memcpy(
                &progress.activation_index,
                storage.data() + progress.expiry.node_storage_offset,
                sizeof(progress.activation_index));
        }
        realtime_phase.store(
            transition_cursor_progress.empty()
                    && graph->cutover->state_transition.event_expiry_samples == 0
                ? CompiledGraphRealtimePhase::steady
                : CompiledGraphRealtimePhase::transition,
            std::memory_order_release);
    }
    realtime_initialized = true;
    fresh_for_preroll = true;
}

void GraphExecutor::ExecutionGeneration::initialize_first_background_generation()
{
    if (background_initialized || background_coverage_migration) {
        throw std::logic_error(
            "GraphExecutor first background generation is already initialized or has migration state");
    }
    background.tock_states.initialize();
    auto const& nodes = graph->background_evaluation_plan.nodes;
    auto& roots = background.reconciliation_roots.locally_changed_nodes;
    // Window observations also depend on the first generation's coverage.
    // Playback preparation controls when Tick can activate.
    for (graph_jit::BackgroundNodeIndex node = 0; node < nodes.size(); ++node) {
        if (nodes[node].authored_forward_coverage || nodes[node].uses_tick_forward_coverage)
            roots.push_back(node);
    }
    background.reconciliation_required = prepare_before_activation(*graph) || !roots.empty();
    background_initialized = true;
}

void GraphExecutor::ExecutionGeneration::prepare_realtime_migration_from(
    ExecutionGeneration& previous, bool preserve_state)
{
    if (realtime_initialized || background_initialized
        || realtime_migration
        || realtime_port_state_transition) {
        throw std::logic_error(
            "GraphExecutor generation migration is already prepared");
    }
    if (graph->cutover
        && (!graph->cutover->state_transition.sample_expiry_cursors.empty()
            || graph->cutover->state_transition.event_expiry_samples != 0)
        && !graph->root_operations.transition_tick_block) {
        throw std::runtime_error(
            "GraphExecutor transition cutover has no transition root");
    }
    std::expected<graph_jit::RealtimePortStateTransitionPlan, std::string>
        transition = [&]()
        -> std::expected<graph_jit::RealtimePortStateTransitionPlan, std::string> {
        if (graph->cutover) {
            auto predecessor = graph->cutover->predecessor.lock();
            if (predecessor.get() != previous.graph.get()) {
                return std::unexpected(
                    "compiled cutover names a different active predecessor");
            }
            return graph->cutover->state_transition;
        }
        return graph_jit::plan_realtime_port_state_transition(
            previous.graph->realtime_port_state_requirements,
            previous.graph->realtime_port_state_realizations,
            graph->realtime_port_state_requirements,
            graph->realtime_port_state_realizations);
    }();
    if (!transition) {
        throw std::runtime_error(
            "GraphExecutor could not reconcile realtime port state: "
            + std::move(transition.error()));
    }
    if (auto unavailable = unavailable_sample_cutover(*transition, *previous.graph, *graph)) {
        throw std::runtime_error(
            "GraphExecutor could not prepare realtime port-state cutover: " + *unavailable);
    }
    if (preserve_state) {
        auto const loses_retained_state = [](graph_jit::RealtimePortStateTransition const& state) {
            using Realization = graph_jit::InheritedRealtimePortStateRealization;
            return state.has_predecessor && state.inherited_end != state.inherited_begin
                && (state.inherited_state_realization == Realization::fresh_state
                    || state.inherited_state_realization == Realization::predecessor_state_unavailable);
        };
        if (std::ranges::any_of(transition->sample_states, loses_retained_state)
            || std::ranges::any_of(transition->event_states, loses_retained_state)) {
            throw std::runtime_error("observation cutover cannot preserve the previous Sequential port state");
        }
    }
    auto const same_sample_rate =
        graph->specialization.sample_rate == previous.graph->specialization.sample_rate;
    std::vector<NodeBundlePortId> inherited_outputs;
    if (same_sample_rate) {
        std::vector<NodeBundlePortId> incomplete_outputs;
        auto const& requirements = graph->realtime_port_state_requirements.states;
        auto collect = [&](auto const& states) {
            for (auto const& state : states) {
                auto const& requirement = requirements[state.current_requirement_index];
                if (requirement.role != graph_jit::RealtimePortStateRole::tick_output_history) continue;
                auto const complete = state.has_predecessor
                    && state.inherited_begin == state.target_begin && state.inherited_end == 0;
                auto& outputs = complete ? inherited_outputs : incomplete_outputs;
                outputs.push_back(requirement.configured_port);
            }
        };
        collect(transition->sample_states);
        collect(transition->event_states);
        std::erase_if(inherited_outputs, [&](auto const& port) {
            return std::ranges::contains(incomplete_outputs, port);
        });
    }
    auto prepared_transition =
        graph_jit::prepare_realtime_port_state_transfers(
            std::move(*transition),
            previous.realtime.storage.buffer(),
            realtime.storage.buffer());
    if (!prepared_transition) {
        throw std::runtime_error(
            "GraphExecutor could not prepare realtime port-state cutover: "
            + std::move(prepared_transition.error()));
    }
    if (same_sample_rate) {
        realtime.tick_invocation.prepare_recording_transfer_from(
            previous.realtime.tick_invocation, graph->background_evaluation_plan, inherited_outputs);
    }
    realtime_port_state_transition.emplace(
        std::move(*prepared_transition));
    realtime_migration.emplace(
        realtime.storage.prepare_migration_from(previous.realtime.storage, preserve_state));
}

void GraphExecutor::ExecutionGeneration::prepare_background_migration_from(
    ExecutionGeneration& previous,
    PersistedDataStore& data)
{
    if (background_initialized || background_coverage_migration) {
        throw std::logic_error(
            "GraphExecutor background generation migration is already prepared");
    }
    background_coverage_migration.emplace(
        background.coverage.prepare_migration_from(
            previous.background.coverage,
            graph->background_evaluation_plan,
            previous.graph->background_evaluation_plan,
            graph->specialization.sample_rate
                != previous.graph->specialization.sample_rate));
    if (realtime.deferred_inputs && previous.realtime.deferred_inputs
        && !background_coverage_migration->deferred_input_successors.empty()) {
        deferred_input_successors = std::move(background_coverage_migration->deferred_input_successors);
        realtime.deferred_inputs->reserve_inherited_capacity(*previous.realtime.deferred_inputs);
        realtime.tick_invocation.prepare_deferred_input_transfer(deferred_input_successors);
    }
    background.retired_outputs = retired_persisted_outputs(
        *graph, *previous.graph, data);

}

void GraphExecutor::ExecutionGeneration::commit_realtime_migration(
    GlobalIndex sample_index) noexcept
{
    IV_ASSERT(
        !realtime_initialized && realtime_migration
            && realtime_port_state_transition,
        "GraphExecutor realtime generation migration is not prepared");
    realtime_migration->commit();
    graph_jit::execute_realtime_port_state_transfers(
        *realtime_port_state_transition,
        realtime_migration->previous->buffer(),
        realtime.storage.buffer(),
        sample_index);
    realtime_migration.reset();
    if (!transition_cursor_progress.empty()
        || (graph->cutover
            && graph->cutover->state_transition.event_expiry_samples != 0)) {
        auto const storage = realtime.storage.buffer();
        for (auto& progress : transition_cursor_progress) {
            std::memcpy(
                &progress.activation_index,
                storage.data() + progress.expiry.node_storage_offset,
                sizeof(progress.activation_index));
        }
        realtime_phase.store(
            CompiledGraphRealtimePhase::transition,
            std::memory_order_release);
    } else {
        realtime_phase.store(
            CompiledGraphRealtimePhase::steady,
            std::memory_order_release);
    }
    realtime_initialized = true;
    for (auto const& [id, value] : manual_control_targets) {
        (void)write_manual_control_target(*graph, realtime.storage, id, value);
    }
}

void GraphExecutor::ExecutionGeneration::update_realtime_phase(
    std::size_t event_samples_advanced) noexcept
{
    if (realtime_phase.load(std::memory_order_relaxed)
            != CompiledGraphRealtimePhase::transition
        || !graph->cutover) {
        return;
    }
    transition_event_progress = event_samples_advanced
            > std::numeric_limits<std::uint64_t>::max()
                - transition_event_progress
        ? std::numeric_limits<std::uint64_t>::max()
        : transition_event_progress + event_samples_advanced;
    auto const storage = realtime.storage.buffer();
    auto const samples_complete = std::ranges::all_of(
        transition_cursor_progress,
        [&](auto const& progress) {
            std::uint64_t current = 0;
            std::memcpy(
                &current,
                storage.data() + progress.expiry.node_storage_offset,
                sizeof(current));
            return current - progress.activation_index
                >= progress.expiry.value_count;
        });
    auto const events_complete = transition_event_progress
        >= graph->cutover->state_transition.event_expiry_samples;
    if (samples_complete && events_complete) {
        realtime_phase.store(
            CompiledGraphRealtimePhase::steady,
            std::memory_order_release);
    }
}

void GraphExecutor::ExecutionGeneration::initialize_background_for_playback_preview()
{
    if (!preparation_predecessor || graph->reset_state) {
        initialize_first_background_generation();
        return;
    }
    // A preview can be discarded while the predecessor still runs. Its Tock
    // callbacks get private state and its coverage begins with migrated metadata.
    background.tock_states.initialize();
    install_migrated_background_coverage();
}

void GraphExecutor::ExecutionGeneration::adopt_background_after_drain(
    ExecutionGeneration const& predecessor)
{
    if (background_initialized) {
        // Keep the preview state and results. Reconcile against the recording
        // roots to account for anything committed during the drain.
        background.reconciliation_required = true;
        return;
    }
    if (graph->reset_state) {
        initialize_first_background_generation();
        background.reconciliation_required |= !background.retired_outputs.empty();
        return;
    }
    background.tock_states.initialize(&predecessor.background.tock_states);
    install_migrated_background_coverage();
}

void GraphExecutor::ExecutionGeneration::install_migrated_background_coverage()
{
    if (!background_coverage_migration) {
        throw std::logic_error(
            "GraphExecutor background generation migration is not prepared");
    }
    background_coverage_migration->commit();
    background.reconciliation_roots =
        background_coverage_migration->take_reconciliation_roots();
    background_coverage_migration.reset();
    background.reconciliation_required = true;
    background_initialized = true;
}

GraphExecutor::ExecutionGeneration::RealtimeCode const&
GraphExecutor::ExecutionGeneration::latest_realtime_code() const noexcept
{
    return pending_realtime_code_owner ? *pending_realtime_code_owner : *active_realtime_code_owner;
}

void GraphExecutor::ExecutionGeneration::stage_realtime_code(std::unique_ptr<RealtimeCode> code)
{
    // The audio thread only retires owners. The next cold publication reclaims
    // them and discards any pending bindings that target the replaced code.
    retired_realtime_code_owner.reset();
    pending_realtime_code_owner = std::move(code);
    retired_observation_override.reset();
    pending_observation_override.reset();
}

void GraphExecutor::ExecutionGeneration::attach_successor(
    std::unique_ptr<ExecutionGeneration> successor)
{
    if (!successor || successor_owner
        || published_successor.load(std::memory_order_relaxed)) {
        throw std::logic_error(
            "GraphExecutor generation cannot attach this successor");
    }
    successor_owner = std::move(successor);
}

void GraphExecutor::ExecutionGeneration::publish_attached_successor()
{
    if (!successor_owner
        || published_successor.load(std::memory_order_relaxed)) {
        throw std::logic_error(
            "GraphExecutor generation has no unpublished successor");
    }
    published_successor.store(
        successor_owner.get(), std::memory_order_release);
}

GraphExecutor::ExecutionGeneration*
GraphExecutor::ExecutionGeneration::successor() const noexcept
{
    return published_successor.load(std::memory_order_acquire);
}

void GraphExecutor::ExecutionGeneration::prepare_initial_persisted_state(
    PersistedDataStore& data)
{
    initial_persisted_state = RealtimePersistedState::prepare_initial(
        graph->project_generation, data);
}

GraphExecutor::BackgroundExecutor::BackgroundExecutor(GraphExecutor& owner)
    : owner_(owner)
    , worker_([this](std::stop_token stop) { run(stop); })
{}

GraphExecutor::BackgroundExecutor::~BackgroundExecutor()
{
    stop();
}

void GraphExecutor::BackgroundExecutor::stop() noexcept
{
    {
        std::lock_guard lock{commands_mutex_};
        stopping_ = true;
    }
    worker_.request_stop();
    work_signal_.notify_control();
    if (worker_.joinable()) worker_.join();
}

AsyncWorkSignal& GraphExecutor::BackgroundExecutor::work_signal() noexcept
{
    return work_signal_;
}

void GraphExecutor::BackgroundExecutor::notify_generation_cutover() noexcept
{
    work_signal_.notify_work();
}

BackgroundExecutionFailures
GraphExecutor::BackgroundExecutor::failures() const noexcept
{
    return {
        .progress_failed =
            progress_failed_.load(std::memory_order_acquire),
    };
}

void GraphExecutor::BackgroundExecutor::install_initial_generation(
    std::unique_ptr<ExecutionGeneration> prepared)
{
    if (!prepared) {
        throw std::invalid_argument(
            "BackgroundExecutor cannot install an empty generation");
    }
    {
        std::lock_guard lock{commands_mutex_};
        if (stopping_ || generation_chain_ || first_command_) {
            throw std::logic_error(
                "BackgroundExecutor cannot install this first generation");
        }
        generation_chain_ = std::move(prepared);
    }
}

void GraphExecutor::BackgroundExecutor::activate_initial_generation(
    std::uint64_t generation) noexcept
{
    current_generation_.store(generation, std::memory_order_relaxed);
    has_generation_.store(true, std::memory_order_release);
    // Initialization belongs to the worker even when this graph has no
    // immediate producer input or reconciliation work. The generation owner
    // was installed during cold staging, so this publication takes no lock.
    work_signal_.notify_work();
}

void GraphExecutor::BackgroundExecutor::queue_initial_playback(ExecutionGeneration& target)
{
    auto* head = initial_playback_requests_.load(std::memory_order_relaxed);
    do { target.initial_playback_next = head; }
    while (!initial_playback_requests_.compare_exchange_weak(head, &target,
        std::memory_order_release, std::memory_order_relaxed));
    work_signal_.notify_work();
}

void GraphExecutor::BackgroundExecutor::enqueue(Command& command)
{
    {
        std::lock_guard lock{commands_mutex_};
        if (stopping_) {
            throw std::runtime_error("BackgroundExecutor is stopping");
        }
        if (last_command_) {
            last_command_->next = &command;
        } else {
            first_command_ = &command;
        }
        last_command_ = &command;
    }
    work_signal_.notify_control();
}

void GraphExecutor::BackgroundExecutor::prepare_background_migration(
    ExecutionGeneration& target,
    ExecutionGeneration& source)
{
    Command command{
        .kind = CommandKind::prepare_background_migration,
        .migration_target = &target,
        .migration_source = &source,
    };
    enqueue(command);

    std::unique_lock lock{command.mutex};
    command.completed.wait(lock, [&] { return command.done; });
    if (command.exception) std::rethrow_exception(command.exception);
}

void GraphExecutor::BackgroundExecutor::set_tick_materialization_demand(
    ExecutionGeneration& target,
    IndexCoverage demand)
{
    Command command{
        .kind = CommandKind::set_tick_materialization_demand,
        .demand_target = &target,
        .materialization_demand = std::move(demand),
    };
    enqueue(command);

    std::unique_lock lock{command.mutex};
    command.completed.wait(lock, [&] { return command.done; });
    if (command.exception) std::rethrow_exception(command.exception);
}

void GraphExecutor::BackgroundExecutor::retire_pending_generations(
    std::unique_ptr<ExecutionGeneration> suffix, bool initial)
{
    Command command{
        .kind = CommandKind::retire_pending_generations,
        .retiring = std::move(suffix),
        .retire_initial = initial,
    };
    enqueue(command);
    std::unique_lock lock{command.mutex};
    command.completed.wait(lock, [&] { return command.done; });
}

std::optional<std::uint64_t>
GraphExecutor::BackgroundExecutor::current_generation() const noexcept
{
    if (!has_generation_.load(std::memory_order_acquire)) {
        return std::nullopt;
    }
    return current_generation_.load(std::memory_order_acquire);
}

GraphExecutor::ExecutionGeneration&
GraphExecutor::BackgroundExecutor::generation()
{
    if (!generation_chain_) {
        throw std::logic_error("BackgroundExecutor has no generation");
    }
    return *generation_chain_;
}

GraphExecutor::ExecutionGeneration* GraphExecutor::find_accepted_generation(
    std::uint64_t project_generation) noexcept
{
    if (realtime_active_
        && realtime_active_->graph->project_generation == project_generation) {
        return realtime_active_;
    }
    for (auto* pending = pending_head_; pending;
         pending = pending->successor_owner.get()) {
        if (pending->graph->project_generation == project_generation) {
            return pending;
        }
    }
    return nullptr;
}

GraphExecutorReclaimedSnapshots
GraphExecutor::BackgroundExecutor::reclaim_snapshots()
{
    Command command{.kind = CommandKind::reclaim_snapshots};
    try {
        enqueue(command);
    } catch (...) {
        return {};
    }

    std::unique_lock lock{command.mutex};
    command.completed.wait(lock, [&] { return command.done; });
    return *command.reclaimed;
}

void GraphExecutor::BackgroundExecutor::run(std::stop_token stop) noexcept
{
    PlaybackPreparationMetrics::Attachment preparation_metrics{owner_.preparation_metrics_};
    // Revision zero means no domain work has been consumed. The worker may be
    // scheduled for the first time after realtime has already published, so
    // sampling the current revision here would incorrectly discard that work.
    std::uint64_t observed_work_revision = 0;
    auto observed_wake_revision = work_signal_.wake_revision();
    bool serve_visible_waveform = false;
    for (;;) {
        auto* requests = initial_playback_requests_.exchange(nullptr, std::memory_order_acquire);
        ExecutionGeneration* ordered = nullptr;
        while (requests) {
            auto* next = requests->initial_playback_next;
            requests->initial_playback_next = ordered;
            ordered = requests;
            requests = next;
        }
        while (ordered) {
            auto* next = ordered->initial_playback_next;
            ordered->initial_playback_next = nullptr;
            preparation_queue_.push_back(ordered);
            ordered = next;
        }

        Command* command = nullptr;
        std::shared_ptr<ObservationWindowQuery> query;
        std::uint64_t current_work_revision;
        bool caught_up;
        {
            std::lock_guard lock{commands_mutex_};
            if (stopping_ || stop.stop_requested()) {
                // Pending preparation can initialize a sidecar before its
                // realtime cutover. Tear it down on this worker too.
                std::vector<ExecutionGeneration*> retiring;
                auto add = [&](ExecutionGeneration* generation) {
                    if (generation && !std::ranges::contains(retiring, generation)) retiring.push_back(generation);
                };
                for (auto* generation = generation_chain_.get(); generation; generation = generation->successor()) add(generation);
                add(prepared_generation_);
                for (auto* generation : preparation_queue_) add(generation);
                for (auto* generation : retiring) {
                    generation->background.tock_states.release();
                    generation->background.tock_states.destroy_constructed_states();
                }
                return;
            }
            // Sample the work revision under the queue lock so a request
            // queued after activation cannot overtake its notification.
            current_work_revision = work_signal_.work_revision();
            caught_up = current_work_revision == observed_work_revision;
            if (first_command_) {
                command = first_command_;
                first_command_ = command->next;
                if (!first_command_) last_command_ = nullptr;
                command->next = nullptr;
            } else if (caught_up || (serve_visible_waveform && !prepared_generation_ && preparation_queue_.empty())) {
                while (!observation_windows_.empty()
                    && observation_windows_.front().query->canceled.load(std::memory_order_acquire))
                    observation_windows_.pop_front();
                if (!observation_windows_.empty()) {
                    auto ready = [observed_work_revision](QueuedObservationWindow const& pending) {
                        return pending.work_revision <= observed_work_revision
                            && !pending.query->canceled.load(std::memory_order_acquire);
                    };
                    auto next = std::ranges::find_if(observation_windows_, [&](auto const& pending) {
                        return ready(pending) && !pending.query->prefetch.load(std::memory_order_relaxed)
                            && (caught_up || pending.query->port.port_kind == PortKind::sample);
                    });
                    if (next == observation_windows_.end() && caught_up)
                        next = std::ranges::find_if(observation_windows_, ready);
                    if (next != observation_windows_.end()) {
                        query = std::move(next->query);
                        observation_windows_.erase(next);
                    }
                }
            }
        }

        if (!command) {
            if (!owner_.discard_provisional_prefix_on_worker())
                progress_failed_.store(true, std::memory_order_release);
            owner_.run_early_tick_prefix();
            serve_visible_waveform = false;
            if (query) {
                if (!query->canceled.load(std::memory_order_acquire)) process_window(*query, observed_work_revision);
                continue; // Recheck playback and cutover work after each bounded query.
            }
            if (caught_up) {
                auto const current_wake_revision = work_signal_.wake_revision();
                if (current_wake_revision != observed_wake_revision) {
                    observed_wake_revision = current_wake_revision;
                    continue;
                }
                work_signal_.wait(observed_wake_revision);
                continue;
            }
            observed_work_revision = current_work_revision;
            if (!generation_chain_) continue;

            auto progress = process_available_work_safely();
            // Playback notifications can keep arriving faster than a pass
            // finishes. Let one visible waveform use the committed snapshot
            // before another pass, after any prepared cutover has been
            // reconciled on this worker.
            serve_visible_waveform = progress && progress->status == BackgroundEvaluationStatus::committed;
            if (!progress || progress->status == BackgroundEvaluationStatus::terminal_preparation_error) {
                if (!progress_failed_.exchange(true, std::memory_order_acq_rel)) {
                    auto const& message = progress ? progress->preparation_error : progress.error();
                    std::fprintf(stderr, "background graph execution failed: %s\n", message.c_str());
                }
                // A pre-commit failure keeps its exact selected queue prefixes.
                // Wait for a later domain-work notification rather than spin.
            }
            continue;
        }

        if (command->kind == CommandKind::reclaim_snapshots) {
            auto reclaimed = [&] {
                try {
                    return owner_.reclaim_retired_snapshots_on_background();
                } catch (...) {
                    return GraphExecutorReclaimedSnapshots{};
                }
            }();
            std::lock_guard lock{command->mutex};
            command->reclaimed.emplace(reclaimed);
            command->done = true;
        } else if (command->kind
                   == CommandKind::prepare_background_migration) {
            auto failure = [&]() -> std::exception_ptr {
                try {
                    if (!command->migration_target
                        || !command->migration_source) {
                        throw std::invalid_argument(
                            "BackgroundExecutor migration command is incomplete");
                    }
                    command->migration_target->prepare_background_migration_from(
                        *command->migration_source,
                        owner_.persisted_data_);
                    return {};
                } catch (...) {
                    return std::current_exception();
                }
            }();
            std::lock_guard lock{command->mutex};
            command->exception = std::move(failure);
            command->done = true;
        } else if (command->kind == CommandKind::retire_pending_generations) {
            auto retired = command->retire_initial
                ? std::move(generation_chain_) : std::move(command->retiring);
            // The submission mutex excludes new requests until this command
            // completes. run() has already drained the intrusive requests.
            IV_ASSERT(prepared_generation_ == retired.get(), "failed generation is not the prepared head");
            prepared_generation_ = nullptr;
            preparation_queue_.clear();
            for (auto* generation = retired.get(); generation; generation = generation->successor_owner.get()) {
                IV_ASSERT(!generation->successor(), "retired pending generation had published a cutover");
                generation->background.tock_states.release();
                generation->background.tock_states.destroy_constructed_states();
            }
            retired.reset();
            work_signal_.notify_work();
            std::lock_guard lock{command->mutex};
            command->done = true;
            command->completed.notify_one();
            continue;
        } else if (command->kind
                   == CommandKind::set_tick_materialization_demand) {
            auto failure = [&]() -> std::exception_ptr {
                try {
                    // The control owner retains both active and accepted
                    // pending targets until this synchronous command completes.
                    auto* selected = command->demand_target;
                    if (!selected) {
                        throw std::logic_error(
                            "Tick materialization demand targets a retired generation");
                    }
                    auto& background = selected->background;
                    background.tick_materialization_demand =
                        std::move(command->materialization_demand);
                    background.explicit_playback_demand = !background.tick_materialization_demand.empty();
                    auto const missing =
                        background.tick_materialization_demand
                        - background.materialized_tick_coverage;
                    background.tick_materialization_required =
                        !missing.empty()
                        && !selected->graph->background_evaluation_plan
                                .tick_sequential_inputs.empty();
                    if (background.tick_materialization_required) {
                        work_signal_.notify_work();
                    }
                    return {};
                } catch (...) {
                    return std::current_exception();
                }
            }();
            std::lock_guard lock{command->mutex};
            command->exception = std::move(failure);
            command->done = true;
        }
        command->completed.notify_one();
    }
}

GraphExecutor::GraphExecutor(
    ResourceContext resources,
    RealtimeProducerCapacityConfig producer_capacity,
    BufferedStorageLimits buffered_storage,
    PlaybackPreparationMetrics* preparation_metrics)
    : resources_(std::move(resources))
    , producer_capacity_(producer_capacity)
    , persisted_data_(buffered_storage)
    , preparation_metrics_(preparation_metrics)
    , background_executor_(*this)
{
    measure_observation_capture_ = diagnostic_flag_enabled("IV_OBSERVATION_TIMING");
    if (producer_capacity_.low_watermark_callbacks == 0
        || producer_capacity_.high_watermark_callbacks
            <= producer_capacity_.low_watermark_callbacks) {
        throw std::invalid_argument(
            "GraphExecutor has an invalid realtime producer capacity policy");
    }
}

GraphExecutor::~GraphExecutor()
{
    // A successor accepted after the installed chain but never attached also
    // owns PendingQueues referring to the background executor's work signal,
    // so retire it before that actor.
    background_executor_.stop();
    pending_owner_.reset();
}

GraphExecutor::ExecutionGeneration&
GraphExecutor::realtime_execution_generation()
{
    if (!realtime_active_) {
        throw std::logic_error("GraphExecutor has no realtime generation");
    }
    return *realtime_active_;
}

GraphExecutor::ExecutionGeneration const&
GraphExecutor::realtime_execution_generation() const
{
    if (!realtime_active_) {
        throw std::logic_error("GraphExecutor has no realtime generation");
    }
    return *realtime_active_;
}

void GraphExecutor::lock_accepted_chain() noexcept
{
    while (accepted_chain_guard_.test_and_set(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
}

void GraphExecutor::unlock_accepted_chain() noexcept
{
    accepted_chain_guard_.clear(std::memory_order_release);
}

GraphExecutorPreparedGeneration GraphExecutor::prepare(
    std::shared_ptr<CompiledGraph const> compiled_graph,
    std::shared_ptr<NodeDefinitionsSnapshot const> definitions)
{
    struct Unlock {
        GraphExecutor* executor;
        ~Unlock() { executor->unlock_accepted_chain(); }
    };
    struct PreparedSubmission {
        std::unique_lock<std::mutex> submission;
        std::unique_ptr<ExecutionGeneration> generation{};
    };
    auto submission = std::make_shared<PreparedSubmission>(
        PreparedSubmission{std::unique_lock(generation_submission_mutex_)});
    IndexCoverage playback_demand;
    ExecutionGeneration* predecessor = nullptr;
    std::shared_ptr<CompiledGraph const> predecessor_code;
    {
        lock_accepted_chain();
        Unlock unlock{this};
        playback_demand = tick_materialization_demand_;
        predecessor = pending_tail_ ? pending_tail_ : realtime_active_;
        if (predecessor) predecessor_code = predecessor->latest_realtime_code().graph;
    }
    if (!compiled_graph) {
        throw std::invalid_argument("GraphExecutor cannot stage an empty compiled graph");
    }
    auto const newest_generation = predecessor
        ? predecessor->graph->project_generation : std::uint64_t{0};
    if (predecessor
        && compiled_graph->project_generation <= newest_generation) {
        return {};
    }
    auto const reset_state = compiled_graph->reset_state;
    if (reset_state) {
        if (compiled_graph->cutover && !compiled_graph->cutover->from_empty_graph) {
            throw std::invalid_argument("GraphExecutor reset requires an empty-predecessor startup artifact");
        }
    } else if (compiled_graph->cutover && compiled_graph->cutover->from_empty_graph) {
        if (predecessor) {
            throw std::invalid_argument(
                "GraphExecutor successor cannot start from the empty graph");
        }
    } else if (compiled_graph->cutover) {
        if (!predecessor) {
            throw std::invalid_argument(
                "GraphExecutor first generation cannot carry a predecessor cutover");
        }
        auto named_predecessor = compiled_graph->cutover->predecessor.lock();
        if (named_predecessor.get() != predecessor->graph.get()) {
            throw std::invalid_argument(
                "GraphExecutor compiled cutover does not name the accepted chain tail");
        }
        if (compiled_graph->cutover->predecessor_phase
            != CompiledGraphRealtimePhase::steady) {
            throw std::invalid_argument(
                "GraphExecutor ordered cutover must name the predecessor steady realization");
        }
    } else if (predecessor) {
        throw std::invalid_argument(
            "GraphExecutor successor does not carry its predecessor cutover");
    }

    bool const preserve_state = !reset_state && predecessor_code && graph_jit::same_audio_configuration(
        *predecessor_code, graph_jit::realtime_code_configuration(*compiled_graph));
    auto prepared = std::make_unique<ExecutionGeneration>(
        std::move(compiled_graph),
        resources_,
        persisted_data_,
        production_reservation_failed_,
        background_executor_.work_signal());
    prepared->active_realtime_code_owner = prepare_realtime_code(prepared->graph);
    prepared->realtime_code.store(
        prepared->active_realtime_code_owner.get(), std::memory_order_relaxed);
    prepared->background.tick_materialization_demand = playback_demand;
    prepared->background.explicit_playback_demand = !playback_demand.empty();
    prepared->background.tick_materialization_required =
        !playback_demand.empty()
        && !prepared->graph->background_evaluation_plan
                .tick_sequential_inputs.empty();
    prepared->preparation_predecessor = predecessor;
    prepared->definitions_for_pending_recompile = std::move(definitions);
    if (!prepare_before_activation(*prepared->graph))
        prepared->prepare_initial_persisted_state(persisted_data_);
    if (!predecessor || reset_state) {
        prepared->initialize_first_generation();
        if (reset_state) {
            if (predecessor) {
                prepared->waiting_for_reset_recordings = reset_playback_reads_recordings(
                    *prepared->graph, predecessor->background.input_routes, persisted_data_);
                prepared->background.retired_outputs = retired_persisted_outputs(
                    *prepared->graph, *predecessor->graph, persisted_data_);
            }
            append_reset_output_caches(*prepared->graph, persisted_data_, prepared->background.retired_outputs);
        }
    } else {
        prepared->prepare_realtime_migration_from(*predecessor, preserve_state);
        background_executor_.prepare_background_migration(
            *prepared, *predecessor);
    }
    prepared->realtime.provision_producers(async_capacity_manager_, producer_capacity_);
    submission->generation = std::move(prepared);
    return GraphExecutorPreparedGeneration{[this, submission = std::move(submission), predecessor]() {
        auto& prepared = submission->generation;
        lock_accepted_chain();
        Unlock unlock{this};
        // Another structural submission cannot pass the retained submission lock.
        // Audio may have activated the same tail while it was being prepared.
        if (prepared->background.tick_materialization_demand != tick_materialization_demand_)
            prepared->background.tick_materialization_demand = tick_materialization_demand_;
        prepared->background.explicit_playback_demand = !tick_materialization_demand_.empty();
        prepared->background.tick_materialization_required = !tick_materialization_demand_.empty()
            && !prepared->graph->background_evaluation_plan.tick_sequential_inputs.empty();
        auto* accepted = prepared.get();
        if (!predecessor) {
            background_executor_.install_initial_generation(std::move(prepared));
            pending_head_ = accepted;
        } else if (pending_tail_) {
            pending_tail_->attach_successor(std::move(prepared));
        } else {
            pending_owner_ = std::move(prepared);
            pending_head_ = pending_owner_.get();
        }
        pending_tail_ = accepted;
        accepted_tail_graph_ = accepted->graph;
        if (prepare_before_activation(*accepted->graph))
            background_executor_.queue_initial_playback(*accepted);
        return GraphExecutorStageResult::accepted;
    }, true};
}

GraphExecutorStageResult GraphExecutor::stage(
    std::shared_ptr<CompiledGraph const> compiled_graph)
{
    return std::move(prepare(std::move(compiled_graph))).publish();
}

bool GraphExecutor::can_replace_realtime_code(
    CompiledGraph const& structural,
    CompiledGraph const& replacement) noexcept
{
    return !replacement.cutover
        && replacement.project_generation == structural.project_generation
        && replacement.node_layout.storage_size == replacement.node_layout.steady_storage_size
        && replacement.root_operations.valid()
        && graph_jit::compatible_steady_realtime_layout(structural, graph_jit::realtime_code_layout(replacement));
}

GraphExecutorStageResult GraphExecutor::stage_realtime_code(
    std::shared_ptr<CompiledGraph const> compiled_graph)
{
    struct Unlock {
        GraphExecutor* executor;
        ~Unlock() { executor->unlock_accepted_chain(); }
    };
    lock_accepted_chain();
    Unlock unlock{this};
    if (!compiled_graph) {
        throw std::invalid_argument(
            "GraphExecutor cannot stage an empty realtime-code replacement");
    }
    auto* target = find_accepted_generation(compiled_graph->project_generation);
    if (!target) return GraphExecutorStageResult::ignored_stale;
    if (!can_replace_realtime_code(*target->graph, *compiled_graph)) {
        throw std::invalid_argument(
            "GraphExecutor realtime-code replacement is not layout-compatible");
    }
    target->stage_realtime_code(prepare_realtime_code(std::move(compiled_graph)));
    return GraphExecutorStageResult::accepted;
}

GraphExecutor::ExecutionGeneration* GraphExecutor::observation_update_target(
    std::uint64_t generation) const noexcept
{
    if (!realtime_active_ || pending_head_
        || realtime_active_->graph->project_generation != generation) return nullptr;
    return realtime_active_;
}

bool GraphExecutor::stage_observation_code(std::uint64_t project_generation,
    std::shared_ptr<CompiledGraph const> code)
{
    struct Unlock {
        GraphExecutor* executor;
        ~Unlock() { executor->unlock_accepted_chain(); }
    };
    lock_accepted_chain();
    Unlock unlock{this};
    auto* target = observation_update_target(project_generation);
    if (!target || !code) return false;
    if (!code->root_operations.valid() || !graph_jit::can_reuse_observation_layout(
            *target->graph, *target->latest_realtime_code().graph, graph_jit::realtime_code_layout(*code)))
        return false;

    target->stage_realtime_code(prepare_realtime_code(std::move(code)));
    return true;
}

bool GraphExecutor::stage_realtime_observations(std::uint64_t project_generation,
    CompiledObservationPlan const& plan)
{
    struct Unlock {
        GraphExecutor* executor;
        ~Unlock() { executor->unlock_accepted_chain(); }
    };
    lock_accepted_chain();
    Unlock unlock{this};
    auto* target = observation_update_target(project_generation);
    if (!target) return false;

    auto prepared = prepare_realtime_observations(*target->latest_realtime_code().graph, plan);
    if (!prepared) return false;
    prepared->publication_id = next_observation_publication_++;
    target->retired_observation_override.reset();
    target->pending_observation_override = std::move(prepared);
    return true;
}

namespace {

using ObservationCaptureSlots =
    std::array<std::size_t, maximum_live_observation_probes>;

std::optional<std::size_t> observation_state_offset(
    CompiledGraph const& code, ResolvedObservationProbe const& probe)
{
    auto const& states = code.observable_tick_states;
    auto const state = std::ranges::lower_bound(
        states, probe.bundle, {}, &RealtimeObservationState::bundle);
    auto const size = code.node_layout.steady_storage_size;
    if (state == states.end() || state->bundle != probe.bundle
        || !probe.operation || !probe.operation->capture_state
        || state->offset > size || state->size > size - state->offset
        || probe.state_field_offset > state->size
        || probe.state_field_size > state->size - probe.state_field_offset)
        return std::nullopt;
    return state->offset + probe.state_field_offset;
}

std::optional<std::size_t> observation_block_slot(
    std::span<ResolvedObservationProbe const> captures,
    ObservationCaptureSlots const& slots, ResolvedObservationProbe const& probe)
{
    if (!probe.operation || !probe.operation->capture_block)
        return std::nullopt;
    for (std::size_t slot = 0; slot < captures.size(); ++slot) {
        if (slots[slot] != maximum_live_observation_probes) continue;
        auto const& candidate = captures[slot];
        if (candidate.available && candidate.kind == probe.kind
            && candidate.bundle == probe.bundle && candidate.port == probe.port
            && candidate.channels == probe.channels
            && candidate.output_sources == probe.output_sources) return slot;
    }
    return std::nullopt;
}

// The same first-match rule serves prediction and publication. Prediction
// needs only the bounded stack table used to claim captures once.
bool match_realtime_observations(CompiledGraph const& code,
    CompiledObservationPlan const& plan, ObservationCaptureSlots& slots,
    auto record_state)
{
    auto const& captures = code.observations.probes;
    if (plan.probes.size() > slots.size() || captures.size() > slots.size())
        return false;
    slots.fill(maximum_live_observation_probes);
    for (std::size_t slot = 0; slot < plan.probes.size(); ++slot) {
        auto const& probe = plan.probes[slot];
        if (!probe.available) continue;
        if (probe.kind == ObservationSourceKind::state_field) {
            auto const offset = observation_state_offset(code, probe);
            if (!offset) return false;
            record_state(slot, *offset);
            continue;
        }
        auto const matched = observation_block_slot(captures, slots, probe);
        if (!matched) return false;
        slots[*matched] = slot;
    }
    return true;
}

} // namespace

bool GraphExecutor::can_attach_realtime_observations(
    CompiledGraph const& code, CompiledObservationPlan const& plan)
{
    ObservationCaptureSlots slots;
    return match_realtime_observations(code, plan, slots, [](auto, auto) {});
}

std::unique_ptr<GraphExecutor::ExecutionGeneration::RealtimeObservations>
GraphExecutor::prepare_realtime_observations(
    CompiledGraph const& code, CompiledObservationPlan const& plan)
{
    ObservationCaptureSlots slots;
    std::vector<std::pair<std::size_t, std::size_t>> states;
    auto const record_state = [&](std::size_t slot, std::size_t offset) {
        states.emplace_back(slot, offset);
    };
    if (!match_realtime_observations(code, plan, slots, record_state))
        return {};
    using RealtimeObservations = ExecutionGeneration::RealtimeObservations;
    auto prepared = std::make_unique<RealtimeObservations>();
    prepared->plan = plan;
    prepared->capture_slots = slots;
    prepared->state_captures = std::move(states);
    return prepared;
}

bool GraphExecutor::set_manual_control_target(
    std::uint64_t project_generation,
    ManualControlId const& id,
    Sample value)
{
    struct Unlock {
        GraphExecutor* executor;
        ~Unlock() { executor->unlock_accepted_chain(); }
    };
    lock_accepted_chain();
    Unlock unlock{this};
    auto* generation = find_accepted_generation(project_generation);
    if (!generation) return false;
    if (!std::ranges::any_of(
            generation->graph->manual_controls,
            [&](ManualControlRuntimeBinding const& binding) {
                return binding.configured.id == id;
            })) {
        return false;
    }
    auto target = std::ranges::find(
        generation->manual_control_targets, id,
        [](auto const& entry) -> ManualControlId const& {
            return entry.first;
        });
    if (target == generation->manual_control_targets.end()) {
        generation->manual_control_targets.emplace_back(id, value);
    } else {
        target->second = value;
    }
    if (generation->realtime_initialized) {
        return write_manual_control_target(
            *generation->graph, generation->realtime.storage, id, value);
    }
    return true;
}

std::shared_ptr<ManualControlLiveTarget> GraphExecutor::live_target(
    ManualControlId const& id)
{
    std::scoped_lock lock(live_targets_mutex_);
    std::erase_if(live_targets_, [](auto const& entry) {
        return entry.second.expired();
    });
    auto found = std::ranges::find(
        live_targets_, id, [](auto const& entry) -> ManualControlId const& {
            return entry.first;
        });
    if (found != live_targets_.end()) {
        if (auto target = found->second.lock()) return target;
    }
    auto target = std::make_shared<ManualControlLiveTarget>();
    if (found != live_targets_.end()) found->second = target;
    else live_targets_.emplace_back(id, target);
    return target;
}

std::unique_ptr<GraphExecutor::ExecutionGeneration::RealtimeCode>
GraphExecutor::prepare_realtime_code(std::shared_ptr<CompiledGraph const> graph)
{
    static_assert(std::atomic<ExecutionGeneration::RealtimeCode*>::is_always_lock_free);
    auto prepared = std::make_unique<ExecutionGeneration::RealtimeCode>();
    for (auto const* root : {graph->root_operations.tick_block.plan.get(),
                            graph->root_operations.transition_tick_block.plan.get()}) {
        prepared->early_tick_transfers[0].reserve(root);
        if (graph_jit::independent_early_frame_limit(root) > 1) prepared->early_tick_transfers[1].reserve(root);
    }
    prepared->early_tick_cursor.reserve(graph->root_operations.tick_block.plan.get());
    prepared->early_tick_cursor.reserve(graph->root_operations.transition_tick_block.plan.get());
    prepared->publication_id = next_observation_publication_++;
    prepared->graph = std::move(graph);
    auto const& bindings = prepared->graph->manual_controls;
    prepared->live_targets.reserve(std::ranges::count_if(bindings,
        [](ManualControlRuntimeBinding const& binding) { return binding.configured.dynamic; }));
    auto const storage_size = prepared->graph->node_layout.storage_size;
    for (auto const& binding : bindings) {
        auto const offset = binding.state_storage_offset
            + offsetof(ManualControlRuntimeState, target_bits);
        if (offset > storage_size
            || sizeof(std::uint32_t) > storage_size - offset
            || offset % alignof(std::uint32_t) != 0) {
            throw std::logic_error("GraphExecutor manual-control state lies outside NodeStorage");
        }
        if (!binding.configured.dynamic) continue;
        auto target = live_target(binding.configured.id);
        auto const completion = target->completion_sequence.load(std::memory_order_acquire);
        prepared->live_targets.push_back({
            .target = std::move(target),
            .target_storage_offset = offset,
            .observed_completion = completion,
        });
    }
    return prepared;
}

bool GraphExecutor::set_manual_control_target_in_accepted_chain(
    ManualControlId const& id, Sample value)
{
    auto update = [&](ExecutionGeneration& generation) {
        if (!std::ranges::any_of(
                generation.graph->manual_controls,
                [&](ManualControlRuntimeBinding const& binding) {
                    return binding.configured.id == id;
                })) {
            return false;
        }
        auto target = std::ranges::find(
            generation.manual_control_targets, id,
            [](auto const& entry) -> ManualControlId const& {
                return entry.first;
            });
        if (target == generation.manual_control_targets.end()) {
            generation.manual_control_targets.emplace_back(id, value);
        } else {
            target->second = value;
        }
        if (generation.realtime_initialized) {
            (void)write_manual_control_target(
                *generation.graph, generation.realtime.storage, id, value);
        }
        return true;
    };
    bool updated = realtime_active_ && update(*realtime_active_);
    for (auto* pending = pending_head_; pending;
         pending = pending->successor_owner.get()) {
        updated |= update(*pending);
    }
    return updated;
}

ProjectGraphGraphExecutorResult GraphExecutor::handle_project_graph_transaction(
    ProjectGraphGraphExecutorRequest const& request)
{
    return {.attempted = true, .prepared = prepare(request.graph, request.definitions)};
}

void GraphExecutor::handle_project_graph_controls(
    ProjectGraphGraphExecutorControlsRequest& request)
{
    for (auto& target : request.targets) {
        auto const bits = std::bit_cast<std::uint32_t>(target.value.value);
        switch (target.gesture) {
        case ManualControlGesturePhase::none:
            request.target_applied |= set_manual_control_target(
                target.project_generation, target.id, target.value);
            break;
        case ManualControlGesturePhase::begin: {
            // Store before opening, so realtime never copies a stale value.
            target.live_target = live_target(target.id);
            target.live_target->target_bits.store(bits, std::memory_order_relaxed);
            target.live_target->open_gestures.fetch_add(1, std::memory_order_release);
            request.target_applied |= set_manual_control_target(
                target.project_generation, target.id, target.value);
            break;
        }
        case ManualControlGesturePhase::end: {
            // The committed value reaches the cell and every accepted
            // generation before the gesture closes, so the last realtime copy
            // and the settled targets agree.
            auto const live = live_target(target.id);
            live->target_bits.store(bits, std::memory_order_relaxed);
            {
                struct Unlock {
                    GraphExecutor* executor;
                    ~Unlock() { executor->unlock_accepted_chain(); }
                };
                lock_accepted_chain();
                Unlock unlock{this};
                request.target_applied |=
                    set_manual_control_target_in_accepted_chain(target.id, target.value);
            }
            auto open = live->open_gestures.load(std::memory_order_relaxed);
            while (open != 0 && !live->open_gestures.compare_exchange_weak(
                       open, open - 1, std::memory_order_release,
                       std::memory_order_relaxed)) {}
            live->completion_sequence.fetch_add(1, std::memory_order_release);
            break;
        }
        }
    }
    if (request.realtime_code) {
        request.realtime_code_result = stage_realtime_code(request.realtime_code);
    }
}

bool GraphExecutor::stage_observation_update(ProjectGraphRealtimeObservationRequest const& request)
{
    if (auto const* plan = std::get_if<CompiledObservationPlan>(&request.update))
        return stage_realtime_observations(request.execution_generation, *plan);
    return stage_observation_code(request.execution_generation,
        std::get<std::shared_ptr<CompiledGraph const>>(request.update));
}

bool GraphExecutor::activate_pending(GlobalIndex sample_index)
{
    return activate_pending_at({sample_index, {sample_index, 0}});
}

RealtimePersistedState const* GraphExecutor::adopt_playback_state(ExecutionGeneration& generation) noexcept
{
    auto const* selected = realtime_persisted_state_.adopt(generation.graph->project_generation);
    if (!generation.waiting_for_reset_recordings) return selected;
    if (!selected || !selected->is_canonical_playback()) {
        background_executor_.work_signal().notify_work();
        return nullptr;
    }
    generation.waiting_for_reset_recordings = false;
    return selected;
}

bool GraphExecutor::playback_ready(CompiledGraph const& graph,
    RealtimePersistedState const& persisted, PlaybackDemand const& demand) noexcept
{
    auto const& plan = graph.background_evaluation_plan;
    auto const extent = demand.paused ? 1 : demand.foreground_project_range.empty()
        ? graph.specialization.block_size : demand.foreground_project_range.extent;
    return (plan.tick_sequential_inputs.empty() && !persisted.has_recorded_samples())
        || persisted.prepares({demand.background_position, extent});
}

bool GraphExecutor::activate_pending_at(PlaybackDemand const& applied, PlaybackDemand const* candidate,
    RealtimePersistedState const** activated_root, bool* applied_candidate, bool* reset_playhead)
{
    if (foreground_prefix_.occupied()) return false;
    if (realtime_active_ && !realtime_active_->realtime.at_shared_tick_boundary()) return false;
    if (accepted_chain_guard_.test_and_set(std::memory_order_acquire)) {
        return false;
    }
    struct Unlock {
        GraphExecutor* executor;
        ~Unlock() { executor->unlock_accepted_chain(); }
    } unlock{this};
    if (realtime_active_ && realtime_active_->waiting_for_reset_recordings
        && !adopt_playback_state(*realtime_active_)) return false;
    if (pending_head_ && prepare_before_activation(*pending_head_->graph)) {
        requested_playback_index_.store(applied.background_position.bits(), std::memory_order_release);
        background_executor_.work_signal().notify_work();
    }
    auto const* selected_boundary = &applied;
    auto initial_selection = [&](ExecutionGeneration& generation) -> std::unique_ptr<RealtimePersistedState> {
        using Activation = ExecutionGeneration::Activation;
        auto claim = [&] {
            auto expected = Activation::pending;
            return generation.activation.compare_exchange_strong(expected, Activation::activating,
                std::memory_order_acq_rel);
        };
        if (generation.activation.load(std::memory_order_acquire) == Activation::failed) return {};
        if (prepare_before_activation(*generation.graph)) {
            auto const* selected = generation.prepared_initial_states.adopt(generation.graph->project_generation);
            if (!selected) return {};
            if (!generation.graph->reset_state && candidate && playback_ready(*generation.graph, *selected, *candidate))
                selected_boundary = candidate;
            else if (!playback_ready(*generation.graph, *selected, applied)) return {};
            if (!claim()) return {};
            return generation.prepared_initial_states.take_active();
        }
        if (!claim()) return {};
        if (!generation.graph->reset_state && candidate) selected_boundary = candidate;
        if (!generation.initial_persisted_state || !generation.initial_persisted_state->capture_initial())
            throw std::logic_error("GraphExecutor initial persisted state was not prepared");
        return std::move(generation.initial_persisted_state);
    };
    auto install_initial = [&](ExecutionGeneration const& generation, std::unique_ptr<RealtimePersistedState> initial) {
        if (activated_root) *activated_root = initial.get();
        if (applied_candidate) *applied_candidate = candidate && selected_boundary == candidate;
        if (reset_playhead) *reset_playhead = generation.graph->reset_state;
        if (generation.graph->reset_state) playback_.apply_graph_reset();
        realtime_persisted_state_.activate_generation(std::move(initial));
    };
    auto activate_realtime_code = [&](ExecutionGeneration& generation) {
        generation.update_realtime_phase();
        if (generation.realtime_phase.load(std::memory_order_relaxed)
                != CompiledGraphRealtimePhase::steady) {
            return false;
        }
        auto const code_changed = static_cast<bool>(generation.pending_realtime_code_owner);
        if (code_changed) {
            IV_ASSERT(!generation.retired_realtime_code_owner,
                "cold code staging must reclaim previously retired code");
            generation.retired_realtime_code_owner = std::move(generation.active_realtime_code_owner);
            generation.active_realtime_code_owner = std::move(generation.pending_realtime_code_owner);
            generation.realtime_code.store(
                generation.active_realtime_code_owner.get(), std::memory_order_release);
        }
        if (code_changed || generation.pending_observation_override) {
            IV_ASSERT(!generation.retired_observation_override,
                "cold observation staging must reclaim previously retired observations");
            generation.retired_observation_override = std::move(generation.active_observation_override);
            generation.active_observation_override = std::move(generation.pending_observation_override);
        }
        return code_changed;
    };
    if (!pending_head_ || rebuilding_pending_suffix_) {
        return realtime_active_
            && activate_realtime_code(*realtime_active_);
    }
    if (!realtime_active_) {
        auto initial = initial_selection(*pending_head_);
        if (!initial) return false;
        auto* first = pending_head_;
        realtime_active_ = first;
        install_initial(*first, std::move(initial));
        first->activation.store(ExecutionGeneration::Activation::active, std::memory_order_release);
        published_active_generation_.store(first->graph->configured_generation.value_or(first->graph->project_generation), std::memory_order_relaxed);
        published_active_project_generation_.store(first->graph->project_generation, std::memory_order_release);
        published_has_active_generation_.store(true, std::memory_order_release);
        background_executor_.activate_initial_generation(
            first->graph->project_generation);
        pending_head_ = first->successor_owner.get();
        if (!pending_head_) pending_tail_ = nullptr;
        (void)activate_realtime_code(*first);
        return true;
    }

    auto& previous = realtime_execution_generation();
    previous.update_realtime_phase();
    auto const previous_phase =
        previous.realtime_phase.load(std::memory_order_relaxed);
    auto const& cutover = pending_head_->graph->cutover;
    auto* next = pending_head_;
    auto const cutover_is_current = next->graph->reset_state || (cutover
        ? cutover->predecessor.lock().get() == previous.graph.get()
            && cutover->predecessor_phase == previous_phase
        : previous_phase == CompiledGraphRealtimePhase::steady);
    if (!cutover_is_current) {
        // The accepted successor remains queued until its named predecessor
        // realization becomes active. In particular, ProjectGraph may submit
        // a steady-predecessor cutover while the predecessor transition root
        // is still expiring.
        return false;
    }
    RealtimePersistedState const* previous_deferred_playback = nullptr;
    if (!next->deferred_input_successors.empty()) {
        previous_deferred_playback = realtime_persisted_state_.adopt(previous.graph->project_generation);
        // The next canonical snapshot covers the imported prefix and replaces
        // the bridge. Wait for it rather than chaining older playback owners.
        if (!previous_deferred_playback || previous_deferred_playback->inherited_deferred_materialization())
            return false;
    }
    auto initial = initial_selection(*next);
    if (!initial) return false;
    if (next->graph->reset_state) {
        previous.realtime.storage.release();
    } else {
        next->commit_realtime_migration(selected_boundary->foreground_project_range.begin);
        next->realtime.tick_invocation.transfer_recording_from(previous.realtime.tick_invocation);
        auto const cutover_index = previous.realtime.next_foreground_tick_index;
        next->realtime.next_early_tick_index = cutover_index;
        next->realtime.next_foreground_tick_index = cutover_index;
        if (previous_deferred_playback) {
            auto& queue = *next->realtime.deferred_inputs;
            auto const ready = queue.inherit_pending_from(*previous.realtime.deferred_inputs,
                next->deferred_input_successors, cutover_index,
                previous_deferred_playback->deferred_input_ticket());
            next->inherited_deferred_requests = !queue.select().empty();
            if (ready) initial->inherit_deferred_playback(realtime_persisted_state_.take_active(), ready);
        } else if (auto* queue = next->realtime.deferred_inputs.get()) {
            queue->release_rendered(cutover_index);
        }
    }
    previous.background.close_inputs();
    install_initial(*next, std::move(initial));
    next->activation.store(ExecutionGeneration::Activation::active, std::memory_order_release);
    if (pending_owner_) {
        previous.attach_successor(std::move(pending_owner_));
    }
    previous.publish_attached_successor();
    realtime_active_ = next;
    published_active_generation_.store(next->graph->configured_generation.value_or(next->graph->project_generation), std::memory_order_relaxed);
    published_active_project_generation_.store(next->graph->project_generation, std::memory_order_release);
    published_has_active_generation_.store(true, std::memory_order_release);
    pending_head_ = next->successor_owner.get();
    if (!pending_head_) pending_tail_ = nullptr;
    background_executor_.notify_generation_cutover();
    (void)activate_realtime_code(*next);
    return true;
}

std::optional<std::uint64_t> GraphExecutor::active_generation() const noexcept
{
    if (!realtime_active_) return std::nullopt;
    return realtime_active_->graph->project_generation;
}

std::optional<std::uint64_t> GraphExecutor::pending_generation() const noexcept
{
    if (!pending_head_) return std::nullopt;
    return pending_head_->graph->project_generation;
}

std::optional<std::uint64_t>
GraphExecutor::background_generation() const noexcept
{
    return background_executor_.current_generation();
}

std::shared_ptr<CompiledGraph const> GraphExecutor::active_graph() const noexcept
{
    return realtime_active_ ? realtime_active_->graph : nullptr;
}

std::shared_ptr<CompiledGraph const> GraphExecutor::accepted_graph() const noexcept
{
    return accepted_tail_graph_;
}

std::optional<FailedExecutionGeneration> GraphExecutor::reject_failed_pending_generation()
{
    std::scoped_lock submission{generation_submission_mutex_};
    std::unique_ptr<ExecutionGeneration> retired;
    FailedExecutionGeneration result;
    bool initial;
    {
        lock_accepted_chain();
        struct Unlock {
            GraphExecutor* executor;
            ~Unlock() { executor->unlock_accepted_chain(); }
        } unlock{this};
        if (!has_failed_pending_generation()) return std::nullopt;
        auto* failed = pending_head_;
        IV_ASSERT(failed && failed->activation.load(std::memory_order_acquire)
            == ExecutionGeneration::Activation::failed, "pending playback failure lost its generation");
        result.failed = failed->graph;
        result.message = failed->preparation_error;
        for (auto* successor = failed->successor_owner.get(); successor; successor = successor->successor_owner.get()) {
            auto const& replacement = successor->pending_realtime_code_owner;
            auto const& graph = replacement ? *replacement->graph : *successor->graph;
            result.successors.push_back({.project_generation = graph.project_generation,
                .graph = graph.configured_graph, .definitions = successor->definitions_for_pending_recompile,
                .observations = graph.observations, .configured_generation = graph.configured_generation,
                .configured_bundles = graph.configured_bundles,
                .reset_state = successor->graph->reset_state});
        }
        if (!result.successors.empty()) {
            result.publish_rebuilt_suffix = [this] {
                lock_accepted_chain();
                rebuilding_pending_suffix_ = false;
                unlock_accepted_chain();
            };
            rebuilding_pending_suffix_ = true;
        }
        initial = !realtime_active_;
        if (!initial) {
            result.predecessor = realtime_active_->graph;
            retired = pending_owner_ ? std::move(pending_owner_) : std::move(realtime_active_->successor_owner);
            IV_ASSERT(retired.get() == failed, "pending generation recovery lost suffix ownership");
        }
        pending_head_ = nullptr;
        pending_tail_ = nullptr;
        accepted_tail_graph_ = result.predecessor;
        failed_pending_generation_.store(false, std::memory_order_release);
    }
    background_executor_.retire_pending_generations(std::move(retired), initial);
    return result;
}

void GraphExecutor::set_tick_materialization_demand(IndexCoverage demand)
{
    struct Unlock {
        GraphExecutor* executor;
        ~Unlock() { executor->unlock_accepted_chain(); }
    };
    lock_accepted_chain();
    Unlock unlock{this};
    tick_materialization_demand_ = std::move(demand);
    for (auto* pending = pending_head_; pending;
         pending = pending->successor_owner.get()) {
        background_executor_.set_tick_materialization_demand(*pending, tick_materialization_demand_);
    }
    if (realtime_active_) {
        background_executor_.set_tick_materialization_demand(
            *realtime_active_, tick_materialization_demand_);
    }
}

std::expected<BackgroundEvaluationResult, std::string>
GraphExecutor::evaluate_generation(
    ExecutionGeneration& generation,
    bool publish_realtime_state,
    bool prepare_only)
{
    auto& background = generation.background;
    std::unique_ptr<RealtimePersistedState> published_state;
    if (publish_realtime_state && !prepare_only) {
        // Every allocation/reader registration required by a coherent
        // realtime root happens before the domain transaction can commit.
        published_state = RealtimePersistedState::prepare(
            generation.graph->project_generation,
            persisted_data_,
            tick_materializations_);
    }
    background.select_inputs();
    auto roots = background.reconciliation_required
        ? background.reconciliation_roots : CoveragePropagationRequest{};
    if (publish_realtime_state) {
        append_tick_materialization_demands(generation.graph->background_evaluation_plan,
            background.tick_materialization_demand, roots);
    }
    auto* const request_queue = publish_realtime_state && !prepare_only
        ? generation.realtime.deferred_inputs.get() : nullptr;
    DeferredTickInputRequests::Batch request_batch{};
    std::vector<BackgroundGeneration::DeferredDemand> pending_demands;
    if (request_queue) {
        auto const& plan = generation.graph->background_evaluation_plan;
        IV_ASSERT(request_queue->generation() == generation.graph->project_generation,
            "deferred Tick requests belong to another graph generation");
        if (!background.selected_deferred_inputs)
            background.selected_deferred_inputs = request_queue->select();
        request_batch = *background.selected_deferred_inputs;
        auto const rendered = request_queue->rendered_through();
        for (auto const& demand : background.retained_deferred_inputs) {
            if (demand.due_end.forward_distance_to(rendered) < (std::uint64_t{1} << 63)) continue;
            pending_demands.push_back(demand);
        }
        for (auto ticket = request_batch.begin; ticket != request_batch.end; ++ticket) {
            auto const first = pending_demands.size();
            for (auto const& request : request_queue->requests(ticket)) {
                auto const due_end = request.first_due.advanced_by(request.execution.extent);
                if (due_end.forward_distance_to(rendered) < (std::uint64_t{1} << 63)) continue;
                auto const batch_demands = std::span{pending_demands}.subspan(first);
                auto demand = std::ranges::find(batch_demands, request.port, &BackgroundGeneration::DeferredDemand::port);
                if (demand == batch_demands.end()) {
                    if (request.port >= plan.ports.size()
                        || plan.ports[request.port].content_access != InputContentAccess::windowed
                        || !std::ranges::contains(plan.tick_runtime.random_access_sample_inputs,
                            request.port, &graph_jit::TickSampleInputBindingPlan::port))
                        return std::unexpected("deferred Tick request has no windowed continuous input");
                    auto& new_demand = pending_demands.emplace_back(BackgroundGeneration::DeferredDemand{
                        .port = request.port, .due_end = due_end});
                    new_demand.positions.include(request.positions);
                } else {
                    if (rendered.forward_distance_to(due_end) > rendered.forward_distance_to(demand->due_end))
                        demand->due_end = due_end;
                    demand->positions.include(request.positions);
                }
            }
        }
        for (auto const& demand : pending_demands) {
            auto found = std::ranges::find(roots.input_demands, demand.port, &InputCoverageRequest::port);
            if (found == roots.input_demands.end()) {
                roots.input_demands.push_back({.port = demand.port, .sample_positions = demand.positions});
            } else {
                found->sample_positions.include(demand.positions.view());
            }
        }
    }
    BackgroundEvaluationTransaction transaction{
        *generation.graph,
        background.tock_states,
        background.coverage,
        background.propagation,
        persisted_data_,
        tick_materializations_,
        BackgroundTransactionInputs{
            .roots = std::move(roots),
            .retired_outputs = (!prepare_only || generation.graph->reset_state) && background.reconciliation_required
                ? std::span<PersistedOutputHandle const>{
                    background.retired_outputs}
                : std::span<PersistedOutputHandle const>{},
            .prepare_only = prepare_only,
            .reusable_data = background.prepared_data.get(),
            .reusable_materialization = background.prepared_materialization.get(),
            .reconstruction_graph = generation.graph,
            .deferred_tick_input_ticket = request_queue ? std::optional{request_batch.end} : std::nullopt,
        },
        background.input_routes,
        background.input_selections,
    };
    auto result = measure_playback_preparation(PlaybackPreparationPhase::transaction,
        [&] { return transaction.execute(); });
    if (!result || result->status != BackgroundEvaluationStatus::committed) {
        // Preserve every selected producer-queue prefix exactly as pinned so a
        // retry cannot accidentally absorb later realtime publications.
        return result;
    }
    // Extending the cache changes the storage revision without changing the
    // values of existing observation windows. Only recordings and graph
    // reconciliation can invalidate those windows.
    if (result->published_data && (background.has_selected_inputs() || background.reconciliation_required))
        execution_data_version_.store(result->published_data->revision, std::memory_order_release);
    auto complete_deferred_inputs = [&] {
        if (!request_queue) return;
        auto const completed = request_queue->complete(request_batch);
        IV_ASSERT(completed, "committed deferred Tick request prefix changed");
        background.retained_deferred_inputs = std::move(pending_demands);
        background.selected_deferred_inputs.reset();
    };
    if (prepare_only) {
        if (!result->prepared_data || !result->prepared_materialization)
            throw TerminalBackgroundPreparationError("successor preparation produced no coherent playback selection");
        background.prepared_data = std::move(result->prepared_data);
        background.prepared_materialization = std::move(result->prepared_materialization);
        auto selected = RealtimePersistedState::prepare_owned(generation.graph->project_generation,
            background.prepared_data, background.prepared_materialization);
        if (auto leased = measure_playback_preparation(PlaybackPreparationPhase::select_foreground_payload, [&] {
                return selected->select_payload(generation.graph->background_evaluation_plan,
                    persisted_data_, background.tick_materialization_demand);
            }); !leased)
            return std::unexpected(std::move(leased.error()));
        PlaybackPreparationMetrics::Interval publish{PlaybackPreparationPhase::publish_foreground_snapshot};
        complete_deferred_inputs();
        generation.prepared_initial_states.publish(std::move(selected));
    }
    std::optional<std::string> persisted_state_error{};
    if (published_state) {
        if (auto captured = published_state->capture_current(); !captured) {
            persisted_state_error.emplace(std::move(captured.error()));
        } else if (auto leased = measure_playback_preparation(PlaybackPreparationPhase::select_foreground_payload, [&] {
                return published_state->select_payload(generation.graph->background_evaluation_plan,
                    persisted_data_, background.tick_materialization_demand);
            }); !leased) {
            persisted_state_error.emplace(std::move(leased.error()));
        } else {
            PlaybackPreparationMetrics::Interval publish{PlaybackPreparationPhase::publish_foreground_snapshot};
            complete_deferred_inputs();
            if (prepare_before_activation(*generation.graph)
                && generation.activation.load(std::memory_order_acquire) != ExecutionGeneration::Activation::active)
                generation.prepared_initial_states.publish(std::move(published_state));
            else {
                // Initial adoption can race the last private refresh. Forward
                // that older refresh first, then publish this newer selection.
                if (auto pending = generation.prepared_initial_states.take_pending();
                    pending && !generation.inherited_deferred_requests)
                    realtime_persisted_state_.publish(std::move(pending));
                realtime_persisted_state_.publish(std::move(published_state));
            }
        }
    }
    for (std::size_t index = 0;
         index < background.pending_inputs.size(); ++index) {
        if (background.input_selections[index].empty()) continue;
        auto const released = background.pending_inputs[index]->release(
            std::move(background.input_selections[index]),
            async_capacity_manager_.released_blocks());
        if (!released) {
            return std::unexpected(
                "committed background input prefix could not be released");
        }
    }
    background.input_selection_active = false;
    if (!prepare_only) {
        background.prepared_data.reset();
        background.prepared_materialization.reset();
    }
    if (persisted_state_error) {
        return std::unexpected(std::move(*persisted_state_error));
    }
    return result;
}

bool GraphExecutor::BackgroundExecutor::advance_generation()
{
    auto& previous = generation();
    auto* successor = previous.successor();
    if (!successor) return false;
    if (previous.background.input_selection_active
        || !previous.background.inputs_closed_and_drained()) {
        return false;
    }
    if (successor != previous.successor_owner.get()) {
        throw std::logic_error(
            "GraphExecutor cutover ownership disagrees with publication");
    }
    if (!previous.background.release_closed_input_sentinels(
            owner_.async_capacity_manager_.released_blocks())) {
        throw std::logic_error(
            "GraphExecutor could not retire drained producer queues");
    }
    successor->adopt_background_after_drain(previous);
    if (successor->graph->reset_state) sampled_windows_.clear();

    auto retired = std::move(generation_chain_);
    generation_chain_ = std::move(retired->successor_owner);
    generation_chain_->definitions_for_pending_recompile.reset();
    current_generation_.store(
        generation_chain_->graph->project_generation,
        std::memory_order_release);
    return true;
}

GraphExecutor::BackgroundExecutor::Result
GraphExecutor::BackgroundExecutor::prepare_playback(ExecutionGeneration& target)
{
    PlaybackPreparationMetrics::Interval preparation{PlaybackPreparationPhase::prepare_playback};
    auto& background = target.background;
    if (!target.background_initialized)
        target.initialize_background_for_playback_preview();
    auto const& plan = target.graph->background_evaluation_plan;
    auto const demand = owner_.read_playback_demand();
    IndexCoverage refill_demand = background.tick_materialization_demand;
    auto update_demand = [&](std::span<PlaybackDemand const> selections, bool speculate) {
        if (background.explicit_playback_demand) return;
        // Default reserve, not a compilation-latency promise. An explicit
        // set_tick_materialization_demand() retains caller-selected extents.
        constexpr std::size_t lookahead_blocks = 8;
        auto const block = target.graph->specialization.block_size;
        if (block > std::numeric_limits<std::size_t>::max() / lookahead_blocks)
            throw std::length_error("automatic background playback reserve overflows");
        auto const lookahead = block * lookahead_blocks;
        background.tick_materialization_demand = {};
        refill_demand = {};
        if (!uses_playback_windows(plan)) return;
        for (auto const& entry : selections) {
            if (entry.foreground_project_range.empty()) continue;
            auto const extent = entry.paused ? 1 : entry.foreground_project_range.extent;
            auto const reserve = speculate && !entry.paused;
            background.tick_materialization_demand.include(
                {entry.background_position, reserve ? std::max(extent, lookahead) : extent});
            // A moving playhead uses the ready reserve until less than half
            // remains. Refill both running and pending seek windows in one
            // transaction when either reaches that threshold.
            refill_demand.include(
                {entry.background_position, reserve ? std::max(extent, lookahead / 2) : extent});
        }
        if (background.tick_materialization_demand.empty()) {
            background.tick_materialization_demand.include({
                GlobalIndex::from_bits(owner_.requested_playback_index_.load(std::memory_order_acquire)),
                lookahead});
            refill_demand = background.tick_materialization_demand;
        }
    };
    auto prepare = [&]() -> Result {
        background.tick_materialization_required = uses_playback_windows(plan)
            && std::ranges::any_of(refill_demand, [&](auto range) {
                return !background.materialized_tick_coverage.contains(range);
            });
        background.select_inputs();
        auto const* requests = target.realtime.deferred_inputs.get();
        auto const pending_requests = requests && !requests->select().empty();
        if (!background.has_selected_inputs() && !background.reconciliation_required
            && !background.tick_materialization_required && !pending_requests) {
            background.discard_empty_selection();
            return BackgroundEvaluationResult{};
        }
        // A deferred tap request can wake the worker every block. Keep the
        // existing playback reserve until it reaches the refill threshold,
        // even when this transaction needs to prepare new tap positions.
        if (!background.explicit_playback_demand && !background.tick_materialization_required)
            background.tick_materialization_demand = background.materialized_tick_coverage;
        auto const private_preparation = prepare_before_activation(*target.graph)
            && target.activation.load(std::memory_order_acquire) != ExecutionGeneration::Activation::active;
        auto result = owner_.evaluate_generation(target, true, private_preparation);
        if (!result || result->status != BackgroundEvaluationStatus::committed) return result;
        background.reconciliation_required = false;
        background.tick_materialization_required = false;
        background.materialized_tick_coverage = background.tick_materialization_demand;
        if (!private_preparation) background.retired_outputs.clear();
        background.reconciliation_roots = {};
        (void)target.prepared_initial_states.reclaim_returned();
        return result;
    };
    if (demand) update_demand(*demand, true);
    auto result = prepare();
    if (!result && demand && !(*demand)[0].foreground_project_range.empty()) {
        update_demand(*demand, false);
        result = prepare();
    }
    if (!result && demand && !(*demand)[1].foreground_project_range.empty()) {
        update_demand(std::span{*demand}.first(1), true);
        auto applied = prepare();
        if (!applied) {
            update_demand(std::span{*demand}.first(1), false);
            applied = prepare();
        }
        if (applied) return applied;
    }
    return result;
}

GraphExecutor::BackgroundExecutor::Result
GraphExecutor::BackgroundExecutor::prepare_pending_playback(ExecutionGeneration& target)
{
    using Activation = ExecutionGeneration::Activation;
    if (target.activation.load(std::memory_order_acquire) == Activation::failed)
        return BackgroundEvaluationResult{};
    auto terminal_failure = [&](std::string message) -> Result {
        target.preparation_error = std::move(message);
        auto expected = Activation::pending;
        if (target.activation.compare_exchange_strong(expected, Activation::failed, std::memory_order_acq_rel)) {
            owner_.failed_pending_generation_.store(true, std::memory_order_release);
            return BackgroundEvaluationResult{};
        }
        return std::unexpected(target.preparation_error);
    };
    std::string retry_message;
    try {
        // The operations and plan maps belong to the immutable executable.
        if (!target.background_initialized) {
            auto const valid = graph_jit::detail::validate_background_runtime_plan(target.graph->background_evaluation_plan);
            if (!valid) return terminal_failure(valid.error());
            if (!target.graph->background_operations.valid())
                return terminal_failure("pending graph has incomplete background operations");
        }
        auto result = prepare_playback(target);
        if (result) {
            if (result->status == BackgroundEvaluationStatus::terminal_preparation_error)
                return terminal_failure(std::move(result->preparation_error));
            return result;
        }
        retry_message = std::move(result.error());
    } catch (TerminalBackgroundPreparationError const& error) {
        return terminal_failure(error.what());
    } catch (std::exception const& error) {
        retry_message = error.what();
    } catch (...) {
        retry_message = "unknown background preparation exception";
    }
    if (!target.background_initialized) {
        target.background.tock_states.release();
        target.background.tock_states.destroy_constructed_states();
    }
    if (target.activation.load(std::memory_order_acquire) == Activation::active)
        return std::unexpected(std::move(retry_message));
    if (!std::exchange(target.preparation_retry_reported, true))
        std::fprintf(stderr, "pending graph preparation will retry: %s\n", retry_message.c_str());
    return BackgroundEvaluationResult{};
}

GraphExecutor::BackgroundExecutor::Result
GraphExecutor::BackgroundExecutor::process_available_work_safely() noexcept
{
    PlaybackPreparationMetrics::Interval pass{PlaybackPreparationPhase::background_pass};
    try {
        // Retired snapshots must release obsolete pages before this pass tests
        // physical/residency budgets. Reclamation stays on the same writer.
        measure_playback_preparation(PlaybackPreparationPhase::reclaim_snapshots,
            [&] { (void)owner_.reclaim_retired_snapshots_on_background(); });
        measure_playback_preparation(PlaybackPreparationPhase::cache_maintenance,
            [&] { owner_.persisted_data_.prepare_cache(0, {}, [](auto) {}); });
        return process_available_work();
    } catch (std::exception const& exception) {
        return std::unexpected(exception.what());
    } catch (...) {
        return std::unexpected(
            "BackgroundExecutor encountered an unknown failure");
    }
}

GraphExecutor::BackgroundExecutor::Result
GraphExecutor::BackgroundExecutor::process_available_work()
{
    for (;;) {
        auto& current = generation();
        if (current.activation.load(std::memory_order_acquire) == ExecutionGeneration::Activation::active)
            current.definitions_for_pending_recompile.reset();
        if (prepared_generation_) {
            auto& prepared = *prepared_generation_;
            if (&prepared == &current) {
                if (prepared.activation.load(std::memory_order_acquire) != ExecutionGeneration::Activation::active)
                    return prepare_pending_playback(prepared);
                if (auto pending = prepared.prepared_initial_states.take_pending();
                    pending && !prepared.inherited_deferred_requests)
                    owner_.realtime_persisted_state_.publish(std::move(pending));
                // The first selection was private. Publish its reusable
                // output roots into the canonical store on this actor now.
                current.background.reconciliation_required = true;
                prepared_generation_ = nullptr;
            } else if (!current.successor()) {
                auto continued = prepare_playback(current);
                if (continued && continued->status != BackgroundEvaluationStatus::committed) return continued;
                auto successor = prepare_pending_playback(prepared);
                if (successor && successor->status == BackgroundEvaluationStatus::committed && !continued)
                    return continued;
                return successor;
            } else {
                if (current.successor() != &prepared)
                    return std::unexpected("prepared playback does not match the ordered cutover");
                current.background.select_inputs();
                if (current.background.has_selected_inputs()) {
                    auto drained = owner_.evaluate_generation(current, false);
                    if (!drained || drained->status != BackgroundEvaluationStatus::committed) return drained;
                    continue;
                }
                current.background.discard_empty_selection();
                if (!current.background.inputs_closed_and_drained() || !advance_generation())
                    return std::unexpected("prepared cutover could not drain its predecessor");
                if (auto pending = prepared.prepared_initial_states.take_pending();
                    pending && !prepared.inherited_deferred_requests)
                    owner_.realtime_persisted_state_.publish(std::move(pending));
                prepared_generation_ = nullptr;
                continue;
            }
        }
        if (!preparation_queue_.empty()) {
            auto* target = preparation_queue_.front();
            if (target == &current || target->preparation_predecessor == &current) {
                // Consume one finite predecessor prefix before switching the
                // canonical semantic writer to the prepared successor.
                Result caught_up{BackgroundEvaluationResult{}};
                if (target != &current) {
                    if (!current.background_initialized) current.initialize_first_background_generation();
                    caught_up = prepare_playback(current);
                    if (caught_up && caught_up->status != BackgroundEvaluationStatus::committed) return caught_up;
                }
                preparation_queue_.pop_front();
                prepared_generation_ = target;
                auto successor = prepare_pending_playback(*target);
                if (successor && successor->status == BackgroundEvaluationStatus::committed && !caught_up)
                    return caught_up;
                return successor;
            }
        }
        if (!current.background_initialized) {
            current.initialize_first_background_generation();
        }
        if ((requires_prepared_playback(*current.graph)
                || uses_playback_windows(current.graph->background_evaluation_plan))
            && !current.successor()) return prepare_playback(current);
        current.background.select_inputs();
        if ((current.background.reconciliation_required
             || current.background.tick_materialization_required)
            && !current.graph->background_operations.valid()) {
            auto const& plan = current.graph->background_evaluation_plan;
            if (!plan.nodes.empty() || !plan.ports.empty()
                || !plan.storage.ports.empty()) {
                return std::unexpected(
                    "GraphExecutor cannot reconcile a successor with incomplete background operations");
            }
            if (current.background.retired_outputs.empty()
                && current.graph->background_evaluation_plan
                       .tick_sequential_inputs.empty()) {
                // An empty background plan has no materialized bindings to
                // rebind and no producer routes whose drained data could
                // become visible.
                current.background.reconciliation_required = false;
            }
        }
        if (current.background.has_selected_inputs()
            || current.background.reconciliation_required
            || current.background.tick_materialization_required) {
            auto evaluated = owner_.evaluate_generation(
                current, current.successor() == nullptr);
            if (!evaluated
                || evaluated->status != BackgroundEvaluationStatus::committed) {
                return evaluated;
            }
            current.background.reconciliation_required = false;
            current.background.tick_materialization_required = false;
            current.background.materialized_tick_coverage =
                current.background.tick_materialization_demand;
            current.background.retired_outputs.clear();
            current.background.reconciliation_roots = {};
            // A publication concurrent with the pinned prefix advanced the
            // work revision and will schedule another selection. Return after
            // one current-generation transaction so actor control commands
            // cannot be starved by a continuously producing realtime thread.
            if (!current.successor()) return evaluated;
            continue;
        }
        current.background.discard_empty_selection();
        if (!current.successor()) {
            return BackgroundEvaluationResult{};
        }
        if (!current.background.inputs_closed_and_drained()) {
            return std::unexpected(
                "GraphExecutor cutover reached a producer queue that is not closed");
        }
        if (!advance_generation()) {
            return std::unexpected(
                "GraphExecutor could not advance a drained generation cutover");
        }
    }
}

GraphExecutorReclaimedSnapshots
GraphExecutor::reclaim_retired_snapshots_on_background()
{
    auto const states = realtime_persisted_state_.reclaim_returned();
    return {
        .realtime_persisted_states = states,
        .persisted_data = persisted_data_.reclaim_retired(),
        .tick_materializations = tick_materializations_.reclaim_retired(),
    };
}

GraphExecutorReclaimedSnapshots GraphExecutor::reclaim_retired_snapshots()
{
    return background_executor_.reclaim_snapshots();
}

RealtimeProductionFailures
GraphExecutor::realtime_production_failures() const noexcept
{
    return {
        .insufficient_reserve_capacity =
            production_reservation_failed_.load(std::memory_order_acquire),
    };
}

RealtimeCapacityMaintenanceFailures
GraphExecutor::realtime_capacity_maintenance_failures() const noexcept
{
    auto const generic = async_capacity_manager_.failures();
    return {
        .allocation_failed = generic.allocation_failed,
        .unexpected_failure = generic.unexpected_failure,
    };
}

BackgroundExecutionFailures
GraphExecutor::background_execution_failures() const noexcept
{
    return background_executor_.failures();
}

void GraphExecutor::publish_playback_demand(std::array<PlaybackDemand, 2> demand) noexcept
{
    if (last_playback_demand_ == demand) return;
    last_playback_demand_ = demand;
    playback_demand_revision_.fetch_add(1, std::memory_order_acq_rel);
    for (std::size_t index = 0; index < demand.size(); ++index) {
        auto const& source = demand[index];
        auto& target = published_playback_demand_[index];
        target.background_position.store(source.background_position.bits(), std::memory_order_relaxed);
        target.foreground_project_begin.store(source.foreground_project_range.begin.bits(), std::memory_order_relaxed);
        target.frame_count.store(source.foreground_project_range.extent, std::memory_order_relaxed);
        target.paused.store(source.paused, std::memory_order_relaxed);
    }
    playback_demand_revision_.fetch_add(1, std::memory_order_release);
    background_executor_.work_signal().notify_work();
}

std::optional<std::array<GraphExecutor::PlaybackDemand, 2>> GraphExecutor::read_playback_demand() const noexcept
{
    auto const revision = playback_demand_revision_.load(std::memory_order_acquire);
    if (revision & 1) return {};
    std::array<PlaybackDemand, 2> result{};
    for (std::size_t index = 0; index < result.size(); ++index) {
        auto const& source = published_playback_demand_[index];
        result[index] = {
            GlobalIndex::from_bits(source.background_position.load(std::memory_order_relaxed)),
            {GlobalIndex::from_bits(source.foreground_project_begin.load(std::memory_order_relaxed)),
             source.frame_count.load(std::memory_order_relaxed)},
            source.paused.load(std::memory_order_relaxed),
        };
    }
    std::atomic_thread_fence(std::memory_order_acquire);
    if (revision != playback_demand_revision_.load(std::memory_order_relaxed)) return {};
    return result;
}

std::optional<bool> GraphExecutor::playback_activation_pending(ExecutionGeneration const& generation) noexcept
{
    if (accepted_chain_guard_.test_and_set(std::memory_order_acquire)) return std::nullopt;
    auto const steady = generation.realtime_phase.load(std::memory_order_relaxed)
        == CompiledGraphRealtimePhase::steady;
    bool const pending = pending_head_ || (steady && (generation.pending_realtime_code_owner
        || generation.pending_observation_override));
    unlock_accepted_chain();
    return pending;
}

graph_jit::RealtimeRootPlan const* GraphExecutor::early_tick_root(
    ExecutionGeneration const& generation, ExecutionGeneration::RealtimeCode const& code) noexcept
{
    if (generation.realtime_phase.load(std::memory_order_relaxed) == CompiledGraphRealtimePhase::steady)
        return code.graph->root_operations.tick_block.plan.get();
    return generation.graph->root_operations.transition_tick_block.plan.get();
}

bool GraphExecutor::ForegroundPrefix::occupied() const noexcept
{
    return phase_.load(std::memory_order_relaxed) != Phase::idle;
}

bool GraphExecutor::ForegroundPrefix::provisional() const noexcept
{
    return occupied() && mode_ == Mode::provisional;
}

std::size_t GraphExecutor::ForegroundPrefix::limit_frames(std::size_t frames) const noexcept
{
    if (!reservation_) return frames;
    return std::min(frames, current_range().frames - consumed_frames_);
}

void GraphExecutor::ForegroundPrefix::reserve(Reservation reservation, Mode mode) noexcept
{
    IV_ASSERT(!occupied() && reservation.range_count != 0 && reservation.storage[0].frames != 0,
        "foreground prefix reservation requires an idle slot and a nonempty range");
    reservation.reserved_count = reservation.range_count;
    reservation_.emplace(reservation);
    next_range_ = 0;
    consumed_frames_ = 0;
    mode_ = mode;
    phase_.store(Phase::reserved, std::memory_order_release);
}

ProjectPlayback::Block GraphExecutor::ForegroundPrefix::next_block() const noexcept
{
    IV_ASSERT(reservation_ && !provisional(), "foreground range has no committed playback block");
    return current_range().first.after_frames(consumed_frames_);
}

std::optional<GraphExecutor::ForegroundPrefix::Slice>
GraphExecutor::ForegroundPrefix::next_slice(std::size_t frames) const noexcept
{
    if (provisional() || phase_.load(std::memory_order_acquire) != Phase::ready) return {};
    IV_ASSERT(frames != 0 && frames == limit_frames(frames), "slice crosses the foreground prefix boundary");
    return Slice{*reservation_, current_range(), next_block(), consumed_frames_, frames};
}

void GraphExecutor::ForegroundPrefix::consume(Slice const& slice, LiveObservationHandoff& observations) noexcept
{
    IV_ASSERT(phase_.load(std::memory_order_relaxed) == Phase::ready && !provisional()
        && slice.offset == consumed_frames_ && &slice.reservation == &*reservation_,
        "only the next ready foreground slice can be consumed");
    if (!slice.last()) {
        consumed_frames_ += slice.frames;
        return;
    }
    if (++next_range_ == reservation_->range_count) release(next_range_, observations);
    else consumed_frames_ = 0;
}

bool GraphExecutor::ForegroundPrefix::matches(ProjectPlayback::Block const& block) const noexcept
{
    auto const& first = current_range().first;
    return block.state.foreground_running && first.state.running == block.state.running
        && first.state.foreground_playhead == block.state.foreground_playhead
        && first.selection().held_position == block.selection().held_position
        && first.audition == block.audition && first.state.sample_rate == block.state.sample_rate;
}

bool GraphExecutor::ForegroundPrefix::promote(ProjectPlayback::Block const& block) noexcept
{
    IV_ASSERT(provisional(), "only a provisional foreground prefix can be promoted");
    if (!matches(block) || phase_.load(std::memory_order_acquire) != Phase::ready) return false;
    auto next = block;
    for (auto& range : std::span{reservation_->storage}.first(reservation_->range_count)) {
        range.first = next;
        next = next.after_frames(range.frames);
    }
    mode_ = Mode::committed;
    return true;
}

bool GraphExecutor::ForegroundPrefix::request_discard() noexcept
{
    IV_ASSERT(provisional(), "only a provisional foreground prefix can be discarded");
    auto ready = Phase::ready;
    return phase_.compare_exchange_strong(ready, Phase::discard_requested, std::memory_order_acq_rel)
        || ready == Phase::discard_requested;
}

void GraphExecutor::ForegroundPrefix::release_discarded(LiveObservationHandoff& observations) noexcept
{
    if (phase_.load(std::memory_order_acquire) != Phase::discarded) return;
    release(0, observations);
}

void GraphExecutor::ForegroundPrefix::release(std::size_t consumed, LiveObservationHandoff& observations) noexcept
{
    for (auto slot = consumed; slot < reservation_->reserved_count; ++slot) {
        if (auto* frame = reservation_->storage[slot].observations) observations.discard(*frame);
    }
    reservation_.reset();
    phase_.store(Phase::idle, std::memory_order_relaxed);
}

GraphExecutor::ForegroundPrefix::Reservation* GraphExecutor::ForegroundPrefix::claim() noexcept
{
    if (phase_.load(std::memory_order_acquire) != Phase::reserved) return nullptr;
    phase_.store(Phase::executing, std::memory_order_relaxed);
    return &*reservation_;
}

void GraphExecutor::ForegroundPrefix::publish_ready() noexcept
{
    IV_ASSERT(phase_.load(std::memory_order_relaxed) == Phase::executing,
        "only the worker's claimed foreground prefix can become ready");
    phase_.store(Phase::ready, std::memory_order_release);
}

GraphExecutor::ForegroundPrefix::Reservation const* GraphExecutor::ForegroundPrefix::to_discard() const noexcept
{
    return phase_.load(std::memory_order_acquire) == Phase::discard_requested ? &*reservation_ : nullptr;
}

void GraphExecutor::ForegroundPrefix::publish_discarded() noexcept
{
    IV_ASSERT(phase_.load(std::memory_order_relaxed) == Phase::discard_requested,
        "foreground discard requires a request from the device");
    phase_.store(Phase::discarded, std::memory_order_release);
}

void GraphExecutor::prepare_next_playback_slice(
    std::size_t frames, double sample_rate, std::size_t additional_frames) noexcept
{
    if (frames == 0 || foreground_prefix_.occupied() || !realtime_active_) return;
    auto& generation = *realtime_active_;
    auto const* code = generation.realtime_code.load(std::memory_order_acquire);
    if (!graph_jit::has_early_tick(early_tick_root(generation, *code))
        || generation.waiting_for_reset_recordings || !generation.realtime_initialized)
        return;

    // Let pending activations reach the next device boundary before sealing
    // another range for this code and storage.
    if (playback_activation_pending(generation).value_or(true)) return;

    if (auto const* persisted = adopt_playback_state(generation))
        (void)reserve_early_tick_prefix(generation, *persisted, playback_.current_block(sample_rate),
            std::min(frames, generation.graph->specialization.block_size), ForegroundPrefix::Mode::committed,
            additional_frames);
}

bool GraphExecutor::reserve_early_tick_prefix(ExecutionGeneration& generation,
    RealtimePersistedState const& persisted, ProjectPlayback::Block const& first,
    std::size_t count, ForegroundPrefix::Mode mode, std::size_t additional_frames) noexcept
{
    if (foreground_prefix_.occupied() || count == 0 || count > generation.graph->specialization.block_size
        || !playback_.can_reserve(first, mode == ForegroundPrefix::Mode::provisional))
        return false;
    auto& code = *generation.realtime_code.load(std::memory_order_acquire);
    auto const* root = early_tick_root(generation, code);
    if (!graph_jit::has_early_tick(root)
        || !playback_ready(*generation.graph, persisted, PlaybackDemand::from_block(first, count)))
        return false;

    auto& realtime = generation.realtime;
    IV_ASSERT(realtime.at_shared_tick_boundary(), "a new foreground reservation starts at a shared Tick boundary");
    GlobalIndexRange const execution{realtime.next_foreground_tick_index, count};
    auto const* observation_override = generation.active_observation_override.get();
    auto const next = first.after_frames(count);
    auto const frame_limit = graph_jit::independent_early_frame_limit(root);
    auto extra = std::min({additional_frames, generation.graph->specialization.block_size,
        frame_limit - std::min(count, frame_limit)});
    // Recheck the phase after each complete range. The transition can expire
    // at the first range's end, in which case the next uses the steady root.
    if (extra && (generation.realtime_phase.load(std::memory_order_relaxed) == CompiledGraphRealtimePhase::transition
            || count > realtime.deferred_input_lead || extra > realtime.deferred_input_lead
            || (observation_override && !observation_override->state_captures.empty()))) {
        extra = 0;
    }
    if (extra && extra > realtime.deferred_input_lead - count) {
        // Early Tick can resolve its own requests between ranges. A live
        // callback that has yet to run cannot supply the second range.
        auto const& evaluation = generation.graph->background_evaluation_plan;
        auto const& slots = graph_jit::tick_invocation_slots(*root, graph_jit::TickRootPart::foreground);
        auto const bindings = std::span{evaluation.tick_runtime.random_access_sample_inputs};
        auto const has_live_deferred_input = std::ranges::any_of(slots.random_access_samples,
            [&](auto range) {
                return std::ranges::any_of(bindings.subspan(range.begin, range.count),
                    [&](auto const& binding) { return evaluation.ports[binding.port].deferred_tick_lead != 0; });
            });
        if (has_live_deferred_input || persisted.inherited_deferred_materialization()) extra = 0;
    }
    if (extra) {
        auto const requirements = realtime.tick_invocation.producer_requirements();
        auto const enough_recording_blocks = std::ranges::all_of(
            std::views::iota(std::size_t{0}, requirements.size()), [&](auto index) {
                return realtime.producer_reserves[index]->ready_block_count() / maximum_prepared_ranges
                    >= requirements[index].maximum_blocks_per_callback;
            });
        if (!enough_recording_blocks) extra = 0;
    }
    // Provisional startup can be discarded on a paused seek. Its requests
    // stay unpublished until the device commits the prefix.
    auto const publish_early_requests = mode == ForegroundPrefix::Mode::committed;
    if (!realtime.begin_deferred_input_callback(
            persisted, {execution.begin, count + extra}, publish_early_requests, execution.end())) {
        if (!extra || !realtime.begin_deferred_input_callback(persisted, execution, publish_early_requests)) return false;
        extra = 0;
    }
    update_live_control_targets(generation, code);
    ForegroundPrefix::Reservation reservation{generation, code, *root, persisted, publish_early_requests};
    auto admit = [&](ProjectPlayback::Block block, std::size_t frames, GlobalIndex execution_begin) {
        auto* observations = begin_observation_frame(generation, code, block.state.foreground_playhead, frames);
        if (observations) {
            observations->measure_capture = measure_observation_capture_;
            if (observation_override) observations->capture_slots = &observation_override->capture_slots;
        }
        auto const index = reservation.range_count++;
        reservation.storage[index] = {block, frames, execution_begin, observations,
            code.early_tick_transfers[index].view(*root), &realtime.early_recordings[index]};
    };
    admit(first, count, execution.begin);
    if (extra) admit(next, extra, execution.end());
    foreground_prefix_.reserve(reservation, mode);
    background_executor_.work_signal().notify_work();
    return true;
}

bool GraphExecutor::keep_provisional_prefix(ProjectPlayback::Block const& current,
    ProjectPlayback::Block const& candidate) noexcept
{
    auto const pending = playback_activation_pending(*realtime_active_).value_or(false);
    if (!pending && foreground_prefix_.promote(candidate)) return false;
    if ((pending || (candidate.state.applied_command != current.state.applied_command
            && !foreground_prefix_.matches(candidate))) && foreground_prefix_.request_discard())
        background_executor_.work_signal().notify_work();
    return true;
}

bool GraphExecutor::discard_provisional_prefix_on_worker() noexcept
{
    auto const* prefix = foreground_prefix_.to_discard();
    if (!prefix) return true;
    // Cold submissions can wait on this worker. Retry on a later device
    // pass if one is constructing or inspecting migration state.
    std::unique_lock submission{generation_submission_mutex_, std::try_to_lock};
    if (!submission.owns_lock() || accepted_chain_guard_.test_and_set(std::memory_order_acquire)) return true;
    struct Unlock {
        GraphExecutor& executor;
        ~Unlock() { executor.unlock_accepted_chain(); }
    } unlock{*this};

    auto& generation = prefix->generation;
    IV_ASSERT(generation.fresh_for_preroll, "only the unplayed startup can be restored");
    prefix->code.early_tick_cursor.start_from_committed_position();
    auto& realtime = generation.realtime;
    realtime.next_early_tick_index = realtime.next_foreground_tick_index;
    for (auto const& range : prefix->ranges()) range.recordings->discard();
    realtime.early_input_preview.reset();
    realtime.tick_invocation.discard_unpublished_startup();
    if (realtime.deferred_inputs) realtime.deferred_inputs->discard_unpublished_startup();
    generation.realtime_initialized = false;
    try {
        realtime.storage.release();
        realtime.storage.destroy_constructed_states();
        std::ranges::fill(realtime.storage.buffer(), std::byte{});
        generation.initialize_first_generation();
        for (auto const& [id, value] : generation.manual_control_targets)
            (void)write_manual_control_target(*generation.graph, realtime.storage, id, value);
    } catch (std::exception const& e) {
        std::fprintf(stderr, "could not restore fresh Tick state after a paused seek: %s\n", e.what());
    } catch (...) {
        std::fprintf(stderr, "could not restore fresh Tick state after a paused seek\n");
    }
    auto const restored = generation.realtime_initialized;
    foreground_prefix_.publish_discarded();
    return restored;
}

std::unique_ptr<RealtimePersistedState> GraphExecutor::prepare_early_tick_inputs(
    ForegroundPrefix::Reservation const& prefix, ForegroundPrefix::Range const& range)
{
    auto& generation = prefix.generation;
    auto& background = generation.background;
    if (!generation.background_initialized)
        throw std::logic_error("early Tick tap preparation needs initialized Tock state");
    auto const& graph = *generation.graph;
    GlobalIndexRange const execution{range.execution_begin, range.frames};
    auto roots = background.reconciliation_required ? background.reconciliation_roots : CoveragePropagationRequest{};
    if (auto const* requests = generation.realtime.deferred_inputs.get()) {
        requests->for_each_pending_request([&](TickInputRequest const& request) {
            auto const due = request.due_range();
            if (due.begin.signed_distance_to(execution.end()) <= 0
                || execution.begin.signed_distance_to(due.end()) <= 0) return;
            auto found = std::ranges::find(roots.input_demands, request.port, &InputCoverageRequest::port);
            if (found == roots.input_demands.end()) {
                roots.input_demands.push_back({.port = request.port});
                found = std::prev(roots.input_demands.end());
            }
            found->sample_positions.include(request.positions);
        });
    }
    auto const demand = PlaybackDemand::from_block(range.first, range.frames);
    IndexCoverage playback;
    playback.include({demand.background_position, demand.paused ? 1 : range.frames});
    append_tick_materialization_demands(graph.background_evaluation_plan, playback, roots);
    // An open frame belongs only to this prefix. Use a private coverage
    // candidate and leave the canonical selection and ticket unchanged.
    auto coverage = background.coverage;
    BackgroundEvaluationTransaction transaction{graph, background.tock_states, coverage,
        background.propagation, persisted_data_, tick_materializations_,
        {.roots = std::move(roots), .prepare_only = true,
            .reusable_data = &prefix.inputs.data(),
            .reusable_materialization = &prefix.inputs.materialization(),
            .reconstruction_graph = generation.graph}};
    auto result = transaction.execute();
    if (!result) throw std::runtime_error(result.error());
    if (result->status != BackgroundEvaluationStatus::committed
        || !result->prepared_data || !result->prepared_materialization)
        throw std::runtime_error("early Tick tap preparation did not produce a coherent view");
    auto selection = RealtimePersistedState::prepare_owned(graph.project_generation,
        std::move(result->prepared_data), std::move(result->prepared_materialization));
    if (auto leased = selection->select_payload(graph.background_evaluation_plan, persisted_data_, playback); !leased)
        throw std::runtime_error(leased.error());
    return selection;
}

void GraphExecutor::run_early_tick_prefix() noexcept
{
    auto* prefix = foreground_prefix_.claim();
    if (!prefix) return;
    auto& realtime = prefix->generation.realtime;
    realtime.early_input_preview.reset();
    auto const* slots = &graph_jit::tick_invocation_slots(prefix->root, graph_jit::TickRootPart::early);
    for (std::size_t index = 0; index < prefix->range_count; ++index) {
        auto& range = prefix->storage[index];
        IV_ASSERT(realtime.next_early_tick_index == range.execution_begin,
            "early Tick must execute the next admitted range");
        auto* requests = realtime.deferred_inputs.get();
        if (index != 0) {
            auto const block = PlaybackDemand::from_block(range.first, range.frames);
            auto const submission_failed = requests && requests->submission_failed();
            auto const needs_taps = requests
                && requests->open_has_due_before(range.execution_begin.advanced_by(range.frames));
            auto const needs_tock_inputs = !playback_ready(*prefix->generation.graph, prefix->inputs, block);
            if (!submission_failed && (needs_taps || needs_tock_inputs)) {
                try {
                    realtime.early_input_preview = prepare_early_tick_inputs(*prefix, range);
                    range.prepared_inputs = realtime.early_input_preview.get();
                } catch (std::exception const& error) {
                    std::fprintf(stderr, "early Tick input preparation failed: %s\n", error.what());
                } catch (...) {
                    std::fprintf(stderr, "early Tick input preparation failed\n");
                }
            }
            if (submission_failed || ((needs_taps || needs_tock_inputs) && !range.prepared_inputs)) {
                prefix->range_count = index;
                if (requests) requests->restrict_open_callback(prefix->execution_range());
                break;
            }
        }
        if (requests)
            realtime.tick_invocation.bind_deferred_input_requests(*requests, range.execution_begin, slots);
        auto const position = range.first.state.foreground_playhead;
        {
            auto const& inputs = range.prepared_inputs ? *range.prepared_inputs : prefix->inputs;
            TickInvocationFrame invocation{inputs, realtime.tick_invocation,
                position, range.frames, range.first.selection(), true, slots, range.recordings};
            auto call = invocation.call();
            call.observations = range.observations;
            graph_jit::execute_early_tick_root(prefix->root,
                realtime.storage.buffer().data(), &call, position, range.frames, prefix->code.early_tick_cursor,
                range.transfer);
        }
        realtime.next_early_tick_index = range.execution_begin.advanced_by(range.frames);
    }
    if (prefix->publish_early_requests && realtime.deferred_inputs)
        publish_deferred_input_requests(*realtime.deferred_inputs);
    foreground_prefix_.publish_ready();
}

void GraphExecutor::publish_deferred_input_requests(DeferredTickInputRequests& requests) noexcept
{
    auto const submitted = requests.publish_callback();
    if (requests.submission_failed())
        production_reservation_failed_.store(true, std::memory_order_release);
    if (submitted) background_executor_.work_signal().notify_work();
}

void GraphExecutor::render_foreground_prefix(std::size_t frames, PlaybackRenderSlice* profile)
{
    auto const slice = foreground_prefix_.next_slice(frames);
    auto const block = slice ? slice->block : foreground_prefix_.next_block();
    auto const& reservation = foreground_prefix_.reservation();
    if (profile) {
        *profile = {.execution_generation = reservation.generation.graph->project_generation,
            .foreground_sample = block.state.foreground_playhead, .segment = block.state.segment,
            .code_publication = reservation.code.publication_id};
    }
    if (!slice) {
        record_playback_underrun(reservation.generation);
        return;
    }
    auto const& inputs = slice->range.prepared_inputs ? *slice->range.prepared_inputs : reservation.inputs;
    auto const rendered = execute_tick_block(reservation.generation, inputs,
        slice->block.state.foreground_playhead, slice->frames, slice->block.selection(), true, profile, &*slice);
    IV_ASSERT(rendered, "an admitted foreground slice must execute");
    if (profile) profile->rendered = rendered;
    if (slice->last()) slice->range.recordings->publish();
    playback_.end_block(slice->block, slice->frames);
    foreground_prefix_.consume(*slice, observations_);
}

void GraphExecutor::render_block(std::size_t frames, double sample_rate, PlaybackRenderSlice* profile,
    bool start_early_prefix, std::size_t additional_frames)
{
    IV_ASSERT(frames == playback_render_frames(frames), "device render crosses the foreground prefix boundary");
    foreground_prefix_.release_discarded(observations_);
    auto const candidate = playback_.begin_block(sample_rate);
    auto applied = playback_.current_block(sample_rate);
    if (foreground_prefix_.provisional() && keep_provisional_prefix(applied, candidate)) {
        if (profile) *profile = {.execution_generation = foreground_prefix_.reservation().generation.graph->project_generation,
            .foreground_sample = applied.state.foreground_playhead, .segment = applied.state.segment};
        return;
    }
    if (foreground_prefix_.occupied()) applied = foreground_prefix_.next_block();

    bool const pending = applied.state.applied_command != candidate.state.applied_command;
    auto const applied_demand = PlaybackDemand::from_block(applied, frames);
    auto candidate_demand = pending ? PlaybackDemand::from_block(candidate, frames) : PlaybackDemand{};
    if (auto const* active = realtime_active_; !pending && !applied.state.foreground_running
        && active && active->fresh_for_preroll
        && graph_jit::has_early_tick(early_tick_root(*active, *active->realtime_code.load(std::memory_order_acquire)))) {
        candidate_demand = PlaybackDemand::from_block(applied.playing_from_start(), active->graph->specialization.block_size);
    }
    publish_playback_demand({applied_demand, candidate_demand});
    if (foreground_prefix_.occupied()) {
        render_foreground_prefix(frames, profile);
        return;
    }

    RealtimePersistedState const* persisted = nullptr;
    bool can_apply = false;
    bool reset_playhead = false;
    (void)activate_pending_at(applied_demand, pending ? &candidate_demand : nullptr,
        &persisted, &can_apply, &reset_playhead);
    if (!realtime_active_) return;
    if (reset_playhead) applied = playback_.current_block(sample_rate);
    auto& generation = *realtime_active_;
    if (profile) {
        *profile = {.execution_generation = generation.graph->project_generation,
            .foreground_sample = applied.state.foreground_playhead, .segment = applied.state.segment};
    }
    if (!generation.realtime_initialized) return;
    if (!persisted || generation.waiting_for_reset_recordings) {
        persisted = adopt_playback_state(generation);
        if (!persisted) {
            auto const& code = *generation.realtime_code.load(std::memory_order_acquire);
            if (profile) profile->code_publication = code.publication_id;
            if (!applied.state.foreground_running) {
                if (auto* frame = begin_observation_frame(generation, code, applied.state.foreground_playhead, 0))
                    observations_.publish(*frame);
            }
            return;
        }
        can_apply = !reset_playhead && pending
            && (!candidate.state.foreground_running
            || playback_ready(*generation.graph, *persisted, candidate_demand));
    }
    auto const& selected = can_apply ? candidate : applied;
    if (!selected.state.foreground_running) {
        auto const& code = *generation.realtime_code.load(std::memory_order_acquire);
        if (profile) {
            profile->code_publication = code.publication_id;
            profile->foreground_sample = selected.state.foreground_playhead;
            profile->segment = selected.state.segment;
        }
        if (auto* frame = begin_observation_frame(generation, code, selected.state.foreground_playhead, 0))
            observations_.publish(*frame);
        if (can_apply) playback_.end_block(selected, 0);
        if (start_early_prefix && generation.fresh_for_preroll
            && !playback_activation_pending(generation).value_or(true))
            (void)reserve_early_tick_prefix(generation, *persisted, selected.playing_from_start(), frames,
                ForegroundPrefix::Mode::provisional, additional_frames);
        return;
    }
    // An already running device request can render a complete block when
    // there is no reservation to consume. This lets edits and seeks land
    // without spending a device request waiting for a newly queued callback.
    // Initial playback and reset still wait for their early work.
    auto const needs_preroll = generation.fresh_for_preroll || !applied.state.foreground_running;
    if (start_early_prefix && needs_preroll && reserve_early_tick_prefix(generation, *persisted, selected, frames,
            ForegroundPrefix::Mode::committed, additional_frames)) {
        render_foreground_prefix(frames, profile);
        return;
    }
    auto const can_execute = can_apply || playback_ready(*generation.graph, *persisted, applied_demand);
    if (profile) {
        profile->foreground_sample = selected.state.foreground_playhead;
        profile->segment = selected.state.segment;
    }
    auto const rendered = execute_tick_block(generation, *persisted, selected.state.foreground_playhead, frames,
        selected.selection(), can_execute, profile);
    if (profile) profile->rendered = rendered;
    if (rendered) playback_.end_block(selected, frames);
}

void GraphExecutor::tick_block(GlobalIndex sample_index, std::size_t block_size)
{
    if (foreground_prefix_.occupied())
        throw std::logic_error("direct Tick cannot overtake a sealed foreground prefix");
    auto& generation = realtime_execution_generation();
    if (!generation.realtime_initialized)
        throw std::logic_error("direct Tick requires initialized realtime storage");
    if (uses_playback_windows(generation.graph->background_evaluation_plan)) {
        requested_playback_index_.store(sample_index.bits(), std::memory_order_release);
        publish_playback_demand({});
        background_executor_.work_signal().notify_work();
    }
    auto const* persisted = adopt_playback_state(generation);
    if (!persisted && generation.waiting_for_reset_recordings) return;
    if (!persisted) throw std::logic_error("GraphExecutor has no compatible realtime persisted state");
    auto const ready = generation.graph->background_evaluation_plan.tick_sequential_inputs.empty()
        || persisted->prepares({sample_index, block_size});
    execute_tick_block(generation, *persisted, sample_index, block_size, {}, ready);
}

LiveObservationFrame* GraphExecutor::begin_observation_frame(
    ExecutionGeneration const& generation, ExecutionGeneration::RealtimeCode const& code,
    GlobalIndex sample_index, std::size_t block_size) noexcept
{
    auto const* observation_override = generation.active_observation_override.get();
    auto const& plan = observation_override ? observation_override->plan : code.graph->observations;
    auto const publication = observation_override ? observation_override->publication_id : code.publication_id;
    auto const held_position = block_size == 0 ? std::optional{sample_index} : std::nullopt;
    auto const same_hold = held_position && held_position == held_observation_position_;
    held_observation_position_ = held_position;
    auto const changed = last_observation_publication_ != publication;
    if (!changed && (plan.probes.empty() || same_hold)) return nullptr;
    if (changed) {
        last_observation_publication_ = publication;
        ++observation_activation_;
    }
    // Code can be prepared in a different order from activation while a
    // successor waits for background data. Stamp the actual realtime order.
    auto& frame = observations_.begin(plan, observation_activation_,
        generation.graph->project_generation, sample_index, block_size);
    frame.configured_generation = code.graph->configured_generation.value_or(generation.graph->project_generation);
    return &frame;
}

void GraphExecutor::update_live_control_targets(ExecutionGeneration& generation,
    ExecutionGeneration::RealtimeCode& code) noexcept
{
    auto* const storage_base = generation.realtime.storage.buffer().data();
    for (auto& live : code.live_targets) {
        auto const completion = live.target->completion_sequence.load(std::memory_order_acquire);
        if (live.target->open_gestures.load(std::memory_order_acquire) == 0
            && completion == live.observed_completion) continue;
        std::atomic_ref<std::uint32_t>(*reinterpret_cast<std::uint32_t*>(
            storage_base + live.target_storage_offset))
            .store(live.target->target_bits.load(std::memory_order_relaxed),
                std::memory_order_relaxed);
        live.observed_completion = completion;
    }
}

void GraphExecutor::record_playback_underrun(ExecutionGeneration const& generation) noexcept
{
    if (generation.realtime.deferred_inputs) background_executor_.work_signal().notify_work();
    playback_underrun_blocks_.fetch_add(1, std::memory_order_relaxed);
}

bool GraphExecutor::execute_tick_block(ExecutionGeneration& generation, RealtimePersistedState const& persisted,
    GlobalIndex sample_index, std::size_t block_size, TickPlaybackSelection selection, bool ready,
    PlaybackRenderSlice* profile, ForegroundPrefix::Slice const* slice)
{
    if (block_size == 0 || block_size > generation.graph->specialization.block_size)
        throw std::invalid_argument("GraphExecutor tick block size is outside the compiled specialization");

    auto& code = slice ? slice->reservation.code : *generation.realtime_code.load(std::memory_order_acquire);
    if (profile) profile->code_publication = code.publication_id;
    auto const* observation_override = generation.active_observation_override.get();
    auto& realtime = generation.realtime;
    auto* const requests = realtime.deferred_inputs.get();
    auto const execution = slice ? slice->execution_range()
        : GlobalIndexRange{realtime.next_foreground_tick_index, block_size};
    auto const finish_prefix = !slice || slice->last();

    if (!slice && ready) {
        IV_ASSERT(realtime.at_shared_tick_boundary(), "complete Tick must start at a shared boundary");
        ready = realtime.begin_deferred_input_callback(persisted, execution);
    }
    if (!ready) {
        record_playback_underrun(generation);
        // Activation and unavailability must reach observers even when no
        // DSP callback can run for this playback window.
        if (auto* frame = begin_observation_frame(generation, code, sample_index, block_size))
            observations_.publish(*frame);
        return false;
    }
    if (slice) {
        IV_ASSERT(realtime.next_foreground_tick_index == execution.begin
            && execution.end().signed_distance_to(realtime.next_early_tick_index) >= 0,
            "foreground slice must consume the next range already executed by early Tick");
        if (requests && slice->begins_prefix() && slice->reservation.publish_early_requests) {
            auto const opened = requests->begin_callback(slice->reservation.execution_range());
            IV_ASSERT(opened, "foreground Tick must have its deferred input frame reserved");
        }
    }
    generation.update_realtime_phase();
    // A reservation already selected the control targets for both roots.
    // Changes received while it is sealed belong to the next range.
    auto* const storage_base = realtime.storage.buffer().data();
    if (!slice) update_live_control_targets(generation, code);
    auto const* slots = slice
        ? &graph_jit::tick_invocation_slots(slice->reservation.root, graph_jit::TickRootPart::foreground) : nullptr;
    if (requests) realtime.tick_invocation.bind_deferred_input_requests(*requests, execution.begin, slots);
    TickInvocationFrame invocation{
        persisted, realtime.tick_invocation, sample_index, block_size, selection, finish_prefix, slots};
    auto call = invocation.call();
    call.observations = slice ? slice->range.observations
        : begin_observation_frame(generation, code, sample_index, block_size);
    if (call.observations) call.observations->measure_capture = measure_observation_capture_;
    if (call.observations && observation_override)
        call.observations->capture_slots = &observation_override->capture_slots;

    if (slice) {
        auto const* root = &slice->reservation.root;
        if (profile) profile->transition_tick = root == generation.graph->root_operations.transition_tick_block.plan.get();
        graph_jit::execute_foreground_tick_root(root, storage_base, &call, sample_index, block_size,
            slice->range.transfer);
    } else {
        auto const transition = generation.realtime_phase.load(std::memory_order_relaxed)
            == CompiledGraphRealtimePhase::transition;
        if (profile) profile->transition_tick = transition;
        auto const& tick = transition ? generation.graph->root_operations.transition_tick_block
            : code.graph->root_operations.tick_block;
        if (!tick) throw std::logic_error("GraphExecutor active realtime realization has no root operation");
        code.early_tick_cursor.start_from_committed_position();
        tick(storage_base, &call, sample_index, block_size);
    }
    if (requests) {
        if (!slice || slice->ends_prefix()) publish_deferred_input_requests(*requests);
        requests->release_rendered(execution.end());
    }
    realtime.next_foreground_tick_index = execution.end();
    if (!slice) realtime.next_early_tick_index = execution.end();
    if (auto* frame = call.observations; finish_prefix && frame) {
        frame->capture_slots = nullptr;
        if (observation_override) {
            auto const started = frame->measure_capture ? std::chrono::steady_clock::now()
                : std::chrono::steady_clock::time_point{};
            for (auto const& [slot, offset] : observation_override->state_captures) {
                auto& value = frame->values[slot];
                value.operation->capture_state(value.value, storage_base + offset);
            }
            if (frame->measure_capture && !observation_override->state_captures.empty())
                frame->capture_ns += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now() - started).count());
        }
        observations_.publish(*frame);
    }
    generation.update_realtime_phase(block_size);
    generation.fresh_for_preroll = false;
    return true;
}

} // namespace iv

namespace iv {
void GraphExecutor::handle_observation_collect(ObservationCollectRequest& request)
{
    request.handled = true;
    background_executor_.queue_windows(request.windows);
    request.execution_data_version = execution_data_version_.load(std::memory_order_acquire);
    if (auto const* frame = observations_.collect()) request.frame = *frame;
}

void GraphExecutor::BackgroundExecutor::queue_windows(
    std::span<std::shared_ptr<ObservationWindowQuery> const> queries)
{
    if (queries.empty()) return;
    {
        std::lock_guard lock{commands_mutex_};
        std::erase_if(observation_windows_, [](auto const& window) {
            return window.query->canceled.load(std::memory_order_acquire);
        });
        // A visible query can run between worker passes once the work already
        // announced at admission has been handled. New work can keep arriving.
        auto const work_revision = work_signal_.work_revision();
        for (auto const& query : queries) {
            if (query->complete.load(std::memory_order_acquire)) continue;
            if (stopping_ || observation_windows_.size() >= maximum_observation_windows) {
                query->result.status = ObservationWindowResult::Status::failed;
                query->result.error = "background observation queue is full or stopped";
                query->complete.store(true, std::memory_order_release);
            } else observation_windows_.push_back({query, work_revision});
        }
    }
    work_signal_.notify_control();
}

void GraphExecutor::BackgroundExecutor::process_event_windows(
    ExecutionGeneration& current, ObservationWindowQuery& query, std::uint64_t work_revision)
{
    auto const& graph = *current.graph;
    auto const& plan = graph.background_evaluation_plan;
    std::vector<std::shared_ptr<ObservationWindowQuery>> pending;
    pending.reserve(31);
    std::vector<ObservationWindowQuery*> batch;
    batch.reserve(32);
    batch.push_back(&query);
    {
        std::scoped_lock lock(commands_mutex_);
        for (auto it = observation_windows_.begin(); it != observation_windows_.end() && pending.size() < 31;) {
            auto const& next = *it->query;
            if (it->work_revision <= work_revision
                && !next.canceled.load(std::memory_order_acquire) && next.port.port_kind == PortKind::event
                && next.kind == ObservationSourceKind::input
                && next.configured_generation == query.configured_generation
                && next.execution_generation == query.execution_generation
                && next.window.begin == query.window.begin && next.window.length == query.window.length) {
                pending.push_back(std::move(it->query));
                it = observation_windows_.erase(it);
            } else ++it;
        }
    }
    for (auto const& item : pending) batch.push_back(item.get());
    try {
        CoveragePropagationRequest roots;
        std::vector<BeatGridObservation> grids;
        auto const mark_share = std::size_t{4096} / batch.size();
        for (auto* item : batch) {
            auto& result = item->result;
            result.configured_generation = item->configured_generation;
            result.data_version = owner_.execution_data_version_.load(std::memory_order_acquire);
            auto const* input = observation_public_event_coverage_input(graph, item->port);
            if (!input || input->type != EventTypeId::beat || !input->reconstructible || !item->window.max_depth) {
                result.status = ObservationWindowResult::Status::unavailable;
                continue;
            }
            result.execution_generation = graph.project_generation;
            result.sample_rate = graph.specialization.sample_rate;
            grids.emplace_back(*item, *input, plan, std::min(mark_share, item->window.points));
            for (auto const& source : input->sources) {
                auto const node = plan.ports[source.output].node;
                if (!std::ranges::contains(roots.forward_nodes, node)) roots.forward_nodes.push_back(node);
            }
        }
        if (!grids.empty()) {
            BackgroundEvaluationTransaction transaction{graph, current.background.tock_states,
                current.background.coverage, current.background.propagation, owner_.persisted_data_,
                BackgroundTransactionInputs{.roots = std::move(roots), .projection = {
                    .data = &grids,
                    .project = +[](void* data, graph_jit::BackgroundEvaluationPlan const&,
                        PreparedCoveragePropagation const&, BackgroundStorageRealization const& storage,
                        BackgroundEvaluationCallFrame const& frame, PersistedDataVersion version) {
                        for (auto& grid : *static_cast<std::vector<BeatGridObservation>*>(data))
                            grid.project(storage, frame, version);
                    },
                    .select_demands = +[](void* data, BackgroundDemandSelection const& candidate,
                        CoveragePropagationRequest& roots, PersistedDataVersion) {
                        auto& grids = *static_cast<std::vector<BeatGridObservation>*>(data);
                        auto const share = std::size_t{8192} / grids.size();
                        for (auto& grid : grids) grid.select(candidate, roots, share, share);
                    }},
                    .retain_generated_outputs = false,
                    .maximum_materialized_sample_bytes = 16 * 1024 * 1024,
                    .reconstruction_graph = current.graph}};
            auto const evaluated = transaction.execute();
            if (!evaluated) throw std::runtime_error(evaluated.error());
            if (evaluated->status != BackgroundEvaluationStatus::committed)
                throw std::runtime_error("event observation snapshot changed before commit");
        }
        for (auto* item : batch)
            if (item->result.status == ObservationWindowResult::Status::pending_execution)
                item->result.status = ObservationWindowResult::Status::ready;
    } catch (std::exception const& error) {
        for (auto* item : batch) {
            item->result.events.clear();
            item->result.beat_runs.clear();
            item->result.error = error.what();
            item->result.status = ObservationWindowResult::Status::failed;
        }
    } catch (...) {
        for (auto* item : batch) {
            item->result.events.clear();
            item->result.beat_runs.clear();
            item->result.error = "background event observation failed";
            item->result.status = ObservationWindowResult::Status::failed;
        }
    }
    for (auto* item : batch) item->complete.store(true, std::memory_order_release);
}

void GraphExecutor::BackgroundExecutor::process_window(
    ObservationWindowQuery& query, std::uint64_t work_revision) noexcept
{
    auto& result = query.result;
    result.configured_generation = query.configured_generation;
    result.data_version = owner_.execution_data_version_.load(std::memory_order_acquire);
    try {
        (void)owner_.reclaim_retired_snapshots_on_background();
        auto* current = generation_chain_.get();
        auto const recorded_events = query.port.port_kind == PortKind::event && query.kind == ObservationSourceKind::output;
        if (!current || !current->background_initialized
            || (!recorded_events && (prepared_generation_ || !preparation_queue_.empty()
                || current->background.has_selected_inputs()
                || current->background.reconciliation_required || current->background.tick_materialization_required))
            || current->graph->configured_generation.value_or(current->graph->project_generation) != query.configured_generation
            || (query.execution_generation && current->graph->project_generation != query.execution_generation)
            || !owner_.published_has_active_generation_.load(std::memory_order_acquire)
            || owner_.published_active_generation_.load(std::memory_order_acquire) != query.configured_generation) {
            query.complete.store(true, std::memory_order_release);
            return;
        }
        if (!query.window.length || (!recorded_events && !query.window.points)
            || query.window.points > maximum_observation_window_points)
            throw std::invalid_argument("invalid background observation window");
        auto const& graph = *current->graph;
        auto const& plan = graph.background_evaluation_plan;
        if (query.port.port_kind == PortKind::event) {
            if (query.kind == ObservationSourceKind::input) {
                process_event_windows(*current, query, work_revision);
                return;
            }
            auto const storage = recorded_event_window_storage(plan, query.port);
            if (storage) {
                auto const output = owner_.persisted_data_.resolve_output(
                    persisted_output_id(plan, *storage, graph.project_generation));
                auto reader = owner_.persisted_data_.register_reader();
                auto snapshot = reader.pin();
                auto const version = snapshot->version();
                result.semantic_version = version.semantic;
                result.execution_generation = graph.project_generation;
                result.sample_rate = graph.specialization.sample_rate;
                auto const type = plan.storage.ports[*storage].event_type;
                auto const timeline = snapshot->event_timeline(output, type);
                if (query.window.points) {
                    if (type != EventTypeId::trigger) throw std::invalid_argument("trigger bins require recorded triggers");
                    project_recorded_trigger_bins(query, timeline);
                } else project_recorded_event_timestamps(query, timeline);
                result.status = ObservationWindowResult::Status::ready;
            } else {
                result.status = ObservationWindowResult::Status::unavailable;
            }
            query.complete.store(true, std::memory_order_release);
            return;
        }
        auto const observing_input = query.kind == ObservationSourceKind::input;
        auto const input_port = observing_input ? observation_input_window_port(graph, query.port) : std::nullopt;
        auto const* public_input = observing_input ? observation_public_coverage_input(graph, query.port) : nullptr;
        auto found = observing_input ? (input_port ? plan.ports.begin() + *input_port : plan.ports.end())
            : std::ranges::find_if(plan.ports, [&](auto const& port) {
                return port.direction == graph_jit::PortDirection::output && port.configured_port == query.port;
            });
        auto const port_readable = public_input
            ? public_input->reconstructible && query.channel < channel_count(public_input->layout)
            : found != plan.ports.end() && found->kind == PortKind::sample
                && found->continuous_geometry.value_type == ContinuousValueTypeId::sample
                && (observing_input || found->authored_tock_output || found->persisted_tick_output)
                && query.channel < channel_count(found->sample_layout);
        if (!port_readable || !query.operation || !query.operation->capture_point) {
            result.status = ObservationWindowResult::Status::unavailable;
            query.complete.store(true, std::memory_order_release);
            return;
        }
        auto const port = static_cast<graph_jit::BackgroundPortIndex>(found - plan.ports.begin());
        auto const pace = public_input ? public_input->pace_exponent : found->absolute_pace_exponent;
        std::vector<ObservationOutputSource> output_sources;
        for (auto const source : query.output_sources) {
            NodeBundlePortId const candidate{source.bundle, PortKind::sample, source.port};
            auto const output = std::ranges::find_if(plan.ports, [&](auto const& item) {
                return item.direction == graph_jit::PortDirection::output && item.configured_port == candidate;
            });
            if (output == plan.ports.end() || output->continuous_geometry.value_type != ContinuousValueTypeId::sample
                || (!output->authored_tock_output && !output->persisted_tick_output)
                || output->absolute_pace_exponent != pace || source.channel >= channel_count(output->sample_layout)) {
                result.status = ObservationWindowResult::Status::unavailable;
                query.complete.store(true, std::memory_order_release);
                return;
            }
            output_sources.push_back({static_cast<graph_jit::BackgroundPortIndex>(output - plan.ports.begin()), source.channel});
        }
        result.execution_generation = graph.project_generation;
        result.sample_rate = graph.specialization.sample_rate;
        result.pace_exponent = pace;
        if (public_input && public_input->projections.empty()) {
            auto reader = owner_.persisted_data_.register_reader();
            auto const version = reader.pin()->version();
            result.semantic_version = version.semantic;
            result.status = ObservationWindowResult::Status::ready;
            query.complete.store(true, std::memory_order_release);
            return;
        }
        auto lattice = FractionalGlobalIndexRange::from_global_range({query.window.begin, query.window.length})
            .try_project_onto_lattice(pace);
        if (!lattice) throw std::invalid_argument("observation window cannot be represented on the port lattice");
        GlobalIndexRange window{GlobalIndex::from_bits(lattice->begin_index_bits), lattice->count};
        auto positions = observation_window_positions(window, query.window.points);
        auto const cacheable = output_sources.empty() && (public_input
            ? std::ranges::all_of(public_input->projections, [&](auto const& projection) {
                return std::ranges::all_of(projection.sources, [&](auto const& source) {
                    return plan.ports[source.output].authored_tock_output;
                });
            }) : !observing_input && found->authored_tock_output);
        auto const matches_source = [&](CachedObservationWindow const& previous) {
            return previous.port == query.port && previous.kind == query.kind
                && previous.channel == query.channel && previous.operation == query.operation;
        };
        std::vector<CachedObservationWindow const*> previous;
        if (cacheable) {
            for (auto const& cached : sampled_windows_)
                if (matches_source(cached)) previous.push_back(&cached);
        }
        BackgroundSampleDemand demand;
        if (!cacheable) demand.include_ordered_positions(positions);
        struct Projection {
            ObservationWindowQuery& query;
            graph_jit::BackgroundPortIndex port;
            graph_jit::PublicCoverageInputView const* public_input;
            GlobalIndexRange window;
            std::span<GlobalIndex const> positions;
            std::span<ObservationOutputSource const> output_sources;
            std::span<CachedObservationWindow const* const> previous;
            ObservationWindowReuse reuse;
            PersistedDataVersion reuse_version;
        } projection{query, port, public_input, window, positions, output_sources, previous, {}, {}};
        CoveragePropagationRequest roots;
        // Forward metadata is semantic, independent of what previous playback
        // happened to materialize. The ordinary transaction discovers dependencies.
        if (!output_sources.empty()) {
            for (auto const source : output_sources) {
                if (std::ranges::contains(roots.output_demands, source.port, &OutputCoverageRequest::port)) continue;
                roots.output_demands.push_back({.port = source.port, .sample_positions = demand});
                auto const node = plan.ports[source.port].node;
                if (!std::ranges::contains(roots.forward_nodes, node)) roots.forward_nodes.push_back(node);
            }
        } else if (public_input) {
            for (auto const& projection : public_input->projections) {
                for (auto const& source : projection.sources) {
                    auto const node = plan.ports[source.output].node;
                    if (!std::ranges::contains(roots.forward_nodes, node)) roots.forward_nodes.push_back(node);
                    auto required = std::ranges::find(roots.output_demands, source.output, &OutputCoverageRequest::port);
                    if (required == roots.output_demands.end())
                        required = roots.output_demands.insert(roots.output_demands.end(), {.port = source.output});
                    auto shifted = demand.retreated_by(source.read_latency);
                    required->sample_positions.include(shifted.view());
                }
            }
        } else if (observing_input) {
            roots.input_demands.push_back({.port = port, .sample_positions = std::move(demand)});
            for (auto const connection : found->incoming_connections)
                for (auto const source : plan.connections[connection].source_coverage_ports)
                    if (auto const node = plan.ports[source].node; !std::ranges::contains(roots.forward_nodes, node))
                        roots.forward_nodes.push_back(node);
        } else {
            roots.output_demands.push_back({.port = port, .sample_positions = std::move(demand)});
            roots.forward_nodes.push_back(found->node);
        }
        BackgroundEvaluationTransaction transaction{graph, current->background.tock_states,
            current->background.coverage, current->background.propagation, owner_.persisted_data_,
            BackgroundTransactionInputs{.roots = std::move(roots),
                .projection = {.data = &projection, .project = +[](void* opaque, graph_jit::BackgroundEvaluationPlan const& plan,
                    PreparedCoveragePropagation const& prepared, BackgroundStorageRealization const& storage,
                    BackgroundEvaluationCallFrame const& frame, PersistedDataVersion version) {
                    auto& selected = *static_cast<Projection*>(opaque);
                    auto& result = selected.query.result;
                    if (!selected.reuse.windows.empty() && version != selected.reuse_version)
                        throw std::runtime_error("observation snapshot changed during sample reuse");
                    result.semantic_version = version.semantic;
                    if (!selected.output_sources.empty()) {
                        project_summed_observation_window(selected.query, selected.output_sources,
                            selected.window, selected.positions, plan, prepared, storage);
                        return;
                    }
                    if (selected.public_input) {
                        project_public_coverage_input(selected.query, *selected.public_input, selected.window,
                            selected.positions, plan, prepared, storage, &selected.reuse);
                        return;
                    }
                    auto const& port = plan.ports[selected.port];
                    if (port.direction == graph_jit::PortDirection::input) {
                        if (port.input_access == InputAccessKind::sequential) {
                            if (selected.window.empty()) return;
                            auto& region = result.regions.emplace_back();
                            region.range = selected.window;
                            for (auto const position : selected.positions) {
                                if (selected.query.canceled.load(std::memory_order_relaxed)) return;
                                ObservationCaptureState captured;
                                if (auto const value = frame.observe_sequential_sample_input(
                                        selected.port, position, selected.query.channel))
                                    selected.query.operation->capture_point(captured, &*value);
                                region.values.emplace_back(position, captured);
                            }
                        } else {
                            auto const input = frame.discovery_continuous_input(selected.port);
                            std::vector<GlobalIndexRange> logical;
                            for (auto const& region : input.region_views()) logical.push_back(region.range);
                            BackgroundSampleReadView const view{
                                .regions = input.region_views(), .channels = std::span{&selected.query.channel, 1},
                            };
                            project_observation_window(selected.query, selected.window, selected.positions, logical, &view);
                        }
                        return;
                    }
                    auto const slot = observation_output_storage(plan, storage, selected.port, selected.query.channel);
                    auto const* view = slot ? storage.sample_read(*slot) : nullptr;
                    auto logical = prepared.output_regions(selected.port);
                    std::vector<GlobalIndexRange> recorded_regions;
                    if (logical.empty() && view) {
                        for (auto const& region : view->regions) recorded_regions.push_back(region.range);
                        logical = recorded_regions;
                    }
                    std::optional<std::span<std::size_t const>> prepared_regions;
                    if (slot && plan.ports[selected.port].authored_tock_output) {
                        if (auto const& indices = storage.selection().output_region_indices[*slot])
                            prepared_regions = std::span<std::size_t const>{*indices};
                    }
                    project_observation_window(selected.query, selected.window, selected.positions, logical, view,
                        plan.ports[selected.port].persisted_tick_output, prepared_regions,
                        &selected.reuse);
                }, .sample_input = input_port,
                .select_demands = cacheable ? +[](void* opaque, BackgroundDemandSelection const& candidate,
                    CoveragePropagationRequest& roots, PersistedDataVersion version) {
                    auto& selected = *static_cast<Projection*>(opaque);
                    for (auto const* previous : selected.previous) {
                        if (previous->result.execution_generation == selected.query.result.execution_generation
                            && previous->result.semantic_version == version.semantic
                            && previous->result.data_version == selected.query.result.data_version)
                            selected.reuse.windows.emplace_back(previous->positions, previous->result.regions);
                    }
                    selected.reuse_version = version;
                    std::vector<GlobalIndex> missing;
                    for (auto const position : selected.positions)
                        if (!selected.reuse.contains(position)) missing.push_back(position);
                    BackgroundSampleDemand demand;
                    demand.include_ordered_positions(missing);
                    auto add_runs = [&](graph_jit::BackgroundPortIndex output, BackgroundSampleDemand const& positions) {
                        auto const regions = candidate.output_regions(candidate.data, output);
                        for (std::size_t index = 0; index < regions.size(); ++index) {
                            auto const region = regions[index];
                            if (!positions.intersects(region)) continue;
                            auto& selection = roots.indexed_output_demands.emplace_back(output, index);
                            for (auto const run : positions.prepared_runs(region, {}, maximum_observation_window_points))
                                selection.runs.push_back({region.begin.forward_distance_to(run.first), run.count, run.step});
                        }
                    };
                    if (selected.public_input) {
                        for (auto const& projection : selected.public_input->projections)
                            for (auto const& source : projection.sources)
                                add_runs(source.output, demand.retreated_by(source.read_latency));
                    } else {
                        add_runs(selected.port, demand);
                    }
                } : nullptr},
                // The response owns the sampled values. Sparse viewport
                // demands should not fill the shared mapped playback cache.
                .retain_generated_outputs = false,
                .maximum_materialized_sample_bytes = 16 * 1024 * 1024,
                .reconstruction_graph = current->graph}};
        auto evaluated = transaction.execute();
        if (!evaluated) throw std::runtime_error(evaluated.error());
        if (evaluated->status != BackgroundEvaluationStatus::committed)
            throw std::runtime_error("background observation snapshot changed before commit");
        result.status = ObservationWindowResult::Status::ready;
        if (cacheable && !result.truncated && !query.canceled.load(std::memory_order_relaxed)) {
            std::erase_if(sampled_windows_, [&](auto const& cached) {
                return cached.result.execution_generation != result.execution_generation
                    || cached.result.semantic_version != result.semantic_version
                    || cached.result.data_version != result.data_version
                    || (matches_source(cached) && cached.positions == positions);
            });
            constexpr std::size_t maximum_cached_windows = 16;
            if (sampled_windows_.size() == maximum_cached_windows) sampled_windows_.pop_front();
            sampled_windows_.push_back({query.port, query.kind, query.channel, query.operation,
                std::move(positions), result});
        }
    } catch (std::exception const& error) {
        result.regions.clear();
        result.events.clear();
        result.unavailable_regions.clear();
        result.error = error.what();
        result.status = ObservationWindowResult::Status::failed;
    } catch (...) {
        result.regions.clear();
        result.events.clear();
        result.unavailable_regions.clear();
        result.error = "background observation failed";
        result.status = ObservationWindowResult::Status::failed;
    }
    query.complete.store(true, std::memory_order_release);
}
} // namespace iv
