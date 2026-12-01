# Prior timing text: sequential_port_storage_planning.md

_Status: historical, non-normative. Source: `docs-dev/sequential_port_storage_planning.md` at `c312a8cc`; preserved 2026-11-30._

[Current source document](../../sequential_port_storage_planning.md) · [Replacement timing design](../../connection_delay_and_weighted_compensation_direction.md)

The following original excerpts preserve the superseded timing text and surrounding context. Source line numbers refer to the original document. Relative links in the original text are relative to its original location.

---

_Original lines 34–37:_

Aliasing, direct forwarding, fan-in, conversion, feedback delay, and SCC work
placement are operations over those buffers, not additional storage plans. LLVM
may subsequently eliminate a buffer or scalarize it, but storage planning does
not depend on that optimization.

---

_Original lines 180–190:_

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

---

_Original lines 247–250:_

Batch scheduling may prefer to make several same-realization nodes ready before
executing them together. That scheduling choice must not change storage correctness:
all normal history, latency, feedback, liveness, and per-port pace dependencies are
still satisfied before a lane enters the batch.

---

_Original lines 349–360:_

- a Sequential input owns the resolved values in its history window and its
  in-flight values: the values its sources have already finalized that its read delay
  beyond their latency (compiler-owned compensation or an authored `detach()` delay)
  has not yet let it read;
- a Tick sample output owns its last `history + latency` authored values before its next
  tick. Storage files each value at the index it was authored for; latency only marks
  the newest `latency` of those values as still revisable through
  `OutputPort::update()`, and each consumer observes them through its `read_latency`;
  and
- a Tick event output owns the events at its last `history + latency` positions before
  its next tick. Latency only marks the newest `latency` positions as still open to
  further events, and each consumer observes them through its `read_latency`.

---

_Original lines 394–402:_

The same holds for any read delay beyond the source's latency, not only for
compiler-owned compensation: a Sequential input that reads its source through an
authored `detach()` delay owns the values that delay has not yet let it read, and `c`
counts both. (Newly settled 2026-11-08.)

A fresh position of an input's window holds what freshly initialized storage would
hold there. Storage behind a `detach()` starts at that detach's initial value: the
authored one, otherwise the neutral value of the input it feeds. Any other fresh
position holds the input's `neutral_value`. (Newly settled 2026-11-08.)

---

_Original lines 409–415:_

Newly settled (2026-11-09, human co-author). Every rule in this section, and every
rule elsewhere about which positions a port owns, when data at a position becomes
final, how a read delay (source latency, compiler-owned compensation, or an authored
`detach()` delay) moves data from a producer to a consumer, which state survives a
graph edit, and how that state is identified, applies to sample streams and event
streams alike. In those rules, "value" means the data at one position: one sample for
a sample stream, and the events at that position for an event stream.

---

_Original lines 419–428:_

1. **What one position holds.** A sample position holds one value, and authoring it
   again overwrites it. An event position holds a set of events, and authoring adds an
   event to it; an authored event is never removed or changed.
2. **What a fresh position holds.** A fresh sample position holds the initial value
   of the `detach()` it lies behind, otherwise the input's `neutral_value`. A fresh
   event position holds no events.
3. **How several contributions to one position combine.** Sample contributions sum
   through their conversion coefficients. Event contributions merge: events are
   ordered by position, then by semantic source index, then by the order in which
   their source authored them.

---

_Original lines 433–446:_

- an event input reads its source at `position - read_latency`: an event its source
  authored at `P` reaches the input at `P + read_latency`;
- latency compensation equalizes the path latencies of a node's event inputs together
  with its sample inputs, so a node's inputs observe aligned positions whatever their
  stream kind. Inside a feedback loop the same holds over the loop's edges that are
  not detached; an input read through `detach()` keeps its authored delay, because
  its path latency includes the node's own output path latency plus the loop's, which
  no compensation can equalize (newly settled 2026-11-10);
- an event input owns its history and its in-flight events: the events its sources
  have already finalized that its read delay beyond their latency has not yet let it
  read. The extent rules above apply to them unchanged; and
- a `detach()` on an event connection is identified like one on a sample
  connection: by its producer port, then by its consumer port, then by its latency
  (and, for a sample stream, its initial value).

---

_Original lines 484–492:_

Newly settled (2026-11-09, human co-author): observable state survives an edit exactly
when its owner is identified in both graphs. New anonymous concrete nodes start
with fresh state, including the compiler-owned storage that holds their outputs.
A `detach()` is a first-class
structure, not a node. Its structures (delayed timelines, alignment rings) are
identified by its producer port when that port has an identity; then also by its
consumer port, when that port has an identity and the producer port is missing or does
not tell the detach apart; then also by its latency and initial value. A detach that
none of these tells apart has no identity.

---

_Original lines 880–890:_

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

---

_Original lines 950–1049:_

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

---

_Original lines 1523–1525:_

latency/history/feedback event stream
    -> persistent event retention sufficient for the required window
```

---

_Original lines 1548–1559:_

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

---

_Original lines 1613–1623:_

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

---

_Original lines 1705–1737:_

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
