# Sequential Port Storage And Connection Planning

> **2026-11-30 accepted design change:** [Connection Delay And Weighted Latency Compensation](./connection_delay_and_weighted_compensation_direction.md).
> The new direction supersedes the authored extra-delay, compensation exclusion, and necessary-cycle rules below. The output finalization and as-if private input-window contracts remain; derive physical read delays and in-flight windows from the weighted constraints instead. The old `.detach()` storage/identity descriptions are current-source context pending the complete migration, not the new interface.
> Logical Sequential displacement follows the shared trajectory rather than arithmetic on `ctx.index`. Preserve the logical authoring coordinate strip, coverage and disposition through physical storage/finalization; refer to [Global Indexing](./global_indexing.md#sequential-execution-order).
> [Pre-change snapshot](./historical/connection_delay_before_weighted_compensation_2026-11-30/sequential_port_storage_planning.md).

_Status: current design direction for whole-project Tick execution and sequential-consumption sample/event lowering._


> **Random-access representation boundary:**
> [Random-Access Port Data, Audio Value Types, And Input Contract Direction](./random_access_port_data_direction.md)
> defines `ContinuousRegion<Value>` and `ContinuousCoverage<Value>` as the node-facing
> continuous representation. Sequential materialization reduces their logical Region
> contributions with the target input's initializer and combiner.

Related documents:

- [DSP Execution And Storage Glossary](./dsp_execution_storage_glossary.md)
- [graph_jit_direction.md](./graph_jit_direction.md)
- [builder_lowering_pipeline_design.md](./historical/builder_lowering_pipeline_design.md)
- [coverage_and_background_evaluation.md](./coverage_and_background_evaluation.md)
- [realtime_background_execution_and_queues.md](./realtime_background_execution_and_queues.md)
- [intravenous-llvm-hot-reload-and-whole-graph-design.md](./historical/intravenous-llvm-hot-reload-and-whole-graph-design.md)

## Core rule: a connection is not a buffer

`ConfiguredGraph` describes the graph that should exist. A sample/event
connection is logical dataflow semantics, not a declaration that a storage
buffer must be allocated.

At the buffer level there are only two storage locations: the generated
root's fixed stack frame and persistent `NodeStorage`. They produce three useful
plans: a buffer stored entirely on the stack, a stack working buffer plus exactly the
history/latency carry that must persist in `NodeStorage`, or an entire persistent
buffer in `NodeStorage`. This applies to an event stream and, independently, to
each sample channel group.

Aliasing, direct forwarding, fan-in, conversion, feedback delay, and SCC work
placement are operations over those buffers, not additional storage plans. LLVM
may subsequently eliminate a buffer or scalarize it, but storage planning does
not depend on that optimization.

The compatibility runtime may continue to use ring-buffer-backed
`InputPort`/`OutputPort`/shared-port objects. That implementation must not become
the semantic contract of `ConfiguredGraph` or the generated whole-project
kernel.

## Node-facing Tick APIs express logical access

A node author should use the same `tick_block()` port API regardless of the
chosen storage representation.

Conceptually:

```cpp
auto input = ctx.input<"input">();
auto output = ctx.output<"output">();

output[i] = process(input[i]);
```

These are the complete authored port-entry points:

```cpp
ctx.input<"input">();
ctx.input<0>();
ctx.output<"output">();
ctx.output<1>();
```

An integer is the port's declaration index across the node's single input or
output schema; sample and event ports do not acquire separate public index spaces.
The name overload resolves to that same declaration index at compile time. The
returned facade is statically specialized for the declared port kind and contract,
so a port kind may add meaningful operations without introducing a parallel way to
perform an operation shared by all ports.

`TickContext` does not expose public `inputs`, `outputs`, `event_inputs`, or
`event_outputs` ranges. Concrete `IV_NODE` schemas are constexpr and fixed-arity;
generic node algorithms expand their declaration indexes at compile time. The
reflected sample/event spans remain private invocation bindings used to construct
the facade selected by `input<...>()` or `output<...>()`. Consequently a node with
no Tick/persisted output has neither recording state nor a dynamic recording check
on any ordinary output write.

must not mean "index a ring buffer." It means "access the logical port
at this sample position inside the statically legal Tick window."

The retained package LLVM should expose/invoke simple recognizable port access
operations that `GraphJit` can specialize after the whole graph is known.
Avoid forcing the node ABI through runtime virtual calls, erased function
pointers, or a required persistent buffer object when the compiler can resolve
the access directly.

After inlining, LLVM must be free to eliminate even a planner-selected transient
materialization when SSA/SROA/loop optimization proves it unnecessary.

The planner therefore chooses the **minimum correct storage requirement**, not a
mandatory final machine representation.

### Pace-aware `tick_block()` contract

Generated Tick execution projects one root interval independently onto every
Sequential continuous input and output. It does not impose one common transported-value
count on every port. The superseded equal-block implementation status is preserved in
[Port Realization Status Before Type-Owned Tick Execution](./historical/port_realization_status_before_type_owned_tick_execution.md).

Port pace is resolved by GraphJit from the node's `constrain_ports()` relations and
graph connections before storage planning. It is a power-of-two transport factor,
represented and solved as a signed base-2 exponent, not resampling. Generated Tick
execution selects one half-open interval in the shared dyadic global-time domain. A
rate-changing node may therefore consume and produce different numbers of values in
that same temporal interval, including zero values on a sufficiently slow port.

The specialized `TickBlockContext<Node>` exposes the resolved amount per port:

```cpp
auto input_count  = ctx.input<"in">().block_size();
auto output_count = ctx.output<"out">().block_size();
```

The corresponding block/span accessor covers that same number of transported values.
For scalar `Sample`, this is the number of samples. For an FFT-block port,
`block_size()` is the number of FFT blocks while `size()` is the number of complex
frequency bins in each block.

A Sequential input whose resolved history is nonzero additionally provides the
contiguous history-inclusive `block_extended()` view.
`block()` contains only the newly consumed `block_size()` values;
`block_extended()` contains the preceding `history()` values in Tick invocation order
followed by that current block. The preceding values remain adjacent across a
pause/resume, seek, loop, or other global-coordinate seam even though their global
coordinates need not be adjacent to the current block. This is a Sequential view, not
a Region/Coverage object. The planner may
alias producer/circular storage directly when the requested range is already contiguous,
or materialize only that finite range into transient storage when wraparound or another
layout would otherwise make it non-contiguous. Node source does not need to copy overlap
windows into `State` merely to call a contiguous-buffer FFT library.
The operation remains available when `history() == 0`; in that case it is exactly the
current block and does not require history materialization.

Examples:

```text
2x oversampler
    input.block_size()  = N
    output.block_size() = 2N

STFT with hop 512
    audio_input.block_size() = 512K
    fft_output.block_size()  = K
```

GraphJit computes these counts from the selected dyadic interval and each port's
resolved exponent. The exact Q64.64 execution coordinate preserves correspondence
across arbitrary root callback subdivision without retaining a partial actor firing
between callbacks. A port may legitimately receive zero values for an interval;
algorithms needing earlier values use declared history and `block_extended()`.
Resampling and non-power-of-two conversion remain explicit DSP and are not implied by
pace.

### Global coordinates and physical Sequential cursors

Every Tick and Tock node observes one coordinate type: `FractionalGlobalIndex`. Tick
normally advances it, but resume or a running seek may make it jump; a
paused seek changes only the playhead. This does not reset the Tick
graph's Sequential state.

Physical continuous rings and compact carries use compiler-owned linear value cursors,
not projected global index bits. Generated execution maintains one cumulative cursor
for each resolved dyadic pace used by the generation. For an SCC or primitive slice it
derives the slice's physical beginning from the root callback's pace cursor plus the
number of global-lattice values in the preceding root prefix. It advances each pace
cursor once after the complete root callback.

This separation has three required consequences:

- `begin()` and the node callback index remain global `FractionalGlobalIndex` values;
- `value_index()` remains the global-lattice index associated with the current
  node-visible position; and
- `get()`, `block()`, `block_extended()`, output revision, feedback, and carry address
  physical storage through the hidden Sequential cursor.

The hidden cursor is shared by pace domain rather than allocated per connection or
detach. A feedback writer also distinguishes initialized prehistory from source values
that have actually been authored. Fresh and migrated producer state may have different
authored frontiers at generation activation; allocated bytes alone are not evidence
that a source value is valid. The implementation stores one saturating authored extent
for each producer whose output-revision horizon is observed by any detached branch.
All branches from that producer share the extent. Within an SCC callback, the usable
extent is the migrated/prior-root extent plus the projected value count in the root
prefix preceding the current slice. The stored extent advances once after the complete
root callback, so mutable warm-up state scales with relevant producers rather than
detach connections.

Sequential events require the same invocation-order rule but retain explicit global
timestamps in `TimedEvent`. Their seam mapping must preserve both facts: retained order
for Sequential delivery and original global position for persistence/Random Access.
That event representation work remains a named dependency rather than a reason to add
a second node-visible time type.

A node defining pointwise `tick()` may be lowered only when the configured graph
revision resolves its relevant sequential ports to a compatible equal pace. That
legality check belongs to graph compilation because constructor/configuration and
surrounding graph constraints can affect the result. Failure rejects the new revision
and reports a diagnostic rather than requiring source introspection to reject the C++
definition. Nodes that can legitimately operate with heterogeneous paces should
implement native adaptive `tick_block()`.

Equal pace does not imply one shared physical address. The generated pointwise loop
applies its current value offset to each port binding's own hidden Sequential beginning.
This permits an invocation-local persisted/materialized playback ring and a live output
ring to use different physical origins while the node still observes one semantic
global value position.

The pointwise and block callback facades expose only operations that have meaning for
their callback shape. Pointwise `tick()` does not expose `block()`, `block_size()`,
indexed current-block access, block event subranges, offset event insertion, or bulk
block output. It does expose `block_extended()`: for a point callback that view is the
declared Sequential history followed by exactly one current value. Native
`tick_block()` exposes the block operations, and its `block_extended()` uses the same
definition and function signature with the complete projected current block. Common
point/block operations are one shared API rather than analogous operations with
different names or signatures.

Resolved pace domains determine transported-value cadence. They do not change the
project sample rate. `ctx.sample_rate` remains the same project/execution parameter for
every node, including nodes with faster or slower port lattices. Per-value sample
support remains type-owned geometry and does not become another constrained rate.
Fractional sample-rate conversion is deferred and, when introduced, must be explicit
DSP rather than a consequence of pace. The earlier per-port sample-rate-basis proposal
is preserved in
[Per-Port Audio Sample-Rate Basis Proposal](./historical/per_port_audio_sample_rate_basis_proposal.md).

### Planned batched Tick callback contract

[Batched Node Callback Direction](./batched_node_callbacks_direction.md) defines the
first-class `tick_block_batch()`/`skip_block_batch()` API and the normalized trait
helpers used by GraphJit. Batch compatibility is decided only after pace/size/history/
latency realization: all lanes in one native Tick batch have the same callback-facing
resolved realization and therefore the same per-port block extents for the selected
invocation quantum.

For a node authored as pointwise `tick()`, the traits-generated batch operation is
sample-major/lane-minor so the inner loop contains independent instances of the same
pointwise operation. For an authored `tick_block()`, the default batch adapter is an
ordinary lane loop over `do_tick_block()`. A native `tick_block_batch()` remains legal
with one lane, so GraphJit always retains scalar fallback without inspecting authored
callback shape outside the traits layer.

Batch scheduling may prefer to make several same-realization nodes ready before
executing them together. That scheduling choice must not change storage correctness:
all normal history, latency, feedback, liveness, and per-port pace dependencies are
still satisfied before a lane enters the batch.

## Persistent realtime generation state uses one `NodeStorage` allocation model

Persistent **audio-thread** storage selected by whole-project lowering must feed the
existing `NodeLayout`/`NodeStorage` machinery rather than create a second persistent
graph-kernel arena. The generated project behaves as a zero-input, zero-output root
node whose `declare()` operation declares constituent realtime `State` plus
root/compiler-owned audio-thread persistent regions into one `NodeLayoutBuilder`.
`RealtimeExecutor` owns the resulting single packed realtime `NodeStorage`; invocation-local
temporaries belong to the generated root's fixed stack frame.

Project-owned data that must survive from one **audio-root execution call** to
another belongs in that layout. This includes history/latency carry, full fixed
persistent port buffers selected for realtime access, feedback state, `State`, and
activity state. Tock-owned `State` does not: it is separately owned by the
background runtime and may use dynamic allocation. Background workspaces are also
sidecars even when bounded/reusable.

Invocation-local port temporaries do not acquire persistent ownership merely
because their maximum size is known: the generated root should reserve them in its
fixed stack frame, subject to a compile-time stack budget, or choose a full
`NodeStorage` representation for that port group. The audio thread never grows
either storage class dynamically.

The builder should expose a low-level aligned raw-region declaration operation
for generated root code. Unlike authored `local_array()`, such a region need not
correspond to a typed `std::span` field; generated LLVM may address it by the
constant offset fixed by the completed layout. It is still an ordinary
`NodeLayout` region and participates in the same one-allocation ownership model.

Storage region order is a compiler choice and may be selected for locality of
the optimized tick/access programs. Lifecycle order remains a separate
`NodeLayout` concern derived from declaration dependencies. Compiler-owned raw
regions that require a defined fresh value must declare a raw-region initializer
and receive that value through `NodeStorage::initialize()` before activation; the
generated Tick root must not substitute a first-call/run-once guard.

Truly request-sized caller data whose maximum size is not known at graph compile
time is not a legal backing strategy for Tick execution. It belongs to a background
request boundary and does not justify a second persistent project storage
abstraction.

## History and latency are semantic windows, not storage classes

Node source should not need different `tick_block()` code merely because a port
uses history or latency.

History/latency analysis determines what values must remain observable and for
how long. These extents are resolved realization constraints, not necessarily constants
in the static port schema. The storage planner then chooses an implementation.

For example, if a stream needs four past samples and a 256-frame current block,
a legal implementation may be:

```text
4 persistent carry samples
+
256 transient current-block samples
```

rather than one large persistent ring.

For larger windows or cost profiles, a ring may be cheaper. Feedback may impose
its own persistent state. Some latency can be represented by scheduling/state
choices rather than by materializing every logical edge.

The compiler should make that decision from graph facts and a cost model rather
than exposing a storage choice in the node declaration.

### Overlap FFT startup and output revision

For an FFT window length `N=1024` and hop `H=512`, a complete-window implementation
needs 512 samples of Sequential input history. The first invocation has only the current
`[0,512)` samples. There are two valid authored startup semantics:

- **zero/neutral prehistory:** treat `[-512,0)` as freshly initialized input history,
  compute an initial padded FFT immediately, and require no extra output latency; or
- **full-real-data startup:** do not finalize an FFT until `[0,1024)` has actually
  arrived. The first output slot remains provisional/unfulfilled and a one-FFT-block
  latency lets the next invocation revise/finalize it through the generalized equivalent
  of `OutputPort::update()`.

The latter has `input.history() = 512` and `output.latency() = 1` for this particular
`N/H` relationship. The choice is observable node semantics, not a storage-planner
optimization. Storage planning may still alias the history directly or materialize a
contiguous `block_extended()` transient as required.

Because these extents are realization constraints, replacing/recreating a node in an
`on_message` interaction can change them. A successor FFT configuration may therefore
change size, pace, history, and latency together; graph recompilation replans storage
and migrates the still-visible overlap of surviving node-owned port state.

## Port windows are semantically node-owned even when storage is shared

The configured/resolved history/latency requirements should be interpreted by an **as-if private
state** rule. For graph-revision semantics, each concrete node behaves as though its
port windows were ordinary state owned beside its nested `State`:

- a Sequential input owns the resolved values in its history window and its
  in-flight values: the values its sources have already finalized that its read delay
  beyond their output finalization latency has not yet let it read. The resolved
  physical read latency, not the authored logical delay, determines this extent;
- a Tick sample output owns its last `history + latency` authored values before its next
  tick. Storage files each value at the index it was authored for; latency only marks
  the newest `latency` of those values as still revisable through
  `OutputPort::update()`, and each consumer observes them through its `read_latency`;
  and
- a Tick event output owns the events at its last `history + latency` positions before
  its next tick. Latency only marks the newest `latency` positions as still open to
  further events, and each consumer observes them through its `read_latency`.

Newly settled (2026-11-09): sample and event streams follow one lifetime and ownership
model; see "Sample and event streams share one lifetime and ownership model" below. The
superseded text, under which a Tick event output stamped events at or after its next
tick and owned that future window separately, is preserved in
[historical/event_output_future_window_2026-11-09.md](historical/event_output_future_window_2026-11-09.md).

Newly settled (2026-11-07): a Tick sample output has no state at or after its next
tick. The superseded finalization-index text, which filed each value at
`index + latency`, is preserved in
[historical/tick_output_finalization_index_2026-11-07.md](historical/tick_output_finalization_index_2026-11-07.md).

Newly settled (2026-11-08): a Sequential input reads its source at
`index - read_latency`, where `read_latency` is the source latency plus the input's
compensation `c`. At a cutover position `P`, the source values in
`[P - read_latency, P - source latency)` are final and not yet read. The input owns
them as positions `[P, P + c)` of its own timeline, so it owns one window
`[-history, c)`: its history, then its in-flight values. The extent rule below
applies to the whole window, in the input's own timeline:

- compensation that grows from `c` to `c + d` keeps the `c` in-flight values, exposes
  `d` fresh positions after them, and the source's values continue after those. The
  input hears no value twice and loses none;
- compensation that shrinks from `c` to `c - d` discards the newest `d` in-flight
  values;
- a source whose own latency grows by `d` exposes `d` fresh positions in the same way.
  The source's later revisions of values the input already holds do not reach it;
- a rewired input plays its in-flight values from the old source first. The new
  source's values follow them, entering as the new source finalizes them; and
- a composed input's in-flight value at a position combines the contributions its
  sources have already finalized for that position. A source added by the edit
  contributes from the positions it finalizes after the cutover.

The same holds for the resolved read delay beyond the source's finalization
latency. Under the 2026-11-30 direction, `c` in the input-window notation above
counts that physical in-flight extent, not the authored `.delay(L)` amount.
The earlier extra-delay interpretation is superseded.

A fresh position of an input's window holds what freshly initialized storage would
hold there. The 2026-11-30 direction requires a defined logical prehistory for
authored delayed Sample contributions and empty Event prehistory. Map that
prehistory to resolved physical storage without changing the function. Ordinary
fresh positions retain the input's `neutral_value`. The exact mapping and
initial-value defaults are implementation prerequisites in the new direction.

The superseded text, under which the input owned only its history, is preserved in
[historical/input_owned_history_only_2026-11-08.md](historical/input_owned_history_only_2026-11-08.md).

### Sample and event streams share one lifetime and ownership model

Newly settled (2026-11-09, human co-author). Every rule in this section, and every
rule elsewhere about which positions a port owns, when data at a position becomes
final, how a read delay (source latency, compiler-owned compensation, or an authored
`detach()` delay) moves data from a producer to a consumer, which state survives a
graph edit, and how that state is identified, applies to sample streams and event
streams alike. In those rules, "value" means the data at one position: one sample for
a sample stream, and the events at that position for an event stream.

The two stream kinds differ in exactly these three ways:

1. **What one position holds.** A sample position holds one value, and authoring it
   again overwrites it. An event position holds a set of events, and authoring adds an
   event to it; an authored event is never removed or changed.
2. **What a fresh position holds.** A fresh sample position holds the initial value
   of the authored delayed contribution where applicable, otherwise the input's
   `neutral_value`. A fresh event position holds no events.
3. **How several contributions to one position combine.** Sample contributions sum
   through their conversion coefficients. Event contributions merge: events are
   ordered by position, then by semantic source index, then by the order in which
   their source authored them.

Their storage representations differ freely; any other difference in the lifetime or
ownership of the data in a stream is a defect against this section. In particular:

- an event input reads its source at `position - read_latency`: an event its source
  authored at `P` reaches the input at `P + read_latency`;
- latency compensation equalizes the path latencies of a node's event inputs together
  with its sample inputs, so a node's inputs observe aligned positions whatever their
  stream kind, with the authored logical displacement of each contribution
  preserved. The 2026-11-30 weighted model applies to all Sequential dependencies,
  including edges within feedback SCCs. It replaces the 2026-11-10 rule that
  excluded authored feedback edges from automatic compensation;
- an event input owns its history and its in-flight events: the events its sources
  have already finalized that its read delay beyond their latency has not yet let it
  read. The extent rules above apply to them unchanged; and
- a `detach()` on an event connection is identified like one on a sample
  connection: by its producer port, then by its consumer port, then by its latency
  (and, for a sample stream, its initial value).

This is an effect requirement, not an allocation requirement. The steady
storage planner may satisfy several conceptual port states using one producer ring,
may let a consumer history view alias producer storage, and may eliminate dedicated
state entirely when the required values are directly addressable. Those are valid
optimizations only while they remain observationally equivalent to private node-owned
state across graph revisions.

A connection edit therefore changes future routing, not the past owned by a surviving
port. If `A.out -> C.in(history=H)` becomes `B.out -> C.in(history=H)` at position `P`,
then `C.in[P-H,P)` initially remains the resolved history C saw through the old graph.
The same applies to fan-in: historical composed values belong to the destination
input, not to whichever producer set happens to feed it in the new revision.

A graph-version transition may temporarily duplicate data that steady execution had
shared. For example, if old C history was merely a view into A's producer ring while
new steady C history can be a view into B's ring, the transition realization may copy
C's still-visible old history into a small carry. That copy is allowed to coexist with
other copies of the same source data; avoiding steady-state copies is the
optimization objective, not avoiding migration-time copies.

For a surviving port whose required extent changes, preserve the overlapping valid
semantic range. Shrinking history/latency may discard values that cease to be
observable. Growing it preserves the previously owned range and initializes the newly
exposed portion according to ordinary fresh-state semantics; do not fabricate old
consumer history from unrelated source persistence merely because source data happens
to exist.

The stable migration identity belongs to the concrete node port. Once the owner
has been matched across revisions, the port keeps its state by its unique nonempty
name within its direction and kind. Include the configured index for unnamed ports
and duplicate names. Retain the channel index or event stream and state role as
part of the key. Port incidence, connection IDs, allocation indices, storage kind,
capacity and offsets describe each realization. A plan that shares or elides a
state piece retains metadata for reading the semantic window during a later graph
transition. See the [earlier positional rule](historical/positional_port_migration_identity_2026-11-23.md).

Newly settled (2026-11-09, human co-author): observable state survives an edit exactly
when its owner is identified in both graphs. New anonymous concrete nodes start
with fresh state, including the compiler-owned storage that holds their outputs.
A `detach()` is a first-class
structure, not a node. Its structures (delayed timelines, alignment rings) are
identified by its producer port when that port has an identity; then also by its
consumer port, when that port has an identity and the producer port is missing or does
not tell the detach apart; then also by its latency and initial value. A detach that
none of these tells apart has no identity.

Newly settled on 2026-11-21. Observation changes can require new storage for
the same immutable configured graph. Within that snapshot, the original
bundle coordinate identifies an anonymous concrete node. The compiler
matches its State and port windows using this identity. Compiler-owned
stages use the configured port they serve and their execution role.
If an observation cutover cannot preserve the required state, the
executor keeps the active graph.

Newly settled on 2026-11-23. When a project instance reuses the same frozen
invocation in a rebuilt root, pair its bundles by invocation-local handle.
This correspondence also applies to anonymous concrete nodes. Use the
existing state and port compatibility checks for those pairs. A new invocation
at the same project instance starts a separate lifetime for this matching rule.
The same rule applies to nested invocations at their full `NodeAddress`.
A rebuilt parent preserves the correspondence for each child whose frozen
invocation it reuses. An imported parent carries its children's paths and
bundle offsets with it.
[Previous rule](historical/anonymous_port_state_before_frozen_invocation_reuse_2026-11-23.md)

Connection analysis therefore emits one cold semantic-state requirement for every
non-empty owned extent before storage selection:

```text
Sequential sample input history + c     -> one record per semantic channel
Sequential event input history + c      -> one record for the event stream
Tick sample output history + latency    -> one record per semantic channel
Tick event output history + latency     -> one record for the event stream
```

An input's record is one window `[-history, c)`, where `c` is the input's read delay
beyond its source's latency. An output's record is one window because all of its owned
values lie before its next tick. Keeping it whole lets a successor that changes
history, latency, or both preserve the newest values of the intersection. (Newly
settled 2026-11-09 for event streams; the superseded event lines are preserved in
[historical/event_output_future_window_2026-11-09.md](historical/event_output_future_window_2026-11-09.md).)

Each record always retains its generation-local configured port coordinate and exact,
unrounded extent. When its concrete node has authored stable identity, the record also
retains the graph/symbolic-node/direct-member path, direction, port kind/name/index,
sample channel or event-stream marker, and state role. Anonymous nodes retain only the
generation-local record; bundle handles are never promoted into false cross-revision
identity. `CompiledGraph` owns this inventory as cold transition-planning metadata.
Generated realtime code does not inspect it.

The physical realization view is a separate mapping produced after storage selection.
For sample state, lowering now maps every semantic requirement to its finalized
per-channel representation after `NodeLayout` finalization. The callback-facing view and
cross-callback source are separate: a compact carry, for example, exposes a transient
working ring to the node while retaining only its bounded tail in `NodeStorage`. The cold
record distinguishes an immutable constant, callback-local arena storage, compact
cross-callback carry, and a persistent ring. Each physical view retains its channel
layout/channel, signed semantic-to-storage timeline offset, working capacity, actual
stored-frame count, compact-carry future extent, and final `NodeStorage` or
callback-arena-relative byte range. For semantic coordinate `P`, the physical ring
coordinate is `P + offset`: Sequential-input read latency/channel delay is negative,
and every Tick output view uses zero because sample storage files each value at the
index it was authored for. Only shifted composed feedback, whose target timeline is
written ahead of the current block by its read latency, carries compact-carry future
frames.

When a callback-local sample input is produced by explicit materialization, the cold
mapping records every retained source-layout channel needed to reconstruct its target
channel, plus the source/target layouts and exact selected window. Aliasable input
channels still resolve directly to their retained source. A callback-only composition is
classified separately until its multi-source derivation is represented; expired arena
bytes are never promoted into a migration source.

Callback-local storage is intentionally identified as such rather than presented as a
migration source. A transition planner may use the recorded retained sources of an
explicit materialization, but must arrange transition-only storage for unresolved
composition/callback-only forms; it may not read expired root-stack bytes between
callbacks. Constants require no mutable state migration. Compact carries and rings expose
their canonical cross-callback `NodeStorage` backing directly.

Event state is mapped separately because an authored event output may write a
raw `EventOutputPortId` callback stream that is subsequently merged into different retained
fan-in storage. Each cold event realization therefore records both the exact authored
callback view and, when one exists, the canonical cross-callback backing. It distinguishes
callback-local sequences, compact carries, and persistent rings; records finalized header,
event-array, and optional source-index-array offsets; and resolves compact-carry working
representations to their persistent `NodeStorage` representation.

A retained event stream is classified as one of: direct semantic ownership,
materialization from a retained source, producer selection from a merged stream with a
source-index sidecar, a shared merged stream that no longer contains sufficient producer
identity, authoritative immutable emptiness, or callback-only state. The source-indexed
case retains the producer's semantic source index, preserving deterministic equal-time
ordering. Retained fan-in acquires that sidecar exactly when one or more of its producers
owns Tick-output history or latency; target-owned history alone continues to use the
cheaper unindexed aggregate because no producer state has to be separated. A disconnected
Tick event output likewise retains its declared history/latency through the ordinary
compact-carry or persistent-ring policy even though it has no delivery edge. Zero-retention
disconnected outputs remain callback-local sinks. The shared unindexed and callback-only
classifications remain truthful descriptions of representations that do not by themselves
identify migratable producer state; expired callback-arena bytes are never treated as a
migration source.

`materialized` describes the storage path, not necessarily an event-type conversion. A
same-type fan-in may still materialize the selected retained invocation window into the
consumer-facing sequence; in that case the recorded `EventConversionPlan` has zero steps.

Storage planners consume the authoritative semantic inventory; they do not reconstruct
semantic state ownership from their chosen representation.

## Partition overlapping port subsets before choosing storage

Storage is not selected edge by edge and is not selected once for an entire authored
port. Fanout/fan-in selections may overlap only on subsets of channels, and those
subsets can participate in different connections elsewhere. The correctness unit is
therefore a **port atom**: a maximal source or target subset with identical
connection incidence and identical semantic requirements.

Start from atomic data elements (sample channels, or an event port/source unless
its routing semantics provide a finer partition) and partition them by incidence.
For example:

```text
output O = {a,b,c,d}

input I1 (Sequential)     <- {a,b}
input I2 (Random Access)  <- {b,c}
input I3 (Sequential)     <- {d}
```

induces source signatures:

```text
a : I1
b : I1 + I2
c : I2
d : I3
```

`b` must be separated because its uses differ from both neighbors. `a` and `d` may
have equivalent storage requirements even though they are not the same connection
subset; storage coalescing is a later choice. Conversely, if `{a,b}` participates
in exactly the same connections with the same conversion/timing facts, it may remain
one atom.

Perform the same partition from the target side. A target atom records the exact
incoming source atoms, conversion/composition, timing alignment, and access contract.
This matters for overlapping fan-in: direct channel placement can remain a set of
views, while arithmetic mixing into one target channel requires a derived
representation only for the affected target atom.

The planner therefore uses the sequence:

```text
configured connections
        ↓
atomic channel/event contributions
        ↓
source + target incidence partitions
        ↓
join correctness capabilities for every atom
        ↓
derive/deduplicate converted or composed representations
        ↓
coalesce equivalent storage where profitable
```

Partitioning is semantic and exact. Coalescing is an optimization. Do not merge atoms
first and then infer requirements from the union, because one Random Access or
retention requirement on one subset would unnecessarily promote unrelated channels.

### Storage requirements are capability joins, not one strongest enum

For each source atom `S`, derive an independent set of required capabilities from
its authored output properties and **all** outgoing uses:

```text
source_requirements(S) =
    intrinsic_output_requirements(S)
    UNION
    union(edge/use requirements for every outgoing contribution of S)
```

For each target atom `T`, independently derive the access/composition representation
required by all incoming source atoms:

```text
target_requirements(T) =
    authored_input_access(T)
    + composition/conversion/timing requirements(incoming(T))
```

Some capabilities subsume others. A materialized immutable addressable window can also
provide sequential slices for the same range. Other capabilities are orthogonal and
must coexist: a Tick/persisted source with a same-Tick Sequential consumer requires
a current Tick representation, recording-queue staging, and canonical persisted
data because current visibility and published snapshot visibility are different
contracts. These are logical capabilities, not necessarily separate data buffers:
when geometry permits, the current Tick data may itself be the allocator-managed
recording block later consumed/adopted by the persisted-data publication path.

Useful monotone implications include:

```text
if output.retention == persisted:
    require canonical persisted-data storage
    require candidate/published version state and reader lifetime support

if output.production == Tick and output.retention == persisted:
    require producer-reserve/pending-queue transfer into persisted-data publication

if output.production == Tick and any same-Tick Sequential consumer exists:
    require current Tick-readable representation

if output.production == Tock and output.retention == ephemeral
   and any Tick-time Sequential consumer exists:
    require materialized sequential window

if any Tick-time Random Access consumer requires an ephemeral Tock/replay result:
    require materialized immutable addressable window

if any background-only Random Access consumer requires an ephemeral Tock/replay result:
    require transaction-local addressable materialization

if Tick/ephemeral is unreproducible and any Random Access demand reaches it:
    reject the implicit connection; require authored persistence/recording
```

The corresponding baseline data decisions per source atom/use are:

| Source atom / use | Minimum baseline representation |
| --- | --- |
| Tick/ephemeral -> same-Tick Sequential | current Tick representation |
| replayable Tick/ephemeral -> background Random Access | transaction-local addressable replay materialization |
| replayable Tick/ephemeral -> Tick-time Random Access | materialized immutable addressable replay window |
| unreproducible Tick/ephemeral -> any Random Access | disallowed implicitly; authored persistence or recorder required |
| Tick/persisted -> same-Tick Sequential | current Tick representation + realtime recording-queue staging + canonical persisted data |
| Tick/persisted -> Random Access | canonical published persisted data; recording-queue staging is intrinsic to persistence, but pending queue data is not a baseline read source |
| Tock/ephemeral -> Tick-time Sequential | materialized sequential window |
| Tock/ephemeral -> background Random Access | transaction-local addressable materialization |
| Tock/ephemeral -> Tick-time Random Access | materialized immutable addressable window |
| Tock/persisted -> Tick-time Sequential | canonical published persisted data generated sufficiently ahead of playback |
| Tock/persisted -> Random Access | canonical published persisted data |

For several outgoing uses, take the capability union of the applicable rows and then
remove data representations subsumed by another requirement for the same atom/range.
For example, a materialized addressable window subsumes a materialized sequential-only window,
while current Tick visibility and a published persisted snapshot do not subsume one
another. This table describes logical capabilities; storage planning may let a
Tick/persisted callback author a provisioned recording block directly when the current
Tick representation and queue geometry permit it.

`RegionInputConfig` or `CoverageInputConfig` alone does not state whether node code
reads that input from Tick, Tock, or both. GraphJit should use statically known callback access when
available. Until that fact is represented precisely, planning must conservatively
join the requirements of every callback context in which the input can legally be
read.

### Fanout joins requirements; fan-in may create derived representations

For ordinary fanout:

```text
Tick/persisted source
   +--> Sequential Tick consumer
   +--> Random Access consumer
```

requires current Tick visibility plus canonical persisted data. Recording-queue
staging bridges the producer lifetime into persisted-data publication. The preliminary Random
Access contract reads only the callback-pinned published snapshot, while the
Sequential edge may consume the new current block immediately after the producer
executes. The Random Access edge therefore adds no same-Tick dependency in this
baseline implementation; only the Tick-to-Sequential edge orders the producer and
consumer. If layout permits, the producer's current data and recording block may be
the same storage block, so the extra capabilities do not imply an extra copy.

For a Tock/ephemeral source:

```text
source
   +--> Sequential Tick consumer
   +--> Random Access Tick consumer
```

a materialized addressable window may satisfy both uses; there is no reason to allocate
a second sequential-only copy for the same atom/range.

Fan-in is different. If independent source channels merely fill distinct target
channels, the target can often remain a set of direct views. If several sources
arithmetically contribute to the same target channel, materialize the derived value
with the lifetime/access required by the target: current-block for same-Tick
Sequential use, transaction-local addressable for background Random Access, or
materialized immutable addressable for Tick-time Random Access. Event fan-in follows the
same lifetime rule but must additionally preserve deterministic event ordering.

A derived representation can be shared only when its source-atom set,
conversion/composition, temporal mapping, selected semantic/data snapshot, requested
range, and lifetime/access contract are equivalent. This prevents overlapping
connections from accidentally sharing a result computed for a different subset or
version.

## Separate correctness requirements from heuristic choice

Use two deterministic pure stages.

First derive the legal requirements:

```cpp
ConnectionStorageRequirements
 derive_connection_storage_requirements(ConnectionGroupFacts const&);
```

This stage answers correctness questions such as:

- must any value survive across `tick_block()` invocations?
- must it survive across audio passes?
- what history and corrected latency ranges can consumers read?
- does feedback/SCC execution impose persistent state?
- are producer/consumer representations directly aliasable?
- does a conversion require materialization or can it remain arithmetic?
- does a concrete system/communication node require ordinary retained state for
  its external resource interaction?
- what is the pass-local live interval?
- what temporal window is legal for Tick event production and sequential event consumption?

Then choose among the legal storage plans using two explicit pure policy
functions, one per data class. Their result contains the common storage kind
plus data-specific capacity and layout facts:

```cpp
SampleConnectionStoragePlan
choose_sample_connection_storage_plan(
    SampleConnectionStorageRequirements const&);

EventConnectionStoragePlan
choose_event_connection_storage_plan(
    EventConnectionStorageRequirements const&);
```

The storage chooser should enumerate legal fixed-capacity candidates and compare
their copy work for the complete producer group. Storage lifetime/placement is
one axis; conversion, merge, delay, and aliasing are separate operation axes.
The former `direct`/`transient_sequence`/`compact_persistent_carry`/
`persistent_ring`/`feedback_ring` enums conflated those axes and have been
removed rather than retained as compatibility aliases.

The configured project root itself has no boundary ports. Device I/O and
communication with other application modules are modeled by concrete node types,
so root-boundary handling is not a port-storage implementation kind.

### Sequential port storage plans

There are three useful storage plans for an event stream or a sample
channel group:

| Storage plan | Invocation-local storage | `NodeStorage` | Copies caused by retention |
| --- | --- | --- | --- |
| transient | One fixed-capacity buffer in the generated root stack frame. | None for the stream. | None. |
| transient with persistent carry | One fixed-capacity working buffer in the generated root stack frame. | Exactly the history/latency tail that must cross root calls. | Restore the retained tail into the working buffer and commit the next retained tail back out. |
| full persistent | None is required merely to reconstruct the stream. | One fixed-capacity buffer covering the complete simultaneously-live window. | No root-boundary reconstruction copies; producer and compatible consumers address the persistent buffer directly. |

A shared storage-planning vocabulary can therefore begin with:

```cpp
enum class SequentialBufferStorageKind {
    transient_stack,
    stack_with_persistent_carry,
    full_node_storage,
};
```

Sample and event plans then add their data-specific capacity/layout facts and
explicit operations. `direct`, `converted`, `merged`, and `feedback` describe
how representations are related or scheduled; they are not values of this enum.

The stack-versus-full-persistent choice may also respect a compile-time stack
budget. It must never fall back to a runtime allocation. Every selected buffer
has a capacity fixed while compiling the graph.

`EventInputPort` and `EventOutputPort` require one power-of-two event span plus
read/write indices. They do not require that span to live in `NodeStorage` and do
not require a segmented carry/current view. For the carry plan, GraphJIT restores
the carry into the one stack working buffer before the relevant callback or
conversion; the port still sees one buffer. For the full-persistent plan, it sees
the one `NodeStorage` buffer directly. Generated bindings should contain or
materialize the already-selected concrete pointer, so fetching a port does not
branch on its storage class.

The following are operations over those representations, not additional storage
categories:

- identity/direct fanout aliases an existing representation and performs no copy;
- fan-in converts each raw `EventOutputPortId` sequence to the
  `EventProducerGroupPlan::source_type`, then performs an explicitly planned
  stable merge into a separate group representation;
- sample conversion aliases existing channels when conversion is only layout,
  permutation, or duplication; arithmetic conversion materializes only the
  computed result channels, with equivalent fanout results shared where planned;
- block/SCC adaptation determines when that materialization runs;
- feedback is a delayed derived stream whose retained storage uses the same carry
  versus full-persistent alternatives; and
- external I/O belongs to concrete nodes, not a root connection representation.

Every planned event operation also owns an explicit execution scope. A
primitive `before`/`after` scope uses that primitive invocation's index and block
size and therefore repeats for SCC slices. A region `before`/`after` scope uses
the complete root-call window and executes once outside the slice loop. Scope is
part of representation sharing: two otherwise identical conversions do not
share a derived buffer when one is required after every producer slice and the
other is required once at SCC exit. Execution planning consumes these scopes
directly; it must not inspect downstream bindings and infer placement after
storage has already been chosen.

This gives the event pipeline a fixed order of decisions:

1. derive semantic source/target windows and SCC relationships;
2. enumerate direct, conversion, merge, and delay operations with their scopes;
3. establish representation readers and writers;
4. derive exact capacities and cross-invocation lifetimes;
5. compare the legal stack/carry/full-storage alternatives and copy work; and
6. pack transient lifetimes and emit resolved bindings.

For a cyclic producer with source latency, the callback writes an
invocation-local bounded sequence. A slice-scoped stable merge inserts it into
the canonical retained aggregate. This is necessary because a later slice may
legally add an event inside its latency window whose timestamp precedes an event
authored by an earlier slice; direct append would violate the sorted-stream
invariant. The same mechanism extends to same-SCC fan-in. It uses only statically
sized buffers. The local capacity is derived from `SCC quantum + latency`; the
aggregate capacity accounts for the root block plus the latency allowance for
every possible slice, since each callback invocation may legally fill its whole
declared authored window. (Newly settled 2026-11-09: a Tick event output authors
in its latency window and current block only; the superseded paragraph is preserved in
[historical/event_output_future_window_2026-11-09.md](historical/event_output_future_window_2026-11-09.md).)

For samples, the buffer unit is a channel. Identity channel routing, projection,
permutation, layout-only conversion, and channel duplication bind existing channel
storage directly. Arithmetic conversion reads its semantic input channels from
their resolved representations without a contiguous input gather and materializes
only result channels that cannot be expressed as aliases. The same three storage
plans then apply per canonical or derived channel group.

Candidate selection should use the actual worst-case copied event/sample counts
for the complete fan-in/fanout group. A fixed event-count threshold such as 64 is
not the policy contract. For the simple single-source case, carry is useful when
the retained history/latency tail is small relative to the current-block working
set; full persistent storage becomes preferable when restoring and committing
that tail costs more than addressing the entire retained buffer in place. A
sensible initial sample crossover considers carry only while retained frames are
less than one full block, then lets the whole-group copy model choose full
persistent earlier when appropriate. The event equivalent compares the actual
rate-derived retained-event capacity with the actual rate-derived current-block
capacity; it never substitutes a fixed event count for either quantity.

This crossover policy is intentionally isolated so benchmarking can change it
without changing graph semantics or LLVM lowering.

### Current implementation status

The storage-model and storage-placement refactors have landed:

- exact source and target port-atom inference now runs after latency
  compensation and before storage producer grouping. Sample channels are
  partitioned by complete connection/contribution/timing incidence; event ports
  remain whole-port atoms. Disconnected authored input and output elements are
  retained too, so intrinsic retention/requestability and target identity do not
  depend on current fan-in/fan-out. Each atom retains its joined
  current-Tick, capture, persisted-data, materialized-window, and transaction-local
  addressability capabilities. Port-granular coverage ports remain separate
  from these storage atoms. Background connection records retain their exact
  source/target atom indices, and existing node-facing Tick producer groups
  record the atoms they coalesce, while background
  persisted-data/materialization realization remains executor work;
- immutable storage planning now converts those requirements into
  canonical persisted-data bindings, non-owning current-Tick views, materialized
  sequential/addressable windows, and transaction-local addressable
  representations. Direct sample channels and single-source exact-type events
  retain views; conversion and fan-in produce typed materialization templates.
  Equivalent derived templates share only when source atoms, selected input
  placements, transform, timing, target subset, history, and output placement
  match. A materialized addressable result also subsumes an otherwise-identical
  materialized sequential result, independent of configured connection order.
  Runtime range/data-version selection remains executor state;
- the executor now owns one canonical `PersistedDataStore` outside its compiled
  generation realizations. Its private candidates share unchanged immutable typed
  sample-region/event-chunk trees, publish one combined root only after a stale-base check, and
  retain superseded roots until an explicit non-audio reclamation scan observes no
  pre-registered reader pin. Pin acquire/release is a bounded atomic-only operation;
  retired-root destruction remains explicit non-audio work;
- `BackgroundStorageRealization` now turns immutable port-storage indices into
  address-stable opaque sample/event read/write views. It owns sparse transaction
  buffers, binds published data without acquiring another owner, distinguishes
  stable from generation-local persisted identity outside the data store, accepts
  external current-Tick/materialized views before sealing, and validates every view
  required by retained bindings and operations. It also executes each retained
  operation once against the sealed views: direct delivery is a no-copy validation,
  sample projection uses each source channel's planned latency and semantic channel
  conversion, and event conversion/fan-in reuses the shared stable k-way merge so
  equal timestamps remain in semantic source order. Generated prepare/finalize hooks
  and the address-stable transaction call-frame owner now wire those operations and
  node-facing Tock/replay slots. The background transaction coordinator now pins one
  published data base, completes missing persisted-data demand, allocates isolated
  replay buffers, invokes the generated evaluate root, privately stages produced or
  exact records only when retained state changes, rejects a superseded pinned base
  even when no persisted-data candidate is needed, and promotes prepared semantic coverage only
  after any required publication succeeds. It rejects incomplete selected sample
  production and callback writes that miss selected storage before staging records, and
  refuses to seal a pinned persisted input whose selected domain is not fully published;
- sample and event producer groups now select the shared three-kind storage
  model, while event invocation aggregation is a separate operation fact;
- ordinary event capacities start from
  `ceil(max_events_per_index * temporal_span)` and are rounded to a power of
  two;
- the shared storage chooser estimates the cost of transient buffers, carry,
  and full persistent buffers. It accounts for copied bytes, ring addressing,
  and stack and persistent storage. GraphJit applies these costs to Sample,
  Event, and feedback storage for a fixed connection schedule. It packs both
  transient arenas into one stack allocation and checks the total byte count.
  If the allocation exceeds the budget, GraphJit raises the cost of stack
  bytes and repeats storage planning with the same connection analysis. If
  those trials fail to fit, GraphJit tries the minimum-stack placements.
  If the packed stack still exceeds the budget, GraphJit reports the required size.
  See the [stack-budget retry audit](runtime_responsibility_audit.md#stack-budget-retries).
- invalid event rate/span capacities fail connection planning immediately;
- ordinary full persistent rings are fixed at compile time from the producer
  rate and `history + block + latency`; no current event strategy grows a ring
  dynamically on the audio thread;
- sample and event transient representations are packed independently by their
  inclusive schedule live intervals into fixed-size generated-root stack
  arenas. Dead ranges may reuse the same bytes; neither arena is a
  `NodeLayout` region or migration state;
- compact sample/event carry and full persistent buffers remain canonical
  `NodeStorage` raw regions. Event producer overflow counters are separate
  persistent regions, so telemetry survives even when the producer sequence is
  transient;
- reflected sample/event bindings now contain already-resolved representation
  pointers. The generated root resolves stack versus `NodeStorage` placement
  while emitting straight-line LLVM; node wrappers do not branch on a storage
  kind or reconstruct an address from one universal storage base;
- detached sample and event feedback now derive the exact retained delayed
  span and use the same three-kind planners as ordinary history/latency. Compact
  feedback carry stores only the cross-invocation tail in `NodeStorage`; full
  feedback storage remains a fixed persistent ring, and zero-capacity event
  feedback can remain transient. Event capacities are rate-times-live-span rather
  than `source_capacity * (loop_extra_latency + 1)`;
- event lowering now performs a storage-operation costing pass before final
  storage realization. Shared conversion/materialization writes are counted
  once per emitted operation, full-`NodeStorage` candidates include the ring
  reads those operations perform, and identity fanout adds no copy. Each shared
  delayed feedback stream accounts once for producer-to-feedback writes, exact
  compact-tail restore/commit work, persistent-ring addressing, and any shared
  consumer conversion. Fan-in raw callback sequences and the separate group
  representation receive the same downstream operation costs before the final
  storage choice;
- event fan-in whose producers span execution regions is staged into one
  canonical aggregate. Because execution order need not match semantic source
  order, only these canonical staged aggregates carry a fixed-capacity parallel
  source-index array. Merge, compact-carry, and persistent-ring operations
  preserve that compiler-private metadata; `InputPort` and `OutputPort` still
  expose only the ordinary `TimedEvent` data buffer and require no storage
  dispatch.

### Background runtime realization and operation placement

The immutable background storage plan is not only a catalog of representations. It
now retains compact binding slots and the before-node/after-node placement of every
direct-view, conversion, projection, fan-in and deterministic event-merge operation,
plus dense replay invocation slots and compiled maximum-block constraints. Those
records are validated for storage-index compatibility, unique operation placement,
dependency order, persisted identity and replay binding/block constraints. The
schedule is a compiler fact. `RealtimeExecutor` and its storage realization must not
rebuild it by walking `ConfiguredGraph`, compiler objects, or connection topology.

The generated background evaluation root remains responsible for the static node
order. Around each applicable node it invokes narrow prepare/finalize hooks carried in
the executor-owned `BackgroundEvaluationCall`. A hook receives only an opaque,
address-stable transaction-local operation frame. It may execute the operations
already assigned to that point and install/validate explicit source and destination
views; it never receives an executor pointer, a data-store pointer, or the transaction
coordinator itself. This keeps materialization implementation in small reusable
runtime operations without turning generated code into a route to executor internals.
Background realization reuses/factors the existing event conversion and stable merge
primitives; it must not introduce a second equal-time ordering implementation.
That reuse is now concrete: event materialization gathers only the intersection of
each selected source and destination domain, invokes the common non-expanding
conversion leaf, and hands the semantic source sequences to the existing stable k-way
merge. Sample materialization similarly reads each source at
`target_index - source_read_latency` before applying the planned projection. The
operation executor is deliberately ignorant of node order. The generated hook
boundary has now landed: every active background-evaluation node calls prepare before
authored Tock or its complete replay loop and finalize after successful return.
`BackgroundStorageOperationFrame` contains only the realization and the immutable
before/after spans selected for that node. Forward/reverse propagation does not enter
these hooks, and no hook receives an executor, store or transaction pointer. The
transaction-local `BackgroundEvaluationCallFrame` now owns and installs those frames.
It does not choose node activity: the standalone coverage-propagation workspace
prepares immutable per-node activity after successful F/R, and the transaction
coordinator applies that selection when invoking the generated evaluate root. It
resolves dense runtime slots into compact authored-Tock sample/event facades over a
sealed `BackgroundStorageRealization`, including direct sample channel remapping/read
latency and output fan-out, without revisiting configured topology. It also owns the
fixed typed replay binding arrays and validates the explicit replay-region schedule
against the compiled block limit. The transaction coordinator now allocates isolated
power-of-two sample/event replay storage for that schedule; prepare operations populate
replay inputs from the selected realization and finalize operations flush replay outputs
back before publication. When one replay invocation has differently demanded outputs,
the node runs over their union schedule but each output flush is intersected with its
own selected binding coverage. Activity selection, prepared coverage and final data/coverage
promotion remain coordinator concerns rather than generated-root responsibilities.

Transaction-local addressable storage and Tick-visible materialized storage are
different lifetimes. The former dies with its background transaction. The latter is
selected and pinned at the Tick root boundary in one immutable
`TickMaterializationSnapshot`, remains alive through the complete callback, and does
not acquire canonical persisted-data version/retention semantics. Published persisted
persisted data remain a separate canonical snapshot selected at the same boundary.

That root boundary now has a concrete ABI and owner split. `TickInvocationFrame`
owns the callback-scoped published-data pin and selected
`TickMaterializationSnapshot`, while generated code receives only a trivially
copyable `TickInvocationCall` containing resolved sequential and Random Access view
spans. The reader slot is registered before realtime execution; constructing the
per-callback frame performs the store's bounded atomic pin operation and bounded
refreshes of preallocated Sequential playback storage. Neither
the frame owner, executor nor data store is reachable through the generated ABI.
The compiler now retains contiguous per-node dynamic Sequential and Random Access
sample/event slot ranges. Generated Sequential lowering copies the complete ordinary
input-binding array into the primitive's stack frame and overlays only the retained
dynamic input slots, preserving unaffected and mixed live inputs.

Newly settled (2026-10-23): a generated root whose graph has dynamic slots
requires a `TickInvocationCall` carrying every slot, as one built from that graph's
`TickInvocationWorkspace` does. A dynamically bound Sequential input has no
ordinary realtime binding, and its absence is not interpreted as disconnection.
`validate_tick_runtime_plan()` checks the retained slot ranges, and
`TickInvocationWorkspace` repeats that check when it is constructed; generated
realtime code does not repeat pointer or extent checks per node.
Missing data within a supplied window keeps its neutral value, as described below.
A realization-owned workspace resolves persisted identities and preallocates every
view off the audio thread; published snapshots retain exact per-output coverage, and
the callback binds direct identity Random Access region/chunk views to its pinned root.
External Sequential sample slots now also own fixed power-of-two playback rings sized
from the compiled maximum block size plus the consuming input's history. At the root
boundary the callback performs a bounded copy of the requested window from a coherent
Tick materialization (or direct persisted data identity), leaving genuinely missing
frames at that input's own neutral value; it does not allocate or expose a runtime
owner through the generated ABI. Successful
background transactions now freeze storage requiring conversion, fan-in or ephemeral
advance materialization into logical sample/event input views in one immutable
`TickMaterializationSnapshot`. Background packages that snapshot with its exact
persisted-data root in one latest-version mailbox owner. Realtime adopts only a
generation-compatible pair at a pass boundary, and returns the previous owner for
explicit non-audio reclamation; no callback performs ownership release. External
Sequential event slots now use the same boundary:
each owns a fixed bounded sequence sized from its selected aggregate event rate and
the compiled maximum block size, and callback binding copies only events in the
requested absolute-time window. Missing event materialization/persisted data produce the
ordinary empty event sequence. Both Sequential kinds therefore remain snapshot-backed
external inputs rather than being mistaken for ordinary current-Tick storage.

All backing owners become address-stable before callback frames are built. The
immutable plan retains the replay slot and applicable maximum block size; the
transaction converts dynamic requirements to an explicit schedule of legal-sized
invocations. Merged `Coverage` regions are not passed directly to the imported Tick
wrapper.

The remaining cost-model work is primarily alias-versus-materialize comparison,
weight calibration, and making stack-pressure promotion choose more selectively
when several different storage moves can satisfy the same budget.

The next persistence front now has its realtime-to-background transport direction.
Dynamically accumulating Tick-produced work uses producer-specific reserve/pending-queue SPSC transports rather than a recording-specific shared capture log. Queue blocks are
power-of-two-capacity segments supplied ahead of demand by non-app-module
`AsyncCapacityManager` infrastructure.

`GraphExecutor` is the app module. Its internal `RealtimeExecutor` owns producer
endpoints and realtime realization/binding; its internal `BackgroundExecutor` owns the
corresponding consumer queues and background work. The actors share no mutable
executor state.

The immutable Tick runtime plan still determines exactly where a Tick/persisted
recording output becomes final and how much provisioned storage one
worst-case pass can require. That graph-derived structural bound is `C`. Each producer advertises `C/L/H` to the capacity manager; `C` validates/derives policy while steady provisioning uses the low watermark `L` and refill target `H`. Allocation/slab granularity is owned by the capacity manager, with `C << L < H`.

Generated code receives only compact runtime-resolved producer operations. It cannot
recover either executor, a queue owner, persisted identity, capacity manager or
background transaction owner.

During realtime execution, a producer takes only already-provisioned blocks. Where
layout permits, sample/event output writes directly into those blocks. Otherwise the
runtime performs the bounded copy required when the addressed callback block becomes
available. The producer can build one or more blocks into a private chain using
ordinary stores. Output history and latency still determine legal storage and
mutation, but they do not enlarge the recorded range beyond that callback block.

At the realtime pass boundary, the complete initialized chain is published through
the internal `RealtimeExecutor -> BackgroundExecutor` handoff. Passing `(first,last)`
lets the background-side event handler append it to that producer's SPSC queue with
one cheap publication/pointer operation. The handler does not synchronously run
background evaluation.

Tick/persisted recording-output disposition is fixed and invocation-local. Ephemeral
Tick outputs and all Tock outputs perform no disposition observation:

```text
untouched -> publish nothing; preserve prior RAM recording
written   -> publish payload; overwrite addressed range
voided    -> publish explicit erase for addressed range
```

`write_void()` is mutually exclusive with an ordinary write for the same logical
block. Explicitly writing an empty Tick/persisted event block produces ordinary
authoritative empty event data, not a recording void; omitting output authoring leaves
the block untouched. For `tick_block()`, `written` and `voided` each apply to the
entire addressed callback block. For scalar `tick()`, that block contains one sample.
Callback boundaries constrain the granularity of authoring requests, but record
start/stop cannot retroactively change earlier authored positions merely because
those values finalize after a later callback. Physical Sequential latency history
crosses global-coordinate seeks; final capture may need several disjoint addressed
ranges. Sparse event payloads remain sparse inside each authoritative written range.
See [Project Playback](./project_playback_and_presentation_grids_direction.md#buffered-tick-output-authoring-and-transport-seams).

Before background execution, `BackgroundExecutor` independently pins one finite
`(first,last)` prefix from every relevant producer queue. There is intentionally no
atomic cross-queue snapshot. Once selected, those terminal blocks define immutable
work even while producers append later chains. If cross-queue atomic visibility is
ever required, that feature must receive an explicit design rather than changing the
generic queue semantics.

Producer endpoints are generation-specific for hot reload. At a realtime generation
cutover, the old pass publishes its final chains before the prepared successor `ExecutionGeneration*` is published; afterward only new-generation endpoints are used. Old-generation queues
therefore become closed finite inputs. Background may finish/drain them under the old
graph before applying the prepared state migration and consuming new-generation
queues. This preserves recording/persistence meaning when a producer or destination
disappears and does not require an atomic snapshot across queues.

The heuristic may consider:

- block size;
- value/event size and alignment;
- channel layout;
- fanout;
- history/latency depth;
- expected copy volume;
- stack budget;
- scratch-memory pressure;
- cache-line/cache-footprint estimates;
- ring-addressing cost;
- conversion cost;
- target CPU/vector characteristics.

Correctness must not depend on heuristic weights.

These functions belong in ordinary graph/compiler code, not in ORC state, and
should be exhaustively unit-testable without constructing a JIT.

## Transient storage is globally reusable

After implementation selection, pass-local materializations should undergo a
separate liveness/scratch-allocation pass.

If transient A is dead before transient B becomes live, they may share the same
scratch allocation. This is analogous to register allocation at block-buffer
granularity.

A useful pure interface is conceptually:

```cpp
ScratchAllocationPlan
 assign_scratch_entries(span<TransientStorageRequirement const>);
```

The word "scratch" describes lifetime, not a second persistent runtime storage
object. A temporary may disappear into SSA/registers or occupy a statically
sized range in the generated root stack frame. If the fixed stack budget makes
that plan unsuitable, the storage chooser may instead select a full-buffer
`NodeStorage` representation; it must not silently put nominally transient
storage into persistent state after storage planning.

The important properties are:

- no audio-thread heap allocation;
- sizes, alignments, offsets, and lifetimes are known before execution;
- unrelated stack temporaries may reuse one stack-frame range when their live
  intervals do not overlap;
- a full-buffer `NodeStorage` choice is explicit and participates in ordinary
  generation migration only when its contents are semantically retained; and
- the compiler may order stack regions and persistent regions for hot-path
  locality.


## Event conversions are directional semantic conversions

Event conversion planning must fail when producing the target data would
require inventing information. The built-in conversion graph is therefore
directional rather than a best-effort complete graph.

The intended built-in relations are:

```text
MIDI     -> Boundary, Trigger, Empty
Boundary -> Trigger, Empty
Trigger  -> Empty
Empty    -> (nothing except identity)
```

`Trigger -> Boundary` is invalid because a trigger carries no duration/end
semantics. `Trigger -> MIDI` and `Boundary -> MIDI` are invalid because a note,
channel, velocity, and related MIDI details cannot be chosen objectively.
Conversely, information-rich event types may have **explicit** projections into
`Trigger` or `Empty` when those projections have meaningful semantics; there
is no universal requirement that every new event type convert to either.
`EventConversionRegistry` represents directed, possibly branching conversions,
not a complete graph or a strict type hierarchy. A type may have no outgoing
or incoming conversion edges. The intended `CurvePointEvent` candidates and
type-set event-port compatibility are described in
[Cyclic Automation, Event Projections, And Suspendable Coverage Propagation](./automation_and_suspendable_coverage_direction.md).

This rule also removes the old conversions which generated a second event at
`t + 1`; current built-in conversions never invent a later timestamp. Tick-window
validation nevertheless checks converted events at the point they are
emitted, so future conversion additions cannot silently escape the legal
window.

## Tick event ports need bounded time windows

Tick event outputs must have a statically predictable temporal window just
like Tick sample outputs.

A Tick output callback must not be able to produce an event at an arbitrary
absolute time unrelated to the current invocation. Its legal output timestamps
must lie inside the finite window defined by the current block together with the
port's declared/corrected latency. In other words, Tick event production is
constrained by the same `latency + current block` authoring extent as Tick sample
production: a Tick sample output writes its current block and revises its newest
`latency` values, and a Tick event output adds events to the same positions. Its
history is never authored again. An event the node means to deliver later than its
current block stays in its `State` until the block that contains its position.

For a callback beginning at `GlobalIndex B`, block size `N`, and
effective/corrected output latency `L`, the legal Tick event output range is:

```text
begin  = B retreated by L
extent = L + N
```

(Newly settled 2026-11-09. The superseded range, which began `history` before `B`
and extended `latency` beyond the block, is preserved in
[historical/event_output_future_window_2026-11-09.md](historical/event_output_future_window_2026-11-09.md).)

The range is half-open in forward modular order and may cross bit-pattern zero.
It is never clamped or saturated. The compatibility runtime enforces this exact
convention. Lowering may remove redundant checks when authored/generated accesses
are statically proved to stay inside the same range.

The compatibility runtime should validate this constraint. The whole-project
JIT may then specialize it away when the authored access is statically valid.

Arbitrary `TimedEvent` insertion outside that window is not part of the Tick-output
contract.

## Sequential timing is independent of output shape and realization

Input access, output shape and realization are independent authored
properties, and Tick/Tock callback domain is a separate execution property.
The intended declaration shape is:

```cpp
SequentialInputConfig<Types...>
RegionInputConfig<Types...>
CoverageInputConfig<Types...>

SequentialOutputConfig<Types...>
RegionOutputConfig<Types...>
CoverageOutputConfig<Types...>

enum class OutputRealization { computed, buffered };
```

Sequential input history and Sequential output history/latency remain
configured node constraints. A Region/Coverage input can be consumed by Tick
or Tock only with its chosen windowed/complete-buffer content access prepared.
A Tock output can satisfy Sequential demand by bounded background preparation.
A computed output offers no full logical Region pointer; a buffered Region
output can offer it after explicit complete preparation. Realization does not
select cache policy; authoritative recording data survives cache eviction.
See [Output Capabilities, Buffer Access, And Background Demand](./output_capabilities_and_background_demand.md).

`InputConfig` / `OutputConfig` independently carry sample/event data properties
and the above access/production/retention contracts. Static concrete node types
have constexpr port schemas. Port history and latency are not duplicated in
sample or event data properties; they are resolved realization facts derived from the
configured node and graph constraints. The same resolved facts survive the compiled
realization metadata needed for storage planning and migration. Generic input/output mode-conversion helpers may
not invent a production callback or input access from the opposite declaration.

`NodeState`, Sequential history, output latency, and internal latency affect
scheduling and storage. An explicitly replayable Tick node can use bounded output
latency to finalize requested values. Its callbacks must meet the separate
[replay contract](./coverage_and_background_evaluation.md). GraphJit uses the
generated `tick_block()` wrapper and proves upstream availability for every
background replay path.

`EventOutputProperties` additionally carries a static event-buffer sizing rate:

```cpp
struct EventOutputProperties {
    EventTypeId type {};
    double max_events_per_index = 1.0;
};
```

`max_events_per_index` is the producer's declared maximum used to derive every
event buffer capacity. For a representation covering `W` simultaneously-live
sample positions, the planner starts from

```text
ceil(max_events_per_index * W)
```

event entries. Fractional values therefore let sparse producers request smaller
static buffers: for example, `0.24` over a 64-sample representation requests 16
event entries. The declaration constrains total capacity for the represented
window, not the distribution of timestamps inside it: all 16 events may occur at
one legal sample position. The value must be finite and nonnegative. `0.0`
declares that the producer emits no events.

Exceeding the declared maximum is outside the Tick producer contract and has
implementation-defined behavior. A particular implementation may drop excess
events and count them, but callers must not depend on that policy. It must never
grow a buffer or allocate memory on the audio thread.

This sizing rate belongs to the event **output data properties**, not to
Tick-output resolved history/latency define *when* an output may author or revise data,
while `max_events_per_index` lets GraphJit determine how much static event
storage to reserve for the selected temporal representation.

## Random-access ports use explicit sparse coverage

`CoverageOutputConfig` publishes exact finite `IndexCoverage`; a
`RegionOutputConfig` publishes one finite ordered region. Random-access demand
may also use finalized published `tick/persisted` data or a contextually replayable
tick output. Outside coverage, a random-access node read is invalid. Coverage and
exact semantic changed ranges remain independent of physical record boundaries.

A persisted candidate is completed over its exact required coverage before it
publishes. Tick/persisted and Tock/persisted outputs use the same canonical
persisted-data store; only their production/finalization paths differ. Invalidation
never deletes the existing readable published data. An ephemeral Tock output directly
feeding a background random-access input uses a transaction-local addressable
materialization. If the same ephemeral result must be read by Random Access during
Tick execution, background work must materialize an immutable addressable window before
the callback; that materialization is not persisted output data.

**The only implicit-storage connection that is forbidden** is an unreproducible
tick/ephemeral source directly feeding random-access demand, whether the input is
used by tick or tock. It requires an authored Tick/persisted boundary, commonly an
explicit recording node that consumes the live Sequential stream. There is no separate
recorder port kind or retention mode. The recording node has fixed RAM overwrite semantics rather than an author-
selected backend/lifetime/overrun policy. All other source/input combinations are
access-compatible, subject to dependency availability, coverage, and execution scheduling. A tile
retains per-source channel capabilities and does not create a producer or recorder.

`tock_coverage()` and its propagation callbacks are **never executed on the audio
thread**. For persisted data, the preliminary implementation pins the selected
published data snapshot at the Tick callback boundary. Both Sequential playback
and Tick-time Random Access use that immutable snapshot; private candidate records and newly queued realtime-produced blocks are
invisible until a successor persisted-state/data version is published and a later
callback selects it. Existing stale published data are read as-is, while a genuinely
missing Sequential position produces that input's own `neutral_value`. Playback does
not block or synchronously generate missing data.

Producer reserves plus background pending queues are the cross-thread lifetime bridge.
A Tick/persisted output uses this transport whether its producer is an explicit
recording node or another authored Tick producer. A recording node consumes ordinary
Sequential data and exposes its Tick/persisted output as a RAM-backed Random Access
recording. An ordinary write overwrites the addressed timeline range, leaving
the output untouched preserves existing data there, and `write_void()` authoritatively
erases the range. Each Tick/persisted output uses its own producer queue to move
finalized recorded data toward canonical persisted storage without allocating on the
realtime thread.

Where layout permits, the producer writes directly into queue blocks. The completed
producer-private chain is published at the realtime pass boundary; there is no global
capture insertion sequence required by the queue transport. Domain-specific ordering
is preserved by each producer's SPSC stream.

Capacity is dynamically extensible through the async capacity manager rather than a
fixed guessed duration. The realtime producer consumes only already-assigned blocks.
Only the producer advertises `C/L/H`; allocator slab/allocation granularity is owned by the capacity manager and the background consumer participates in neither policy. Slow background work increases pending block ownership and may
cause the manager to provision more blocks, subject only to real memory limits.

If mandatory work cannot acquire enough ready blocks, the missing write is a sticky
retention/recording failure. Later replenishment cannot recreate that work and does
not turn the failure into an allowed drop.

`BackgroundExecutor` independently pins one finite prefix from each relevant
producer queue before a background pass. End discovery occurs during work selection;
a remembered terminal block, not `next == nullptr` during execution, defines where
that workload stops. Blocks appended after the remembered terminal are later work.
No atomic relationship is required between prefixes selected from different queues.

Selected Tick/persisted recording items become ordinary exact invalidation roots.
Reverse planning and `tock_coverage()` then run normally for affected downstream
nodes/exact ranges. Queue insertion itself is **not** persisted-state/data publication.

The canonical persisted-data store or RAM recording owns the published
representation. A candidate may copy from queue payload blocks or adopt compatible
storage when ownership rules permit. Released/reclaimable blocks return through the
non-realtime capacity manager; the background consumer never splices them directly
into a realtime producer's reserve.

The preliminary Random Access implementation does not search pending queue blocks. A
future optional recent-data overlay would require explicit same-Tick visibility and
dependency/version rules; it is not baseline behavior.

## Event storage planning mirrors sample storage planning where possible

Once Tick event windows are bounded, event connection storage can also be
selected from graph facts rather than fixed globally.

Examples:

```text
feed-forward zero-history event stream
    -> transient immutable event sequence or fused/direct handling

identity fanout
    -> several consumers share one immutable produced sequence

converted consumer
    -> conversion scratch only for that branch

latency/history/feedback event stream
    -> persistent event retention sufficient for the required window
```

A representation's temporal span and the producer sizing rate determine its
static event capacity. For a representation covering `W` sample positions from
a producer with `D = max_events_per_index`, GraphJIT starts from
`ceil(D * W)` event entries. The current bounded-sequence representation rounds
that count upward to a power of two because `EventSharedPortData` uses a ring
mask. Every Tick event representation must have such a finite compile-time
capacity. Failure to represent the calculated capacity is a graph-compilation
error, not a reason to select a dynamically sized fallback.

The storage chooser's **current** event count and an SCC feedback buffer's
**authored** event count are deliberately different bounds. The current count is
the maximum for one generated-root block and is compared with the state retained
between root calls when choosing transient, carry, or full storage. A sliced SCC
may author across a larger combined history/latency horizon during that root
call; that authored bound sizes the storage feedback working buffer and its
append work. Using the authored bound as the chooser's current footprint would
make large source latency incorrectly render compact carry eligible even when
the retained state is larger than one root block.

The span depends on the selected storage plan:

- a transient producer buffer covers the maximum events that can be newly
  authored into that invocation's legal output window;
- persistent carry covers exactly the history/latency interval crossing root
  calls;
- the carry plan's stack working buffer covers the restored carry plus the
  maximum newly authored events that may coexist with it;
- a full persistent buffer covers the complete simultaneously-live interval,
  including current block, history, authored latency, and any feedback delay
  owned by that representation; and
- an independently delayed feedback branch is sized from its delayed
  simultaneously-live interval and source rate, not by multiplying a source
  invocation buffer by a guessed number of outstanding callbacks.

Fan-in sums the separately calculated source maxima before storage rounding;
fanout does not multiply capacity. A non-expanding converted branch never needs
more event entries than the source events visible to that operation, although it
may conservatively inherit the source representation's capacity. These formulas
do not constrain timestamp distribution within the representation: every event
covered by the declared maximum may legally share one timestamp.

The older `calculate_event_port_buffer_capacity(...)` value-size heuristic is
therefore no longer the GraphJIT capacity calculation. Heuristics remain useful
only for choosing among already-sized storage candidates; they never replace the
rate-times-live-span formula.

Fanout does not multiply the sizing rate: several consumers of one logical
producer share the same source event stream. A merge of independent producers
sums their rates for the merged representation. Tick event producers are
contractually sorted in nondecreasing forward order from the invocation's
legal window begin. For transient
feed-forward multi-producer fan-in, each concrete `EventOutputPortId` writes its
own bounded raw sequence. Per-source conversion produces the
`EventProducerGroupPlan::source_type`. Stable merges then write a separate group
representation in semantic source order. Equal-timestamp events retain
deterministic semantic-source ordering. Common connection conversion and fanout
operate on the merged stream. The previous producer-home design is preserved in
[`front_7_event_fan_in_producer_home.md`](historical/front_7_event_fan_in_producer_home.md).
Implicit event
conversions are required to be
**non-expanding**: each source event produces zero or one target event, timestamps
are preserved, and the conversion may only preserve or discard information. Any
transformation that can generate multiple events belongs in an explicit node,
whose own output declares its resulting sizing rate.

Retained canonical event storage and transient conversion are composable rather
than mutually exclusive. A compact-carry working sequence or persistent ring may
feed a transient branch that selects the current root interval plus that branch's
declared input history before applying its conversion. This avoids repeatedly
converting retained events that the consumer cannot observe during the current
root invocation, while the canonical retained representation continues to serve
identity/history consumers directly.

The selected temporal interval does **not** by itself justify assuming that
events are evenly distributed across samples. Every event covered by the
producer's declared maximum may legally share one timestamp inside the selected
interval. For a non-expanding implicit conversion, source-sized derived capacity
is therefore a conservative allocation that cannot overflow merely because
events are temporally clustered. Identical retained conversion branches may
still share that one derived representation.

### Event work placement and avoidable-work rules

Storage lowering schedules event work at the narrowest lifetime that is still
semantically correct:

- an ordinary producer materialization runs once after that producer;
- a cyclic producer appends across slices into one root-call aggregate rather
  than resetting and rebudgeting a sequence for every slice;
- a derived sequence consumed inside that SCC is refreshed after each producer
  slice using the current slice index and size;
- a derived sequence consumed outside that SCC is materialized once at region
  exit from the complete root-call aggregate;
- persistent-ring pruning and compact-carry restore run once at root/SCC entry;
- compact-carry commit runs once at root/SCC exit; and
- detached feedback appends only the newly authored suffix after its producer,
  never the restored retained prefix.

These placements are part of the efficiency contract. Moving them to a more
frequent scope can preserve simple test cases while repeating conversion/copy
work, inflating static event budgets, or duplicating events in feedback state.

Current event lowering packs invocation-local event buffers into one fixed
root-stack allocation. Each buffer is live only from its first scheduled access
to its last scheduled access: raw callback and per-source conversion buffers end at the merge,
conversion/materialization results begin when they are written and end at their
last consumer, and feedback working buffers include their restore/append/consume/
commit steps. Buffers whose intervals do not overlap may use the same stack
bytes. An event output that appends across SCC slices remains live across the
whole SCC root invocation; per-slice conversion buffers do not inherit that
longer lifetime. Buffers that preserve events across root invocations and
per-producer overflow telemetry belong in `NodeStorage`.

The current implementation gives each logical event output one saturating
overflow counter and drops an event when that output's sequence is full. That is
one allowed implementation-defined response to a producer exceeding its declared
maximum, not part of the authored-port contract. Derived
conversion/materialization fanout does not duplicate the counter. Audio-thread
execution must never resize or allocate. Overflow of compiler-owned conversion
or materialization storage while every producer respects its declaration is a
GraphJIT sizing bug, not a producer overflow.

Executor/device telemetry should remain separate when those layers land:
`RealtimeExecutor` can count deadline misses, while the audio-device boundary can
count actual input overruns/output underruns. Those conditions have different
causes and should not be collapsed into the event-output overflow metric.

## Suggested planner facts

The pure planner should receive enough facts to make an informed decision rather
than infer them from partially lowered runtime objects.

For samples, useful facts include:

```text
block size
source channel layout
source history/latency
whether the producer reads its own output/history
producer schedule position
consumer schedule positions
consumer input history/corrected latency
conversion plan per consumer
feedback/SCC membership
graph/device boundary status
value size/alignment
```

For events, additionally include:

```text
event type size/alignment
legal produced/consumed time windows
fanout and conversion requirements
producer max-events-per-sample sizing rate
derived event capacity for each temporal representation
consumer retention requirements
```

Target/cost-model facts may include cache-line size, stack budget, preferred
scratch budget, copy/ring/conversion cost estimates, and target vector features.

For background/Tick dynamic realization the immutable plan also carries:

```text
compact runtime binding slot per node-facing dynamic port
before-node and after-node materialization operation indices
direct source/destination view bindings
stable or explicit generation-local persisted-output identity
replay binding slot and compiled maximum block-size constraint
TickMaterializationSnapshot slot/lifetime requirements
```

## Test requirements

The planner should be testable with synthetic facts and no LLVM dependency.
At minimum cover:

- zero-history/zero-latency single-consumer sample flow permits transient/direct
  lowering;
- identity fanout can share one materialization;
- one converted fanout branch does not force all consumers through converted
  storage;
- history requires only the persistent carry actually needed, not an automatic
  full-edge ring;
- large history can select a full persistent buffer under a cost model that
  makes it cheaper;
- feedback/SCC requirements derive an ordinary delayed stream with the necessary
  carry or full persistent state;
- disjoint transient live intervals reuse one stack-frame range;
- tiled/multi-channel layout changes planner facts without changing connection
  semantics;
- Tick event production outside the legal window is rejected;
- every event buffer capacity is derived from producer
  `max_events_per_index` and its exact simultaneously-live temporal span;
- unrepresentable Tick-event capacities fail planning and never fall back to a
  runtime allocation;
- carry and full-persistent candidates preserve the same event semantics while
  exposing their different copy counts to policy;
- feedback capacity is derived from delayed live span rather than multiplying
  one invocation capacity by a callback count;
- Tick event identity fanout can share an immutable event representation;
- random-access event/sample consumption remains independent from sequential-consumption storage
  planning;
- every dynamic binding slot has exactly one compatible planned source;
- materialization inputs are available before their scheduled operation and each
  result remains alive through its last planned consumer;
- equal-time event ordering survives transaction-local and persisted-data
  materialization; and
- replay requirements spanning several coverage ranges are split into legal
  imported-callback block sizes without evaluating uncovered gaps.

## Graph-revision transition planning precedes optimization

A new logical graph revision may have two compiled realizations:

```text
old executable
      |
      | safe splice at absolute position P
      v
transition realization of new graph
      |
      | last inherited transition-only port state expires
      v
steady realization of the same new graph
```

The transition realization is required only when the final steady plan cannot itself
represent inherited node-owned state. It may add compact carries, composed-history
materializations, or other bounded temporary storage. Those requirements have a
finite semantic range for ordinary history/latency and therefore an absolute expiry
position. `RealtimeExecutor` may translate that to a known block count for a fixed block
size, but the semantic handoff is at the first legal root callback boundary at or
after the expiry position.

GraphJit should plan/compile both realizations during the original graph rebuild when
both are needed. The second handoff is activation of already compiled code, not a
second asynchronous compilation. State that has evolved while the transition form was
active is reconciled into the steady realization at that handoff. If the steady
representation can directly absorb all inherited state, only the steady realization
is necessary. If another graph edit arrives before the transition expires, the next
rebuild names the already accepted destination as its predecessor. `GraphExecutor`
preserves the ordered chain. It does not discard an accepted intermediate revision.

The replaceable-pending rule that preceded this decision is preserved in
[Front 8 Replaceable Pending Transition False Start](./historical/front_8_replaceable_pending_transition_false_start_2026-11-01.md).

This transition-correctness layer must land **before further storage/code
optimization**. It is deliberately independent of later `NodeStorage` simplification:
the first implementation may use the current raw-region/carry/ring machinery, as long
as it can expose each semantic port-state view during reconciliation and preserve the
required range.

## Compiler pipeline placement

The whole-project compiler order should make the boundary explicit:

```text
ConfiguredGraph logical connections
        |
        v
schedule / dependency / SCC analysis
        |
        v
history / latency / Tick-event-window analysis
        |
        v
derive stable concrete-node port-state identities/ranges
        |
        v
derive connection storage requirements
        |
        v
choose steady sample/event implementation plans
        |
        v
reconcile old semantic state realizations
        |
        +--> direct migration into steady plan, when sufficient
        |
        `--> transition realization + finite expiry horizon, when required
        |
        v
transient liveness + reusable-region allocation
        |
        v
root declaration / canonical NodeLayout planning for required realization(s)
        |
        | NodeStorage contains only audio-thread cross-call state;
        | generated root owns fixed transient arenas
        v
specialized whole-project LLVM realization(s)
        |
        v
LLVM optimization / ORC
```

`ConfiguredGraph` remains free of storage choices. The first place
those choices become concrete is the compiler plan used to generate the whole
project kernel.
