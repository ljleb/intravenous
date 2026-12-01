# Runtime responsibility audit

This implementation audit began on 2026-11-21. The project owner reported
that all tests passed after the realtime root and Sample port planning
extractions. The [size inventory](#size-inventory) records the largest
project-owned functions and source files before the GraphJit consolidation.

## Completed work

### Scope edits, control bindings, and Event planning

- `Observations::handle_protocol()` checks aggregate limits against the proposed
  scope. `reconcile_locked()` allocates probe IDs locally. A rejected scope
  leaves the subscription and ID sequence intact. The service still retains
  accepted requirements when compilation reports an error.
- `configure_manual_controls()` resolves the ports in a symbolic selection
  before adding bindings to `ConfiguredGraph`. `ProjectGraph::rebuild_locked()`
  takes proposed manual controls separately from the stored controls.
  Accepted edits keep their authored controls when configuration fails.

The [Event binding](#event-binding) section records the separate work on
Event planning.
The [original findings](./historical/runtime_responsibility_audit_2026-11-21.md)
describe the earlier behavior.

### Catalog publication, test fixture, and cache retention

- `ProjectGraph::rebuild_locked()` receives a proposed definitions snapshot
  from `handle_node_definitions_snapshot_changed()`. The configured
  generation pins the definitions used for its build. A reported configuration
  failure still accepts the desired catalog. An exception leaves the
  publication eligible for retry.
- The [shared GraphJit runtime test package](../tests/test_modules/graph_jit_runtime_shared_package/module.cpp)
  uses source fragments grouped by behavior. CTest still uses one shared
  artifact. Fixture code no longer has to fit inside C++ string literals in
  the test runner.
- [`CacheRetentionPolicy`](../src/intravenous/execution/storage/cache_retention_policy.h)
  chooses when to reclaim and which payloads to reclaim first.
  `PersistedDataStore::prepare_cache()` enumerates the payloads, combines
  required coverage by output, and releases leases. It checks allocator
  usage again after each reclamation. Recording and snapshot ownership
  stay in `PersistedDataStore`.

### Manual overrides and authored connections

`ConnectionTopology::build()` indexes structural Sample routing once and
shares the Event connection inventory between both views. Each view resolves
Sample routes with its own override rules, because replacing a module input
can change the sources of its downstream routes. Authored validation checks
feedback, `detach()`, replay dependencies, Region inputs, and complete-buffer
inputs. The effective routes drive the background schedule, the realtime
schedule, and physical storage planning.
[Connection topology](../src/intravenous/graph_jit/graph_jit.cpp#L19097)

### Connection routing, scheduling, and port grouping

`ConnectionTopology::build()` owns effective routing and authored validation.
`plan_realtime_schedule()` assigns Tick order and feedback regions, then
aligns feed-forward read latencies. Region formation and final ordering
share one list of Tick dependencies.
[Realtime scheduling](../src/intravenous/graph_jit/graph_jit.cpp#L13135)

`plan_port_groups()` uses the resulting schedule and read latencies. It
partitions ports by their uses and records live intervals and storage
requirements for Sample and Event producer groups.
`ConnectionTopology::schedule_tick()` calls both planners and hands the
compensated routes and port subsets to `plan_background_bindings()`.
[Port grouping](../src/intravenous/graph_jit/graph_jit.cpp#L21270) · [Tick scheduling handoff](../src/intravenous/graph_jit/graph_jit.cpp#L11193)

### Realtime root construction and execution

`RootPlanBuilder` resolves native callbacks, validates bindings, and computes
scratch offsets before publication. `execute_realtime_root()` reads the
finished `RealtimeRootPlan` to run a block on the audio thread. The plan
definition is shared with tests that inspect the finished allocations.
[Root construction](../src/intravenous/graph_jit/graph_jit.cpp#L54498) ·
[Plan records](../src/intravenous/graph_jit/realtime/root_plan.h#L340) ·
[Root execution](../src/intravenous/graph_jit/graph_jit.cpp#L58729)

`PrimitiveExecutionStep::has_port_operations()` gives lowering and root
construction the same list of Sample and Event operations that prevent an
acyclic batch. Root construction checks the resolved Tick and skip callback
addresses and uses the capture flag it computed when it built each step.
[Port operations](../src/intravenous/graph_jit/lowering_plan.h#L104) ·
[Native batch validation](../src/intravenous/graph_jit/graph_jit.cpp#L34890)

#### Inputs shared by steady and cutover roots

_Implementation status._

`prepare_realtime_root_inputs()` indexes the retained global addresses,
native implementations, and input and State probe slots once for the two
roots. Root construction takes those records and the selected lowering.
Each root validates the selected probe against its own Tick
bindings. Input slots can resolve to several compiler-generated module
input nodes. Each primitive keeps the original probe order and captures
a slot once if both the direct bundle and module input origin match.
[Shared root inputs](../src/intravenous/graph_jit/graph_jit.cpp#L31993)

`RootPlanBuilder` assigns manual control indices and live Coverage histories
to their owning primitives in a single pass for each list. It finds sparse
Event outputs through the owning `BackgroundNodePlan`. The compiled root
still stores the compact output index used by the callback. For each
`ManualControlId`, latch planning remembers the first staged control and the
first staged dynamic control in each Tick part. Latch and probe routing
matched the previous scans in 20,000 generated cases.
[Latch planning](../src/intravenous/graph_jit/graph_jit.cpp#L32577) ·
[Sparse Event binding](../src/intravenous/graph_jit/graph_jit.cpp#L33483)

### Observation compilation

`ProjectGraph::compile_graph()` first tries to attach observation bindings to
the active code. When it needs new code, GraphJit builds one steady lowering
plan and compares its layout with the active execution generation. A
compatible plan skips Sequential state-transfer planning. An incompatible
plan supplies the steady layout for the cutover specialization in the same
compilation. The executor checks compatibility again when publishing the
artifact. If it declines and the observation request is still current,
`ProjectGraph` compiles a structural cutover.

### Event binding

`bind_event_ports()` records streams for producer groups and feedback,
their conversions, and the sequences that each Tick callback uses. It
sizes each working sequence from the current Event count and the count
that must survive between calls.

`realize_event_storage()` applies the selected storage kinds. It assigns
carry buffers and rings and resolves aliases that let a group reuse its
raw output. `layout_event_ports()` computes byte offsets and packs the
transient buffers once.

### Event port planning

`graph_jit/lowering/event_port_plan.{h,cpp}` owns the Event plan records,
stream binding, storage selection, and buffer packing.
`build_lowering_plan()` passes the graph, block size, and analysis into
`plan_event_ports()`. It uses the returned `EventPortBindingPlan` to
enforce the stack budget with the Sample plan.
[Event port planner](../src/intravenous/graph_jit/graph_jit.cpp#L38218)

### Event conversion sharing

Event lowering uses one rule for reusing a materialization when it binds
a stream and when it resolves a raw output alias. A materialization produces
a sequence that another operation or callback can read. Shared requests
must agree on the source stream, conversion, scope, source filter, source
indices, and whether to select the invocation window.

Callback-facing conversions can cover the largest requested history. Each
callback reads its own window. A pre-merge conversion uses the merge's
exact history because the window determines the origin for Event ordering.
GraphJit widens the cost bounds of a shared conversion to cover every
request.
[Event materialization planner](../src/intravenous/graph_jit/graph_jit.cpp#L22059)

### Sample port planning

`graph_jit/lowering/sample_port_plan.h` defines the Tick Sample binding
records. `plan_sample_ports()` constructs them in `graph_jit.cpp`. `prepare_sample_storage_connections()`
selects the realtime part of mixed Tick and Tock routes and fills missing
`detach()` initial values once per callback order.

`SampleStorageConnections` supplies those routes by their original indices.
`build_sample_storage_plan()` reads the producer groups, schedule, and node
identities from the original analysis. Trials with the same callback order
share the prepared routes. Each trial chooses and packs storage for its
cost model.
[Sample route preparation](../src/intravenous/graph_jit/graph_jit.cpp#L19958) ·
[Sample port planner](../src/intravenous/graph_jit/graph_jit.cpp#L34119) ·
[Sample storage planner](../src/intravenous/graph_jit/graph_jit.cpp#L30833)

### Stack-budget retries

`ConnectionTopology::build()` resolves the routes. `schedule_tick()` adds
regions and latency compensation. `plan_background_bindings()` derives the
runtime bindings once. When a Tick
batch is rejected, `reorder_realtime_callbacks()` reads the same
`TickRegionTopology` and replaces the `TickCallbackOrder`. Port grouping
records producer membership and storage requirements separately. The order
supplies callback positions and the step count used to refresh group lifetimes.
The Sample and Event port planners still rebuild their bindings for a
changed order. An isolated comparison matched ready groups, callback
positions, early boundaries, and diagnostics across 12,000 initial and
retried orders.

For a fixed order, `fit_realtime_stack()` keeps the storage decisions of
the most recent rejected layout. It can reject another weight with the
same decisions without rebuilding or packing that layout. The accepted
layout always carries costs calculated at the weight that selected it.

The search tests each trial's packed size against the hard limit. Its
binary search also treats increased stack pressure as a direction toward
a fit. The packer alone does not prove that property. With byte alignment
one, requests of 4, 3, and 4 bytes live at `[0,1]`, `[1,2]`, and
`[2,2]` pack at offsets 0, 4, and 0. Shrinking the first request to
3 bytes packs them at 0, 3, and 6, increasing the high-water mark from
7 to 10 bytes. This is an isolated packing counterexample. Whether this
occurs between storage trials generated by a real graph is unverified.

`plan_realtime_execution()` accepts the order and buffer placement before
`plan_declarations()` calls the nodes and assigns persistent offsets.
`realtime_ready_group_batches()` can check steady persistent allocations
by identity because each gets a separate raw region. Cutover batches
check physical offsets after they bind inherited storage.

[Tick reorder](../src/intravenous/graph_jit/graph_jit.cpp#L13221) ·
[Schedule and storage admission](../src/intravenous/graph_jit/graph_jit.cpp#L29431) ·
[Stack-budget trials](../src/intravenous/graph_jit/graph_jit.cpp#L25698)

#### Separation hypothesis 1

_Implementation observation. The refactor stopped at this decision point._

Hypothesis 1 moved port facts before storage retries and kept packing and
layout selection inside each retry. It also proposed resolving cutover
destinations once and reducing the scratch work in `build_schedule()`.

The Event planner exposed a dependency that matters more than the repeated
port inventory. In `bind_event_ports()`, the preliminary storage choice can
put the callback and its readers on one sequence, or give the callback a
local sequence and add a merge into the retained sequence. A second choice
in `select_event_storage()` accounts for the materializations and feedback
operations built in the provisional plan. When the final choice permits an
alias, `apply_event_sequence_aliases()` deletes merges, shares conversions,
and renumbers representations across bindings and operations. Hoisting
the inventory alone would leave this work inside every distinct trial.
[Raw Event output binding](../src/intravenous/graph_jit/graph_jit.cpp#L22747) ·
[Event operation costing](../src/intravenous/graph_jit/graph_jit.cpp#L21675) ·
[Alias application](../src/intravenous/graph_jit/graph_jit.cpp#L21961)

Hypothesis 2 for review is to start with one Event producer and its readers.
Resolve the stream and the scope of its operations first. Compare the legal
realizations using the operations and storage each would require, then
assign physical representation indices and bind the selected operations.
The experiment must preserve costs for shared conversions, callback-local
sequences, and retained Event state. If it works for a single producer,
extend it to fan-in and feedback before deciding what Sample can share. The
published binding plan still feeds realtime root construction and cutover.
The independent scheduling scratch improvement can follow either design.

#### Event conversion sharing and cost attribution

_Implementation observation from testing hypothesis 2._

A focused probe connected one Tick MIDI output and two Tock MIDI outputs
to two Trigger inputs. Each input received the shared Tick output and a
different Tock output. The two `EventProducerGroupPlan` records both used
the same raw Tick sequence when aliasing was selected.

At a stack weight of zero and a ring-addressing weight of two, the groups
aliased before costing. The finished plan had one shared Tick MIDI to
Trigger materialization and its estimated copy cost was charged once. At
a stack weight of three and the same ring-addressing weight, the groups
initially chose separate sequences. Materialization reads then made both
groups switch to aliases. The finished plan had one shared materialization
and the same packed Event stack size, but the estimated copy cost was
charged twice. At a ring-addressing weight of zero with the higher stack
weight, the groups kept separate sequences and the plan really had two
materializations.

`prepare_event_storage_requirements()` costs a materialization against the producer
group of its source, or its first destination's group for a raw source.
`apply_event_sequence_aliases()` can later merge materializations that
already contributed to different groups' decisions. Retaining both the
exact current choices and their per-group estimates in a one-pass binder
would require separate bookkeeping for provisional materializations.
Using the shared operations directly for choice costs can change those
choices. The storage retry and cutover code then see the resulting
realization, including any changes to persistent storage and copy work.
[Cost attribution](../src/intravenous/graph_jit/graph_jit.cpp#L21516) ·
[Alias application](../src/intravenous/graph_jit/graph_jit.cpp#L21961) ·
[Unaliased estimate contract](../src/intravenous/graph/realtime_port_planning.h#L41)

The next decision is whether to preserve the current heuristic during the
refactor or change its unit of accounting to the Event sequence and the
operations that use it. The second option would compare shared and separate
sequences before assigning representation indices. It should first be
tested with two groups sharing a raw output, then with fan-in and feedback.
It changes cost policy, so the existing estimates and packed stack sizes
provide separate baselines for evaluating it.

#### Boundary for a later Event costing pass

_Proposed scope for implementation work._

During restructuring, preserve Event delivery, timestamps, retained state,
and the packed stack limit. Keep storage choices stable where that allows
one clear representation. Stop the structural pass at a change that would
require a second set of provisional sequences solely to reproduce the current
estimates. Evaluate that change as part of Event costing.

Carry three observations into that pass.

- A raw output's storage choice and a group's preliminary alias choice
  affect the operation list before final costing. Costing one finished list
  more accurately improves reporting. It cannot compare realizations that
  the preliminary choices already excluded.
- Conversion sharing depends on the resolved source, operation scope, and
  window. The two-group probe shows the same emitted conversion and packed
  Event stack size with different estimated copy counts. Keep emitted
  operations, estimates, and packed bytes as separate comparison results.
- A new choice can change the packed root stack and the layout of retained
  Event state. Compare shared and separate realizations for the probe before
  extending the comparison to fan-in and feedback. Check compile time,
  Tick work, and cutover separately.

[Preliminary alias choice](../src/intravenous/graph_jit/graph_jit.cpp#L23629) ·
[Conversion key](../src/intravenous/graph_jit/graph_jit.cpp#L21904) ·
[Stack-budget trials](../src/intravenous/graph_jit/graph_jit.cpp#L25135)

_Implementation status after consolidating Event reader binding._

`bind_event_group_readers()` now binds readers of a single-source, fan-in,
or staged fan-in sequence. The producer supplies its representation and
event bound, plus the execution position or staged scopes that determine
when conversion runs. Stable group history, latency, and source-index
requirements come from `prepare_event_ports()`. Windowed conversion estimates
use one count for full SCC slices and another for a short final slice.
An isolated comparison matched the old read and write estimates and errors
in 188,296 cases.

At the remaining boundary, `reuse_raw_source` determines the input identity
for `require_event_materialization()`. Readers can present one shared conversion
to costing when that identity is already the raw output. A group that
selects its own sequence at this point presents a different conversion,
even if it later aliases the same raw output. Moving that alias decision
after a shared operation list while preserving the old estimates would
require keeping both identities. The later costing pass owns that choice.

[Shared reader binding](../src/intravenous/graph_jit/graph_jit.cpp#L22903) ·
[Materialization estimates](../src/intravenous/graph_jit/graph_jit.cpp#L22510)

#### Current separation in `graph_jit.cpp`

`inventory_realtime_ports()` indexes concrete primitive positions and
borrows the indexed `PlannedGraphNodes` from connection analysis. Sample
and Event planning use both through storage retries.
The accepted Sample and Event bindings use it again to resolve realtime
port state. `prepare_sample_ports()` validates geometry, routes, and
constant producers before retries. `prepare_event_ports()` records the
Event port counts and which outputs are Sequential. Each trial builds
bindings from those facts and computes its own buffer lifetimes.
[Port inventory](../src/intravenous/graph_jit/graph_jit.cpp#L20062) ·
[Sample preparation](../src/intravenous/graph_jit/graph_jit.cpp#L32297) ·
[Event preparation](../src/intravenous/graph_jit/graph_jit.cpp#L35578)

`build_tick_region_topology()` reuses one indegree array. It clears the entries for
the current Tick region and uses the recorded region index to test edge
membership. Regions keep the same ready order and callback tie break.
[Tick region ordering](../src/intravenous/graph_jit/graph_jit.cpp#L12705)

When a single-source Event sequence might become an alias, GraphJit keeps
its prospective merge in `PendingEventMerge`. Event costing still sees the
same sequence and materializations. `bind_selected_event_merges()` builds
the merge only if selection keeps the separate sequence. The alias pass
still shares conversions and compacts representation indices. The earlier
finding on Event cost attribution remains open.
[Event merge binding](../src/intravenous/graph_jit/graph_jit.cpp#L21725)

#### Preparing one Tick order

`TickRegionTopology` and the compensated Sample and Event connections
survive callback batch admission. `plan_realtime_execution()` borrows
them and owns its candidate `TickCallbackOrder`. It builds the
group-indexed producer lifetimes after batch preflight. When stack size
or aliased buffers rule out batching, GraphJit discards the candidate order
and its lifetimes together.
`build_lowering_plan()` takes the admitted order before declaring persistent
storage. [Callback admission](../src/intravenous/graph_jit/graph_jit.cpp#L28896)

`prepare_tick_region_storage_scopes()` builds the position-to-region
map and inclusive region bounds once. Sample and Event storage reuse
them through the stack-budget trials. A compact Sample carry in a cyclic
ready group spans the entire group because all its restores run before
any lane executes. Event operations still use the bounds of their own
region. Identical position maps can be shared even when the two consumers
derive different lifetimes from them.
[Region scopes](../src/intravenous/graph_jit/graph_jit.cpp#L16808)

`prepare_sample_port_requests()` plans the Sample input timelines, constants,
output sinks, and callback scratch for a given Tick order. Stack-budget trials
select Sample representations and place the prepared scratch after their
transient arena. `bind_sample_ports()` attaches callback-facing channels to
the chosen representations once that layout fits the budget. An order change
still requires new lifetimes and scratch offsets.

`prepare_event_schedule()` records the same order's primitive positions, SCC
bounds, and slice sizes for Event lifetimes and conversion windows. The Event
binder also indexes conversion requests by source representation, so a reader
checks conversions of that source for sharing.

`fit_realtime_stack()` traces the Sample and Event decisions separately. A new
weight can reuse either layout while the other changes. It retains the best
fitting pair and calculates its weighted costs at the accepted weight. Event
alias selection and its existing unaliased cost estimates still participate
in those decisions.
[Sample requests](../src/intravenous/graph_jit/graph_jit.cpp#L33629) ·
[Event schedule](../src/intravenous/graph_jit/graph_jit.cpp#L22387) ·
[Stack search](../src/intravenous/graph_jit/graph_jit.cpp#L25135)

Sample port preparation also records which ports have a connection and
which have a realtime connection. Disconnected port handling and manual
controls use those facts directly. Tick scheduling classifies the consumers
of potential constant producers in one pass over the Sample connections.
Callback batch classes compare solved ports only within the same provider
and callback family.

#### Event output bounds and target membership

_Implementation status._

`prepare_event_ports()` computes `EventOutputFacts` once per Sequential
output. The facts include the rounded callback capacity and the unrounded
bound across all SCC slices. The raw output binder uses both. A single-source
group uses the whole-invocation bound, and fan-in uses the bound for a cyclic
source and the rounded capacity for an acyclic source. These bounds survive
callback reordering and stack-pressure changes.
[Output bounds](../src/intravenous/graph_jit/graph_jit.cpp#L22150)

`EventProducerGroupPlan::Connection` keeps a normalized connection index
with the indices of its participating `EventTargetPlan` records. The Event
binder walks those records directly. `EventConnectionFacts` records the
connection-wide compensation maximum and which targets receive background
deliveries in one pass. Storage selection still uses the existing
connection-wide bounds where it did before. Shared conversion accounting
remains a choice for the Event cost model.
[Target grouping](../src/intravenous/graph_jit/graph_jit.cpp#L12411) ·
[Connection facts](../src/intravenous/graph_jit/graph_jit.cpp#L22243) ·
[Cost attribution finding](#event-conversion-sharing-and-cost-attribution)

An isolated comparison matched the prior output capacities and overflow
decisions across 152,064 rate, block, SCC quantum, history, and latency
combinations. The two-group conversion probe retained its prior results
for all three weights, including the case where one emitted conversion
contributes to two group estimates.

#### Input capture and module expansion

`GraphJit::Impl::compile_impl()` copies the authored `ConfiguredGraph` into
its mutable working graph. `capture_inputs()` reads that graph directly and
owns the relocation records needed after further rewrites.
`expand_module_inputs()` modifies the working graph in place and reacquires
each boundary port before appending a node. With no Sequential module input
to expand, it skips rebuilding the configured connections.
[Input capture](../src/intravenous/graph_jit/graph_jit.cpp#L2120) ·
[Module input expansion](../src/intravenous/graph_jit/graph_jit.cpp#L968)

`StructuralEventRoutes` gives Sequential module input bounds and connection
analysis the same terminal routes. The resolver follows indexed ingress
connections and reuses expanded targets and conversions for public Coverage
reads. It retains flattened branches for structural outputs with shared
routes. A single-reader output releases its branches as soon as its caller
has used them. Each routed source owns its port handle, detach,
and conversion. The remaining Sample expansion stages can move configured
connections without invalidating these Event records. The nested public
Coverage view resolves each source once per route before copying its read
binding to the targets.
[Event route resolution](../src/intravenous/graph_jit/graph_jit.cpp#L14044) ·
[Event Coverage views](../src/intravenous/graph_jit/graph_jit.cpp#L10912)

#### Connection analysis and callback order

`PlannedGraphNodes` owns both the concrete-node sequence and the bundle
index. Routing, coverage inference, latency compensation, and lowering use
that index. Sample public Coverage reads borrow the existing node inventory.
Dependency deduplication examines only edges produced by the current
routed connection.

For each connection view, `ConnectionTopology::build()` shares one
explicit adjacency across semantic SCC analysis, explicit-cycle
validation, and detach validation. Semantic SCC analysis copies it only
when it adds detached edges. If the resulting semantic graph is acyclic,
the explicit graph is already proven acyclic. Tick scheduling still uses
its Sequential-only dependency graph.
[Node inventory](../src/intravenous/graph_jit/connection_plan.h#L69) ·
[Connection topology](../src/intravenous/graph_jit/graph_jit.cpp#L19097)

`validate_detached_connections()` marks the source nodes for each detach
and searches from each target once for any marked source. Previously it
searched the same adjacency separately for every possible source. The
source marks and traversal buffers are local to one validation of one
connection view. The authored and effective views still get their
respective return-path checks. A scratch comparison matched reachability
in 10,000 generated cases.
[Detach validation](../src/intravenous/graph_jit/graph_jit.cpp#L17734)

`order_ready_callbacks()` schedules Tick regions, background Coverage
propagation, and background evaluation from their respective dependencies.
Tick computes a class from the region's phase, feedback timing, and
ordered callback classes once. Background scheduling shares its class
inventory between propagation and evaluation. The scheduler updates
the affected class when a callback becomes ready. It chooses the largest
ready class in the current phase and uses the earliest member to break
ties. The lane limit divides the chosen class before its successors become
ready.

A scratch comparison matched the previous ordering on 2,000 generated
dependency graphs, including ties, unschedulable cycles, and early regions.
In a synthetic frontier of 1,200 independent callbacks with distinct
classes, the ordering step fell from 301 ms to 0.15 ms. This measures
callback ordering in isolation.
[Ready callback ordering](../src/intravenous/graph_jit/graph_jit.cpp#L17204)

`inventory_sequential_input_in_flight_values()` indexes input state by port
and channel. An Event connection accumulates its deliveries once and updates
each target in order. The migration records still distinguish fully realtime
inputs from inputs that combine realtime and background delivery.
[In-flight inventory](../src/intravenous/graph_jit/graph_jit.cpp#L18147)

#### Boundaries emerging inside GraphJit

The compilation entry now calls capture, package binding, lowering, and
publication in order. Capture selects manual controls and expands output
gains before looking up node code. Lowering resolves the predecessor's
port-state layout, expands the rest of the working graph, and solves
its ports. The resulting `LoweringInput` borrows those records until
planning and IR emission finish.
[Compile entry](../src/intravenous/graph_jit/graph_jit.cpp#L6294) ·
[Working graph expansion](../src/intravenous/graph_jit/graph_jit.cpp#L7219)

`build_lowering_plan()` validates callback contracts, schedules routes
and imports, then admits and declares the steady layout. Each primitive
gets its implementation from an index built once over the available
implementations. `LoweringPlan::primitive_by_bundle` carries the validated
primitive index from port planning to cutover and root construction.
Root construction previously rebuilt the same index from the callback
list. The steady layout and its observation compatibility check decide
whether to plan a cutover before the LLVM roots are emitted.
[Steady planning](../src/intravenous/graph_jit/graph_jit.cpp#L45684) ·
[Lowering and emission order](../src/intravenous/graph_jit/graph_jit.cpp#L49831)

| Work | Records it owns and passes forward |
| --- | --- |
| Input capture and expansion | `ConfiguredGraph`, package callbacks, and migration identities. Expansion resolves authored module ports and inserts compiler nodes before their realized ports enter connection analysis. |
| Port realization and connection semantics | `ResolvedPortRealization`, normalized Sample and Event routes, semantic SCCs, and validated input contracts. Authored and effective routes can use the same checks. Only effective routes enter execution planning. |
| Background planning | `BackgroundEvaluationPlan` with effective Coverage routes and Tock and replay dependencies. Port subsets and storage plans use those route endpoints to bind each invocation. |
| Realtime scheduling and storage | `TickRegionTopology` supplies region membership and dependencies. `TickCallbackOrder` supplies positions for producer lifetimes. Sample and Event select their own representations and share the packed stack limit. Native batch admission still needs storage overlap checks. |
| Storage declarations | `NodeLayout`, `RealtimePortStateRequirements`, and `RealtimePortStateRealizations` connect the selected layout to stable node and port identities. |
| Cutover | `plan_realtime_cutover()` reconciles predecessor and successor state, selects the published `NodeLayout`, and supplies a second set of Tick bindings when inherited state needs private storage. |
| Root construction | `RealtimeRootLowering` and shared lowering records become the executable `RealtimeRootPlan`. |
| LLVM project emission | Imported callbacks and configuration globals supply the generated background entry points. |

The completed `ConnectionAnalysisPlan` carries normalized routes, scheduling
facts, and background runtime bindings to the downstream consumers that use
them. `ScheduledConnectionAnalysis` marks where authored validation, Tick
scheduling, and port grouping finish. Background storage reads the dependency
plan, the normalized Sample and Event routes, and the index map between them.
It indexes the connections that use each source subset once and discards the
index after constructing the storage records. An isolated comparison matched
the original source storage records and their indices across 12,000 generated
plans. Realtime scheduling and storage still exchange feedback when a packed
layout exceeds the budget or callback lanes overlap. Those two checks are
reasons to keep their admission loop together.
[Connection topology](../src/intravenous/graph_jit/graph_jit.cpp#L19097) ·
[Background storage](../src/intravenous/graph_jit/graph_jit.cpp#L24263) ·
[Background binding plan](../src/intravenous/graph_jit/graph_jit.cpp#L26140)

The background dependency plan and invocation shapes can be made before
selecting the Tick layout. The final implementation bindings come later.
`bind_background_implementations()` takes
recording declarations from `NodeLayout` and the accepted capture capacity
from `EventPortBindingPlan`. Those inputs explain why finalizing background
bindings belongs after realtime layout admission and node declarations.
The earlier `finalize_tick_runtime_plan()` reads `TickRegionTopology` for
capture slice sizes, so it can supply capture metadata to batch preflight
across order retries.
[Tick capture planning](../src/intravenous/graph_jit/graph_jit.cpp#L15668) ·
[Background implementation binding](../src/intravenous/graph_jit/graph_jit.cpp#L26367)

`reject_realtime_batches_before_storage()` removes batches whose callback
symbols, block sizes, or Tick captures already disqualify them. The remaining
batches reach layout admission. For a fixed callback order, a stack-budget
search starts from the first Sample and Event layouts and their choice traces.
Changing weights repacks only after a layout choice changes.

`realize_event_storage()` resolves sequence aliases and shared conversions
before building retained storage or binding the pending merges. It formats
migration identities only for retained sequences. Selection still estimates
the unaliased candidates. The final sharing pass remains an input to a future
joint cost comparison.
[Batch preflight](../src/intravenous/graph_jit/graph_jit.cpp#L29417) ·
[Event realization](../src/intravenous/graph_jit/graph_jit.cpp#L22225)

`normalize_sample_target_projections()` collects all of a target's routes
before building its `SampleConnectionPlan`. It sizes source coefficient
arrays at their final width and preserves the order in which targets first
appeared. Growing a projection no longer resizes the existing contributions.
[Sample normalization](../src/intravenous/graph_jit/graph_jit.cpp#L7813)

#### GraphJit code graph

- **Red arrows carry data** from the sender to the recipient. Arguments travel
  toward the callee and return values travel back toward the caller.
- **Light gray arrows show code dependencies** from the code that references a
  function, type, or record to the section that provides it.
- **Yellow dashed arrows show control flow** from the caller to the code it
  causes to run. Labels identify conditional calls and retries.

The boxes describe responsibilities inside GraphJit. ProjectGraph requests
compilation through `project_graph_graph_jit_bridge` and stages the resulting
`CompiledGraph` through `project_graph_graph_executor_bridge`. Red arrows
name the main internal handoffs and may skip a coordinator that forwards the
same record. A call can therefore have a gray reference, a yellow invocation,
and red arrows in both directions. Sample and Event storage, stack packing,
and native batch admission share a box because they jointly decide whether a
Tick layout can be accepted.

[Open the interactive graph](graph_jit_code_graph.html). It places sections
from left to right by dependency depth, starting at
`GraphJit::Impl::compile_impl()`. Arrows between the same two sections follow
one route, with separate arrowheads for each direction. Selecting a route
lists the arrows it carries. Filtering arrow types keeps the section
positions fixed. Click a section to copy the source location of its
representative function or class for VS Code Quick Open.

<details>
<summary>Mermaid source</summary>

```mermaid
---
config:
  theme: base
  themeVariables:
    darkMode: true
    background: "#11151b"
    primaryColor: "#232c39"
    primaryTextColor: "#e7edf4"
    primaryBorderColor: "#8293a7"
    textColor: "#e7edf4"
    lineColor: "#b9c5d4"
    edgeLabelBackground: "#11151b"
---
flowchart LR
    accTitle: GraphJit code graph
    accDescr: Red arrows carry data, yellow dashed arrows show who invokes whom, and light gray arrows show code references.
    Compile[GraphJit compilation and publication]
    Expand[Configured graph expansion and bundle identities]
    Realize[Port realization]
    Lower[Lowering coordination]
    Steady[Steady host planning]
    Routes[Connection semantics]
    Schedule[Tick schedule and port groups]
    Background[Background storage and invocation planning]
    Admit[Tick Sample and Event layout admission]
    Declare[Node declarations and retained-state inventory]
    Bind[Final background callback bindings]
    Emit[LLVM project emission]
    Compat[Realtime code compatibility]
    Cutover[Cutover planning]
    Match[Port-state matching and transfer claims]
    Suffix[Transition storage allocation]
    Rebind[Cutover Tick bindings]
    Root[Realtime root construction]
    Specialize[Native region specialization]
    Tick[Realtime root execution]

    %% Data flow
    Compile data01@-->|ConfiguredGraph| Expand
    Expand data02@-->|Expanded graph| Realize
    Expand data03@-->|Expanded graph and bundle identities| Routes
    Realize data04@-->|ResolvedPortRealization| Routes
    Routes data05@-->|Normalized routes| Schedule
    Schedule data06@-->|ScheduledConnectionAnalysis| Background
    Schedule data07@-->|Initial Tick order and port groups| Admit
    Background data08@-->|Tick input and capture plans| Admit
    Admit data09@-->|Remaining batch classes on retry| Schedule
    Admit data10@-->|Accepted Sample and Event plans| Declare
    Background data11@-->|BackgroundEvaluationPlan| Bind
    Declare data12@-->|Recording declarations| Bind
    Admit data13@-->|Event capture capacity| Bind
    Compile data14@-->|LoweringInput and realized ports| Lower
    Lower data15@-->|Graph, implementations, and port facts| Steady
    Steady data16@-->|SteadyLoweringPlan| Lower
    Steady data17@-->|Successor RealtimeCodeLayout| Compat
    Compat data18@-->|Reuse decision| Lower
    Steady data19@-->|Steady plan and NodeLayout| Cutover
    Compile data20@-->|Predecessor state inventories| Cutover
    Cutover data21@-->|Predecessor and successor state inventories| Match
    Match data22@-->|Matched states and transfer claims| Cutover
    Match data23@-->|Transfer claims| Suffix
    Suffix data24@-->|Suffix region handles and offsets| Rebind
    Rebind data25@-->|Transition Tick bindings| Cutover
    Cutover data26@-->|Selected NodeLayout and optional transition| Emit
    Bind data27@-->|Final background bindings| Emit
    Emit data28@-->|Tick lowering and root inputs| Root
    Root data29@-->|RealtimeRootPlan| Emit
    Root data30@-->|Region specialization request| Specialize
    Specialize data31@-->|Compiled region code| Root
    Emit data32@-->|LoweringOutput| Lower
    Lower data33@-->|LoweringOutput| Compile

    %% Control flow
    Compile runs01@--> Expand
    Compile runs02@--> Realize
    Compile runs03@--> Lower
    Lower runs04@--> Steady
    Lower runs05@-->|when checking reuse| Compat
    Lower runs06@--> Cutover
    Lower runs07@--> Emit
    Steady runs08@--> Routes
    Steady runs09@--> Schedule
    Steady runs10@--> Background
    Steady runs11@--> Admit
    Steady runs12@--> Declare
    Steady runs13@--> Bind
    Admit runs14@-->|when retrying| Schedule
    Cutover runs15@-->|with a transition input| Match
    Cutover runs16@-->|when a suffix is needed| Suffix
    Cutover runs17@-->|when a suffix is needed| Rebind
    Rebind runs18@-->|repack and check batches| Admit
    Emit runs19@--> Root
    Root runs20@-->|eligible steady regions| Specialize

    %% Code references
    Compile ref01@--> Expand
    Compile ref02@--> Realize
    Compile ref03@--> Lower
    Lower ref04@--> Steady
    Lower ref05@--> Compat
    Lower ref06@--> Cutover
    Lower ref07@--> Emit
    Steady ref08@--> Routes
    Steady ref09@--> Schedule
    Steady ref10@--> Background
    Steady ref11@--> Admit
    Steady ref12@--> Declare
    Steady ref13@--> Bind
    Admit ref14@--> Schedule
    Cutover ref15@--> Match
    Cutover ref16@--> Suffix
    Cutover ref17@--> Rebind
    Rebind ref18@--> Admit
    Emit ref19@--> Root
    Root ref20@--> Specialize
    Compile ref23@--> Tick
    Routes ref24@--> Realize
    Schedule ref25@--> Routes
    Background ref26@--> Schedule
    Admit ref27@--> Background
    Declare ref28@--> Admit
    Bind ref29@--> Background
    Bind ref30@--> Declare
    Bind ref31@--> Admit
    Compat ref32@--> Bind
    Compat ref33@--> Declare
    Match ref34@--> Declare
    Rebind ref35@--> Suffix
    Emit ref36@--> Bind
    Root ref37@--> Bind
    Root ref38@--> Admit
    Emit ref39@--> Rebind
    Tick ref40@--> Root

    classDef dataEdge stroke:#ff667f,stroke-width:2.2px;
    classDef controlEdge stroke:#f5ce5b,stroke-width:2.5px,stroke-dasharray:6 4;
    classDef dependencyEdge stroke:#b9c5d4,stroke-width:1.6px;
    class data01,data02,data03,data04,data05,data06,data07,data08,data09,data10 dataEdge;
    class data11,data12,data13,data14,data15,data16,data17,data18,data19,data20 dataEdge;
    class data21,data22,data23,data24,data25,data26,data27,data28,data29,data30 dataEdge;
    class data31,data32,data33 dataEdge;
    class runs01,runs02,runs03,runs04,runs05,runs06,runs07,runs08,runs09,runs10 controlEdge;
    class runs11,runs12,runs13,runs14,runs15,runs16,runs17,runs18,runs19,runs20 controlEdge;
    class ref01,ref02,ref03,ref04,ref05,ref06,ref07,ref08,ref09,ref10 dependencyEdge;
    class ref11,ref12,ref13,ref14,ref15,ref16,ref17,ref18,ref19,ref20 dependencyEdge;
    class ref23,ref24,ref25,ref26,ref27,ref28,ref29,ref30 dependencyEdge;
    class ref31,ref32,ref33,ref34,ref35,ref36,ref37,ref38,ref39,ref40 dependencyEdge;
```

</details>

[Steady lowering](../src/intravenous/graph_jit/graph_jit.cpp#L29092) ·
[Emission](../src/intravenous/graph_jit/graph_jit.cpp#L32093) ·
[Cutover planning](../src/intravenous/graph_jit/graph_jit.cpp#L31844) ·
[Compilation bridge](../src/intravenous/app/bridges/project_graph_graph_jit_bridge.cpp#L8) ·
[Execution bridge](../src/intravenous/app/bridges/project_graph_graph_executor_bridge.cpp#L10)

#### Port grouping and Event storage trials

`plan_port_atoms()` returns Event port subset indices for
`plan_event_groups()`. Each delivery updates its source and target
capabilities once. Grouping accumulates the per-target compensation
and per-source transport facts before assigning groups. Sample producer
groups take their initial connections from the source atom incidence
already recorded in `BackgroundEvaluationPlan`.
[Port subsets](../src/intravenous/graph_jit/graph_jit.cpp#L11718) ·
[Event groups](../src/intravenous/graph_jit/graph_jit.cpp#L12399)

`prepare_event_ports()` records which producer group owns each detached
connection. These records survive a change of Tick order. For one order,
`prepare_event_port_bindings()` builds `PreparedEventBindings` and
accounts for conversion and feedback work. Event conversion sharing uses
one key for initial binding and the alias pass. It includes the source,
capacity, conversion, scope, and source-index requirements. Conversions
feeding a merge also match its exact history window.

`fit_realtime_stack()` retains one prepared Event plan after a retry
needs a different Event layout. Changes confined to group or feedback
storage reuse the prepared operations and requirements. The retry copies
the binding plan for realization and keeps the prepared cost inputs.
A change in an earlier raw-output or alias choice rebuilds the prepared
plan. That choice trace records only the decisions preparation uses.
The unaliased selection estimates remain separate from the operations
that survive aliasing.
[Prepared Event bindings](../src/intravenous/graph_jit/graph_jit.cpp#L22409) ·
[Stack-budget search](../src/intravenous/graph_jit/graph_jit.cpp#L25725)

`plan_transient_arena()` keeps the occupied ranges in byte-offset order.
Expiration preserves that order, and the first fitting hole gives the
insertion position for a new range. A scratch comparison matched the
previous offsets, arena sizes, and diagnostics in 3,000 generated cases.
Packing 8,000 fully overlapping requests took 291 ms before and 42 ms
after in the isolated comparison.

The packer now stores each occupied range's checked end and tracks the
next expiry and an upper bound on gaps before the last occupied byte.
Ranges are examined for expiration only after that expiry. A request
larger than the gap bound can start its search at the end. In the next
scratch comparison, exact layouts and errors matched across 12,000 cases,
including near-overflow sizes and alignments. The 8,000 fully overlapping
requests fell from 45 ms to 0.21 ms. A workload with expiration and
alignment gaps also improved, and a small workload with at most four
live ranges took similar time.
[Transient arena packing](../src/intravenous/graph_jit/graph_jit.cpp#L25476)

### Steady and cutover root preparation

`RealtimeRootLowering` carries the Tick ports, execution steps, and
activity state bindings that can differ during cutover. Both roots read the
same `LoweringPlan` for configurations, imports, and background bindings.
`build_lowering_plan()` returns the steady `NodeLayout` beside that plan.
`plan_realtime_cutover()` takes ownership of the layout. If a transfer
needs a suffix, the storage allocator extends that layout directly and
`bind_transition_root()` copies and rebinds the Tick records. Both roots
use the same stack placement function. Emission receives the selected
layout after the transfer, binding, and batch checks succeed.

Sample and Event Tick lowering now visit the suffix transfers in the order
storage realization emitted them. They reuse the primitive index from
`RealtimePortInventory` and the accepted `TickCallbackOrder`. Sample
lowering derives positions for callback-elided producers from their first
realtime consumers. It binds whole-state suffixes before composition
sources. Only suffix regions need a slot for a new representation.

A transfer into steady storage carries the transfer plan and uses the
steady root and its port-state realizations. A transition root carries its
own realizations because a subsequent cutover can inherit state while that
root is still running. The Sample binding pass owns mirror placement and
composition rebindings. The Event pass owns sequence startup, pruning, and
merges into the suffix. Storage realization indexes existing transfers
before allocating whole-state suffixes, so a state can check whether it
already has a transfer directly.
[Cutover planning](../src/intravenous/graph_jit/graph_jit.cpp#L31844) ·
[Transition root binding](../src/intravenous/graph_jit/graph_jit.cpp#L31805)

`realize_realtime_port_state_transition_storage()` returns the region handles
it assigned to each private suffix transfer. The transfer plan carries byte
offsets for execution, and `bind_transition_root()` uses the region
handles directly for Tick bindings. The Sample input, output, and composition
paths share one suffix allocation routine.

`SampleTransitionWrites` indexes the writers of each representation in
the candidate Tick plan. It records the first materialization, the first
composition, and whether the representation is a feedback timeline.
Appending a mirror updates that index. An output mirror can become the
first writer of a steady representation before a later input suffix
chooses where to copy it. The Sample binding pass keeps that dependency
and records the writer's callback or composition phase explicitly.
Direct input suffixes and composition-source suffixes use the same
cutover-index lookup when a mirror must skip inherited frames.
[Sample cutover writer bindings](../src/intravenous/graph_jit/graph_jit.cpp#L31146)

The composed-input path formerly reconstructed the source binding from its
retained storage offset, channel, and delay. A graph edit reproduced a cutover
failure with two stereo channels reading the same mono sum. GraphJit reported
`transition source suffix lost its composition input`.
`realize_realtime_port_state_transition_storage()` originally allocated
a raw region for each composition-source transfer. When two target channels
needed the same `SampleCompositionInputPlan`, the first rebind changed the
input that the second transfer tried to find. In another reproduction, those target
channels inherited different predecessor histories. Both would have read
the last suffix if the rebind had only preserved the shared source index.

Sample port-state realization now retains the composition, contribution,
target row, and source column for each retained source when planning a
cutover. Once the suffix bindings are known, lowering gives each source one
column per binding used by the contribution's rows. The contribution retains
its coverage and each row retains its sum order. This keeps a channel's
history separate even when both channels read the same successor source.
[Cutover regression](../tests/modules/graph_jit/transition_gtest.cpp#L2850)

Storage realization groups rewired composition sources before it declares
raw regions. Sharing requires the same predecessor and successor storage
views, inherited and fresh windows, and fresh bytes. Each group has one
physical transfer, ring, and mirror. `SharedSampleCompositionSuffixReader`
identifies the additional semantic state and source whose Tick binding and
retained view must point to that ring. Preparation counts those readers
when checking that every semantic state has a transfer. Activation runs
only the physical transfers. Tick lowering checks that the shared readers
name the same successor source and delays for the mirror. The stereo
regression needs two transfers when its channels share a predecessor sum
and four when the histories come from different sums.

`plan_event_realtime_port_state_realizations()` records the raw region
handle of the retained sequence. It can be a producer stream or compact
carry even if the callback reads from a different representation.
Event suffix lowering uses that handle to clear the steady sequence's
migration identity as it binds the suffix. Retained byte offsets remain
part of the executor's transfer plan. Storage realization appends the
suffix regions before GraphJit copies the mutable Tick records.

### Executor cutover and Tock preview

Cold Event preparation indexes transfers by destination offset to validate
shared geometry, check each primary source's inherited windows, and
determine the earliest stored time and first transfer for the destination.
Activation uses those decisions to start or append to the sequence in
transfer order. It reads the predecessor's actual cursors and events at
activation. Event times still order relative to the prepared earliest time
when the timeline wraps through zero.
The indexed window check matched the pairwise rule in one million generated
checks, including empty windows. In an isolated run with one destination
and 12,000 shuffled windows, the check took 1.5 ms, down from 138 ms.
[Event transfer regression](../tests/realtime_port_state_transition_gtest.cpp#L1644)

`PreparedRealtimePortStateTransition` owns the validated Sample and Event
transfers and the cutover index writes. GraphExecutor reads the semantic
matches when deciding which recordings can carry across the cutover.
The prepared program can be retained for activation after those matches
have served that decision and validation.

An eligible candidate's cutover preparation can become stale against the
active predecessor. The executor then discards that preparation and rebases
accepted successors. A private Tock preview can discard derived results.
Committed Buffered Sequential recordings stay with `PersistedDataStore`.

### Directory layout and dependency boundaries

Application code now groups by component directly under
`src/intravenous/`. The GraphJit and tooling object targets still define
which object files each executable and test links. [CMake targets](../src/intravenous/CMakeLists.txt#L340)

| Directory | Responsibility |
| --- | --- |
| `project/` | Authored instances, connections, selectors, editing, and history. `project/persistence/` holds autosave and project file codecs. |
| `execution/` | Activation, playback, and Tick invocation. `execution/background/` owns Coverage evaluation. `execution/storage/` holds recording storage and the queues that feed it. |
| `graph_jit/` | Graph compilation, including the `GraphJit` entry point, lowering, and code materialization. |
| `packages/` | Package discovery and build, node definition registration, and source introspection. |
| `observations/` | Scope interests, window queries, scheduling, and result delivery. |
| `rpc/` | Socket transport, request parsing, and reply serialization. |
| `audio/` | System audio devices and input synchronization. |
| `app/` | Startup and composition. `app/bridges/` connects the components through linker events. Request and event declarations live with their owners. |

## Open findings and proposals

### Authored routes during a manual takeover (resolved)

The authored path previously called `plan_background_connections()`
and built a temporary set of `BackgroundConnectionPlan` records, Coverage
bindings, and normalized connection indices. Validation uses the port
contracts and the replay dependency graph from that pass. Lowering receives
the effective view's records. Separating the port contract checks and replay
edges from the retained bindings would let the authored view omit that work.
[Authored validation](../src/intravenous/graph_jit/graph_jit.cpp#L11034) ·
[Background connections](../src/intravenous/graph_jit/graph_jit.cpp#L9205)

Both views now share the input contracts read from `ResolvedPortRealization`
and the port declarations. The authored path checks Region cardinality and
complete-buffer sources on the normalized routes, without allocating the effective
view's execution bindings. It transfers the validated Event inventory to
the effective view. `plan_background_connections()` builds the bindings for
the effective view once. `plan_port_atoms()` finds subsets by the existing
channel and port endpoints and preserves the previous order of subset IDs.
[Input contracts](../src/intravenous/graph_jit/graph_jit.cpp#L9084) ·
[Port subset indexing](../src/intravenous/graph_jit/graph_jit.cpp#L11725)

### Sample storage planning

`build_sample_storage_plan()` chooses storage for Sample producer groups
and feedback, binds connections to their representations, and packs the
transient arena. Within each group, `plan_canonical_producer()` selects the
canonical representation and returns its index, block frame count, scheduling
positions, and eligibility to share storage with a detach. The two binding
steps then use that result for ordinary readers and detached branches.
Projected and routed connections are bound after all groups have a canonical
representation.

`bind_canonical_consumers()` searches the materializations it already emitted
for this producer when a second reader requests the same layout and transform.
The shared record keeps the oldest required value, latest read position, and
longest lifetime across its readers. `bind_canonical_feedback()` uses the same
persistent allocation path for a copied ring and compact carry. Compact carry
adds restore and commit operations over that allocation. These steps retain
the per-group append order used by transient packing. A scratch comparison
matched allocations, storage choices, conversion windows, and failure
diagnostics across 20 combinations of producers, reader windows, and
stack weights.
[Producer planning and reader bindings](../src/intravenous/graph_jit/graph_jit.cpp#L17273)

Once the canonical representations exist, `SampleCompositionSources`
binds source channels for routed feedback, channel-granular projections,
and whole-port compositions. It indexes the producer groups by source
port when the first projected channel needs one. A binding carries the
canonical representation index, channel, delays, and logical Coverage
source. Routed and channel-granular reads check their delay against the
source capacity. Whole-port composition retains its existing checks.
Both projection paths use `resolve_sample_projection_layouts()` to
validate channel counts and resolve the conversion before binding sources.
An isolated comparison matched bindings and diagnostics across 4,500
source resolutions, including missing producer groups and Coverage
sources.
[Composition source bindings](../src/intravenous/graph_jit/graph_jit.cpp#L16962)

**Downmix scheduling regression.** A zero-initialized detach that shares
a producer's compact carry can widen the representation's lifetime back
to the restore position. The old planner used that lifetime start for an
ordinary conversion's after-callback operation. The isolated plan placed
the operation after step 0 while the producer ran at step 1. A runtime
regression reproduced silence in the ordinary downmix with compact carry.
The persistent ring produced the expected values.

Ordinary conversions now use the producer's callback position for the
operation and the start of the converted scratch lifetime. The source
buffer can still become live earlier for the restore. A constant
producer's conversion still runs before its first reader. The regression
exercises both storage kinds across two root calls that split a feedback
round.
[Conversion scheduling](../src/intravenous/graph_jit/graph_jit.cpp#L17663) ·
[Runtime regression](../tests/modules/graph_jit/sample_feedback_gtest.cpp#L684)

Transient representations now get their allocation index when created.
`SampleTransientAllocationPlan` carries the checked byte size and alignment.
`SampleRepresentationPlan` carries the lifetime. A conversion that gains
another reader can extend both. Widening the lifetime for a cyclic ready
group only changes the representation. `scope_sample_carries()` does that
before `place_transient_sample_allocations()` builds the packing requests
from the final records. This removes the parallel request and index tables
that had to stay in sync while the plan was being built. An isolated
comparison matched carry scopes, lifetimes, offsets, and diagnostics in
5,000 generated cases.
[Sample storage planner](../src/intravenous/graph_jit/graph_jit.cpp#L30833) ·
[Carry scope and placement](../src/intravenous/graph_jit/graph_jit.cpp#L16775)

### Realtime batch selection

`realtime_ready_group_batches()` checks callback symbols, Tick capture counts,
and overlap between lanes when at least one access writes. Cyclic batches can
run Sample and Event operations around each phase. Root construction checks
cyclic phase structure again when it validates the native callbacks.

The packed transient layout is still needed to check writes between
lanes. Batch admission can move more of its checks ahead of packing if the
callback and binding facts used in each check are already available there.
Root construction checks native callback addresses after lowering has
selected callback symbols.
[Batch eligibility](../src/intravenous/graph_jit/graph_jit.cpp#L25863)

The Front 16 probe of `simple_sine` counted 17 scalar sine specializations
that shared one code address. It saw zero calls to `run_step_batch()` in
the traced block. The audit item above concerns compile-time retries.
Front 16 tracks measuring a block callback and a grouped specialization
for the realtime path.
[Oscillator batching probe](implementation_fronts_direction.md#additional-front-16-work-on-simple_sine-oscillator-batching)

### Ownership in the large source files

| File | Boundary to scrutinize |
| --- | --- |
| [Connection analysis](../src/intravenous/graph_jit/graph_jit.cpp#L11193) | `ConnectionTopology::build()` resolves effective routes and validates authored routes. `schedule_tick()` calls the scheduling and grouping planners and inventories in-flight requirements. `plan_background_bindings()` derives background storage and invocation plans from the scheduled connections. |
| [Lowering planning](../src/intravenous/graph_jit/graph_jit.cpp#L29617) | `build_lowering_plan()` coordinates connection analysis, storage trials, declarations, package imports, and execution planning. It declares node storage after the Tick callback order and buffer placement are accepted. |
| [`project_graph.cpp`](../src/intravenous/project/project_graph.cpp#L1592) | `rebuild_locked()` handles authored edits, calls instance and connection configuration, and publishes a snapshot. `configure_manual_controls()` owns control binding on a finished `ConfiguredGraph`. `handle_socket_rpc_get_graph_scope()` also builds the editor's read model, including manual controls and execution status. |
| [`persisted_data_store.cpp`](../src/intravenous/execution/storage/persisted_data_store.cpp#L3209) | `Candidate::overwrite()` writes positional recordings. `replace_sample_regions()` and `replace_event_regions()` replace authored Regions in the candidate snapshot. The cache policy consumes payload costs and usage facts. The store keeps recording writes, payload estimates, and lease release. |

Review where read-model projection, edit history, and executor preparation
can consume the configured graph and its control bindings directly.
[Graph scope projection](../src/intravenous/project/project_graph.cpp#L3918)

The connection-planning, project graph, and executor tests can follow
production boundaries as they become explicit. Useful divisions include
authored routing versus scheduling, project edits versus execution
publication, and cutover versus background Coverage.
[Connection-planning tests](../tests/graph_jit_connection_plan_gtest.cpp) ·
[Project graph tests](../tests/modules/project_graph_gtest.cpp) ·
[Executor tests](../tests/graph_executor_gtest.cpp)

### Cross-component header dependencies

`Observations::handle_disconnect()` takes
`SocketRpcClientDisconnectedRequest`, so `observations.h` includes
`socket_rpc_requests.h`. A client identity record shared at the event
boundary can remove that dependency.
[Observations interface](../src/intravenous/observations/observations.h#L94)

`GraphJit::handle_project_graph_transaction()` takes
`ProjectGraphGraphJitRequest` through the application bridge. Review which
fields describe compilation and which describe project publication before
moving the project-facing request to that bridge.
[GraphJit request](../src/intravenous/graph_jit/graph_jit.h#L248) ·
[Application bridge](../src/intravenous/app/bridges/project_graph_graph_jit_bridge.cpp#L8)

## Size inventory

Snapshot from 2026-11-21. The scope is project-owned source and test code,
including the client, packages, and build tools. Vendored code, generated
files, data files, and documentation are outside this inventory. Both lists
run from longest to shortest. Size flags code for review.

### Functions over 100 code lines

The list stops at 100 entries. Each count covers the definition from its
signature through its closing line and excludes blank and comment-only
lines. It includes named functions, methods, and Google Test bodies. Inline
callbacks count toward their enclosing definition. Source parsing covers
C++ and TypeScript, including Vue script blocks. The C++ index has parse
gaps, so this is a first pass.

| Code lines | Function | Source |
| ---: | --- | --- |
| 2,569 | `bind_event_ports` | [event_port_plan.cpp:540](../src/intravenous/graph_jit/graph_jit.cpp#L22211) |
| 2,530 | `build_sample_storage_plan` | [sample_storage_plan.cpp:791](../src/intravenous/graph_jit/graph_jit.cpp#L19696) |
| 1,437 | `plan_sample_ports` | [sample_port_plan.cpp:284](../src/intravenous/graph_jit/graph_jit.cpp#L20014) |
| 1,136 | `specialize_transition_plan` | [lowering.cpp:1336](../src/intravenous/graph_jit/graph_jit.cpp#L31217) |
| 989 | `build_background_storage_plan` | [background_storage_plan.cpp:420](../src/intravenous/graph_jit/graph_jit.cpp#L13658) |
| 960 | `BackgroundEvaluationCallFrame::seal` | [background_evaluation_call_frame.cpp:815](../src/intravenous/execution/background/background_evaluation_call_frame.cpp#L815) |
| 852 | `plan_background_connections` | [connection_plan.cpp:3067](../src/intravenous/graph_jit/graph_jit.cpp#L8959) |
| 850 | `plan_declarations` | [lowering_plan.cpp:364](../src/intravenous/graph_jit/graph_jit.cpp#L26589) |
| 824 | `BackgroundStorageRealization::execute_operation` | [background_storage_realization.cpp:1744](../src/intravenous/execution/background/background_storage_realization.cpp#L1744) |
| 718 | `main` | [node_layout_storage.cpp:388](../tests/node_layout_storage.cpp#L388) |
| 683 | `define_background_root_operation` | [lowering.cpp:361](../src/intravenous/graph_jit/graph_jit.cpp#L30242) |
| 646 | `realize_realtime_port_state_transition_storage` | [realtime_port_state_transition.cpp:2781](../src/intravenous/graph_jit/graph_jit.cpp#L43279) |
| 569 | `plan_port_atoms` | [port_group_plan.cpp:293](../src/intravenous/graph_jit/graph_jit.cpp#L11721) |
| 554 | `BackgroundStorageRealization::make_tick_materialization_snapshot` | [background_storage_realization.cpp:2623](../src/intravenous/execution/background/background_storage_realization.cpp#L2623) |
| 550 | `GraphJit::Impl::compile_impl` | [graph_jit.cpp:2015](../src/intravenous/graph_jit/graph_jit.cpp#L3924) |
| 549 | `emit_region_specialization` | [region_specialization_emit.cpp:235](../src/intravenous/graph_jit/graph_jit.cpp#L38996) |
| 531 | `plan_sample_realtime_port_state_realizations` | [lowering_plan.cpp:1251](../src/intravenous/graph_jit/graph_jit.cpp#L27469) |
| 517 | `build_lowering_plan` | [lowering_plan.cpp:3700](../src/intravenous/graph_jit/graph_jit.cpp#L29281) |
| 488 | `parse_socket_rpc_request` | [socket_rpc_requests.cpp:256](../src/intravenous/rpc/socket_rpc_requests.cpp#L256) |
| 486 | `plan_execution` | [lowering_plan.cpp:2651](../src/intravenous/graph_jit/graph_jit.cpp#L28850) |
| 461 | `SocketRpcRouteRegistry::SocketRpcRouteRegistry` | [socket_rpc_routes.cpp:177](../src/intravenous/rpc/socket_rpc_routes.cpp#L177) |
| 460 | `execute_realtime_port_state_transfers` | [realtime_port_state_transition.cpp:3496](../src/intravenous/graph_jit/graph_jit.cpp#L43995) |
| 456 | `build_structural_sample_routes` | [connection_plan.cpp:745](../src/intravenous/graph_jit/graph_jit.cpp#L6997) |
| 422 | `build_steady_storage_transfers` | [realtime_port_state_transition.cpp:1122](../src/intravenous/graph_jit/graph_jit.cpp#L41620) |
| 418 | `validate_prepared_transitions` | [realtime_port_state_transition.cpp:2087](../src/intravenous/graph_jit/graph_jit.cpp#L42585) |
| 399 | `ModuleLoader::Impl::load_compiled_package` | [loader.cpp:1195](../src/intravenous/module/loader.cpp#L1195) |
| 389 | `NodeInstances::apply_project_graph_transaction` | [node_instances.cpp:1561](../src/intravenous/project/node_instances.cpp#L1561) |
| 379 | `plan_event_realtime_port_state_realizations` | [lowering_plan.cpp:1815](../src/intravenous/graph_jit/graph_jit.cpp#L28023) |
| 371 | `realtime_ready_group_batches` | [lowering_plan.cpp:3232](../src/intravenous/graph_jit/graph_jit.cpp#L25615) |
| 355 | `BackgroundPropagationWorkspace::prepare` | [background_coverage_propagation.cpp:2337](../src/intravenous/execution/background/background_coverage_propagation.cpp#L2337) |
| 348 | `TickInvocationWorkspace::Impl::Impl` | [tick_invocation_frame.cpp:958](../src/intravenous/execution/tick_invocation_frame.cpp#L958) |
| 341 | `load_metadata` | [iv_package_finalize.cpp:697](../package_tools/iv_package_finalize.cpp#L697) |
| 341 | `validate_background_runtime_plan` | [background_storage_plan.cpp:1461](../src/intravenous/graph_jit/graph_jit.cpp#L14699) |
| 323 | `RegionSpecializationCompiler::compile` | [graph_jit.cpp:1503](../src/intravenous/graph_jit/graph_jit.cpp#L3412) |
| 323 | `ModuleLoaderPackages.RegisteredNodeAndModuleUseProviderConstructionArguments` | [module_loader_failures_gtest.cpp:733](../tests/module_loader_failures_gtest.cpp#L733) |
| 320 | `BackgroundStorageRealization::BackgroundStorageRealization` | [background_storage_realization.cpp:1102](../src/intravenous/execution/background/background_storage_realization.cpp#L1102) |
| 315 | `ProjectGraph::rebuild_locked` | [project_graph.cpp:1592](../src/intravenous/project/project_graph.cpp#L1592) |
| 315 | `GraphJitRuntimeFixture.GeneratedRegionAndCoverageCallbacksPreserveAuthoredRegions` | [background_gtest.cpp:625](../tests/modules/graph_jit/background_gtest.cpp#L625) |
| 308 | `createAutomationCurvePresentation` | [automationCurvePresentation.ts:86](../vscode/client/src/automationCurvePresentation.ts#L86) |
| 302 | `make_replacement_snapshot` | [project_graph_gtest.cpp:639](../tests/modules/project_graph_gtest.cpp#L639) |
| 301 | `layout_event_ports` | [event_port_plan.cpp:3283](../src/intravenous/graph_jit/graph_jit.cpp#L25071) |
| 299 | `BackgroundEvaluationTransaction::Impl::run` | [background_evaluation_transaction.cpp:1670](../src/intravenous/execution/background/background_evaluation_transaction.cpp#L1670) |
| 286 | `GraphEditorProvider::attach` | [graphEditorProvider.ts:484](../vscode/client/src/graphEditorProvider.ts#L484) |
| 282 | `ProjectGraph::handle_socket_rpc_get_graph_scope` | [project_graph.cpp:3918](../src/intravenous/project/project_graph.cpp#L3918) |
| 280 | `normalize_sample_target_projections` | [connection_plan.cpp:1509](../src/intravenous/graph_jit/graph_jit.cpp#L7765) |
| 275 | `capture_inputs` | [graph_jit.cpp:195](../src/intravenous/graph_jit/graph_jit.cpp#L2117) |
| 274 | `finalize_background_runtime_plan` | [background_storage_plan.cpp:1809](../src/intravenous/graph_jit/graph_jit.cpp#L15047) |
| 272 | `inventory_sample_connections` | [connection_plan.cpp:1230](../src/intravenous/graph_jit/graph_jit.cpp#L7482) |
| 264 | `plan_package_imports` | [lowering_plan.cpp:2254](../src/intravenous/graph_jit/graph_jit.cpp#L28453) |
| 262 | `RootPlanBuilder::build_binding_template` | [root_plan.cpp:1608](../src/intravenous/graph_jit/graph_jit.cpp#L34255) |
| 261 | `ModuleLoader::Impl::build` | [loader.cpp:853](../src/intravenous/module/loader.cpp#L853) |
| 257 | `main` | [iv_edit_latency_benchmark.cpp:1038](../benchmark/iv_edit_latency_benchmark.cpp#L1038) |
| 255 | `BackgroundStorageRealization.FreezesTickVisibleStorageAndDefersPinnedSnapshotReclamation` | [background_storage_realization_gtest.cpp:497](../tests/background_storage_realization_gtest.cpp#L497) |
| 254 | `schedule_background_topology` | [connection_plan.cpp:3978](../src/intravenous/graph_jit/graph_jit.cpp#L9991) |
| 249 | `ProjectPersistence::replay` | [project_persistence.cpp:258](../src/intravenous/project/persistence/project_persistence.cpp#L258) |
| 247 | `construct_value` | [configuration_expression.cpp:545](../src/intravenous/project/configuration_expression.cpp#L545) |
| 241 | `plan_event_groups` | [port_group_plan.cpp:1085](../src/intravenous/graph_jit/graph_jit.cpp#L12413) |
| 240 | `NodeInstances::configure_and_embed` | [node_instances.cpp:1048](../src/intravenous/project/node_instances.cpp#L1048) |
| 236 | `build_structural_event_routes` | [connection_plan.cpp:1917](../src/intravenous/graph_jit/graph_jit.cpp#L7802) |
| 225 | `inject_package_configuration_metadata` | [iv_package_finalize.cpp:1992](../package_tools/iv_package_finalize.cpp#L1992) |
| 222 | `ProjectGraph::compile_graph` | [project_graph.cpp:720](../src/intravenous/project/project_graph.cpp#L720) |
| 218 | `build_semantic_background_plan` | [connection_plan.cpp:2727](../src/intravenous/graph_jit/graph_jit.cpp#L8609) |
| 215 | `BackgroundStorageRealization::stage_persisted_data` | [background_storage_realization.cpp:3183](../src/intravenous/execution/background/background_storage_realization.cpp#L3183) |
| 215 | `IvModuleSourceIntrospection::query_by_spans` | [iv_module_source_introspection.cpp:421](../src/intravenous/packages/iv_module_source_introspection.cpp#L421) |
| 214 | `validate_tick_runtime_plan` | [background_storage_plan.cpp:2094](../src/intravenous/graph_jit/graph_jit.cpp#L15332) |
| 213 | `execute_realtime_root` | [realtime_root.cpp:2233](../src/intravenous/graph_jit/graph_jit.cpp#L37972) |
| 210 | `BackgroundEvaluationTransaction::Impl::select_storage_regions` | [background_evaluation_transaction.cpp:960](../src/intravenous/execution/background/background_evaluation_transaction.cpp#L960) |
| 208 | `inventory_event_connections` | [connection_plan.cpp:2163](../src/intravenous/graph_jit/graph_jit.cpp#L8083) |
| 206 | `BackgroundEvaluationCallFrame.OwnsOperationFramesAndTockBindings` | [background_storage_realization_gtest.cpp:2300](../tests/background_storage_realization_gtest.cpp#L2300) |
| 205 | `NodeInstances::configure_cached` | [node_instances.cpp:651](../src/intravenous/project/node_instances.cpp#L651) |
| 205 | `ProjectGraph::handle_observation_request` | [project_graph.cpp:4210](../src/intravenous/project/project_graph.cpp#L4210) |
| 202 | `deserialize_binary_configured_graph` | [configured_graph_binary_archive.hpp:1013](../src/intravenous/module/configured_graph_binary_archive.hpp#L1013) |
| 201 | `finalize_tick_runtime_plan` | [background_storage_plan.cpp:2420](../src/intravenous/graph_jit/graph_jit.cpp#L15658) |
| 199 | `GraphJitRuntimeFixture.PersistedTickRecordingsFeedPlanarSampleAndEventCoverageInputs` | [background_gtest.cpp:1375](../tests/modules/graph_jit/background_gtest.cpp#L1375) |
| 193 | `run` | [iv_playback_benchmark.cpp:238](../benchmark/iv_playback_benchmark.cpp#L238) |
| 192 | `ConfigurationTypeIdentityCollector::schema_metadata` | [iv_clang_source_introspection_plugin.cpp:1762](../package_tools/iv_clang_source_introspection_plugin.cpp#L1762) |
| 191 | `ProjectGraph::compile_worker` | [project_graph.cpp:1085](../src/intravenous/project/project_graph.cpp#L1085) |
| 190 | `ProjectGraph::apply_edit_locked` | [project_graph.cpp:2667](../src/intravenous/project/project_graph.cpp#L2667) |
| 190 | `GraphJitSharedRuntimeFixture.BuildPackage` | [runtime_gtest.cpp:261](../tests/modules/graph_jit/runtime_gtest.cpp#L261) |
| 189 | `NodeDefinitions::handle_package_definitions_publication` | [node_definitions.cpp:101](../src/intravenous/packages/node_definitions.cpp#L101) |
| 188 | `GraphJitRuntimeFixture.DynamicManualControlInterpolatesAcrossAllPrimitiveSlices` | [manual_control_gtest.cpp:231](../tests/modules/graph_jit/manual_control_gtest.cpp#L231) |
| 187 | `BackgroundStorageRealization::seal` | [background_storage_realization.cpp:1544](../src/intravenous/execution/background/background_storage_realization.cpp#L1544) |
| 187 | `GraphJitSampleStoragePlan.DetachedCompositionUsesPersistentShiftedTimeline` | [storage_plan_gtest.cpp:1175](../tests/modules/graph_jit/storage_plan_gtest.cpp#L1175) |
| 186 | `plan_sample_groups` | [port_group_plan.cpp:879](../src/intravenous/graph_jit/graph_jit.cpp#L12230) |
| 183 | `applyMessage` | [GraphEditor.vue:1142](../vscode/client/webview/graph/GraphEditor.vue#L1142) |
| 182 | `BackgroundEvaluationCallFrame.ReservesAndValidatesReplaySchedule` | [background_storage_realization_gtest.cpp:2759](../tests/background_storage_realization_gtest.cpp#L2759) |
| 182 | `GraphJitRuntimeFixture.CyclicRegionSpecializationMatchesInterpreterAndIsReused` | [specialization_gtest.cpp:96](../tests/modules/graph_jit/specialization_gtest.cpp#L96) |
| 180 | `expand_output_gains` | [output_gain.h:110](../src/intravenous/graph_jit/output_gain.h#L110) |
| 179 | `RootPlanBuilder::build_tick_slots` | [root_plan.cpp:1200](../src/intravenous/graph_jit/graph_jit.cpp#L33847) |
| 178 | `run` | [headlessClient.ts:71](../vscode/client/src/headlessClient.ts#L71) |
| 175 | `expect_latent_sample_window_survives_cutover` | [transition_gtest.cpp:331](../tests/modules/graph_jit/transition_gtest.cpp#L331) |
| 174 | `ProjectGraph::dispatch_node_message_locked` | [project_graph.cpp:2088](../src/intravenous/project/project_graph.cpp#L2088) |
| 173 | `inventory_sequential_input_in_flight_values` | [connection_plan.cpp:4414](../src/intravenous/graph_jit/graph_jit.cpp#L10316) |
| 173 | `RootPlanBuilder::composition_write` | [root_plan.cpp:564](../src/intravenous/graph_jit/graph_jit.cpp#L33211) |
| 173 | `activate` | [extension.ts:127](../vscode/client/src/extension.ts#L127) |
| 172 | `run_server_mode` | [app.cpp:314](../src/intravenous/app/app.cpp#L314) |
| 172 | `configure_manual_controls` | [project_graph.cpp:1414](../src/intravenous/project/project_graph.cpp#L1414) |
| 171 | `finalize_schedule` | [realtime_schedule_plan.cpp:133](../src/intravenous/graph_jit/graph_jit.cpp#L12804) |
| 171 | `GraphJitConnectionPlan.RetainsCompleteBackgroundTopologyAndRetention` | [graph_jit_connection_plan_gtest.cpp:2953](../tests/graph_jit_connection_plan_gtest.cpp#L2953) |
| 170 | `BackgroundCoverageState::prepare_migration_from` | [background_coverage_propagation.cpp:2017](../src/intravenous/execution/background/background_coverage_propagation.cpp#L2017) |

### Files over 1,000 lines

The list stops at 35 entries. File counts include blank lines and comments.

| Lines | File |
| ---: | --- |
| 5,275 | [`src/intravenous/graph_jit/connection_plan.cpp`](../src/intravenous/graph_jit/graph_jit.cpp#L6340) |
| 5,070 | [`tests/graph_jit_connection_plan_gtest.cpp`](../tests/graph_jit_connection_plan_gtest.cpp) |
| 5,028 | [`tests/modules/project_graph_gtest.cpp`](../tests/modules/project_graph_gtest.cpp) |
| 4,841 | [`tests/graph_executor_gtest.cpp`](../tests/graph_executor_gtest.cpp) |
| 4,417 | [`src/intravenous/project/project_graph.cpp`](../src/intravenous/project/project_graph.cpp) |
| 4,314 | [`src/intravenous/graph_jit/lowering_plan.cpp`](../src/intravenous/graph_jit/graph_jit.cpp#L26254) |
| 4,044 | [`src/intravenous/execution/storage/persisted_data_store.cpp`](../src/intravenous/execution/storage/persisted_data_store.cpp) |
| 3,965 | [`src/intravenous/graph_jit/realtime_port_state_transition.cpp`](../src/intravenous/graph_jit/graph_jit.cpp#L40525) |
| 3,690 | [`src/intravenous/graph_jit/sample_storage_plan.cpp`](../src/intravenous/graph_jit/graph_jit.cpp#L16035) |
| 3,660 | [`src/intravenous/graph_jit/lowering/event_port_plan.cpp`](../src/intravenous/graph_jit/graph_jit.cpp#L21660) |
| 3,608 | [`tests/persisted_data_store_gtest.cpp`](../tests/persisted_data_store_gtest.cpp) |
| 3,469 | [`src/intravenous/execution/background/background_storage_realization.cpp`](../src/intravenous/execution/background/background_storage_realization.cpp) |
| 3,404 | [`tests/modules/graph_jit/transition_gtest.cpp`](../tests/modules/graph_jit/transition_gtest.cpp) |
| 3,299 | [`src/intravenous/ports.h`](../src/intravenous/ports.h) |
| 3,232 | [`tests/background_storage_realization_gtest.cpp`](../tests/background_storage_realization_gtest.cpp) |
| 3,032 | [`package_tools/iv_package_finalize.cpp`](../package_tools/iv_package_finalize.cpp) |
| 2,933 | [`src/intravenous/execution/graph_executor.cpp`](../src/intravenous/execution/graph_executor.cpp) |
| 2,929 | [`src/intravenous/graph_jit/realtime/root_plan.cpp`](../src/intravenous/graph_jit/graph_jit.cpp#L32681) |
| 2,863 | [`src/intravenous/graph_jit/lowering.cpp`](../src/intravenous/graph_jit/graph_jit.cpp#L29913) |
| 2,823 | [`tests/node_build_request_gtest.cpp`](../tests/node_build_request_gtest.cpp) |
| 2,795 | [`package_tools/iv_clang_source_introspection_plugin.cpp`](../package_tools/iv_clang_source_introspection_plugin.cpp) |
| 2,719 | [`src/intravenous/execution/background/background_coverage_propagation.cpp`](../src/intravenous/execution/background/background_coverage_propagation.cpp) |
| 2,713 | [`src/intravenous/graph_jit/graph_jit.cpp`](../src/intravenous/graph_jit/graph_jit.cpp#L1998) |
| 2,679 | [`src/intravenous/graph_jit/background_storage_plan.cpp`](../src/intravenous/graph_jit/graph_jit.cpp#L13259) |
| 2,452 | [`src/intravenous/graph_jit/realtime_root.cpp`](../src/intravenous/graph_jit/graph_jit.cpp#L35765) |
| 2,276 | [`tests/modules/graph_jit/background_gtest.cpp`](../tests/modules/graph_jit/background_gtest.cpp) |
| 2,154 | [`src/intravenous/execution/background/background_evaluation_transaction.cpp`](../src/intravenous/execution/background/background_evaluation_transaction.cpp) |
| 2,041 | [`tests/modules/graph_jit/samples_gtest.cpp`](../tests/modules/graph_jit/samples_gtest.cpp) |
| 1,984 | [`src/intravenous/project/node_instances.cpp`](../src/intravenous/project/node_instances.cpp) |
| 1,957 | [`tests/modules/graph_jit/storage_plan_gtest.cpp`](../tests/modules/graph_jit/storage_plan_gtest.cpp) |
| 1,942 | [`src/intravenous/module/loader.cpp`](../src/intravenous/module/loader.cpp) |
| 1,906 | [`src/intravenous/execution/background/background_evaluation_call_frame.cpp`](../src/intravenous/execution/background/background_evaluation_call_frame.cpp) |
| 1,849 | [`src/intravenous/graph_jit/lowering/sample_port_plan.cpp`](../src/intravenous/graph_jit/graph_jit.cpp#L19711) |
| 1,833 | [`tests/modules/graph_jit/events_gtest.cpp`](../tests/modules/graph_jit/events_gtest.cpp) |
| 1,780 | [`src/intravenous/continuous_value.h`](../src/intravenous/continuous_value.h) |
