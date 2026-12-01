# Prior timing text: implementation_fronts_direction.md

_Status: historical, non-normative. Source: `docs-dev/implementation_fronts_direction.md` at `c312a8cc`; preserved 2026-11-30._

[Current source document](../../implementation_fronts_direction.md) · [Replacement timing design](../../connection_delay_and_weighted_compensation_direction.md)

The following original excerpts preserve the superseded timing text and surrounding context. Source line numbers refer to the original document. Relative links in the original text are relative to its original location.

---

_Original lines 66–93:_

- **Lane nesting.** `ProjectLaneParent::parent` stores the chosen row address.
  `ProjectGraphScope::lane_parent_fallbacks` supplies the nearest surviving
  ancestor from the same configured graph as the child scopes. Lookups share
  resolved prefixes within each scope read or layout edit. The editor uses
  `ProjectGraphScopeNode::membership_address` for row expansion and placement
  where several lanes share one canonical node address. Project-only expansion
  uses the root scope already in memory. Keyboard and drag edits commit parent
  and ordering changes together, and reordering within a fallback group
  preserves the saved path. Regressions cover collapse, shared occurrences,
  cycle rejection, and save and reopen during fallback before a member returns.
  [Lane nesting design](./module_interoperability_and_graph_macros_direction.md#project-lane-nesting)
- **Graph state reset.** Shift+R submits `graph.resetState`. `ProjectGraph`
  stages a reset through the compile worker and retains one compatible startup
  artifact separately from observation prediction. Initial load supplies this
  artifact for a reset with matching inputs. After a graph change, compile a
  new startup artifact on the first reset that needs it. `GraphExecutor` prepares
  fresh node storage and background state, then activates them without migrating live
  state, port history, or pending recording spans. Closed producer queues retain
  their normal drain so already finalized recording data can commit. Native and
  client verification remain owner-run. The new regressions cover startup Sample
  history, detached Sample feedback, background playback preparation, playhead
  alignment, and startup code reuse.
  [Reset design](./project_playback_and_presentation_grids_direction.md#reset-graph-state) ·
  [Earlier selective reset friction](./historical/runtime_reset_before_whole_graph_shortcut_2026-11-25.md#implementation-friction-for-selective-reset)
- **Package installation and listing.** The current pipeline runs native
  package code in the project server. Define the boundary, prove the model, and
  connect the proof obligations to launcher, IPC, and resource enforcement on
  the executable path before introducing either mechanism. [Security prerequisite](./package_sandbox_security_direction.md#installation-and-listing-prerequisite)

---

_Original lines 663–671:_

**Current implementation status:** the working tree now implements the Front 1
constraint solve, type-owned continuous geometry, per-port dyadic Tick projection,
physical Sequential cursor realization, bounded `block_extended()` materialization,
producer-shared detached-revision startup validity, and concrete node-facing
Tick/Sequential access for `Sample`, `FractionalGlobalIndex`, and `FFTBlock`. The latest
end-to-end runtime tests await repository-owner validation. Generalized Tick/persisted capture is
owned by Front 5, Region/Coverage realization is owned by Front 3, and live realized
introspection is owned by the ProjectGraph/runtime read-model join; those downstream
features do not keep the Front 1 execution contract open.

---

_Original lines 2032–2040:_

- declared arrays/auxiliary/compiler-owned regions;
- remaining external-storage layout forms;
- activity/TTL semantics;
- actual scheduling of skip callbacks rather than callback discovery alone;
- detach/event lowering edge cases;
- tiled/subgraph connection-analysis gaps;
- moving background-only `TockState` out of canonical realtime `NodeStorage`;
- normalized block replayability based on semantic requirements rather than whether
  the source author happened to write `tick()`.

---

_Original lines 2242–2257:_

A subgraph boundary creates a chain of configured connections. Each segment in that
chain can carry detach metadata. At the time of this friction report,
`SampleConnectionPlan` and `EventConnectionPlan` contained only one optional detach
for a complete connection. Collapsing the chain could therefore lose a delay or a
sample initial value. Keeping the boundary as an execution node was also incorrect
because it has no callback, state, or storage identity.

Adding cases directly to connection inventory would make scheduling, SCC construction,
sample/event storage, background dependencies, transition identities, and replay
planning understand subgraph, boundary, and tiled `NodeBundle` ports. It would also
require each phase to reconstruct the same conversion and detach ordering.

The initial recommendation was a structural-routing normalization pass before ordinary
connection analysis. Its output would have contained concrete endpoints and an ordered
route of conversion, projection, broadcast, merge, and detach stages. This would have
made one more representation for information that `ConfiguredGraph` already retains.

---

_Original lines 2268–2279:_

Each concrete source dependency can contain at most one detach. GraphBuilder rejects
a second `detach()` call when any source in the expression is already detached.
Structural traversal also rejects two detach records that become serial operations on
the same concrete source dependency across a subgraph boundary.

This restriction follows from the graph invariant. GraphJit removes detached
dependencies to form the execution DAG. Each removed dependency must close a cycle
when restored while all other detached dependencies remain removed. Two serial
detaches on one route cannot both satisfy that requirement. The existing
`validate_detached_connections()` path already enforces detach necessity for supported
concrete graphs. The structural traversal must preserve this validation after bundle
expansion.

---

_Original lines 2289–2293:_

**Front 7 non-detached structural routing implemented in source (2026-10-21;
collaborator verification pending):** connection analysis resolves configured
connections whose endpoints are tiled, subgraph, or internal boundary `NodeBundle`
ports. Only concrete primitive bundles enter execution inventory. Lowering keeps the
same concrete primitive list.

---

_Original lines 2308–2348:_

**Front 7 per-source detach representation implemented in source (2026-10-22;
collaborator verification pending):** `ConfiguredSampleConnectionSource` and
`ConfiguredEventConnectionSource` pair each configured sample channel or event source
port with its optional detach settings. Structural routing later expands a tiled or
subgraph `NodeBundle` source to concrete primitive ports. `SamplePortExpression` and
`EventPortExpression` preserve the same information while GraphBuilder constructs an
expression. The binary configured-graph archive stores the detach beside each source.

`EventPortRef(GraphBuilder&, std::span<EventPortRef const>)` forms event fan-in from
existing event expressions. It concatenates each expression's sources and detach
settings. The older constructor that accepts `EventOutputPortId` values still creates
an undetached expression. Code does not need to extract `EventPortRef::sources()` and
lose detach settings when it combines event expressions.

Structural sample routing carries detach settings through channel transforms and
target projection. Structural event routing concatenates its existing non-expanding,
timestamp-preserving conversion program and carries the detach on each resolved event
source. It does not introduce separate conversions before and after detach storage.
This follows the dependency meaning of `detach()` and removes the proposed conversion
split.

GraphJit validates each detached event source as a necessary cycle-breaking
dependency and binds it to the consumer SCC. Uniformly detached event sources with
equal settings retain the existing shared feedback buffer. A connection that mixes
ordinary and detached sources, or different detach latencies, keeps the producer
group's source-index sidecar for its ordinary branches. Each detached
`EventSourcePlan` reads the exact callback-local or source-converted representation
that also feeds the producer-group merge. Immediately before each consumer, GraphJit
selects ordinary branches from the retained fan-in representation, combines them with
the delayed source streams in authored source order, and applies the one fused event
conversion. No authored detach identity or general route-stage graph exists. The
superseded merged-sequence filtering implementation is preserved in
[`historical/front_7_merged_event_detach_filter.md`](historical/front_7_merged_event_detach_filter.md).

Focused tests cover all four filtered feedback runtime combinations: sequence or ring
source into sequence or ring feedback storage. A GraphJit runtime test combines one
detached `EventFeedbackA` source and one ordinary `TriggerEventSource` source before
`EventFeedbackB`. This case also covers an acyclic producer feeding a sliced SCC.
Connection-plan tests cover mixed ordinary and detached sources and two detached
sources with different latencies. Compilation and test execution remain with the
collaborator.

---

_Original lines 2416–2436:_

### Front 7 detach semantics correction (2026-10-21)

`detach()` marks dependencies that GraphJit removes to break a cycle. It does not
create storage or select a storage layout. GraphJit makes those decisions later.
Therefore, GraphBuilder does not need an authored detach identity.

Equal detach settings on the same source contributions have equal meaning. For
example, `g.tile<stereo>(l, r).detach(1)` and
`g.tile<stereo>(l.detach(1), r.detach(1))` must produce the same configured
representation. Storage planning can combine or separate the retained values without
changing that representation.

Calling `detach()` when any source contribution is already detached is an error. This
rule also applies when the existing and requested settings are equal. The equivalent
forms above remain valid because neither form applies `detach()` twice to one source
contribution.

`SamplePortExpression` and `EventPortExpression` now keep optional detach settings for
each source contribution. GraphJit preserves those settings through sample conversion,
target projection, event conversion, SCC validation, and storage planning. This does
not create a detach identity.

---

_Original lines 2443–2447:_

All Front 7 work that does not depend on Front 2 is implemented in source. This
includes the `TockStateLayout` ownership split, the exclusive Tick-or-Tock primitive
callback rule, nested declarations, local/shared array bindings, opt-in activity and
skip scheduling, tiled/subgraph routing, per-source detach settings, and the event-route
representation described above.

---

_Original lines 2461–2468:_

**Front 7 verification follow-up (2026-10-22; collaborator re-run pending):** the
first full run after the event producer-home and per-source detach changes passed 555
of 572 tests. Four projected-sample tests still inspected the superseded
`SampleConnectionPlan::detach` and `projection_contributions` fields; they now inspect
`routed_contributions`, the two mono feedback timelines, and the final target-port
composition. Two alignment-migration tests used the superseded
`graphjit.sample.composed_feedback_alignment` identity prefix; routed feedback now
owns the same alignment ring under `graphjit.sample.routed_feedback`.

---

_Original lines 2497–2503:_

The mixed ordinary/detached event test exposed a source-cursor error. The first
implementation filtered a detached source out of the sorted producer-group sequence.
A later SCC slice can insert a new event before the saved numeric cursor, so that event
was never appended to the delayed stream. `EventPortBindingPlan` now records the exact
per-source representation used by each producer-group merge. A detached
`EventFeedbackPlan` reads that representation and, for its callback-local source,
starts at element zero on each append scope.

---

_Original lines 2528–2538:_

The completion audit found four documented invariants that the passing suite did not
exercise directly. New focused tests now require structural sample and event routing
to reject two serial detach records that become adjacent only after subgraph-boundary
expansion. They also require `validate_detached_connections()` to reject one
unnecessary detached source even when another source in the same sample or event
connection closes a real cycle. A generated-runtime test now carries an enabled
primitive's compiler-owned activity region across an exact compatible generation and
requires the successor to skip at the inherited TTL boundary rather than starting a
fresh quiet interval. Another generated-runtime test requires an empty event input
window to use `skip_block()` after TTL expiry and a later non-empty window to wake the
primitive.

---

_Original lines 3156–3174:_

**C++ wiring and internal defaults (2026-11-24).** The owner changed the
takeover rule. `configure_manual_controls()` now uses `enabled_by_default`
only for the outer interface of a project instance. Internal knobs keep their
declared values and start disabled. `compile_impl()` gives an enabled or live
concrete knob priority over a symbolic audition using the knob's actual state.
`SampleInputTakeovers` excludes C++ wiring from port realization and execution
routing where an enabled knob or project cable claims the physical input.
An enabled concrete fallback knob also excludes symbolic cables mapped to that
input. Direct project cables still supply the input wherever they have data.
Effective structural routing also replaces C++ sources for a live gesture and
limits symbolic project-wire replacement to the edited symbolic input.
If takeover opens a feedback loop, detach validation checks the original
structural return path without adding its port constraints to the effective graph.
Realtime scheduling keeps a retained Sample delay between execution regions
and orders its producer before its consumer. Event detach scheduling still
assumes that the producer and consumers share one execution region.
The configured C++ routes remain available to graph scope and to a later
compilation when the project clears the takeover. These changes await native
runtime tests. See the [former rule and implementation](historical/internal_knob_defaults_and_fixed_cpp_wiring_2026-11-24.md).

---

_Original lines 3321–3387:_

**Precompiled realtime root (implementation status, 2026-11-10; built by the
repository owner, all tests pass).**
- *Implemented.* The realtime root is application code,
  `graph_jit::execute_realtime_root()` in `graph_jit/realtime_root.cpp`. It
  executes one immutable `RealtimeRootPlan`.
  - `build_realtime_root_plan()` takes ownership of the `LoweringPlan` sections only
    the root reads: `sample_ports`, `event_ports`, `execution`, `root_stack`,
    `declarations.primitive_activity`, and `declarations.activity_frontiers`. The
    sections the background roots and `LoweringOutput` read stay in the plan.
  - Planning-invariant work is done once at build:
    - each primitive's relocated configuration bytes and native
      `NodeCompilerOperations`;
    - one template of every reflected binding array, plus the pointer fields each
      root call writes after copying that template;
    - the Tick slot tables;
    - each channel conversion with its zero terms removed;
    - the shifted feedback write latencies;
    - the per-call frame layout.
  - `build_realtime_root_plan()` checks every plan invariant the root relies on,
    so a root call checks no plan structure. These are the checks the generated
    emitter made while emitting, applied to the operations that some step or
    region schedules.
  - `emit_lowering_plan()` builds both realtime roots before it mutates output LLVM.
    It then emits only package imports, node configurations, the Sequential input
    combiner and initializer, and the background roots.
  - `CompiledGraphBlockOperation` pairs `CompiledGraphBlockFunction`, which now
    receives a `RealtimeRootPlan const*`, with the `std::shared_ptr` that keeps the
    plan alive.
  - The generated realtime emitter is removed from `lowering.cpp`: about 6,900
    lines, with the root tick symbols, `LoweredGraphRootSymbols::tick_block` and
    `transition_tick_block`, the Tick-context LLVM globals, and
    `PrimitiveExecutionStep::tick_callback_symbol` and `skip_callback_symbol`.
- *Divergences found and corrected in the first port (2026-11-10).* Each one
  departed from the generated emitter's observable behavior:
  - an `EventOperationRef` of kind `sequence_reset` names its event representation
    directly, and the port read it as an index into `sequence_resets`;
  - a sample materialization, carry restore, or carry commit whose slice projects
    no value of its pace must do nothing, and the port still copied its retained
    frames;
  - a sample carry commit must not advance the representation's activity epoch,
    because `iv_graph_jit_continuous_input_activity()` updates its remembered value
    and must not run twice for one window;
  - channel conversion must skip zero coefficients and leave unit coefficients
    unscaled, because a zero term would turn an infinite or NaN source into NaN;
  - each primitive's `scc_feedback_latency` comes from its configured
    `tick_context_template`, and the port overwrote it;
  - Tick capture and Random Access spans must be checked for presence in the
    `TickInvocationCall` before use, and the port used them unchecked;
  - a primitive whose background node has no Tick slot must not read the
    invocation record.
- *Known costs, not yet measured.*
  - Every root call copies the binding template and writes its pointer fields.
    The generated root performed the same copy from LLVM constants.
  - The node configuration bytes exist twice per generation: once in the
    `RealtimeRootPlan` and once as an LLVM global for the generated background
    roots.
  - The `SampleStoragePlan` moved into the root also carries its planning-only
    tables, such as `connection_channel_bindings`, for the generation's lifetime.
- *Not included.* The background roots, the Sequential input combiner, and the
  initializer are still generated per edit. Whether they leave the per-edit
  compilation too is for step 3's measurement to show.
- *Tests.* No root-specific test was added. Every existing GraphJit runtime test
  executes the new root. `tests/graph_executor_gtest.cpp` and
  `tests/modules/system_audio_devices_gtest.cpp` construct their hand-written root
  operations with the new `{function, plan}` shape.
- *Next bottom-up connection.* Step 3 is measured below. The SCC Tick friction it
  found comes before step 4 only if the human co-author orders it so.

---

_Original lines 3401–3482:_

- *Edit latency.* Every shape now meets the 200 ms target by at least a factor of
  ten. The initial generations took 4.73 ms (`chain`), 12.21 ms (`voices`),
  22.90 ms (`mixed`), and 20.04 ms (`feedback`). `build_lowering_plan()` is now the
  largest phase. Optimization and code generation of the remaining project module
  (the background roots, the Sequential input combiner, and the initializer) take
  about 1.4-1.7 ms. Configuration outside GraphJit takes 0.3-2.4 ms.
- *Tick cost of acyclic graphs.* `chain`, `voices`, and `mixed` are within 0-6% of
  the baseline.
- *Friction: Tick cost of single-sample SCCs (observation, 2026-11-10; unresolved).*
  - *Planned assumption.* Step 2 replaces the per-edit generated root with
    execution that consumes immutable data, and keeps graph-specific compilation
    only for measured, profitable fused operations.
  - *Observed constraint.* `feedback` Tick cost rose by about 68%, from about
    1,970 µs to about 3,330 µs per block.
    - Each `feedback_voice` loop is one SCC whose detach latency is one sample, so
      its quantum (`ExecutionRegionPlan::maximum_block_size`) is one.
    - At 64 loops, `execute_realtime_root()` therefore runs `run_step()` about
      32,768 times per 256-frame block: 256 slices of two steps in each of 64
      SCCs.
    - Both roots call the same native node callbacks, so the difference is the
      root's own work per slice step: about 41 ns. That work is `run_step()`'s
      operation lists, `prepare_primitive()`'s begin indices and context copy,
      the activity decision, and `mark_primitive_outputs()`.
    - The generated root folded the plan constants of that work into its SCC
      loop body.
  - *Complexity introduced.* About 1.35 ms more per block at this size, which is
    about 25% of the block period. In 3 of the 31 measured `feedback` generations,
    the largest block took 6.0-6.5 ms, more than the block period. The baseline's
    largest blocks were not recorded, so whether those overruns are new is unknown.
  - *Reach.* `run_step()`, `prepare_primitive()`, `decide_primitive_activity()`,
    and the SCC slice loop in `execute_realtime_root()`; the step-5 selection of
    optimization candidates.
  - *Alternatives.*
    - (A) Specialize the interpreter at plan build: precompute each binding's
      Sequential pace cursor and each step's non-empty operation lists, and
      prepare each SCC step's `ReflectedNodeTickContext` once per root call, so
      that a slice only advances its begin indices.
    - (B) Compile each SCC region's slice loop as a fused operation cached by its
      content. This is step 2's exception for measured, profitable fused
      operations. At quantum one it could also inline package node code.
    - (C) Accept the cost.
  - *Recommendation.* First profile the `feedback` Tick to confirm that the
    root's per-slice work, rather than node code or activity scans, accounts for
    the difference. Then (A), which needs no compilation and keeps edit latency
    unchanged. Choose (B) under step 5 only if the measurement after (A) still
    justifies it.
  - *Dependency-graph change if accepted.* SCC slice cost becomes the first step-5
    candidate. Step 4 is unaffected.
  - *(A) implemented and measured (2026-11-10; collaborator implementation).* The
    root no longer re-derives several plan-constant or call-constant facts for
    each invocation.
    - Each `RootStep` holds one ordered `RootOperation` list before and one after
      its invocation. The lists contain only the operations the
      `PrimitiveExecutionStep` schedules. An empty list costs one test, and
      `run_operations()` dispatches all twelve operation kinds.
    - Each primitive's `ReflectedNodeTickContext` lives in the binding template,
      and its spans and State view are pointer fields filled when the template is
      copied. `initialize_tick_slots()` adds the Random Access views and replaces
      the bindings of slot-only inputs once per root call. The node wrapper
      recomputes its contiguous-window fields from `sequential_begin_index` at
      each invocation, so the replacement need not repeat per invocation.
    - An invocation writes only its `RootBeginIndex` updates, each with its
      precomputed Sequential cursor, plus any timeline-owning slot windows and
      staged manual controls. It then calls the node through a reference to the
      prepared context.
    - Storage operations find their cursor through `representation_cursors`.
      `mark_primitive_outputs()` keeps activity epochs only when some primitive
      has an activity plan.
    - The four benchmark processes compiled and completed successfully. A complete
      test-suite result for these uncommitted changes has not been reported yet.
  - *Measurement after (A).* The five edit-kind Tick means were 662-702 us for
    `chain`, 968-1,008 us for `voices`, 1,580-2,605 us for `mixed`, and
    3,072-3,119 us for `feedback`. The `feedback` result recovers only about
    6-8% from the 3,319-3,342 us pre-(A) result. It remains about 54-60% slower
    than the 1,948-1,991 us generated-root baseline. The large `mixed` range
    depends on edit kind and must not be summarized as one stable same-graph
    comparison without a focused measurement.
  - *Conclusion.* (A) removes work from `execute_realtime_root()` dispatch, but it
    does not remove the measured SCC cost. More importantly, native package callback
    dispatch is not the final realtime-code model. It hides settled manual-control
    values and other immutable values from the project LLVM module, so LLVM cannot
    propagate them through downstream node code.

---

_Original lines 3640–3656:_

*Implementation status (2026-11-11; verified by the repository owner: all 855
tests pass).* Schedule
formation is split at `bind_detach_regions()`: `build_schedule()` creates the
`SccRegionPlan` records and bundle mapping, detach binding finalizes each cyclic
region's quantum, and `finalize_schedule()` forms compatible ready groups.
`plan_execution()` gives a multi-region cyclic `ExecutionReadyGroupPlan` a
phase-major `primitive_steps` list. The sample and event storage planners see
those same execution positions before allocating transient storage.
`PrimitiveSampleInputBindingPlan::contiguous_scratch_offset` is also packed by
callback lifetime instead of assigning every primitive the same shared range;
corresponding batch lanes therefore receive disjoint contiguous-input scratch,
while different phases can reuse it. The
realtime root invokes one native batch for each corresponding cyclic phase and
keeps region operations, step operations, activity decisions, and captures at
their existing scopes. Physical callback-storage validation can reject a group;
the lowering retry then restores singleton cyclic groups. Planning and runtime
tests cover phase order, native lane count, and independent feedback values.

---

_Original lines 3753–3779:_

- `SampleCarryOperationPlan` records the cyclic `SchedulePlan::regions` index
  when both operation endpoints belong to that region.
- `build_sample_storage_plan()` widens that carry's transient representation
  through the complete cyclic ready group before `plan_transient_arena()`
  assigns offsets. Carries for independently batched regions therefore cannot
  alias while all region restores are live.
- `plan_execution()` places the restore and commit on the corresponding
  `ExecutionRegionPlan`. `execute_realtime_root()` already runs those region
  operations once before and after the complete sliced invocation.
- Carries whose endpoints do not share one cyclic region remain on their
  existing `PrimitiveExecutionStep` positions.
- `build_sample_storage_plan()` requires every carry endpoint to be a
  scheduled execution position inside one `SccRegionPlan`, as every
  `build_connection_analysis_plan()` schedule provides. A schedule missing that
  region would otherwise keep a cyclic carry step-local without any visible
  failure, so the planner rejects it.
- First collaborator run (856 tests, 5 failures): five hand-built
  `GraphJitSampleStoragePlan` tests set `bundle_execution_position` without
  `SchedulePlan::regions`, a schedule the scheduler never produces.
  `RealizesCompactPersistentCarryExactly` had no schedule and passed only
  through a planner branch that skipped the scope pass for an empty schedule;
  that branch is removed. The feed-forward tests now complete their schedule
  with `add_acyclic_test_regions()`. `ConvertedFeedbackUsesCompactCarryTimeline`,
  whose detach target runs before its source, now has its cyclic region and
  asserts the carry's region scope.
  `GraphJitConnectionPlan.FeedbackCarryIsScopedToItsCyclicRegion` checks the
  scope against a schedule produced by `build_connection_analysis_plan()`.

---

_Original lines 4561–4587:_

- `RegionSpecializationStepRequest::operations_before` and
  `operations_after` are ordered action lists. A `root_operations` action
  delegates one contiguous span of the original `RootOperation` vector. A
  `sample_composition` action contains the validated project-rate storage
  geometry, channel projection, source latencies, and nonzero mix terms.
- `emit_region_specialization()` emits the selected feed-forward composition
  loop directly. It addresses the existing representation rings, preserves
  planar and interleaved layouts, writes the target history window, applies
  every scalar lane and channel mix, and invalidates the target activity
  summary after the write.
- A cyclic region runs each step action list around every slice. An acyclic
  region runs its one step's before and after action lists once around the
  complete sliced callback. This keeps the exact `run_step()` order.
- A per-region dense representation list keeps graph-wide representation
  indices out of the specialization key. Equal regions can share compiled
  code when their physical representation indices differ. The root resolves
  the dense pointer list once for each specialized region invocation.
- `compose_samples()` remains the correctness path for an unspecialized
  region, a non-project-rate representation, and every shifted feedback write.
  This slice does not make an acyclic region eligible only because it owns a
  composition. That avoids extra LLVM compilations before measurement proves
  their value.
- The converted feedback edit fixture now uses a GraphJit instance with
  `specialize_regions = false` for its uninterrupted reference. The edited
  execution uses specialized steady regions. This compares generated
  composition results with `compose_samples()` across conversion, detach
  history, recompilation, and transition cutover.

---

_Original lines 4701–4707:_

*Recent-use cache verification and the step 4 and 5 conditions (repository
owner, 2026-11-11; all 864 tests passed).* The first run of
`RegionSpecializationCacheEvictsLeastRecentlyUsedCode` failed because the test
passed temporaries to `configuration_argument()`, which keeps its argument's
address. The module then read a dead stack slot as the detach's initial
value. Both new tests now pass named values. Median edit times over five
iterations, with the later Tick mean and maximum:

---

_Original lines 4777–4801:_

Both shapes pass every provisional Tick gate in these windows. The earlier
539 us `mixed` mean came from 300 ms edit windows, and `mixed` keeps only a
2.3% margin to the mean gate.
- *`feedback`.* Performance-core cycles were 17.85 billion. The region
  specializations take 37.37%, package node code 0.08%, and `memmove()` 3.94%.
- *`mixed` node code.* Performance-core cycles were 15.03 billion. 36.10% of
  them were unnamed. All of them lie in the builtin node-code object, which
  JITLink placed with `.text` at the recorded address of
  `iv_package_node_code_records` minus its section offset `0x3a480`. They are
  the subtract callback: `BinaryOpNode<std::minus<Sample>>::tick()` 20.05%,
  `ContinuousInputPort<Sample>::get()` 7.82%,
  `ContinuousOutputPort<Sample>::value()` 4.40%, and its `tick_node_block<>`
  3.19%. The region specializations take 31.00%.
- *Cause.* `difference_0` reads the Constant `cutoff_0`, so its acyclic region
  is a candidate and has a specialization. `difference_1` through
  `difference_63` read the previous voice's warper and no immutable input.
  The acyclic selection rule of the entry *Acyclic region specialization and
  immutable inputs read with history* therefore leaves them on their native
  callback. That entry called the rule a compile-cost choice. This profile
  measures its Tick cost: about a third of `mixed`.
- *`memmove()`.* 6.66% of `mixed`. On the realtime thread in steady state,
  3,999 of 4,000 recorded calls copied 4 bytes. They came in groups of four
  call sites with the spacing of the `memcpy` calls in the package's
  `tick_node_block<>` wrappers. The remaining call copied 279,552 bytes from
  `sample_carry()` once per block.

---

_Original lines 5148–5167:_

`benchmark/iv_edit_latency_benchmark.cpp` (target `iv_edit_latency_benchmark`)
measures edits without a frontend. It runs the server's pipeline: package watcher,
`PackageJit`, definitions, `NodeInstances`, `GraphConnections`, `ProjectGraph`,
`GraphJit`, and `GraphExecutor`. A realtime thread paced to the block period
activates and ticks generations as the audio callback does. The benchmark builds
a project of built-in nodes in one of several shapes of size N (`--shape`,
`--size`; added 2026-11-07), so that compilation and tick-scheduling changes are
not tuned to one graph:
- `voices`: wide and shallow, identical chains;
- `chain`: one deep series of filters;
- `mixed`: alternating oscillator and filter types, warpers, and cross-voice
  subtraction;
- `feedback`: N instances of `iv.bench.feedback_voice`, a module the benchmark
  writes into its workspace as a project-local package. Its one-sample loop
  `saw -> subtract -> low pass -> detach() -> subtract` forces sample-by-sample
  interleaving across node types. Project connections (`ProjectSampleConnection`)
  cannot mark feedback; only module code breaks a cycle, with `detach()`. The
  first version built the loop from project connections through
  `builtin.latency`, and `GraphJit` rejected every generation with "implicit
  cycle" (2026-11-07).

---

_Original lines 5603–7500:_

  *Friction: latent Tick output state across a cutover (earlier-front oversight,
  found 2026-11-07; decided and implemented 2026-11-07; verification pending).*
  - *The state.* The failing state is `SawOscillator`'s `out`, which has authored
    latency 1 (`tick_output_latency`). The `detach()` loop only makes this graph
    pick compact carry for it.
  - *Physical layout (verified in source and by tests).* A Tick output writes each
    value at its own tick index: lowering set
    `ContinuousPortStorageBinding::storage_latency` to 0 (the field is now removed)
    and gives the output the callback's `sequential_begin_index`. `OutputPort::update()` revises the last
    `latency` values, and consumers read `latency` frames back through their
    `read_latency`. At a block boundary, the output's owned latency window is
    therefore the last `latency` frames before the boundary. The producer carry's
    `future_frames = 0` is physically correct.
  - *First diagnosis, wrong and reverted.* Setting the producer carry's
    `future_frames` to the output latency made four runtime tests read
    unrestored frames: `TickOnlySampleNodePreservesContextAcrossPrimitiveSlices`,
    `SampleLatencyCompensation`, and two `UnequalLatencySampleFeedbackMigrates*`
    tests. The carry sites now state `future_frames = 0` explicitly, with the
    reason.
  - *Actual mismatch.* `make_transition()` places the latency window at semantic
    `[0, latency)` and history at `[-history, 0)`, which is the consumers'
    latency-compensated timeline. The transfer maps semantic `r` to physical
    `cursor + r + timeline_offset`. `plan_sample_realtime_port_state_realizations()`
    gives retained output views offset 0, so the latency window maps past the
    cutover, onto frames the producer has not written. Compact carry rejects
    this (the observed error). A ring would accept it, copy stale values, and
    leave the real window unmigrated. The mapping that matches the physical
    layout is a retained offset of `-latency`.
  - *Two conventions.* sequential_port_storage_planning.md states that
    "Tick-output authored storage latency is positive". That is the *finalization
    index* convention: storage files a value at `index + latency`, and the producer
    writes ahead through `storage_latency`. The implementation uses the *authoring
    index* convention: storage files a value at its own index, and consumers
    include the latency in `read_latency`. `make_transition()`, the realization
    offsets, and the disconnected-output carry (`SampleSinkStorageRequest` sets a
    physical `future_frames = latency`) were written for the documented convention.
    That carry commits values past the root invocation's end, and
    `DisconnectedSampleOutputKeepsDeclaredHistory` encodes it.
  - *Destination analysis (2026-11-07).* Both conventions implement latency
    compensation: each continuous value has one `GlobalIndex` position, and each
    reader may observe it only once its author can no longer revise it, aligned
    with every other path into that reader. They differ in which index storage
    uses.
    - With the authoring index, the producer writes at its own index, and persisted
      capture records each value at its own index. Each realtime consumer applies
      one delay, `read_latency`, which it already needs for path equalization.
    - Every owned window then lies before the next tick: the last
      `history + latency` values, of which latency only marks the revisable ones.
      Carries need only `retained_frames`, transitions need only unsigned extents,
      and `storage_latency` (always 0) becomes removable, which saves an add on every
      output access.
    - The finalization index adds an offset on the producer's write and on
      persisted capture. It also splits each output's owned window around the next
      tick (history before, latency after), which is what requires signed
      intervals or `future_frames`.
    - Recommendation: standardize on the authoring index and revise the design text.
      That means retained output windows at `[-(history + latency), 0)`, the
      disconnected-output carry at `future_frames = 0`, and removal of
      `storage_latency`. A runtime test that cuts over a latent output and checks
      sample continuity, in both ring and compact-carry storage, is needed. The
      repository owner chose the authoring index on 2026-11-07.
  - *Implementation (2026-11-07; build, tests, and the `feedback` benchmark rerun
    are pending).*
    - Design text: sequential_port_storage_planning.md,
      dsp_execution_storage_glossary.md, and graph_jit_direction.md now state that a
      Tick sample output owns its last `history + latency` values before its next
      tick. The superseded text is in
      [historical/tick_output_finalization_index_2026-11-07.md](historical/tick_output_finalization_index_2026-11-07.md).
    - `inventory_realtime_port_states()` (connection_plan.cpp) emits one
      `tick_output_history` record per sample-output channel, with extent
      `history + latency`. `tick_output_latency` is now an event-only role
      (realtime_port_state_plan.h).
    - `plan_sample_realtime_port_state_realizations()` (lowering_plan.cpp) requires
      that record and gives the authored and retained output views offset 0.
      `specialize_transition_plan()` (lowering.cpp) accepts only
      `tick_output_history` for a sample output window.
    - sample_storage_plan.cpp: the disconnected-output carry uses
      `future_frames = 0`, and every carry states its `future_frames` explicitly.
      `SampleCarryOperationPlan::future_frames` documents that only shifted composed
      feedback carries future frames.
    - `ContinuousPortStorageBinding::storage_latency` is removed from
      continuous_port.h and from its users (activity_runtime.cpp,
      tick_invocation_frame.cpp, lowering.cpp, and four test helpers). Compiled node
      code reads that record. `IV_PACKAGE_ABI_VERSION` was raised to 6 for this; the
      human co-author reset every version constant to 0 on 2026-11-08 (see the
      authored `State` migration record below).
    - Consequence: a disconnected latent output's state is now
      `transfer_to_steady_storage`. Its compact carry has one semantic user instead of
      two, so the cutover writes the window into the steady successor carry and
      needs no transition root. `TransitionRootPreservesSampleOutputWindow` is now
      `CutoverTransfersSampleOutputWindowIntoSteadyCarry`.
    - New runtime tests: `LatentSampleOutputWindowSurvivesCutoverInCompactCarry`,
      `LatentSampleOutputWindowSurvivesCutoverInRing`,
      `LatentSampleConsumerStaysFinalAcrossCutoverInCompactCarry`, and
      `LatentSampleConsumerStaysFinalAcrossCutoverInRing`. Their source keeps the
      newest values of each block provisional and revises them through
      `OutputPort::update()` on its next tick. Each block checks every value of the
      source's window, and a consumer's latency-compensated reads, before and after
      the cutover.
    - Updated expectations: `DisconnectedSampleOutputKeepsDeclaredHistory`,
      `InventoriesStableNodeOwnedRealtimePortState`,
      `KeepsAnonymousRealtimePortStateGenerationLocal`, and
      `MatchesStableStateAcrossGenerationLocalPorts`.
    - Renamed under the terminology rule: `sequential_begin_index`,
      `contiguous_begin_index`, `begin_index_bits`, `lattice_index_bits`,
      `emit_sequential_begin_index`, `store_sequential_begin_index`, and
      `validate_sequential_bindings`.
    - Unresolved, not changed: `ContinuousOutputPort::get()` asserts
      `offset <= history + latency`. At `cursor_ == 0`, `offset == history + latency`
      reads one value older than the owned window, which a compact carry does not
      restore. No document states the `get()` bound.
  - *First run (repository owner, 2026-11-07): 792 of 794 tests passed.* Both
    `LatentSampleConsumerStaysFinalAcrossCutover*` tests failed, only in the
    consumer's checks and only while the transition root ran. The source's window
    checks passed in every block.
    - *Records.* When an output window and a consumer's input history share one
      steady producer representation, `specialize_transition_plan()` (lowering.cpp)
      gives each its own transition-only ring. It adds two `SampleMaterializationPlan`
      mirrors at the producer's step: output ring → steady representation with
      `retained_before = latency`, then steady representation → consumer ring with
      `retained_before = latest_read_latency = 0`.
      `emit_sample_materialization()` copies
      `[index - retained_before, index + block - latest_read_latency)`.
    - *Defect.* The consumer mirror copied `[index, index + block)`, the values just
      authored. The consumer reads `[index - delay - history, index - delay + block)`,
      where delay is its binding's `read_latency + frame_delay`. With latency 2, the
      first transition block never received the producer's two inherited, revised
      values (2 mismatches). With latency 1000, every value the producer authors in
      a block is still provisional when copied, its later `OutputPort::update()`
      never reached the consumer's ring, and every consumer read was wrong for the
      whole transition (64, then 68 mismatches per block).
    - *Fix.* The consumer mirror now uses
      `retained_before = latest_read_latency = delay`, so it copies exactly the
      values the consumer newly reads, after the output mirror has propagated the
      producer's revisions. Channels that share one consumer ring must share the
      delay; otherwise lowering reports an error.
    - *Open friction, not changed.* A consumer whose delay exceeds its producer's
      latency (feed-forward path-latency equalization, "compiler-owned read
      compensation" in graph_jit_direction.md) also reads, in its first transition
      blocks, positions older than the output mirror's `[index - latency, ...)`
      range. Inside the producer's history those values exist only in the output
      ring; beyond it, no semantic-state record owns them. No document says whether
      compensation delay survives a cutover. A decision is needed.
    - *Reproduction tests (2026-11-08).*
      `CompensatedInputUnaffectedBySecondReaderMove`,
      `CompensatedInputUnaffectedByHistoryReaderMove`, and
      `CompensatedHistoryInputUnaffectedByHistoryReaderMove` (graph_jit_gtest.cpp)
      edit a graph without touching a compensated probe's connections. In the
      collaborator's run each fails as predicted, with 7 mismatches in its first block
      after the cutover.
    - *Decision (human co-author, 2026-11-08).* The in-flight values belong to the
      reading input, as positions `[P, P + c)` of one window `[-history, c)`, where `c`
      is its compensation. A rewired input plays its in-flight values before the new
      source's values. Recorded in sequential_port_storage_planning.md, section "Port
      windows are semantically node-owned even when storage is shared"; the replaced
      text is in historical/input_owned_history_only_2026-11-08.md.
    - *More reproduction tests (2026-11-08; not yet run), each expected to fail with 7
      wrong values in its first block after the cutover:*
      `CompensatedHistoryInputOfLatentSourceUnaffectedByHistoryReaderMove` (a source
      with history and latency of its own, through the transition root),
      `CompensatedInputUnaffectedByHistoryReaderLeavingItsSource` (producer storage
      shrinking from a ring to a compact carry),
      `ConvertedCompensatedInputUnaffectedByHistoryReaderMove` (a mono to interleaved
      conversion), `GrowingCompensationAddsFreshValuesAfterInFlightValues`,
      `ShrinkingCompensationDropsTheNewestInFlightValues`, and
      `RewiredCompensatedInputReadsItsInFlightValuesFirst`.
    - *Collaborator run (2026-11-08):* those six fail as predicted, each with 7 wrong
      values in its first block after the cutover.
    - *Remaining reproduction tests (2026-11-08; not yet run).* None needed a
      production change:
      - `ComposedCompensatedChannelUnaffectedByHistoryReaderMove` and
        `InterleavedComposedCompensatedChannelUnaffectedByHistoryReaderMove`: a
        stereo input composed from the ramp and the delay node. The planar input's
        channels alias their sources with a per-channel `frame_delay`
        (sample_storage_plan.cpp). New probes compare the two channels. Expected to
        fail with 7 mismatches.
      - `FeedbackLoopUnaffectedByHistoryReaderMove`: a counter fed back through a
        `detach()` of latency 5. Its nodes come from a package module, because the
        existing feedback graphs are built in test code through
        `configure_package_definition_provider()` and have anonymous nodes. Moving
        the history reader onto the counter's output gives that producer retained
        frames, so the feedback edge no longer uses its separate home ring. Expected
        to fail at every position after the cutover, because the counter restarts
        from its lost in-flight values.
      - `LongCompensationInFlightValuesOutlastTheTransitionRoot`: a compensation of
        998, whose in-flight values outlast a transition root that expires after a
        few values. Expected to fail at most of the 998 in-flight positions.
      - `CompensatedInputUnaffectedByAddedLeadingNode` and
        `GrowingSourceLatencyAddsFreshValuesAfterInFlightValues` build one module
        twice with different construction arguments, through the new test helper
        `configured_module_graph_with_arguments()`. It repeats the loader's calls
        (module/loader.cpp) with the arguments passed to `module_build`. Each test
        first checks that every surviving node keeps its stable identity. Expected
        to fail with 7 wrong values.
    - *Collaborator run (2026-11-08): 795 of 810 tests pass.* The composed, feedback,
      and long-compensation tests fail as predicted. The two argument-built tests
      failed in their fixture: configuration type identities exist only in package
      code, so `configuration_argument()` in host test code carried
      `<unavailable type identity>`. `configured_module_graph_with_arguments()` now
      gives each argument its parameter's identity from the module's
      `RegisteredSignature`.
    - *Implementation plan (2026-11-08; approved by the co-author).*
      - Each Sequential input's record covers `[-history, c)`, where `c` is its read
        delay beyond its source's latency, including a `detach()` delay. Cold
        metadata only.
      - Every record maps its inherited window into the successor's steady storage
        at the successor's index mapping, as `transfer_to_steady_storage` already
        does for direct views. Materialized and composed views transfer through
        their per-source views instead of being classified `transition_only_storage`.
      - Records whose transfers agree on every shared target slot (the same
        predecessor slot, or both fresh) share the steady target. This replaces the
        blanket shared-target downgrade. Only records that disagree move to
        transition-only storage, choosing the provenance class with the smaller total
        extent.
      - A moved record's transition-only ring holds `[-history, c)`; its mirror copies
        from the source's finalization frontier, with an 8-byte resume index only
        where the record's source latency grew.
      - Cost: no steady memory or time. The cutover copies `history + c` values per
        record between audio callbacks. Transition-only memory exists only for moved
        records.
    - *Implemented (2026-11-08; collaborator build and test run pending).*
      - `RealtimePortStateRequirement::in_flight_samples`, set per input channel by
        `inventory_sequential_input_in_flight_values()` (connection_plan.cpp) right
        after `plan_sample_latency_compensation()`. Every channel of an input fed
        only through `tick_to_sequential` storage now has a record, even an empty
        one, so a read delay that grows from nothing still finds its window.
      - `SampleRealtimePortStateStorageView::producer` and `producer_channel`, set
        in `plan_sample_realtime_port_state_realizations()` (lowering_plan.cpp)
        for a producer's canonical representation.
      - `RealtimePortStateTransition::target_begin`/`target_end`.
        `apply_input_window()` gives an input `[-history', T)` from
        `input_resume_position()`.
      - Converted (`materialized`) and composed inputs whose sources pair by
        producer, channel, and read delay transfer per source
        (`sample_sources_pair_by_producer()`).
      - A window that inherits nothing gets a fresh-only transfer, which zero-fills
        its target and reads no predecessor storage.
      - `resolve_sample_transfer_conflicts()` replaces the sample half of the
        shared-target downgrade in `classify_shared_successor_storage()`.
      - Consumer suffix mirrors in `specialize_transition_plan()` (lowering.cpp)
        copy at `d - T`. The executor's `*_ordinal` locals are renamed `*_index`.
    - *First collaborator run (2026-11-08): 758 of 810 tests pass.*
      - 50 failures had one cause: `plan_sample_realtime_port_state_realizations()`
        and `index_realizations()` rejected a sample record with no history. Both
        now accept one for a Sequential input.
      - `NewStateSharingSampleTargetRequiresTransitionStorage` showed a missing rule:
        a state without a predecessor, or an anonymous one, starts fresh, so its
        window must not show values another state inherited.
        `resolve_sample_transfer_conflicts()` now treats every such non-empty window
        as an all-fresh claim and moves any kept transfer that puts inherited
        values inside it to transition-only storage.
      - `TransitionRootReconstructsMaterializedSampleHistory` expected a transition
        root that only the old shared-target rule produced. Its converted history
        now transfers through its source, so the test is renamed
        `CutoverTransfersMaterializedSampleHistoryThroughItsSource` and checks a
        steady cutover against the same reference.
    - *Second collaborator run (2026-11-08): 804 of 810 tests pass.*
      - The six failures are the projected and unequal-latency `detach()` feedback
        tests, which compile one generation. Each failed with "GraphJit composed
        port state has an ambiguous target channel". Their converted node's
        stereo input reads the feedback loop through a routed connection. Before
        `inventory_sequential_input_in_flight_values()` existed, it had no record,
        because its history is 0.
      - Its storage is the final `SampleCompositionPlan` built for routed feedback
        (sample_storage_plan.cpp). That plan has one contribution with a mono
        `source_layout`, one source per feedback timeline, and an explicit
        `SampleChannelTransformPlan`. The composed branch of
        `plan_sample_realtime_port_state_realizations()` took its source count
        from `channel_count(source_layout)` and its coefficients from
        `channel_conversion_coefficient()`. It now reads both from the transform
        when the transform is explicit, as `emit_sample_composition()` does
        (lowering.cpp).
      - *Reproduction test, not yet run:*
        `RoutedSampleDetachFeedbackUnaffectedByRecompile`. The package module
        `routed_feedback_module` builds that loop with `detach()` latencies 6 and 7
        on the two channels. The existing feedback graphs are built in test code
        and have anonymous nodes. The test activates an unchanged recompile at
        index 64 and compares the converted node's reads with an uninterrupted
        run. Expected to fail. A routed feedback timeline is not a canonical
        producer representation, so its view has no `producer`, and
        `sample_sources_pair_by_producer()` fails for it. The input's record
        therefore moves to transition-only storage at every cutover. Its composition
        runs before the consumer (`before_execution_position`).
        `specialize_transition_plan()` nevertheless appends the mirror to that
        consumer step's `sample_transition_materializations_after`, so the consumer
        reads its suffix before the mirror writes the block.
    - *Third collaborator run (2026-11-08): 810 of 811 tests pass.* Only
      `RoutedSampleDetachFeedbackUnaffectedByRecompile` fails, as predicted. The
      reads at 64 and 68 are right, because they fall inside the inherited windows
      of 6 and 7 values. Every recorded read from 71 through 95 is 0.
    - *Fix (2026-11-08; not yet run).*
      - `emit_sample_composition_write()` (lowering.cpp) writes a routed feedback
        timeline at source frame + read latency. It covers only source frames from
        `revision_frames` (the source latency) before the block start. So in the
        successor's first block it writes timeline indices from
        `P + read_latency - source_latency`. The input's window `[0, c)` maps to
        timeline indices `[P - detach, P + read_latency - source_latency)`. The
        writer therefore never rewrites an inherited position.
      - The successor's own timeline can therefore receive the input's values.
        `SampleRealtimePortStateStorageView::feedback_timeline` marks a view of a
        feedback timeline whose writer is a copy or a composition. Only its
        connection's input reads that storage. It is set in
        `plan_sample_realtime_port_state_realizations()`.
      - `sample_source_pairs_by_producer()` is renamed `sample_source_views_pair()`
        and also pairs two feedback timeline views, without requiring the same read
        delay. `sample_sources_pair_by_producer()` is renamed
        `sample_sources_pair()`.
      - Such an input now takes per-source `transfer_to_steady_storage` transfers.
        It needs no transition root, no steady memory and no steady time. The
        cutover copies `c` values per timeline between audio callbacks.
        `resolve_sample_transfer_conflicts()` still moves the record to
        transition-only storage when two records disagree on a shared timeline
        slot.
    - *Fourth collaborator run (2026-11-08): all 811 tests pass.*
    - *Reproduction tests for two remaining gaps (2026-11-08; not yet run).* Both
      need no production change. The new nodes and modules are at the end of
      package part 1.
      - `GrowingDetachLatencyReadsNeutralValuesAfterInFlightValues`.
        - `NeutralFeedbackCounter` adds one to its input, whose authored
          `neutral_value` is 100. `neutral_feedback_counter_module` feeds its
          output back through a `detach()` with no initial value. By the
          `detach()` contract (node_ref_dsl_contract.md), that storage starts at
          the input's neutral value. Its initial value is not zero, so the loop
          uses a `copy` feedback timeline rather than the producer's home ring.
        - The edit lengthens the `detach()` from 5 to 7. The input's window
          `[0, 7)` inherits `[0, 5)`; positions 5 and 6 are fresh.
        - The test expects those two positions to read 100, as the loop's first
          positions do. Expected to fail: `execute_realtime_port_state_transfers()`
          sets every fresh position to zero (`std::memset`). The counter therefore
          outputs 1 instead of 101 there, and every value derived from them
          differs.
      - `RewiredChannelBesideDetachedChannelReadsItsNewSource`.
        - `RoutedHistoryProbe` has a stereo input with 3 values of history.
          `routed_rewire_module` feeds the probe's output back to the left channel
          through `detach(4)`, and connects a ramp to the right channel. The edit
          rewires the right channel to the offset ramp.
        - Because the two channels have different detach settings, the connection
          is routed. Its final `SampleCompositionPlan` runs before the consumer
          (`before_execution_position`).
        - The right channel's record is composed. Its predecessor and successor
          sources are different producers, so they do not pair, and the record
          moves to transition-only storage.
        - `specialize_transition_plan()` (lowering.cpp) then redirects that input
          channel to a private suffix ring. It adds a `SampleMaterializationPlan`
          (the local `mirror`) that copies the composition's target into that
          ring. Because the composition runs before the consumer, it appends that
          materialization to the consumer step's own
          `sample_transition_materializations_after`, which runs after the
          consumer's callback. The callback therefore reads ring positions that
          the copy has not yet written.
        - Expected to fail with 0 at every right-channel position of the
          transition root's block.
    - *Fifth collaborator run (2026-11-08): 811 of 813 tests pass.* Both new tests
      fail as predicted.
      - `GrowingDetachLatencyReadsNeutralValuesAfterInFlightValues`: positions 1029
        and 1030 read 1 instead of 101, with 292 mismatches in all.
      - `RewiredChannelBesideDetachedChannelReadsItsNewSource`: every right-channel
        read in the transition root's block, 1024 to 1087, is 0.
    - *Decision (human co-author, 2026-11-08).* A fresh position holds what freshly
      initialized storage would hold there. Behind a `detach()` this is its initial
      value: the authored one, otherwise the reading input's neutral value.
      Elsewhere it is the input's `neutral_value`. Recorded in
      sequential_port_storage_planning.md.
    - *Fixes (2026-11-08; collaborator build and test run pending).*
      - *Fresh value.*
        - `SampleRealtimePortStateStorageView::initial_value` holds the
          persistent allocation's `initialize_value`. Feedback timelines declare
          their `detach()` initial value, and slot-fed input timelines declare
          the neutral value.
        - `SampleRealtimePortStateRealization::neutral_value` holds an input's
          neutral value. It comes from the new
          `initialized_sequential_input_value()` (lowering_plan.cpp), which the
          input-timeline and `detach()` default paths now also use.
        - `SampleRealtimePortStateTransfer::fresh_value` is chosen by
          `sample_fresh_value()`: the target's `initial_value`, otherwise the
          successor input's neutral value, otherwise zero for a Tick output. A
          transition-only target takes the value of the steady storage it stands
          in for.
        - `execute_realtime_port_state_transfers()` copies `fresh_value` where it
          used `std::memset`. Preparation checks its size.
        - In `resolve_sample_transfer_conflicts()`, fresh slots of two claims agree
          only when their fresh values are equal.
        - The two hand-built transfers in realtime_port_state_transition_gtest.cpp
          now carry a zero `fresh_value`.
      - *Copy order.* The new `PrimitiveExecutionStep::
        sample_transition_materializations_before` runs after a step's
        `sample_compositions_before` and before its callback. When the input's
        steady representation is a composition with `before_execution_position`,
        `specialize_transition_plan()` places the input's
        `SampleMaterializationPlan` there. Steps with that list stay unbatched,
        like steps with any other list.
    - *Sixth collaborator run (2026-11-08): all 813 tests pass.*
    - *Reproduction tests for the remaining gaps (2026-11-08; not yet run).* None
      needs a production change. Their nodes and modules are at the end of
      package part 1. Each expects the behavior that
      sequential_port_storage_planning.md requires.
      - `RewiredComposedChannelReadsItsInFlightValuesFirst` and
        `RewiredConvertedInputReadsItsInFlightValuesFirst` (gap: a moved
        converted or composed input after a rewire).
        - An interleaved stereo input composes its left channel from the ramp,
          compensated by 7 for the delay node on its right channel. In the
          second test, an interleaved mono input reads the ramp through a layout
          conversion, compensated by 7 for a slower input.
        - The edit rewires the ramp read to the offset ramp, whose latency is the
          same. The tests expect the 7 in-flight ramp values, then the offset
          ramp.
        - Expected to fail at those 7 positions. The sources do not pair, so each
          record moves to transition-only storage. The `SampleMaterializationPlan`
          that copies the steady representation into the suffix ring copies at
          the input's read delay, so it overwrites them.
      - `GrowingSourceLatencyExposesNeutralValues` (gap: transition-only input
        whose producer's latency grew).
        - `NeutralSequenceProbe`, whose input's neutral value is 100, reads a ramp
          whose latency grows from 0 to 3. The test expects 3 positions of 100,
          then the ramp 3 values late.
        - Expected to fail when compiling the transition. The ramp's new output
          window is a new record whose fresh value is zero. The input's 3 fresh
          positions lie in the same ramp storage slots and hold 100, so the two
          disagree and `resolve_sample_transfer_conflicts()` moves the input to
          transition-only storage. Its window ends at `T = 3`, beyond its
          compensation of 0, so `specialize_transition_plan()` reports "cannot
          yet move an input whose producer's latency grew".
      - `CompensatedInputReadsItsNeutralValueBeforeItsSourceStarts` (gap: fresh
        start).
        - One generation. `NeutralCompensatedSequenceProbe`'s ramp input, whose
          neutral value is 100, is compensated by 7. The test expects its first 7
          positions to read 100.
        - Expected to fail with 0 there: the ramp's storage starts zero-filled.
      - `ConnectedInputReadsNeutralValuesBeforeItsNewSource` (gap: no predecessor
        record).
        - `compensated_sequence_probe`'s ramp input is disconnected before the
          edit and connected to the ramp, compensated by 7, after it. A history
          reader keeps the ramp's recent values in its storage. The test expects
          7 positions of the input's neutral value 0, then the ramp.
        - Expected to fail with the ramp's values from before the cutover at
          those 7 positions.
        - The slot-fed case has the same cause: an input without history that is
          not fed only through realtime storage gets no record. It has no test,
          because a slot-fed input needs a background-produced source.
      - `GrowingCompensationOfComposedChannelExposesNeutralValues` (gap: composed
        input whose window inherits nothing).
        - An interleaved stereo input composes its left channel from the ramp and
          its right from a second ramp. The edit moves the right channel to the
          delay node, so the left channel's compensation grows from 0 to 7. A
          history reader keeps the ramp's values.
        - The test expects 7 positions of the neutral value 0, then the ramp 7
          values late. Expected to fail with the ramp's values from before the
          cutover there, because `apply_input_window()` leaves the record
          `fresh_state`.
      - `UnequalLatencyFeedbackUnaffectedByAddedLeadingNode` (gap: raw
        identities with bundle handles).
        - `detach_feedback_module`, rewritten by the new
          `project_unequal_latency_sample_feedback()`, is the unequal-latency
          routed loop, but its nodes have stable identities. The fixture
          `configured_unequal_latency_projected_sample_feedback_graph()` now
          applies the same function.
        - The edit adds a node that nothing reads before the loop, which
          renumbers its bundles. The test expects the converted node's reads to
          match an uninterrupted run.
        - The loop's alignment ring holds the older source frames that the
          timeline writer mixes in after the cutover. No record covers it. Its
          identity, `routed_feedback_identity()` plus `:alignment=`, contains
          bundle handles, so it should not migrate. Expected to fail in the calls
          shortly after the cutover.
        - The routed timeline and the converted node's canonical storage also
          have identities with bundle handles. The writer's revision recopies
          source frames from that storage.
      - Helpers: `expect_converted_feedback_unaffected_by_edit()` generalizes the
        recompile check to two graphs. `expect_indexed_probe_values_across_graph_edit()`
        and `expect_probe_values_across_graph_edit()` check probe values without
        checking a read latency.
    - *Seventh collaborator run (2026-11-09): 816 of 820 tests pass.*
      - Failed:
        - `GrowingSourceLatencyExposesNeutralValues`: positions 1024 to 1026 read
          0 instead of 100. These were steady blocks: the transition compiled
          with no transition root, so no compile error.
        - `CompensatedInputReadsItsNeutralValueBeforeItsSourceStarts`: positions
          0 to 6 read 0 instead of 100.
        - `ConnectedInputReadsNeutralValuesBeforeItsNewSource`: positions 1024 to
          1030 read 1017 to 1023, the ramp's values from before the cutover. The
          transition root was also still active after the run's 4 blocks.
        - `UnequalLatencyFeedbackUnaffectedByAddedLeadingNode`: the converted
          node's reads differ from the uninterrupted run from the call at 68 on.
      - Passed, against the prediction: `RewiredComposedChannelReadsItsInFlightValuesFirst`,
        `RewiredConvertedInputReadsItsInFlightValuesFirst` and
        `GrowingCompensationOfComposedChannelExposesNeutralValues`.
    - *Why three predictions were wrong (2026-11-09).* The three tests that passed
      reach `direct` records, not `composed` or `materialized` ones.
      - A conversion whose every target channel copies exactly one source channel
        passes `can_alias_sample_conversion()` (sample_storage_plan.cpp). Each
        target channel then binds directly to its source's storage through a
        `SampleChannelBindingPlan` whose `frame_delay` is the source's read
        latency.
      - Both a `tile<iv::stereo>` into an interleaved stereo input and a mono
        source into an interleaved mono input convert this way. Their records
        are `direct`, a path that already worked.
      - A `materialized` record needs a computed conversion of one producer: a
        `SampleMaterializationPlan` into transient storage, for example a stereo
        source read by a mono input. A `composed` record needs a computed
        conversion of several producers: a `SampleCompositionPlan` into
        transient storage, for example a `tile<iv::stereo>` read by a mono
        input.
      - The three tests stay, renamed for what they reach:
        - `RewiredTiledChannelReadsItsInFlightValuesFirst` (module
          `tiled_rewire_module`);
        - `RewiredInterleavedMonoInputReadsItsInFlightValuesFirst`
          (`interleaved_mono_rewire_module`);
        - `GrowingCompensationOfTiledChannelExposesNeutralValues`
          (`tiled_compensation_module`).
    - *Causes of the four failures (2026-11-09; from the source, not yet confirmed
      by a run).*
      - `GrowingSourceLatencyExposesNeutralValues`.
        - Before the edit nothing retains the ramp's values. The probe's input
          reads them only while its callback runs, so its record is
          `callback_only`.
        - `input_resume_position()` recognizes "the same producer" only between
          two `direct` records. Here it falls back to `T = c_new = 0`, so
          `apply_input_window()` gives an empty window and `fresh_state`.
        - The ramp's successor storage is new and zero-filled, so the probe reads
          0. By the rule, the probe holds the ramp's values up to the cutover, so
          `T = c_old + d_new - d_old = 3`.
        - The test now also checks that the probe's input record is
          `callback_only` before the edit.
        - The "latency grew" error predicted for it needs a retained source. The
          new `GrowingLatencyOfRetainedSourceExposesNeutralValues` adds one.
      - `CompensatedInputReadsItsNeutralValueBeforeItsSourceStarts`, as predicted:
        `NodeStorage::initialize()` zero-fills the ramp's storage, and the probe
        reads its frames -7 to -1.
      - `ConnectedInputReadsNeutralValuesBeforeItsNewSource`, as predicted.
        - The disconnected input has no predecessor record. In
          `resolve_sample_transfer_conflicts()`, the new record's fresh claim
          (frames `[P - 7, P)`, value 0) disagrees with the history reader's claim
          on the ramp's storage.
        - So the history reader's transfer is the one moved to transition-only
          storage, carrying 5000 values. Its expiry explains the transition root
          still active after 4 blocks.
        - No transfer writes the new record's fresh value, so the probe reads the
          ramp's storage as it was.
      - `UnequalLatencyFeedbackUnaffectedByAddedLeadingNode`: the edit only
        renumbers bundles, and the same graph recompiled without renumbering
        passes `UnequalLatencySampleFeedbackMigratesPopulatedAlignmentRing`. So
        the failure comes from a raw identity built from bundle handles. Which
        region, whether the alignment ring alone or also the routed timeline, is
        not yet established.
    - *Reproduction tests that reach `materialized` and `composed` records
      (2026-11-09; not yet run).*
      - New in package part 3: the node `OffsetStereoRampSource`, and the modules
        `downmixed_rewire_module`, `downmixed_tile_rewire_module`,
        `downmixed_compensation_module`, `downmixed_tile_compensation_module` and
        `retained_neutral_latency_module`.
      - The probe is `ConvertedSequenceProbe`, whose `in` is interleaved mono and
        whose `slower` sets its compensation.
      - `expect_sequential_input_access()` compiles a graph and checks the
        `retained_access` of its one Sequential input record with a given history
        and in-flight count. Each test below checks the record it targets before
        running the edit.
      - `RewiredDownmixedInputReadsItsInFlightValuesFirst` (`materialized`).
        - `in` downmixes the stereo ramp (value `p + 500`), compensated by 7. The
          edit rewires it to the offset stereo ramp (`p + 100500`).
        - Expects 7 in-flight values from the stereo ramp, then the offset stereo
          ramp.
        - Expected to fail at those 7 positions. The window maps them to frames
          `[P - 7, P)` of the suffix ring. The `SampleMaterializationPlan` that
          `specialize_transition_plan()` adds copies the steady materialized
          storage at `mirror_delay = 7`, so it overwrites them with the new
          downmix.
      - `RewiredDownmixedTileReadsItsInFlightValuesFirst` (`composed`).
        - `in` downmixes `tile<iv::stereo>(ramp, second ramp)`, compensated by 7.
          The edit rewires the right channel to the offset ramp.
        - Expects 7 in-flight values, then `p - 7 + 50000`.
        - Expected to fail at those 7 positions. A feed-forward composition
          writes consumer-aligned frames, and its consumer reads at delay 0
          (lowering_plan.cpp). So `mirror_delay = 0`, and the copy overwrites
          frames `[P, P + 7)`, where the window holds the in-flight values.
      - `GrowingCompensationOfDownmixedInputExposesNeutralValues` (`materialized`)
        and `GrowingCompensationOfDownmixedTileExposesNeutralValues` (`composed`).
        - The edit moves `slower` to the delay node, so `in`'s compensation grows
          from 0 to 7. History readers keep the sources' storage populated.
        - Expect 7 fresh positions of the neutral value 0.
        - Expected to fail with the sources' values from before the cutover.
          `apply_input_window()` leaves a record that inherits nothing and is not
          `direct` as `fresh_state`, and the steady downmix reads the sources 7
          frames back.
      - `GrowingLatencyOfRetainedSourceExposesNeutralValues` (`direct`).
        - `GrowingSourceLatencyExposesNeutralValues` with a `history_consumer` on
          the ramp, so the probe's input is `direct` before the edit.
        - Expected to fail compiling the transition with "cannot yet move an input
          whose producer's latency grew".
        - The probe's fresh claim (100) disagrees with the history reader's fresh
          slots (0) and with the ramp's new output record (0), so the probe moves
          to transition-only storage. Its window ends at `T = 3`, beyond its
          compensation of 0.
    - *Eighth collaborator run (2026-11-09): 816 of 825 tests pass.* All nine
      reproduction tests fail, each where predicted.
      - `GrowingSourceLatencyExposesNeutralValues`: 1024 to 1026 read 0 instead
        of 100, in steady blocks.
      - `CompensatedInputReadsItsNeutralValueBeforeItsSourceStarts`: 0 to 6 read 0
        instead of 100.
      - `ConnectedInputReadsNeutralValuesBeforeItsNewSource`: 1024 to 1030 read
        1017 to 1023, and the transition root was still active after 4 blocks.
      - `RewiredDownmixedInputReadsItsInFlightValuesFirst`: 1024 to 1030 read 0
        instead of 1517 to 1523.
      - `RewiredDownmixedTileReadsItsInFlightValuesFirst`: 1024 read 508.5, which
        is (1017 + 0) / 2: the rewired channel's in-flight value was overwritten
        by the offset ramp's zero-filled storage.
      - `GrowingCompensationOfDownmixedInputExposesNeutralValues` and
        `GrowingCompensationOfDownmixedTileExposesNeutralValues`: 1024 read 1517
        and 1017 instead of 0.
      - `GrowingLatencyOfRetainedSourceExposesNeutralValues`: the transition
        compile failed with "cannot yet move an input whose producer's latency
        grew to transition-only storage".
      - `UnequalLatencyFeedbackUnaffectedByAddedLeadingNode`: as in the seventh
        run.
    - *Fixes (2026-11-09; collaborator build and test run pending).* The human
      co-author approved the fixes proposed after the seventh run, except where
      one is not cheap; the one such case is listed under the known gaps.
      - *Copy into transition-only storage.* The `SampleMaterializationPlan`
        that `specialize_transition_plan()` adds (the local `mirror`) copies
        frames `[S - mirror_delay, S + block - mirror_delay)` (see
        `emit_sample_materialization()`). The window holds positions
        `[-history, T)`, which end at frame `P + T - d`.
        - For a `direct` record, `mirror_delay` is now `d - min(T, in_flight)`.
          When `T <= in_flight` this equals the former `d - T`, and the first copy
          begins where the window ends.
        - When the same producer's latency grew (`T > in_flight`), `d - T` would
          copy values the producer can still revise. `d - in_flight` copies only
          finalized values, and lowering no longer reports an error.
        - A `materialized` or `composed` steady representation holds only the
          frames its consumer reads in the current block, so `mirror_delay`
          stays `d`.
        - Wherever the first copy would begin inside the window, the mirror skips
          the frames before `P + T - d`. The new
          `SampleRealtimePortStateCutoverIndex` names an 8-byte transition-only
          cell for each Sequential pace cursor of a transition-only input.
          `realize_realtime_port_state_transition_storage()` declares it, and
          `execute_realtime_port_state_transfers()` copies the cursor into it.
          `SampleMaterializationPlan::transition_cutover_index_storage_offset`
          and `transition_first_frame` make the copy load the cell and start at
          `max(S - mirror_delay, cell + transition_first_frame)`: one load, one
          subtraction and one select per block of the transition root.
      - *Same producer.* `input_resume_position()` recognizes the same producer
        through `input_single_producer()`: the one producer that a `direct`
        record reads, that a `callback_only` record's `authored_storage` reads,
        or that every source of a `materialized` or `composed` record reads at
        one timeline offset. The producer's channel no longer matters, because a
        producer's channels finalize together.
      - *Windows that inherit nothing.* `fresh_window_realization()` gives a
        window of only fresh positions fresh-only transfers into each storage
        view the input reads: the one view of a `direct` record, or each source
        view of a `materialized` or `composed` one. Before, only `direct` records
        got one. Each transfer's value is the input's own fresh value in that
        view. Per-source fresh values compose to the input's fresh value (see
        the 2026-11-08 note on registered conversions). A constant source view
        gets none.
      - *Inputs without a predecessor.* `make_fresh_input_transition()` gives a
        Sequential input that the predecessor does not have its own transition,
        new or anonymous. `RealtimePortStateTransition::has_predecessor` is false,
        and its whole window `[-history, in_flight)` is fresh: sequential_port_
        storage_planning.md forbids fabricating its history from source storage
        that happens to hold values.
        - Its fresh-only transfers take part in `resolve_sample_transfer_conflicts()`
          like any other state, so when they disagree with another state, the new
          input is the one moved.
        - `build_steady_storage_transfers()` and
          `realize_realtime_port_state_transition_storage()` read no predecessor
          view for it.
        - An input that reads a constant, or callback-local bytes, gets no
          transition. *Collaborator interpretation, not yet confirmed:* a
          constant's storage holds the constant at every position, so it is what
          freshly initialized storage would hold there. Surviving inputs that
          read a constant already behaved this way.
      - *Fresh start.* `plan_fresh_sample_storage_values()` plans a transition
        from an empty predecessor and returns each persistent sample region
        where every state with a window agrees on one fresh value that is not
        zero bytes. A Tick output's own storage counts as zero.
        - A reader reads a frame before its source writes it only inside its own
          window. So for such a region, initializing the whole region with that
          value is the same as initializing each window.
        - `declare_fresh_sample_storage_values()` (lowering_plan.cpp) runs after
          realization planning. It installs the value as the region's raw
          initializer through `declare_sample_fresh_storage_value()`
          (sample_storage_plan.cpp). It also sets the value as the
          `initial_value` of every view of that region.
        - `NodeStorage::initialize()` runs a raw initializer only for a region
          that was not restored by migration. So this costs nothing at run time
          and does not change a migrated region.
      - *Nominal raw identities.* The new `raw_region_node_identity()`
        (connection_plan.cpp) gives the node part of a compiler-owned raw-region
        identity: `{` + `migration_identity_fields()` + `}` for a node with a
        `StableConcreteNodeId`, otherwise its bundle handle as before. It replaces
        the bundle handles in:
        - `persistent_identity`, `feedback_identity`,
          `composition_feedback_identity`, `routed_feedback_identity` (and so its
          `:alignment=` ring), and `composition_feedback_alignment_identity`
          (sample_storage_plan.cpp);
        - the sample `disconnected_output` sink, `event_group_identity`, the event
          `raw_output` identity, and both event producer-ring identities
          (lowering_plan.cpp).
      - *Changed test.* `NewStateSharingSampleTargetRequiresTransitionStorage`
        (realtime_port_state_transition_gtest.cpp) encoded the old rule, under
        which a new state's fresh claim moved the surviving state. It is now
        `NewStateSharingSampleTargetMovesItselfToTransitionStorage`.
        - The survivor keeps its steady transfer into the shared target, and the
          new state moves to transition-only storage with fresh zeros.
        - The test also checks that one cutover index cell receives the cursor
          value.
      - Expected effect: every reproduction test above passes. Edits that add an input with
        history or compensation to storage that other states already hold now
        need a transition root, which costs one transition compile per such edit.
    - *Ninth collaborator run (2026-11-09): all 825 tests pass.* No test
      reached the gaps listed below, which is why they still pass.
    - *Reproduction tests for the remaining gaps (2026-11-09; not yet run).* Their modules
      are at the end of package part 1, which is now 58,959 of 61,440 bytes.
      - `CompensatedInputBesideHistoryReaderReadsItsNeutralValueBeforeItsSourceStarts`
        (gap: fresh start where two states disagree in one region).
        - `shared_neutral_compensated_module`: `NeutralCompensatedSequenceProbe`'s
          ramp input (neutral value 100), compensated by 7 for a slower input
          that reads a ramp of latency 7. A `LargeHistoryConsumerProbe`
          (neutral value 0, history 5000) reads the same ramp.
        - Expects the probe's first 7 positions to read 100 and the history
          reader's position 5000 back to read 0.
        - Expected to fail with 0 at the probe's first 7 positions. The two
          windows overlap in frames -7 to -1 of the ramp's storage with
          different fresh values, so `plan_fresh_sample_storage_values()` leaves
          that region at zero bytes.
      - `GrowingCompensationOfComposedSourcesWithUnequalLatencies` (gap: a
        composed input whose sources resume at different positions).
        - `unequal_latency_composition_module`: `ConvertedSequenceProbe`'s mono
          input downmixes `tile<iv::stereo>` of a ramp of latency 3 (A) and the
          offset ramp (B). Its slower input reads a ramp of latency 7, raised to
          10 by the edit. A's compensation grows from 4 to 7 and B's from 7 to
          10. The record is `composed` with 7 in-flight values before the edit
          and 10 after; the test checks both.
        - By sequential_port_storage_planning.md applied to each source, A keeps
          its 4 in-flight values, exposes 3 fresh positions and continues from
          position 7. B keeps 7, exposes 3 and continues from position 10. A
          fresh position of a source contributes half of the neutral value 0.
        - Expected to fail at positions `C + 4` to `C + 9`. `input_resume_position()`
          gives the record `T = c_new = 10`, so the window inherits the old
          downmix at positions 0 to 6, including A's values at 4 to 6. It holds
          fresh values for both sources at 7 to 9.
      - `AddedFeedbackChannelReadsItsDetachValuesBesideItsContinuingChannel`
        (gap: channels sharing one suffix ring with different window ends).
        - `added_feedback_channel_module`: `RoutedHistoryProbe` (stereo input,
          history 3) reads a ramp on each channel. The edit feeds its left
          channel from its own output through `detach(4)`, which routes the
          connection. Both channels' records are then `composed`, with 4 and 0
          in-flight values; the test checks both. An observer
          (`SampleSequenceProbe`) reads the probe's output, which is the left
          channel plus one.
        - Expects the right channel to continue its ramp. The left channel
          should read the detach's initial value (the input's neutral value 0)
          for 4 positions, then the probe's output 4 values late, so the
          output is `1 + (p - C) / 4` from the cutover.
        - Expected to fail compiling the transition with "GraphJit transition
          input suffix mirrors channels read at different delays". Neither
          channel pairs (`direct` before, `composed` after), so both move into
          one suffix ring. The left window ends at 4, the right at 0, so only
          the left's mirror skips frames.
      - *Tenth collaborator run (2026-11-09): 825 of 828 tests pass.* The three
        reproduction tests above fail as predicted.
        - `CompensatedInputBesideHistoryReaderReadsItsNeutralValueBeforeItsSourceStarts`:
          positions 0 to 6 read 0 instead of 100. The history reader's position
          5000 back reads 0, as expected.
        - `GrowingCompensationOfComposedSourcesWithUnequalLatencies`: exactly
          positions 1028 to 1033 differ. At 1028 to 1030, 51021 to 51023 are
          read instead of 50510.5 to 50511.5 (the old downmix, including the
          latent ramp's values). At 1031 to 1033, 0 is read instead of 510.5 to
          511.5 (both sources fresh).
        - `AddedFeedbackChannelReadsItsDetachValuesBesideItsContinuingChannel`:
          the transition compile reports "GraphJit transition input suffix
          mirrors channels read at different delays".
      - *Decision (human co-author, 2026-11-09).* A fresh start whose states
        disagree in one region uses option A. Only the first generation's
        compile becomes a cutover from an empty graph, with a transition root.
        `GraphExecutor` runs its transfers when it initializes the first
        generation and starts it in the transition phase. A no-predecessor
        compile that the manual-control recompile requests stays steady-only.
        The request must therefore tell the two apart. The other options are
        rejected for their behavior or cost:
        - private steady storage for one of the readers would copy every block
          to fix startup;
        - an exception to the fresh-value rule.
      - `CompatibleCodeReplacesSteadyCodeOfGenerationWithTransitionRoot`
        (gap: a realtime-code replacement for a generation compiled with a
        transition root).
        - Intent:
          - node_presentation_and_manual_controls_direction.md: dynamic and
            constant code for one structural realization share its canonical
            `NodeLayout`, and `stage_realtime_code()` changes the steady Tick
            operations;
          - `ExecutionGeneration::realtime_code` (graph_executor.h): a
            compatible steady-code replacement changes only the operations used
            after the transition phase;
          - `activate_pending()` swaps the code only once the phase is `steady`.
        - The test drives `GraphExecutor` with `downmixed_rewire_module`:
          - the original graph as the first generation;
          - its rewired successor compiled as a cutover with a transition root;
          - the rewired graph compiled again without a predecessor, as the
            manual-control recompile does, staged through `stage_realtime_code()`.
        - Expects it accepted, not active while the transition root runs, and
          active after the next block.
        - Expected to fail: `compatible_realtime_code()` compares the whole
          `storage_size` and every region, including the structural graph's
          transition-only suffix, so `stage_realtime_code()` throws
          `std::invalid_argument`.
      - *Eleventh collaborator run (2026-11-09): 825 of 829 tests pass.*
        `CompatibleCodeReplacesSteadyCodeOfGenerationWithTransitionRoot` fails as
        predicted: `stage_realtime_code()` throws `std::invalid_argument` ("GraphExecutor
        realtime-code replacement is not layout-compatible"). The other three
        fail as in the tenth run.
      - *Decisions (human co-author, 2026-11-09).*
        - Compiler-owned storage of a node under no symbolic node is not
          preserved either. Such a node behaves like a node the edit adds. For
          example, consumers then read zero bytes, not the old node's values, in
          its output latency window.
        - A `detach()` is a first-class structure, not a node. It is called on a
          node or a node's port in the source. Its structures (timelines,
          alignment rings) are identified across graphs in this order:
          - by its producer port, when that port has an identity;
          - then by its consumer port, when that port has an identity and the
            producer port is missing or does not tell the detach apart;
          - then by its latency and initial value.
        - The collaborator's earlier claim, that an anonymous consumer's detach
          loop would restart its alignment ring, does not respect the structure
          of C++ node graphs and is withdrawn.
        - Both follow from one rule already stated in
          sequential_port_storage_planning.md: observable state belongs to
          whatever owns it, and survives an edit exactly when that owner is
          identified in both graphs. Storage only serves that rule.
          - A node's `State` and its ports' windows belong to the node.
          - A Tick output's storage belongs to its producer port.
          - A detach's structures hold values derived from what its producer
            produced, so its producer port identifies them first.
          - The values an input's read delay has not yet let it read belong to
            that input, so an anonymous or new consumer of a surviving detach
            starts its own window fresh, which the code already does.
          - Questions of storage identity are answered by this rule, not by a
            new decision.
        - Not yet implemented; reproduction tests come first.
        - `AnonymousFeedbackLoopStartsFreshAtAnEdit` (not yet run).
          - `configured_unequal_latency_projected_sample_feedback_graph()` builds
            the unequal-latency routed loop without source identities. The test
            checks that none of its nodes has a stable identity, so neither has
            its detach.
          - Activating a recompile at index 64 must then behave like the same
            graph started fresh at index 64: the converted node's reads, which
            restart with its `State`, equal those of a fresh run from 64.
          - Expected to fail, though not certain, in the converted node's reads
            after its first 6 positions. The loop's alignment ring and routed
            timeline still migrate by bundle handle, so the timeline writer mixes
            source frames from before the edit into those reads.
          - Implementing the rule will also move the six tests listed below onto
            nodes with identities, since they test migration itself.
      - *Twelfth collaborator run (2026-11-09): 829 of 830 tests pass.* Every
        earlier fix passes. `AnonymousFeedbackLoopStartsFreshAtAnEdit` fails as
        predicted: the first call after the edit matches the fresh run, then from
        the call at 68 on the converted node reads values of the old loop (for
        example 8.18 instead of 0.25).
      - *Identity rule (2026-11-09; collaborator build and test run pending).*
        - `raw_region_node_identity()` (connection_plan.cpp) now returns nothing
          for a node under no symbolic node.
          `raw_region_node_identity_text()` puts a marker in its place, and
          `owned_raw_region_identity()` declares an identity that contains the
          marker empty, so such a region never migrates. Every compiler-owned
          sample and event region passes through it where it is declared:
          `append_persistent_allocation()`,
          `append_synthetic_persistent_allocation()` and the event
          `append_representation()`.
        - `resolve_detach_identities()` gives each detach the shortest key no
          other detach of the graph shares: `producer=` its detached source
          ports, then also `:consumer=` its consumer port, then also
          `:settings=` its latency and initial value. A part is present only
          when every node it names has an identity. A detach that nothing
          tells apart gets no identity.
          - `SampleDetachIdentities` (sample_storage_plan.cpp) resolves every
            whole-connection detach and every routed contribution's detach once
            per plan. A routed contribution's consumer part also names its
            target channels.
          - `feedback_identity`, `composition_feedback_identity`,
            `routed_feedback_identity` (with its `:alignment:capacity=` ring)
            and `composition_feedback_alignment_identity` now hold that key plus
            only the shape of their bytes: layout, value type, pace, kind and
            capacity.
          - Latency, history, read latencies and initial value left them. A
            detach whose latency changes therefore keeps its structures when its
            producer port identifies it, and a region whose shape changed does
            not migrate, because raw migration skips a size mismatch.
        - An event detach's storage is shared by every consumer of the same
          source, latency and retention. Its identity (producer group, source
          position, latency) already orders producer first; a consumer cannot
          identify a shared structure, so it starts fresh when its producer is
          anonymous.
        - Tests moved onto nodes with identities:
          - `with_node_identities()` (graph_jit_gtest.cpp) puts each concrete
            node of a built graph in a symbolic node of its own.
          - The six migration tests use it. In
            `UnequalLatencySampleFeedbackMigratesAlignmentPrehistory` and
            `...PopulatedAlignmentRing`, `expect_converted_feedback_suffix_equal()`
            already accepts a node `State` that migrates.
          - `ExactSampleDetachFeedback`, `MultipleSampleDetachBranchesMigrateSharedHomeAndFallbackCopy`,
            `ExactTypeEventDetachFeedback` and `FeedForwardEventFanInCompactCarryMigrates`
            now expect the nodes' `State` to continue: the calls after the edit
            follow the earlier calls in the same slots. Their nodes' outputs do
            not depend on `State`, so the values are unchanged.
          - `configured_event_feedback_scc_external_fanout_graph()` and
            `configured_staged_event_fan_in_graph()` return graphs with
            identities, because their tests locate regions by migration
            identity.
          - The three hand-built `GraphJitSampleStoragePlan` tests add identified
            `PlannedGraphNode` entries through `add_identified_test_nodes()`.
          - `sample_feedback_alignment_regions()` matches `:alignment:`.
      - *Thirteenth collaborator run (2026-11-09): 828 of 830 tests pass.*
        `AnonymousFeedbackLoopStartsFreshAtAnEdit` and the six migration tests
        pass.
        - `EventDetachFeedbackFanoutSharesDelayedStream` and
          `EventDetachFeedbackRetainsBurstAcrossTinyBlocks` failed: they locate
          the `graphjit.event.feedback:` region by migration identity on
          anonymous builder graphs, whose identities are now empty.
        - `configured_event_feedback_fanout_graph()` and
          `configured_event_feedback_graph()` now return graphs with identities,
          like the other two fixtures.
        - Every other test that matches migration identities uses module graphs,
          one of those four fixtures, hand-built analyses with
          `add_identified_test_nodes()`, or a producer group without source
          channels, whose identity names no node.
      - *Fourteenth collaborator run (2026-11-09): all 830 tests pass.*
      - *Decision (human co-author, 2026-11-09).* The intended observable
        behavior is implemented before any further optimization.
      - *Remaining observable gaps (2026-11-09).* A search of the normative docs
        and this record finds two, both in graph-revision continuity.
        - A converted or composed input that a rewire or a conflict in shared
          storage moves to transition-only storage keeps one window for the
          composed value, at the input's `T`. When its sources resume at
          different positions, the window holds contributions its sources had
          not yet finalized.
        - An event input owns no in-flight events.
          - sequential_port_storage_planning.md ("Port windows are semantically
            node-owned") gives every Sequential input its history and its
            in-flight values. graph_jit_direction.md repeats this ("each
            Sequential input's resolved history and in-flight values").
          - An event connection's only read delay is a `detach()` latency. But
            `inventory_realtime_port_states()` gives an event input a record for
            its history only, and `inventory_sequential_input_in_flight_values()`
            handles sample connections only.
          - The triggers a detach has not yet delivered therefore live only in
            its feedback ring. They survive an edit only when that ring migrates
            by raw identity, and the event feedback identity includes the
            latency, the producer group and the retention.
          - So a latency change, a rewire, or an anonymous producer loses them.
      - *Reproduction tests (2026-11-09; not yet run).* Their modules are at the
        end of package part 1, now 60,709 of 61,440 bytes.
        - `RewiredComposedInputReadsItsLatentSourceFinalValues`.
          - `revising_tile_rewire_module`: `ConvertedSequenceProbe`'s mono input
            downmixes `tile<iv::stereo>` of `RevisingSampleSource` and the ramp,
            compensated by 7 for the delay node. `RevisingSampleSource` has
            latency 1 and revises each value one position later to its final
            value, `position + 100`. The edit rewires the ramp to the offset
            ramp.
          - The record is `composed` with 7 in-flight values in both graphs.
          - Each source keeps its own in-flight values. The revising source
            owns 6 final ones and resumes at 6 with the value it finalizes after
            the cutover, and the ramp plays its 7 in-flight values first.
          - Expected to fail at position `C + 6` only. The rewired record moves
            to transition-only storage with one window at `T = 7`. It inherits
            the old downmix there, which holds the revising source's frame
            `C - 1` before its revision (1023 instead of 1123).
        - `GrowingEventDetachDeliversItsInFlightEventsFirst`.
          - `event_feedback_module(latency)`: `EventFeedbackA` and
            `EventFeedbackB` in a loop, as in `ExactTypeEventDetachFeedback`, but
            with identified nodes. B reads A's triggers through
            `detach(latency)`. Each node sends one trigger per 8-sample slice.
            The edit at 64 lengthens the detach from 10 to 12.
          - Expects B to receive A's trigger sent at 57 at 67, its in-flight
            value. Positions 74 and 75 are fresh, and later triggers arrive 12
            after they are sent (77, 85, …).
          - Expected to fail at the slice at 64, with no trigger, or earlier,
            in the transition compile. The ring that held the trigger has a new
            identity and starts empty, and no record carries the trigger.
      - *Fixes (2026-11-09; collaborator build and test run pending).*
        - *Realtime-code replacement.* `compatible_realtime_code()` compares a
          replacement with the structural generation's steady prefix only.
          - It checks the replacement's `storage_size` against its own
            `steady_storage_size`, which equals the structural one.
          - It checks the structural generation's non-transition-only regions,
            which `NodeLayoutTransitionBuilder` puts first.
          - It accepts a structural `storage_alignment` that is a multiple of the
            replacement's, since a transition-only region may raise it.
          - The replacement still takes over only once the phase is `steady`.
        - *Separate suffix rings.* In
          `realize_realtime_port_state_transition_storage()`, channels share a
          suffix ring only when their windows end at the same position and have
          the same timeline offset and in-flight count:
          `SuffixTargetGroup::window_end` and `in_flight`. Then one mirror, with
          one delay and one first frame, serves every channel of the ring. Two
          channels of one input may now bind two suffix rings, as aliased tile
          channels already bind two representations.
        - *Each source's own window.* `derived_source_window()` gives each source
          view of a `materialized` or `composed` input its own window:
          - its in-flight count is its read delay minus its latency. The new
            `SampleRealtimePortStateStorageView::producer_latency` comes from the
            connection timings' `source_latency`; a feedback timeline counts
            latency 0;
          - its values resume as in `input_resume_position()`, applied to that
            source;
          - it inherits `[-kept history, min(c_old, T))`;
          - without a source's latency, the input's whole window applies as
            before.
          - `build_steady_storage_transfers()` uses it for every paired-source and
            fresh-only transfer of a converted or composed input.
            `sample_source_views_pair()` now pairs the same producer's channel at
            any read delay, as a `direct` input already did.
          - Still open: a converted or composed input that moves to transition-only
            storage keeps one window for the composed value. When its sources
            resume at different positions, that window is wrong; this happens
            when a rewire or a conflict in shared storage moves it.
        - *Option A.*
          - `ProjectGraphGraphJitRequest::initial_generation` marks the first
            generation; `ProjectGraph` sets it when it has no accepted execution
            graph. `GraphJit::handle_project_graph_transaction()` then calls the
            new `compile_initial_generation()`.
          - That compiles a cutover from the empty graph, with empty predecessor
            requirements and realizations.
          - The result keeps the cutover, marked
            `CompiledGraphCutover::from_empty_graph`, only when NodeStorage
            initialization does not already give every window its fresh value:
            some state needs transition-only storage, or a fresh-only transfer
            writes a value other than its region's declared initial value
            (zero bytes when it declares none).
          - `GraphExecutor::stage()` accepts such a cutover only for a first
            generation. `initialize_first_generation()` prepares and runs its
            transfers right after `NodeStorage::initialize()`, on the staging
            thread. It then records each expiry cursor's activation index and
            starts the generation in its transition phase when it has one.
          - `compile()` and a request without `initial_generation`, such as the
            manual-control recompile, still produce the steady artifact.
        - *Changed test entry point.* `CompensatedInputBesideHistoryReaderReadsItsNeutralValueBeforeItsSourceStarts`
          compiled through `compile()` and ran `NodeStorage` directly, a path that
          option A leaves steady-only. It now compiles the first-generation
          request and runs its cutover as `initialize_first_generation()` does.
          Its expectations are unchanged.
        - *Rename.* `TransitionCursorProgress::activation_ordinal`
          (graph_executor.h) is now `activation_index`: the Sequential cursor's
          value at activation.
        - *Copy cost.* Separate suffix rings made each ring's mirror copy every
          channel of its source representation, doubling the transition root's
          copying for a stereo input whose channels separate.
          `SampleMaterializationPlan::transition_channels` now lists the channels
          a suffix ring holds, and `emit_sample_materialization()` stores only
          those. The total stays one copy per moved channel.
      - No reproduction test yet for an anonymous node's raw regions. Six tests already
        assert that an anonymous node's compiler-owned regions migrate, and that
        contradicts the human co-author's statement that the state of a node
        under no symbolic node is never preserved:
        `UnequalLatencySampleFeedbackMigratesAlignmentPrehistory`,
        `UnequalLatencySampleFeedbackMigratesPopulatedAlignmentRing`,
        `MultipleSampleDetachBranchesMigrateSharedHomeAndFallbackCopy`,
        `FeedForwardEventFanInCompactCarryMigrates`,
        `ExactTypeEventDetachFeedback` and `ExactSampleDetachFeedback`. Their
        fixtures call `configure_package_definition_provider()` directly, which
        skips `consume_builder_node_source_identity()`, so their nodes join no
        symbolic node. *(Confirmed 2026-11-09: it covers compiler-owned storage,
        except a detach's structures; see "Decisions" above. The six tests will
        need nodes with identities.)*
    - *Known gaps, not implemented:*
      - A fresh position in a Sequential input's window is zero-filled
        (`execute_realtime_port_state_transfers()`). A freshly initialized
        feedback timeline holds its `detach()` initial value, which defaults to
        the input's `neutral_value`. *(Addressed by the fixes above.)*
      - When a composition runs before its consumer (`before_execution_position`),
        `specialize_transition_plan()` appends the transition-only input's
        `SampleMaterializationPlan` after that consumer's callback. Only routed
        compositions run before their consumer. *(Addressed by the fixes above.)*
      - A converted or composed input's per-source transfers give each source's
        storage its own fresh value. An input that sums two ordinary producers
        with coefficients 1 and 1 therefore reads twice its neutral value at a
        fresh position. *(Not reachable, 2026-11-08: the registry declares only
        mono and stereo. Mono to stereo uses 1, stereo to mono uses 0.5 and 0.5,
        so every conversion, and every composition of conversions, sums to 1
        per target channel. A realtime composition rejects two contributions to
        one target channel, and the DSL has no fan-in. Per-source fresh values
        therefore compose to the input's neutral value.)*
      - A freshly started generation does not follow the fresh-value rule. An
        input with a non-zero `neutral_value` that reads an ordinary producer's
        storage before that producer's first value reads zero bytes.
        *(Addressed 2026-11-09 where every state with a window in a region agrees
        on its fresh value: `plan_fresh_sample_storage_values()`. Still open
        where they disagree; see the last gap below.)*
      - A moved (transition-only) input whose same producer's latency grew needs
        the 8-byte resume index; lowering reports an error for it instead.
        *(Test: `GrowingLatencyOfRetainedSourceExposesNeutralValues`.
        Addressed 2026-11-09 by the cutover index cell.)*
      - A moved converted or composed input keeps the mirror at its read delay,
        so after a rewire it does not play its in-flight values first. (The
        "mirror" is the `SampleMaterializationPlan` that
        `specialize_transition_plan()` adds to copy the input's steady
        representation into its transition-only suffix ring.) *(Applies to
        `materialized` and `composed` records, not to aliased channels, which
        are `direct`. Tests: `RewiredDownmixedInputReadsItsInFlightValuesFirst`
        and `RewiredDownmixedTileReadsItsInFlightValuesFirst`. Addressed
        2026-11-09 by the cutover index cell.)*
      - A converted or composed input whose window inherits nothing stays
        `fresh_state`, so its fresh positions are not zeroed in shared storage.
        *(Tests: `GrowingCompensationOfDownmixedInputExposesNeutralValues`
        and `GrowingCompensationOfDownmixedTileExposesNeutralValues`. Addressed
        2026-11-09 by `fresh_window_realization()`.)*
      - An input that was disconnected, or only slot-fed, has no predecessor
        record, so when it becomes connected it reads the new source's values from
        before the cutover. *(Also: its fresh claim moves the other readers of
        that storage to transition-only storage instead of itself. Addressed
        2026-11-09 by `make_fresh_input_transition()`.)*
      - `input_resume_position()` recognizes the same producer only between two
        `direct` records, so a `callback_only` predecessor gets `T = c_new`. Its
        input loses the fresh positions that its producer's grown latency
        exposes. (Added 2026-11-09. Test:
        `GrowingSourceLatencyExposesNeutralValues`. Addressed 2026-11-09 by
        `input_single_producer()`.)
      - Existing tests that count records or expect a transition root that only the
        old shared-target rule produced will need new expectations. *(One found
        and changed, 2026-11-09: see "Changed test" above.)*
      - Compiler-owned raw-region identities name a node by its bundle handle,
        so renumbering bundles restarts the region. *(Test:
        `UnequalLatencyFeedbackUnaffectedByAddedLeadingNode`. Addressed
        2026-11-09 for nodes with a stable identity.)* An anonymous node's
        regions still use its bundle handle. That contradicts
        `StableConcreteNodeId`, which deliberately gives an anonymous node no
        identity. Giving its regions an empty identity would restart them at
        every edit. `UnequalLatencySampleFeedbackMigratesPopulatedAlignmentRing`,
        whose builder-made nodes are anonymous, expects them to migrate. This
        needs a decision. *(Decided and implemented 2026-11-09; see "Identity
        rule".)*
      - A composed input whose sources are different producers gets
        `T = c_new` even when one source's latency changed. Its sources'
        values resume at different positions, which one window `[-history, T)`
        cannot describe. (Added 2026-11-09. Test:
        `GrowingCompensationOfComposedSourcesWithUnequalLatencies`. The
        unequal positions arise when the sources' latencies differ and the
        input's read delay changes, not only when a source's latency changes.)
      - Channels of one port that share a suffix ring share one mirror, so they
        must agree on its delay and now also on its first frame. Lowering reports
        an error otherwise, as it already did for the delay. (Added 2026-11-09.
        Test: `AddedFeedbackChannelReadsItsDetachValuesBesideItsContinuingChannel`.)
      - *For discussion (2026-11-09): a fresh start where two states need
        different fresh values in one region.*
        - Example: an input with `neutral_value` 100 and compensation 7 and a
          history reader with neutral value 0, both reading one ramp.
        - One of them needs transition-only storage for its first positions,
          which means the first generation needs a transition root.
        - Today a first generation carries no `CompiledGraphCutover`.
          `GraphExecutor::stage()` rejects one with a cutover.
          `compatible_realtime_code()` rejects a steady-code replacement with a
          cutover, and `ProjectGraph`'s manual-control recompiles stage
          `compile()` results as such replacements.
        - So the first generation's transition root would need its own artifact
          contract, separate from `compile()`'s steady artifacts. That is not a
          cheap fix.
        - Until it is decided, `plan_fresh_sample_storage_values()` leaves such
          a region at zero bytes, as before, and those states read zero.
          *(Test: `CompensatedInputBesideHistoryReaderReadsItsNeutralValueBeforeItsSourceStarts`.)*
        - `ProjectGraph`'s manual-control recompile sends the same request as a
          first generation (`ProjectGraphGraphJitRequest` without a
          predecessor), so `GraphJit` cannot tell the two apart.
        - Observed while checking this, not confirmed by a run:
          `compatible_realtime_code()` also requires an equal `storage_size` and
          equal regions. So a `compile()` replacement already cannot replace the
          code of a generation compiled with transition-only storage, and
          `stage_realtime_code()` throws `std::invalid_argument` for it.
          *(Intended to work; test:
          `CompatibleCodeReplacesSteadyCodeOfGenerationWithTransitionRoot`.)*
        - *Decided 2026-11-09: option A* (see "Decision" above).
  - *Second run (repository owner, 2026-11-07): all 794 tests pass.*
    `iv_edit_latency_benchmark --shape feedback --size 64` now completes: all 26
    edits are accepted. Medians per edit kind are 573 to 587 ms of wall time, against
    the 200 ms target. Of that, `GraphJit` takes 571 to 585 ms: optimize 214 to 217
    ms and codegen 335 to 341 ms, while capture, plan, emit and verify together take
    about 20 ms. Each edit is a transition compile of one module with 3 functions,
    24,395 to 24,462 instructions before optimization and 14,471 to 14,495 after.
    The realtime tick mean is 1,958 to 1,988 µs per 5,333 µs block.
- **Active feature (2026-11-09): one lifetime and ownership model for sample and event
  streams.** Handoff record (development_workflow.md 3.5); move it to
  `docs-dev/historical/` when the feature is complete.
  - *Decision (human co-author, 2026-11-09).* Sample and event streams are implemented
    symmetrically in the lifetime and ownership of their data. The places where they
    differ are listed explicitly; a difference outside that list must disappear.
    Events adopt the sample port time convention of 2026-11-07. The common part is
    implemented once and used by both kinds, rather than duplicated.
  - *Approach (collaborator's choice of the two the human co-author offered).* First
    extract the reusable parts of the sample implementation into utilities, without
    changing sample behavior; then rebuild the event implementation on them.
  - *Normative destination.* sequential_port_storage_planning.md, section "Sample and
    event streams share one lifetime and ownership model" and "Tick event ports need
    bounded time windows"; graph_jit_direction.md, "Port history and latency are
    node-owned semantic state"; the glossary's "Node-owned port state". The
    superseded text is in historical/event_output_future_window_2026-11-09.md. The
    allowed differences: what one position holds (one value, overwritten, or a set of
    events, added to); what a fresh position holds (detach initial value or
    `neutral_value`, or no events); how contributions combine (sum through
    coefficients, or merge by position, source index, then authoring order).
  - *Current event implementation against that destination.*
    - `EventOutputPort` (ports.h) validates against
      `realtime_port_window(block, size, history, latency)`, which is
      `[B - history, B + N + latency)`. Destination: `[B - latency, B + N)`.
    - `EventInputPort::get_block()` returns events at their own timestamps and skips
      events older than the block. Destination: events reach the input
      `read_latency` later than their source authored them, and none arrive late.
    - `plan_sample_latency_compensation()` (connection_plan.cpp) assigns
      compensation to sample connections only, and `EventSourcePlan` has no
      `read_latency`. Destination: one path-latency alignment over both kinds.
    - `inventory_realtime_port_states()` gives an event output two records
      (`tick_output_history`, `tick_output_latency`) and an event input its history
      only; `inventory_sequential_input_in_flight_values()` covers sample
      connections only. Destination: the sample record shapes.
    - `RealtimePortStateRole::tick_output_latency`,
      `EventRealtimePortStateFutureSource` and
      `EventRealtimePortStateRealization::retained_future_sources` exist only for
      the future window; the cutover seeds future events through them.
    - Event carry commit (`iv_graph_jit_commit_event_carry()`) keeps
      `[end - history, end + latency)`; event feedback appends shift by
      `loop_extra_latency` only, not by source latency.
    - Event detach structures are identified by producer group, source position
      and latency (lowering_plan.cpp), not through `resolve_detach_identities()`.
    - Event transition state has no transition-only storage:
      `realize_realtime_port_state_transition_storage()` rejects it.
  - *Milestones.*
    - M0, done: the normative destination above.
    - M1: shared utilities extracted from the sample implementation and used by it,
      with no change to sample behavior. Events still use their own code, so every
      test should still pass. Planned parts: path-latency alignment, port-state
      inventory, in-flight counts, detach identity parts, transition windows
      (`make_transition()`, `input_resume_position()`, `derived_source_window()`),
      claim-based conflict resolution, and transition-only bookkeeping (suffix
      groups, expiry cursors, cutover cells).
    - M2: events rebuilt on those utilities under the new convention: authoring
      window, read latency with compensation, delivery restamped by read latency
      (a detach's shift becomes one case of it), one output record, input
      in-flight records, event detach identities, event transition-only storage;
      removal of the future-window roles.
    - M3: tests. Tests that encode future stamping change
      (`EventFeedbackSccRetainsAuthoredFutureEvents`,
      `EventFeedbackSccPersistentRingRetainsAuthoredFutureEvents`, the
      `RetainedTriggerEventSource` tests, and other uses of
      `LatentEventFeedbackA` and `PersistentLatentEventFeedbackA`); new tests cover
      event compensation, event in-flight ownership and the event authoring window.
      `GrowingEventDetachDeliversItsInFlightEventsFirst` and
      `RewiredComposedInputReadsItsLatentSourceFinalValues` are pending runs.
  - *Expected breakage.* During M2, event lowering and event tests do not build or
    pass until the event layer is complete. Sample tests must keep passing
    throughout.
  - *Representation consequence, not friction.* An event carries its timestamp, so a
    read delay cannot be a storage offset as it is for samples: an event input with a
    nonzero read delay receives a copy of its window restamped by that delay, as a
    detach's delayed stream already is. The copy costs one event write per delivered
    event.
  - *M1 status (2026-11-09; collaborator run: 830 of 832 tests pass).* Extracted,
    each still called for samples only:
    - connection_plan.cpp: `plan_latency_compensation()` (was
      `plan_sample_latency_compensation()`) aligns `IncomingStreamPath` records
      through `align_incoming_paths()`; `append_sample_incoming_paths()` and
      `summarize_sample_read_latencies()` are the sample hooks.
      `in_flight_extent()` and `record_input_in_flight()` hold the in-flight rule
      and the input record update. `detach_identity_port()` and
      `detach_identity_settings()` (connection_plan.h) build detach identity parts;
      `SampleDetachIdentities` uses them, with unchanged identity text.
    - realtime_port_state_transition.cpp: `StreamSourceTiming` (producer port and
      channel, read delay, producer latency, detach timeline) with
      `sample_source_timing()`, `single_producer()`, `sample_input_sources()`;
      `input_resume_position()`, `derived_source_window()` (now returning
      `SourceWindow`), `apply_input_window()` and `make_fresh_input_transition()`
      take timings, a resume position and a fresh-window kind instead of sample
      realizations; `StorageClaim`, `storage_claims_agree()` and
      `settle_storage_claims()` hold claim settlement for
      `resolve_sample_transfer_conflicts()`.
    - Expected: all tests pass except the two reproduction tests still pending
      (`RewiredComposedInputReadsItsLatentSourceFinalValues`,
      `GrowingEventDetachDeliversItsInFlightEventsFirst`). Observed in that run:
      exactly those two fail, as predicted.
      - `RewiredComposedInputReadsItsLatentSourceFinalValues`: only position 1030
        (`C + 6`) differs; it reads 1023 instead of 1073, the downmix of the
        revising source's final value 1123 and the ramp's 1023.
      - `GrowingEventDetachDeliversItsInFlightEventsFirst`: the slice at 64
        receives no trigger instead of the in-flight trigger at 67.
    - Transition-only bookkeeping (suffix groups, expiry, cutover cells) is not
      extracted yet. `realize_realtime_port_state_transition_storage()` already has
      a separate event suffix path (`EventSuffixTargetGroup`) that differs from the
      sample one; the shared shape is decided when M2 rebuilds the event path.
    - `same_producer_port()` ignores the producer channel, as before. That is
      correct: every channel of one Tick output shares its latency and so its
      finalization frontier, which is what the resume position depends on.
  - *M2 representation decision (collaborator, 2026-11-09; a storage choice, no
    observable effect).* A latent Tick event output's retained streams hold each event
    at the position where it becomes final, its authored position plus the output's
    latency. The callback still authors at the event's own position, in
    `[B - latency, B + N)`; the merge from the callback sequence into retained
    storage adds the latency. Reasons: an event carries its timestamp, so every read
    delay is a restamping copy; a latent output already needs that merge, because a
    new event may land among events it authored earlier; and in that frame every
    consumer whose read delay is the source latency (no compensation) reads the
    stream without a copy, and the existing group, carry, ring and detach pipeline
    keeps its time frame. The M0 sentence "Storage files each event at the position
    it was authored for", written earlier the same day, was removed from
    sequential_port_storage_planning.md, graph_jit_direction.md and the glossary,
    since the same section leaves representations free.
  - *M2 status (2026-11-09; not yet built).*
    - Connection analysis (connection_plan.h/.cpp):
      `EventDeliveryPlan::read_latency`; `append_event_incoming_paths()` feeds
      event deliveries to `plan_latency_compensation()`; event input records get
      in-flight counts through `record_input_in_flight()`; an event output has one
      `tick_output_history` record of `history + latency`;
      `RealtimePortStateRole::tick_output_latency` is gone; event group retention
      adds each target's compensation.
    - Authoring window: `tick_output_authoring_window()` (ports.h);
      `EventOutputPort` validates `[B - latency, B + N)`.
    - Restamping: `EventMergePlan::source_delays`, emitted as a trailing `delay`
      argument of `iv_graph_jit_merge_event_sequence()` and
      `iv_graph_jit_merge_ordered_event_sequence()`. The raw output merge, both
      fan-in merges and the single-source group merge delay each source by its
      latency.
    - Compensation: first a per-target delayed materialization
      (`EventMaterializationPlan::delay_samples`); replaced by compensation in
      producer-group streams (see "Fixes" after the third M2 run).
    - Detach: a connection detach's feedback append reads the group stream through
      `EventFeedbackPlan::selects_final_window`: each slice copies the events that
      became final in it, `[index, index + block_size)`, so an event added among
      earlier ones is still delivered once (the four feedback helpers take
      `select_final_window`, `window_begin`, `window_extent`). A per-source detach
      reads the callback sequence and delays it by the source latency plus the
      detach latency.
    - Realizations: `EventRealtimePortStateStorageView::timeline_offset` (output
      views `+latency`, compensated input views `-compensation`, detach streams and
      transition suffixes 0); `EventRealtimePortStateSourceTiming` per delivery;
      `EventRealtimePortStateFutureSource` and `retained_future_sources` removed.
    - Transitions: event input transitions use `apply_input_window()` with
      `event_input_sources()`; event transfers carry
      `source_timeline_offset`/`target_timeline_offset`, select by the source offset
      and restamp by the difference; the future-source seeding is removed.
  - *Still open in M2 (not implemented).*
    - Event claims and fresh windows: `resolve_sample_transfer_conflicts()` has no
      event counterpart, and an event input that the predecessor lacks gets no
      `make_fresh_input_transition()`. A new consumer of shared event storage can
      therefore see the producer's old events in its window, against "do not
      fabricate old consumer history". *(Resolved 2026-11-10: event fresh windows
      and claims.)*
    - An event transition-only input suffix is mirrored from its steady binding
      from the cutover on without skipping the positions its inherited in-flight
      window already holds (no cutover cell for events). *(Open; see "Remaining"
      below.)*
    - A fan-in input whose sources need different compensation is rejected by
      `target_compensation()` with an explicit error. *(Resolved 2026-11-10:
      compensation in producer-group streams and per-target partitions.)*
    - Persisted capture of a latent event output (`tick_invocation_frame.cpp`)
      records the callback window `[B, B + N)`, not the positions that became final.
      *(Resolved 2026-11-10: a record covers what its block finalizes.)*
    - Event detach structures are still identified by producer group, source and
      latency, not through `resolve_detach_identities()`. The in-flight events now
      also transfer through the input's record. *(Open, cleanup; see "Remaining".)*
    - The feedback cursor plumbing (`initialize_event_feedback_cursors_after_carry_restore()`
      and the cursor allocas) is no longer read by any feedback append.
      *(Removed 2026-11-10.)*
    - The compatibility runtime's `EventInputPort` (ports.h) reads events at their
      own timestamps. *(Withdrawn 2026-11-10: it is the facade GraphJit callbacks
      use, and it only selects a window from storage that already holds events at
      the input's positions.)*
  - *Expected test changes (M3).* Tests whose nodes author after their block or
    expect events at their authored timestamps through a latent output now fail,
    for example the `LatentEventFeedbackA`, `PersistentLatentEventFeedbackA` and
    `RetainedTriggerEventSource` tests.
  - *First M2 run (collaborator build and test run, 2026-11-09): 824 of 832 tests
    pass.* `GrowingEventDetachDeliversItsInFlightEventsFirst` now passes: its
    in-flight trigger transfers through B's input record.
    `RewiredComposedInputReadsItsLatentSourceFinalValues` still fails (sample gap,
    unchanged). The other seven failures:
    - Five tests threw "realtime event output timestamp is outside the current
      latency + block window": their nodes authored after their block
      (`RetainedTriggerEventSource`, `LatentEventFeedbackA`,
      `PersistentLatentEventFeedbackA`, `PersistentLatentBoundaryEventFeedbackA`).
    - `InventoriesStableNodeOwnedRealtimePortState` counted the removed event
      latency record.
    - `SeparateEventOutputAndInputStateNeedsNoTransitionRoot` found 2 event
      transfers instead of 3. That exposed a gap: a producer group's own stream
      also holds its sources' latency positions, which belong to the outputs, and
      M2 had dropped the seeding that copied them into the successor's stream.
  - *Fix after the first M2 run.* `EventRealtimePortStateOutputSource` and
    `EventRealtimePortStateRealization::retained_output_sources` name, for an input
    whose retained storage is its producer group's own stream, each latent source
    output. `build_steady_storage_transfers()` seeds each output's latency positions
    `[-latency, 0)` into that stream once, as a supplemental transfer with target
    offset `+latency`, unless the stream is the output's own storage.
  - *M3 test updates after the first M2 run.*
    - `RetainedTriggerEventSource` now authors `B - 5` (inside its latency window,
      before the event it authored at the previous block's end - 3), `B + 5` and
      `B + N - 3`. `CompactRetainedEvents`,
      `SeparateEventOutputAndInputStateNeedsNoTransitionRoot` and
      `FeedForwardEventFanInCompactCarryMigrates` expect the consumer to read them
      `latency` later, in position order (67 before 69 in the second call).
    - `LatentEventFeedbackA`, `PersistentLatentEventFeedbackA` and
      `PersistentLatentBoundaryEventFeedbackA` author `latency` positions earlier
      than before, so consumers that read at the output's latency see the same
      positions. A detach now copies each event when it becomes final rather than
      when it is authored, so each feedback ring or carry holds one event fewer at
      a root-call boundary: the expected carry counts and ring write indices drop
      by one (`EventFeedbackSccRetainsAuthoredFutureEvents`,
      `EventFeedbackSccPersistentRingRetainsAuthoredFutureEvents`,
      `EventFeedbackSccComposesLatencyHistoryAndConversion`).
    - `InventoriesStableNodeOwnedRealtimePortState` expects 6 records and one
      event output record of 24.
  - *Second M2 run (collaborator, 2026-11-09): 831 of 832 tests pass.* Only
    `RewiredComposedInputReadsItsLatentSourceFinalValues` fails, as before (the
    sample gap). Package part 2 first exceeded its 61,440-byte limit by 16 bytes;
    the new test-node comments were shortened.
  - *Open items reassessed against observable behavior (2026-11-09).*
    - The event suffix's missing cutover skip is not observable today. When an
      event state moves to transition-only storage, `specialize_transition_plan()`
      clears the migration identity of its steady stream, so the steady stream
      holds no pre-cutover event at the input's in-flight positions; the only
      events it receives before the mirror reads it are the seeded latency
      positions of its sources, which lie after the window.
    - An added consumer that reads a shared stream directly counts as a second
      user in `classify_shared_successor_storage()`, which moves the surviving
      state to transition-only storage and clears the stream. One that reads it
      through a materialization (conversion or compensation) is not counted, so
      the surviving state's transfer fills the stream it reads.
  - *Reproduction tests (2026-11-09; not yet run).* Their modules are at the end of
    package part 4, now 59,682 of 61,440 bytes.
    - `AddedEventConsumerReadsNoEventsFromBeforeItsCutover`.
      - `added_event_consumer_module(added)`: `MidiEventSource` (note-ons at 5 and
        17, a note-off at 9, every block) read by `RetainedMidiEventConsumer`
        (history 160), and with `added` also by `PersistentEventFeedbackConsumer`
        (trigger, history 320) through the MIDI-to-trigger conversion.
      - Expects the survivor to keep its history (6 events in `[-96, 128)`) and
        the added consumer to read only 69 and 81.
      - Expected to fail with 4 events, first 5: the survivor's transfer fills the
        group stream, and the added consumer's materialization reads its
        pre-cutover note-ons.
    - `EventFanInAlignsSourcesOfUnequalLatency`.
      - `configured_unequal_latency_event_fan_in_graph()`: `RetainedTriggerEventSource`
        (latency 8) and `TriggerEventSource` (latency 0) fan in to
        `RetainedTriggerEventConsumer` (history 8). Both deliveries have read
        latency 8.
      - Expects the consumer to read both sources 8 positions late: 3, 11, 13, then
        67, 69, 71, 75, 77.
      - Expected to fail compiling, with "GraphJit event fan-in whose sources need
        different latency compensation is not implemented"
        (`target_compensation()`).
  - *Third M2 run (collaborator, 2026-11-09): 831 of 834 tests pass.* Both
    reproduction tests fail as predicted: the added consumer reads 4 events, first
    5; the fan-in fails to compile with the "different latency compensation" error.
    `RewiredComposedInputReadsItsLatentSourceFinalValues` fails as before.
  - *Fixes (2026-11-09; collaborator build and test run pending).*
    - *Event fresh windows and claims.* `event_fresh_window_realization()`: an event
      input the predecessor lacks gets `make_fresh_input_transition()`, and one
      whose window inherits nothing gets that kind from `apply_input_window()`.
      Either claims its positions in the stream it reads with a fresh-only
      transfer (`source_access == immutable_empty`, empty inherited range), which
      leaves them without events. `resolve_event_transfer_conflicts()` builds a
      `StorageClaim` per event transfer, keyed by target stream and source index,
      keeps seeding transfers and an output's own unchanged-latency transfer as
      native, and settles each stream with `settle_storage_claims()`, the same
      code the sample conflicts use. A moved state's seeding transfers stay. A
      fresh transition-only event input gets an empty suffix. Validation and
      execution accept a fresh-only transfer, which reads nothing. A fan-in stream
      with a source-index sidecar that the input does not select from is not
      claimed (open).
    - *Compensation in producer-group streams.*
      `EventProducerGroupPlan::source_compensations` keys each group by its
      readers' per-source compensation, so a group's stream holds each source's
      events where its readers read them: every merge into it delays a source by
      its latency plus its compensation, its retention counts the read latency
      ahead of the block, the raw output stream serves a single-source group
      directly only without compensation, and the group's raw identity names its
      compensation. An input's view of its group stream therefore has offset 0,
      and the seeding of an output's latency positions uses
      `EventRealtimePortStateOutputSource::stream_delay`. This replaces the
      per-target delayed materialization of the first M2 pass:
      `target_compensation()`, `EventMaterializationPlan::delay_samples` and the
      materialization helper's `delay` argument are removed. Detach lookups find
      a connection's group by membership, since groups of the same sources may
      differ in compensation. A connection whose targets need different
      compensation for one source is rejected with an explicit error (open).
  - *Fourth M2 run (collaborator, 2026-11-10): 832 of 834 tests pass.*
    `EventFanInAlignsSourcesOfUnequalLatency` passes.
    `AddedEventConsumerReadsNoEventsFromBeforeItsCutover` failed only in
    `run_across_graph_edit()`: the surviving consumer's 160-position transition
    root had not expired by 128. The test now runs to 256 and also checks the
    calls after the transition root.
  - *Open items without a reproduction test (2026-11-10).*
    - Event detach identities: not observable. The input's record now carries a
      detach's in-flight events, and an anonymous or new consumer's fresh claim
      clears the stream, so raw migration of the delayed stream is only a
      fallback. Cleanup.
    - The feedback cursor plumbing is dead code. Cleanup.
    - The "compatibility runtime" item is not a gap: `EventInputPort` is the facade
      GraphJit's callbacks use, and it only selects a window from storage that
      already holds events at the input's positions. Withdrawn.
    - Persisted capture of a latent output. *Decision (human co-author,
      2026-11-10, after the collaborator confirmed that Tick/persisted outputs may
      declare latency):* block `B`'s record covers what that block finalizes,
      `[B - latency, B + N - latency)`, with its disposition, for sample and event
      outputs alike. coverage_and_background_evaluation.md is updated; the
      superseded paragraph is in
      historical/persisted_recording_callback_block_2026-11-10.md. Today
      `TickInvocationFrame` records `[B, B + N)` of the callback storage for both
      kinds.
  - *Reproduction and coverage tests (2026-11-10; not yet run).* New package code
    is in a fifth package part (`part_5`, 4.2 KB), since part 4 was full.
    - `EventInputIsCompensatedForItsNodesLatentSampleInput` (coverage):
      `CompensatedTriggerProbe` (sample and trigger inputs) reads a ramp of latency
      7 and `TriggerEventSource`. Expects read latency 7 and triggers at 10, then
      70 and 74. Expected to pass.
    - `RoutedEventConnectionCompensatesEachTargetOnItsOwn`:
      `configured_routed_unequal_compensation_event_graph()` drives a subgraph's
      event input that feeds the probe (compensation 7) and
      `RetainedTriggerEventConsumer` (none), one authored connection with two
      targets. Expected to fail compiling with "GraphJit event connection whose
      targets need different latency compensation for one source is not
      implemented".
    - `AddedConsumerOfIndexedEventFanInReadsNoEventsFromBeforeItsCutover`:
      `configured_staged_event_fan_in_graph(observed)` adds an acyclic
      `PersistentEventFeedbackConsumer` (history 320) reading the staged fan-in,
      whose stream has a source-index sidecar. Expects 10 events after the cutover,
      66 to 127. Expected to fail, either in the cutover's preparation ("event
      transition target has inconsistent source identity": the surviving loop
      reader's history transfer into the indexed stream names no source index) or
      with 12 events, first 58 (the added consumer's fresh window is not claimed).
    - `PersistedLatentTickOutputsRecordWhatEachBlockFinalizes`:
      `RevisingCaptureSource` (persisted sample and trigger outputs, latency 1)
      writes each sample as its position and revises it during the next position
      to 1000 plus its position, and adds a trigger at each block's last position
      and one at the position before the block. The test drives the generated root
      through a real `TickInvocationFrame` for blocks at 0 and 64 and decodes the
      queued records (`captured_records()`). Expects sample records `[-1, 63)` and
      `[63, 127)` holding revised values (999 ... 1062, 1063 ... 1126), and event
      records with the event at -1, then the two events at 63. Expected to fail:
      the records begin at 0 and 64, the samples hold 1000 ... 1062 and the
      unrevised 63, and the event records hold 63 and 127.
  - *Fifth M2 run (collaborator, 2026-11-10): 834 of 838 tests pass.*
    - `PersistedLatentTickOutputsRecordWhatEachBlockFinalizes` failed as predicted
      (records begin at 0 and 64, unrevised last values, events at 63 and 127).
    - `AddedConsumerOfIndexedEventFanInReadsNoEventsFromBeforeItsCutover` failed
      in the cutover's preparation: "event transition target has inconsistent
      source identity".
    - `RoutedEventConnectionCompensatesEachTargetOnItsOwn` failed for a test
      reason: its graph builder passed the ramp's latency argument without a
      registered type. Its graph is now `routed_unequal_compensation_module`.
    - `RewiredComposedInputReadsItsLatentSourceFinalValues` failed as before.
  - *New reproduction test (2026-11-10; not yet run).*
    `RecompiledEventFanInOfUnequalLatencyReadsEachEventOnce`: the unequal-latency
    fan-in with identified nodes, recompiled across a cutover at 64. Expects the
    steady reads (67, 69, 71, 75, 77; then 131 ... 141). Expected failure before
    the fixes below: 69 twice. The input's one in-flight window `[-8, 8)` also
    covers the latent source's latency positions, which are seeded as well; the
    two claims disagree, the input moves to transition-only storage, and its
    mirror copies the seeded 69 again (the mirror-skip gap, observable here).
  - *Fixes (2026-11-10; collaborator build and test run pending).*
    - *Per-target compensation in one connection.* `plan_event_groups()` partitions
      a connection's realtime targets by their per-source compensation; the
      connection joins one group per partition, and
      `EventProducerGroupPlan::connection_targets` (parallel to
      `connection_indices`) names the targets that read it. Lowering binds
      `group_targets(group, connection_index)` instead of every realtime target.
    - *Persisted capture records what each block finalizes.* Sample capture shifts
      its recorded range and read index back by the output's latency. Event capture
      keeps `EventCaptureSlot::pending_events` (sized off the audio thread from the
      output's rate and latency): each block records the pending events it
      finalizes and its own events in `[B - L, B + N - L)`, earlier-authored first
      at an equal position, and keeps the rest pending; a voided block erases its
      window; an untouched block with pending events publishes just those
      positions. The `TickInvocationWorkspace` capture tests in
      persisted_data_store_gtest.cpp used latency 1 with expectations of the old
      rule; their plans and bindings now use latency 0, since they test capture
      mechanics.
    - *Whole indexed fan-in streams.* An input reading a whole stream with a
      source-index sidecar transfers each event with its sidecar index from the
      predecessor (`copies_source_indices` in execution); without a predecessor
      sidecar it moves to transition-only storage. Its fresh window claims the
      stream too.
    - *One window per source in a fan-in.* A group whose sources need different
      compensation keeps a source-index sidecar (`requires_source_identity`). An
      input reading such a whole stream transfers one window per source, from
      `derived_source_window()` with `EventRealtimePortStateSourceTiming::source_index`;
      a steady event transition may now have several transfers.
  - *Still open (2026-11-10).*
    - `RewiredComposedInputReadsItsLatentSourceFinalValues`: a composed sample
      input moved to transition-only storage keeps one suffix for the composed
      value, and its mirror copies the steady composition, which reads every
      source live. Where one source still plays its in-flight value and another
      has resumed, neither can hold the mix. Planned fix: the transition root
      points each composition source at its own suffix ring (window and mirror per
      source, the direct-input suffix code with its cutover cell).
    - The event mirror skip: an event input moved to transition-only storage still
      mirrors its steady stream from the cutover on. With per-source windows, no
      known graph reaches it; not implemented.
  - *Sixth M2 run (collaborator, 2026-11-10): 837 of 839 tests pass.* All new event
    tests pass except `AddedConsumerOfIndexedEventFanInReadsNoEventsFromBeforeItsCutover`
    (12 events, first 58): the surviving loop reader's per-source claims were keyed
    by source index and its whole-stream fresh competitor by none, so they were
    never compared. Fix: `resolve_event_transfer_conflicts()` keys claims by stream
    only, and `StorageClaim::lane` (the source index a claim fills) makes claims on
    different sources of one stream disjoint.
  - *Composed-input design (2026-11-10; implemented, collaborator build and test run
    pending).* For a `composed` sample record
    whose sources do not all pair, only the unpaired sources need transition-only
    storage:
    - paired sources (same producer, `sample_source_views_pair()`) keep their
      steady per-source transfers (`derived_source_window()`);
    - each unpaired source gets a source suffix ring that stands in for the current
      source view's storage (same geometry and timeline offset): the predecessor
      source's window by `derived_source_window()`, then a mirror from the new
      source's ring from that window's end, as a `direct` input's suffix is filled;
    - the transition root's `SampleCompositionPlan` reads that source from its
      suffix (the `SampleCompositionInputPlan` is re-pointed, read latency
      unchanged). No new emission features are needed.
    - Implementation: `sample_sources_partially_pair()` makes such a record
      `transfer_to_steady_storage`; `build_steady_storage_transfers()` gives each
      rewired source a transfer with `SampleRealtimePortStateTransfer::composition_source`
      and `target_transition_only`; `realize_realtime_port_state_transition_storage()`
      allocates its ring (a compact carry expands to its working ring) and a cutover
      cell; validation accepts a source suffix of a steady state;
      `specialize_transition_plan()` re-points the matching
      `SampleCompositionInputPlan` (matched by channel, read latency and retained
      NodeStorage offset), adds the mirror after the new source's step, and points
      the transition realization's composition source at the suffix. Any source
      suffix makes the cutover need a transition root.
  - *Seventh M2 run (collaborator, 2026-11-10): all 839 tests pass.*
  - *Reproduction tests (2026-11-10; not yet run).* Package part 5 is now 9.4 KB.
    - `LatentEventOutputReadDirectlyKeepsItsUnfinalEventsAcrossARecompile` and
      `...AcrossALatencyChange`: `latent_direct_event_module(latency)`:
      `LatentTriggerSource` (history 8, the given latency; authors `B - 1`, `B + 5`
      and `B + N - 2`) read by `RetainedTriggerEventConsumer` (history 8), which
      reads the output's own retained stream. Recompiled with latency 4, then
      changed from 4 to 6, at 64. Expects the output's event authored at 62, not
      final at the cutover, read at 66 (resp. 68 after 2 fresh positions).
      Expected failure: `classify_shared_successor_storage()` sees two direct
      users of the output's own stream, moves both states to transition-only
      storage and clears the stream; the seeding skips the output's own storage,
      so nothing restores the unfinal event (66 resp. 68 missing; counts 2).
    - `PersistedLatentPacedSampleOutputRecordsWhatEachBlockFinalizes`:
      `RevisingPacedCaptureSource` (persisted samples at pace 2, latency 1 value)
      through a real `TickInvocationFrame`. Expects each record one value earlier
      than the block's lattice range (computed with `try_project_onto_lattice()`),
      holding revised values. Expected to pass if latency counts values of the
      output's pace, as the capture assumes; a failure would show otherwise.
  - *Cleanup (2026-11-10).*
    - The feedback cursor plumbing is removed from lowering.cpp: the cursor
      allocas, `initialize_event_feedback_cursors_after_carry_restore()`, and the
      cursor parameter of `emit_event_feedback_append()` and the event operation
      emitters. graph_jit_direction.md's status text (point 12, and the
      lifecycle paragraph) now describes the final-window append.
    - `EventFeedbackSccRetainsAuthoredFutureEvents` and
      `EventFeedbackSccPersistentRingRetainsAuthoredFutureEvents` are renamed
      `...RetainsUnfinalLatencyEvents`; the run records above keep the old names.
    - Stale comments refreshed: `realize_realtime_port_state_transition_storage()`
      and `plan_fresh_sample_storage_values()` (realtime_port_state_transition.h),
      `inventory_sequential_input_in_flight_values()` (connection_plan.cpp).
  - *Eighth M2 run (collaborator, 2026-11-10): 840 of 842 tests pass.* Both
    `LatentEventOutputReadDirectly...` tests fail as predicted (counts 2; 66 resp.
    68 missing). `PersistedLatentPacedSampleOutputRecordsWhatEachBlockFinalizes`
    passes: latency counts values of the output's pace.
  - *Fix (2026-11-10; collaborator build and test run pending).* A Tick output's
    storage belongs to its producer port:
    - `classify_shared_successor_storage()` no longer moves an output's own
      transition when several direct users share its stream; only the readers
      move to transition-only storage;
    - `resolve_event_transfer_conflicts()` counts every event output transfer into
      its own storage as native, whatever restamp (a latency change) or window
      growth it has, so a reader that disagrees moves instead.
    - Sample outputs keep their narrower native rule (same producer, no shift, no
      fresh positions), since there a grown output window and a reader's native
      claim could both be native and disagree. Whether a sample output whose window
      grows can lose its values to a larger reader's claim is unchecked.
  - *Ninth M2 run (collaborator, 2026-11-10): all 842 tests pass.*
  - *Sample counterpart (2026-11-10; test not yet run).*
    `GrowingLatentSampleOutputBesideItsReaderKeepsItsRevisableValues`:
    `latent_window_growth_module(history)` (`LatentWindowHistorySource`, latency 2,
    read by `LatentWindowConsumer`, history 4), history grown from 3 to 6 at 64.
    The reader's window covers one of the output's newly exposed positions with an
    old value; its claim is native and the grown output's is not, so the output
    moves to transition-only storage. Expects every value the reader reads, in
    five blocks, to be its position's final value. Predicted to pass: a sample
    output in transition-only storage mirrors its suffix, latency positions
    included, back into its steady ring every block (`retained_before = latency`),
    which the event side lacked.
  - *Tenth M2 run (collaborator, 2026-11-10): all 843 tests pass.*
    `GrowingLatentSampleOutputBesideItsReaderKeepsItsRevisableValues` passes as
    predicted: no sample counterpart of the event output-own-storage gap.
  - *Remaining (2026-11-10).* The feature's normative destination is implemented for
    every case the tests reach. These items remain:
    - *Latency compensation and feedback.* `plan_latency_compensation()`
      (connection_plan.cpp) aligns nothing inside a cyclic region, and
      `append_sample_incoming_paths()` / `append_event_incoming_paths()` skip every
      connection with a detached source. The two parts differ:
      - *Detached (feedback) inputs: a logical consequence, not a gap.* An SCC
        exists only because one of its edges carries a `detach()` delay, and a
        feedback input's path latency is the node's own output path latency plus
        the loop's latency. Aligning it with the node's other inputs would need a
        negative delay, so its read delay is the authored one. Once the loop's
        forward edges are aligned, the loop shares one timeline and a feedback
        input reads it consistently.
      - *Non-detached edges inside an SCC, and an SCC's output path latency:
        deferred, fixable.* The code comment says "Feedback-aware SCC latency is
        deliberately deferred": a node inside an SCC whose inputs have unequal
        path latency reads them unaligned, and an SCC node reports only its
        internal latency as its output path latency, so nodes downstream of an SCC
        are compensated against an underestimate. The SCC's non-detached edges are
        acyclic (`SccRegionPlan::execution_order` is a topological order without
        detached edges), so the same per-node alignment can run over it, with
        detached inputs left at their authored delay. Compensation only adds delay
        on forward edges, so the slice quantum (bounded by detach latencies) and
        causality are unaffected; in-SCC streams must retain the added
        compensation (sample feedback timelines, event SCC aggregates and their
        merges). Both stream kinds are affected alike.
      - *Reproduction tests (2026-11-10; not yet run).* `scc_compensation_module`:
        `AlignedPairPassthrough` (compares its `ramp` and `loop` inputs at every
        position, passes `ramp` through) reads `LatencyArgumentRampSource` of
        latency 7 and `LoopRampSource`, which reads the passthrough back through
        `detach(8)`; `LatencyCompensationProbe` after the loop compares a plain
        ramp with the passthrough's output.
        - `SccNodeAlignsItsInputsOfUnequalPathLatency` expects the passthrough's
          inputs equal at all 128 positions. Expected failure: every position
          differs by 7 (the loop input is read at delay 0).
        - `NodeAfterAnSccIsCompensatedForTheSccsPathLatency` expects the probe's
          inputs equal. Expected failure: they differ by 7, since the passthrough
          reports output path latency 0, so the plain ramp is not delayed.
        - *Eleventh M2 run (collaborator, 2026-11-10): 843 of 845 tests pass.*
          Both fail as predicted: 127 of 128 positions differ by 7 (position 0
          holds 0 in both inputs).
      - *Fix (2026-11-10; collaborator build and test run pending).*
        `plan_latency_compensation()` aligns a cyclic region like an acyclic one,
        over its `execution_order`; detached inputs keep their authored delay, as
        `append_sample_incoming_paths()` and `append_event_incoming_paths()`
        already skip them, and every loop node reports its aligned output path
        latency.
      - *Twelfth M2 run (collaborator, 2026-11-10): all 845 tests pass.* Both
        tests pass; no existing feedback test changed. Resolved.
    - *Event mirror skip (unreached).* An event input moved to transition-only
      storage mirrors its steady stream from the cutover on without skipping the
      positions its inherited window already holds. It is wrong only when a kept
      transfer fills those positions in the steady stream; the steady stream's
      clearing, claim settlement and per-source windows prevent every case found.
    - *Asymmetries outside the allowlist, no known wrong output.*
      - Claim rule for an output's own storage: an event output's transfer into
        its own storage is always native; a sample output's only when the producer
        is unchanged and its window did not grow. Samples stay correct because their
        transition-only mirror writes back into the steady ring every block. Making
        the rules one needs a resolution for a grown sample output and a reader
        whose claims would both be native and disagree.
      - `select_event_inherited_state_realization()` sends every `materialized`
        (converted) event input to transition-only storage, while a converted
        sample input can transfer per source into steady storage. This costs
        transition roots, not correctness.
    - *Cleanup.*
      - Event detach structures take their raw identity from producer group, source
        and latency, not from `resolve_detach_identities()`; only raw migration,
        a fallback, uses it.
      - `classify_shared_successor_storage()` still moves every reader of a stream
        with several direct users; claim settlement now covers most of what it
        protects. Removing it changes storage behavior and needs tests.
      - `EventOutputPort::_history` (ports.h) is unused since the authoring window
        dropped history; `history()` exists only to keep the field used. The
        constructor argument comes from generated wrappers.
      - graph_jit_direction.md, point 11's status text, still says the carry keeps
        "absolute event timestamps"; a latent output's streams hold each event at
        its position plus latency.
      - Close this record: once the items above are resolved or assigned elsewhere,
        move it to `docs-dev/historical/` (development_workflow.md 3.5), keeping its
        decisions and friction in Front 16.
  - *Next bottom-up connection.* One of the remaining items above.
- **Benchmark package-failure reporting (implemented 2026-11-10; collaborator build
  and run pending).** `PackageWatcherRefreshRequest::failed_builds` now returns the
  build failures already present in `PackageRefreshTransaction` to the
  `PackageWatcherService` that owns the refresh request. The service retains that
  result together with its discovery and worker failures behind
  `failure_message()`. `iv_edit_latency_benchmark::wait_for_definitions()` checks
  this state and reports the original diagnostic instead of polling for 30 minutes.
  This deliberately does not subscribe the benchmark to
  `iv_runtime_project_notification_event`: `PackageWatcher` raises both
  `rebuildStarted` and `rebuildFinished` during one refresh propagation, and one
  subscriber module cannot be entered twice in that propagation. Whether
  `SocketRpcServer`, which subscribes to the same event in the app, meets the same
  re-entry remains unverified and is separate application-event-path work.
- **Authored `State` migration identity (2026-11-08; collaborator build and test run
  pending).**
  - *Observed.* `NodeStorage` migrated a node's authored `State` only when the
    authored node type defined both `identity()` and `move()`. No package node defines
    `identity()`, so authored `State` restarted at every graph edit even though the
    graph already gives each concrete node a `StableConcreteNodeId`.
  - *Decision (human co-author, 2026-11-08).* Migration must not require an authored
    `identity()`. The node's identity in the graph supplies it.
  - *Implementation.*
    - `NodeLifecycleCallbacks::identity_fn` and the authored `identity()` hook are
      removed. `NodeLayout::NodeRecord::migration_identity` holds the identity, and
      `NodeLayoutBuilder::set_node_migration_identity()` assigns it.
    - `plan_declarations()` (lowering_plan.cpp) assigns each declared primitive with a
      `StableConcreteNodeId` the identity `"graphjit.node:"` followed by
      `migration_identity_fields()` of that id. Its symbolic-node field already
      contains a hash of the `IV_NODE` type identity. Anonymous nodes and nodes
      declared inside another node's `declare()` receive none and start fresh.
    - `NodeStorage::initialize()`, `NodeStorage::prepare_migration_from()`, and the
      structural layout comparison in graph_executor.cpp read the field.
    - `migration_identity_fields()` (stable_graph_identity.h) replaces three copies of
      the same encoding in the activity, manual-control, and producer authored-extent
      raw-region identities. Their strings are unchanged.
    - `IV_PACKAGE_ABI_VERSION` was first raised to 7 because package declaration
      code fills `NodeLifecycleCallbacks`. *Decision (human co-author,
      2026-11-08):* every version constant is 0 and is never raised.
      `IV_PACKAGE_ABI_VERSION`, `archive_version`, `session_protocol_version` (and
      its check in vscode/client/src/projectSessionDiscovery.ts), and the node-event
      `formatVersion` are now 0. A package build signature already contains
      abi.h's text and the DSL precompiled header's identity, so changed host
      headers rebuild packages without a version change.
    - Tests: node_layout_storage.cpp assigns identities through the builder;
      `AuthoredStateMovesToTheSameNodeInTheNextGeneration` (graph_jit_gtest.cpp)
      checks that two nodes of one type each continue their own `State`.
  - *Observed.* `prepare_migration_from()` deferred `initialize()` to
    `Migration::commit()`, which `GraphExecutor::activate_pending()` runs on the audio
    thread, for every node whose identity matched a predecessor that it could not move
    from. With identities on every stable node, that would have run
    `RealFFT::initialize()` (FFTW plan creation) and the `SystemAudio*` device binding
    on the audio thread at every edit. No document stated why the deferral existed; it
    dates from commit `1bec0284`.
  - *Decision (human co-author, 2026-11-08).* Node initialization runs outside the
    audio thread whenever it can. Only work that initializes from a move, or that
    mutates or destroys the predecessor's node storage, runs between audio callbacks.
    Recorded in graph_jit_direction.md, section "Generation cutover".
  - *Implementation.* `prepare_migration_from()` no longer tracks identity
    collisions. A node that is not moved initializes during preparation whether or
    not its identity matches a predecessor. At commit, moved nodes run `move()`; owners
    of imported arrays (imports are patched at commit) and nodes that depend on a
    moved or deferred node run `initialize()`.
  - *Decision (human co-author, 2026-11-08): implicit `move()`.* A node type whose
    `State` can be moved has an implicit `move()`. A node type without `State` has
    none. An explicit `move()` replaces the implicit one and is valid without
    `State`, so a node can run code at migration without an empty `State`.
  - *Implementation.*
    - `details::has_implicit_move<Node>` (context.h) holds when the node authors no
      `move()` and `State` is move-constructible. `make_lifecycle_callbacks()` and
      `make_reflected_lifecycle_callbacks()` then set `move_fn` to
      `details::move_state_implicitly<Node>`. It destroys the successor's
      default-constructed `State`, move-constructs it from the predecessor's, and
      calls `details::move_node_storage_regions()` (layout.cpp). That function
      copies each `local_array` region of the predecessor into the successor's
      matching region and points the `State`'s `local_array` and nested-node spans
      back at the successor's regions. `can_move_from()` already guarantees that the
      two nodes' regions match one to one.
    - The moved-from predecessor is consumed: its `release()` does not run, and its
      destructor runs when its storage is destroyed.
    - Tests: `CompilerOwnedActivityStateMigratesAcrossCompatibleGenerations` now
      expects `ActivityProbe::State::tick_calls` to carry over. node_layout_storage.cpp
      checks an implicit move of `AutoMovable`, including its `local_array`, and an
      explicit `move()` on a node without `State`.
  - *Observed: `State` derived from construction arguments.* Symbolic-node identity
    does not change when a construction argument changes, so an implicit move kept
    `State` computed from the predecessor's arguments. `RealFFT` and `InverseRealFFT`
    kept an FFTW plan of the old `transform_size`, which the backend rejected on the
    first tick; `SystemAudioInput` and `SystemAudioOutput` kept the old `device_id`
    binding; `UniformToPower` kept weights from the old `lambda`; `UniformNoise` kept
    its old distribution.
  - *Decision (human co-author, 2026-11-08).* Each node decides what happens when
    the contents of its `State` depend on its arguments. A moved node must function
    as well as one that was freshly initialized. Checking for a stale `State` at run
    time is redundant work once `initialize()` and `move()` are correct; a node that
    needs such a check is implemented incorrectly.
  - *Implementation.*
    - `RealFFT` and `InverseRealFFT` (builtin_packages/fftw/module.cpp) record
      `State::plan_size`. Their explicit `move()` keeps the predecessor's plan when
      its size equals `transform_size`, and otherwise destroys it and creates a plan
      for the new size. Creating that plan is the only lifecycle work these nodes do
      on the audio thread, and only when `transform_size` changes.
    - `iv_fftw_execute_forward_plan()` and `iv_fftw_execute_inverse_plan()` no longer
      take sizes or validate the plan, and return nothing to assert on. The nodes no
      longer assert that `State::plan` exists. Their spectrum-timeline locals and the
      inverse plan's spectrum cache key are renamed from `*_ordinal` to `*_index`.
    - `SystemAudioInput::State`, `SystemAudioOutput::State` (basic_nodes/system_audio.h)
      and `UniformToPower::State` (basic_nodes/noise.h) delete their move
      constructor, so these nodes have no implicit move. Their successor initializes
      before the edit activates. The system-audio `State` only names the
      `SystemAudioDevices` binding for `device_id`, and `resolve_input_binding()` and
      `resolve_output_binding()` lock `SystemAudioDevices::mutex_`, which the audio
      thread must not do. `UniformToPower::State` is computed entirely from the
      arguments and `tick()` never writes it.
    - `UniformNoise` records `State::seed`. Its explicit `move()` continues the
      predecessor's generator when the seed is unchanged and reseeds otherwise; the
      distribution always follows the current `min` and `max`.
    - Tests: node_layout_storage.cpp checks `UniformNoise` and `UniformToPower` across
      argument changes.
  - *Not changed.* The `LearnedHrtfSource` and `BaselineFir256` nodes of the
    projects/simple_sine modules `q24_pan`, `q24_bspline_pan`, and
    `q24_icosphere_pan` read filter coefficients in `initialize()` from a fixed
    `static constexpr` `coefficient_path`, not from an argument. An implicit move keeps
    the coefficients the predecessor read; it differs from a fresh node only if that
    file changed on disk in between.
  - *Collaborator run (2026-11-08): 794 of 798 tests pass.* The three compensation
    reproduction tests fail as predicted, each with 7 mismatches in the first block
    after the cutover at 1024. `SeparateEventOutputAndInputStateNeedsNoTransitionRoot`
    expected its event consumer probe to start fresh; its `State` now moves
    implicitly, so the test now expects the successor's block to be the probe's
    second call. `FeedForwardEventFanInCompactCarryMigrates` builds its graph through
    `configure_package_definition_provider()`, so its nodes have no symbolic node and
    still start fresh, as expected.

---

_Original lines 7738–7793:_

- **Graph identity across views.** `graph.getScope` describes top-level
  `GraphScopeNode` records. The source panel reads `SymbolicNode` records through
  `graph.queryBySpans`. The project editor also reduces selected `NodeAddress`
  values to instance IDs for some commands. Give both views the same addressed
  node and port descriptions, with edit permissions based on ownership. Start
  with the child scopes of existing C++ modules and preserve source selection
  as a filter. Design project-owned scope boundaries separately.
  Discover C++-authored children through the same selector paths used by
  project connections. Named tile paths such as `#right` count as addresses.
  Hide children that the selector resolver cannot reach.
  `graph.getScope` returns project instances and the direct children of the
  requested expanded addresses in one snapshot. The main editor shows those
  children with the shared lane UI. Source-owned connections between visible
  child ports are read-only. The source panel still uses its own view.
  For expanded modules with public ports, the first child lane shows the
  module's public interface. `graph.getScope` includes the C++ routes to and
  from that interface, which the editor draws in gray along with the other
  visible C++ connections. Project cables can use the boundary lane's sockets.
  The editor resolves cable endpoints when the graph scope changes and
  indexes the row span of each cable. Panning updates the spans crossed by
  the viewport edges. Project and C++ cable segments stay visible across
  the viewport when their sockets scroll out of view, including when neither
  lane is selected. The ruler's Beats input shows cables from ports within
  or below the lane viewport. Changing the lane order or expanding and
  collapsing a module rebuilds the row index.
  [Module interaction](./module_interoperability_and_graph_macros_direction.md#nested-module-presentation-and-project-owned-scopes)
- **Symbolic node membership in the project editor.** `graph.getScope`
  exposes symbolic nodes and the concrete members of each expanded record.
  Each membership has its own row key. Rows for one member use the same
  `NodeAddress` for wiring, presentation state, knobs, and observations.
  Source annotations supply C++ declaration names. The runtime still
  uses selector paths for persisted identities. If a source edit removes
  a selector used by a saved edit, the edit can become unavailable.
  Native runtime verification is pending.
- **Observation budget at small lane heights.** Live probes and windows
  use separate limits of 256 each. The webview gives each visible node
  a port before assigning extra ports to a node. Mini and nano lanes
  skip hidden numeric State fields. Capacity is limited across open
  views by the server. The webview batches newly visible nodes on a
  fixed deadline during panning, reuses capability descriptions for
  the same configuration, and skips unchanged interest sets between
  lease renewals.
  [Observation work priority](./vue_output_observation_direction.md#7-work-priority-backpressure-and-reuse)
- **Compilation staging eligibility.** Structural graph builds, speculative
  control builds, and failed-generation recovery now use `GraphJitCompileRequest`
  for their inputs. `ProjectGraph` shares the generation and observation
  freshness checks for new builds and prepared control code. Recovery uses
  the original inputs of the accepted successors it rebuilds. Native test
  verification is pending.
  [Project graph coordination](./project_graph_application_architecture.md#projectgraph-is-the-root-graph-transaction-coordinator)
- **GraphJit connection planning.** `ConnectionTopology` now keeps the normalized
  Sample and Event connections with the background topology. Storage planning
  follows the index recorded when each background connection was made.
  Stack-budget retries reuse that topology and recompute scheduling and storage.
  Authored detach validation still precedes planning for manual overrides.
  Native test verification is pending.

---

_Original lines 7853–7921:_

- Anchor the investigation in a concrete operation and the result or
  effect it must produce. An entry point supplies the overall contract.
  A handoff between two stages often exposes discarded information or a
  premature decision. A local invariant can also be the first clue.
  From wherever the evidence starts, trace back to the facts that justify
  it and forward to the consumers that rely on it.
- Follow the records and their fields. Identify who establishes each
  fact, when it becomes true, and what changes would invalidate it. Check
  which callbacks, retries, alternate views, and failure paths use that
  fact. Records with identical shapes can describe different graph views,
  time ranges, or choices. Similar code is a reason to investigate.
  Reuse requires evidence that the same fact still holds for the consumer.
- Apply each locally established change while the implementation is still
  together. Put a decision where its required inputs are known. Keep the
  result a later stage needs if it would otherwise reconstruct it. A
  change can cross former helper boundaries when the proof crosses them.
  Keep steps together when they genuinely constrain each other. For
  example, Tick order affects storage lifetimes, and the packed arena size
  can cause GraphJit to try another order. A retry can keep facts whose
  inputs stayed the same and recompute the ones that changed.
  Narrow a consumer's inputs when that distinction is proven. For
  example, Tick capture sizing reads the region and its slice size.
  It can take `TickRegionTopology` directly and stay independent of
  `TickCallbackOrder`, which is replaced during batch admission.
  Build facts specific to a candidate when its first consumer needs
  them. For example, batch preflight can reject a Tick order using
  callback imports and block limits. Producer lifetimes belong to the
  order that reaches storage planning. Commit the order after storage
  and batch admission both succeed.
  Compare the granularity of two consumers before sharing their results.
  Sample carries and Event operations use one map from callback positions
  to Tick regions. A compact Sample carry can span a batched ready group
  and an Event operation uses its own region. The position map can serve
  both lifetime rules.
  [Tick order example](runtime_responsibility_audit.md#preparing-one-tick-order)
  A relationship can be final before its placement is known. A Sample
  representation gets its transient allocation index when created. Its
  byte offset can only be assigned once all reader lifetimes are known.
  Carrying the index forward lets packing use the final lifetimes
  without maintaining another set of lifetimes during preparation.
  Check how many consumers share a mutable binding before carrying its
  identity forward. During Sample cutover, two target channels can name one
  `SampleCompositionInputPlan`. If their transfers allocate separate
  suffixes, knowing the exact input index still leaves one input with two
  competing storage destinations.
  Check the lifetime of the proof as well as the record. An ordinary
  Sample conversion can share a materialization with the same layout
  and transform among one producer's ordinary readers. That key alone
  says too little about conversions emitted for detached readers.
  Check whether a consumer needs the initial plan or the candidate as
  edited so far. In cutover, an output mirror can establish when a
  steady representation is ready. A later input suffix has to see that
  writer when it chooses its own copy step.
- Check the same operation through to its observable result. Include
  diagnostic order, state changes, and resource use where they matter.
  For GraphJit arena placement, byte ranges are half-open and live
  intervals are inclusive. Either convention affects whether ranges can
  share storage. Compare exact offsets and failure cases when changing
  the search algorithm. Measure both the costly case and ordinary cases
  when an optimization trades one kind of work for another. A tree of
  free ranges sped up an arena with thousands of live allocations but
  added overhead when few were live. GraphJit could keep its vector
  because it only needed an upper bound on gap size to skip the search.
  That bound can be loose. The chosen offset still has to be exact.
  Check how properties compose across stages. For example, making one
  request smaller can increase the first-fit arena's final size by moving
  a later allocation into a hole that another range could have reused.
  This counterexample establishes a property of the packer. Testing which
  cases can arise in the storage trials takes separate evidence.

---

_Original lines 8010–8015:_

Capture the baseline before editing. Use existing tests and selected
`simple_sine` traces for wire conversion, input fallback, detached feedback,
and a cutover that preserves node state. Compare diagnostics, callback order,
storage requirements, and output samples where those form part of the
contract. Measure compile time and render cost for work that moves or
disappears. Use an isolated build when verification needs a new binary.
