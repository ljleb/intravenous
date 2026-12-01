# Outstanding Implementation Fronts

> **2026-11-30 accepted design change:** [Connection Delay And Weighted Latency Compensation](./connection_delay_and_weighted_compensation_direction.md).
> The owner-approved weighted connection-delay change reopens the relevant Front 7 timing work and its dependent storage, revision, background and application boundaries. Dated detach implementation checkpoints below describe the old source and are not requirements for the new feature. See the new coordination entry in Front 7.
> [Pre-change snapshot](./historical/connection_delay_before_weighted_compensation_2026-11-30/implementation_fronts_direction.md).

> **2026-11-16 normative port/executor update:** [Output Capabilities, Buffer Access, And Background Demand](./output_capabilities_and_background_demand.md)
> supersedes older wording about output retention, whole-Region materialization,
> and Tick-only Sequential output declarations in this document. Source-status
> observations using `TickOutputConfig`/`OutputRetention` still describe the
> unmigrated implementation; they do not redefine the target contract. The
> displaced design is preserved in the [historical predecessor](./historical/output_ports_before_computed_buffered_2026-11-16.md).

_Status: coordination map for design work that is compatible with the current direction but has not yet fully landed in the implementation._

> **Subsequent normative API decision (2026-11-12):** the intended authored
> lifecycle now uses one `Node::State` for mutually exclusive Tick/Tock concrete
> primitives, with uniform `InitializationContext<Node>`, `MoveContext<Node>`, and
> `ReleaseContext<Node>` signatures. Tock `move()` permits background-safe
> generation migration, with fresh initialization as fallback. Older Front
> checkpoints below retain their historical implementation names and observations;
> see [Node Interaction And Presentation Communication Direction](./node_interaction_and_presentation_communication_direction.md)
> and [the archived pre-unification contract](./historical/node_state_lifecycle_before_unification_2026-11-12.md).

> **Implementation order (2026-11-12):** the remaining Vue-client, node-interaction,
> `Node::State` unification, and observation work is ordered in
> [Vue Client Implementation Stages](./vue_client_implementation_stages.md) rather
> than by new fronts.

This document groups the remaining work by implementation ownership rather than by
which design document first introduced it. The goal is to make the outstanding work
parallelizable: one person or team should be able to own one front, define the missing
local details inside that boundary, and integrate through explicit contracts with the
other fronts.

This is not a replacement for the detailed design documents. Those documents remain
normative for semantics. This document answers a different question: **where should
implementation ownership be cut?**

A front may contain a mixture of completely unimplemented work and partially landed
infrastructure. "Outstanding" means the front is not complete enough to remove from
the implementation roadmap.

## Coordination principles

The fronts below follow five rules:

1. **Separate semantic contracts from storage representations.** Port realization,
   random-access storage, capture, and revision migration interact, but they should not
   be one implementation project.
2. **Keep authored callback shape behind node traits.** GraphJit should consume
   normalized operations and solved realizations rather than rediscovering source-level
   callback choices.
3. **Keep project intent distinct from derived runtime state.** Configuration source,
   connections, semantic node events, and persistence belong to the control plane;
   GraphJit and executor runtime artifacts do not.
4. **Land correctness before optimization.** Revision continuity, transactionality,
   and semantic delivery must not depend on a later batching/fusion/PGO pass.
5. **Depend on completed explicit integration contracts.** If a neighboring front's
   current representation cannot support the feature, record that mismatch as
   implementation friction and change the dependency order or design. Do not bridge an
   incomplete prerequisite with a temporary adapter merely to keep another front
   moving. The superseded policy is retained in
   [historical documentation](./historical/implementation_fronts_temporary_adapter_policy.md).

## Lane nesting, runtime reset, and package isolation

_Implementation status and open questions, 2026-11-25._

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

### Tick resampling and computed source demand

_Implementation status and friction, 2026-11-26._

The complete-buffer branch uses `TickInvocationWorkspace::bind` to supply an
already-pinned `RandomAccessContinuousInputPort` and has zero added output
latency. The current `prepared_window_at()` walks logical Regions in their
published order. Cost depends on the Region count. An indexed lookup would
have to preserve the selected Region when Regions overlap and when ranges
cross the signed ordering seam. [Complete-buffer API](./random_access_port_data_direction.md#complete-buffer-tick-resampling)

`BackgroundPropagationWorkspace::replay_reverse_coverage` now includes each
output's finalization latency in its Sequential input demand. The replay call
frame runs those extra positions and publishes only the selected output range.
This supports Tick nodes with bounded input history and output latency.
The replay root resets pending output scratch before a disjoint range. It
retains values across adjacent callback blocks of the same range.

`BackgroundEvaluationCallFrame` uses the resolved port geometry to store
`Sample` and `FractionalGlobalIndex` values during replay. It binds complete
Region and Coverage inputs to the same Tick callback that runs in the foreground.
`validate_contextual_replay_realization` still requires project-rate Sequential
ports. A resampler can use a source buffer at a different pace because its
callback selects taps on the source grid.

The deferred branch cannot reuse existing Tick port latency alone.
`GraphExecutor::evaluate_generation` builds `CoveragePropagationRequest`
before the Tick callback and `append_tick_materialization_demands` requests
complete Random Access inputs or Sequential playhead ranges. Neither carries
the sample coordinates learned from live Tick execution. There is also no
completion keyed by the output sample whose finalization depends on those
coordinates. Treating explicit coordinates as a Sequential input with latency
would change which data it reads. Asking for complete buffers would force
unbounded computation for sources such as a procedural Automation Curve.

`DeferredTickInputRequests` now records callback requests against a physical
execution range. It copies the requested source coordinates into a bounded
queue and lets the worker select a fixed prefix. `BackgroundEvaluationTransaction`
turns that prefix into sparse input demand. Its materialization snapshot carries
the ticket for the prepared prefix.

`TickInvocationWorkspace` binds the queue to continuous windowed inputs.
`GraphExecutor` keeps their demand in each replacement snapshot until the last
consuming sample runs. It gates Tick on the ticket carried by the adopted
snapshot. The queue retains pending tap requests across a foreground seek.
The worker selects the live graph's coherent data version when it prepares
those taps. [Earlier request transport](./historical/tick_resampler_first_proposal_2026-11-26.md)

At a structural cutover, `GraphExecutor` copies the outstanding requests for
each matching deferred input. The consumer, preparation lead, and resolved
source routes must match. The copy keeps the original execution range, tap
coordinates, and deadline. Tick can read ready taps from the predecessor's
immutable selection while the worker establishes a canonical selection for
the successor. The successor worker takes over preparation of requests that
were still unready. A compatible steady-code replacement keeps the same
queue. Reset and incompatible inputs start fresh.
[Earlier structural cutover behavior](./historical/tick_resampler_first_proposal_2026-11-26.md#request-ownership-before-structural-cutover-support)

Design requirements for the deferred branch:

1. Give GraphJit a way to distinguish complete-buffer access from bounded
   coordinate demand. For the same algorithm, resolve zero added output
   latency when the selected input strategy guarantees readiness by Tick.
   Resolve a fixed output finalization lead for live coordinate requests.
   Any request produced inside Tick needs a deadline in a later callback.
2. Support `request_input()` in Tick with a fixed, executor-owned realtime
   reserve. The scheduled preparation lead identifies when the request is due
   in physical Sequential execution order, including across split callbacks.
   Node code can retain coordinates with Sequential input history or `State`.
   The executor can reserve descriptors and payload for a graph without
   requiring a numeric maximum from every node author. A node-supplied bound
   would help prove capacity before activation. The worker still needs measured
   cost and request deadlines to decide what work to start first. The runtime
   must report reserve exhaustion at submission and must not enqueue a partial
   request.
3. Batch those coordinates into `InputCoverageRequest::sample_positions` and
   publish a complete prepared result for one selected data version through
   the background transaction. Preserve the request's execution deadline and
   version. A running seek cuts the old foreground segment and joins the new
   segment in the same physical Sequential order. Keep requests issued by
   executed callbacks whose output is still due across the seam. Discard
   speculative requests beyond the cut. Reset clears the execution history.
   A structural cutover preserves the unrendered requests for compatible
   deferred inputs along with their execution deadlines.
   [Earlier request ownership proposal](./historical/tick_resampler_first_proposal_2026-11-26.md)
4. Check results for due output ranges before entering the Tick root. When the
   background worker misses a deadline, report a playback underrun without
   advancing the graph. Distinguish that failure from a known source gap.

The builtins now use one `LinearResampler` Tick callback. It has no node
`State`. The stereo module routes each channel through that same node type.
GraphJit chooses the lead from the authored producers and the compiled root
block size. `constrain_ports()` ties `position` history and `out` latency to
that value. With positive lead, the callback submits an empty request for a
known gap in `position`. It checks the original due request and reads the
corresponding fractional coordinate from the input's Sequential history.
This preserves the distinction between an uncovered position and a valid
coordinate of zero across a foreground seek.

Background replay splits a range at the compiled block limit or the smallest
resolved input preparation lead. Before each block, its call frame collects
due requests by port. `BackgroundEvaluationTransaction` prepares those
positions in one nested evaluation against the selected data version. The
next Tick callback can consume those values and submit another request.
The call frame drops requests due beyond the last callback of the current
range, including its output finalization tail.

This path keeps a replay node on the current worker until its selected ranges
finish. It batches the due ports for one callback. It does not suspend the
generated background traversal to run several independent replay nodes in
parallel. Early Tick and scheduling by measured fetch cost remain open.
See [Front 16](#background-work-for-foreground-deadlines) for the measurement
plan and the follow-up on preparation lead.
[Earlier replay discovery options](./historical/tick_resampler_first_proposal_2026-11-26.md#replay-discovery-before-the-deadline-pipeline)

`BackgroundEvaluationTransaction` currently passes positional `IndexCoverage`
to `make_tick_materialization_snapshot`. The positional branch reads strided
producer windows at their exact selected positions and freezes only the
requested taps. It retains semantic coverage separately and validates the
requested covered taps after carrying forward retained windows. A request
entirely in a known gap can publish an empty input view. The prepared root
binds a single coherent input view per port. The queue keeps the execution
range for each deferred request and blocks a due callback until a snapshot
covers its ticket.

### Foreground prefixes for early Tick

The owner chose to drain the bounded prefix before applying a seek. This keeps
stateful Tick execution forward-only. `GraphExecutor::ForegroundPrefix` owns
one preallocated reservation. It brings the admitted transport block and the
physical range in the deferred input queue together with the pinned generation,
code, Tick root, input snapshot, and observation frame. The worker claims the
reservation once and publishes it ready. The device thread obtains each slice
from it without waiting. `ProjectPlayback` applies the selected command on the
first successful foreground slice. Finishing the last slice releases the slot
and permits a cutover or reuse of its transfer buffer. A discarded provisional
reservation releases the slot after the worker acknowledges restoration.
`SystemAudioDevices::output_render_loop()` and the playback benchmark split
their device buffers at that boundary before binding the audio spans.
[Earlier seek alternatives](./historical/tick_resampler_first_proposal_2026-11-26.md#seek-alternatives-for-early-tick)

The graph worker executes the early groups outside the retryable publication
transaction. `BackgroundEvaluationTransaction::run()` can fail at residency or
publication after `background_operations.evaluate()` returns. The worker can
retry that transaction. If it ran a stateful early Tick callback inside that
transaction, a retry would advance the node through the same samples again.
`NodeStorage` transfers state across cutovers, and it has no checkpoint or
rollback operation for arbitrary authored `State` and local arrays.

_Implementation friction._ The worker was expected to reuse parts of
`RealtimeRootPlan`. `execute_realtime_root()` binds Sample and Event representations
to stack scratch for one invocation. `plan_transient_arena()` can reuse the
same bytes for values with disjoint lifetimes in that root. Its Sequential
pace cursors also advance at the end of the whole invocation. Merely skipping
early steps in the device root would lose their output views and leave
both roots updating the same cursor state. Keeping a complete root frame alive
for every prepared block would retain all transient bytes and still require
new cursor ownership.

Partition the schedule before lowering transient storage. Give each root its
own scratch and cursor updates. Plan owned Sample and Event views only for
dependencies that cross from the early root to the foreground root. Reserve
those views and pin the early inputs before advancing authored state. Delivery
can then retry from the same views. The runtime will also need a way to prepare
the next prefix while the current one plays, within the same bounded committed
range. The present handoff supports one outstanding reservation.

`assign_tick_region_owners()` follows the semantic SCCs in dependency order.
An SCC stays live if a member declares `is_live` or an incoming SCC is live.
GraphJit assigns every other Tick SCC to the early schedule. The default for
`is_live` is false. The two system audio device nodes declare it. Package ABI
19 carries the declaration through the compiler record.
`SchedulePlan` identifies the unique Sample channels and Event ports crossing
to foreground consumers. Each normalized connection retains its conversion,
IO history, and read latency.

`finalize_schedule()` now orders early groups before foreground groups and
forms batches within each owner. `plan_crossing_representations()` identifies
the lowered transient Sample and Event allocations that are still needed at
that boundary. It gives each an aligned offset in a compact transfer buffer.
These allocations include compiler-generated storage with a lifetime across
the boundary.

`execute_tick_root_part()` now executes the two group ranges with separate
scratch calls. For one sealed prefix, the worker uses the current physical
cursors and copies the crossing scratch ranges to the transfer buffer.
The foreground uses those bytes and advances the persistent cursors as it
consumes slices. The one-prefix ownership handoff keeps persistent Sample
and Event rings, live coverage, and the selected input snapshot available
until the last foreground slice. Recording chains, deferred request batches,
and the shared observation frame publish at that boundary.

`SystemAudioDevices::output_render_loop()` can start a prefix at a device
boundary or request the next one after rendering. A remainder of an oversized
device request can still use the complete root. A fresh graph can use its
startup transition root for its first prefix. The worker and every foreground
slice use the same pinned root through that prefix.

While the foreground is paused after load or reset, the executor requests
the first running playback window at the selected start. The worker prepares
one provisional prefix. Play promotes it when the position, input selection,
and sample rate match and the worker has finished. The playhead stays held
until the first slice renders. A paused seek or a replacement graph can
discard an unplayed prefix. The worker releases its unpublished recording and
request batches and reinstates the fresh NodeStorage before allowing the new
selection to run. This reset of provisional state applies only until the
first foreground slice plays.

_Accepted direction, 2026-11-26._

The owner chose the stateful run-ahead pipeline with a single shared Tick
cutover. An ordinary edit can wait for the first execution index neither
part has passed. The existing state and in-flight transfer rules apply there.
[Cutover contract](./project_playback_and_presentation_grids_direction.md#background-preparation-pending-seeks-and-missed-deadlines)

_Implementation status, 2026-11-26._

`EarlyTickCursor` now tracks Sequential indices and authored extents for
the worker root across calls. A complete root call or a discarded startup
reanchors the next early call to committed storage. Background evaluation
consumes selected tap positions and a ticket without borrowing the queue.
The new root-level regression runs two early resampler callbacks, resolves
their taps privately, and checks the result before any foreground callback.

`RealtimeGeneration` tracks the next physical execution index for each
part. A complete Tick advances both indices. The early worker advances its
index when it publishes the reservation, and the device advances the
foreground index as it renders slices. Ordinary graph activation checks that
the indices agree and carries that index into the successor, including when
the successor introduces its first deferred input. A reset starts both
indices at zero.

For a committed `ForegroundPrefix`, `GraphExecutor::run_early_tick_prefix()`
now publishes the early part's `DeferredTickInputRequests` before the device
consumes any slices. The device opens the foreground part's request frame
when it consumes the first slice. Admission reserves both request frames
before early Tick advances authored state. They share one request reserve
because the reservation hands off the writer from the worker to the device.
The worker can materialize the early requests while the playhead is still
held. This uses the canonical background transaction. Provisional startup
still holds its requests unpublished so a paused seek can discard the
unplayed state.

`RealtimeRootPlan` now assigns each manual control's effective state and
per-invocation latch to the Tick root that runs its consumer. A shared
`ManualControlId` can still use the same atomic target across both roots.
Each split root also binds its own ranges of `TickInvocationWorkspace`
inputs and capture slots. Recording chains still publish in device order.

`TickTransferBuffer` owns the aligned transient Sample and Event storage
shared by a pair of split-root calls. The worker writes directly into the
buffer and the device binds those same representations when it consumes the
range. This removes the two scratch copies. The root-level Sample regression
prepares two ranges before running any foreground callbacks, then reads each
range from its own buffer in device order.

`TickRecordingBatch` owns the finalized recording chains for one prepared
range. The early root moves its chains into that batch, and the device
publishes it after rendering the last slice. A discarded startup releases
the batch before restarting node state. The recording regression prepares
two ranges and checks that each publishes only its own Sample and Event
records. `LiveObservationHandoff` can also reserve two private frames, and
publishes or discards each frame individually.

`SystemAudioDevices::output_render_loop()` can now request two adjacent
ranges. `GraphExecutor` pins one input selection for the prefix and the
worker prepares both ranges before the first device slice can consume them.
Each range has its own transfer buffer, recording batch, and observation
frame. Play promotes the entire provisional prefix. The foreground commits
each range in order before applying a later seek. The two ranges still use
the same generation and compiled Tick root.

The second range requires enough recording reserve and an already prepared
input selection. The initial two-range scheduler required the combined
extent to fit before the earliest new deferred-input deadline.
`RealtimeRootPlan` also checks that preparing the
second range cannot displace persistent data needed by the first. Retained
crossings initially used the single-range path, as do active state-field
observation overrides. The regression exercises startup with two prepared
ranges and applies a seek after both have rendered.

The worker can prepare due requests from the open early Tick frame and
materialize Sequential inputs for the second range when the published
selection covers only the first. `GraphExecutor::prepare_early_tick_inputs()`
uses a private `BackgroundEvaluationTransaction` and pins the result to
that range. The canonical ticket and publication stay unchanged while a
provisional prefix can still be discarded. The early and foreground
callbacks use the same prepared selection for that range. If private
preparation fails, the first range remains valid and the unexecuted second
range is released. The native regressions exercise the resampler's first
tap requests and a computed Tock input with just the first range published.

`RealtimeRootPlan` now derives a preparation limit for canonical Sample
rings that cross to live consumers. It subtracts the retained window from
the existing ring capacity and projects the remaining slots to project
frames at the port's pace. The device trims the second range to that
limit. A retained Event sequence blocks the second range only when its
scheduled accesses cross the early/foreground boundary. Within a compiled
generation these changes let more prefixes preserve their data in place.
The new Sample regression checks that the device drains both prepared
ranges from a retained ring without substituting a wider allocation.

#### Early Tick preserves foreground semantics

Running Tick early changes when the worker performs the computation. The
foreground root consumes the same Sample values and Events at the same
execution indices, with the same declared latency, state updates, and edit
semantics as the complete root. Play and reset can wait for the first
prepared range to be ready. The resampler's declared latency is part of the
current graph's timing.

`GraphExecutor::activate_pending_at()` waits for the sealed prefix to drain
and for the early and foreground cursors to agree before switching graphs.
A pending edit can postpone admission of the next prefix until the new
graph takes effect. The worker can prepare both ranges in a prefix, but
the device still consumes them in the compiled graph's order. This
cutover works without an early successor finalizing an old foreground
range at a different read offset.

Eligible Tick groups can use the transition root after a cutover. A
transition reservation covers one range so the next reservation can
select the steady root as soon as the transition expires. If a running
device request arrives without a reservation, it can render a complete
Tick block and then request worker preparation for the next block. This
avoids a gap when an edit or seek is ready to apply. Both parts of a
sealed range use the manual-control targets selected at admission.
An observation query queued after a recording publication waits for the
worker pass that covers that publication. Playback can keep announcing
new work while the worker serves the query.

`ReversedTickDependencyUsesLiveStateToFinalizeAnEarlierSample` exercises
an edit that reverses the dependency between a revisable Sample output
and a stateful live node. The existing delay makes each configuration and
their cutover causal. Removing the delay would make one sample depend on
itself. `RunAheadDrainsBeforeReversingALiveDependency` compares the split
render to the complete root through the same edit.
[Earlier latency-hiding proposal](./historical/early_tick_latency_hiding_proposal_2026-11-26.md)

### Project-authored modules and constructor reference order

_Implementation friction, 2026-11-25._

The proposed grouping edit keeps each member's project instance ID and existing
connection endpoints. The first realization approach was to open a
`GraphBuilder` subgraph and configure the selected instances inside it.
`NodeInstances::configure_and_embed()` receives every
`NodeInstanceConfigurationRequest` and orders construction by
`configuration_referenced_instance_ids()`. Each live `NodeRef` argument
requires the referenced instance's `NodeInstancePlacement::root` before the
dependent constructor can run. If A references B and B references C, the
constructor order is C, B, A. Grouping A and C leaves B outside the group.

`GraphBuilderState::finish_scope()` produces a `SubgraphNodeBundle` with a
`child_begin` and `child_count` covering consecutive bundle handles. That
range would include B in the example. A second construction or forced
construction order would change the semantics of live `NodeRef` arguments.
Repacking the finalized graph would require remapping bundles, connections,
symbolic records, and project placement ranges. Rejecting such selections
would make grouping depend on which existing constructors take `NodeRef`.

**Proposed resolution.** Store project module membership explicitly by
instance ID and keep it independent of `ProjectLaneParent`. Configure
existing instances in reference order, then derive the module's member
placements from those IDs. Reuse the boundary port realization for explicitly
declared named ports. Existing `ProjectNodePortMatcher` endpoints keep their
instance IDs and paths. This puts membership lookups in the project graph's
control plane. The executor can still receive the same concrete nodes and
connections for grouping edits that add no signal routes.

Resolve the durable membership, boundary declaration, and edit rules first.
Then carry them through `ProjectEditBatch`, `ProjectEditEffect`,
`ProjectPersistence`, graph-scope reads, and the editor in one feature.
Verify grouping across interleaved constructor dependencies, existing
cross-boundary cables, explicit boundary connections, and save, reopen, and
undo. Inline Module and Extract Module depend on that project-owned scope
contract. [Group design](./node_presentation_and_manual_controls_direction.md#subgraph-presentation-layout) ·
[Constructor order](../src/intravenous/project/node_instances.cpp#L1139) ·
[Bundle range](../src/intravenous/graph/builder/state.cpp#L441)

### Reusable Sample fallback and editable input priorities

_Implementation status and friction, 2026-11-25._

The C++ DSL lowers `a | b` to `SampleFallback`, a replayable pointwise Tick
node that publishes the union of its input coverages. Each input carries its own upstream coverage
through `ContinuousInputPortBinding`. The realtime root queries the same
coverage projections as Sequential gap resolution. Background replay borrows
the coverage it selected for the callback. This makes covered zero and absent
positions distinguishable without a sentinel Sample value. Numeric literals
use `Constant`, which is replayable and publishes full coverage. This changes the native
package ABI. The live and replay regression selects a three-source expression
from both a Tick sink and a background window.

Editable input priorities need a separate destination-side routing record.
`ProjectSampleConnection::inputs` contains matchers, and those matchers
currently carry no fallback set identity. `SampleInputTakeovers::replaces()`
can remove C++ routes before port realization, so assigning a priority to a
popover socket alone cannot bring those routes back in gaps. The Sequential
composition plan stores a flat list of contributions. A fallback plan needs the
destination-local groups before resolving active routes, applying input
combination, and supplying consumers in live execution and replay. Moving an
entire reusable `|` result into one group keeps its internal coverage selection
independent of other cables into that input.

The compact popover interaction was prototyped in a standalone browser page.
Shift opens the chooser during a drag, sockets can accept another source
including the knob's set, and the gaps insert a priority. The editor integration
depends on durable set identities, routing and history rules. Treating drops as
ordinary fan-in would make the preview misrepresent the resulting audio.

**Explicit Tick coverage rules.** Source now uses per-output rules and
`TickReplayMode::{disabled,enabled}` for replay eligibility. The callback keeps the spelling
`propagate_forward_coverage(PropagateForwardCoverageContext<Node>&)`. For
Tick nodes, the context records an output coverage expression during graph
configuration. Tock callbacks retain their current content requests and
Region publication. Evaluate the Tick rule for both live presence and
background coverage. Pointwise replay can continue to derive reverse demand
from the requested output positions and the covered portions of its inputs.
Existing union nodes have explicit rules. A new regression exercises a
stateful Tick node that publishes a finite tail across a block boundary
without becoming replayable. The owner build and runtime tests are pending.
See [Tick Output Coverage And Feedback](./tick_input_union_and_feedback_direction.md).

Move the pointwise presence query onto the Sequential input view as
`ctx.input<"a">().has_coverage()`. A block view should expose coverage in the
same value order as `get_value(i)`. Preserve the distinction between an
upstream value and an input fallback. Skipping silent spans requires its own
state contract.

Then implement persistent input fallback sets and connect them to the compact
Shift-drop chooser. Separate cables may use the same source output in
different sets. A cable dropped onto the knob joins its set. Use the same
destination-side set model for C++ and project wiring. The reusable `|`
expression remains a source that can feed any of those sets.

### Reset graph state startup storage

_Implementation friction and accepted resolution, 2026-11-25._

An in-place reset assumed that reinitializing `NodeStorage` would give each
Sequential input its fresh history. `plan_fresh_sample_storage_values()` can
initialize a shared producer region only when every overlapping window that
uses it agrees on the initial value. In the existing shared-ramp fixture, a
history input needs zero and a compensated input needs 100 for the same last
seven pre-start positions. `specialize_transition_plan()` resolves conflicting
fresh windows with transition-only storage and a corresponding Tick root. An
accepted `CompiledGraph` has the steady layout and the cutover compiled for its
own predecessor, which may have no suffix or a different suffix. Resetting its
bytes cannot supply the missing window and root.

The in-place alternatives were to reserve the startup root and its suffix as
an additional layout variant for each generation, or to generate a startup
path that could supply fresh windows without that suffix.

The owner accepted a fresh execution generation at an ordered cutover. This
avoids extending every generation's `NodeStorage` layout to reserve a separate
startup suffix in advance. Use the existing empty-predecessor startup plan and
retain a reusable startup artifact separately from predictive cutover code.
Temporary runtime storage scales with the two live generations and the new
startup suffix. Initialization can finish ahead of cutover, and the cutover
has no state or history to migrate. Prepare the new background state against
the canonical recordings and retire the old execution state after handoff.
The runtime operation and Shift+R are implemented in source. Runtime verification
is pending.
[Shared-ramp fixture](../tests/test_modules/graph_jit_runtime_shared_package/sample_conversion_and_feedback.inc#L818) ·
[Fresh storage contract](../src/intravenous/graph_jit/realtime_port_state_transition.h#L251) ·
[Transition lowering](../src/intravenous/graph_jit/graph_jit.cpp#L49230)

## Front 1: port constraints and realization

**Primary ownership:** `constrain_ports()`, graph-wide port-property solving, and the
immutable resolved realization consumed by declaration, storage planning, scheduling,
and lowering.

This front owns:

- `ConstrainPortsContext<Node>`;
- dynamic continuous-value `size()` constraints;
- exact `pace()` constraints and pace-domain solving;
- local `pace() = n` ratios and explicit `pace().absolute() = n` graph-time anchors,
  both restricted to power-of-two factors, with one canonical project-rate scale for
  each wholly unanchored connected pace component;
- weighted dyadic pace relations in which each port's authored power-of-two factor is
  relative to its owning node's logical step, connections equate absolute base-2 pace
  exponents, and inconsistent exponent sums around cycles are rejected;
- Sequential-input `history()` constraints;
- Tick-output `latency()` constraints;
- Coverage ordering/sortedness constraints;
- finite registered value-type alternatives and value-type equality constraints;
- explicit audio-capability constraints contributed by graph tiling, applied to every
  tiled continuous port without affecting event ports;
- connection-generated constraints between producer and consumer ports;
- conflict and unresolved-property diagnostics;
- the shared Q64.64 `FractionalGlobalIndex` node-visible execution and transported-
  coordinate domain, the initial supported absolute-exponent range `[-64, +64]`, and
  realization diagnostics for graphs outside that range;
- compiler-owned physical Sequential cursors per used dyadic pace, preserving
  invocation-order storage/history across discontinuous global transport seams without
  exposing another node time coordinate;
- one unchanged project/execution sample rate, constrained port pace as the transported-
  value cadence, and type-owned per-value sample support; distinct physical sample-rate
  domains and fractional resampling are deferred;
- per-port Tick block extents;
- Sequential `block_extended()` realization;
- the initial continuous-value registry, including `Sample`, `FractionalGlobalIndex` and
  `FFTBlock`;
- declaration-generated continuous-value identity/metadata/capability domains, with
  value-type-specific storage and authored-access behavior added by the type extension
  rather than by editing central consumer switches;
- the canonical `FFTBin = std::complex<Sample::storage>` representation and the
  preliminary real-transform `FFTBlock` layout of `N / 2 + 1` explicit complex bins,
  including DC and Nyquist;
- FFT-node realization requirements for backend layout, alignment, padding,
  in-place/destructive operation, scratch storage, canonicalization and normalization,
  so direct library use is selected only when compatible and every other path is
  preplanned rather than allocated dynamically during execution;
- the backend ownership boundary: core transports `FFTBlock`, while an explicitly
  selected transform-node IV package alone includes and links its FFT implementation;
- realization-time selection of one concrete type for multi-type ports before storage
  planning/lowering;
- graph-resolved FFT dimensions and storage-size information;
- the planned type-safe continuous/event port-config representation, with authored
  `input<Types...>()` / `output<Types...>()` declarations in heterogeneous tuples,
  scoped typed access/production tokens, and scoped output-retention values;
- value-type-aware module/subgraph boundary input declarations, without imposing
  Sample-only default/min/max semantics on `FractionalGlobalIndex` or `FFTBlock`;
- extension-provided defaults and per-Sequential-input overrides for
  `neutral_value` / `combine_values` where their reduction algebra affects
  realization and delivery legality.

Coverage ordering is a solved graph property, not only a static producer flag. A node
may make the ordering guarantee of one output depend on the ordering guarantee of an
input:

```cpp
void MergeLikeNode::constrain_ports(
    ConstrainPortsContext<MergeLikeNode>& ctx) const
{
    ctx.output<"out">().ordering() = ctx.input<"in">().ordering();
}
```

Connections then propagate the required/guaranteed ordering relationship through the
graph. A downstream sorted-Coverage requirement can therefore become a transitive
constraint over the nodes feeding it. The solver may satisfy that requirement through
naturally sorted producers and k-way descriptor merging, or require an explicit
ordering realization where an upstream contribution is not guaranteed sorted. Exact
constraint-proxy spelling is owned by this front; the semantic requirement is not.

The output contract of this front is an immutable **resolved port realization**. Other
fronts should consume that object instead of each independently resolving size, pace,
history, latency, or ordering.

**Can start independently:** yes. The parser, metadata, value model, stable reference
representation, and scope-local resolver can land without Front 10 or Front 12. The
canonical node-ID spelling must agree with Front 10. If a typed reference needs a live
handle across `BuilderSession` objects, that materialization step depends on Front 12.

**Important consumers:** fronts 2, 3, 4, 6, 7, and 8.

Detailed direction:
[Graph JIT Direction](./graph_jit_direction.md),
[Random-Access Port Data Direction](./random_access_port_data_direction.md), and
[Sequential Port Storage And Connection Planning](./sequential_port_storage_planning.md).

Active source migration status:
[Port Realization Migration Status](./port_realization_migration_status.md).

**Current implementation status:** the working tree now implements the Front 1
constraint solve, type-owned continuous geometry, per-port dyadic Tick projection,
physical Sequential cursor realization, bounded `block_extended()` materialization,
producer-shared detached-revision startup validity, and concrete node-facing
Tick/Sequential access for `Sample`, `FractionalGlobalIndex`, and `FFTBlock`. The latest
end-to-end runtime tests await repository-owner validation. Generalized Tick/persisted capture is
owned by Front 5, Region/Coverage realization is owned by Front 3, and live realized
introspection is owned by the ProjectGraph/runtime read-model join; those downstream
features do not keep the Front 1 execution contract open.

## Front 2: batched primitive callbacks and scheduling

**Primary ownership:** first-class scalar/batched node callback normalization and the
scheduler's ability to exploit same-implementation batches.

**Implementation status (2026-10-23):** complete and verified. The collaborator's
full suite passed all 592 tests after Front 4 supplied the background-only delivery
required by the final replay and reverse-propagation fixtures. Per-lane contiguous
scratch (friction item 2) is deferred to Front 16 as an optimization. The
implementation includes the
public lane ranges, exclusive authored scalar/batch forms, every normalized helper
and compiler anchor, exact implementation-plus-resolved-realization classification,
dependency-safe `SchedulePlan::ready_groups`, conservative realtime batch lowering,
and dynamic active-lane background batches for authored forward, reverse, and Tock
callbacks. The initial scheduler caps one emitted batch at eight lanes. It keeps a
ready group scalar when primitive slicing, persisted capture, or producer-side storage
operations would require extra control flow or longer transient live ranges. TTL
activity no longer forces scalar fallback. `emit_execution_batch()` evaluates
every lane's activity decision first. It then compacts the ticking lanes and the
dormant lanes into opposite ends of one `ReflectedNodeTickBatchLane` array. It calls
`tick_block_batch()` and `skip_block_batch()` on the two spans, and each call is
guarded by a nonzero lane count. Afterward it finalizes activity state for the lanes
that ticked. A group with no activity-enabled lane emits neither the decision nor the
skip call. It also compares callback-facing physical ranges from
`SampleTransientAllocationPlan`, `SamplePersistentAllocationPlan`, and
`EventTransientAllocationPlan`. A group stays scalar if a writable range overlaps
another lane or if a lane uses the shared contiguous-input scratch area.
Measurement-driven sizing and joint storage/layout costing remain Front 16 work, as
intended.

Focused source tests cover scalar/batch trait exclusivity, singleton adaptation,
sample-major/lane-minor pointwise order, separate reflected port bindings per lane,
dependency-preserving ready groups, aliased-storage scalar fallback, and generated
Tick, skip, forward, reverse, and Tock batch calls. The generated-root fixtures use
two instances with different configuration bytes. Both instances must observe a
two-lane batch. This enforces the rule that configuration values do not belong to the
compatibility key. A generated replay fixture also executes a batch-only Tick source
through the normalized one-lane scalar adapter.
`ActivityPartitionsReadyFrontierIntoTickAndSkipBatches` covers one ready group with
two different TTLs. The group splits into one-lane Tick and skip batches, and later
both lanes skip in one two-lane batch.

**Verification follow-up (2026-10-23):** the collaborator's first full run failed 141
of 584 tests. Every heavy package build stopped in `iv_package_finalize` with
"malformed iv_node_types operations ABI". Front 2 had added five batch anchors to
`NodeCompilerOperations`, which now has 13 function pointers. `scan_node_records()`
in `package_tools/iv_package_finalize.cpp` still required 8 operands. The check now
requires 13. A collaborator rerun remains pending.

**Second verification run (2026-10-23):** 581 of 585 tests passed. The remaining
failures expose three unresolved friction signals. These are observations, not
accepted design:

1. *Ready-frontier ordering versus transient storage.* The ready-group loop in
   `connection_plan.cpp` selects the largest same-class ready set first. In
   `reused_sample_arena_module`, the flattened order changed from
   `source_a, sink_a, source_b, sink_b` to `source_a, source_b, sink_a, sink_b`.
   Both producer buffers are then live at once and exceed the stack budget, so they
   move to `NodeStorage`. `StackBudgetUsesPackedSampleLifetimes` now sees three raw
   regions instead of one. The reordering happens before lowering decides whether
   the group actually batches. This front owns "scalar fallback when batching makes
   the surrounding schedule worse", so the reordering is a Front 2 regression.
2. *Shared contiguous-input scratch excludes most block callbacks.*
   `requires_contiguous_workspace` assigns the shared scratch area to every authored
   `tick_block()` or `tick_block_batch()` input. `try_emit_execution_batch()` keeps
   every such lane scalar. Native realtime batching therefore applies only to
   primitives without continuous inputs or to zero-history pointwise `tick()`
   primitives.
3. *Connected background fixtures depend on missing Front 4 delivery.*
   `NativeBackgroundCallbacksReceiveReadyFrontierBatch` and
   `BatchOnlyTickCallbackExecutesThroughReplayScalarAdapter` connect sample ports
   that only background evaluation reads. Sample-port planning in
   `lowering_plan.cpp` rejects every `SampleProducerGroupPlan` without realtime
   connections ("does not yet support background-only sample connections"). That is
   Front 4's "background-only sample delivery". The re-audit below says Front 4 needs
   only a closure audit, and this rejection contradicts it.

**Friction decisions (2026-10-23; collaborator rerun pending):**

1. Accepted: planning owns the batch decision. `realtime_ready_group_batches()` in
   `lowering_plan.cpp` now holds the checks that `try_emit_execution_batch()` used
   to make during LLVM emission: batch symbols, slicing, producer-side storage
   operations, captures, callback-storage overlap, and contiguous scratch.
   `build_lowering_plan()` removes every member of an ineligible multi-lane group
   from its realtime batch classes. It then plans again until every remaining
   multi-step `ExecutionReadyGroupPlan` batches. `emit_execution_batch()` emits
   those groups without re-deciding. If the grouped schedule exceeds the stack
   budget, the planner first returns to the scalar Kahn order and only then applies
   stack pressure. Batching therefore never causes a move to `NodeStorage`. Over
   budget, this rule gives up all realtime batching. Weighing batching against
   `NodeStorage` moves belongs to the Front 16 cost model. The background plan keeps
   the full batch classes, because later analyses reuse the retained background
   plan.
2. Resolved as Front 16 optimization work: batching does not add copies.
   `prepare_contiguous_inputs()` in `node/build_request.h` copies into
   `contiguous_scratch` only when the requested window wraps the source ring.
   Scalar and batched execution behave alike there. A batch only needs each lane to
   own a disjoint wrap-fallback region, because every lane facade is live until the
   batch callback returns. That costs reserved stack bytes, not work. Part of the
   cost comes from the representation: scratch is reserved for every block-access
   input, even one whose window provably cannot wrap. The remainder is the real
   trade-off of stack bytes against batching, which the Front 16 cost model must
   account for. The current behaviour preserves every lane's data for the lifetime
   it needs, and no code depends on how the scratch is partitioned. Choosing
   per-lane scratch is therefore an optimization only, and is deferred to Front 16
   until measurements justify it.
3. Accepted: `NativeBackgroundCallbacksReceiveReadyFrontierBatch` now uses two
   input-less `NativeBatchTockProbe` instances and covers forward propagation and
   Tock evaluation. Reverse propagation needs a Random Access input. A disconnected
   one has no background storage, so `validate_background_runtime_plan()` rejects
   its empty runtime binding; that is Front 4's disconnected/default binding work.
   `NativeReversePropagationReceivesReadyFrontierBatch` therefore keeps Codex's
   original connected module for the reverse batch.
   `BatchOnlyTickCallbackExecutesThroughReplayScalarAdapter` cannot avoid a
   background-only Tick-to-coverage connection and is kept unchanged. At that
   verification point, both were expected to fail until Front 4 supplied the
   missing bindings.

**Third verification run (2026-10-23):** apart from the expected Front 4 failures,
`TransitionRootPreservesRewiredHistoryAndMirrorsNewProducerSamples` failed. The
transition builder in `lowering.cpp` copies the steady successor's `LoweringPlan`
and then attaches transition storage operations to individual primitive steps,
after planning has already decided which ready groups batch.
`emit_execution_batch()` skipped those per-step operations. Before the planner
owned the decision, the emitter's own re-check had kept such groups scalar. The
transition builder now calls `split_unbatched_ready_groups()`. That function
re-applies `realtime_ready_group_batches()` and splits each group that no longer
batches into singleton groups in the same order, so execution positions stay
unchanged.

**Fourth verification run (2026-10-23):** 584 of 586 tests passed. Only
`NativeReversePropagationReceivesReadyFrontierBatch` and
`BatchOnlyTickCallbackExecutesThroughReplayScalarAdapter` failed. Both stop at
"GraphJit realtime lowering does not yet support background-only sample
connections", which is the expected Front 4 boundary. They should pass once Front 4
delivers background-only samples.

**Completion verification (2026-10-23):** the working-tree Front 4 changes removed
the background-only sample guard. The collaborator's complete 592-test suite passed.
This verifies both previously blocked fixtures and closes Front 2. The earlier
verification records above remain as the defect history that led to the final
scheduler and lowering shape.

This front owns:

- authored `tick()`, `tick_block()`, and `tick_block_batch()` normalization;
- authored `skip_block()` and `skip_block_batch()` normalization;
- authored `tock_coverage()` and `tock_coverage_batch()` normalization;
- forward/reverse propagation scalar and batch normalization;
- iterable batch contexts with `size()`, `operator[]`, `begin()`, and `end()`;
- singleton-batch adaptation when a node only defines a batch callback;
- sample-major/lane-minor generated batching for `tick()`;
- ordinary lane-loop generated batching for scalar block callbacks;
- compiler/reflection anchors for every normalized scalar and batch operation;
- batch-compatibility keys;
- dependency-aware grouping of ready nodes from the same batch class;
- symbolic-node pre-grouping as an acceleration hint rather than a semantic boundary;
- scalar fallback when batching makes the surrounding schedule worse;
- batched background propagation and Tock ready-frontier execution.

The node-trait API is the only place that branches on which authored callback exists.
GraphJit sees `do_*` and `do_*_batch` operations unconditionally.

`same_callback_batch_class()` compares the concrete implementation and every
callback-facing entry in `ResolvedPortRealization`. It excludes configured values,
`State`, `TockState`, coverage values, and storage addresses.

**Can start independently:** yes.

Detailed direction:
[Batched Node Callback Direction](./batched_node_callbacks_direction.md).

## Front 3: Region/Coverage random-access representation

**Primary ownership:** the authored and runtime random-access data model after the
canonical retained-data checkpoint.

This front owns:

- first-class contiguous `Region` values;
- `Coverage` as a collection of possibly overlapping Regions;
- preservation of multiplicity/overlap rather than forced disjoint normalization;
- unordered and sorted Coverage representations;
- canonical sorted order and k-way descriptor merging;
- Region/Coverage Tock inputs and outputs;
- Region/Coverage Random Access inputs;
- bounded Coverage-to-Sequential reduction;
- ephemeral materialization ownership;
- persisted Region/Coverage publication and versioning; and
- integration of canonical persisted sample regions with the authored/runtime
  Region/Coverage model.

This front consumes solved ordering requirements from front 1. It owns **how** sorted
Coverage is represented or materialized, not **whether** a particular graph edge
requires sortedness.

**Can start mostly independently:** yes. Canonical persisted storage already exposes
explicit sample regions/event chunks; use that final store boundary directly and do
not introduce an adapter to the deleted page representation.

Detailed direction:
[Random-Access Port Data Direction](./random_access_port_data_direction.md) and
[Coverage And Background Evaluation](./coverage_and_background_evaluation.md).

### Front 3 entry friction: logical Region replacement (2026-10-24)

The planned data-bearing `Coverage` preserves overlapping Regions, duplicate Regions,
and Region decomposition. At Front 3 entry, the runtime could not preserve those
facts. It reduced
`RegionInputConfig` and `CoverageInputConfig` to
`BackgroundPortPlan::random_access_input`. It also reduced `RegionOutputConfig` and
`CoverageOutputConfig` to `BackgroundPortPlan::authored_tock_output`.

`TockSampleOutputPort` then wrote one `Sample` for each global index and channel into
storage selected by one positional `IndexCoverage`. `TickMaterializedSampleInput`
explicitly stored disjoint records. `PersistedDataStore::Candidate::overwrite()`
removed every sample record that intersected the new range before it inserted one
replacement `PersistedSampleRegion`. `BackgroundStorageRealization::stage_persisted_data()`
also rejected overlapping storage slots for one persisted output. These paths
flattened all Region decomposition and multiplicity.

Changing the range tree to permit overlaps is not sufficient. A partial recomputation
can replace the middle of one logical Region. Splitting that Region into physical
prefix, replacement, and suffix records changes the Region sequence observed by a
Coverage callback. The result can then depend on transaction request boundaries even
when the values do not change. Conversely, preserving one logical Region requires a
rule that identifies which old Region each new Region replaces, or requires the
runtime to recompute and publish a complete logical Region set.

Front 3 had to settle one of these contracts before source implementation continued:

1. Region decomposition is semantic. Add logical Region identity and publish a batch
   replacement operation that preserves overlaps and duplicates independently of the
   store's physical range-tree entries.
2. Region decomposition is semantic, but any intersecting change recomputes and
   replaces a complete logical Region set. This needs a rule that widens positional
   demand and invalidation to those complete Regions.
3. Lossless splitting of one Region into adjacent Regions is semantically equivalent.
   This weakens the current statement that a consumer receives and can process each
   Region independently. It is a normative design change, not an implementation fact.

The selected direction combines the first two contracts without adding authored
stable Region IDs. Keep `IndexCoverage` as the positional set used by propagation.
Store each logical Region as one immutable object, and make physical index entries
refer to that object. Before reverse planning, expand a replacement domain to contain
every old logical Region that it intersects. The callback then publishes the complete
replacement Region batch for that domain. Every new Region must fit inside the domain,
or the node underreported its changed coverage. The node-facing callback ABI must
publish Region descriptors and contiguous backing as a batch instead of writing one
sample at a time.

### Front 3 Region-output allocation decision (2026-10-25)

A `CoverageOutputConfig` continuous output exposes a pre-allocated list of writable
Region outputs to its `tock_coverage()` callback. Forward propagation determines the
complete ordered list of logical `GlobalIndexRange` values, including overlaps and
duplicates. The positional union remains available as `IndexCoverage` for change and
demand propagation, but it is derived information and cannot replace the Region list.

The existing transaction order supplies the allocation boundary. First,
`BackgroundPropagationWorkspace::prepare()` completes forward propagation and reverse
propagation. Next, `BackgroundEvaluationTransaction` selects the required storage and
constructs `BackgroundStorageRealization`. Generated background evaluation runs only
after that construction. `BackgroundStorageRealization` can therefore allocate the
selected Region descriptors and their contiguous backing before `tock_coverage()` is
called. The callback fills those fixed buffers; it does not append Regions, resize a
Region, or allocate output backing.

Every selected Region receives an independent writable storage range. Logical overlap
between two Regions never aliases their values. An implementation can suballocate
several Regions into disjoint byte ranges of one owner allocation, but it cannot reuse
the same bytes for their overlapping logical positions.

For a `RegionOutputConfig` continuous output, the same representation has exactly one
Region. For a `CoverageOutputConfig` continuous output, the list can contain zero or
more Regions. The propagation result must retain the list shape because the former
`OutputCoverageChange::publish_coverage()` path retained only `IndexCoverage`, which
normalized away overlap, duplicates, ordering, and Region count.

This contract also means that output Region boundaries cannot first be discovered by
examining sample values during `tock_coverage()`. A node whose Region list depends on
data values must determine and retain that list before forward propagation, or use a
different authored representation. An allocator callback inside `tock_coverage()` and
node-owned output buffers are rejected: both move output ownership and allocation into
the evaluation callback even though the propagation phase already exists to describe
the output shape.

### Front 3 source status (2026-10-26)

The collaborator compiled the continuous completion candidate and the subsequent
event/API revision and reported that all 641 tests passed. The next audit correction
adds effective read latency to stable input-connection migration, rejects
Tick/persisted recordings as Region sources, makes event ordering explicitly
per-Region, and extends the generated callback test through continuous and event
Region outputs. These corrections and their adversarial tests await the next
collaborator run.

`ContinuousRegionStorageView` is the non-owning callback ABI. Node code receives it
through `ContinuousRegion<Value>`, `WritableContinuousRegion<Value>`,
`ContinuousCoverage<Value>`, and `WritableContinuousCoverage<Value>`. The resolved
`ContinuousValueStorageGeometry` supports `Sample`, `FractionalGlobalIndex`, and
`FFTBlock`; the Region contract is not limited to scalar samples.

`OutputCoverageChange::publish_regions()` now publishes the complete logical Region
list. `BackgroundCoverageState` and `PreparedCoveragePropagation` preserve that list.
They derive `IndexCoverage` for positional change and demand algebra. Sorted Coverage
uses the canonical begin-ascending, equal-begin extent-descending order. Fan-in merges
sorted Region runs with a k-way merge. Stable sorting preserves producer order for
exact duplicate Regions. Channel assembly forms one intersection for each Region
tuple needed to construct one value. Separate
`SampleProjectionPlan` contributions retain separate Region lists, so fan-in does not
turn disjoint contributions into an empty intersection or merge overlapping
contributions into one Region.

The typed `PropagateForwardCoverageContext` facade now exposes one public operation:
`publish(GlobalIndexRange)` for a Region output and
`publish(span<GlobalIndexRange const>)` for a Coverage output. The static output
configuration selects the valid overload. The rule is identical for continuous and
event outputs. The superseded event-only positional-publication design is retained in
[historical documentation](./historical/front_3_event_coverage_before_anonymous_region_lists_2026-10-26.md).

Event Region/Coverage ports now preserve the same anonymous ordered Region list as
continuous ports. `EventRegion` and `WritableEventRegion` expose one independent event
sequence. `EventCoverage` and `WritableEventCoverage` expose an iterable list of those
Regions. Overlapping and duplicate ranges do not share event storage. Event fan-in
clips each source Region to the common available positional coverage, then retains one
Region contribution per source. Sequential consumers receive a premerged immutable
timeline; the audio thread does not allocate or sort while reading it.

A Tick/persisted recording does not preserve authored Region membership. Its
positional overwrites produce canonical Regions from `IndexCoverage`; overlapping and
touching recorded ranges merge. It therefore satisfies Coverage inputs but not Region
inputs. Replayed Tick/ephemeral execution remains Region-shaped for each replay
invocation.

The recording storage conflict is resolved. `PersistedDataStore::Candidate::overwrite()`
does not retain one `PersistedSampleRegion` allocation per captured block. For example,
captures `[0, 4)` and `[4, 8)` update sparse recording pages, and their canonical
`IndexCoverage` publishes one `ContinuousRegionStorageView` for `[0, 8)`.

The preliminary correction is a sparse page-backed recording representation owned by
`PersistedDataStore`. It replaces the earlier segmented-public-Region proposal, which
is retained in
[historical documentation](./historical/front_3_segmented_recording_region_proposal_before_sparse_pages_2026-11-01.md).
This is now the implemented recording representation. The 2026-11-16
normative destination reuses/generalizes its page-backed, immutable-version
mechanism as one background-managed buffered-storage facility for **both**
Tick/Sequential/buffered recording and Tock/buffered output. That facility
chooses sparse symbolic mapping only within configurable per-view and aggregate
reservation budgets; large logical Regions can use bounded windows where the
consumer permits them. These source-state paragraphs describe the recording
implementation that can seed the shared design, not a mandate for two storage
engines. See [Output Capabilities, Buffer Access, And Background Demand](./output_capabilities_and_background_demand.md), §8.

`IndexCoverage` remains the only semantic record of positions that contain valid
recorded values. A separate sparse physical page directory maps page-aligned timeline
positions to backing pages. The page directory must not define coverage because one
page can contain both covered and uncovered positions. The implementation must split
ranges at the signed-order seam and must reserve bounded virtual-address windows; it
cannot map the complete cyclic `GlobalIndex` domain.

Authored Tock Region/Coverage publication and Tick recording require different
`SampleOutputState` representations. `replace_sample_regions()` retains independent
authored Regions, including overlaps and exact duplicates. A recording-specific
candidate operation writes a realtime-produced Tick payload directly into affected
recording pages and updates `IndexCoverage`. It does not create one
`PersistedSampleRegion` per captured block. The realtime Tick callback still copies its
output into the preallocated `ProducedBlockChain`; the background transaction commits
that owned payload into the recording pages.

On Linux, an anonymous RAM-backed file created with `memfd_create()` supplies the
physical pages. `ftruncate()` grows its physical-page file and `mmap()` places
backing-page runs into a
reserved contiguous virtual interval. One `ContinuousRegionStorageView` then describes
each canonical `IndexCoverage` range. Large uncovered gaps remain separate Coverage
Regions and consume no sample pages. If later writes fill a gap completely, the
canonical ranges merge and a new contiguous virtual view can map the retained pages
without copying the complete recording.

Published `PersistedDataStore::Snapshot` views remain stable. A candidate that
overwrites a page already visible through an older snapshot allocates a new page,
copies only that page, and updates its path-copied page directory. Untouched pages stay
shared. Each snapshot owns its symbolic mappings until existing reader pins release it.
The copied sample bytes are therefore bounded by the new payload and affected boundary
pages rather than by the complete recording. A second path-copied
`RecordingPageRunNode` index records logically and physically consecutive pages.
Virtual-view assembly visits those physical runs instead of looking up every page in a
long canonical Region. An ordinary append therefore extends one run, while an
overwrite splits only the run that contains each changed page. Reclaiming or compacting
obsolete backing pages remains Front 16 work. The current
`RecordingPageAllocator::allocate()` advances `next_file_offset_` without
reusing offsets: repeated overwrites can continue growing `memfd` backing
even when old snapshots retire. The shared Tick/Tock buffered-storage
migration must add pin-safe page reclamation/reuse and independent limits
for virtual bytes, process-wide VMA fragmentation, physical backing, and
realtime-resident prepared windows, as specified in the normative
[shared storage contract](./output_capabilities_and_background_demand.md),
§8.3–§8.5. Map consecutive physical runs together rather than per page;
measure snapshot multiplicity and fragmented mapping assembly before
choosing implementation defaults. Copying or walking the complete recording
on every captured block remains disallowed. The superseded page-walk classification is
retained in
[historical documentation](./historical/front_3_page_walk_before_physical_run_index_2026-11-01.md).

Persisted Tick continuous outputs use interleaved storage only. Reflection forces an
authored Tick/persisted output to interleaved while preserving its `ChannelTypeId`.
GraphJit rejects a manually assembled or archived configured graph that still marks
such an output planar. Ordinary connection conversion supplies planar storage to a
downstream input that requests it. Authored Tock Region/Coverage outputs can still use
planar storage. The superseded open layout question is retained in
[historical documentation](./historical/front_3_sparse_recording_before_interleaved_only_decision_2026-11-01.md).

Persisted Tick event outputs use the same Coverage rule but do not need continuous
virtual storage. Their canonical Regions can retain chunked event records because
`EventRegion::for_each()` already visits events through the port operation. Persisted
Tick sample and event outputs remain invalid Region-input sources.

The suspected replayable-Tick-to-Region scheduling conflict was an invalid authoring
example, not remaining scheduler work. The example declared a Coverage output while
its `tock_coverage()` implementation required exactly one output Region. Such an
output must use `OutputProduction::region`.

`BackgroundPropagationWorkspace::require_output()` widens any partial demand on a
non-Tick output to each complete intersected authored Region before reverse
propagation. A Region-to-Region pass-through therefore requires one complete input
Region from its replayable Tick source. A node with a real Coverage output can still
use a Region input when reverse propagation maps all selected output Regions to one
contiguous `GlobalIndexRange`. If it requires several disjoint input Regions, the
input must use `InputAccess::coverage`.

`BackgroundEvaluationCallFrame::seal()` remains the defensive validation that a
Region input reaches evaluation with exactly one Region. Front 3 does not need a
per-Region Tock invocation exception or a transaction split. The false analysis is
retained in
[historical documentation](./historical/front_3_replayable_tick_region_multi_invocation_false_start_2026-11-01.md).

`BackgroundStorageRealization` allocates one independent contiguous buffer for each
selected logical Region before `tock_coverage()` runs. All produced
`PortStoragePlan` roles for one `BackgroundPortIndex` output share the same
`TransactionSampleStorage` or `TransactionEventStorage` owner. This gives the node
callback one writable Region list even when planning retains both `background` and
`persisted_data` roles. It also prevents a callback from writing duplicate logical
Regions merely because the output has several physical consumers.

An externally bound `BackgroundSampleReadView` or `BackgroundSampleWriteView` must
match the planned `ContinuousValueStorageGeometry` and the complete `ChannelLayout`.
Every selected position must also have a matching `ContinuousRegionStorageView`.
`BackgroundStorageRealization::seal()` rejects a view whose summary metadata or Region
descriptors disagree with the plan.

`build_background_storage_plan()` keeps a direct sample route for a Random Access
input only when the source already supplies the input port's complete channel layout.
If `SampleConnectionPlan::requires_conversion` is true, the plan creates a
`SampleMaterializationPlan` whose output uses the target layout. This includes channel
tiling, channel permutation, and channel conversion. It prevents a Coverage callback
from receiving complete per-channel coverage facts with no complete target-layout
Region view.

`populate_background_topology()` also rejects a `RegionInputConfig` when its normalized
continuous connection contains more than one `SampleProjectionPlan`. Each projection
is one logical contribution, so such a connection can supply Coverage but cannot
supply the input's required single Region.

`PersistedDataStore::Candidate::replace_sample_regions()` and
`replace_event_regions()` replace complete logical Region batches produced by
authored Region/Coverage callbacks.
`PersistedSampleRegion` owns registered continuous-value bytes, while
`PersistedDataStore::Snapshot::sample_region_views()` exposes matching
`ContinuousRegionStorageView` records. `PersistedEventChunk` owns one event Region.
Overlapping Regions, exact duplicate Regions, and producer order remain visible after
publication for both port kinds. A replacement domain cannot clip an old logical
Region.

`TickMaterializedSampleInput` retains the logical Region list and resolved geometry.
`TickMaterializedEventInput` retains the event Region list and a background-built
merged timeline for Sequential playback. Tick Random Access views bind the Regions
directly. Coverage-to-Sequential
materialization and `TickInvocationWorkspace::SequentialSampleSlot` use the target
input's generated neutral initializer and combiner. This applies to resolved
`FFTBlock` values as well as `Sample` values.

Reverse propagation closes a required authored Region/Coverage output over complete
logical Regions before it calls the node's reverse callback. This rule applies to
event outputs as well as continuous outputs. A narrow request that intersects one
event Region therefore cannot ask the node to compute part of that Region while
storage selection prepares the complete Region list. Replayed Tick outputs are not
included: their `IndexCoverage` is positional and their invocation schedule remains
bounded by the requested positions.

Tick-materialization carry-forward uses an explicit current materialized-record order.
For the current Sequential Tick-input path, the transaction builds that order from
the newly produced positional request windows and the wholly retained previous
windows, then applies signed-canonical ordering. `carry_forward()` no longer infers a
replacement position from the previous snapshot alone. Its lower-level merge also
preserves an explicitly supplied nonadjacent order such as `[A, C, B]`. The same rule
applies to `TickMaterializedSampleRegion` and `TickMaterializedEventChunk`.

Coverage-state migration now requires matching `OutputProductionKind` for both event
and continuous outputs. A stable event port that changes from Coverage production to
Region production does not inherit a predecessor Region list that violates its new
shape contract. External `BackgroundEventReadView` and `BackgroundEventWriteView`
bindings must also supply Region descriptors and the matching Region callback when
their coverage is nonempty.

Compiler-generated contextual replay remains positional. Its output ports have
`OutputProductionKind::tick`, so `replay_forward_coverage()` calls the internal
`OutputCoverageChange::publish_coverage()` operation. Only authored Region and
Coverage propagation uses the Region-list operation exposed through the typed
`publish(...)` facade. Persisted replay results use
`PersistedDataStore::Candidate::overwrite()` for each selected positional record;
they do not use `replace_sample_regions()` or `replace_event_regions()`, which enforce
the authored logical Region-list replacement contract.

Generation reconciliation uses the same `BackgroundConnectionPlan` route and
`SampleProjectionPlan` logic as ordinary propagation. An
`InputCoverageChangeRequest` created by `BackgroundCoverageState::Migration::commit()`
therefore carries both the current positional coverage and the current logical Region
list. Rewiring a stable continuous or event input does not reduce its Region shape to
`IndexCoverage` during migration.

Reuse of `TickMaterializedSampleInput` and `TickMaterializedEventInput` also follows
whole-Region ownership.
`BackgroundEvaluationTransaction::restrict_input_demand()` retains a previous
`TickMaterializedSampleRegion` only when changed coverage does not intersect it. Any
current demand that intersects such an unchanged Region retains the complete Region.
If changed coverage intersects it, storage planning recomputes the Region instead of
clipping and carrying a positional remainder.

The added adversarial tests cover empty Coverage output and empty Coverage view
iteration, invalid Region cardinality,
rejection of positional publication for a continuous Tock output, Region-input source
validation, overlap and exact-duplicate preservation, independent overlapping
storage, signed-order sorted fan-in, complete logical replacement, producer-home
storage sharing,
target-layout materialization for a stereo tile, preservation of a direct route for
an exact stereo source, separate normalized projection contributions, partial-channel
materialization completeness, static continuous/event publication separation,
rejection of multiple projection contributions at a Region input, stable ordering of
exact duplicate Regions, rejection of external continuous views whose full layout or
Region descriptors disagree with the plan, stable-input migration with a logical
Region list, whole-Region Tick materialization carry-forward, resolved `FFTBlock` Region callbacks,
persisted `FFTBlock` Regions, Tick Random Access materialization, and overlapping
`FFTBlock` reduction into a Sequential Tick input, event Coverage propagation through
the generated callback ABI, independent overlapping event Regions, persisted event
Region replacement, and deterministic Coverage-to-Sequential event merging with
equal-time duplicates preserved. The generated callback test also applies a narrow
demand to the first of two overlapping Regions and verifies that the producer still
receives both complete output Regions required by the positional replacement domain.
Light storage and Tick-materialization tests also cross the signed-order seam and
verify forward order relative to the event Region's own `begin`. Additional tests
keep a narrow Tick replay request bounded inside a much larger available coverage,
partially overwrite persisted Tick sample and event records without erasing their
unselected prefix or suffix, preserve an explicitly supplied
`[recomputed A, retained C, recomputed B]` carry-forward order, reject event coverage
migration across production kinds, and reject nonempty external event views without
a matching Region list and Region reader. Event fan-in coverage also verifies that
each source Region is clipped to the common complete range without merging exact
duplicate contributions, and that Random Access event materialization maps those
duplicate clipped ranges back to the correct source Regions.

The audit tests additionally verify that effective sample read-latency changes create
an exact stable-input reconciliation root, Tick/persisted recording coverage derives
maximal contiguous Regions from `IndexCoverage`, Tick/persisted sample and event
outputs are rejected as Region-input sources, event writes are ordered independently
inside each Region, and compiled sample/event Region-output leaves pass one Region
through an `IV_MODULE` to authored Region-input leaves.

The event Regions are intentionally anonymous. Their list positions are meaningful
within the current publication and callback but are not stable identities. Optional
explicit identifiers, dynamic identifier creation, UI enumeration, and selection by
identifier remain future work rather than Front 3 completion requirements.

A separate limitation remains outside Front 3. Background contextual replay of a Sequential
continuous input still accepts only `Sample` at project rate. The validation is in
`connection_plan.cpp` and belongs to Front 7 replay generalization. It does not limit
authored Tock Region/Coverage production, persistence, Tick Random Access, or ordinary
background-to-Sequential delivery.

## Front 4: complete background-to-Tick delivery

**Primary ownership:** execute every already-planned ordinary background delivery at
Tick time.

This front owns:

- sequential persisted/materialized snapshot playback into Tick inputs;
- neutral values for genuinely absent Sequential data;
- background-only sample delivery;
- mixed Tick/background sample fanout;
- background-only event delivery;
- mixed Tick/background event delivery;
- disconnected/default behavior for those dynamic bindings;
- removal of the current capability guards that reject those cases.

This front does not own capture, project persistence, or general graph-revision state
migration. It must expose the background playback window that Front 6 needs when a
Sequential input changes delivery kind.

**Implementation status (2026-10-23):** background planning, storage,
transactions, materialized playback, neutral fill, and generated-root
`TickInvocationCall` binding exist. Realtime planning accepts background-only
Sequential sample and event inputs, which `PrimitiveSampleInputBindingPlan` and
`PrimitiveEventInputBindingPlan` mark as `invocation_supplied`. Mixed Tick/background
composition is implemented for samples (`combines_invocation_supplied` and the node's
`combine_sequential_input_values`). It is also implemented for events
(`iv_graph_jit_merge_mixed_event_sequences`, with semantic source indices carried
through background materialization). Disconnected Sequential event inputs share
compiler-emitted immutable empty sequences.
`GraphExecutor::set_tick_materialization_demand()` accepts an exact `IndexCoverage`
of future Tick positions; its caller chooses the extent.

**Source closure pass implemented and verified (2026-10-23):**

- *Done in source:* Random Access inputs on Tick primitives are view-only.
  `StaticRandomAccessSampleInputTickAccess` and
  `StaticRandomAccessEventInputTickAccess` expose only the callback-pinned view,
  as published-snapshot-only Tick-time Random Access requires. The binding plans mark
  such inputs `random_access`; their declared reflected Sequential entries are never
  read. A primitive with a Random Access input does not enter TTL dormancy.
  A disconnected Random Access input has empty coverage. Its binding has no storage,
  which `is_disconnected_random_access_input()` admits, and
  `binding_selection()` selects nothing for it. Mixed event delivery is now decided
  per target, so a connection that also feeds a Random Access target no longer
  makes its realtime Sequential targets mixed.
- *Done in source:* `TickMaterializationSnapshot` inputs are ordered immutable
  `TickMaterializedSampleRegion` records and `TickMaterializedEventChunk` records
  over shared storage, not one flat vector per port. Playback copies whole region
  spans without allocating, and `at()` binary-searches. A transaction restricts each
  Tick Sequential playback demand through
  `BackgroundCoverageDemandExpansion::restrict_input`. It removes the coverage that
  the same generation's published snapshot still represents: that coverage minus
  the forward-changed coverage of the routed source outputs, shifted by read latency.
  `TickMaterializationSnapshot::carry_forward()` then shares those retained records
  in the new snapshot. A transaction triggered by recorded data therefore
  recomputes only invalidated playback coverage.
- *Superseded:* the playback-slot cross-kind transition source and the mixed-input
  limitation recorded at closure are retained in [Background-fed input playback
  history](./historical/background_fed_input_playback_history_2026-10-23.md). The
  reopened item below replaces them.
- *Verification result:* the collaborator's complete 592-test suite passed. The two
  final failures were stale fixtures: the mixed Tick/Tock event-fan-in test still
  expected both sources to be materialized, and a manually constructed
  `EventMaterializationPlan` omitted its required `semantic_source_indices`. Their
  corrected expectations passed with the complete suite. Front 4 is complete for its
  background-to-Tick delivery scope.

**Status:** complete and verified. The separate mixed-input transition follow-up is
owned by Front 6, not by this delivery front.

**Post-closure review (2026-10-23; correction compiled, full suite passing):**
- *Defect found and corrected in source:* the steady mixed event merge passed the
  callback `sample_index` as the ordering origin to
  `iv_graph_jit_merge_mixed_event_sequences`, which compared
  `origin.forward_distance_to(time)`. Every history event of either source therefore
  sorted after every current-block event of the other, so a mixed input with
  history saw an out-of-order `EventInputPort` sequence. The realtime operand
  (a producer-group canonical sequence or a derived materialization) and the
  `TickInvocationCall` slot retain different horizons, and the derived
  materialization's horizon can still grow after `configure_mixed_input` runs. The
  helper now orders by `GlobalIndex::signed_distance_to` from the callback position,
  which is exact for bounded Sequential horizons and needs no planned origin.
- *Verification gap:* the 592-test run did not exercise generated execution of a
  Tick primitive whose Sequential input is supplied through `TickInvocationCall`
  slots. "Verified" above covers the planned shapes and runtime helpers only. The
  original wording is retained in [Background-fed input playback
  history](./historical/background_fed_input_playback_history_2026-10-23.md).
- *Documentation retention:* the status text replaced at closure is retained in
  [Front 4 status before closure](./historical/front_4_status_before_closure_2026-10-23.md).

**Reopened, implemented and verified: node-owned history for background-fed inputs
(2026-10-23; the collaborator's full suite, including the end-to-end fixtures below,
passed without warnings).** A Tick primitive's Sequential input fed
through a `TickInvocationCall` slot now keeps the history it consumed, in Tick
invocation order, with neutral history before its first invocation, as [GraphJit
direction](./graph_jit_direction.md) requires for every Sequential input. The
superseded representation and why it was wrong are retained in [Background-fed input
playback history](./historical/background_fed_input_playback_history_2026-10-23.md).

- *Timeline:* a slot-fed input with nonzero history, and every mixed input, binds
  `PrimitiveSampleInputBindingPlan::channels` or `PrimitiveEventInputBindingPlan::storage`
  to its own retained timeline in `NodeStorage`. The callback reads that timeline
  like any other retained input.
  - *Samples:* `SampleInputTimelineRequest` is planned by the same retained-window
    path as a disconnected Tick output, as a ring or compact carry chosen by the cost
    model. Its persistent frames are initialized to the input's neutral value, and it
    is addressed by the generation pace cursor.
  - *Events:* a persistent ring with the ordinary seek rebase and history pruning. A
    primitive sliced in a cyclic region prunes once before the region.
- *Per-callback write:* before the callback, the root writes only the current block
  into the timeline (`stage_tick_sequential_sample_timelines`,
  `stage_tick_sequential_event_timelines`).
  - *Pure input:* the slot window.
  - *Mixed sample input:* the node's `combine_sequential_input_values` applied to
    the realtime operand (`realtime_operand_channels`) and the slot window, one
    block at a time.
  - *Mixed event input:* the current window of the existing deterministic merge of
    `realtime_operand_storage` with the slot window. The merge orders by signed
    displacement from the callback position, as recorded above.
- *Zero history:* a slot-fed input without history still binds its slot directly.
  The generated root stores the slice offset as its ordinal, so an SCC slice reads
  its own part of the window.
- *Workspace:* `TickInvocationWorkspace` slots hold only the root window
  `[P, P + block)` at frames `[0, block)`, with ordinal zero. Tick materialization
  demand (`set_tick_materialization_demand`) now covers playback positions only.
- *Consequence for Front 6:* these inputs are ordinary `direct` retained state, so
  graph revisions in both delivery directions use the existing ring/compact-carry
  transfers and transition suffixes. The playback-slot transfer source and the
  Tick-to-Tock staging transition root were removed with the superseded
  representation.
- *End-to-end fixtures (verified):* compiled GraphJit roots driven
  through a real `TickInvocationWorkspace` and `TickInvocationFrame`, with each
  callback's playback published as a `TickMaterializationSnapshot`.
  - Pure sample and pure event inputs keep neutral pre-start history. They keep
    consumed values when earlier positions are republished, and keep
    invocation-order history across a seek; event history moves with the
    transport.
  - A slot-fed input without history reads its window at a position that is not
    a multiple of the slot capacity.
  - A mixed stereo sample input and a mixed event input keep their combined
    history.
  - One graph revision exchanges the sources of two consumers, so one moves from
    realtime to background delivery and the other from background to realtime,
    for samples and for events. Each keeps the history it consumed before
    cutover.
- *Status:* complete and verified. Front 4 is closed again.

Detailed direction:
[Coverage And Background Evaluation](./coverage_and_background_evaluation.md).

## Front 5: realtime-produced queues and explicit recording

**Primary ownership:** realtime-safe production of persisted/background-visible data
from realtime execution and its ownership transfer to background work.

This front owns:

- producer-specific `ProducerReserve` / background `PendingQueue` transports backed
  by power-of-two blocks;
- `AsyncCapacityManager` provisioning/reclamation with producer `C/L/H` reserve policy
  and manager-owned allocation granularity;
- one released-block return stream from background to capacity management where
  practical;
- direct sample/event production into provisioned blocks where layout permits;
- cheap complete-chain publication at realtime pass boundaries;
- Tick-persisted output handoff;
- explicit recorder handoff with fixed untouched/write/`write_void()` semantics;
- independent finite-prefix pinning by `BackgroundExecutor`;
- latest-compatible immutable persisted-state mailbox publication back to realtime;
- publication into the canonical random-access persistence representation; and
- release/reclamation of completed prefixes after successful domain commit.

There is intentionally no atomic snapshot across different producer queues. If a
future semantic requirement needs one, stop and design that requirement explicitly.

Integrate with the Region/Coverage target of front 3 rather than reintroducing an
adapter to the deleted fixed-width page representation.

**Dependencies:** front 4 for the complete consumer side; front 3 is strongly preferred
before the durable publication layer is finalized.

**Current implementation status (2026-11-01):** implementation is complete and
verified. The repository-owner build succeeded, and the full suite passed all 661
tests. `ProducerReserve`,
`PendingQueue`, `AsyncCapacityManager`, per-output capture disposition, finite-prefix
pinning, transaction consumption, canonical persisted publication, generation-aware
mailbox publication, and reclamation were already present. The final correctness gap
is now closed: persisted Tick continuous outputs carry the resolved
`ContinuousValueStorageGeometry` and absolute pace into each compiled capture slot.
`TickInvocationWorkspace` projects each root invocation range onto that port's value
lattice, copies arbitrary registered continuous values from the physical
invocation-order ring, and publishes value-lattice ordinal ranges. The background
transaction validates the exact `ChannelLayout` and
`ContinuousValueStorageGeometry`, then commits the payload through
`PersistedContinuousStorage`. `write_void()` uses the same projected range. Persisted
Tick continuous outputs remain interleaved at the capture boundary; ordinary planned
conversion supplies planar consumers.

This closes Front 5 correctness only. Bulk ring capture, streaming queued block chains
directly into persisted storage, and related wake/capacity reductions remain Front 16
performance work. They are not required to represent or publish a retained continuous
value correctly.

## Front 6: graph-revision state continuity

**Primary ownership:** preserving semantically valid node/port state when one compiled
graph generation is replaced by another.

This front owns:

- stable matching of concrete semantic nodes and ports across revisions;
- Sequential history continuity;
- Tick-output latency/revision-window continuity;
- rewiring and fan-in/fanout changes;
- value-size and pace changes after front 1 lands;
- temporary transition realizations when old and new storage cannot be represented by
  one steady-state layout;
- transition expiry horizons and switch to the final realization;
- compatible persisted random-access rebinding;
- one complete realtime/background `ExecutionGeneration` identity and stable route/destination identity;
- producer/destination disappearance semantics for queued recording/persisted data;
- ordered old-generation drain + prepared background migration across realtime cutover;
- generation-compatible persisted-state publication; and
- generation reconciliation and stale-generation rejection/reclamation rules.

This is correctness work, not an optimization pass.

**Accepted symbolic matching policy (2026-11-22).** Each configured bundle
keeps its symbolic memberships in acquisition order through snapshots and
imports. Across configurations, old bundles propose to compatible new
bundles in that order. A new bundle facing competing proposals holds the
one supported by its earliest shared membership. A displaced old bundle
can propose through its next membership. A matched bundle inherits one
migration identity. An unmatched bundle using a symbol whose identity
migrated elsewhere starts a fresh lifetime. The historical lexical
policy picked the lowest symbolic record ID independently in each graph,
so adding an alias could replace the active migration identity.

GraphJit reconciles against the execution predecessor selected for the
cutover. Recompiles of one configured snapshot reuse its assigned
identities. The resulting assignments feed Tick State, TockState, and
port-state migration. Port timing and state-layout compatibility remain
part of their existing migration checks. Bundles without symbolic or
authored instance identity keep their configured-snapshot lifetime.

**Dependencies:** current executor infrastructure; consumes front 1's solved
realization and front 3's final persistence representation as those land.

**Current implementation status (2026-10-18):** cold semantic inventories, stable
sample/event port-state identities, old/new interval matching, physical realization
descriptors, direct steady-storage transfer plans, and executor cutover integration are
present. The implementation classifies inherited state as already represented,
transferable to private steady storage, requiring transition-only storage, or
unavailable from the predecessor. Direct project-rate sample ring/compact-carry and
event-ring transfers execute at the cutover position. Their descriptors and storage
extents are now validated and owned by a prepared cutover program before publication;
the realtime transfer routine neither allocates nor has a recoverable error path.
Unsupported transition-only or unavailable inherited state is rejected during cold
staging rather than being silently omitted at cutover. Materialized/composed sample
state, converted/indexed event state, non-project-rate continuous state, transition
suffix lowering, and the transition expiry path remain incomplete. Activation as a
whole can still fail through ordinary `NodeStorage` lifecycle callbacks, so the final
cutover boundary is not yet completely non-failing.

**Active implementation friction (unresolved; 2026-10-18):** preserving bounded
inherited port state is necessary, but the source does not yet demonstrate that this
requires a separately compiled transition realization plus a separately compiled
steady realization. That two-realization scheme is one mechanism for retaining
steady-state aliasing and eliminating transition costs after inherited state expires;
it is not itself the semantic continuity requirement. The implementation should compare
three forms before expanding `CompiledGraph`/`ExecutionGeneration` ownership:

1. the currently documented transition/steady realization pair;
2. one successor physical realization with bounded transition-only carries or
   materializations and prepared bindings/operations that stop using them at expiry;
3. deliberately private successor port state that can directly receive inherited
   values, accepting permanent steady-state storage/copy cost.

The leading concrete form of option 2 is one successor `NodeLayout` whose ordinary
steady-state regions form a stable prefix and whose bounded transition-only regions
form a suffix in the same `NodeStorage` allocation. GraphJit can emit a transition
root and a steady root against the same offsets and authored `State`; expiry then
switches root entrypoints without another node-state migration. Transition suffix
regions must be compile-time bounded, initialized before activation, excluded from
ordinary persistent raw-region migration, and exposed as semantic sources if another
revision arrives before expiry.

This form has two explicit costs which must not be hidden. First, current nested-node
state spans previously extended from a child state to `NodeLayout::storage_size`.
`NodeLayout` now records `steady_storage_size`, transition-only raw declarations form
a checked suffix, and nested spans stop at the steady boundary. Second, one ordinary
contiguous `NodeStorage` allocation cannot release only its suffix. Expiry can remove
all access and cache traffic, but the reserved bytes remain until the execution
generation retires. Measure the maximum
tail size before deciding whether that bounded retained capacity is acceptable or
whether later off-thread reclamation/segmented ownership is justified.

**New implementation friction (unresolved; 2026-10-18):** the current compilation
request contains only the new logical graph. Reconciliation is first planned later by
`ExecutionGeneration`, after the successor `NodeLayout` has been finalized and both
realtime and background `NodeStorage` objects have been allocated. Transition suffix
shape and transition-root bindings therefore cannot be added truthfully at that late
stage. In addition, `BackgroundGeneration` currently creates storage from the same
layout, so a suffix appended without an allocation-extent distinction would be paid
twice even though the background root never addresses it. Before suffix lowering, pass
the active predecessor's semantic inventories into compilation (without giving the
compiler mutable executor ownership) and let background storage allocate only the
steady prefix. This moves transition planning ahead of final layout/emission while
retaining one canonical offset model.

**Partial resolution and further friction (2026-10-18):** `NodeStorage` now owns an
explicit allocation extent. Realtime generations allocate the complete canonical
layout, while background generations allocate and expose only `steady_storage_size`;
transition-only raw initializers and region views are excluded from that shorter
instance. This resolves the duplicated-background-tail part of the preceding friction.

**Ordered transition coordination decision (2026-11-01):** `ProjectGraph` owns the
ordered executable revision request. `GraphExecutor` accepts only a successor whose
named predecessor is its accepted chain tail. Once it accepts A to B, it must preserve
and perform A to B before a later accepted B to C transition. It must not replace the
pending generation, silently skip the intermediate transition, or return a normal
retry result because realtime activation moved while compilation ran. Failure before
acceptance leaves the accepted tail unchanged. Failure during an accepted cutover is
fatal.

The 2026-11-17 [terminal preparation failure exception](./project_graph_application_architecture.md#recovery-from-terminal-preparation-failure)
supersedes this checkpoint's unconditional acceptance guarantee. The original
ordering still applies to actual cutovers.

Application-produced cutovers name the accepted predecessor's steady realization. If
that predecessor is still in its transition realization, the next accepted cutover
waits in the ordered chain until steady state is active. The executor does not accept a
cutover whose only valid predecessor phase can expire before activation.

`ProjectGraph` remains the parent of both `GraphJit` and `GraphExecutor` and enters
each once per rebuild. The superseded replaceable-pending context and phase-retry
design is preserved in
[`historical/front_8_replaceable_pending_transition_false_start_2026-11-01.md`](historical/front_8_replaceable_pending_transition_false_start_2026-11-01.md).

**Front 8 completion (2026-11-02):**
`ProjectGraph` now sends one `ProjectGraphGraphJitRequest` and, after successful
compilation, one `ProjectGraphGraphExecutorRequestedEvent`. `GraphExecutor::stage()`
accepts only the exact ordered chain tail. It retains every accepted successor and
publishes one successor at each realtime pass boundary. First-generation background
ownership is installed during cold staging; the audio boundary publishes it without
taking `BackgroundExecutor::commands_mutex_`. The executor request result separately
records whether the singleton bridge was bound, so an unbound bridge cannot be
mistaken for acceptance. A stale submission from `ProjectGraph` is an invariant error.

`SystemAudioDevices` now supplies `ResourceContext::SystemAudioResources`. The
registered `builtin.system_audio_input` and `builtin.system_audio_output` leaf
nodes resolve stable logical bindings in `initialize()`. An unavailable input reads as
silence and an unavailable output discards writes. If no selected hardware output can
open, an internal project-rate fallback output clock keeps the graph running. An
available hardware output replaces that fallback through the normal stop-and-join
device boundary. The output callback slices device requests into project blocks, calls
`GraphExecutor::activate_pending()`, and then calls `GraphExecutor::tick_block()`.
Output writes for the selected logical device mix into the current hardware slice.
Input capture passes through
`AudioInputSynchronizer`; its realtime consumer uses `try_lock()` and emits a silent
slice instead of waiting for the capture thread.

The server constructs `GraphExecutor` with both system-audio and JUCE VST resources,
stops audio threads before destroying the executor, and monitors the executor's sticky
production, capacity, and background failures. A detected failure requests application
shutdown and is returned as a server error. Source-level tests cover ordered
multi-generation acceptance, migration through an already accepted intermediate
generation, the complete `ProjectGraph -> GraphJit -> GraphExecutor` chain, output-clock
activation, slicing a large device request into project blocks, logical-output mixing,
fallback-clock execution, stable binding activation after device selection, and
missing-device silence/discard. The repository-owner build succeeded, and the complete
667-test suite passed. Front 8 is complete at this boundary. Automatic graph-node
creation for detected devices remains the optional convenience behavior stated below,
not unfinished Front 8 work.

The layout half of that specialization boundary is also present.
`NodeLayoutTransitionBuilder` accepts an already-finalized steady layout, preserves all
steady offsets, and permits only transition raw regions to be appended. The
sample-storage layer can now realize the representative project-rate direct-ring case
whose successor steady target is shared: it appends a private suffix target and extends
the already prepared cutover transfer so inherited samples are copied there without
allocation at activation. Event conversion, materialized/composed samples, and
non-project-rate samples remain explicit unsupported cases. The next connection is for
GraphJit to consume the staging context's predecessor inventories, bind the affected
authored port to that suffix target in a transition root, and emit it together with the
steady root. The specialized result should augment the steady successor analysis; it
must not replace `ProjectGraph`'s predecessor-independent desired/diagnostic artifact.

The comparison must preserve allocation-free, non-failing realtime activation;
replacement while a transition is still active; static exclusion of transition work
from unaffected graphs and ports; and no accidental permanent copy/memory cost merely
to simplify migration. Until a hostile rewiring/fan-in case has been implemented end to
end, do not treat the current one-`CompiledGraph` limitation as proof that the runtime
must grow a two-realization container. This review does not change Front 6's semantic
scope or its position as the next execution-correctness front.

**Representative transition-root path implemented (2026-10-18; verification
pending):** GraphJit can cold-specialize an already compiled steady successor from
the exact predecessor supplied by `ProjectGraph`.
For feed-forward project-rate `Sample` input history backed by a canonical persistent
ring, specialization appends private suffix rings, transfers inherited history at
cutover, mirrors newly produced samples into those rings while the transition root is
active, and emits transition and steady entrypoints in the same LLVM module. Both roots
share the steady layout prefix and authored node `State`; expiry changes only the
selected entrypoint. `CompiledGraph` retains the prepared semantic cutover and the
transition-phase realization inventory, while its weak predecessor token avoids pinning
obsolete generated code for the successor's lifetime.

`ProjectGraph` always compiles from the accepted predecessor's steady realization.
`GraphExecutor` preserves that accepted cutover until activation. If the predecessor
is still executing its transition root, the successor waits until the predecessor
reaches steady state. Activation selects the successor transition root without
allocation, and callback completion switches that generation to its steady root once
the finite history horizon has elapsed. The contiguous suffix allocation is retained
until the generation retires, as already recorded above.

This representative implementation deliberately rejects output history/latency,
producer-after-consumer feedback order, materialized or composed sample state,
non-project-rate state, and event transition storage. It also reparses and lowers the
successor package LLVM during cold specialization instead of retaining a reusable
`LoweringPlan`; measure that duplicate cold compile cost before adding longer-lived
compiler artifacts. The compiler/executor coordination API is present, but the
application-side owner which invokes it is still part of the later runtime integration
front. Focused generated-root and executor phase/expiry tests have been added; their
build and execution result is intentionally supplied by the human collaborator.

The first full-suite verification compiled successfully and passed 529 of 530 tests.
The sole failure did not reach the transition root: its test constructed concrete
package nodes directly, outside a symbolic module embedding, so under the current stable-
identity rules those nodes had no cross-generation identity and specialization had no
semantic states to match. The fixture now uses a registered module graph and rewrites
only a copied connection record, preserving symbolic-node identity; verification of that
correction subsequently passed. The full suite therefore passed all 530 tests for the
representative direct-ring transition-root landing.

**Expansion in progress (2026-10-18; verification supplied after the next build):**
prepared sample cutover can now reconstruct a predecessor's retained linear channel
materialization instead of requiring the predecessor semantic channel to be stored
directly. Transition suffix allocation groups disjoint roles/channels of the same
authored port into one physical timeline. This permits Tick sample output history and
latency to share one suffix ring: the transition callback writes that ring, an ordered
post-callback mirror updates the ordinary steady producer representation before fanout
and carry commit, and the steady root resumes from the evolved steady representation.
Feedback timelines also have a late transition-mirror phase after feedback and
composition writes, removing the producer-before-consumer ordering assumption without
changing ordinary materialization order. Composed predecessor state, non-project-rate
state, and event transition suffixes remain incomplete.

**Sequential-cursor correction and pace expansion (2026-10-19; verification
pending):** the preceding project-rate restriction hid an incorrect addressing
assumption in the representative cutover. Continuous rings remain Sequential across a
seek because they use one persistent linear cursor per resolved pace; the cutover had
instead selected ring slots from the node-visible `GlobalIndex`. Every sample
realization now records its generation's pace-cursor offset. Prepared transfer
validation checks that cursor, and realtime reconstruction addresses predecessor and
successor storage from their respective linear ordinals. A transport jump therefore
does not reinterpret history. A pace change preserves the overlapping sequence of
node-owned transported values without implicit resampling, even when the old and new
pace cursors have different physical origins. The project-rate-only gate has been
removed from direct and materialized sample transition storage. Focused coverage now
uses different old/new pace exponents and cursor origins together with an unrelated
cutover `GlobalIndex`; compilation and execution remain for human verification.
Transition expiry now uses the same model. The executor cold-allocates one progress
record per affected successor pace, snapshots each migrated cursor at activation, and
switches to the steady root only after every required transported-value horizon has
actually advanced. A seek cannot prematurely expire the transition, and a slow or fast
port is no longer measured in project-rate samples. The existing before-callback
materialization order also supplies pre-consumer feedback mirrors, closing the remaining
sample feedback-order guard.

**Resolved semantic direction and implementation in progress (2026-10-19):** two
remaining Front 6 boundaries required explicit contracts rather than storage guesses.

- Sequential events retain absolute `TimedEvent` coordinates but must also remain in
  invocation order across a transport seam. The current cutover filters them by a
  `GlobalIndex` window around activation, which necessarily drops pre-seek history.
  The chosen contract separates durable and ephemeral coordinates. Persistence and
  Random Access retain the authored absolute timestamp. Storage retained only for
  Sequential execution instead moves with the transport: it records the expected next
  global position, detects a seek when the next callback begins elsewhere, and rebases
  its bounded retained events by that seek delta before exposing or pruning them. This
  preserves one time-sorted node-facing window without a per-event coordinate sidecar.
  The expected-position marker is analogous to a continuous ring's private cursor, but
  event values must move because `TimedEvent` carries its coordinate.
- A surviving dynamically sized value such as `FFTBlock` can change resolved size.
  The type registry now owns an optional cross-shape migration operation. If the type
  omits it, the successor intentionally starts fresh initialized state; generic graph
  code never byte-prefix-copies a value. `FFTBlock` currently chooses that fresh-state
  default because no bin-resize semantics have been authored. A future type can supply
  a realtime-safe operation without adding a type switch to transition planning.

Composed predecessor sample history remains ordinary implementation work once these
semantic boundaries are settled: its retained contribution graph must be carried into
the cold transition descriptor and evaluated into the suffix. It does not resolve or
avoid either issue above.

The first human verification of the Sequential-cursor/output-window expansion compiled
and passed 532 of 533 tests. The sole failure did not enter output-window lowering: the
fixture discarded its authored producer expression, so package source annotation gave
that otherwise executable disconnected node no stable symbolic identity and transition
matching found no surviving port state. The fixture now names the producer declaration
and asserts that both output-window requirements have stable identities before testing
the transition root; verification of that correction is pending.

**Boundary implementation update (2026-10-19; human verification pending):** the
contracts above are now represented in the transition program rather than remaining
design notes. Persistent Sequential event rings and compact carries own an initialized
expected-next-position marker. Restore/prune rebases only their live bounded events
when the visible transport position jumps, and prepared cutover rebases the predecessor
sequence to the activation position before interval selection. Event transition expiry
advances by completed callback extents and is independent of visible `GlobalIndex`
differences.

Prepared event transfer now accepts both ring and compact-carry predecessors and
successors, applies a planned type conversion when one exists, and merges multiple
semantic transfers into one target without resetting earlier contributions. Indexed
fan-in targets retain the current producer index beside every copied event, including
deterministic equal-time ordering. A semantic event state that cannot receive a direct
steady-storage transfer gets a private transition ring. Front 7 now uses this rule for
both derived Sequential inputs and a raw event output that shares its steady sequence
with an input. The input ring receives current delivery before its consumer executes.
The output ring receives the callback-local raw sequence after its producer executes.
The earlier output-suffix assumption is preserved in
[`historical/front_6_event_output_transition_suffix_assumption.md`](historical/front_6_event_output_transition_suffix_assumption.md).

The continuous side now carries flattened retained composition sources and evaluates
their nonzero channel coefficients during prepared reconstruction. Same-type dynamic
shape changes call the optional registry-owned migration operation; absent support is
an explicit fresh-state result. These changes close the previously listed composed
predecessor, non-project-rate addressing, dynamic-shape, and ephemeral-event transition
items at source level. Focused coverage was added for compact/indexed event cutover,
seek rebasing, composed reconstruction, fresh dynamic shapes, and seek-independent
event expiry. No compilation or test execution was performed by the implementation
agent, per the collaboration agreement.

**Generation-handoff completion update (2026-10-19; human verification pending):**
the background half now migrates compatible committed output coverage by stable output
identity as a prepared operation. Preparation records only the old/new accumulator
mapping; commit reads the predecessor after its closed queues have fully drained, so it
cannot snapshot coverage too early. Exact sample-layout compatibility or event-type
compatibility is required. Persisted sample destinations additionally require the same
complete channel set. Generation-local outputs and incompatible stable outputs do not
carry coverage or retained records into the successor.

The same prepared handoff identifies persisted destinations which do not survive in a
compatible successor realization. Their store-local handles remain unambiguous, but the
successor reconciliation transaction removes their retained records only after final
old-generation writes have committed. A disappeared producer with a surviving stable
destination therefore preserves its final data, while a disappeared destination is
retired in the documented order. After background storage and coverage migration, one
successor transaction is required even when its new queues are empty. That transaction
publishes a generation-compatible persisted-data/materialization pair, making
post-cutover predecessor-drain results visible to the active realtime generation without
ever publishing a late old-generation root to it. Focused tests cover late-read coverage
migration and transactional destination retirement; compilation and execution remain
with the human collaborator.

Transition-only event storage is always a persistent ring even when the authored
callback capacity is not a power of two. Its cold realization rounds the requested
capacity up to the next valid ring capacity and validates every persistent ring
descriptor before transfer. This keeps arbitrary legal callback capacities out of the
ring-indexing invariant without changing their authored limit.

Destination retirement is ordered before successor writes inside the reconciliation
candidate. This matters when an incompatible realization reuses the same stable output
handle: inherited records are removed first, then new-generation records may establish
the replacement content in the same atomic publication. A successor with no background
plan can perform this retirement-only transaction without generated no-op roots; it
also promotes an empty generation-compatible Tick-materialization snapshot. The active
transition/steady phase token is now atomic because cold staging can inspect it while
realtime callback completion advances it.

**Front 6 friction recorded before resolution (2026-10-19):** stable output identity and physical
storage compatibility are not sufficient to decide whether persisted coverage and data
remain semantically valid. The compiled background plan currently has no stable
computation-revision or dependency-closure fingerprint. If a Tock node's code,
configuration, or upstream computation changes while its output identity and layout
stay the same, the present handoff would preserve coverage which may now be stale.
Invalidating every stable output on every graph compilation would also be wrong: it
would conflate recompilation with semantic invalidation, discard unaffected retained
work, and can violate recording preservation.

Do not guess this equivalence from generation numbers, lowered indices, function
pointers, or raw configuration bytes containing relocations. There are two coherent
ways to supply the missing fact. The application mutation path can carry an explicit
stable semantic-change set from `NodeInstances`, `GraphConnections`, and definition
refresh through compilation/staging; GraphJit can then map those causes to the new
plan's local-node and connection invalidation roots. Alternatively, compilation can
derive a stable computation identity whose dependency closure classifies unchanged
outputs and produces those roots. The former follows the external-invalidation-root
ownership already specified in `coverage_and_background_evaluation.md`; the latter
makes generation reconciliation self-describing but first needs canonical identities
for configuration and provider semantics. Neither contract is present in the current
plans, so choosing its owner is the remaining design boundary requiring collaborator
direction.

**Resolution implemented (2026-10-19; human verification pending):** reconciliation
is self-contained without a transitive computation fingerprint. Each compiled
background node now carries its stable concrete-node identity, registered primitive
identity, exact provider-definition version, and an ownership token for its typed
configured storage. `NodeInstances` preserves that token across definition-snapshot
publication only when the configured instance's complete recursive definition closure
still has the same versions. A rebuilt definition therefore invalidates every cached
parent and every placed instance which uses it, while an unrelated definition refresh
does not discard reusable configurations. The comparison also includes the compiled
local background execution mode and semantic port shape, so a replay/Tock-role or
resolved-port change cannot hide behind an otherwise reusable configuration token.

The prepared handoff compares those local facts and normalized stable-input connection
descriptions against the exact active predecessor. A changed local node becomes a
`locally_changed_nodes` root. A rewire with unchanged local semantics becomes an exact
input-change root whose changed coverage is the union of the predecessor input coverage
and successor input coverage after final predecessor coverage has been migrated. The
ordinary forward coverage pass then carries either kind of root through all downstream
dependents; no transitive hash is stored or recomputed. Sample-rate changes root every
background node because the rate is callback-visible. Initial project loading has no
predecessor and continues to construct fresh state. Stable outputs remain eligible for
coverage/data reuse only until these roots invalidate their affected ranges.

Focused tests now cover unchanged-versus-changed local keys, sample-rate-wide
invalidation, exact stable-input rewiring, preservation of cache entries across an
unrelated snapshot publication, and recursive invalidation when a nested definition
changes. The implementation agent did not compile or execute them, per the collaboration
agreement. This resolves the ownership choice and the last semantic-invalidation
boundary recorded above; any verification failure should be recorded as new
implementation friction rather than worked around with generation-wide invalidation.

**Remaining Front 6 lifecycle friction (2026-10-19):** the complete realtime cutover
still is not non-failing. `NodeStorage::Migration::commit()` invokes authored
`move()`, `release()`, and deferred `initialize()` callbacks after the quiescent
activation boundary. Their erased function-pointer types are not `noexcept`, and the
current API permits `initialize()` to allocate background `TockState`. Catching an
exception is not a recovery policy: raw regions and earlier nodes may already have
moved, earlier predecessor nodes may already have been released, and neither storage
then represents a rollback-safe generation.

Do not paper over this with a catch/terminate block or describe the present callbacks
as realtime-safe by convention. Completing the front requires an explicit lifecycle
contract. The leading direction is to separate background/Tock lifecycle preparation
from the pass-boundary operation and make the remaining realtime `State` transfer a
statically non-throwing commit; this agrees with the intended background-sidecar
ownership of `TockState`. An alternative would need a genuinely transactional
prepare/commit lifecycle API with rollback-safe authored state. Choosing that API is
the next boundary requiring collaborator direction.

**Lifecycle failure policy selected and implemented (2026-10-21; human verification
pending):** the collaborator selected fail-fast process termination instead of recovery.
Authored `initialize()`, `move()`, and `release()` remain free to use allocators and to
throw arbitrary exceptions internally. Their type-erased callback boundaries are now
`noexcept`: each boundary catches only on the exceptional path, records the lifecycle
operation, concrete C++ node type, and node index, and enters `std::terminate()` while
the authored exception remains active. The server's installed terminate handler then
records that exception and a stacktrace, flushes the diagnostic stream, and aborts the
process. The VS Code launcher supplies an `IV_LOG_FILE` path for every server process,
prints that path in the Intravenous output channel, and preserves an explicit
user-provided path. Crash-handler installation opens the selected diagnostic stream
before lifecycle work, so a later allocator failure does not first discover the file.

There is deliberately no `std::expected` result. No caller can safely continue or roll
back after a partially executed lifecycle handoff, so a returned status would add a
success-path check without providing a valid decision. On the ordinary path the erased
callbacks call the authored operation directly; exception reporting, symbolization,
file I/O, and process termination occur only after an exception. The irreversible
`NodeStorage::Migration::commit()` and its executor cutover caller are correspondingly
`noexcept`. This supersedes the preceding unresolved choice with an explicit crash-only
contract; it does not claim that authored allocation has become realtime-safe.

**Front 6 source status (2026-10-21):** with the lifecycle failure policy above, no
known source-level correctness boundary remains in this front. The implemented path now
covers stable semantic matching, continuous and event history reconstruction, pace and
shape changes, transition suffix/root expiry, replacement during an active transition,
background drain and coverage migration, persisted-destination reconciliation,
semantic invalidation, and a fatal non-returning cutover failure contract. This is a
completion candidate, not a verification claim: the collaborator still owns compiling
and running the new lifecycle checks and the full suite. A failure should reopen Front 6
as concrete implementation friction; a clean result closes the front and moves active
implementation to Front 7.

**First completion-candidate verification (2026-10-21; re-verification pending):**
the collaborator's 548-test run passed 542 tests and exposed six failures. Two were
real transition defects. Event history and future roles merged into one target were
ordered around the cutover position independently, which put the future event before
the history events; cold preparation now records one earliest ordering origin for the
shared target, leaving the realtime merge allocation-free and constant-metadata-driven.
Also, retained Tick sample outputs incorrectly reused the callback-facing positive
latency offset even though compact carry is already indexed in semantic output
coordinates. This double shift made the retained future window unrepresentable; the
authored and retained views now carry their distinct offsets.
_(Superseded 2026-11-07 by the authoring-index decision in Front 16: a Tick sample
output files each value at the index it was authored for, so its authored and retained
views both use offset 0.)_

The other four failures were verification-fixture drift rather than runtime behavior:
materialized sample state can now transfer directly into compatible private steady
storage, semantic coverage comparison requires stable port identities as well as stable
node identities, and two persisted-region fixtures declared four-sample ranges with
only two samples of payload. Their expectations and inputs now state those contracts.
Front 6 remains open until the collaborator reruns the affected and full suites.

**Second completion-candidate verification (2026-10-21; re-verification pending):**
the next 548-test run passed 546 tests. The shared-event ordering, materialized steady
transfer, and persisted retirement corrections passed. The two remaining failures
exposed narrower fixture and source omissions. The coverage fixture supplied stable
port identities but still described its fan-in connections only with propagation
indices, so semantic comparison conservatively reported an input change; it now
supplies the complete stable sample connection descriptions. The disconnected Tick
output reserved `history + latency` compact-carry frames but classified all of them as
past frames. It now records the output latency as the carry's future extent, allowing
the transition to reconstruct both halves of the output window in the shared monotonic
Sequential coordinate. Front 6 remains open for another collaborator verification run.
_(Superseded 2026-11-07 by the authoring-index decision in Front 16: the carried future
extent belonged to the finalization-index convention. The disconnected-output carry now
uses `future_frames = 0`, and the output owns one `[-(history + latency), 0)` window.)_

**Front 6 completed and verified (2026-10-21):** the collaborator's following full
548-test run passed. The final run verifies the corrected semantic-coverage fixture and
the disconnected Tick-output history/latency reconstruction together with the rest of
the suite. No known Front 6 correctness boundary or unresolved implementation friction
remains. Front 6 is closed and active implementation moves to Front 7. The possible
per-node/per-pace grouping of callback ordinal stores remains measurement-driven
cleanup, not transition correctness work and not a Front 6 completion condition.

**Front 6 follow-up exposed by Front 4 (2026-10-23; resolved by representation and
verified):** a Sequential input supplied through
`TickInvocationCall`, alone or mixed with a realtime contribution, had no
recoverable node-owned history, so a graph revision that changed its delivery kind
could not preserve it. The reopened Front 4 item gives every such input with history
a node-owned retained timeline. Its realization is ordinary `direct` retained state,
so the completed Front 6 transfer and transition-suffix paths apply unchanged and
this front needs no delivery-kind special case. The superseded cross-kind machinery
and its friction record are retained in [Background-fed input playback
history](./historical/background_fed_input_playback_history_2026-10-23.md). The
end-to-end revision fixtures recorded under Front 4 passed, so Front 6 is closed
again.

**Post-completion raw-migration audit correction (2026-10-24; human verification
pending):** the new node-owned sample and event input timelines were semantically
visible to Front 6 through `RealtimePortStateRequirement::stable_identity`, but their
exact-shape `NodeStorage` raw-region migration identities still used
`NodeBundleHandle` and input-port index. Those are generation-local coordinates. A
different stable node which reused the same coordinates and physical timeline shape
could therefore receive the predecessor's bytes before Front 6 correctly found no
semantic state match.

Lowering now derives the raw-region identity from the same stable concrete node,
input-port name/index/kind, direction, and `sequential_input_history` role used by the
semantic inventory. The physical storage kind, value/event shape, pace, retained
extent, and capacity remain suffixes used only for exact-shape migration. An anonymous
input or a zero-history input has no stable semantic state identity, so its persistent
timeline carries an empty raw migration identity and is initialized for the new
generation. Sample and event adversarial fixtures cover both sides: equal numeric
bundle/port coordinates with different stable identities do not migrate, while the
same stable port continues to migrate after every bundle handle is shifted. Front 6 is
reopened only through the collaborator's compile and full-suite verification of this
bounded correction.

The first verification run passed 597 of 598 tests. The only failure was in the new
bundle-handle-shift fixture: `GraphBuilderNodeBundles::import_child()` correctly clears
the imported bundles' inverse `symbolic_node_handles()` lists because normal embedding
rebuilds them through `GraphBuilderSymbolicNodes::import_child()`. The fixture preserved
the original symbolic-node IDs instead but initially rebuilt only the forward
`SymbolicNodeRecord::node_bundle_handles` side. It now restores the inverse lists after
shifting the records, so the changed-bundle graph retains the intended stable concrete
node identities. No production migration behavior changed in this follow-up; another
collaborator verification run remains pending.

### Front 6 raw-migration correction verification (2026-10-24)

The collaborator's next full run passed all 598 tests. This run verifies the stable
input-port migration identities and the corrected bundle-handle-shift fixture. No
known Front 6 correctness work or implementation friction remains, so Front 6 is
closed. Front 3 is the next dependency-ready correctness front.

## Front 7: remaining GraphJit and node execution semantics

### Accepted connection-delay redesign (2026-11-30; not implemented)

Normative destination: [Connection Delay And Weighted Latency Compensation](./connection_delay_and_weighted_compensation_direction.md).
This is one complete cross-layer feature, not a rename of `detach()` or a relaxation
of `validate_detached_connections()` in isolation. Source at `c312a8cc` still uses
explicit necessary feedback cuts. The previous Front 7 implementation and test
checkpoints below remain evidence about that source.

**Dependency order within the complete feature:**

1. The owner has settled the logical-time contract: one shared trajectory `G`,
   with each callback observing `G(t - p_v)` in the fixed-rate reference model.
   Settle remaining pace and callback-quantum constraints, boundary latency,
   initialization and transition questions. Plan coordinate-strip/transport
   selection retention across seeks; the previous simultaneous global coordinate
   is intentionally superseded, while continuous Sequential history is preserved.
2. Replace the authored connection metadata in GraphBuilder, `ConfiguredGraph`,
   structural Sample/Event expansion, configured archive, project connection types,
   persistence and client editing APIs. Preserve per-contribution delay through
   tile, merge, conversion, output gain and manual-control routes. No compatibility
   shims are required.
3. Replace the explicit-cut validation and `FeedForwardLatency` path in GraphJit
   with one weighted solve over realized dependencies, before callback ordering.
   Fronts 1 and 2 supply realized timing facts and legal invocation quanta. Derive
   zero-slack ordering and slicing; do not fix the graph by inserting logical delay.
4. Use the resolved physical timing in Sample/Event storage and revision planning
   (Front 6), coverage and prepared delivery (Fronts 3–5), and executor integration
   (Front 8). Preserve semantic SCC membership independently of scheduling. The
   existing region and storage identities are implementation evidence, not mandatory
   shapes for the replacement. Bind each invocation's logical coordinate and
   transport selection, including pre-seam strips, in foreground and early Tick;
   preserve original recording addresses and output finalization. Do not turn
   compensation into an independently advancing node playhead.
5. Finish project mutation/serialization and editor presentation (Fronts 9, 10,
   12–15), update in-repository packages/fixtures, assess refactoring, then write
   semantic regression tests. Front 16 benchmarks the complete implementation,
   not a partially migrated timing path.

**Status:** design only; no code or tests changed. The fixed-rate mathematical
criterion and shared trajectory semantics are settled; the remaining cross-domain
integration questions are open, so this is
not yet a dependency-ready implementation handoff. There are no observed new build
errors or measured implementation friction. The source is expected to compile as
before, but no build has been run for this documentation change.


**Primary ownership:** legal authored node/layout constructs that still have explicit
lowering guards or incomplete runtime scheduling semantics.

This front owns, among other remaining gaps:

- declared arrays/auxiliary/compiler-owned regions;
- remaining external-storage layout forms;
- activity/TTL semantics;
- actual scheduling of skip callbacks rather than callback discovery alone;
- detach/event lowering edge cases;
- tiled/subgraph connection-analysis gaps;
- moving background-only `TockState` out of canonical realtime `NodeStorage`;
- normalized block replayability based on semantic requirements rather than whether
  the source author happened to write `tick()`.

The owner removed the [nested declaration API](historical/nested_node_declarations_2026-11-24.md)
on 2026-11-24. GraphJit now consumes a single layout record per primitive.
The dated entries below retain the earlier implementation history.

Replayability should eventually be decided from the normalized `do_tick_block()` plus
resolved state/history/latency/pace facts. A native `tick_block()` or batch-only node
may therefore be replayable at complete legal invocation quanta. `tick()` remains a
first-class optimized authoring form because its generated batch adapter can expose
cross-node SIMD opportunities.

**Dependencies:** front 1 for final realization predicates; front 2 for normalized
batch operations. Other sub-items can proceed earlier.

**Entry assessment (2026-10-21):** Front 6's verified completion satisfies the
state-continuity prerequisite for this front. The first dependency-ready work should
separate background-only `TockState` from canonical realtime `NodeStorage` before
opening nested declarations and their nested-background-state spans in GraphJit. This
is a receiving-structure correction, not a prerequisite invented by the transition
implementation: the normative storage model already makes `TockState` a
background-owned sidecar, while the current lowering still requires a canonical
`NodeStorage` offset for it. Implementing nested declarations first would extend that
known temporary ownership into more layout forms and create avoidable migration work.
After the sidecar boundary is complete, nested declarations plus declaration-owned
regions form the next coherent authored-layout slice; activity/TTL plus actual skip
scheduling form a separate subsequent scheduling slice.

**Active Front 7 lifecycle friction (2026-10-21; collaborator decision required):**
the intended storage split cannot be implemented faithfully through the current
authored lifecycle ABI. `InitializationContext`, `MoveContext`, and `ReleaseContext`
simultaneously expose realtime `State`, background-only `TockState`, and
`NodeStorage`; each erased lifecycle callback consequently receives one
`NodeStorage` containing both objects. Realtime and background execution currently
work around that coupling by constructing two complete `NodeStorage` instances. The
background copy supplies `TockState`; the realtime copy therefore also allocates an
unused `TockState`, and generation migration can execute authored `TockState` work on
the realtime cutover boundary.

Separating only the allocation is not a valid fix. A node may define both state
types and one authored callback may access both. Giving realtime lifecycle a null or
temporary `TockState` changes that callback's contract; retaining a sidecar beside
realtime storage preserves the wrong ownership and realtime migration work; invoking
the combined callback once per domain duplicates arbitrary authored side effects;
and initializing only the background instance leaves realtime `State` lifecycle
incomplete.

The recommended dependency change is to split authored lifecycle by execution
domain before implementing the sidecar. Keep realtime `initialize`/`move`/`release`
contexts limited to `State`, realtime declaration-owned storage, resources, and
`NodeStorage`. Add a distinct background lifecycle context limited to `TockState`,
configuration, and resources; construct and release it under `BackgroundExecutor`.
Initially rebuild `TockState` for each generation instead of migrating it, because it
is explicitly non-semantic acceleration and compatible retention is only an optional
optimization. Nodes with only one state kind retain one obvious lifecycle; nodes with
both kinds must author the two domain callbacks explicitly rather than relying on one
ambiguous combined callback. After this boundary is selected, remove TockState-owned
declaration regions and `DeclarationContext::tock_state()`, implement the background
sidecar, and then open nested realtime declarations.

**Accepted Front 7 lifecycle resolution and source implementation (2026-10-21;
collaborator verification pending):** the collaborator accepted the domain split
above. Realtime authored lifecycle remains `initialize(InitializationContext<Node>)`,
`move(MoveContext<Node>)`, and `release(ReleaseContext<Node>)`; those contexts now
expose only realtime `State`, realtime declared storage/resources, and `NodeStorage`.
Background authored lifecycle uses overloads of the same operation names with
`TockInitializationContext<Node>` and `TockReleaseContext<Node>`, which expose only
`TockState` and resources. There is deliberately no Tock move callback.

Source now builds a separate `TockStateLayout` beside `NodeLayout`. `NodeStorage`
contains only realtime state and declared regions; `DeclarationContext::tock_state()`,
Tock-owned local/import/export arrays, and nested-background-state spans are removed.
`BackgroundExecutor` owns one compact `TockStateStorage` sidecar allocation per
execution generation, with aligned fixed Tock objects indexed independently from
realtime layout offsets. A pending generation allocates only unconstructed sidecar
memory, while the background worker constructs and initializes it on first use or
successor reconciliation and releases/destroys it on the same worker. Each successor
starts with fresh Tock state; only semantic background coverage/materialization
reconciliation migrates. Generated background roots now receive one call-frame
pointer, and each authored Tock frame is prebound to its indexed sidecar slot, so
generated background code has no realtime `NodeStorage` base from which it could
address `State`.

This resolves the recorded lifecycle friction without retaining a compatibility
sidecar on the realtime path. The next dependency-ready Front 7 slice is nested
realtime declarations plus their declaration-owned regions. Compilation and test
verification remain with the collaborator; a failure there reopens this boundary at
the failing invariant rather than changing the accepted ownership model.

**Accepted Front 7 primitive-domain split and source implementation (2026-10-21;
collaborator verification pending):** a concrete executable primitive now authors
exactly one primary callback family: one of `tick()`/`tick_block()` (and later
`tick_block_batch()`), or one of `tock_coverage()` (and later
`tock_coverage_batch()`). Tick primitives declare only Tick outputs; Tock primitives
declare only Tock outputs. A module node is the explicit grouping mechanism when one
authored abstraction needs work in both domains.

Compiler records now omit Tick/skip anchors for Tock primitives. Package scanning and
lowering accept that exclusive record shape, imports are conditional on the selected
family, and connection scheduling gives only Tick primitives realtime execution
positions. Tock-only primitives remain present in semantic/background planning but
cannot appear as implicit no-op Tick steps. Replay preserves the deliberate
asymmetry: an eligible Tick wrapper may run in a generated background replay program,
but authored Tock never creates an implicit Tick callback. The superseded dual-family
policy is preserved in
[the historical callback-policy record](./historical/dual_tick_tock_primitive_callback_policy.md).
After collaborator compilation/test verification, nested realtime declarations and
their declaration-owned regions remain the next dependency-ready Front 7 slice.

**Nested declaration/layout slice implemented in source (2026-10-21; collaborator
verification pending):** GraphJit no longer assumes that graph primitive index and
`NodeLayout` node index are identical. Lowering retains a map from each top-level
primitive to its layout node. Nested declarations can therefore occupy layout records
without entering graph execution, configuration, port, or background namespaces.
The map supplies each primitive `State` offset and authored-Tock sidecar index.

The same slice admits authored realtime local arrays, nested-node-state spans, and
typed import/export array bindings. The existing `NodeLayout` remains their only
implementation. It owns initialization order, pointer patching, lifecycle, and
migration. A runtime fixture puts two nested layout nodes before later top-level
primitives. The fixture combines local, nested, exported, and imported storage. It
makes sure that lifecycle and Tick calls address the correct state and Tock sidecar
records. GraphJit still rejects arbitrary raw regions that have no compiler owner.

After collaborator compilation/test verification, this closes the nested-declaration
and declared-array portion of Front 7. Activity/TTL and actual skip scheduling are the
next dependency-ready coherent slice; the other guarded edge cases remain separately
tracked above.

**Front 7 activity/TTL friction recorded before resolution (2026-10-21):** the stored
TTL fields did not define activity for generalized continuous
values. The removed graph runtime used two `Sample`-only tests. It compared input
samples for a constant unchanged value, and it compared output samples with zero.
The current continuous-value registry has no type-owned equality or clear-value test.
A byte comparison is not correct for floating-point signed zero or storage padding.
A `Sample`-only implementation will also break the generalized Front 1 path.

GraphJit also has no project default for TTL. A node instance can supply an explicit
TTL, and a node type can supply a default TTL. If both are absent, the old runtime used
the project default. `GraphJitConfig` currently supplies no such value. Treating the
missing value as infinite preserves execution, but it silently removes the former
project policy.

The recommended resolution adds type-owned block operations to the sole
continuous-value registry. The operations test equality with one remembered value and
test equality with the type's cleared output value. GraphJit can call each block
operation once per relevant frontier port, then propagate compact activity facts
through the generated schedule. It stores only a dormancy flag, a TTL counter, valid
bits, and one remembered value for each dynamic input. A stable compiler-owned raw
region retains that state across compatible generations. Static constant inputs need
no scan. Event activity uses empty-sequence facts. `GraphJitConfig` must also receive
the project default TTL, with infinity as its explicit default value. This design keeps
type switches in the registry and avoids repeated scans at downstream fanout points.

**Accepted Front 7 activity/TTL resolution and source implementation (2026-10-21;
collaborator verification pending):** TTL is opt-in. An explicit instance TTL wins.
The node-type TTL is the fallback. If neither value exists, TTL is disabled. The
compiler does not add activity storage, scans, or branches in that case. An explicit
infinite TTL also disables the feature. `GraphJitConfig` does not contain a project
default. The activity-summary optimization pass now exists. A later project or user
setting will provide a configurable default. Its exact owner remains open. This
supersedes the earlier proposal to add a project default now.

The continuous-value registry now owns semantic value equality and cleared-value
tests. This keeps signed-zero and dynamic-value rules out of generic GraphJit code.
Each enabled primitive owns a compact compiler raw region. It contains the dormancy
flag and the elapsed quiet-sample count. Dynamic continuous inputs also need validity
bits and remembered values. Equal ordinary fanout inputs share that comparison state
when both consumers use the same unsliced root window. Exact compatible generations
can migrate these regions. Static constant inputs need no state or scan. Empty event
windows contribute activity facts without persistent remembered values.

Generated execution checks input activity before a callback. A dormant primitive uses
its skip callback while its inputs remain unchanged. A changed input wakes it. After a
Tick callback, constant inputs and cleared continuous or empty event outputs advance
the TTL. A changed constant input starts a new quiet interval, so quiet time from
before a wake cannot make the primitive dormant again too early. The TTL counter uses
project samples and saturates on overflow. Primitive slicing applies the same rule to
each legal callback slice.

Generated lowering now reuses compact continuous and event activity summaries across
equal fanout branches. A representation epoch invalidates a summary after any planned
write. The summary key also includes the callback window. Continuous comparison state
is shared only for unsliced acyclic consumers of the same root window. SCC callbacks,
privately sliced callbacks, and external Tick-frame overlays keep independent state.
This optimization does not change the accepted TTL policy or runtime ABI. Focused
runtime coverage verifies shared ordinary fanout, opt-in dormancy, wake-up on a
changed constant input, and the disabled default. Compilation and test execution
remain with the collaborator.

**Resolved Front 7 structural-routing friction (2026-10-21):** the planned assumption
was that connection analysis could replace each
tiled or subgraph port with concrete endpoint ports. The existing connection plan
could then consume the result without a new intermediate representation.

The configured graph does not contain only endpoint aliases. A tiled sample input is
one semantic channel layout that spans several concrete input ports. Its conversion
must occur before the result is projected to those members. Splitting the connection
into unrelated mono edges can change mono-to-stereo duplication, stereo projection,
and other conversion semantics. Tiled event inputs broadcast one stream, while tiled
event outputs merge member streams. These operations are also route stages.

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

The accepted correction keeps the authored structure in `GraphBuilder` and
`ConfiguredGraph`. `build_structural_sample_routes()` and
`build_structural_event_routes()` traverse the configured connections while GraphJit
builds the ordinary connection plans. They compose sample channel mappings and event
conversions across subgraph, boundary, and tiled `NodeBundle` ports. They expand tiled
sample targets after semantic channel conversion, broadcast tiled event inputs, and
merge tiled event outputs. They do not create a persistent general route graph or
runtime routing objects.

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

Front 7 work now implements the structural traversal and its tests first. It then
removes the tiled/subgraph inventory guards and feeds concrete routes through existing
sample, event, background, SCC, and transition planning. Native block and batch replay
remains after Front 2 because its
legal invocation quanta come from normalized callback operations. Non-pointwise replay
with Random Access inputs also needs an explicit Tick-replay coverage propagation
contract. The current propagation callbacks belong only to authored Tock primitives.

**Front 7 non-detached structural routing implemented in source (2026-10-21;
collaborator verification pending):** connection analysis resolves configured
connections whose endpoints are tiled, subgraph, or internal boundary `NodeBundle`
ports. Only concrete primitive bundles enter execution inventory. Lowering keeps the
same concrete primitive list.

The traversal resolves subgraph input and output aliases in both directions. It
projects a tiled sample input to its mono members after semantic conversion. It merges
tiled sample outputs before the next conversion. It broadcasts tiled event inputs and
merges tiled event outputs. The final connection plans contain only concrete endpoints
or the root boundary.

Serial sample conversions are multiplied into one target-major coefficient transform.
Realtime composition and background materialization consume that transform directly.
A subgraph boundary `NodeBundle` therefore does not add a runtime conversion layer.
Serial event conversion steps are concatenated into one checked conversion program.
Focused tests cover a subgraph sample input with two conversions, tiled sample input
projection, and a two-step event conversion across a subgraph input.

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

The rejected conversion-split proposal is preserved in
[`historical/front_7_single_route_detach_split_false_start.md`](historical/front_7_single_route_detach_split_false_start.md).

**Front 7 event-route representation friction recorded before resolution
(2026-10-22):**
`ResolvedEventBranch` can carry a different `source_type` and
`EventConversionPlan` for each source that reaches one authored event fan-in.
`RoutedEventConnection` and `EventConnectionPlan` still require one shared source
type and one shared conversion. `build_structural_event_routes()` therefore creates
separate `RoutedEventConnection` records when the resolved conversions differ. If
those records have the same concrete `EventInputPortId`, event lowering tries to bind
that input twice and rejects the second binding.

A concrete valid case is one subgraph output declared as `EventTypeId::trigger` and
backed by a MIDI-to-boundary-to-trigger chain, plus a second trigger output backed by
a boundary-to-trigger chain. Combining those two `EventPortRef` values creates one
trigger fan-in. The resolved terminal sources and conversion programs differ even
though the authored fan-in type is the same.

The required representation keeps a conversion from each resolved source to the
authored fan-in source type. Lowering must convert each source to that type, merge the
converted streams in authored source order, and then apply the one common connection
conversion. The same change must make canonical raw event output storage reusable by
`EventOutputPortId`. The current exact-source-set `EventProducerGroupPlan` can assign
one output to two groups when that output participates in two different fan-in sets,
while `PrimitiveEventOutputBindingPlan` permits only one storage binding. Solving only
the differing-conversion example would leave this related ownership error in place.
Do not add a special rejection or another connection-wide conversion split. This is
the next event-planning receiving-structure change.

**Front 7 event-route representation resolved in source (2026-10-22; collaborator
verification pending):** `EventSourcePlan` now keeps the concrete raw `source_type` and
the `EventConversionPlan` from that type to `EventConnectionPlan::source_type`.
`build_structural_event_routes()` keeps one `RoutedEventConnection` for the authored
fan-in. It composes each structural branch only as far as the authored source type.
Realtime and background materialization convert each raw source first, merge the
converted streams in authored source order, and apply `EventConnectionPlan::conversion`
once after the merge.

`PrimitiveEventOutputBindingPlan` now owns one callback-facing raw sequence and, when
history or latency requires it, one canonical raw sequence for each concrete
`EventOutputPortId`. Several `EventProducerGroupPlan` records can read the same raw
sequence, so one output can participate in different fan-in sets without acquiring a
second callback binding. A retained acyclic identity connection still aliases the raw
canonical sequence and does not add a derived copy.

A multi-source `EventProducerGroupPlan` always uses a separate fan-in representation.
It does not use one source's raw `EventOutputPortId` representation as the aggregate.
This keeps the raw output valid for another fan-in set and for a later graph
transition. The superseded producer-home design is preserved in
[`historical/front_7_event_fan_in_producer_home.md`](historical/front_7_event_fan_in_producer_home.md).

The direct alias exposed one transition case that the earlier indexed fan-in storage
had hidden. If an event output and input share one steady sequence, their predecessor
states cannot both be transferred into it. Transition specialization now starts that
shared steady sequence fresh, gives each semantic state its own transition-only ring,
merges new callback-local events into the output ring after the producer, and continues
to materialize current delivery into the input ring before the consumer. The prior
assumption is preserved in
[`historical/front_6_event_output_transition_suffix_assumption.md`](historical/front_6_event_output_transition_suffix_assumption.md).

Focused connection and runtime tests cover different source conversions in one fan-in,
one output used by two fan-in sets, conversion before merge, and transition of shared
retained event output/input storage. Compilation and test execution remain with the
collaborator.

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

The previous identity proposal is preserved in
[`historical/front_7_detach_identity_false_start.md`](historical/front_7_detach_identity_false_start.md).

### Front 7 dependency-ready status (2026-10-22)

All Front 7 work that does not depend on Front 2 is implemented in source. This
includes the `TockStateLayout` ownership split, the exclusive Tick-or-Tock primitive
callback rule, nested declarations, local/shared array bindings, opt-in activity and
skip scheduling, tiled/subgraph routing, per-source detach settings, and the event-route
representation described above.

`plan_declarations()` still rejects a `NodeLayout::Region::Kind::raw` region that has
no GraphJit owner. This is a deliberate validation. `NodeLayoutBuilder::declare_raw_region()`
does not create a node-state field binding, so accepting such a region would allocate
bytes that an authored callback cannot address. GraphJit-owned sample, event, activity,
and transition raw regions remain supported through their exact plan records.

Root sample/event boundary storage also remains outside this front. Concrete system or
communication nodes provide those boundaries, as specified for Front 8. Normalized
block replayability remains deferred until Front 2 provides normalized batch operations.
Front 7 is therefore source-complete at its current dependency boundary. Collaborator
compilation and test verification are still pending.

**Front 7 verification follow-up (2026-10-22; collaborator re-run pending):** the
first full run after the event producer-home and per-source detach changes passed 555
of 572 tests. Four projected-sample tests still inspected the superseded
`SampleConnectionPlan::detach` and `projection_contributions` fields; they now inspect
`routed_contributions`, the two mono feedback timelines, and the final target-port
composition. Two alignment-migration tests used the superseded
`graphjit.sample.composed_feedback_alignment` identity prefix; routed feedback now
owns the same alignment ring under `graphjit.sample.routed_feedback`.

The runtime failures exposed one transient-arena defect. An `EventMergePlan` with
`preserve_existing_target == true` can extend its target after every primitive
invocation in a cyclic `ExecutionRegionPlan`. Its transient lifetime began at the
merge primitive, so an earlier primitive on the next SCC slice could reuse and
overwrite the accumulated sequence. Event lifetime planning now keeps that target
live across the complete cyclic region. This adds no representation or realtime
operation, but the packed transient arena can grow when it previously reused that
memory illegally.

The same run exposed one Tick/Tock-domain omission: disconnected sample-port planning
requested a realtime execution position for a Tock-only primitive. Tock sample and
event ports come from `BackgroundNodeCall` batch bindings, so `plan_sample_ports()`
and `plan_event_ports_once()` leave their realtime primitive binding records empty;
disconnected Tick sample/event planning, event transient-lifetime planning, and
execution-operation planning also skip those primitives. The remaining
failures were stale assertions: `midi_to_trigger` emits two note-on triggers rather
than the source's note-off, raw event producer ownership adds one expected region,
the final packed-stack diagnostic supersedes a local chooser diagnostic, and already
separate event producer/input state needs no transition-only root for an unchanged
graph. These corrections require collaborator compilation and full-suite verification
before Front 7 is closed.

**Second Front 7 verification follow-up (2026-10-22; collaborator re-run pending):**
the next run passed 566 of 572 tests. The two sample-feedback migration tests still
required the old `:samples` suffix even though routed alignment-ring identities now
end at their `:alignment=` extent. Their lookup now accepts the routed identity.

The mixed ordinary/detached event test exposed a source-cursor error. The first
implementation filtered a detached source out of the sorted producer-group sequence.
A later SCC slice can insert a new event before the saved numeric cursor, so that event
was never appended to the delayed stream. `EventPortBindingPlan` now records the exact
per-source representation used by each producer-group merge. A detached
`EventFeedbackPlan` reads that representation and, for its callback-local source,
starts at element zero on each append scope.

The retained-event transition test was not stale. The single-source producer-group
carry contains both the input-history interval and the source-output future interval,
but its `EventRealtimePortStateRealization` described only the input requirement.
Input realizations now record the exact output-latency requirements and conversions
whose future events are present in their retained producer-group storage. Transition
planning uses one supplemental `EventRealtimePortStateTransfer` to seed that future
interval at cutover. Steady execution still merges only the callback-local source, so
ordinary calls do not duplicate already-retained future events. The compact-retention
inspection also now matches each
`RealtimePortStateRealization::retained_storage` to its own `NodeLayout` region; the
output and input roles intentionally use different compact carries.

Finally, a callback cannot write directly into a full persistent event ring because
`EventOutputPort` requires producer overflow telemetry. Raw-output storage costing now
includes the required callback-local sequence for the full-`NodeStorage` candidate.
This lets the final packed-stack check report the requested unavoidable-budget
diagnostic instead of failing earlier on a missing telemetry field. These source and
test corrections await collaborator compilation and the next full-suite run.

**Front 7 full-suite verification and adversarial completion audit (2026-10-22):**
the collaborator's next run compiled and passed all 572 tests. This verifies the
source corrections in both follow-ups above and closes their recorded blockers.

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

These tests add no implementation or semantic change. Collaborator verification of
the new tests remains pending. Front 7 remains source-complete at its current
dependency boundary. Normalized block replayability still waits for Front 2's
normalized batch operations and is not an unimplemented part of this dependency-ready
slice.

The first adversarial full-suite run passed 575 of 576 tests. The sole failure was in
the new `CompilerOwnedActivityStateMigratesAcrossCompatibleGenerations` test: its
expected authored `ActivityProbe::State::tick_calls` value incorrectly assumed that
the authored state migrated. This fixture initializes authored node state afresh. The
compiler-owned activity region migrates separately, as shown by the successor's
immediate `skip_block()` call. The assertion now expects zero successor tick calls and
one successor skip call. A collaborator rerun remains pending.

**Front 7 adversarial completion verification (2026-10-23):** the collaborator's
following full run passed all 576 tests. Front 7 is complete for every contract that
does not depend on Front 2. Its remaining normalized block-replay integration is part
of the Front 2 callback-normalization pass rather than an independently implementable
Front 7 slice.

**Front 7 dependency completion (2026-10-23):** Front 2 now supplies normalized
scalar and batched Tick operations, including one-lane replay of a batch-only Tick
callback. The collaborator's 592-test run verifies that replay path with the completed
Front 4 delivery path. The final Front 2 dependency is therefore satisfied and Front 7
is complete.

**Remaining-front dependency re-audit (2026-10-23):** with Fronts 1, 6, and 7 closed
at their stated boundaries, 13 numbered fronts remain (`2`-`5` and `8`-`16`), not 14.
The older summary below remains useful as an ownership graph, but later implementation
work has overtaken two of its status edges. The Front 4 Tick-time dynamic-binding
checkpoint is marked complete in
[`coverage_and_background_evaluation.md`](./coverage_and_background_evaluation.md),
and current source contains `TickInvocationWorkspace`,
`TickMaterializationSnapshot`, persisted sample/event playback, and missing-position
neutrality. Front 4 therefore needs a focused closure audit and status cleanup, not a
new prerequisite implementation pass. Front 5's producer reserves, pending queues,
capture disposition, transaction consumption, and persisted-state mailbox have also
landed. Front 5 remains open for generalized continuous-value capture/publication and
the separately recorded bulk-span performance work.

**Front 5 follow-up (2026-11-01):** the generalized continuous-value
capture/publication gap described above is complete and verified. The
repository-owner build succeeded, and the full suite passed all 661 tests. The
separately recorded bulk-span work remains Front 16 rather than an open Front 5
correctness dependency.

Fronts 2, 3, 4, 5, 6, 7, and 8 have now completed the correctness execution path. The
remaining execution-path order is:

1. The Front 16 measurement/baseline step required before structural optimization.
2. Front 12 scoped builder migration.
3. The remaining Front 16 optimizations after the correctness architecture and
   builder path are measurable together.

Front 2 reached source implementation on 2026-10-23. Full-suite verification remains
pending after its Front 4 background-delivery dependency. Any Front 2 verification
failure reopens the exact callback, ABI, scheduling, or lowering boundary that fails.

The re-audit's claim that Front 4 needs only a closure audit no longer holds.
Background-only Sequential sample and event inputs have a partial implementation, but
mixed Tick/background delivery and disconnected Random Access inputs remain rejected.
Front 4 therefore still needs an implementation pass.

**Post-verification update (2026-10-23):** the implementation pass described above is
complete. Fronts 2 and 4 passed the complete 592-test suite, and Front 7's normalized
block-replay dependency is satisfied. Eleven numbered fronts remain outside those
closed fronts, plus the bounded reopened Front 6 mixed-input transition case described
above. Complete that transition case before starting an unrelated front. Front 3 is
then the next dependency-ready correctness front in the execution-path order.

**Reopening update (2026-10-23):** the Front 6 case was traced to Front 4's playback
representation, which rebuilt background-fed history from the snapshot instead of
keeping the node-owned history. Front 4 was reopened for node-owned input timelines.
That work and its end-to-end fixtures passed the collaborator's full suite, closing
both Front 4 and the Front 6 case. Front 3 is the next dependency-ready correctness
front.

The control-plane order remains Front 9 before complete Front 10 and Front 13, then
Front 14 and Front 15 after their stated inputs exist. Front 10 may continue to use
opaque configuration source while Front 9 lands, but cannot complete typed replay
without Front 9. Front 11 remains independent and may be scheduled wherever package
build/cache cost becomes the highest practical impediment. This is a dependency order,
not a requirement to delay independent control-plane or Front 11 work.

## Front 8: application execution and system-audio integration

**Primary ownership:** make the new execution architecture the application's normal
runtime path.

**Status:** complete and verified by the repository owner's 667-test full-suite run on
2026-11-02.

This front owns:

- construction and lifetime of the `GraphExecutor` app module plus its internal
  `RealtimeGeneration`, `BackgroundExecutor`, and `AsyncCapacityManager`;
- one `ProjectGraph -> GraphExecutor` staging bridge after successful `GraphJit`;
- complete off-thread construction of one `ExecutionGeneration` containing both actor
  realizations, routes/endpoints, pre-sized work descriptors, migration data and all
  cutover resources before its pointer can become pending;
- realtime-authoritative pass-boundary cutover: final old-generation chain publication,
  allocation-free ordered cutover publication to background, then realtime swap;
- background completion of already-selected old-generation work, closed old-generation
  queue drain, and prepared migration before consuming new-generation queues;
- preservation of multiple ordered cutovers while background lags;
- realtime compiled-generation state migration and pass-boundary activation;
- audio callback routing through `GraphExecutor::activate_pending()` and
  `GraphExecutor::tick_block()`;
- `BackgroundExecutor` worker/evaluation lifecycle and independently pinned
  producer queues;
- `AsyncCapacityManager` provisioning/reclamation for producer-specific
  power-of-two blocks, with separate producer reserves/background pending queues and
  manager-owned allocation granularity;
- one background-to-capacity-manager released-block stream where practical;
- realtime-to-background produced-chain publication and a background-to-realtime
  latest-compatible-persisted-version mailbox;
- retired generation/snapshot/queue-block reclamation scheduling;
- executor/capacity-manager shutdown and application error propagation;
- stable logical system-audio device bindings;
- ordinary project graph input/output nodes using those bindings;
- silence/discard behavior when a persisted logical device cannot currently resolve;
- device-clock buffering/resampling boundaries without mutating project topology.

Automatic graph-node creation for every detected hardware device remains optional
convenience behavior, not a prerequisite for this front.

**Dependencies:** front 4 is the near-term execution prerequisite; enough of fronts 6
and 7 must be present before this becomes the sole production path.

**Front 8 application-entry decision (2026-11-01):** `ProjectGraph` keeps both child
edges. It invokes `GraphJit` once and then invokes `GraphExecutor` once. It plans each
compile from the last executable generation that `GraphExecutor` accepted. The
executor validates the predecessor, constructs the complete `ExecutionGeneration`,
and appends it to its ordered accepted chain. The false start that proposed two
`GraphExecutor` entries or moving `GraphJit` under `GraphExecutor` is preserved in
[`historical/front_8_replaceable_pending_transition_false_start_2026-11-01.md`](historical/front_8_replaceable_pending_transition_false_start_2026-11-01.md).

## Front 9: restricted configuration-expression language

**Primary ownership:** parse persisted/project-authored configuration source into owned
typed argument values without accepting arbitrary C++ execution.

The source is a type-directed argument list. The registered configuration signature
supplies the expected types. The language supports scalar values, arithmetic, pure
allowlisted functions, aggregates, registered containers, enum values, and semantic
references to existing project nodes. It does not support statements, declarations,
mutation, loops, arbitrary calls, or general C++ execution.

Enum values are bare identifiers. The expected enum type controls lookup. The Clang
package-introspection path must emit enum and aggregate metadata for package-defined
configuration types. The parser must not parse arbitrary C++ headers.

A stable project-node reference starts with a durable node-ID literal such as
`&550e8400-e29b-41d4-a716-446655440000`. Three postfix selectors have distinct roles:

- `.name` maps to `ProjectSymbolicNodeSelector` and searches only the direct symbolic
  nodes in the current subject scope.
- `[n]` maps to `ProjectSymbolicMemberSelector` and selects concrete symbolic member
  `n`.
- `#name` maps to `ProjectTiledChildSelector` and selects a named tiled child.

`ProjectSymbolicNodeSelector` must not search descendant subgraphs. A selected symbolic
node supplies the semantic route into its backing subgraph. `ProjectSubgraphSelector`
is not part of the intended semantic path. Configuration references and
`ProjectNodePortMatcher` must use one shared resolver with these rules.

The evaluator must use the registered configuration signature/type information to
produce the same owned typed argument tuples already consumed by `NodeInstances`.
Provider-generated operations may still be used for clone/destroy/equality/hash and
for safe construction of provider-defined value types; that does not require compiling
arbitrary user-authored C++.

The expression/value representation must also support durable node replacement.
An `on_message` handler supplies the successor definition and its complete typed
argument list. A leaf-node handler reads values that it preserves through `this`.
A class-module handler reads values that it preserves through the retained class
instance. Package code converts
the supplied successor arguments to one ordered JSON argument array before the
handler returns. The generated `ConfigurationExpressionTypeSchema` reads scalar,
aggregate-field, and sequence-element values. Node authors do not write a second
serializer for ordinary Front 9 values. `NodeInstances` later reconstructs the typed
arguments from that array and the successor definition's `RegisteredSignature`.

Lists and other structured argument values remain ordinary first-class values. A
handler can pass them as successor arguments when a registered definition uses them.

This front should expose a stable parsed/value representation that fronts 10 and 13 can
use for persistence and semantic replacement without duplicating parsers.

Project-node references separate parsed identity, project-state resolution, typed
materialization, and configured-node ownership. A cache keyed only by source and
definition version cannot reuse project-dependent resolution. If live reference
materialization crosses `BuilderSession` boundaries, that part depends on Front 12 and
must not use an unsafe retained graph handle.

**Implementation status (2026-11-02):** `ConfigurationExpression` parses complete
argument lists and retains their field/index structure. `ConfigurationExpressionTypeSchema`
is emitted from provider C++ by the Clang metadata plugin and package finalizer.
`evaluate_configuration_expression_list()` constructs scalar, enum, aggregate, and
`std::vector`/`std::array` values through provider callbacks. Fixed-sequence element
assignment also remains in provider code; the runtime does not infer an erased
`std::array` layout. `NodeInstances` passes those values through its existing typed
configured-node cache. Configuration
source now survives create/update RPCs, project replay, project save, instance lists,
and instance-change notifications.

`resolve_project_node_path()` now owns `.name`, `[n]`, and `#name` resolution for both
configuration references and `GraphConnections`. Direct-scope symbolic lookup is
set-valued. `TiledNodeBundle::channel_type` supplies named tiled children and is
preserved by configured-graph archive version 11. `ProjectSubgraphSelector` is removed
from the project path representation.

The remaining `ConfigurationExpressionTypeKind::node_reference` materialization is an
explicit Front 12 dependency. The evaluator retains and validates the stable reference,
but rejects conversion to `NodeRef` before provider invocation while
`NodeInstances::configure_cached()` uses an independent `BuilderSession`. Front 12 must
provide same-session construction and add project revision/semantic dependencies to
cache reuse. No unsafe cross-session handle or source-only reference cache is present.

**Can start independently:** yes.

Detailed direction:
[Configuration Expression Language Direction](./configuration_expression_language_direction.md),
[Node Definitions And Instances Direction](./node_definitions_and_instances_direction.md),
[Project Graph Application Architecture](./project_graph_application_architecture.md),
and [Project File Serialization Direction](./project_file_serialization_direction.md).

## Front 10: generalized project persistence and graph mutation APIs

**Primary ownership:** the durable desired project graph and transport-neutral mutation
surface.

**Implementation status (2026-11-02): complete and verified.** The collaborator's
full suite passed all 697 tests. `ProjectPersistence` now
normalizes all project node and connection commands before one
`ProjectReplaceGraphRequest`. Structured matcher paths, port/channel selectors,
sample channel types, and event types round-trip through project files and the
JSON-RPC adapters. `NodeInstances` and `GraphConnections` contribute their
durable desired records directly to save collection. The mutation wire surface
uses the definition-kind-agnostic `nodeInstances.*` names.

This front owns:

- stable project node IDs;
- definition ID plus restricted configuration-expression source;
- generalized node create/update/delete;
- complete `GraphConnections` persistence;
- structured `ProjectNodePortMatcher` persistence;
- connection create/update/delete;
- dangling matcher preservation;
- channel selector/type information;
- replay as one normalized project transaction;
- persistence collection from `NodeInstances` and `GraphConnections`;
- typed application requests/events for the same graph mutations;
- JSON-RPC adapters for those typed requests;
- richer/adversarial matcher-path coverage.

This front persists the expression source/AST/value request owned by front 9; it does
not own the expression parser or `NodeInstances` cache.

**Can start in parallel with front 9:** yes, using opaque source strings until the
restricted parser lands.

## Front 11: package artifact provenance and caching

**Primary ownership:** artifact ownership across built-in, common, and project-local
packages.

**Implementation status (2026-11-03): complete and verified.** The collaborator's
full build and test suite passed. `PackageProvenance` now travels from
`PackageDiscoveryRoot` through `IvPackageDeclaration`, `PackageBuildRequest`,
`PackageRevision`, `PackageDefinitions`, JSON-RPC, and the VS Code module view.
Overlapping roots emit one declaration with explicit ownership. CMake prebuilds the
staged built-in package into `IV_BUILTIN_PACKAGE_ARTIFACT_ROOT`; common packages use
the shared global cache; project-local packages use the containing project's
`build/iv`. Artifact signatures include package content and the relevant ABI,
toolchain, target, host-library, PCH, plugin, finalizer, JUCE, and package-build
template inputs.
See [Package Pipeline Application Architecture](./package_pipeline_architecture.md)
for the exact records, configuration keys, and paths.

**Accepted change (2026-11-20).** Common and project-local packages now use
the [managed writable build cache](./development_run.md#configure-the-build-cache).
The executable still owns its built-in package artifacts. This supersedes the
project-local destination in the November 3 status above.

This front owns:

- explicit package provenance;
- overlapping-root deduplication;
- executable-owned built-in compiled artifacts;
- build/install-time prebuilding;
- installed executable artifact/cache locations;
- correct invalidation keys;
- shared common-package cache ownership;
- project-local build/cache ownership;
- avoiding per-project recompilation of unchanged built-ins/common packages.

It should preserve the existing `PackageWatcher -> PackageJit -> PackageDefinitions ->
NodeDefinitions` responsibility split.

**Can start independently:** yes.

## Front 12: scoped `BuilderSession` / `SubgraphClosure`

**Primary ownership:** same-session scoped graph construction after the current
build/configuration path has been measured and optimized.

This front owns:

- one mutable `BuilderSession` with scoped builders/views;
- zero-copy same-session nesting;
- `SubgraphClosure`;
- stable scoped identities;
- prevention of stale/free builder captures;
- live-reference ownership migration;
- preserving direct frozen `ConfiguredGraph` import;
- equivalent cache-hit/cache-miss semantics.

This front remains deliberately gated until GraphJit plus the two executor modules have become the
normal path and the current builder/configuration path has been profiled.

**Measurement-baseline status (2026-11-05):** the Front 16 builder/configuration
baseline step that gates this front has a host-side benchmark,
`benchmark/iv_graph_configuration_benchmark.cpp` (target
`iv_graph_configuration_benchmark`). Its package definitions are host function
pointers, so it measures only `GraphBuilder`, `BuilderSession`,
`NodeInstances::configure_cached` lookup/miss work, `GraphBuilder::embed`, and root
`finish()`. Scenarios: direct builder operations, cold/warm nested registered-module
trees, a root miss over nested hits, uncacheable arguments at every depth, repeated
`GraphBuilder::subgraph` scopes, cold/warm stereo-tiled modules, and many warm
top-level instances. Each nested tree level is a distinct definition
(`iv.benchmark.tree.N` configures `iv.benchmark.tree.N-1`) because the
`ConfigurationStackEntry` and `begin_builder_module` cycle checks are keyed by
definition ID alone.

Baseline recorded by the repository owner on 2026-11-05 at the pre-Front-12 source
(release build, default shape: depth 3, fanout 3, 8 leaf pairs per module, 32
subgraphs, 64 instances, 1000 direct node pairs, 200 padding definitions, 30
repetitions after 3 warmups). Medians, microseconds:

| Scenario | Bundles | Module calls | Configure | Notes |
| --- | ---: | ---: | ---: | --- |
| `builder_direct` | 2002 | 0 | 2749 | `finish()` 50 |
| `tree_cold` | 2318 | 10 | 2563 | 10 misses, 30 same-batch hits |
| `tree_warm` | 2318 | 0 | 317 | one hit, one `embed` of the whole tree |
| `tree_parent_miss` | 2318 | 1 | 1713 | root miss over nested hits |
| `tree_uncached` | 2318 | 40 | 4271 | every module call misses |
| `subgraphs_cold` | 1608 | 1 | 1344 | |
| `tiled_cold` | 4634 | 11 | 4144 | |
| `tiled_warm` | 4634 | 0 | 655 | |
| `instances_warm` | 14657 | 0 | 3149 | 64 hits, 64 embeds |

Observations from this baseline (implementation status, source-derived):

- *Repeated subtree copying on nested misses.* A registered-module miss configures in
  a fresh `BuilderSession` S, runs the provider in a child session C, imports nested
  results into C with `GraphBuilder::embed`, copies C into S with
  `GraphBuilder::embed_child`, then copies S into the caller with `embed`. In
  `tree_parent_miss` the complete tree is copied three times; one complete copy costs
  about the `tree_warm` figure. A node at nesting depth d is copied about twice per
  enclosing miss level. Front 12's in-place finalization removes the per-level
  `embed_child` and caller-import copies; the cacheable-miss snapshot remains one copy
  per cacheable scope.
- *Quadratic per-node message-path bookkeeping within one session.*
  `iv_builder_append_node` calls `record_builder_node_message_path`, and
  `configure_concrete_node` calls `attach_builder_node_message_path`; both run a linear
  `find_if` over `BuilderSession::node_message_paths`, which gains one entry per
  concrete node. `builder_direct` therefore costs more per node than leaves placed
  through `NodeInstances`, whose leaves are each configured in a short-lived session.
  Because Front 12 constructs a whole project in one session, this table becomes a
  session-wide quadratic cost. Front 12 changes its representation to a table indexed
  by `NodeBundleHandle`, which is also truncated naturally by scope rollback.

**Status (2026-11-06): closed.** The repository owner's complete test suite passed
with the final change, throw-site stack capture, included, and the owner closed the
front. The implementation handoff record is preserved in
[historical/front_12_implementation_handoff_2026-11-06.md](./historical/front_12_implementation_handoff_2026-11-06.md).
It holds the milestones, decisions F12-1 to F12-14, friction records, and benchmark
tables.

Delivered representation (implementation status):

- *One session per configuration pass.* `GraphBuilder` and `SubgraphBuilder` are
  non-owning views of one `details::BuilderSession` plus a `details::BuilderScopeId`.
  Refs carry their session (`NodeRef::_session`, `SamplePortRef::session`,
  `EventPortRef::session`), so views of one session are compatible and other
  sessions are rejected. `GraphBuilderState` owns the LIFO `ScopeFrame` stack. Root
  and definition scopes own a symbolic-record namespace.
- *Registered invocations.* A cache miss constructs in place in the caller's
  session (`BuilderInvocation`). A cacheable, closed invocation is copied for
  reuse: `GraphBuilderMark` records its table sizes and
  `GraphBuilderState::snapshot_contents()` copies it. A hit imports through
  `GraphBuilderState::import_contents()` without a wrapper subgraph (F12-6). Symbolic
  records are qualified by the call's semantic path (F12-3). Constructibility,
  retainability, and cache-keyability are separate properties of an argument.
- *Subgraphs.* `SubgraphClosure` holds a frozen `ConfiguredGraph` (borrowed or
  shared) or a move-only callable. `GraphBuilder::subgraph(GraphBuilder&&)`
  finalizes a nested view in place (F12-8). `GraphBuilder::configured_graph()` is a
  non-destructive snapshot whose closedness is structural.
- *Project-node references.* A direct `NodeRef`/`TypedNodeRef` construction parameter
  is materialized against the root session in `NodeInstances::configure_and_embed()`.
  Requests are realized in reference order, and cycles are diagnosed.
- *Construction failure (F12-14).* There is no rollback. The first failure is
  recorded on the session, and `session_state()` refuses every later construction
  operation. Every exported session operation records what escapes it, and so do
  the boundaries that run authored code. Any failure fails the whole configuration
  pass: `ProjectGraph` keeps the previous generation and exposes
  `configuration_failure()`, and the desired revision is still committed. A failure
  diagnostic carries the stack from where the failure was thrown, through the
  `__cxa_throw` hook in `throw_site_hook.cpp` (`throw_site.h`).
- *Performance.* After F12-9, a pinned rerun of `iv_graph_configuration_benchmark`
  is faster than the pre-Front-12 baseline in every scenario. Examples:
  `instances_warm` 3149 → 1474 µs, `tree_cold` 2563 → 888 µs, `tree_uncached`
  4271 → 928 µs. Two optimization candidates found on the way are listed under
  Front 16.

Deferred by the human co-author (2026-11-06): F12-7, a `NodeRef` nested inside an
aggregate or container construction parameter. It waits until the project
configuration language is settled.

Front 9 must determine whether a project-node construction argument needs a live graph
handle across `BuilderSession` objects. If it does, this front owns the safe same-session
materialization path. Front 9 must retain the stable semantic reference until this path
exists.

_Status (2026-11-06): resolved for direct `NodeRef`/`TypedNodeRef` parameters by the
same-session materialization path above; nested parameters are the deferred F12-7._

## Front 13: source introspection and semantic node interaction

**Primary ownership:** the typed semantic event/control layer inside the backend.

This front owns:

- making source introspection mandatory package infrastructure where required;
- validation and stable identity for declared `State`/`TockState` fields;
- member-pointer-based declaration validation;
- typed node-message handler discovery;
- generated event serializers/deserializers and language-neutral event schemas;
- stable `NodeAddress` and selector semantics;
- leaf and module-node handlers;
- ordered one-way node-to-node event dispatch;
- graph-revision-safe semantic addressing;
- node-local replace/reconfigure operations;
- accepting the successor definition and its complete typed construction arguments
  from a replacement handler;
- converting those supplied arguments to durable Front 9 values before package-owned
  C++ objects can expire;
- interaction journaling/commit integration without exposing realtime storage to the
  public handler context.

A successful node-local replacement is durable canonical project state keyed by stable
`NodeAddress`. It stores the successor definition and complete structured configuration,
is reapplied by `NodeInstances` during every later reconstruction, and participates in
`ProjectPersistence` save/load. It is not a temporary overlay on one `ConfiguredGraph`,
and successive replacements replace the prior complete record rather than accumulating
configuration modifiers.

The replacement handler owns preservation of unchanged values. A leaf-node handler
can read them through `this`. A class-module handler can read them through `this`.
Front 13 does
not recover predecessor arguments from `ConfiguredNodeInstance`.

Front 9 supplies the durable value representation and reconstruction. Front 13 owns
typed successor argument submission, event semantics, and replacement
transactionality. It does not own the configuration grammar.

The live-observation and presentation telemetry API remains separate and unresolved.
Front 14 does not own it.

**Backend implementation status (2026-11-04): complete and verified.** The repository
owner's full 747-test suite passes. The source implements compiler-discovered leaf handlers,
compiler-discovered class-module handlers, stable `NodeAddress` dispatch, ordered send/replace
execution, one delivery per concrete node in one root interaction, complete typed
successor arguments, durable replacement records, reconstruction after later graph
builds, project save/load, and the serialized `nodeMessages.dispatch` transport. A
replace followed by a send to the successor at the same stable address is treated as
two different concrete nodes. A replacement of an ancestor similarly creates a new
concrete descendant world, while an unrelated replacement does not permit a second
delivery to an unchanged node.

**Class-module decision (2026-11-03):** a module that receives semantic messages is
registered with `IV_MODULE_CLASS`. Its constructor receives configuration arguments,
`build_graph(GraphBuilder&) const` creates its graph, and compiler-discovered public
const `on_message(ModuleMessageContext<Module>&, Event const&)` overloads receive
events. `ctx.ref<"local">()` maps an authored local name from `build_graph()` to its
compiler-generated `ProjectSymbolicNodeSelector`; `.member(n)` and
`.tiled_child<"name">()` append the existing selector types. The configured handler
retains the class instance and semantic selector map. It never retains a
builder-local `NodeRef` or `NodeBundleHandle`. `IV_MODULE` remains the handler-free
function form.

This makes both leaf and class-module handler sets package metadata. Each finalized
package emits a language-neutral `.node-events.json` schema beside its `.ivpkg.bc`
artifact. The sidecar maps registered leaf/module definition IDs to their supported
event types without exposing `NodeCodeKey`. `nodeMessages.getProtocol` combines the
event types retained by the accepted package revisions with the exact event types
supported by each active `NodeAddress` in the current `ProjectGraphGeneration`.
Its `projectGraphGeneration` and `definitionsGeneration` fields define the snapshot
lifetime.

The backend does not generate TypeScript, Vue components, or another frontend-language
API. A frontend adapter or supplementary plugin consumes the neutral package/runtime
schemas and owns its language-specific types, codecs, event factories, naming rules,
and imports. This permits the Vue frontend to be replaced by a C++/Vulkan frontend
without changing the semantic backend protocol. The neutral schema excludes
`NodeCodeKey`, LLVM symbols, function pointers, storage offsets, and other backend ABI
facts. The nominal ID plus definition fingerprint remains the event compatibility
identity; `displayName` is diagnostic only.

## Front 14: presentation and persistent manual controls

**Primary ownership:** semantic presentation definitions and user-controlled dynamic
inputs.

**Accepted scheduling simplification (2026-11-04):** Front 14 uses predictive
compilation, demand-driven activation, one current replacement request, and a
debounced return to constant specialization. It does not use a variant cache or a
generic execution path during compilation.

**Implementation status (2026-11-06): complete and verified.** The repository
owner's complete test suite has passed with Front 14 included; this record had
still said "awaiting a run" from 2026-11-04. The persistent manual-control and
GraphJit specialization portion is implemented. It includes stable `ManualControlId` resolution, project
persistence, socket RPC with server-owned client identities, disconnect cleanup,
participation through the existing Sequential combination callback, callback-wide
scrub interpolation, predictive/required compilation, stale-result rejection,
debounced constant specialization, and compatible code-only activation that retains
`NodeStorage`. The initial authored value surface supports scalar `Sample` Sequential
Tick inputs; this is an implementation limit rather than a general presentation
contract.

The presentation registration and selection portion is implemented and verified. `IV_NODE_PRESENTATION` records only
the target definition ID, a nominal presentation ID, and a diagnostic display name.
The package finalizer and loader preserve this record. `PackageRevision`,
`IvPackageInfo`, and socket RPC publish it without a frontend component name.

The VS Code frontend currently owns `NodePresentationRegistry`. The registry
intersects package descriptors with installed frontend providers and uses
`frameworkDefaultNodePresentationProvider` when no provider matches. The display mode
is one of `compact`, `nano`, `mini`, or `editable`. This describes the verified
2026-11-06 implementation, **not** the accepted 2026-11-12 destination. The
replacement Vue client will own component registration and selection by stable
node definition ID without backend `IV_NODE_PRESENTATION` descriptors. Removing the
old package/loader/RPC/frontend presentation path is outstanding work, not already
completed by Front 14. See
[node_presentation_and_manual_controls_direction.md](./node_presentation_and_manual_controls_direction.md).

**Status update (2026-11-12, Vue client stage 1, not yet built or tested):** the
source no longer contains `IV_NODE_PRESENTATION`, `PackageNodePresentation`,
`NodePresentationDescriptor`, the finalizer/loader table, the `PackageRevision` and
`IvPackageInfo` fields, the socket RPC `nodePresentations` record, or the VS Code
`NodePresentationRegistry`. The `intravenous.liveGraph` webview is a Vue application
with a frontend-owned registry. See
[Vue Client Implementation Stages](./vue_client_implementation_stages.md).

This front owns:

- frontend-owned presentation selection and guaranteed generic Vue presentation
  (supersedes Front 14's implemented backend `NodePresentation` records);
- global display modes;
- authored/scoped semantic rebinding;
- presentation lifetime independent of frontend component lifetime;
- persistent manual values;
- participation policy;
- manual values as Tick/ephemeral inputs;
- scrub-only interpolation;
- dynamic-input sets;
- predictive hover compilation without activation on hover;
- one active executable graph and one logically current replacement request;
- demand-driven dynamic activation after compilation;
- latest-request-wins scheduling and stale-result rejection;
- an explicit idle/debounce policy for return to constant specialization;
- compatible code-only activation with no state reconstruction.

Front 14 did not implement observation. The accepted output-first direction
uses supported reflected Tick `State` fields and registered continuous/event
output operations, minimal GraphJit live captures, and versioned sparse/persisted
Tock output queries. Tock `State` and input value observation are postponed.
The planned `Observations` application module reconciles Vue interest scopes and
batches results; it does not own GraphJit generations or Vue components. These
contracts are specified in
[Vue Output Observation And Query Direction](./vue_output_observation_direction.md).
The concrete transport and callback interfaces remain future work driven by Vue,
not new speculative Front 14 routes or authored node callbacks.
Front 14 also does not add a cache of old control specializations. The prior policy is
preserved in
[historical documentation](./historical/front_14_manual_control_jit_policy_before_demand_activation_2026-11-04.md).

Compilation below approximately 200 ms is a target from an early proof of concept. It
is not a guaranteed latency. Front 16 can add reuse or more scheduling machinery after
measurements show a benefit.

**Dependencies:** stable `NodeAddress` and selector semantics from Front 13, revision
continuity from Front 6, durable project mutations from Front 10, and graph activation
from Front 8. Front 12 can improve later scoped construction but does not block Front
14.

### Direct cable first input resolution

**Implementation friction (2026-11-24, unresolved).** The accepted
[input override rule](node_presentation_and_manual_controls_direction.md#input-override-rule)
requires an independently wired symbolic input and a coverage-dependent
choice at each concrete input. The initial assumption was that the existing
manual fallback and module-input resolution could express both operations.

`sample_inputs_for_cursor()` and `GraphBuilderState::connect_sample_sources()`
now retain the selected symbolic input in
`ConfiguredSampleConnection::target_symbolic_node` alongside the physical
`target_channels`. `configure_manual_controls()` records the corresponding
`ConfiguredManualControl::input_symbolic_node`. `GraphJit::Impl::compile_impl()`
still selects one control per physical input. Retaining several controls in that
loop alone would still leave project cables in one set of contributions at the
concrete receiver.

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

`resolve_module_inputs()` provides an independently scheduled Sequential
input for a package boundary. At the concrete receiver, `SampleConnectionPlan`
and `stage_sample_timelines()` combine one set of contributions.
`BackgroundEvaluationCallFrame::observe_sequential_sample_input()` likewise
uses one binding and one fallback value. A compiler-generated selector that
copies both groups into its own dense timelines would introduce additional
history storage and staging. A selector that uses its own generic combiner
could change the concrete node's `combine_values` semantics. The existing
Coverage manual producer can fill gaps with a scalar. Using it to replace
Regions with dense values would lose their multiplicity and overlaps.

With the destination recorded, the next dependency is preserving separate
project contributions through connection analysis. The owner approved retaining
direct and symbolic contributions in distinct groups in the receiver's
connection plan. Realtime staging, background replay, and observations
would use that plan with the receiver's combiner. Coverage planning would
expose only the selected Regions at each position. The compiler should
fold the choice where coverage or the absence of a group is known so an
ordinary input with a single group continues to use its normal binding.

The remaining implementation order is Fronts 3/4/7 coverage-aware input
planning and execution, then Front 14 gesture wiring and observation.
The execution regression should cover direct cable on,
known gap, unknown coverage, covered zero, and local gestures at both
inputs. It should check the values delivered to Tick and observed through
background replay, and check Region overlap at a Coverage receiver. The
explicit additive participation policy for settled controls remains in use.

## Front 15: RPC route layer and multi-client project session server

**Primary ownership:** transport/session infrastructure around typed application APIs.

This front owns:

- replacing hard-coded socket dispatch with a route/event registry where still needed;
- multiple simultaneous clients;
- per-client outbound queues/backpressure;
- ordered mutation execution;
- snapshots and monotonically increasing project revisions;
- subscription/replay;
- expected-revision mutation requests;
- reconnect/resynchronization;
- local server discovery/election;
- transport-independent endpoint semantics;
- client identities/capabilities;
- optional remote-audio lease/WebRTC relay work.

This front consumes project mutations from front 10 and semantic node events from front
13. It should not invent domain-specific graph semantics in the transport layer.

Implementation status (2026-11-04): the core project-session work is complete in
source and verified. The repository owner's complete C++ build passed all 747 tests.
The VS Code client typecheck and npm tests also pass.
`SocketRpcRouteRegistry` owns route metadata and typed event dispatch.
`SocketRpcServer` owns multiple clients, bounded per-client output queues, ordered
commands and notifications, revisions, expected-revision rejection, replay, topic
subscriptions, snapshots, local Unix-socket election, and local capabilities. The VS
Code client discovers or starts the project session, reconnects with replay or a
snapshot, and does not stop the server when the client exits.

`ProjectPersistence::snapshot()` supplies the durable project records in a session
snapshot. The route also reads the current package, node-instance, audio-device,
autosave, and node-message records through their typed application events. The
inherited `--rpc-fd` path remains as a trusted compatibility and test transport.

The C++ session-server tests cover multiple clients, ordered revision publication,
stale-mutation rejection, topic-filtered replay, bounded-output backpressure, local
authentication/election, and complete `session.snapshot` aggregation through the
typed application events.

The optional remote-audio lease and WebRTC relay remain unimplemented. This optional
media work does not block completion of the core multi-client session server.

## Front 16: measurement-driven optimization and optional PGO

**Follow-up implementation checkpoint (2026-11-14): idle manual-control polling.**
`GraphExecutor` now prepares a compact dynamic-target list with each realtime-code
variant and publishes both together. Settled variants avoid the prior scan over
all structural manual-control bindings. Previous code/list owners are retired at
activation and reclaimed on the control path. Source and regressions are written;
owner build/test verification and measurements remain pending.
`iv_manual_control_polling_benchmark` isolates the removed idle scan on a no-DSP
executor graph, alternating compact and emulated-legacy trials. Run it after the
normal build and retain its TSV output under `build-release/`. This is a component
measurement, not a claim about total DSP callback improvement. Detailed procedure
and the related disconnected-input cutover fix are recorded in
[the Vue client implementation checkpoints](vue_client_implementation_stages.md).

**Primary ownership:** optimization after the correctness architecture is stable.

**Priority target (human co-author, 2026-11-06): edit-to-activation latency.** A
user edit to the authored project graph should take at most 0.2 s, and preferably
less, from the edit to the executor accepting the recompiled generation. Edits here
mean node instances, connections, and configuration. Package compilation is
excluded. This target comes before the other Front 16 categories.

**Principle (human co-author, 2026-11-07): edit-invariant work is done before the
compilation starts.** Anything that a graph edit cannot invalidate must already be
computed by the time a `GraphJit` compilation is launched. For each per-compilation
cost, ask what it depends on:
- Work that depends only on a package revision belongs in the package build
  (`iv_package_finalize`).
- Work that depends on a node type and its realization is computed once and reused
  across generations.
- Only work that depends on the edited graph stays in the compilation.

A cache filled lazily by the first compilation that needs it does not meet this
principle, because that compilation pays the cost.

**Remaining implementation order (human co-author, 2026-11-10):**

1. Make `iv_edit_latency_benchmark` report package discovery, build, and watcher
   service failures immediately, then record a current size-64 baseline for
   `voices`, `chain`, `mixed`, and `feedback`. **Complete 2026-11-10.**
2. Replace the per-edit generated LLVM root with precompiled root execution that
   consumes immutable graph-dependent data. Keep graph-specific compilation only
   for measured, profitable fused operations, cached by content. **Implemented
   2026-11-10 for the realtime root; all tests pass (repository owner,
   2026-11-10).** See "Precompiled realtime root" below.
3. Measure edit-to-activation latency and realtime Tick cost after that change.
   **Measured 2026-11-10;** see "Size-64 measurement after the precompiled
   realtime root" below.
4. Resolve or explicitly assign the remaining sample/event transition-planning
   cleanup recorded below.
5. Select any further optimization candidate only from the new measurements.
6. **Cold multi-package package build (added by the repository owner,
   2026-11-13).** Opening `projects/simple_sine` builds its 7 IV packages in
   22.7 s cold (observed 2026-11-13; warm, the same refresh takes about 0.9 s).
   Copy its packages into a benchmark fixture and add a cold multi-package case
   beside `benchmark/iv_module_build_benchmark.cpp`, reporting per package the
   phases the build already times (CMake configure, Ninja build, package
   finalize, ORC load, definition configuration) for a cold and a warm cache,
   to find where the cold time goes before optimizing it.

**Investigate packed-stack search (implementation observation, 2026-11-29).**
`fit_realtime_stack()` tests each candidate against the packed byte budget
and uses increasing stack weight and a binary search to find a fitting
layout. The first-fit packer can use more total bytes after an individual
request shrinks. Measure actual Sample and Event trials to see whether
layouts cross the budget in both directions as the weight changes and
whether the search misses a useful candidate. That evidence can guide a
change to trial selection or packing policy. The semantic refactor
preserves the current policy.
[Isolated packing counterexample](runtime_responsibility_audit.md#stack-budget-retries)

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

**Size-64 measurement after the precompiled realtime root (repository owner,
2026-11-10).** All generations were accepted. As in the baseline above, each range
spans the five edit-kind medians, with five iterations per edit kind, and package
builds are excluded. The block period is 5,333 µs.

| Shape | Edit wall (baseline) | Edit wall | Lowering plan | Optimize | Code generation | Tick mean (baseline) | Tick mean |
|---|---:|---:|---:|---:|---:|---:|---:|
| `chain` | 91-93 ms | 3.80-3.90 ms | 1.49-1.54 ms | 0.33-0.34 ms | 1.01-1.08 ms | 638-656 µs | 641-697 µs |
| `voices` | 390-402 ms | 9.20-10.14 ms | 5.26-5.54 ms | 0.36-0.37 ms | 1.18-1.27 ms | 944-960 µs | 965-1,006 µs |
| `mixed` | 620-667 ms | 15.32-16.34 ms | 9.92-10.44 ms | 0.39 ms | 1.26-1.44 ms | 1,577-1,619 µs | 1,572-1,607 µs |
| `feedback` | 1,591-1,618 ms | 18.43-18.85 ms | 11.50-11.66 ms | 0.37-0.39 ms | 1.27-1.31 ms | 1,948-1,991 µs | 3,319-3,342 µs |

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

**Selected next optimization feature (human co-author clarification,
2026-11-10): graph-specific value specialization.** The precompiled
`execute_realtime_root()` remains the graph-dependent sequencing and storage layer.
GraphJit must also produce optimized realtime code for selected graph regions. Its
planner propagates proven immutable continuous values, including settled manual
controls, through the graph. Those values enter the selected LLVM code as constants,
and LLVM then inlines and removes arithmetic, branches, and node work made unnecessary
by those constants. Active manual controls use the exact `dynamic_inputs` variant
specified in `graph_jit_direction.md`; idle controls return to constant-specialized
code.

This is not a replacement of the generic path described under "Value specialization
over immutable temporal data." The generic package callbacks remain the correctness
path when no specialization is valid. It is also not permission to compile a complete
project root after every edit. Separate specialization cones are compiled independently
and cached by their actual code inputs. The first implementation must establish the
planner's immutable-value propagation and one selected cone end to end. The `feedback`
benchmark's one-sample
`ExecutionRegionPlan` is the first measured fusion candidate because it also removes
the remaining per-slice interpreter boundary. The implementation must measure its
compile time, cache reuse, and Tick improvement before choosing the general region
size.

**First slice: callback elision for `static_sample_value` producers
(implementation status, 2026-11-10; collaborator build and test run pending).**
This slice establishes the planner's first immutable-value source. It compiles no
specialized code yet.
- *Implemented.* `build_lowering_plan()` lists every concrete primitive whose
  `ConfiguredNodeBundleView::static_sample_value` is set. Only `iv::Constant` sets
  it. The node must be stateless, with no inputs and one ephemeral scalar `Sample`
  Tick output.
  - Connection analysis accepts a candidate only when its output has realtime
    consumers and no background consumer, and records it in
    `SchedulePlan::callback_elided` before `build_schedule()` runs. The producer
    therefore gets no execution position, no region, and no
    `PrimitiveExecutionStep`.
  - `plan_sample_ports()` turns its producer group into a
    `SampleConstantProducerRequest`. `build_sample_storage_plan()` then gives the
    group an immutable `SampleRepresentationPlan::constant_value`. The
    Constant node stays in `ConfiguredGraph`, the declarations, the configuration
    data, and `NodeLayout`; only its Tick execution is absent.
  - An operation that would have been anchored to the producer's position is
    anchored to its first consumer instead. That covers the group's live
    interval, a materialization before its first reader, a composition whose
    sources are all elided, and a transition-root suffix copy (in
    `specialize_transition_plan()`).
  - Consumers see an immutable-constant input. Their activity plans therefore
    mark the input `static_constant`, and a changed value carries the old value
    across a cutover through the existing `transition_only_storage` path.
- *Defects corrected in review (2026-11-10).*
  - `plan_latency_compensation()` gave an elided producer no output path latency,
    so every consumer failed with "latency compensation encountered a source
    before its producer". The producer now has its internal latency.
  - `live_interval_for_sample_group()` started an elided group at whichever
    consumer it visited first. It now starts at the earliest consumer.
  - A feed-forward composition whose sources are all elided was anchored after
    position 0, which can follow its consumer. It now runs before its consumer.
  - `plan_sample_ports()` and the event stack-lifetime pass both required an
    execution position for every Tick primitive. Both now skip an elided one.
  - `plan_sample_groups()` forced block materialization whenever an elided
    source fed a sliced consumer. Immutable storage serves any window, so it no
    longer does.
  - The first collaborator run (852 tests, 3 failures) found two more. First, the
    eligibility check in `build_lowering_plan()` required
    `ResolvedContinuousPortRealization::size == 1`. A scalar value type always
    resolves `size` to nullopt, so every Constant was rejected with "requires one
    ephemeral scalar Sample Tick output". The check now rejects any resolved
    `size`. Second, `BackgroundConsumerKeepsStaticProducerCallbackScheduled`
    read an ephemeral, non-replayable `MonoSource` through a Region input, which
    connection analysis correctly rejects ("explicit recorder is required"). The
    test now uses `ReplayableSource` read by the Coverage input of
    `BackgroundSink`, so its background delivery is
    `replayed_tick_to_random_access`.
  - The second run (852 tests, 2 failures) reached `build_execution_plan()`. Its
    event-output reset loop required an execution step for every Tick primitive
    and failed with "event output is absent from the execution schedule". It now
    skips a primitive with `PrimitiveSamplePortPlan::tick_callback_elided` set,
    after checking that the primitive has no event output. Activity planning
    likewise gives such a primitive no `PrimitiveActivityPlan`, so a Constant
    given a TTL is not tracked for a callback that never runs.
  - The third run (852 tests, 1 failure) reached the cutover. A reader whose
    Constant changed value has an `immutable_constant` successor realization,
    for which `select_sample_inherited_state_realization()` selects
    `transition_only_storage`. The suffix planner in
    `realize_realtime_port_state_transition_storage()` and
    `specialize_transition_plan()` accepted only direct, materialized and
    composed successors. Both now accept an immutable successor. The private
    suffix ring holds the current callback window plus the retained suffix; this
    also covers a disconnected immutable input, whose steady representation
    needs no history storage. The mirror copies the immutable value into the
    suffix before the reader's step through the first-consumer anchor.
  - A first correction incorrectly required
    `SampleRealtimePortStateStorageView::producer`. A Constant routed through a
    module boundary and a disconnected input default are both valid immutable
    representations but need not be the canonical representation of a named
    leaf output. This rejected all feedback benchmark edits. The suffix now
    validates the immutable storage and its `constant_value` directly.
  - Callback elision does not alter fresh-position semantics. Transition
    transfer still initializes positions the source had not authored with the
    input's normal fresh value. The mirror supplies the immutable value from the
    cutover onward. Earlier text that claimed a Constant had existed before its
    node was introduced was an implementation mistake, not a design decision,
    and was removed.
  - `PrimitiveActivityPlan::continuous_inputs[].static_constant` is derived from
    the steady plan's input bindings. During a transition, an immutable input's
    suffix can expose an old value followed by the new value. The transition
    copy now marks that input `changed_during_transition`; activity keeps the
    primitive awake for the transition without adding remembered-value storage
    to the steady plan.
- *Tests.* `GraphJitConnectionPlan.ConstantProducerUsesImmutableStorageAcrossInputHistory`
  and `BackgroundConsumerKeepsStaticProducerCallbackScheduled` cover planning.
  `GraphJitRuntimeFixture.ConstantProducerOutputIsImmutableStorage` and
  `ChangedConstantKeepsItsOldValuesInReaderHistory` cover execution and the
  cutover, through `iv.test.graph_jit.state_context.constant`.
  `RealtimePortStateTransition.RealizesChangedImmutableInputWithoutCanonicalProducerIdentity`
  covers the transition-storage rule without a canonical producer ID.
- *Next.* Optimizer-visible code for one selected cone, beginning with the
  `feedback` benchmark's one-sample `ExecutionRegionPlan`, as selected above.

**Accepted audio-thread optimization order (human co-author, 2026-11-11).**
This order supersedes only the immediate sequencing in the preceding *Next*
entry. Graph-specific value specialization remains the destination described
there and appears as items 4 and 5 below.
The following order keeps the graph-specific specialization destination visible
while first removing execution costs that do not require a new LLVM compilation
unit:

1. Batch mutually ready cyclic `SccRegionPlan` values. Corresponding
   `PrimitiveExecutionStep` values from independent, compatible cyclic regions
   run through the existing native batch callbacks. Execution positions and
   transient storage lifetimes are planned in that batch order; batching is not
   applied after storage placement.
2. Replace `initial_callback_batch_lane_limit` with a lane count derived from a
   planned storage budget. The fixed value of eight is an initial guard, not the
   intended cost model.
3. Prepare and retain stable root-call binding and scratch data that does not
   depend on the current callback window. A root call then updates only values
   that actually vary for that call.
4. Add asynchronously compiled, content-addressed specializations for selected
   `ExecutionRegionPlan` values. Cache reuse must keep a graph edit from
   recompiling an unchanged region, and the generic package callback path stays
   available until a specialization is ready.
5. Extend immutable-value propagation from the existing
   `static_sample_value` source through larger selected graph regions. Settled
   manual controls and other proven immutable values become LLVM constants;
   `dynamic_inputs` remains the explicit variant used while a control is being
   manipulated.

The first item is active. Its implementation must preserve the schedule's ready
frontier, assign execution positions in cyclic batch phase order, and make the
sample and event storage planners see the resulting overlapping callback
lifetimes. If storage or callback compatibility prevents a native batch, the
planner must retain scalar cyclic-region execution. Direct bundle-to-primitive
lookup and retained callback-batch-class buckets are supporting planner work;
they may reduce reload time but do not replace any item above.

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

The repository owner's size-64 rerun after this change kept edit latency well
below the 200 ms target. The five edit-kind medians were 3.02-3.17 ms for
`chain`, 8.28-8.93 ms for `voices`, 13.81-14.65 ms for `mixed`, and
16.03-17.27 ms for `feedback`. Their corresponding Tick means were
657-668 us, 842-848 us, 1,459-1,484 us, and 2,674-2,711 us. Cyclic batching
therefore recovered only part of the `feedback` cost; it did not make reload
latency worse enough to threaten the target. The next action is measurement,
not another scheduler change.

*Fine-grained runtime measurement (implementation status, 2026-11-11; build and
profiling run pending).* `iv_edit_latency_benchmark` already reports the complete
`GraphExecutor::tick_block()` duration and the compilation phase durations. It
does not time `execute_realtime_root()`, its step batching and invocation
preparation, or native package callbacks separately. Timers inside those
functions would run at the one-sample feedback frequency and would perturb the
cost being investigated.

The selected measurement is Linux `perf` sampling plus native disassembly:

- `--profile-seconds N` makes `iv_edit_latency_benchmark` activate its initial
  graph and hold that one graph steady for `N` seconds, without applying the edit
  sequence.
- `IV_ORC_PERF_JITDUMP=1` installs LLVM's `PerfSupportPlugin` in both the package
  `LLJIT` and project `LLJIT`. The ordinary path installs no plugin and performs
  no profiling I/O. A profiling run can therefore name both the application
  functions, such as `execute_realtime_root()`, and the ORC-generated package or
  project functions.
  - *Correction (2026-11-11).* The first two profiles left every ORC function
    unnamed (41% and 49% of performance-core samples) and printed
    "PerfState not initialized". LLVM's target-process jitdump state is one
    per process, but each `PerfSupportPlugin` starts it on construction, ends
    it on destruction, and numbers its code records from zero. The project
    JIT's plugin therefore reopened the dump after the package JIT had written
    its records, any destroyed plugin stopped the dump for every JIT, and the
    two plugins' code indices collided in `perf inject`'s extracted objects.
    `enable_orc_perf_support_if_requested()` now adds one process-lifetime
    plugin, `process_orc_perf_plugin()`, to every IV `LLJIT`. Its own
    never-destroyed `ExecutionSession` supplies the in-process executor the
    plugin uses for start and end.
- `benchmark/scripts/profile_edit_benchmark.sh` records user-space cycles and call stacks,
  injects the JIT records, and writes an interactive `perf.jit.data` file plus a
  text report under a new `build-release/iv-perf-*` directory.

The first profile is `feedback`, size 64. Its result decides whether the next
change should reduce `prepare_invocation()` and batch-lane construction, change
another measured root operation, or proceed directly to the selected
content-addressed region specialization. A source-level guess does not select
that change.

*Measured priority adjustment (accepted by the human co-author, 2026-11-11).*
The first size-64 `feedback` profile recorded 18,000 performance-core samples
with no lost samples. Exclusive costs were 11.80% in `sample_carry()`, 5.22% in
`run_operations()`, 5.05% in `compose_samples()`, 4.77% in
`prepare_invocation()`, and 2.67% in `execute_realtime_root()`. The authored
node math accounted for another 7.87% in `tanf()` and 7.15% in `powf()`.

Inspection found that `plan_execution()` assigns every
`SampleCarryOperationPlan` restore and commit to a
`PrimitiveExecutionStep`. A cyclic `ExecutionRegionPlan` whose
`maximum_block_size` is one consequently restores and commits the compact
persistent tail once per sample. The compact tail exists to cross complete root
calls; the transient working ring already carries values between the region's
slices inside one root call. This is remaining stable-root work, not region
specialization.

The active dependency order is therefore:

1. Keep the completed mutually-ready cyclic-region batching.
2. When a sample carry's restore and commit steps belong to the same cyclic
   `ExecutionRegionPlan`, schedule its restore before the complete region and
   its commit after the complete region. Retain step-local scheduling for any
   carry that does not meet that exact condition.
3. Re-run the size-64 `feedback` profile. This measures the carry change before
   another execution mechanism changes the sample distribution.
4. Add the content-addressed `ExecutionRegionPlan` specialization selected
   above.
5. Add planner-level immutable-value propagation through specialized regions,
   while retaining the existing `dynamic_inputs` interaction variant. Binding
   an input to constant storage supplies information to this pass. It does not
   replace the pass.
6. Replace `initial_callback_batch_lane_limit` with the
   planned-storage-budget lane count from the earlier order.

The earlier order and the performance assumption it used are preserved in
[Front 16 Region Specialization Before The First Profile Correction](historical/front_16_region_specialization_before_first_profile_correction_2026-11-11.md).

The earlier stable binding-template work has already completed the original
step 3 for port bindings and invocation scratch. Step 2 above completes the
same objective for compact sample carries. It is expected to reduce both the
direct `sample_carry()` cost and the `run_operations()` dispatch surrounding
one-sample SCC slices without adding LLVM compilation work or changing reload
latency materially.

Step 2 implementation status (2026-11-11; build and test run pending):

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

Step 3 result (repository owner's size-64 `feedback` profile, 2026-11-11):
the steady Tick mean fell to 2,228 us, from 2,674-2,711 us after cyclic
batching. Performance-core cycles over the same profile window fell from
77.8 G to 62.9 G (-19%). `sample_carry()` fell from 11.80% (about 9.2 G cycles)
to 0.16% (about 0.1 G), `run_operations()` from 5.22% (4.1 G) to 2.17% (1.4 G),
and `memmove` from 2.18% (1.7 G) to 1.22% (0.8 G). The remaining Tick mean is
about 12-14% above the generated-root baseline of 1,948-1,991 us. ORC-generated
package code, about 49% of samples, was still unnamed in this profile; see the
correction to the measurement entry above. The largest named costs were
`tanf()` 9.63%, `powf()` 8.96%, `compose_samples()` 5.87%,
`prepare_invocation()` 5.86%, and `execute_realtime_root()` 2.67%.

Symbolized attribution (repository owner's rerun with the process-wide perf
plugin, 2026-11-11; steady Tick mean 2,208 us). The "PerfState" errors are gone,
but 48.4% of performance-core samples remained unnamed. All of them lie in the
builtin package's precompiled node-code object (`*.ivpkg.bc.node-code.o`,
added with `LLJIT::addObjectFile()`). Its node functions are local symbols, and
LLVM's `PerfSupportPlugin` recorded only the object's two global symbols,
`iv_package_node_code_records` and `iv_package_node_code_retained_globals`.
Placing the object at the recorded address of the first of these maps every
unnamed sample to one of its local functions:

| Share | Code |
|---|---|
| 13.40% | `SimpleIirLowPass::tick()` |
| 9.80% + 9.43% | `tanf()` + `powf()`, called by that `tick()` |
| 7.54% | `SawOscillator::tick()` |
| 7.24% | `ContinuousInputPort<Sample>::get()`, not inlined |
| 4.25% + 2.92% + 1.18% | `tick_node_block<>` for the low-pass, subtract, and saw |
| 4.15% | subtract `BinaryOpNode::tick()` |
| 3.47% | `FractionalGlobalIndexRange::try_project_onto_lattice()` |
| 2.52% + 1.73% | `ContinuousOutputPort<Sample>::value()` + `get()` |
| 16.8% | root interpreter: `compose_samples()`, `prepare_invocation()`, `execute_realtime_root()`, `run_operations()`, `memmove` |

The `feedback` low-pass cutoff is an `iv::Constant`. The generic callback still
evaluates `powf()` and `tanf()` from that cutoff on every sample: about 33% of
the cycles, with the low-pass `tick()`. Generic per-sample port access and
`tick_node_block<>` wrappers take about 23% more. Region specialization targets
the callback and port-access overhead. Planner-level immutable-value
propagation is separate work that must remove calculations made unnecessary by
settled values. A wider native batch changes only the dispatch part of the
16.8% root interpreter cost.

*Measurement gap.* A future profile of package node code needs the same
object-symbol mapping until perf records name the node-code object's local
functions.

**Reordered optimization sequence (accepted by the human co-author,
2026-11-11).** The symbolized attribution above places the bottleneck in generic
node code. The `ExecutionRegionPlan` specialization and immutable-value
propagation (items 4 and 5 of the active order) therefore come before the
storage-budget-derived lane count (item 6), which follows them.

*First-slice compilation timing (human co-author decision, 2026-11-11).* The
accepted order described the region specializations as asynchronously compiled;
`graph_jit_direction.md` ("Synchronous compilation is the intended contract")
requires measuring before committing to asynchronous compilation. The first
slice compiles a region specialization that is not yet cached synchronously,
inside the edit's GraphJit compilation. A cached specialization adds no LLVM
work. The asynchronous path, with generic code running until a specialization
is ready, is added only if the measured cost of a cache miss threatens the
200 ms edit-to-activation target.

*Region specialization, first slice (implementation status, 2026-11-11; full
test suite passed).* A region specialization is optimized native code for one
complete sliced invocation of a cyclic `ExecutionRegionPlan`
(`graph_jit/region_specialization.h`).
- *Selection.* `RootPlanBuilder::plan_region_specialization()` builds a
  `RegionSpecializationRequest` for a cyclic region when no step captures its
  outputs, and no primitive has a Tick slot, manual control, event port,
  activity plan, or Random Access input. Every Sequential binding must be at
  pace 0. Otherwise it returns the reason, which `GraphJitCompileTimings` counts
  as a skip and the edit timing log prints. A step's own storage operations
  (materializations, compositions, feedback writes, step-local carries) run
  through `run_specialized_step_operations()`, the interpreter's
  `run_operations()`, before and after each slice of the step. The specialization calls each node's
  scalar `tick_block`, which every Tick node has. A node whose author wrote only
  `tick_block_batch()` is therefore specialized too: `NodeCompilerRecord`
  cannot tell it apart, because `block_input_access` covers every block form.
  Whether such a node should keep cross-region native batching instead is a
  cost-model question for later measurement. The region's own operations, now
  including its compact sample carries, stay with the interpreter around the
  specialization.
- *Code.* `emit_region_specialization()` emits one function per request. Once
  per root call it builds a private copy of each step's bindings and
  `ReflectedNodeTickContext`: binding constants from the binding template,
  storage pointers from the prepared context in the root scratch. Those copies
  use one reusable region-specialization workspace in the root scratch, not
  an unplanned generated-function stack allocation. It then runs
  the slices, writing each begin index and calling every step's `tick_block`.
  GraphJit links those `tick_block` definitions from the revision's finalized
  bitcode, found through its `iv_node_types` records. It makes the module's
  package code internal and always inlined, and optimizes it with the project
  pipeline.
- *Immutable values.* An input whose every channel reads one `constant_value`
  representation becomes a one-value LLVM constant ring when the node has no
  block input access and the input has no history. This covers the `feedback`
  low-pass cutoff. Other immutable inputs keep their runtime binding.
- *Cache.* `region_specialization_key()` holds the decoded field values the
  code depends on: node code identity and bitcode path, binding constants,
  immutable values, begin-index layout, and quantum. Regions with equal keys
  share one compiled function. An entry lives while some `RealtimeRootPlan`
  uses it, so an edit finds every specialization that the active generation
  holds. Expired specialization keys are removed on the next compilation.
  Each revision's bitcode is read, and its `tick_block` table built, once per
  bitcode path while an accepted `PackageRevision` for that artifact remains
  alive. Expired package-bitcode entries are removed too.
- *Audit correction (2026-11-11; build and tests pending).* Finalized package
  bitcode also contains definitions for the package's retained globals. The
  first implementation linked private copies into a specialization. Ordinary
  GraphJit configuration relocation instead points at
  `PackageRevision::node_code_retained_globals`; code that compared such a
  pointer with the corresponding package global could therefore observe two
  different objects. The specializer now reads
  `iv_package_retained_globals`, replaces each usable definition with an
  absolute import of the accepted node-code address, and pins that revision.
  These addresses are part of `region_specialization_key()`, so code from an
  obsolete accepted package generation is not reused for a new generation at
  different addresses. Selected `tick_block` definitions also receive unique
  symbols before packages are linked, while every other package definition is
  internalized. Two packages with the same C++ symbol name can no longer make
  one region call the other package's callback. The metadata reader and linker
  explicitly materialize the lazily loaded `iv_node_types` records,
  `iv_package_retained_globals` accessor and table, selected `tick_block`
  definitions, and selected retained-global definitions before inspecting
  them. Their correctness no longer depends on incidental LLVM lazy-loader
  state. The specialized feedback test now compares a relocated
  retained-global pointer with the package global, in addition to comparing
  the interpreter's sample results.
- *Execution.* `execute_realtime_root()` runs a specialized region's code in
  place of its slice loop. A cyclic ready group then runs its regions one at a
  time; a group with some unspecialized regions runs those through
  `run_region_slices()`. Only the steady root is specialized. The transition
  root keeps the interpreter.
- *Failure.* A compilation failure leaves that region on the interpreter.
  `GraphJitCompileTimings` counts compiled, reused, and failed specializations
  with their compile time, and the first failure message. The edit timing log
  prints them. Equal regions reuse the first failed result within that GraphJit
  compilation instead of repeating the same failed LLVM compile. A later graph
  compilation makes one fresh attempt.
- *First measurement (repository owner, 2026-11-11).* All tests passed. The
  `feedback` profile's steady Tick was 2,172 us, against 2,208 us before, and
  the edit timing log printed no specialization: every `feedback` region was
  rejected before the provider, which then reported no reason. Skip reasons are
  now reported, and steps with their own storage operations are now
  specialized; the next run shows which reason, if any, remains.
- *Switch.* `GraphJitConfig::specialize_regions` turns compilation off for
  comparisons. `CyclicRegionSpecializationMatchesInterpreterAndIsReused`
  compares both paths across three root calls and checks cache reuse and
  recompilation for a changed Constant value.
- *Not yet covered.* Settled manual controls, whose constant code stages a
  shadow timeline every invocation, regions with event ports or activity
  plans, non-project-rate paces, and immutable inputs read with history or by
  block access. Code outside cyclic regions, such as the `feedback`
  benchmark's saw oscillator, stays on native package callbacks.
- *Measurement.* The `feedback` edit benchmark and profile below measure
  compile time, reuse across the 64 equal regions, and the Tick change before
  choosing the general region size.

*First successful specialization measurement (repository owner, 2026-11-11).*
All 858 tests passed. The size-64 `feedback` benchmark compiled one
specialization in 202.46 ms. It reused that specialization for the other 63
equal regions. Later edits reused all 64 specializations. Their median times
were 16.45-17.86 ms. The initial edit took 220.99 ms, which exceeds the 200 ms
target. This is implementation friction that the fast reuse path does not
hide.

The specialized steady Tick mean was 1,263-1,278 us in the edit benchmark. A
30-second accepted-graph profile measured 1,278.74 us. The specialization was
15.16% of performance-core samples, but `tanf()` remained 15.56% and `powf()`
10.36%. `compose_samples()` was 7.65%, `run_operations()` 3.23%, `memmove`
1.67%, and `execute_realtime_root()` 0.54%. The first slice removes substantial
wrapper and interpreter work. Its constant storage binding does not remove the
strict floating-point library calls. The next implementation step is the
planner-level immutable-value propagation in item 5. The decision about cache
misses that exceed the edit target remains open. This measurement does not
change the synchronous compilation contract.

*Correction to the analysis above (IR inspection, 2026-11-11).* The
measurement stands; its explanation does not. Strict floating-point semantics
do not keep `powf()` and `tanf()` alive. Both calls receive operands that are
still loaded at run time. In `region-0-after.ll`, the cutoff reaches `powf()`
through three loads: the step context's `continuous_input_bindings` pointer in
the workspace, then the binding's channel storage pointer, then the value. The
sample rate is loaded from the context copy. Replacing only those two loads
with their known constants and rerunning O3 removed both calls: LLVM evaluates
them at GraphJit compile time. Marking the copies `noalias`, private allocas,
and `llvm.invariant.start` did not suffice. Node code also stores through
pointers that it loads from those records, so alias analysis cannot prove that
the records stay unchanged. Enabling loop unrolling did not suffice either.
These experiments used the `IV_GRAPH_JIT_DUMP_IR` region dumps.

*Accepted design change (human co-author, 2026-11-11): constant values reach
node code as LLVM constants.* A region specialization runs a GraphJit
partial-evaluation step over the imported, inlined package callback. Each read
of a value fixed for the whole call becomes an LLVM constant, and the normal
pipeline then removes the computation that depends only on constants. Such
values are a proven immutable input and the kernel specialization's context
constants, such as the sample rate. The step is general: it applies to every
node that reads an input through its ordinary port, and no node defines a
constant-propagation callback. Package native code is unaffected.

*Implementation choice for that step (Claude, 2026-11-11; build and tests
pending).* The considered mechanism had the package finalizer preserve marker
calls at static input reads and context reads, and GraphJit replace them. The
implemented mechanism needs no package marker. The workspace is the region
specialization's own memory, and `emit_region_specialization()` writes every
byte of it, so GraphJit knows each record field's value. The reflected ABI
passes `ReflectedNodeTickContext` and its bindings as `const`. The only fields
written during a call are the `mutable` ones:
- `sequential_begin_index`, `contiguous_begin_index`, and
  `contiguous_value_count` of an input binding;
- each channel's `contiguous_storage`;
- an output binding's `sequential_begin_index` and `disposition`.

`emit_region_specialization()` therefore returns a
`RegionSpecializationWorkspaceContents` description. It records the bytes known
for the call, the pointer fields that hold another workspace address or an
immutable-value global, and no runtime storage pointer or `mutable` field.
After a first O1 pass inlines and unrolls the callback,
`substitute_region_workspace_values()` resolves every load through the
workspace argument and those known pointer fields. It replaces each load of a
known field with that field's value, and O3 then removes the dependent
computation. Package bitcode, the finalizer, and native node code are
unchanged. A read that the resolution cannot follow, such as one through a
variable index that unrolling does not remove, simply stays a load.

*Measurement after workspace value substitution (repository owner,
2026-11-11; all tests passed).*
- *Code.* `region-0-after.ll` contains no `powf()` or `tanf()` call. The one
  `feedback` specialization substituted 79 workspace loads.
- *Tick.* The size-64 `feedback` edit benchmark's Tick mean was 771-794 us, and
  the 30-second profile measured 775 us. That is down from 1,263-1,278 us with
  the first slice, 2,674-2,711 us before region specialization, and the
  generated root's 1,948-1,991 us.
- *Compile.* The one compiled specialization took 109.60 ms, against 202.46 ms
  before substitution; its folded code is smaller to optimize and generate. The
  initial edit took 128.20 ms, within the 200 ms target. Later edits reused all
  64 specializations at 16.64-17.90 ms.
- *Profile.* Performance-core cycles over the profile window fell from 40.5 G
  to 27.7 G. The largest cost is now the saw oscillator, which lies outside the
  cyclic region and runs its native node code: 29.1% of samples, mapped
  through the node-code object's symbols. That is `SawOscillator::tick()`
  15.67%, `ContinuousInputPort<Sample>::get()` 7.26%,
  `ContinuousOutputPort<Sample>::value()` and `get()` 3.69%, and its
  `tick_node_block<>` 2.35%. The other large costs are `compose_samples()`
  18.66%, the specialization 9.49%, `run_operations()` 4.13%, and `memmove`
  2.27%. The composition runs through `run_specialized_step_operations()` on
  every one-sample slice.
- *`voices` baseline change.* `voices` measured 1,051-1,163 us, against
  842-888 us in earlier runs. The benchmark changed, not the code. The
  `voices` cutoff Constant changed from `1200` to `0.592675`, the normalized
  value of 1,200 Hz for the filter's `[0, 1]` cutoff range. With `1200`,
  `powf()` overflowed to infinity and `tanf()` took libm's fast path for it, so
  earlier `voices` numbers measured a filter computing NaN. `voices` has no
  cyclic region, so its filters still run generic package callbacks with
  per-sample `powf()` and `tanf()`. `chain` (651 us) and `mixed` (1,511 us)
  are unchanged within noise.
- *Next, by measured cost.* First, specialize acyclic regions whose nodes read
  immutable inputs. The `feedback` saw, whose frequency is a Constant, is
  29.1% alone, and `voices` and `mixed` run the same generic filter math.
  Second, compile a specialized step's own storage operations, starting with
  its composition (`compose_samples()` 18.66% with its dispatch), into the
  specialization instead of calling the interpreter for each slice. Then the
  storage-budget-derived lane count.

*Immutable input specialization clarification (human co-author,
2026-11-11).* A Sequential input's `min` and `max` values are authored facts.
They do not require a check in each callback. GraphJit can omit a clamp when it
proves that the source stays in that range. It can insert a clamp when the
connection requires one. This is the intended connection-planning rule. The
planner does not implement the clamp decision yet.

Constant specialization is a general GraphJit mechanism. A custom node does
not define a callback for constant propagation. GraphJit binds each proven
immutable input to constant storage and inlines the existing node callback.
LLVM then removes calculations that depend only on those constants and the
kernel specialization, such as the project sample rate. The mechanism applies
to every eligible node. Replacing a complete node with constant output needs a
separate proof that the callback does not depend on state, time, or another
runtime value.

`SimpleIirHighPass` and `SimpleIirLowPass` declare the normalized `cutoff`
range as `[0, 1]`. The endpoints map logarithmically to 20 Hz and 20 kHz. The
two frequency endpoints are PackageJIT constants. The project sample period
becomes a GraphJit specialization constant. A sample rate below 40 kHz still
limits the upper endpoint to its Nyquist frequency.

*Acyclic region specialization and immutable inputs read with history
(implementation status, 2026-11-11; all 861 tests passed; measured below).* This is the
first item of the measured order above ("Next, by measured cost"), which the
human co-author accepted. It changes the selection and the immutable-input
binding of the region specialization first slice. That earlier entry stays as
the record of the first slice; this entry supersedes its *Immutable values*
bullet and the parts of its *Not yet covered* bullet named below.
- *Selection.* An acyclic `ExecutionRegionPlan` holds one step.
  `build_region_specializations()` makes it a candidate when that step reads an
  immutable input: a Sequential input whose every channel reads one
  `constant_value` representation. Such a representation is a Constant's
  output or a disconnected input's default value. A candidate is planned like a
  cyclic region. Its quantum is the region's maximum block size, at most the
  kernel's maximum block size, so the code slices the invocation as `run_step()`
  does. An acyclic step without an immutable input stays on its native
  callback. Its code would remove only the generic port access, for one more
  LLVM compilation per distinct step. This is a compile-cost choice. It is not a
  limit of the code, and the compile-time budget of the general
  value-specialization section in `graph_jit_direction.md` can replace it.
- *Execution.* `RealtimeRootPlan::acyclic_groups` records, per acyclic ready
  group, the regions that have code and the remaining steps.
  `execute_realtime_root()` runs each specialized region's code, then runs the
  remaining steps as one native batch when more than one remains, or through
  `run_step()`. The steps of one ready group are independent, so the order does
  not change any result. An acyclic step's own storage operations run once
  around its code (`RootRegionSpecialization::runs_step_operations` is false),
  as `run_step()` runs them around the step's sliced invocation. A cyclic step's
  operations still run around each slice inside the code. The transition root
  keeps the interpreter.
- *Immutable inputs (supersedes the first slice's one-value ring).* The first
  slice bound an immutable input to a one-value LLVM constant ring of capacity
  one. That ring is exact for `get()` at every history offset, but not for
  `block_extended()`, which a pointwise node with history can call.
  `prepare_reflected_continuous_inputs()` builds that view from the ring's
  capacity and the input's contiguous scratch, and the one-value ring had
  neither. The first slice therefore excluded inputs with history and nodes
  with block input access, which excluded the `feedback` saw's `frequency` and
  `phase_offset` (history 1). An immutable input now keeps its interpreter
  binding unchanged: the constant ring that `build_addresses()` allocates, its
  capacity and delay, and the planned contiguous scratch. Only the
  `RegionSpecializationWorkspaceContents` that `emit_region_specialization()`
  returns differs: it records that each channel's ring pointer addresses the
  value repeated over the ring. `substitute_region_workspace_values()` replaces
  a load of that pointer with a private constant global holding those bytes. A
  ring read then indexes that global with a slot computed at run time. LLVM
  folds such a read only when every byte of the global is zero, or every bit
  is one (`ConstantFoldLoadFromUniformValue()`). The substitution therefore also
  replaces a load from a constant global whose bytes repeat with period p when
  every variable part of the address is a provable multiple of p, from the
  address scales and the index's known trailing zero bits. An immutable ring's
  period divides the value size. Block reads use the prepared contiguous
  storage, as in the interpreter, and stay loads. Both restrictions are
  removed.
- *Remaining not-yet-covered cases.* Settled manual controls, event ports,
  activity plans, captures, Tick slots, and non-project-rate paces still keep
  the interpreter, for cyclic and acyclic regions alike.
- *Coverage.* `AcyclicRegionWithImmutableHistoryRunsSpecialized` compiles two
  pointwise readers of one Constant gain, read through `get(1)` and
  `block_extended()`, and of a disconnected default read with history 2. It
  checks one compiled and one reused specialization, a non-zero substitution
  count, and equal values from the interpreter and the specialized code across
  three root calls. Under the default `GraphJitConfig`, existing tests whose
  acyclic nodes read Constants or default values now run their specializations
  too. These include the history readers and the stereo interleaved block
  reads of `DisconnectedSampleInputProbe`.
- *Expected cost, to be measured.* Each distinct candidate step adds one
  synchronous LLVM compilation on a cache miss. The `feedback` benchmark adds one
  for its 64 equal saws. The profile shows whether its Tick cost falls by the
  29.1% that the saw took. The edit benchmark shows whether the initial edit
  stays within 200 ms and what the added compilations cost later edits whose
  changed node is a candidate.
- *Measurement (repository owner, 2026-11-11; all 861 tests passed).*
  - *Tick.* The mean over the 25 later edits of each edit benchmark was 93 us
    for `chain` (651 us before), 345 us for `voices` (1,051-1,163 us), 514 us
    for `mixed` (1,511 us), and 594 us for `feedback` (771-794 us). The cyclic
    `feedback` region's `region-1-after.ll` still contains no `powf()` or
    `tanf()` call, so the periodic fold replaces the one-value ring for the
    cutoff.
  - *Compile count.* The expectation above was wrong: the 64 saws are not
    equal. Each `frequency_<v>` Constant holds `110 + 10 * v`, and that value
    is part of `region_specialization_key()`. `feedback` and `voices` therefore
    compile 65 specializations (64 saws and one shared filter or cyclic
    region), `mixed` 68, and `chain` 4. Two dumped saw modules differ only in
    the folded phase increment, the frequency divided by the sample rate, in
    four `fadd` instructions.
  - *Edit time.* The initial edit took 4,517 ms for `feedback` (128 ms before),
    4,507 ms for `voices`, 4,772 ms for `mixed`, and 277 ms for `chain`. One saw
    compilation takes 68-80 ms. A later edit that introduces a new immutable
    value compiles one specialization: configure edits averaged 72-90 ms, and
    add-node and disconnect edits 24-38 ms. Connect and delete-node edits reuse
    every specialization at 3.5-18 ms.
  - *Compile phases.* A `perf` record of the `voices` initial edit attributes
    71% of the compilation time to `optimize_project_module()` (39% inclusive
    in `ModuleInlinerWrapperPass`), 24% to ORC code generation, 7% to reading
    package bitcode, and 2% to linking. The pass-timing report of one saw's O3
    run is 11.3 ms.
  - *Friction (reported to the human co-author, not yet decided).* The initial
    edits exceed the 200 ms target about twentyfold. The cost scales with the
    number of distinct immutable values, not with the number of distinct
    steps. The first-slice timing decision names the asynchronous path as the
    response to a cache-miss cost that threatens the target.
    `graph_jit_direction.md` ("Value specialization over immutable temporal
    data") also budgets candidate values by compile time and prefers values
    with few additional observed cases. The saw frequencies are the opposite
    case: 64 cases for one folded `fadd` operand.

*Review handoff after the acyclic measurement (human co-author correction,
2026-11-11).* The acyclic implementation and its measurements are provisional
Front 16 work. They do not change the manual-control contract. Every eligible
Sequential sample input remains available as the target of a persistent
project manual control. A disconnected target can use that control as its live
input. The existing `ManualControlId`, `dynamic_inputs`, project mutation, and
JSON-RPC paths remain the owners of control interaction. Region specialization
must consume those facts. It must not create a separate class of editable
inputs or make an input cease to be editable because GraphJit folded its settled
value.

The 4.5-second initial compilation for 64 distinct saw frequencies is unresolved
implementation friction. Do not treat one specialization per immutable value as
the final cost model. Before adding sharing, package precomputation, parallel
compilation, or background compilation, review the current code against the
manual-control path and the synchronous edit-to-activation contract. The next
implementation pass must first correct any manual-control regression and retain
the measured constant folding for settled values. It can then use the benchmark
and profiler results to select the next compile-cost reduction.

*Review result and next compile-cost slice (2026-11-11).* The review found no
manual-control behavior regression in this implementation.
`RootPlanBuilder::plan_region_specialization()` rejects a primitive whose
`manual_controls` list is non-empty. Its settled and dynamic forms therefore
continue to use the existing `ManualControlRuntimeState`, project mutation, and
JSON-RPC paths. This is not the final optimization: a settled manual-control
value still keeps that primitive on the interpreter instead of entering the
specialized LLVM code as a constant. Add explicit coverage for this exclusion
before changing specialization selection.

The next implementation slice reduces the number of LLVM compilations without
adding a node-specific rule:

1. Derive a *structure key* from `RegionSpecializationRequest` by omitting only
   `RegionSpecializationStepRequest::immutable_inputs`. The key still includes
   the package artifact, `NodeCodeKey`, provider version, binding storage
   geometry, histories, latencies, paces, context constants, begin-index
   updates, and operation placement.
2. Before requesting code, group all candidate regions in the compilation by
   that structure key. Count the distinct complete
   `region_specialization_key()` values in each group.
3. If a group has one distinct complete key, compile the existing fully
   value-specialized code. Equal region instances reuse it.
4. If a group has more than one distinct complete key, clear
   `immutable_inputs` from every request in that group and compile one shared
   structure specialization. It reads those values through the existing input
   rings at run time. It still specializes the callback, binding shape,
   context, and execution loop. This rule makes the 64 differently tuned saws
   share code, while the one filter cutoff tuple remains available to LLVM as
   a constant so that LLVM can remove `powf()` and `tanf()`.
5. Measure the four edit benchmarks and the `feedback` profile again. Do not
   add parallel LLVM compilation in this slice. If it is still useful later,
   bound its worker count and priority so compilation cannot take the audio
   thread's cores and cache without limit.

This is the first deterministic compile-budget rule. A later global budget can
allow several value tuples when their downstream optimization benefit pays for
their compile cost. Package-level preparation and a bounded strong cache for
recent specializations remain later measured steps. They do not precede this
sharing result.

*Implementation status.* The structure key and the one-tuple/many-tuple
selection are implemented, pending the repository owner's build, full test
run, four edit benchmarks, and `feedback` profile. The manual-control runtime
test now asserts that neither its settled nor its dynamic compilation creates
or reuses a region specialization. A separate runtime test gives two otherwise
equal acyclic nodes different immutable values, checks that GraphJit compiles
one structure specialization and reuses it once, and checks that each node
still reads its own value. Do not advance to package preparation or parallel
compilation until those measurements are recorded here.

*Latency priority clarification (human co-author, 2026-11-11).* Distinguish a
bulk initial graph insertion from an interactive edit. Loading a project,
template, or preset can take somewhat longer than 200 ms. Ordinary mouse and
keyboard edits usually change one node, connection, or value and must remain
fast. Live manual controls and the realtime Tick callback have higher priority
than bulk-load latency. Do not add parallel compilation, extra code tiers, or
package preparation only to reduce the bulk initial edit when that change can
slow a small edit, complicate live-control activation, or compete with the
audio thread. Improve both classes when the same change does so without those
costs.

*Priority order update (human co-author, 2026-11-11).* This order supersedes
only the earlier ranking of Front 16 work. It does not remove the 200 ms edit
target or the edit-invariant-work principle.

1. Realtime audio execution is first. The audio thread does not wait for LLVM,
   allocation, file access, locks held by another thread, or graph planning.
2. Interactive graph edits and live manual controls are second.
3. Initial project, template, and preset compilation is third. Improve it when
   the same work does not make either higher-priority path worse.

Use these provisional measurement gates until results from more machines and
graph shapes justify a stable performance contract:

- For the declared realtime benchmark set, target a steady Tick mean below 10%
  of the block period, a p99 below 25%, and an observed maximum below 50%.
  Record p50, p95, and p99 in addition to mean and maximum. These are Front 16
  engineering gates, not limits on the size of an authored project.
- For one-node, one-connection, and one-value edits, target 40 ms for the common
  case, 100 ms at p95, and 200 ms as the rare upper bound from mutation receipt
  to `GraphExecutor` acceptance.
- When predictive hover has prepared a dynamic manual-control specialization,
  target less than 1 ms of host work to select it and make it audible no later
  than the next audio block. Keep LLVM work off the audio thread.
- After interaction becomes idle, target 100 ms after the debounce interval to
  prepare the settled constant specialization for one affected region. The
  dynamic specialization continues to run during this work.
- For the current size-64 bulk benchmark shapes, use 500 ms as the provisional
  initial-compilation target. Treat one second as a soft investigation
  threshold for larger templates and presets, not as an interactive-edit
  guarantee.

A 40 ms compilation time does not make LLVM safe to run on the audio thread.
LLVM has unbounded tail latency from allocation, locks, page faults, and code
publication. A future project can also use a smaller audio block. The 40 ms
perspective still changes orchestration decisions: ProjectGraph can compile on
its worker, stage the result, and often activate it at a nearby block boundary
without adding another asynchronous code tier.

The first accepted project generation already plans and compiles every region
that is eligible for `RegionSpecializationRequest`. It does not need a later
edit to specialize those regions. Repeated instances reuse specializations by
content during that initial compilation. The current exception is a primitive
whose `manual_controls` list is nonempty:
`RootPlanBuilder::plan_region_specialization()` rejects it, so both its settled
and dynamic forms use the existing unspecialized realtime path. Removing this
optimization gap is the first next step.

A manual control has two specialization forms:

- A settled control uses full value specialization. Its value is an LLVM
  constant when the value earns its compile cost.
- An active control uses structure specialization. The generated kernel keeps
  the exact runtime timeline read for the inputs in `dynamic_inputs`, but still
  specializes the callback, bindings, storage geometry, and execution loop.

`ProjectGraph::desired_dynamic_inputs_locked()` and
`ProjectGraph::schedule_control_compile_locked()` remain the owners of the
exact dynamic-input set. Predictive hover prepares that dynamic specialization
without activating it. Starting interaction selects ready code at a block
boundary. Not specializing the dynamic kernel can reduce its compile time, but
it also gives back realtime execution speed while the user moves a control.
That is the wrong final trade because realtime audio has first priority. Cache
the dynamic specialization by structure and exact dynamic-input set instead.

*Structure-sharing validation (repository owner, 2026-11-11).* All 862 tests
pass. Initial-edit results are: `chain`, 284 ms with 4 compiled and 61 reused
specializations; `voices`, 159 ms with 2 compiled and 126 reused; `mixed`,
435 ms with 6 compiled and 187 reused; and `feedback`, 202 ms with 2 compiled
and 126 reused. The 64 different oscillator frequencies therefore no longer
cause 64 compilations. Later edits remain interactive: large-graph configure,
connect, and delete operations take about 10-19 ms; adding or disconnecting one
node takes about 29-39 ms. `chain` configuration changes, which still produce
one fully value-specialized compilation, take about 72 ms.

The 30-second `feedback` profile reports a steady Tick mean of 571 us and a
maximum of 1,087 us for a 5,333 us block period. On performance cores, the
largest named costs are `compose_samples()` at 21.81%, the two region
specializations at 13.62% and 11.20%, `run_operations()` at 4.78%, and
`memmove()` at 3.22%. Structure sharing fixed the compilation explosion without
giving back the measured realtime gain. The next measured audio-thread target
is therefore the sample-composition work and its operation dispatch, not more
bulk-load compilation machinery.

The next five implementation steps are fixed in this order:

1. Let settled manual controls use full value specialization. Let dynamic
   controls use structure specialization with their runtime timeline reads.
   Preserve the project-owned control state, predictive hover, exact
   `dynamic_inputs` set, and JSON-RPC routes.
2. Move eligible `RootOperation` sample compositions into the same specialized
   code as their consuming or producing region. Measure the reduction in
   `compose_samples()` and operation-dispatch cost.
3. Add a bounded strong cache for recently used specializations if repeated
   disconnect, reconnect, undo, or return-to-value edits still recompile code.
   Bound it by measured code memory, not only by entry count.
4. Prepare package-revision work ahead of graph compilation only if bulk
   project and preset loading still deserves investment after the first three
   steps. Do not add lazy first-use package preparation to an interactive edit.
5. Keep parallel LLVM compilation last. If measurement justifies it, bound its
   worker count and lower its scheduling priority so it does not take CPU time
   or cache capacity from the audio thread.

After these five steps, measure the existing GraphJit cost decisions instead of
guessing new constants. In particular, sweep `RealtimeStorageCostModel`
parameters such as `copied_byte_weight`, `ring_addressed_byte_weight`,
`stack_footprint_byte_weight`, `persistent_footprint_byte_weight`, and the stack
budget. Run the same semantic graphs across all parameter sets. Include the
four edit shapes plus targeted history, fan-in, fan-out, conversion, feedback,
and large-block graphs. Record the selected plan, Tick p50, p95, p99, and
maximum, edit and compile latency, copied bytes, stack bytes, and persistent
bytes. Choose a Pareto frontier before selecting production defaults. Do not
tune the cost model from one graph or one machine.

*Realtime storage cost-model benchmark implementation (2026-11-11, pending
repository owner compilation and verification).* The parameter sweep now uses
the same `iv_edit_latency_benchmark` process, project pipeline, generated roots,
and `RealtimeLoop` measurement path as the existing Front 16 edit benchmarks.
It does not reproduce the planner in benchmark code.

- The benchmark accepts `--stack-budget-bytes`, `--copied-byte-weight`,
  `--ring-addressed-byte-weight`, `--stack-footprint-byte-weight`, and
  `--persistent-footprint-byte-weight`. `--block-size` overrides only the
  execution block size for the run.
- `GraphJitCompileTimings::realtime_storage` reports the final
  `SampleConnectionStoragePlan` and `EventConnectionStoragePlan` selections.
  It counts each selected `RealtimeBufferStorageKind` and sums the selected
  candidates' copied, ring-addressed, stack, persistent, and weighted byte
  costs. An ordered signature distinguishes equal counts assigned to different
  sample producer groups, sample feedback timelines, event producer groups, or
  event feedback operations. The summary also reports the final packed
  root-stack high-water mark and the actual sample and event persistent
  allocation bytes. The candidate stack sum and packed stack high-water mark
  are intentionally separate because transient live ranges can share stack
  storage.
- `--results-tsv PATH` writes one row per GraphJit compilation. An edit that
  reuses all compiled code writes one row with `compile_present=0`. Edit and
  Tick measurements are repeated on multiple compilation rows, so analysis must
  group them by profile, case, iteration, and edit before computing their
  distributions.
- The `storage` shape is a benchmark-local package. Each
  `iv.bench.storage_voice` instance contains retained sample history,
  mono-to-stereo conversion, sample fan-out, event fan-in, event fan-out, and
  retained event history. It complements `voices`, `chain`, `mixed`, and
  `feedback` without adding production nodes or planner exceptions.
- `benchmark/scripts/sweep_realtime_storage_cost_model.sh` runs those five shapes and a
  2,048-frame `storage` case. `quick` changes one cost dimension at a time.
  `coarse` adds intermediate values, stronger values, one combined probe, and
  two more stack budgets. Every run retains its log and TSV file. The script
  reuses one workspace so unchanged benchmark-local packages do not rebuild,
  then combines all rows in
  `build-release/iv-storage-cost-sweep.latest/results.tsv`.
- `benchmark/scripts/summarize_realtime_storage_cost_sweep.py` removes the repeated Tick
  fields from multiple compilation rows. The sweep runs it automatically and
  writes `tick-edit-summary.tsv` and `plan-summary.tsv` beside `results.tsv`.

Run the first pass after building the benchmark:

```text
./benchmark/scripts/sweep_realtime_storage_cost_model.sh quick 64 3 500
```

Run the broader one-factor pass only after the first pass proves that every
case completes:

```text
./benchmark/scripts/sweep_realtime_storage_cost_model.sh coarse 64 5 500
```

The first selection pass must reject any parameter set that makes an accepted
graph miss its block period. Among the remaining sets, compare Tick p50, p95,
p99, and maximum first, then edit and compilation latency, then packed stack and
persistent allocation bytes. Keep all non-dominated parameter sets. A later
refinement sweep can concentrate around that Pareto frontier instead of running
an exhaustive Cartesian product of arbitrary integer weights.

Before changing production defaults, profile each remaining parameter set for a
long steady window. `profile_edit_benchmark.sh` forwards arguments after its
shape, size, and duration to the benchmark. For example:

```text
./benchmark/scripts/profile_edit_benchmark.sh storage 64 30 \
    --copied-byte-weight 2 \
    --ring-addressed-byte-weight 1 \
    --stack-footprint-byte-weight 1 \
    --persistent-footprint-byte-weight 2
```

*Realtime storage cost-model coarse-sweep verification (repository owner,
2026-11-11).* The complete configured test suite passes. The coarse sweep ran
17 parameter profiles across `chain`, `feedback`, `mixed`, `storage`,
`storage-large-block`, and `voices`, with six edit shapes per case. All 2,652
rows in `results.tsv` were accepted. No reported Tick maximum exceeded its
block period; the largest ratio was 12.9%.

The ordered `selection_signature` was important because many apparent timing
differences occurred without any plan change. The following probes left every
selected plan unchanged: copied-byte weights 0 and 2, ring-addressed-byte
weights 1, 2, and 4, persistent-footprint weights 1 and 4, and stack budgets of
256 KiB and 1 MiB. Their Tick variation gives an approximate noise range for
these short runs. Do not use those timing differences to tune production
defaults.

The probes that changed plans established these decision boundaries:

- copied-byte weight 4 and the combined `balanced` profile changed only
  `storage` and `storage-large-block`;
- stack-footprint weight 1 changed only `storage`;
- stack-footprint weight 2 changed all six cases to the same plans selected by
  persistent-footprint weight 0;
- stack-footprint weight 4 changed all six cases more aggressively; and
- the 64 KiB stack budget changed `mixed`, `storage-large-block`, and `voices`.

Stack-footprint weight 2 is the strongest audio-time candidate from this
synthetic sweep. Relative to the current defaults, median results across the
five non-initial edits were:

| Case | Tick mean | Tick p95 | Packed root stack | Sample + event persistent allocation |
|---|---:|---:|---:|---:|
| `chain` | -0.2% | -6.1% | 6,152 -> 3,080 bytes | 260 -> 131,072 bytes |
| `feedback` | -5.7% | -6.6% | 8,200 -> 81,984 bytes | 768 -> 393,216 bytes |
| `mixed` | -4.4% | -0.7% | 136,200 -> 18,496 bytes | 1,024 -> 393,216 bytes |
| `storage` | -33.6% | -27.9% | unchanged at 24,592 bytes | 555,008 -> 657,408 bytes |
| `storage-large-block` | -25.6% | -15.4% | 99,096 -> 153,616 bytes | 296,448 -> 4,196,352 bytes |
| `voices` | -1.2% | +0.9% | 6,152 -> 81,984 bytes | 512 -> 131,072 bytes |

Initial GraphJit time for that profile stayed within -3.2% to +3.2% of the
current defaults. Later GraphJit measurements showed no consistent slowdown.
The strong `storage` improvements prove that `RealtimeStorageCostModel` can
avoid material realtime work, but the persistent-allocation increase is too
large to select a new production default from synthetic graphs alone.

Three one-factor profiles remain useful comparison points rather than one
winner. Stack-footprint weight 1 changed only `storage`; it reduced Tick mean
by 31.8% while increasing its persistent allocation from 555,008 to 657,408
bytes. Copied-byte weight 4 also changed `storage-large-block`; it reduced Tick
mean by 29.1% and 20.1% in those two cases, with persistent allocations of
657,408 and 1,209,856 bytes. Stack-footprint weight 2 made the broader changes
shown above and reached the best large-block Tick mean, but used 4,196,352
bytes there. These profiles describe a memory-versus-Tick frontier that a real
project can distinguish.

Keep the current defaults for now. Retain stack-footprint weight 2 as the first
audio-time comparison profile when representative projects exist, together
with stack-footprint weight 1 and copied-byte weight 4 as lower-memory points.
Repeat the sweep with their actual histories, channel counts, fan-in, fan-out,
feedback regions, block sizes, and edit patterns. Longer steady profiles
should decide whether the Tick improvement justifies the memory cost and
should replace the short 500 ms windows used here.

*Manual-control specialization implementation (2026-11-11, pending repository
owner verification).* The first step now has a complete source implementation.
This supersedes the earlier test assertion that both manual-control forms stay
on the interpreter.

- `RootPlanBuilder::plan_region_specialization()` no longer rejects a primitive
  only because `RootPrimitive::manual_controls` is nonempty.
- `RegionSpecializationStepRequest::stages_manual_controls` records whether the
  step has a participating `ManualControlPlan` whose timeline must remain
  current. The field is part of both specialization keys.
- The generated region loop calls
  `stage_manual_control_sample_timelines()` through an explicit root callback,
  after the step's `operations_before` and before its `tick_block`. This keeps
  connected operands, retained history, interpolation, and per-slice ordering
  identical to `prepare_invocation()`.
- A settled disconnected control keeps its existing immutable node-facing
  binding, so full value specialization can fold the value. Its shadow timeline
  still receives the settled value when history is retained.
- A dynamic control qualifies its acyclic region through the required timeline
  staging even though it has no immutable input. Its structure specialization
  reads the staged timeline at run time.
- `DynamicManualControlInterpolatesAcrossAllPrimitiveSlices` now requires one
  constant specialization and one dynamic specialization. Its existing value,
  history, interpolation, storage-layout, and connected-participation checks
  exercise both generated paths.

The repository owner still needs to compile and run the complete suite. After
that result, rerun the four edit benchmarks and the `feedback` profile before
starting step 2.

*Manual-control specialization verification and step 2 baseline (repository
owner, 2026-11-11).* The complete suite passed. The later interactive edits
remain below the provisional 40 ms common-case target except for a `chain`
configuration edit that compiles one new value specialization.

| Shape | Initial edit | Add | Configure | Connect | Delete | Disconnect | Later Tick mean |
|---|---:|---:|---:|---:|---:|---:|---:|
| `chain` | 282 ms | 24 ms | 74 ms | 4 ms | 4 ms | 24 ms | 97-106 us |
| `voices` | 157 ms | 30 ms | 10 ms | 10 ms | 10 ms | 30 ms | 347-358 us |
| `mixed` | 451 ms | 38 ms | 18 ms | 17 ms | 18 ms | 37 ms | 526-535 us |
| `feedback` | 203 ms | 39 ms | 20 ms | 19 ms | 19 ms | 40 ms | 594-600 us |

The accepted `feedback` graph ran for 30 seconds at a 5,333 us block period.
Its steady Tick mean was 595 us and its maximum was 1,269 us. The largest
performance-core costs were `compose_samples()` at 22.74%, the two region
specializations at 13.41% and 10.71%, `run_operations()` at 5.05%, and
`memmove()` at 2.79%. The prior profile measured 571 us mean and 1,087 us
maximum. The `feedback` graph has no manual control, so this difference is run
variation rather than manual-control staging cost. Both profiles select the
same next target: `RootOperationKind::sample_composition` and its dispatch.

*Generated feed-forward sample compositions (implementation status,
2026-11-11; repository-owner build and tests pending).* Step 2 now has a
complete source implementation.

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

After verification, rerun the four edit benchmarks and the 30-second
`feedback` profile. Step 2 succeeds when `compose_samples()` and
`run_operations()` lose a material share without a material increase in one
specialization's compile time or the later interactive edits.

*Step 2 verification and step 3 selection (repository owner, 2026-11-11).*
The complete test suite passed. The generated composition path reduced the
30-second `feedback` Tick mean from 595 us to 395 us. The observed maximum
fell from 1,269 us to 801 us. Performance-core cycles fell from 23.24 billion
to 17.45 billion, a 25% reduction.

`compose_samples()` no longer appears in the profile. `run_operations()` fell
from 5.05% to 0.50%. The two generated specializations now include the
composition work and account for 18.75% and 16.30%. `memmove()` accounts for
4.35%, and `mark_specialized_sample_representation()` accounts for 1.39%.

The edit benchmarks found one compile-time cost. A `feedback` connect edit now
compiles one larger specialization in about 104 ms. Its median wall time rose
from about 19 ms to 125 ms. The edit remains below the 200 ms upper bound, but
the increase is material. Every repeated connect in the benchmark recompiles
the same content because no live generation retains the earlier code.

The other median edit times remain within their prior class. `chain`
configuration takes 77 ms. All other add, configuration, connect, delete, and
disconnect medians stay at or below 40 ms. Initial medians are 289 ms for
`chain`, 161 ms for `voices`, 459 ms for `mixed`, and 205 ms for `feedback`.

This result selects fixed step 3: retain recently used region specializations
under a measured byte budget. It does not select package preparation or
parallel compilation.

*Byte-bounded recent specialization cache (implementation status,
2026-11-11; the repository owner's build passed all 862 tests; corrected by the
next entry).* Linked block bytes are
live bytes after JITLink dead stripping. `LinkedCodeSizePlugin` records this
sum for each specialization's `ResourceTracker`.

- `RegionSpecializationCache` retains recent `ProjectCodeLifetime` owners in
  least-recently-used order. The default budget is 64 MiB through
  `GraphJitConfig::region_specialization_cache_budget_bytes`.
- Eviction removes only the cache owner. A `CompiledGraph` that still uses the
  specialization keeps its own owner and continues to run the code.
- An entry larger than the budget remains available while a live graph owns
  it, but the cache does not keep it alive afterward.
- `GraphJitCompileTimings` records newly linked bytes, retained cache bytes,
  and the configured budget. The edit timing log writes these values.
- The specialization runtime test now requires reuse after the first graph
  releases its owner. A one-byte-budget case requires recompilation and proves
  that retention uses linked bytes instead of an entry count.

After verification, rerun the four edit benchmarks. Repeated `feedback`
connect operations must reuse the large specialization after the first cache
miss. The first miss can still take about 125 ms. Later connect medians must
return to the no-compilation range without changing the Tick profile.

*Recent-use cache review and corrections (implementation status, 2026-11-11;
all 864 tests passed; measured in the next entry).* After the repository owner's build
passed, a three-iteration `voices` edit benchmark compiled the add-node sink
specialization once. Every later add-node and disconnect edit reused it, at
10-12 ms instead of about 30 ms, and the later Tick mean stayed at 335-375 us.
`feedback` could not run in that environment because its package build failed
there, so the repeated-connect check above is still open. A review of the
cache found four defects, which this change corrects. This entry supersedes
the byte measure of the preceding entry and the lifetime sentence of the first
slice's *Cache* bullet ("An entry lives while some `RealtimeRootPlan` uses
it"). Both entries stay as the record of what was implemented.

- *Superseded package revisions.* A cached owner, `ProjectCodeLifetime`,
  holds every `PackageRevision` that its code calls, and a `PackageRevision`
  holds its `package_code`. `region_specialization_key()` names each
  revision's retained-global addresses, so a rebuilt package never reuses a
  specialization of an earlier revision. The cache nevertheless owned that
  code until byte eviction, and through it the superseded revision, its
  package code, and its cached bitcode. A 64 MiB budget reaches that eviction
  only after many later specializations. `RegionSpecializationCompiler` now
  first stops owning every specialization that calls a revision outside the
  compilation's `NodeDefinitionsSnapshot::package_revisions`. It compares with
  the snapshot's revisions, not with the graph's used revisions, so code of a
  package that the graph stopped using stays reusable for a later edit.
- *Allocated code memory.* The block-size sum measured 677 bytes for the
  `voices` sink specialization. JITLink's in-process memory manager, the
  default of LLJIT's in-process executor, reserves every segment in whole
  pages. `AllocatedCodeSizePlugin` replaces `LinkedCodeSizePlugin`. Its
  post-allocation pass computes the page-rounded standard-lifetime segments
  with `BasicLayout::getContiguousPageBasedLayoutSizes()`, the computation the
  manager uses for its allocation. Finalize-lifetime segments are released
  after finalization and are not counted. The timing field and log text now
  say allocated code bytes. ORC's heap bookkeeping for each specialization's
  JITDylib, its symbol table and definition generators, is still not counted.
  No stable measure of it exists. Removing it would need one JITDylib shared
  by several specializations, which is a separate design decision.
- *Budget meaning.* The `GraphJitConfig` comment described the budget as
  bytes kept alive only for reuse. `RegionSpecializationCache::retained_bytes`
  counts every entry the cache owns, including one that a live compiled graph
  also runs. The comments now describe that accounting. The 64 MiB default is
  provisional, not a measured choice.
- *Eviction coverage.* No test reached `evict_oldest()`.
  `RegionSpecializationCacheEvictsLeastRecentlyUsedCode` measures three value
  specializations of one cyclic region, then uses budgets that hold two, one,
  or none of them. It checks least-recently-requested eviction order, that
  evicted code still runs for a compiled graph that owns it, that a later
  request reuses that code and the cache owns it again, and that a
  specialization larger than the budget is reused only while a graph owns it.
  `RegionSpecializationCacheReleasesSupersededPackageRevision` loads the test
  package a second time as a rebuild and requires the first `PackageRevision`
  to be released after one compilation with the successor's definitions. The
  one-byte-budget case now requires a whole-page allocated size.

After verification, rerun the four edit benchmarks. `feedback` must still show
that repeated connect edits reuse the large specialization after the first
miss.

*Recent-use cache verification and the step 4 and 5 conditions (repository
owner, 2026-11-11; all 864 tests passed).* The first run of
`RegionSpecializationCacheEvictsLeastRecentlyUsedCode` failed because the test
passed temporaries to `configuration_argument()`, which keeps its argument's
address. The module then read a dead stack slot as the detach's initial
value. Both new tests now pass named values. Median edit times over five
iterations, with the later Tick mean and maximum:

| Shape | Initial | Add | Configure | Connect | Delete | Disconnect | Tick mean | Tick max |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `chain` | 280 ms | 4.0 ms | 73.6 ms | 3.8 ms | 3.9 ms | 3.8 ms | 102 us | 215 us |
| `voices` | 169 ms | 10.7 ms | 10.4 ms | 10.2 ms | 10.4 ms | 10.0 ms | 362 us | 637 us |
| `mixed` | 455 ms | 17.6 ms | 17.4 ms | 16.9 ms | 17.7 ms | 16.7 ms | 539 us | 1,111 us |
| `feedback` | 204 ms | 19.5 ms | 20.5 ms | 19.4 ms | 19.1 ms | 18.7 ms | 357 us | 647 us |

- *Cache.* The first `feedback` connect took 121.8 ms for one 102 ms
  compilation. The four later connects took 18.9-19.8 ms and compiled nothing.
  The add-node and disconnect medians fell from about 39 ms to about 19 ms
  because the added sink's specialization is reused. A `chain` configuration
  edit still compiles one value specialization for each new value. Allocated
  code memory is whole pages: 8,192 bytes for the sink specialization and
  16,384 bytes for the connected `feedback` region. The size-64 caches hold
  28-82 KiB.
- *Profile.* The 30-second `feedback` profile measured a Tick mean of 378 us
  and a maximum of 679 us. Performance-core cycles were 17.31 billion, against
  17.45 billion after step 2, which is run variation. The two specializations
  account for 20.25% and 17.44%, `memmove()` for 3.28%,
  `mark_specialized_sample_representation()` for 1.36%,
  `execute_realtime_root()` for 1.29%, and `run_region_specialization()` for
  1.03%.
- *Provisional gates.* Every initial edit is within the 500 ms bulk target.
  Every interactive median is within 40 ms except `chain` configuration
  (73.6 ms). The first `feedback` connect miss, 121.8 ms, is above the 100 ms
  p95 target; five samples cannot separate p95 from the maximum. The `mixed`
  Tick mean of 539 us is above the 10% gate of 533 us. The other Tick means
  and every Tick maximum pass. The p99 gate cannot be checked because the edit
  benchmark reports only the Tick mean and maximum.
- *Steps 4 and 5.* Step 4's condition, that bulk loading still deserves
  investment, is not met: every initial edit is within the bulk target. Step 5
  is not justified either: each remaining over-target edit compiles a single
  specialization, which parallel compilation does not shorten. Neither step
  is implemented. The two gate misses lie outside the five steps: the `mixed`
  Tick mean, whose compositions are in acyclic regions that step 2 did not make
  eligible, and the cost of one first-miss compilation in an interactive
  edit. The next item of the accepted order is the measured
  `RealtimeStorageCostModel` sweep, which needs the Tick p50, p95, and p99
  that the edit benchmark does not yet record.

*Tick percentiles in the edit benchmark (implementation status, 2026-11-11,
implemented during delegated work, repository-owner build pending).*
`RealtimeLoop` in `benchmark/iv_edit_latency_benchmark.cpp` now records every
block's `tick_block()` duration in a ring of 2^20 atomic entries that is
allocated before the realtime thread starts, so that thread still does not
allocate. `take_tick_cost()` summarizes the blocks recorded since its previous
call as a `TickCost`: mean, nearest-rank p50, p95, and p99, maximum, and block
count. A window longer than the ring keeps its most recent blocks and reports
how many it omitted.
- Each edit line adds `tick_p50_us`, `tick_p95_us`, `tick_p99_us`, and
  `tick_blocks` beside the existing `tick_mean_us` and `tick_max_us`. The
  per-kind summary reports the medians of all five statistics. The default
  300 ms settle window holds about 56 blocks, so a per-edit p99 is close to
  that edit's maximum.
- `--profile-seconds` prints the same statistics over its window, about 5,600
  blocks in 30 seconds, and the mean, p99, and maximum as shares of the block
  period. That window is the measure for the provisional Tick gates.
- The next measurement runs the four edit benchmarks and profiles both
  `feedback` and `mixed`. `mixed` is the shape whose Tick mean missed its gate.

*Tick percentiles and the `mixed` attribution (repository owner and Claude,
2026-11-11).* The 30-second profile windows, 5,625 blocks each, measured:

| Shape | Mean | p50 | p95 | p99 | Max | Mean / p99 / max share of the block |
|---|---:|---:|---:|---:|---:|---:|
| `feedback` | 358.6 us | 347.0 us | 433.4 us | 598.3 us | 753.3 us | 6.72% / 11.22% / 14.12% |
| `mixed` | 521.3 us | 509.5 us | 600.7 us | 965.4 us | 1,271.2 us | 9.77% / 18.10% / 23.83% |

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

*Every acyclic step is a specialization candidate (implementation status,
2026-11-11, implemented during delegated work, repository-owner build and tests
pending).* This supersedes the *Selection* bullet of the entry *Acyclic region
specialization and immutable inputs read with history*. It also supersedes
the later rule that added steps staging a participating manual-control
timeline. Both entries stay as the record of what was implemented.
- *Selection.* `build_region_specializations()` now plans every cyclic region
  and the one step of every acyclic region. The earlier rule required an
  immutable input or a staged manual-control timeline. It assumed that
  inlining a step without one removed too little to pay for its compilation.
  The `mixed` profile measured the opposite: the 63 unspecialized subtract
  callbacks took about a third of the Tick. `plan_region_specialization()`
  still keeps a step on the interpreter for a capture, Tick slots, an
  activity plan, event ports, a Random Access input, or a non-project-rate
  pace. Each such step now counts in `region_specializations_skipped`.
- *Compile cost.* Equal steps share one compilation, and steps that differ
  only in immutable values share one structure specialization. The added
  compilations therefore grow with distinct steps, not with instances. In
  the benchmark shapes they are the sinks, the subtracts, and the warpers.
- *Native batches.* An acyclic ready group used to run its unspecialized
  steps as one native `tick_block_batch()` call. A specialized step now runs
  its own code. The native batch remains the path for steps that keep the
  interpreter. `NativeTickCallbacksReceiveReadyFrontierBatch` and
  `NativeTickBatchScalarizesAliasedCallbackStorage` test that path, so they
  now compile with `GraphJitConfig::specialize_regions = false`, as
  `IndependentFeedbackRegionsBatchEachExecutionPhase` already does for cyclic
  batches.
- *Coverage.* `AcyclicRegionWithImmutableHistoryRunsSpecialized` and
  `DistinctImmutableValuesShareOneStructureSpecialization` now also compile
  the ramp source, which reads no immutable input: 2 compiled and 1 reused.
  The first test compares the readers' inputs, which are the specialized
  ramp's output, with the interpreter. Under the default `GraphJitConfig`,
  every test whose graph has an eligible acyclic step now runs its
  specialization.
- *Measurement.* After verification, rerun the four edit benchmarks and both
  profiles. The `mixed` subtract callbacks and the small `memmove()` calls
  should leave its profile. The initial edits pay for the added compilations,
  and `mixed` should stay within the 500 ms bulk target.

*Every-step selection verification and the variable-index field fold
(repository owner and Claude, 2026-11-11; all tests passed before the fold;
fold build and tests pending).*

| Shape | Initial | Compiled / reused | Tick mean | Tick p99 | Tick max |
|---|---:|---:|---:|---:|---:|
| `chain` | 327 ms | 5 / 61 | 115 us | 192 us | 227 us |
| `voices` | 178 ms | 3 / 189 | 265 us | 375 us | 578 us |
| `mixed` | 538 ms | 8 / 312 | 386 us | 617 us | 913 us |
| `feedback` | 225 ms | 3 / 189 | 370 us | 518 us | 726 us |

The Tick columns are the mean over each benchmark's later edits. Every later
interactive median is within 21 ms except `chain` configuration (74 ms) and
each shape's first connect miss. The 30-second profiles measured 349.9 us
mean, 676.3 us p99, and 1,219.5 us maximum for `mixed`, against 521.3 us,
965.4 us, and 1,271.2 us before. `feedback` stayed at 358.5 us mean. The
`voices` mean fell from 362 us to 265 us. The `mixed` initial edit now exceeds
the 500 ms bulk target by 38 ms.
- *`mixed` profile.* Performance-core cycles fell from 15.03 billion to
  11.12 billion. Package node code fell from 36.10% to 0.24%; the
  specializations take 49.60%. `memmove()` kept about 1.1 billion cycles,
  now 9.95%.
- *Correction.* The earlier attribution of the 4-byte `memmove()` calls to
  the package's `tick_node_block<>` wrappers was wrong. The same call sites
  ran at the same addresses before and after this change, each in a
  specialization's own page. The loop is the contiguous-window gather of
  `prepare_reflected_continuous_inputs()`. When an input's history window
  wraps its ring, it copies each value with
  `std::memcpy(..., binding.storage.geometry.value_size_bytes)`, and that
  size reached the code as a run-time load. In the dumped `mixed` IR, all 30
  variable-size copies in the six regions load their size from
  `%workspace + %input * 224 + 128`, where `%input` is a phi of 0 and 1: the
  loop over the step's two input bindings, which unrolling kept.
  `substitute_region_workspace_values()` resolved only constant workspace
  offsets, so it left that load.
- *Variable-index field fold.* The substitution now also resolves a load
  whose workspace address has variable GEP index terms that each hold one of
  a few known integers. Those are constants, phis and selects of them, and
  integer extensions of such values. It enumerates at most 8 values per term
  and 64 addresses per load. Every address must name known, non-pointer
  bytes. When all addresses hold one value, the load becomes that constant,
  which makes the gather's copy size 4 and lets LLVM inline it. With one term
  it otherwise becomes a phi or select of the field values, beside the index's
  own phi or before the load for a select. Known fields do not change during
  the call, so each replacement reads what the load would.
  `RegionSpecializationSubstitution.ResolvesFieldsAtPhiAndSelectIndexedAddresses`
  checks the constant, phi, select, and sign-extended cases on hand-built IR.
  `KeepsLoadsWhoseAddressesCanReachUnknownBytes` checks that an address
  reaching an unknown byte keeps its load.
- *Profile records.* `benchmark/scripts/profile_edit_benchmark.sh` now writes the
  benchmark's output to `benchmark.log`, the steady Tick statistics and the
  performance-core sample header to `summary.txt`, and points
  `build-release/iv-perf-<shape>-<size>.latest` at the newest profile
  directory.
- *Next.* After verification, rerun the four edit benchmarks and both
  profiles. `memmove()` should leave the `mixed` profile. The `mixed` initial
  edit then still needs its 38 ms. The remaining step-4 mechanism, package
  preparation ahead of compilation, is the measured candidate for it.

*Variable-index field fold verification (repository owner and Claude,
2026-11-11; all 866 tests passed).*
- *Invalid timings.* The run after this build cannot measure Tick or edit
  latency. A Nix build compiled CUDA code (`cicc`, `ptxas`) on every core
  during it, at a load average of 22-25 on 16 hardware threads. Code that this
  change does not touch slowed by the same factor as the rest. In the `voices`
  delete-node edit, `NodeInstances` time rose from 1.45 ms to 6.06 ms, capture
  from 0.50 ms to 3.06 ms, and the lowering plan from 4.68 ms to 23.02 ms. The
  `feedback` profile counted 36.7 billion performance-core cycles, against
  17.9 billion for the same 30-second workload, as when another thread shares
  each core. Its 580 us mean and 5.4 ms maximum, and the `mixed` 767 us mean,
  are not results of this change.
- *The fold, verified independently of load.* The `mixed` region IR has no
  variable-size copy left: 0 in all eight specializations, against 30 in six
  before. A gdb trace of the realtime thread recorded no `memmove()` call from
  a specialization's code.
- *Correction.* The earlier entry attributed the one 279,552-byte copy per
  block to `sample_carry()`. The trace places it in `execute_realtime_root()`,
  at the inlined `initialize_bindings()` copy of `binding_template` into the
  root scratch. That copy runs on every root call. A specialized step does
  not read those template bytes: its specialization copies its own template
  into its workspace and reads only the pointer fields that
  `initialize_bindings()` writes after the copy. The remaining small
  `memmove()` calls come from `sample_carry()`, which copies each retained
  value with a separate `memcpy()` of a run-time size.
- *Next.* Rerun the four edit benchmarks and both profiles on an idle machine.
  The per-call binding-template copy is the next measured root cost.

*Every-step selection and variable-index fold verification on an idle machine
(repository owner, 2026-11-11, all 866 tests passed).* The fresh run confirms
that both delegated changes preserve the existing test suite. It also confirms
that every-step specialization improves realtime execution without moving a
small edit outside the interactive targets.

| Shape | Initial | Add | Configure | Connect | Delete | Disconnect |
|---|---:|---:|---:|---:|---:|---:|
| `chain` | 260.76 ms | 4.06 ms | 66.76 ms | 3.85 ms | 3.94 ms | 3.81 ms |
| `voices` | 160.88 ms | 10.88 ms | 10.93 ms | 11.12 ms | 11.05 ms | 10.50 ms |
| `mixed` | 424.44 ms | 18.81 ms | 19.22 ms | 18.23 ms | 19.16 ms | 18.04 ms |
| `feedback` | 177.67 ms | 19.26 ms | 20.66 ms | 19.04 ms | 19.56 ms | 19.01 ms |

The initial `mixed` build is now below the 500 ms bulk target. Every small-edit
median is below 100 ms. `chain` configuration remains the slowest small edit
because each new immutable value compiles one value specialization.

The 30-second profiles contain 5,625 blocks each:

| Shape | Mean | p50 | p95 | p99 | Maximum | Mean / p99 / maximum share of the block |
|---|---:|---:|---:|---:|---:|---:|
| `feedback` | 287.62 us | 284.08 us | 355.73 us | 385.37 us | 756.80 us | 5.39% / 7.23% / 14.19% |
| `mixed` | 327.47 us | 312.33 us | 464.74 us | 584.53 us | 1,692.37 us | 6.14% / 10.96% / 31.73% |

Against the verified generated-composition result, the `feedback` mean fell
from 395.35 us to 287.62 us. This is a 27% reduction. Performance-core cycles
fell from 17.45 billion to 15.98 billion. Against the earlier `mixed` profile,
the mean fell from 521.3 us to 327.47 us. Performance-core cycles fell from
15.03 billion to 10.05 billion.

The `mixed` profile no longer attributes a material share to package node
callbacks. Region specializations now contain that work. `memmove()` remains
at 3.53% in `mixed` and 1.62% in `feedback`. The variable-index fold removed
the specialization's variable-size input gathers. The remaining calls come
from root binding initialization and sample carry, as the preceding trace
records.

This measurement validates every eligible acyclic step as a specialization
candidate for the current benchmark set. It does not establish a general
compile-cost rule for future node types. The planner still rejects every step
whose required behavior the specialization does not implement.

*Selective root binding-template copies (implemented and verified, 2026-11-11;
all tests passed in the repository-owner run).* The preceding
profile trace found one 279,552-byte `initialize_bindings()` copy on every root
call. That copy initialized the reflected binding arrays of every primitive,
including primitives whose region specialization does not read their static
root records.

- `RealtimeRootPlan::binding_template_copies` now records only the coalesced
  byte ranges of primitives that execute through the interpreter. Consecutive
  interpreted primitives remain one `memcpy()`, so a fully interpreted root
  keeps the previous single-copy behavior.
- A specialized primitive receives no static binding-template copy in the root
  scratch. Its generated function already copies its own input, output, and
  context templates into the one reusable specialization workspace. It reads
  only per-call storage pointers and the `State` pointer from the prepared root
  records. `initialize_bindings()` continues to write those pointer fields for
  both execution paths.
- A primitive that no `PrimitiveExecutionStep` executes receives neither a
  static binding copy nor a specialization.
- This slice intentionally keeps the existing ABI-sized root binding area. It
  removes the measured memory copy without adding a second representation to
  node callbacks. The dynamic stack allocation can therefore remain large even
  when every primitive is specialized. The idle-machine profile must determine
  whether stack probing or the remaining pointer writes justify the broader
  change in which generated specializations receive their runtime pointers
  directly and the root omits their binding records entirely.

The four edit benchmarks show no material edit-latency regression. Their later
Tick means changed as follows:

| Shape | Before | After |
|---|---:|---:|
| `chain` | 91-98 us | 77-80 us |
| `voices` | 231-240 us | 213-219 us |
| `mixed` | 310-313 us | 279-294 us |
| `feedback` | 283-293 us | 279-316 us |

The 30-second profiles give the stable comparison:

| Shape | Mean before / after | p99 before / after | Maximum before / after | Performance-core cycles before / after |
|---|---:|---:|---:|---:|
| `mixed` | 327.47 / 284.89 us | 584.53 / 469.38 us | 1,692.37 / 696.14 us | 10.05 / 9.80 billion |
| `feedback` | 287.62 / 281.99 us | 385.37 / 427.15 us | 756.80 / 525.13 us | 15.98 / 15.71 billion |

`mixed` improved by 13% at the mean, 20% at p99, and 59% at the observed
maximum. `feedback` improved by 2% at the mean and 31% at the maximum; its p99
rose by 11%, within a run whose p95 stayed effectively unchanged. On performance
cores, `__memmove_avx_unaligned_erms` fell from 3.53% to 0.18% in `mixed` and
from 1.62% to 0.18% in `feedback`. The remaining samples agree with the small
semantic copies in `sample_carry()` rather than the removed root-template copy.

`execute_realtime_root()` still accounts for 3.25% of `mixed` performance-core
samples and 1.14% of `feedback`. This total includes representation-address
resolution, pointer-field writes, pace cursors, activity arrays, region dispatch,
and any dynamic-stack cost, not only binding initialization. It is too small to
justify a direct-pointer specialization ABI without a more specific profile.
The next dependency-ordered Front 16 work is therefore the measured
`RealtimeStorageCostModel` sweep recorded above, not immediate removal of the
ABI-sized binding area.

*Host targeting for imported specialization code and cold-compile measurement
(implemented and verified, 2026-11-12; complete repository-owner test suite
passed).* The earlier statement that all package code remained
at baseline `x86-64` is no longer accurate. `iv_package_finalize` already
retargets the definitions used to emit `<package>.ivpkg.bc.node-code.o` to the
host CPU, and the package artifact signature includes that CPU and feature set.
The ordinary native package-callback path was therefore already host-specific.

The remaining defect was limited to `RegionSpecializationCompiler::compile()`.
It links definitions from the portable finalized bitcode into a new LLVM
module. Only the generated region entry received the GraphJit target
attributes, so an imported definition could keep its baseline target through
inlining or code generation. After all package modules are linked,
`retarget_region_specialization_functions()` now applies the current GraphJit
target CPU and features to every definition. As in `iv_package_finalize`, a
function's existing feature requirements remain after the host feature set,
and `tune-cpu` is removed. Declarations are unchanged. The generic package
callback object and the portable package artifact format do not change.

Before deciding whether package-revision preparation should move more work out
of an interactive graph compilation, the benchmark now measures one cold
specialization directly:

- `GraphJitCompileTimings` divides successful cold specialization work into
  package/callback preparation, region emission and package linking,
  optimization and workspace substitution, and ORC materialization;
- it also records how many linked definitions received the GraphJit target;
- `iv_edit_latency_benchmark --configure-only` keeps the initial graph and
  repeats only its value edit, omitting add, connect, disconnect, and delete;
- TSV schema 2 writes the aggregate specialization time, every phase, compile
  and reuse counts, substitutions, allocated code bytes, and retained cache
  bytes.

Use a `chain` graph with unique configuration values. Each configure edit then
requests one new value specialization, while the unchanged regions exercise
cache reuse. The resulting phase distribution selects the next change. In
particular, package-revision preparation is justified only if preparation or
repeated package linking is material; this measurement must not be used to
move graph-dependent substitution or optimization into package construction.

*Cold-specialization result and optimizer preparation pipeline (implemented and
verified, 2026-11-12; complete repository-owner test suite passed).* Twelve
size-64 `chain` configuration
edits each compiled one new value specialization and reused 65 existing
specializations. Median edit wall time was 68.08 ms, of which GraphJit used
67.52 ms and the new specialization used 63.93 ms. Its measured phases were:

| Phase | Median | Share of specialization time |
|---|---:|---:|
| package/callback preparation | 0.002 ms | less than 0.1% |
| region emission and package linking | 6.54 ms | 10.2% |
| optimization and workspace substitution | 44.61 ms | 69.8% |
| ORC materialization | 12.36 ms | 19.3% |

Every run substituted 60 loads, retargeted 11 definitions, and allocated
12,288 bytes of code. The preparation result rejects package-revision
preparation as the next optimization: it cannot materially reduce this
interactive edit, and even eliminating all repeated package linking would save
only about 6.5 ms. The measured target is the optimizer pipeline.

The repeated discovery rounds previously ran LLVM's complete O1 per-module
pipeline before each call to `substitute_region_workspace_values()`, followed
by the complete O3 pipeline. Their contract is narrower: inline and simplify
the module, expose fixed workspace loads, and expose loops whose trip counts a
substitution fixed. They now use LLVM's repeatable
`buildModuleSimplificationPipeline()` at O1. The complete O3 pipeline still
runs once after the final substitution, so code generation receives fully
optimized IR. This removes optimization passes that do not help discovery from
the repeated rounds; it does not change specialization selection, keys, cache
ownership, or the native fallback. Existing specialization execution and
transition tests are the semantic verification boundary.

The verification run repeated the same twelve configuration edits. Every edit
was accepted, compiled one specialization, and reused 65. The before/after
medians were:

| Measurement | Complete O1 discovery | Simplification discovery | Change |
|---|---:|---:|---:|
| edit wall time | 68.08 ms | 54.79 ms | -19.5% |
| GraphJit time | 67.52 ms | 54.14 ms | -19.8% |
| specialization total | 63.93 ms | 50.50 ms | -21.0% |
| package/callback preparation | 0.002 ms | 0.001 ms | immaterial |
| region emission and package linking | 6.54 ms | 6.53 ms | unchanged |
| optimization and workspace substitution | 44.61 ms | 31.51 ms | -29.4% |
| ORC materialization | 12.36 ms | 12.42 ms | unchanged |

Allocated code remained 12,288 bytes and every specialization still retargeted
11 definitions. The explicit substitution count changed from 60 to 56. That
counter measures only replacements made by
`substitute_region_workspace_values()`; LLVM's preceding simplification can
fold a known load before the custom pass sees it. The stable allocated code,
accepted execution, and complete test suite provide the semantic check. The
initial size-64 graph also improved from 258.12 ms to 206.85 ms, with its five
specializations' optimization time falling from 172.04 ms to 118.83 ms.

This slice is complete. It rejects package-revision preparation for the current
interactive bottleneck and leaves the measured remaining costs explicit:
approximately 31.5 ms in specialization optimization, 12.4 ms in ORC
materialization, and 6.5 ms in emission/linking. Any later compile-latency work
must target one of those costs directly and must preserve the higher-priority
realtime execution results already established by Front 16.

Measurement (implementation status, 2026-11-06): setting `IV_EDIT_TIMING=1` makes
`ProjectGraph::rebuild_locked()` write one "edit timing" entry per published
rebuild to the diagnostic log (`IV_LOG_FILE`):
- configuration time: `NodeInstances`, `GraphConnections`, and root finish plus
  generation assembly;
- `GraphJit` time;
- `GraphExecutor::stage()`.

`GraphJitCompileResult::timings` adds one `GraphJitCompileTimings` record per
compilation: capture, package bitcode parse (with byte count), lowering plan,
transition plan, IR emission and package linking, verification, O3 optimization,
and ORC code generation, plus function and instruction counts.
`ProjectGraphGeneration::rebuild_timings` and `graph_jit_timings` retain the same
numbers on each published generation.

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

It then repeats five edits: change a constant, add a node, connect it, disconnect
it, and delete it. It reports per-phase medians for each kind of edit. No registered
built-in node produces events without external MIDI, so an event-heavy shape needs a
test package with an event generator.

Observations from source, before any measurement:
- *Two full compilations per edit.* `GraphJit::handle_project_graph_transaction()`
  runs a steady `compile()` and then a `compile_transition()` whenever a
  predecessor is active. Each repeats every phase below.
- *Package bitcode is re-parsed on every compilation.* `compile_impl()` reads and
  parses each used package's finalized bitcode from disk into a fresh
  `LLVMContext`. Lowering then links the selected callbacks with `LinkOnlyNeeded`.
- *Whole-project optimization and code generation.* `optimize_project_module()`
  removes the packages' `optnone`/`noinline` barriers and runs the O3 per-module
  pipeline over the entire project module. ORC then generates code at
  `CodeGenOptLevel::Aggressive` on one thread. No compiled code is reused between
  generations.

Measured baseline (2026-11-07, repository owner, `iv_edit_latency_benchmark`,
medians per edit): about 14.5 s at 16 voices (81 bundles) and 24.6 s at 64 voices
(321 bundles). Configuration and lowering planning take 1-2 ms. Each of the two
compilations spends about 3.2 s (16 voices) or 6.0 s (64 voices) in O3 and about
3.9 s or 6.1 s in code generation. Package parse, emit, and verify together take
about 0.17 s.

Both sizes import 5,564 functions and about 180,000 instructions; 64 voices adds
only about 12,000. The function inventory (`IV_GRAPH_JIT_PROFILE_DIR`) showed
callbacks for every built-in node type, not only the four the project uses, plus
host-side construction code (`describe_node`, `NodeTypeConfigureAdapter`,
`ErasedConfigurationArguments`).

*Import-closure defect (fixed in source 2026-11-07, awaiting measurement):*
`IV_NODE_COMPILER_RECORD_ATTR` and the configuration type-identity records are
`used`, so they sit in the package's `llvm.used`. `Linker::LinkOnlyNeeded` always
links appending-linkage globals and everything their initializers reference, so
each compilation imported the whole package. Lowering now erases the package's
`llvm.used` and `llvm.compiler.used` before linking. `GraphJit` has already
scanned the records from the parsed package, and the project module needs none of
them.

Measured after the import fix (2026-11-07, 16 voices): about 3.15 s per edit, or
about 1.56 s per compilation. That breaks down as O3 about 0.80 s, code generation
about 0.67 s, package parse about 58 ms, emit about 22 ms, and verify about 8 ms.
The largest function before optimization is the root tick (4,151 instructions);
next come one batch wrapper per node type (about 1,100 each).

*One compilation per edit (implementation decision, 2026-11-07, awaiting
measurement):* with an accepted predecessor,
`GraphJit::handle_project_graph_transaction()` now runs only the cutover
compilation. Its module defines both the transition root and the steady root, and
its steady plan is built first. The separate steady compilation was used only to
check the transition's steady storage extent against an identical plan; its
machine code was discarded. `compile_transition()` remains for direct callers.
*Lazy package bitcode:* `getOwningLazyBitcodeModule` now reads globals eagerly,
and the linker materializes only the callbacks' closures.

Measured after single compilation and lazy bitcode (2026-11-07). Per edit:
- O3, 16 voices: 1.52 s compile; realtime tick 396 µs mean, 626 µs worst, of a
  5,333 µs block.
- O3, 64 voices: 6.51 s; tick 1,523 µs mean.
- O0 with fast instruction selection, 16 voices: 0.16 s; tick 4,064 µs.
- O0 with fast instruction selection, 64 voices: 0.43 s; tick 15,496 µs, which
  misses the block deadline.

So a whole-project O0 build is not viable even as a temporary build. The
function inventory at 64 voices shows that only the root grows with the project:
`__iv_graph_root_tick_block` goes from 4,151 to 16,583 instructions, about 260 per
voice. There are four primitive wrappers, one per batched node type, at both
sizes, and the imported package code does not change. A further profiling knob,
`IV_GRAPH_JIT_ROOT_OPTNONE=1`, leaves only the generated `__iv_graph_root_*`
functions unoptimized and un-inlined. It separates the root's share of compile
time and of realtime cost.

After 16 to 64 voices, compile time rose about 70% while instructions rose about
7%. Superlinear passes on the growing root functions are the likely cause; after
optimization, `__iv_graph_root_tick_block` is the largest function by far (22,501
instructions at 16 voices).

The first `IV_GRAPH_JIT_ROOT_OPTNONE=1` measurement is invalid. It showed no
compile-time change and a 25% slower tick. The new pass manager skips `optnone`
functions only through `llvm::OptNoneInstrumentation`. `optimize_project_module()`
did not register it, so the roots were still optimized; only inlining into them was
refused. The instrumentation is now always registered (2026-11-07, awaiting
measurement).

Pass profile at 64 voices (2026-11-07, `IV_GRAPH_JIT_PROFILE_DIR`, one cutover
compilation):
- *Input to O3.* 34,338 instructions in 425 functions. The generated
  `__iv_graph_root_tick_block` accounts for 16,583 instructions and the other
  generated `__iv_graph_*` functions for 7,237. Package code compiled at Clang O0
  accounts for 10,514 instructions in about 385 functions.
- *Output of O3.* 97,416 instructions in 40 functions. The root alone is 91,165,
  5.5 times its input size. Package code shrinks to 2,130.
- *Optimization (3.47 s).* Loop and scalar passes dominate: `LoopUnrollPass` and
  `LoopRotatePass` 0.41 s each, `GVNPass` 0.40 s, `InstCombinePass` 0.39 s, and
  `IndVarSimplifyPass` 0.18 s.
- *Code generation (2.91 s).* X86 DAG instruction selection 0.63 s and greedy
  register allocation 0.62 s, both proportional to the optimized root.

The hypothesis that the per-type wrappers grow with the lane count is refuted. The
four `__iv_graph_primitive_*_tick_block_batch` wrappers end at 469-609 instructions.
The cost follows the root's growth during optimization.

Profiling knobs (2026-11-07):
- `IV_GRAPH_JIT_NO_UNROLL=1` disabled partial, runtime, and full loop unrolling in
  the project pipeline.
- `IV_GRAPH_JIT_PRELINK_PACKAGES=1` ran LLVM's ThinLTO pre-link simplification
  pipeline (O2) inside `GraphJit`. It ran once per package revision, the first time
  a compilation used that revision, and later compilations lowered from the
  simplified bitcode. At the time the design was O0 package bitcode with
  whole-project optimization; the knob did not change that design.
- `IV_GRAPH_JIT_DUMP_IR=1`, together with `IV_GRAPH_JIT_PROFILE_DIR`, writes the
  module before and after optimization as `<stem>-before.ll` and `<stem>-after.ll`.

Measured at 64 voices (2026-11-07, repository owner, `iv_edit_latency_benchmark`,
per-edit medians; the tick is the realtime tick mean of a 5,333 µs block):

| Knobs | Edit wall | Optimize | Code generation | Tick |
|---|---|---|---|---|
| none | 6.6 s | 3.6 s | 2.9 s | 1,535 µs |
| `NO_UNROLL` | 4.9 s | 2.5 s | 2.3 s | 1,540 µs |
| `PRELINK_PACKAGES` | 4.75 s | 1.95 s | 2.75 s | 1,500 µs |
| both | 3.3 s | 1.13 s | 2.13 s | 1,520 µs |
| `ROOT_OPTNONE` (fixed) | 1.81 s | 0.34 s | 1.41 s | 1,950 µs |

With `PRELINK_PACKAGES`, the initial compilation's package parse took 2.0 s. That is
the one-time pre-link of the whole built-in package.

Decisions taken from these measurements:
- *Pre-link at package build (accepted change, 2026-11-07).* Package translation
  units now compile to optimizer-ready Clang LLVM (`-O2 -Xclang
  -disable-llvm-passes -flto=full`), and so do the DSL PCH and the clangd command.
  `iv_package_finalize` removes Clang's O0 barrier pair (`optnone` with `noinline`)
  from any O0 LLVM input. It then runs the ThinLTO pre-link pipeline (O2) once over
  the linked package. (The pre-link first ran after `preserve_package_code()` had
  pinned every reachable function in `llvm.used`; that pin is removed, see "Friction:
  pinned copies left gaps in the linked `.eh_frame`" below.)
  `optimize_project_module()` no longer removes barriers, and the in-process knob is
  gone. The superseded O0 contract is in
  [Package Bitcode O0 Contract](historical/package_bitcode_o0_contract_2026-11-07.md).
  This is awaiting measurement: the expectation is the `PRELINK_PACKAGES` numbers,
  plus whatever TBAA and lifetime markers add.
- *No loop unrolling per edit (implementation decision, 2026-11-07).* The project
  pipeline runs with `PipelineTuningOptions::LoopUnrolling` off. It saved about
  1.6 s per edit, and no tick change was measurable. Loops whose trip counts are
  package constants are fully unrolled by the package pre-link pipeline.
  `IV_GRAPH_JIT_UNROLL=1` re-enables unrolling for comparison. A node whose loops
  only become constant after realization may want unrolling back. Measure such a
  node before deciding how to handle it.

Verified from the 4-voice IR dump:
- *No TBAA, no lifetime markers.* The O0 package bitcode contained no `!tbaa`
  metadata and no `llvm.lifetime` markers.
- *The root's growth is per-instance inlining of generated plumbing.* The
  unoptimized `__iv_graph_root_tick_block` (1,043 instructions, 49 blocks) makes 16
  per-instance calls to `__iv_graph_primitive_*_tick_block` and two batched calls.
  For each instance it copies a binding template (216 or 464 bytes) into an alloca
  with `memcpy` and patches the storage pointers in place. After O3, the root has
  5,635 instructions in 579 blocks: 160 `memcpy` calls, 86 `assertion_failed` calls,
  10 `__cxa_throw` calls, and no floating-point or vector instructions. The checks
  come from `build_request.h`, for example `ctx.continuous_input_bindings.size() ==
  input_count`. They validate a `ReflectedNodeTickContext` that the root builds at
  runtime, block by block, from values the lowerer already knows. They do not fold
  away, because the context escapes into calls that stay out of line, such as the
  `tick_node_block<Constant>` lambda. The DSP itself stays in out-of-line package
  functions (`SawOscillator::tick`, `SimpleIirLowPass::tick`).
- *Package code is compiled for baseline x86-64.* Every package function carries
  `"target-cpu"="x86-64"` with SSE2 features. Out-of-line package functions are
  therefore generated without the host features that `GraphJitKernelSpecialization`
  records for the project target. This is a realtime defect; it does not affect edit
  latency, and it is not yet addressed.

Measured after pre-link at package build and no per-edit unrolling (2026-11-07, 64
voices, repository owner; no tests were run on this state. An earlier version of
this line said all 790 tests passed, which no test run supported):
- *New defaults.* 3.3-3.5 s per edit (optimize 1.12 s, code generation 2.1-2.3 s).
  The tick fell to 1,265-1,300 µs from about 1,520 µs with in-process pre-link of O0
  IR. The 4-voice dump now has 1,168 `!tbaa` references and 144 lifetime markers in
  the project module; the O0 bitcode had none.
- *`IV_GRAPH_JIT_UNROLL=1` on top.* 5.5-5.9 s per edit with an unchanged tick
  (1,260-1,276 µs). This confirms that unrolling does not pay for itself per edit.
- *`iv_package_finalize`.* `package_prelink_optimize_us` is 2.49 s of 2.71 s for the
  built-in package. This is package-build time.
- *`IV_GRAPH_JIT_NOINLINE_PRIMITIVES=1`: invalid run.* The package callback adapters
  in `build_request.h` and `tick.h` are `IV_FORCEINLINE` (`always_inline`). Adding
  `noinline` to them produced invalid IR. The always-inliner still inlined them, so
  optimization was unchanged at 1.1 s. The verifier then rejected the optimized
  module, so nothing was materialized or accepted, and the measured tick (about 1 µs)
  was an empty executor. The knob now removes `alwaysinline` first. The benchmark
  summary now prints how many generations per edit kind were accepted.

The package functions' attribute group also showed the NixOS clang wrapper's
hardening flags on realtime code. The 4-voice module had `sspstrong` on 43
functions, `"zero-call-used-regs"="used-gpr"` and `"frame-pointer"="all"` on 10, and
`"probe-stack"="inline-asm"` on 5. The switch to `-O2` also activated
`_FORTIFY_SOURCE`, which put 7 `__memcpy_chk` calls into the primitive operations; O3
folded them here. `-fwrapv`, `_GLIBCXX_ASSERTIONS`, pattern initialization, and CET
were not active in this build environment.

*No hardening in package code (accepted change, human co-author, 2026-11-07).*
Package code runs in the realtime callback, so it is compiled without hardening,
whatever the build environment enables. `module/template/PackageCompileFlags.cmake`
defines `IV_PACKAGE_COMPILE_FLAGS` once. Package translation units, the DSL PCH, and
the clangd command all use it. The wrapper adds its hardening and frame-pointer
flags before ours, so ours override them: the stack protector, stack-clash probes,
register zeroing, CET, pattern initialization, `-fwrapv`, `-fno-strict-aliasing`
(which would remove TBAA), `_GLIBCXX_ASSERTIONS`, and frame pointers. The wrapper
defines `_FORTIFY_SOURCE` after our flags, so `module_pch.h` undefines it before any
system header. Host code keeps the environment's flags. Package code under `perf`
no longer has frame pointers, so call graphs through it need DWARF unwinding. The
baseline `"target-cpu"="x86-64"` remains a separate open realtime defect.

The root's per-instance plumbing is the remaining structural cost, and it scales
with instance count. The ROOT_OPTNONE row above shows its two sides. Optimizing it
cost about 3 s per edit at 64 voices, and generating code for it cost 1.4 s even
unoptimized. Without root optimization, the tick was 27% slower.

Measured without package hardening (2026-11-07, 64 voices, repository owner; all
generations accepted):

| Knobs | Edit wall | Optimize | Code generation | Tick |
|---|---|---|---|---|
| none | 3.1 s | 1.08 s | 1.97 s | 1,166-1,199 µs |
| `NOINLINE_PRIMITIVES` | 0.61 s | 0.25 s | 0.33 s | 1,112-1,195 µs |
| `NOINLINE_PRIMITIVES`, `CODEGEN_LEVEL=1` | 0.61 s | 0.25 s | 0.33 s | 1,150-1,163 µs |
| `ROOT_OPTNONE` | 1.0 s | 0.15 s | 0.81 s | 1,215-1,251 µs |

Dropping hardening lowered the tick from 1,265-1,300 µs to about 1,170 µs. The 4-voice
dump confirms that the hardening attributes and `__memcpy_chk` calls are gone, and
TBAA is intact.

*Primitive operations stay out of line (implementation decision, 2026-11-07).*
`optimize_project_module()` removes `alwaysinline` (from `IV_FORCEINLINE`) from
every imported `__iv_graph_primitive_*` function and marks it `noinline`. Inlining
them into the root cost about 2.5 s per edit at 64 voices and bought no measurable
tick. The root builds each instance's `ReflectedNodeTickContext` at runtime, so
inlining had nothing constant to specialize. `IV_GRAPH_JIT_INLINE_PRIMITIVES=1`
restores inlining for comparison. Whole-project inlining remains possible, as
`graph_jit_direction.md` requires; it is no longer the default.

Observations that follow from this:
- *Primitive code is edit-invariant.* `import_primitive_callback()` only renames a
  package callback and promotes its linkage, so every `__iv_graph_primitive_*`
  function and its imported closure depend only on the package revision and the
  callback's source symbol. Under the edit-invariance principle, that code should
  be compiled before any compilation is launched, not on every edit.
- *Codegen level does not matter* once the primitives are out of line.
- *An unoptimized root is not cheaper.* `ROOT_OPTNONE` cost more code generation
  (0.81 s) than optimizing the root and generating code for it (about 0.58 s
  together).

*Primitive code compiled once per package revision (accepted change, human
co-author, 2026-11-07, "for now").* The normative statement is in
`graph_jit_direction.md`, in the section on the two JITs:
- The package build compiles node code once, for the host target, and the accepted
  `PackageRevision` carries it. The first version of this statement named `GraphJit`
  as the compiler; the module is corrected below.
- A per-edit compilation produces only the root, or root data, plus content-cached
  fused cross-type code where the cost model chooses fusion.
- Whole-project inlining is one of the cost model's choices, not the default.

Compiling node code for the host target also resolves the baseline
`"target-cpu"="x86-64"` defect for it.

*Friction: package code delivered to `GraphJit` (2026-11-07, resolved).* The first
implementation compiled package code in `GraphJit`, on a new
`iv_runtime_package_jit_batch_completed_event` that `PackageWatcher` raised before
publishing revisions. One package refresh then entered `GraphJit` twice: once on that
event, and once through `PackageDefinitions` → `NodeDefinitions` → `ProjectGraph`.
`LinkerEventModuleFrameScope` threw, the `PackageWatcherService` worker exited, and
no definitions loaded, so the edit benchmark hung for 30 minutes on every shape. The
tests missed it, because the GraphJit fixture called the handler directly. The root
cause was ownership: `PackageJit` returns self-contained revisions, and `GraphJit` was
keeping per-revision state that duplicated that lifetime. The human co-author approved
the replacement below. The first implementation and its status text are in
[GraphJit Package Code Delivery](historical/graph_jit_package_code_delivery_2026-11-07.md).

*Node code compiled once per package build (implementation status, 2026-11-07;
built, all 790 tests pass, measured below; repository owner).*
- **Finalizer.** After it writes the finalized LLVM and the node-event protocol,
  `iv_package_finalize` runs these steps, each timed as its own stage:
  - `reduce_to_node_code()` reduces the same module in place:
    - It builds `iv.node_code_records`: one `NodeCodeRecordData` per
      `iv_node_types` record, sorted by `NodeCodeKey`, holding the record's
      operations with `declare_node` cleared.
    - It builds `iv.node_code_retained_globals`, one `NodeCodeRetainedGlobalData`
      per retained-global index. It finds the retained-global table through the
      `iv_package_retained_globals` accessor, so a renamed table is still found. An
      entry that is not a constant, initialized, non-thread-local global gets a null
      address.
    - It erases every appending global: the `used` lists, the static constructors
      and destructors, and the annotations. Node runtime operations reference no
      mutable package global, so node code needs no constructors.
    - It internalizes everything except the two table accessors. It sets each
      function's `target-cpu` to the host, and its `target-features` to the host
      features followed by the function's own.
  - `optimize_node_code()` runs GlobalDCE, then O3 with Clang's O3 tuning.
  - `write_node_code_object()` emits `<output>.node-code.o`. Code generation uses
    `Reloc::PIC_`, the small code model, and `CodeGenOptLevel::Aggressive`.

  The stages are `node_code_reduce`, `node_code_optimize`, and `node_code_codegen`.
  `ModuleSupport.cmake` lists the object as a byproduct.
- **ABI.** `module/abi.h` defines `NodeCodeRecordData` and
  `NodeCodeRetainedGlobalData`, with accessor types `iv_package_node_code_records_fn`
  and `iv_package_node_code_retained_globals_fn`. They raised `IV_PACKAGE_ABI_VERSION`
  to 5; removing `ContinuousPortStorageBinding::storage_latency` later raised it to 6
  (see the latent-output friction record below).
- **Artifact signature.** `ModuleLoader` adds `host-cpu=`: the host CPU name and its
  sorted features. A cached object therefore never loads on a CPU it was not compiled
  for, for example a prebuilt built-in or common package artifact used on another
  machine.
- **Loading.** `ModuleLoader` links the object into its own `JITDylib`
  (`LoadedPackageCode::node_code_dylib`) beside the package's, with the same
  generators, and removes it with the package. It copies the two tables into
  `LoadedPackageCode`, checks that the records are strictly sorted and that the
  retained-global count matches the package's, and returns them through
  `ModuleLoader::LoadedPackage`. `PackageJit` moves them into
  `PackageRevision::node_code_records` and `node_code_retained_globals`.
- **Separate `JITDylib`.** The node-code object links in its own `JITDylib`, so its
  linker-private weak definitions, such as `DW.ref.__gxx_personality_v0`, never
  resolve to the configuration graph's. The first version used the package's
  `JITDylib`. That sharing was suspected of causing the eight test aborts below,
  and was ruled out: the aborts persisted with the separate `JITDylib`.
- **Friction: pinned copies left gaps in the linked `.eh_frame` (2026-11-07,
  resolved; all 790 tests pass).**
  - *Symptom.* Eight tests aborted. In each, an exception thrown through
    JIT-compiled package configuration code reached `std::terminate`. These are
    `ModuleLoaderFailures` tests 10, 11, 16 and 20; `ModuleLoaderPackages` 12 and
    14; `PackagePipeline` 695; and `IvModuleSourceIntrospection` 707.
  - *Mechanism.* The repository owner allowed gdb for this investigation. Core dumps
    and a gdb session showed four steps:
    1. `preserve_package_code()` pinned every function reachable from the package
       entry points in `llvm.used`.
    2. The new O2 pre-link inlined most of those functions but had to keep the
       pinned out-of-line copies. In the failing package, 813 of 979 pinned
       functions had no remaining reference.
    3. JITLink dead-strips such unreferenced local functions and their `.eh_frame`
       records. It splits `.eh_frame` into one block per record, and each block
       keeps its original alignment of 8 with offset 0 or 4. A pruned record of
       size ≡ 4 mod 8 therefore shifts every following record by 4 bytes, and
       JITLink fills the shift with zero padding.
    4. libgcc reads a zero length as the end of the section. It never saw the FDEs
       after the first gap, including those of the configuration functions, so
       unwinding stopped there.

    The FDE, its CFI, and its LSDA for the failing frame were all present and
    correct. JITLink's own terminator block sorts last.
  - *Why it was new.* At O0, no pinned function was inlined away, so nothing was
    pruned.
  - *Fix.* The pin existed so that `GraphJit` could import package callback bodies;
    node code removed that need. `remove_unreachable_package_code()` replaces
    `preserve_package_code()`. It checks the entry points, adds nothing to
    `llvm.used`, and runs GlobalDCE. `prelink_optimize_package()` now ends with
    GlobalDCE.
  - *Still latent.* JITLink's record-alignment behaviour still breaks `.eh_frame`
    whenever it prunes a record of size ≡ 4 mod 8 from any in-process graph. After
    this fix, the package, node-code, and project graphs contain no unreferenced
    local functions, so nothing is pruned. A future change that leaves dead local
    code in a JIT-linked object would bring the failure back. This is an LLVM
    JITLink defect to report upstream.
- **Compilation.** `compile_impl()` finds each node's record by binary search
  (`node_code_record()`). `verify_compiler_record()` now compares the presence of
  each optional callback with the `NodeCompilerRecord`. The state ABI comes from the
  `NodeCompilerRecord` itself. `ImportedNodeCode` names each imported address
  `__iv_node_code_<hex>` or `__iv_node_data_<hex>`. `materialize_project_module()`
  defines those names as absolute symbols in the generation `JITDylib`, and
  `ProjectCodeLifetime::package_revisions` pins the revisions that own the code.
  `GraphJitCompileTimings::package_code_us` is gone, because there is nothing left to
  time.
- **Removed.** `iv_runtime_package_jit_batch_completed_event`,
  `package_watcher_graph_jit_bridge`, `GraphJit::handle_package_jit_batch_completed()`,
  `GraphJit::Impl::package_code_`, the package `TargetMachine`, the project `LLJIT`'s
  concurrent compilation, and the test fixture's `deliver_package_code()`.
- **Restored callback ABI check (2026-11-10).** The project module calls node code by
  address, so GraphJit cannot inspect a callback's LLVM function type at import time.
  `iv_package_finalize` now checks every non-null runtime callback in each
  `NodeCompilerRecord` before it emits `.node-code.o`. Finalization and GraphJit use
  the same `graph_jit::package_callback_type()` implementation, so a callback cannot
  reach the address-only import path with a different LLVM function type.
  `PackageCallbackAbi.AcceptsOnlyTheDeclaredFunctionTypeAndCallingConvention` checks
  every callback ABI against both a wrong function type and a wrong calling convention.
- **Measured (2026-11-07, repository owner, size 64, medians over five edits of
  each kind).** Edit wall is from the edit to the executor accepting the
  generation. Optimize and code generation are the transition compilation's.

  | Shape | Instances | Edit wall | Optimize | Code generation | Tick mean |
  |---|---|---|---|---|---|
  | `voices` | 320 | 385-393 ms | 148-149 ms | 223-228 ms | 954-968 µs |
  | `chain` | 68 | 87-89 ms | 33 ms | 50-51 ms | 638-649 µs |
  | `mixed` | 448 | 609-619 ms | 223-231 ms | 362-372 ms | 1,548-1,571 µs |

  For `voices`, the edit fell from 0.61 s and the tick from 1,112-1,195 µs, the
  last measurement with primitive operations out of line but compiled per edit.
  That run was not yet node code. The tick gain is node code compiled at O3 for the
  host CPU. Planning, emission, and verification together take about 12 ms at 320
  instances. Optimizing and generating code for the root is 96% of each
  compilation, and it grows with instance count. That makes it the target of root
  as data (item 3). `chain` already meets the 0.2 s budget. The first `feedback`
  run was invalid (see the shape list above).

  The full test suite (790 tests, `ctest -j16`) fell from about 5 minutes before
  Front 16 to under 1 minute (repository owner, 2026-11-07). That makes adding
  tests much cheaper.

  With the module-based shape, `feedback` (64 voices, 513 bundles) compiles and
  runs its first generation: 0.60 s, optimize 215 ms, code generation 363 ms, tick
  mean 1,978 µs. The first edit after that fails. `GraphExecutor` rejects the
  cutover with "sample transition source cannot represent its semantic interval"
  from `validate_sample_interval()` in
  `graph_jit/realtime_port_state_transition.cpp`. The predecessor's compact-carry
  storage does not cover the interval the transition inherits. The message now
  reports the interval and the storage geometry. It read "[0, 1) in
  compact-carry storage of 1 frames (0 carried future, timeline offset 0)".

  **Current size-64 baseline (repository owner, 2026-11-10).** All generations
  were accepted. Each range below spans the five edit-kind medians (`configure`,
  `add_node`, `connect`, `disconnect`, and `delete_node`), with five iterations per
  edit kind. Package builds are excluded.

  | Shape | Instances | Edit wall | Optimize | Code generation | Tick mean |
  |---|---:|---:|---:|---:|---:|
  | `voices` | 320 | 390-402 ms | 150-154 ms | 223-230 ms | 944-960 µs |
  | `chain` | 68 | 91-93 ms | 34-35 ms | 52-53 ms | 638-656 µs |
  | `mixed` | 448 | 620-667 ms | 229-235 ms | 367-392 ms | 1,577-1,619 µs |
  | `feedback` | 256 | 1,591-1,618 ms | 629-636 ms | 916-934 ms | 1,948-1,991 µs |

  `chain` remains below the 200 ms target. The other shapes do not. GraphJit takes
  nearly the complete edit wall time. Optimization plus code generation takes about
  95% of GraphJit time for `voices`, `mixed`, and `feedback`, which confirms that
  the next dependency-ordered work is the precompiled root consuming immutable
  graph-dependent data. The `feedback` initial generation took 636 ms, while its
  transition edits took about 1.6 s; the data-driven root must therefore be measured
  on both first-generation and cutover execution paths.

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

Candidate work includes:

- batch-size/cost modeling beyond front 2's correctness-capable scheduler;
- SIMD profitability heuristics;
- callback/kernel fusion;
- storage-layout co-optimization for batched nodes, including per-lane
  contiguous-input scratch so that block callbacks with continuous inputs can batch
  (Front 2 friction item 2);
- alias/materialization cost models;
- shared Tick/Tock buffered backing-page reclamation, safe offset reuse and
  measured compaction after old `PersistedDataStore::Snapshot` (or successor
  shared-storage snapshot) pins release; measure fragmented VMA count,
  physical backing growth and prepared residency independently from the
  virtual address reservation budget;
- persistent/segmented publication metadata for recordings with very many disconnected
  canonical Regions, if profiling shows that rebuilding the small Region descriptor
  vector dominates changes to one Region;
- in-place event fan-in over a transient source whose last read is the merge;
- transient storage reuse/liveness improvements;
- immutable-value specialization;
- finer NodeInstances cache invalidation/reuse;
- `NodeInstances::configure_cached()` cache lookup that does not scale with cache
  size: today it copies `configuration_cache_` and runs
  `configured_definition_closure_matches()` on every candidate before comparing
  `argument_hash`, which `tree_parent_miss` exposes once the cache holds hundreds of
  entries (median 1053 µs against a 560 µs minimum). Index by key hash and check the
  definition closure only for hash-equal candidates. Source: Front 12 F12-9 pinned
  rerun;
- cheap `NodeBundle` moves: `ConcreteNodeBundle` holds `NodePorts`,
  `NodePortConstraints`, and `ReflectedNodeOperations` by value, so the amortized
  geometric reallocations of the session bundle table remain about 15% of
  `instances_warm` after the F12-9 fix. A cache hit's copies from the cached snapshot
  are a further 3%. Source: Front 12 F12-9 post-fix profile;
- measured builder/package reload optimization;
- runtime PGO experiments if profiling demonstrates a worthwhile target;
- a lock-free SPSC capture queue inside `AudioInputSynchronizer`, if profiling shows
  that the current non-blocking `try_lock()` path drops too many input slices under
  capture-thread contention.
- running every contextually replayable Tick node only in background replay,
  removing it from the realtime root and giving its live Sequential consumers
  playback delivery (moved from Front 4 step B2, 2026-10-23). This depends on
  advance materialization demand, so that background produces the replayed values
  before the playhead reaches them.

The event fan-in item is not implemented in Front 7. `EventOutputPortId` and
`EventProducerGroupPlan` must remain separate logical representations. Front 16 can
let two transient `EventRepresentationPlan` records use one allocation when the
source ends at its `EventMergePlan` and the target begins there.

The proof must show that all other source reads finish before the merge. Both
representations must be transient. The group cannot restore retained history or
accumulate events across SCC slices. The callback must still see its own logical
capacity when the shared allocation has the larger group capacity.

A group-private per-source conversion result is the preferred in-place source. A raw
callback sequence is legal only when its raw view is dead at the merge. If a common
post-merge conversion can replace the group representation, fusion is a separate
candidate and can cost less. The cost model must compare the separate, fused, and
in-place forms.

`EventMergePlan` will need an explicit in-place source index. The transient allocator
must permit this one proven overlap. The merge helper must preserve semantic source
order and the optional source-index sidecar. This optimization must not restore the
old `producer_home_source_index` ownership model.

Node-facing Tick port capabilities are another candidate for this front. The complete
legal API remains enabled by default. The intended explicit configuration must make
both common cases concise: opt out of individual capabilities, or disable all
capabilities and enable only a short named set, most likely through a typed bit mask
and an `only(...)`-style helper. Exact names and grouping remain deliberately
unsettled until the generated structures and measured costs are stable.

Capability inference and explicit declarations may coexist. Inference lets a new node
prototype pay only for operations its compiled callbacks actually use. An explicit
capability set is a contract: detected use outside that set must reject the node or
graph rather than silently re-enable an accidentally used operation. Prefer a C++
source diagnostic when the toolchain can establish the conflict; otherwise GraphJit
must return a precise compilation diagnostic. The inferred capability summary and the
explicit allowed set must remain separate facts so optimization cannot weaken the
author's enforcement contract.

**Proposed design change (2026-10-23; postponed until after Front 2):**
activity-specialized root variants. GraphJit would compile Tick-root variants for a
selected dormant set. A dormant primitive calls its skip operation unconditionally,
and an active primitive calls its Tick operation without the dormancy branch. When a
skipping part of a variant detects that it must stop skipping, the runtime replaces
that variant with one that ticks.

Human co-author direction (2026-10-23), not yet reconciled with the normative
documents:

- Refinement is initiated synchronously between two graph calls. Variant compilation
  runs asynchronously on the compilation worker. A compiled variant is published
  only synchronously between two graph calls.
- The setup code that submits a refinement inspects the residual activity state in
  the allocated `NodeStorage` at that moment. It decides synchronously which subgraphs
  skip and which execute. It then submits the resulting graph refinement profile to
  GraphJit and returns.
- Replacement at the graph-call boundary should reuse the ordered
  `ProjectGraph -> GraphJit -> GraphExecutor::stage()` path as far as possible.
- Dormancy forms a tree. Each subgraph that can be put to sleep on its own contains
  exclusive whole subgraphs that can in turn be put to sleep on their own. The variant
  cache can be structured along that tree. A naive policy such as LRU is a starting
  point; profiling should decide the final policy.

Observed constraints (implementation analysis, 2026-10-23):

- A dormant primitive must still tick in the same block in which its inputs change.
  Those inputs are produced inside the root by upstream primitives, so a variant
  still evaluates the wake condition at that point. Its wake path must handle the
  current block before the boundary replacement takes effect.
- Active primitives still track quiescence through the output-clear scan in
  `emit_primitive_activity_update()`. Variants remove the dormancy branch and the
  dynamic lane compaction in `emit_execution_batch()`. They do not by themselves
  remove the input or output scans.
- The larger saving is a wholly dormant subtree. If skip output is provably constant,
  only inputs at the subtree's boundary with active primitives need a wake check.
- Variants share one `NodeLayout`, so switching between them needs no Front 6 state
  migration.
- Normative reach: the generated Tick root currently owns each primitive's activity
  decision. This proposal shares the dormancy choice with refinement setup code.

The current batch emitter is compatible with this proposal: a variant would supply
compile-time per-lane decisions, and the emitter already folds those into static
spans.

Runtime PGO remains an optional discovery direction rather than a prerequisite for the
architecture.

### Background work for foreground deadlines

The goal is to use as little memory as possible while delivering prepared
inputs before Tick needs them. The current executor reuses valid data where
successive playback windows overlap. It gives Sequential inputs an eight-block
lookahead by default. Optional cache eviction uses output realization, recency,
use count, and size. The existing phase timers do not attribute cost to
individual producers or measure the full lifetime of a request.

1. Measure the fixed cost of a producer call and the cost per unit of work.
   Use work the producer actually performs, such as frames or events produced
   and the number of separate runs. Track queue wait and the cost of publishing
   a ready result separately. Use the playback benchmark to compare straight
   playback, a short loop, and repeated seeks. Record deadline misses,
   recomputation, retained bytes, and resident bytes.
2. Use the estimates to choose how far ahead to prepare and what to retain for
   reuse. Reserve space first for inputs Tick will need soon. Batch adjacent
   predictable ranges when that saves setup work and leaves time for urgent
   requests. Rank optional cached ranges by the recomputation time they are
   likely to save per byte before invalidation. A short loop can reuse an
   expensive range. Straight playback can benefit from preparing that range
   early and releasing it after use. Prefer one shared upstream result when it
   saves more work than retaining several derived copies. Size the reserve for
   temporary delays on workloads that fit the available processing capacity.
3. Use the same measurements to plan `preparation_lead` for positions chosen
   live. Choose the smallest lead that covers measured request-to-publication
   time with headroom under the cache budget. Include cold misses and queue
   delays. Treat sustained overload as a separate capacity problem. Apply the
   chosen lead when compiling a graph. Live updates need a cutover policy for
   outstanding requests and their history.

`constrain_ports()` already accepts expressions such as `lead + 2` for
algorithms that need extra history or output latency. The expression leaves
the request deadline unchanged. GraphJit still chooses one compiled realtime
block for a computed source and zero for a buffered or unconnected source.
The measurements, adaptive reserves, and cost-based cache policy remain open.

### Owner-requested panner investigation, 2026-11-14

Pending measurement work: `q24_icosphere_pan` is slow to load in the owner's
project. The requested improvement is roughly an order of magnitude, including
responsive live input edits. Measure package load, graph compilation, and audio
execution with dynamic inputs separately. Do not assume that the reported load
cost and the cost during a gesture share a cause.

If that target is impractical for the current implementation, investigate another
approach to full spherical panning using the available datasets and research.
No algorithm replacement or quality tradeoff is accepted yet. The associated UI
requests remain in [the Vue follow-up list](vue_client_implementation_stages.md#owner-follow-up-list-2026-11-14).

### Additional Front 16 work on `simple_sine` oscillator batching

On 2026-11-21, a runtime probe loaded an isolated copy of `simple_sine` with
the local Release server and the current cached project packages. The cached
`saw` artifact was `iv_package_saw_a811c086d40cbece.ivpkg.bc` with SHA-256
`1eef633e2e83114f76dd8c859ea4847f842965bca008d211017c1470867197a5`.
Its `module_main` creates 17 independent `SineOscillator` instances. It
supplies each with a detuned `frequency` and a `phase_offset` of `0.25`.
[Saw module](../projects/simple_sine/packages/saw/module.cpp)

GDB traced one complete 256-sample call to `execute_realtime_root` at
48 kHz. It recorded 211 calls to `run_region_specialization` and zero to
`run_step_batch`. The scalar sine specialization received 17 distinct
`RootRegionSpecialization` records, each with the full block. All 17 calls
shared a single code address. The machine code at that address loaded two
adjacent table values from the same table address as the generated LLVM IR
in `region-8-after.ll`.

The IR folds `phase_offset` to `0.25` and still wraps and interpolates each
sample with scalar operations. It converts the table position with
`fptoui double %314 to i64`. On the traced host, that conversion used two
scalar conversions plus correction for the unsigned range. The trace and IR
were collected under `/tmp/iv-saw-batch-v4kwicnz`.
To repeat the probe, use `IV_GRAPH_JIT_PROFILE_DIR` and
`IV_GRAPH_JIT_DUMP_IR=1` for the IR and trace both dispatch functions for
one block. The debugger trace gives dispatch counts only. [Realtime
dispatch](../src/intravenous/graph_jit/graph_jit.cpp#L35765)

#### Proposed optimization and measurements

1. Add an authored `SineOscillator::tick_block_batch` and measure its
   one-lane cost first. `do_tick_block` already wraps an authored batch
   callback in one lane. Bind `frequency`, `phase_offset`, and `out` once per
   oscillator block. Keep the anchor state local until the block ends.
   Evaluate a bounded 32-bit table index. Compare samples and final state
   against the current `tick` for changing frequency, backward seeks, phase
   wrap, and different block splits. [Oscillator](../src/intravenous/basic_nodes/shaping.h)
   and [Tick adapters](../src/intravenous/node/tick.h)
2. If the block measurements justify grouping, prototype one specialization
   for a compatible ready group. Today `build_region_specializations`
   attaches code to individual regions. A grouped specialization needs
   each lane's resolved ports and state, compatible block extents, and
   disjoint writable storage. On the traced host, try AVX2 across four
   oscillators at a time. Keep the one-lane path for the tail and for groups
   that need separate dispatch. [Batch contract](batched_node_callbacks_direction.md)
3. Compare the existing scalar specialization, the block callback in one
   lane, and the grouped specialization. Record the actual lane counts,
   realtime Tick cost, specialization compile cost, and scratch usage.
   Run the comparison with constant frequency and with the project
   automation connected. The probe established the dispatch path. Speedup
   remains unmeasured.

## Architecture refactor follow-ups

_Status notes from the 2026-11-20 source review. The existing design documents
continue to govern observable behavior._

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

<a id="semantic-refactoring-after-core-implementation"></a>

### Semantic refactoring

_Owner decision, 2026-11-29. Start these passes now._

The [earlier plan](./historical/semantic_refactoring_scope_before_large_modules_2026-11-26.md#earlier-start-condition)
deferred the work until after core implementation. Finish one existing
application module before starting the next. Use its current responsibilities
to set the scope. Record issues that require a change between modules so the
review at the end can consider them together.

Run one pass per large existing application module. Use the current module
boundaries to set the scope of each pass. Trace the data and obligations that
cross those boundaries while preserving their ownership and communication
contracts.
[Current module boundaries](./runtime_responsibility_audit.md#directory-layout-and-dependency-boundaries)

1. Read the normative design and identify what the module must preserve.
   Record which events it handles, what information is available at each
   event, who owns the state, and which effects must occur in order.
2. Temporarily put the implementation of the application module into a
   single module or function. Inline its private helpers and bring their
   intermediate values and state into the same scope. Use a sketch or trace
   to help follow the flattened code.
3. Restructure and simplify the code while it is still flat. Move operations
   and state within that scope so their dependencies are visible together.
   Follow what each consumer actually uses from the former helper boundaries.
   Look for information that gets discarded and reconstructed, repeated
   decisions or traversals, and multiple records that track the same state.
   If the flattened code exposes an indirect route, derive a more direct
   algorithm from the required behavior. Justify each reduction against
   ownership, lifetimes, concurrency, and cost.
4. Re-extract submodules, functions, and types from the simplified
   computation. Extract each operation around the contract its consumers
   need. Retain distinctions required by current semantics and established
   future work.
5. Compare the result with the normative contract. Use differential tests
   where the old behavior is required. Measure resource use where a
   simplification changes work, storage, or timing. Record any deliberate
   correction to existing behavior separately.

GraphJit is a priority candidate for a module-wide pass. Sample storage is
one path through that pass. Follow connection analysis, callback scheduling,
delivery routes, and bindings through to storage lifetimes and arena packing.
That scope lets the pass determine whether different stages repeat decisions
or reconstruct information.
[Sample storage audit](./runtime_responsibility_audit.md#sample-storage-planning)

After all module passes are complete, review the boundaries between modules.
Use the resulting contracts and data flows to decide whether to move any
responsibilities or change any interfaces.

#### Working method for tracing dependencies

This is a working draft. Update it when a pass exposes a misleading rule,
a counterexample, or a better way to find the next change.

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

Keep short notes on the clue, the evidence that made a change safe, and
the cases that limited it. Revisit those notes after the pass to see which
dependencies suggest a lasting boundary and which parts of the method
are useful in the next application module.

#### Proposed module order

The first two passes establish what compilation produces and what execution
uses. The next three clarify who owns the graph edit before project-authored
modules add another kind of edit. Each row is a separate pass. Use the
[app-module inventory](./project_graph_application_architecture.md#app-module-inventory)
and the [server composition](../src/intravenous/app/app.cpp#L321) for the native
ownership boundaries.

| Order | Application module | What to follow through the flattened implementation |
| --- | --- | --- |
| 1 | `GraphJit` | A `ConfiguredGraph` and the pinned package revisions through port realization, routing, scheduling, storage, and code emission into a `CompiledGraph`. |
| 2 | `GraphExecutor` | A prepared generation and a device request through transport selection, early Tick, due background requests, cutover, and recording publication. |
| 3 | `NodeInstances` | Construction arguments through `NodeRef` reference order, configuration reuse, and placement and identity in the configured graph. |
| 4 | `GraphConnections` | Authored endpoints through resolution, missing or invalid endpoints, and connection changes on the configured graph. |
| 5 | `ProjectGraph` | An edit through validation, undo, configured publication, compilation, and executable acceptance. Trace graph-scope reads against those same revisions. |
| 6 | `ProjectPersistence` | Committed project state through serialization and replay. Follow the ownership of each saved field and the order of commands that restore it. |
| 7 | `ProjectAutosave` | A committed change through scheduling, saving, failure, and retry. Include its service loop where it calls into persistence. |
| 8 | `Observations` | An interest through address resolution, reconciliation, cancellation, execution generation, and delivery to each client. |
| 9 | `SocketRpcServer` | A request through admission, revision checks, command ordering, reply transfer, and notification delivery. |
| 10 | `SystemAudioDevices` | A device change or callback through logical binding, clock synchronization, buffering, and the call into execution. |
| 11 | `PackageJit` | A build request through source identity, artifact selection, loading, and lifetime of the resulting revision. |
| 12 | `PackageDefinitions` | A completed package batch through accepted revision and catalog publication. |
| 13 | `NodeDefinitions` | Accepted package revisions through node-definition lookup and the snapshot used for construction. |
| 14 | `PackageWatcher` | A file change or explicit rebuild through scheduling, batch refresh, supersession, and publication. Include the service that drives it. |
| 15 | `IvModuleSourceIntrospection` | Source identity through symbolic-node matching, source navigation, and stale replies. |

After the native passes, start with the extension's `WorkspaceSession`.
Follow server lifetime, project revisions, and interactions that span requests.
Next, trace `GraphEditorProvider` from panel input through shared selection and
snapshot delivery. Then trace the webview editor from graph snapshots through
lane layout, port gestures, observations, and presentation updates. That pass
will identify what the main editor and filtered source panel can share.

#### First pass on GraphJit

Take the whole `GraphJit` compilation path as one pass, beginning at
`GraphJit::Impl::compile_impl()`. Keep the implementation together in
`graph_jit.cpp` while the boundaries between operations are still changing.
Derive smaller units in that file from what each operation owns and what
its consumers need. Review extraction into separate app modules later.
[Compilation entry](../src/intravenous/graph_jit/graph_jit.cpp#L6294)

An example raised during review gives us a place to look for the same
problem throughout `graph_jit.cpp`. Check the operations that establish
the same facts, the call sites that use them, and the other sections that
implement similar policies. Keep the file inventory open as the work
proceeds so the visible example does not set the scope of the pass.

Start the review at the compilation entry points. Each should fit on one
screen and show the order in which GraphJit establishes facts, consumes
them, and publishes a result. Give each function a comment that explains
its purpose, each input, and what it returns or changes. The body limit
is 27 physical lines from opening brace through closing brace. The line
limit is 80 columns. When an expression needs several continuation
lines, look for the operation or condition that can be named. Check for
nested control flow, including loops that hide graph traversal. Allow a
single-line guard inside a loop.

Names describe the data a step can actually handle. Continuous storage
can hold types such as `FractionalGlobalIndex`. `Sample` is a specific
value type and matters where an operation requires audio arithmetic.
Trace existing record and enum names to their definitions before deciding
which names can change inside GraphJit.

Use Sample storage as the first trace. Follow an authored input and its
resolved connections through `build_lowering_plan()` and
`build_sample_storage_plan()` to the storage and bindings each callback
uses. Trace a batch rejection and see which records the next trial can reuse.
Follow the Event and background paths before finishing the pass, so each
extracted contract accounts for all of its consumers.
[Lowering plan](../src/intravenous/graph_jit/graph_jit.cpp#L45684) ·
[Sample storage planner](../src/intravenous/graph_jit/graph_jit.cpp#L30833) ·
[Existing findings](./runtime_responsibility_audit.md#sample-storage-planning)

The first reductions separate Tick order and buffer admission from node
declarations. Schedule retries retain the normalized routes and background
bindings. Stack pressure searches reuse rejected storage choices. Cutover
preparation shares the compilation records that both roots read and copies
only the Tick bindings it can change.
[Admission and cutover audit](./runtime_responsibility_audit.md#stack-budget-retries)

Capture the baseline before editing. Use existing tests and selected
`simple_sine` traces for wire conversion, input fallback, detached feedback,
and a cutover that preserves node state. Compare diagnostics, callback order,
storage requirements, and output samples where those form part of the
contract. Measure compile time and render cost for work that moves or
disappears. Use an isolated build when verification needs a new binary.

For review, show which decisions or passes disappeared and which records now
carry the remaining decisions. Include the test and measurement results.
Record any unresolved boundary issue with its owner before starting
`GraphExecutor`.

### Project-authored presentation lanes (2026-11-20)

**Accepted order (2026-11-22).**

1. Build a package-authored WebAssembly marker, publish its catalog entry and
   artifact through the server, and run it in VS Code and the headless client.
2. Move Beats and Click Detector to the same artifact path, then Automation
   Curve. Keep the generic Default lane available in the host.
3. Host the project graph editor in the source panel with query filtering and
   shared addressed selection and presentation state.
4. Add project-authored scopes with public ports and undoable structural edits.
5. In Front 16, measure the one-lane oscillator block callback before trying
   grouped specialization.

The owner requested project-authored presentations and wants the built-in
specialized lanes to use the same public interface. The lane declares the
definitions it presents and supplies header metadata, including an icon.
The host owns the graph, lane header, ports, viewport, and observation budgets.
The plugin owns the contents and local presentation state of its lane.

The [initial review](historical/project_presentation_rendering_review.md)
records the rendering options and sequencing considered before the pilot.

The snapshot needs the selected node, accepted construction data, ports,
display mode, timeline coordinates, and observation results. Reads and
commands must use identities the host grants to the lane. The host checks
edits against the current project revision and returns the outcome to the
plugin. A plugin can save its own presentation state as JSON through the
existing project presentation state path. Closing the lane releases its
observations, gestures, and callbacks.

**Accepted direction and pilot, 2026-11-20.** The host schedules a plugin and
renders standard controls and a programmable scene. The contract uses plain
data so a headless host and a different renderer can use the same program.
Polylines, rectangles, and text use stable IDs. Hit targets identify gestures
without reference to DOM objects. Hosts can offer pointer lock and cursor
return when the platform supports them. Keep exact sample indices as decimal
strings across the boundary. Consider worker-drawn pixels only when measured
work needs a drawing facility beyond the initial scene.

Prove project discovery, worker scheduling, validation, and edit lifecycle
with a project-authored lane and Beats. Automation Curve also needs ordered
relative movement, dynamic modifiers, selection, and release cursor placement
through the common contract. Its current `GraphEditor` drag entry point makes
that migration depend on exercising the portable gesture path first. Keep
the existing curve editor usable during the pilot.

The host keeps one frame in flight for a lane and a bounded input queue.
Replaceable viewport requests coalesce. A completed frame can be stale for
drawing, while its ordered edit commands still need to be delivered. Preserve
these distinctions in any other host that implements the protocol.

The [project presentation guide](project_presentation_plugins.md) describes the
pilot artifact and host behavior. Use the same lane in a headless test to check
the contract without Vue. Before moving Automation Curve, exercise its
rectangle selection, modifier changes during a drag, wheel sensitivity, edit
acknowledgements, retained observation windows, and native cursor placement.
Measure observation copies and worker startup before choosing a bulk data
format or sharing execution across open graph views.

**Automation Curve migration, 2026-11-21.** Automation Curve runs in
`PluginLane` through `createAutomationCurvePresentation`. Its snapshot
includes accepted points and retained min and max observation spans. The
presentation owns selection and the curve draft. The host owns pointer
lock, cursor return, context menus, and the project state write.
`PresentationEditRequests` delivers replies per command so a point edit can
wait for acceptance before sending a dependent edit. The existing saved
scale, pan, and zoom have the same presentation ID and state fields.
The separate Vue curve editor is superseded. Check the native release
position in a running editor.

**Package ownership and lane choices.** A package can ship zero or more
presentations for its own definitions and for public definitions available
through its package dependencies. The provider package owns the presentation,
and the target package still owns the node definition. A presentation
declaration names the target definition and a package-relative artifact.
Resolve the target against the published definition and its owning package
using the same dependency rules as node construction, including the implicit
builtin import. Keep the provider package namespace and presentation ID
together as the saved identity.

The lane picker always offers the host's generic presentation as **Default**.
Show all compatible named presentations, with the provider package to
disambiguate labels. A defining package can recommend one of its own
presentations for a new lane. An alternative becomes available for selection
when its provider package is loaded.
Installing an alternative leaves the existing lane choice in place.
Save that choice by node address in the project presentation data and keep
each presentation's local state under its own identity. If a preferred
presentation is unavailable, use the generic view and retain the preference.

The pilot now reads `packages/<package>/presentations/` and takes one
candidate per definition. A project package directory can contain only
presentations. The client discovers those files directly. The native
package loader skips this directory when it fingerprints and watches
package source files. See the [project presentation guide](project_presentation_plugins.md).

The project graph can show one full lap. The client divides a wide
observation into legal RPC windows and shares the point budget among them.
The presentation host projects all returned spans from a single sample
origin. The presentation data schema for these coordinates is version 2.

An existing backend limit still applies to waveform windows on fast ports.
`GraphExecutor::BackgroundExecutor::process_window` projects a request into
the port's sample lattice before choosing sparse positions.
`FractionalGlobalIndexRange::try_project_onto_lattice` rejects a window if
its native sample count exceeds the integer representation. Removing
this limit requires a sparse projection that preserves project sample
positions through the port's lattice.

Package discovery still needs to publish a catalog from the resolved
packages. The lane selector and the timeline overlay must use the same
selection. Keep node creation defaults attached to the defining package so
changing the lane view leaves creation behavior independent of which
alternatives are installed. Reload an edited presentation artifact without
recompiling the audio graph. To publish presentation-only packages through
the package resolver, add a package declaration that can omit the C++ entry.

**Remote delivery follow-up.** A server could advertise a presentation ID,
contract version, available artifact formats, and content digests with the
node definitions it exposes. The client could select a supported artifact,
authorize execution under its own trust policy, fetch and verify it, and cache
it by digest. A client with no compatible or trusted artifact can use the
default lane with the server's node metadata. Determine the runtime and
package trust model before adding an artifact download route.

A small remote display can use the same frame and input contract with the
plugin running on a companion host. The device can select one node by
address with a physical rotary encoder and request a frame at its screen
size. Scope observations to the displayed lane. The device renders the
returned marks and controls and forwards any edits through the companion.
This gives clients a way to use package presentations with only a renderer
and a transport. Artifact delivery can also support clients that choose to
execute the presentation locally.

**Accepted distribution format.** Distribute core WebAssembly. Keep it as the
sole supported format for as long as it serves the target clients. Additional
formats may never be needed. Version the presentation data schema and the
module calling convention separately. Each artifact declares its format, the
supported ABI and data schema versions, and its digest. If another format
becomes necessary, a package can publish multiple artifacts for the same
presentation ID and the client can select a compatible one. Package
resolution and network delivery stay outside the module calling convention.

**Proposed first binary presentation ABI.**

Use `PresentationSnapshot` and the ordered `PresentationInput` array as the
request and `PresentationFrame` as the response. Specify their wire schema
independently of TypeScript. UTF-8 JSON can be the first encoding. Sample
indices remain decimal strings. The host provides the viewport and
observations, validates the frame, and applies its commands.

For a first binary binding, use a core WebAssembly module with 32-bit linear
memory offsets, plain integer exports, and no host imports. The module
exports its memory plus `iv_alloc(size)`, `iv_free(offset)`, and
`iv_present(request_offset, request_length, response_offset, response_capacity)`.
The host reserves disjoint buffers in module memory and reuses them across
frames. `iv_present` returns a positive byte count on success and a negative
error code on failure. The host checks bounds and frame validity before
using the result. A failed invocation discards the frame and the instance,
so recovery starts from the last accepted host-owned state without replaying
edit commands. Validate this ABI in a browser and a native headless host with
the same small artifact before making it public.

The host renders the scene using its own controls and input devices. C++,
Rust, and other languages can generate an artifact if their selected
libraries fit the ABI and the target runtime's memory and execution budgets.
A later build service could use LLVM to produce target-specific artifacts
before delivery. A target-specific artifact declares its architecture and
runtime requirements and keeps the same presentation data schema. Shipping
LLVM IR to clients would require its own compiler and target profile, plus
an isolation mechanism for compiled code.

**Click Detector WASM checkpoint (2026-11-22).**
The server publishes the bundled Click Detector artifact from
`iv_package.json`. The client gives a project-authored presentation
precedence over the shipped default. Browser and headless workers use
compiled entry points with one shared ABI adapter.

ABI 4 adds bounded trigger-column views, connected input names, lane
mode, and text batches. The host keeps one source of truth for cache
selection, clipped counts, and the circular-time projection. The guest
draws the count and markers. It uses the polyline batch already available
to the marker. The exact `event-timestamps` operation remains available for
diagnostics. A future guest that needs exact event positions or payloads
will need a different observation view.

[Authoring APIs](api/README.md) ·
[Previous ABI 3 checkpoint](historical/project_presentation_abi3_guide_2026-11-22.md)

**Beats WASM checkpoint (2026-11-22).** The bundled Beats presentation
publishes an `IvTimelineGrid` with a rational sample period and a hierarchy
of strides. `PluginLane` projects it for the current viewport and
`usePlayheadSeek` captures the projection's grid for off-screen detents
during a gesture. The settings panel belongs to the guest in both the
Beats lane and the ruler. The host translates typed numeric edits to the
existing node-event protocol and drains their undo gesture on release.
Custom ruler grids continue to observe their actual input events.
[ABI 4 layout and earlier seek design](historical/presentation_abi4_layout_2026-11-22.md)

- `createAutomationCurvePresentation` reads accepted control points from
  `PresentationSnapshot.node.arguments`. The host currently obtains that
  field from `NodeConstructionArguments` JSON. Publish a typed control-point
  view on accepted changes before porting the editor. Keep local gesture
  drafts and selection in the presentation session. The host already keeps
  the min and max spans coherent. Borrow them together, with exact sample
  indices, and keep the same windows allocated across viewport-only updates.
  The editor also receives revision acknowledgements and supplies a cursor
  destination on release. Preserve their ordered delivery independently of
  whether the rendering host displays the resulting frame.

The Automation Curve port still needs typed control-point reads and the
remaining editor interaction capabilities. Exact event payloads from arbitrary streams are a separate
observation interface. The
[ownership explanation](api/explanation/presentation_execution.md)
describes the contracts exercised by Click Detector and Beats.

### Automation Curve boundary audit (2026-11-22)

The presentation host accepts a cursor destination as an exact signed
sample and a lane-relative vertical fraction. `PluginLane` can resolve
it against the current viewport when a release reply arrives after its
drawing was superseded. The host confines the destination to the visible
lane.

ABI 6 generates fixed wasm32 records from reflected node-event schemas.
The host binds the layouts once per artifact and submits typed events with
the existing node-event identities. Per-request acknowledgements reach the
originating worker session. The Placement example exercises a compound
`PlacePoint`, including an exact sample index, interpolation enums,
segment changes, and coincident point ordering.
[Placement tutorial](api/tutorials/presentation_event.md) ·
[Earlier ABI 5 design](historical/presentation_abi5_edits_2026-11-22.md)

`NodeConstructionArguments` still publishes accepted values as JSON.
Publish the matching `expression_schema` and borrow typed accepted
control points and coherent sample windows before porting the editor.

**Waveform input milestone (2026-11-22).** ABI 7 lets package
presentations request `waveform` observations from sample inputs and
outputs. The package catalog carries observation groups and
`completeOnly` to the same subscription path used by the TypeScript
presentation. Both renderers share Region projection, including the
signed seam and native sample pace. The WASM view retains exact native
sample indices and uses viewport-relative offsets for drawing.
[Waveform binding](api/how-to/presentation_packages.md#bind-a-waveform-input-or-output)

**Constructor read friction.** The graph scope reads
`ConfiguredNodeInstance::read_construction_arguments` for root instances.
It publishes `NodeConstructionArguments::json` as one array, and one
unreadable value prevents publication of the entire array. Expanded
children currently receive their definition ID but no construction
values. A symbolic lane can describe several members with distinct
values. A typed read needs a schema and an availability state per
argument, and a resolved invocation that owns those arguments. A live
`NodeRef` is a graph-builder value. The host needs an explicit policy for
a serializable reference when one exists, and for a symbolic lane whose
members disagree. ABI 10 carries a per-binding availability state, and the
graph scope sends integers outside JavaScript's safe range as decimal strings.

**Automation Curve WASM port.** The builtin package publishes the editor as
`builtin/automation_curve`. Its guest reads accepted `Point` records, keeps
the active draft and selection in its session, and sends typed node edits.
ABI 9 provides general styled marks, context controls, input ordering,
snap candidates, and cursor return. The host projects seconds ticks and
retains waveform observations for the two bounds. The worker and headless
client load the same artifact. The TypeScript edit model remains in test
fixtures as a reference during migration of its edge-case coverage.

### Automation Curve event contract proposal, 2026-11-23

The owner reports that three Automation Curve lanes in `simple_sine` show
lines where they expect curves. The lanes also lag while the owner pans.
The cause of the wrong geometry still needs a runtime comparison. The
redesign below is a proposal for the presentation boundary.

#### Source evidence

`TimelineScopePresentation` already owns the current sample window and
applies each pan there. `PluginLane` includes that window in a
`PresentationSnapshot`. `AutomationCurve::present` then builds the curve,
the bounds, and the hit targets in pixel coordinates. `PresentationScene`
converts each new packed polyline to an SVG point string.
[Timeline window](../vscode/client/webview/graph/TimelineScopePresentation.vue#L216) ·
[Guest frame](../src/intravenous/builtin_packages/builtin/presentations/automation_curve.cpp#L714) ·
[Scene](../vscode/client/webview/presentation/PresentationScene.vue#L7)

`PresentationPluginSession` retains pointer inputs and replaces its
snapshot as the viewport moves. The next worker call combines those
inputs with that snapshot. A pointer coordinate from an earlier viewport
then reaches the guest with the later viewport. The guest uses the one
viewport to interpret the whole batch. The session also rejects drawing
from replies whose viewport changed in flight. During continuous pan,
the host can reject each new drawing and keep showing the old pixels.
[Session](../vscode/client/src/presentationPluginSession.ts#L57)

#### Events and the data at their source

| Event and source | Data at the source | Receiver and effect |
| --- | --- | --- |
| `ProjectGraph` publishes an accepted node invocation | `NodeAddress`, accepted definition, constructor points, sample rate, and committed revision | The presentation replaces its accepted curve data. It keeps the exact sample indices, point IDs, ordering, values, interpolation, and tension. An unreadable invocation stays distinct from an accepted empty point list. |
| The timeline changes its viewport | Exact sample origin, origin fraction, span, lane dimensions, and the local value-axis settings | The host clips and projects retained data for the new viewport. It requests more data if a needed interval is missing. The host displays available overlap while it waits. |
| The browser receives a pointer action | The hit target from the displayed projection, its stable point ID, the pointer position, and the transform at pickup or movement | The host resolves the input in the coordinate system that applied when it arrived. The guest receives the target, gesture identity, exact sample position and value, modifiers, and relevant snap candidates. It interprets the edit against its accepted data and draft. |
| The guest emits an edit | The typed node event, its request identity, and its active gesture | The host submits the existing node event through `PresentationLaneEdits`. The server checks the target and applies the edit through the root node interaction. |
| The server completes an edit or publishes a new invocation | The edit reply identifies the request and its accepted revision or error. The publication contains the accepted values. | The presentation uses the reply to settle the request. It uses the publication to replace the accepted data. It keeps a confirmed draft visible until that publication includes the edit. The two messages can arrive in either order. |
| `PresentationObservations` receives a window | Port, exact window, samples, coverage, and the identity of the observation snapshot | The host retains compatible windows for `min` and `max`. It projects their overlap with the current viewport. It tracks pending data, empty coverage, and unconnected ports as distinct conditions. |
| The host begins history navigation or loses the connection | Lane, session, and the gestures or requests that the host interrupts | The guest retires affected drafts and gestures. A reply from that session cannot reopen a retired gesture. Accepted points arrive from the next authoritative publication. |
| The user commits a lane view setting | Local pan, zoom, display mode, or ruler preference | The host persists the view settings at the commit boundary. The view state carries no accepted points or sampled output. |

#### Drawing and edit ordering

Retain curve segments in sample and value coordinates. The guest can
derive these segments when the accepted points or an edit draft changes.
Each segment carries its exact endpoints, outgoing interpolation, and
the data needed to evaluate it. The host projects the segments for the
current viewport. It also projects the corresponding point IDs for hit
testing. Subtract sample positions in integer arithmetic before converting
relative distances for drawing. If a range request is needed, it names the
sample interval and resolution. The host keeps projecting every interval
it already has while the request is pending.

Use one interpolation implementation for the runtime and the
presentation. The runtime `Curve::Segment` and the presentation `Arc`
currently calculate their own tangents and values. The common code must
preserve cyclic order, equal-sample jumps, half-open coverage, and empty
segments. Keep the authored curve available when bound observations lag.
When an output preview depends on incomplete observations, draw only the
intervals for which the necessary data is available.
[Runtime segment](../src/intravenous/basic_nodes/automation.h#L277) ·
[Presentation arc](../src/intravenous/builtin_packages/builtin/presentations/automation_curve_drawing.hpp#L7) ·
[Curve semantics](automation_and_suspendable_coverage_direction.md#1-points-describe-outgoing-segments-on-the-circular-domain)

A pan can replace an older pan before a frame. An ordered gesture still
delivers its begin, finish, cancel, and replies. It can combine moves when
it preserves their meaning. The host must capture the input coordinates
before it combines events. A slow drawing result can still supply data
for a compatible sample interval. Compatibility depends on the accepted
invocation, the draft if present, and the observation snapshot it used.

#### Implementation dependency

The current WASM output records carry viewport-specific drawing. An SVG
transform can move their pixels during pan, but it cannot recover unseen
segments or evaluate the curve after a nonlinear value-axis change. A
separate Automation Curve renderer in Vue can solve that locally, at the
cost of another presentation contract for the headless runner. This
proposal adds retained timeline data to the shared host and guest contract.
Automation Curve supplies the first use. The browser and example runner
must use the same projection and input conversion rules.

Define the segment data and projection first. Then connect input capture,
accepted publications, observations, and gesture retirement to that data
in one feature. Compare the four `simple_sine` lanes with native curve
evaluation across the sample boundary and at coincident points. Exercise
a continuous pan with the worker delayed. The ruler, curve, and hit
targets must move together over retained intervals. A gesture captured
before a viewport change must still edit the position the user picked.

#### ABI 11 implementation attempt, 2026-11-23

Automation Curve publishes `IvTimelineCurvePoint` records grouped by
exact sample index. The worker transfers the point data when its
generation changes. The browser and headless runner use the same
projection for authored curves, observed bounds, and hit targets.
An idle horizontal pan at the same layout reuses this data. Node
publication, edit replies, pointer input, and scale controls still run
through the guest. A pointer press carries its viewport and value axis.
Waveform spans carry their own sample origin.
[ABI](api/reference/presentation_c_abi.md#retained-timeline-curves) ·
[Projection](../vscode/client/src/timelineCurvePresentation.ts)

The runtime and guest share tangent calculation. The TypeScript host
evaluates the Bézier segment from the transferred endpoint derivatives.
The host still samples projected curves and produces SVG polylines. The
build, runtime comparison of the four saved lanes, and continuous-pan
measurements remain pending.

### Release package portability

**Policy for future distribution (2026-11-22).** A package release may
contain prebuilt server artifacts and presentation WASM. Source is optional.
A package built from source remains useful for live editing and for targets
without a compatible prebuilt artifact. Source introspection runs when the
package is built. A compatible artifact carries the resulting metadata for
runtime use.

Identify each server artifact by target ABI, CPU baseline and required
features, Intravenous package ABI, and supported LLVM version. Build releases
against an explicit CPU baseline. Local builds can specialize for the build
host. The server bundle must include the finalized LLVM, the native node-code
object, and the generated metadata required by the loader. Select or reject
the bundle before loading it based on that declared compatibility. Keep the
presentation WASM independently versioned by its presentation ABI so the same
WASM can serve clients across those server targets.

**Current implementation.** The node-code finalizer uses the build host's
CPU and features. The build cache's host key already prevents reuse across
incompatible local builds. Choosing a release baseline and distributing
compatible artifact sets are future work. See
[finalization](../package_tools/iv_package_finalize.cpp) and
[artifact loading](../src/intravenous/module/loader.cpp).

**Continuous edit scheduling review.** `ProjectGraph` already kept one
replaceable `pending_graph_compile_` request. An in-flight compile could finish
and still fail the publication checks if a newer configured graph or
observation plan had arrived. This could leave Custom beat-grid observations
waiting during a stream of edits. Pacing full-state preview edits reduced the
pressure, and activation let pending observation windows retry sooner.

Consider letting one in-flight preview checkpoint reach a usable execution
state, then taking the latest queued checkpoint. Keep ordered project
mutations and undo effects intact. Before changing the publication checks,
define which in-flight checkpoints remain eligible after a conflicting edit
or seek. An `ObservationWindowQuery` resolves its port against a specific
configured graph, so resolving, evaluating, and delivering an intermediate
window must retain that graph's generation throughout. A new query must use
that generation's port mapping. Test a drag whose updates arrive faster than
compilation and verify that it produces observations before release and
eventually observes the final checkpoint.

**Execution checkpoint implementation.** `ProjectGraph` retains the newest
configured snapshot for edits and graph scope. The compile worker finishes its
in-flight build against the executor's accepted predecessor. One compiled
checkpoint can await activation, and newer configuration replaces the single
waiting compile request. If preparation fails, the worker takes the waiting
request against the surviving predecessor. An observation window resolves its
address against the active checkpoint and carries both configured and execution
generation to background evaluation. The client uses the observation frame to
advance its readings and preserves the last compatible plot while a replacement
window is pending.

## Dependency summary

The main execution path is approximately:

```text
                           +--> 2 batched callbacks -----------------+
                           |                                         |
1 port realization --------+--> 3 Region/Coverage ----+              |
       |                   |                          |              |
       |                   +--> 7 GraphJit semantics |              |
       |                                              |              |
       +----------------------> 6 revision continuity|              |
                                                      |              |
existing background -------> 4 background->Tick -----+              |
                                |                     |              |
                                +--> 5 capture        |              |
                                                      v              v
                                           8 application/executor integration
                                                      |
                                                      v
                                               measured baseline
                                                      |
                                                      v
                                         12 scoped builder migration
```

The main control-plane path is approximately:

```text
9 restricted configuration language ---> 10 project persistence/mutations
             |                                      |
             +-----------------> 13 semantic events-+
                                      |
                                      v
                              14 presentation/controls

10 project APIs + 13 semantic events ---> 15 session/transport
```

Front 11 (package provenance/caching) can proceed largely independently. Front 16
should consume measurements from the integrated system rather than setting semantic
requirements for earlier fronts.

## Integration checkpoints

The fronts should integrate through a few explicit checkpoints rather than by waiting
for every neighboring project to finish:

1. **Resolved-port checkpoint:** front 1 publishes a stable realization object; fronts
   2/3/4/6/7 consume it.
2. **Normalized-callback checkpoint:** front 2 publishes unconditional scalar/batch
   compiler operations; GraphJit scheduling no longer inspects authored callback shape.
3. **Random-access checkpoint:** front 3 publishes the canonical Region/Coverage
   ownership/versioning interfaces; fronts 4/5/6 stop depending on fixed-width
   storage assumptions.
4. **Execution checkpoint:** fronts 4/6/7 provide enough correctness for front 8 to make
   `GraphExecutor` the normal application path while retaining separate internal realtime/background actors.
5. **Configuration-value checkpoint:** front 9 publishes the restricted parser plus
   typed/structured value representation; fronts 10/13 share it for persistence and
   replacement.
6. **Semantic-control checkpoint:** fronts 10/13 publish transport-independent typed
   APIs; front 15 provides multi-client/session transport without duplicating domain
   logic.

Temporary adapters are acceptable between checkpoints. Shared ownership of the same
semantic rule is not.
