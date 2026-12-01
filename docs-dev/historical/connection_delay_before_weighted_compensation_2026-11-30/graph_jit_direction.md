# Prior timing text: graph_jit_direction.md

_Status: historical, non-normative. Source: `docs-dev/graph_jit_direction.md` at `c312a8cc`; preserved 2026-11-30._

[Current source document](../../graph_jit_direction.md) · [Replacement timing design](../../connection_delay_and_weighted_compensation_direction.md)

The following original excerpts preserve the superseded timing text and surrounding context. Source line numbers refer to the original document. Relative links in the original text are relative to its original location.

---

_Original lines 219–248:_

The second major landing-site refactor has now landed. Pure host-side connection
analysis lives in `graph_jit/connection_plan.{h,cpp}` and is intentionally usable
before LLVM/package realization. It inventories concrete nodes, classifies
connection access direction, derives Tick-to-Sequential scheduling dependencies, computes
deterministic Tick SCC/region ordering plus whole-project semantic cycle
reachability, records per-edge history/latency/conversion/boundary/feedback facts,
groups fanout by producer, derives the requirement
records consumed by the existing sample/event storage choosers, and
emits semantic transient/persistent/external storage and liveness requests.
A Region- or Coverage-produced output never becomes a same-slice sequential dependency merely
because a sequential consumer reads its materialized data. The source now uses
typed `SequentialInputConfig`/`RegionInputConfig`/`CoverageInputConfig` forms for
consumer access, typed `TickOutputConfig`/`RegionOutputConfig`/
`CoverageOutputConfig` forms for production, and separate
`OutputRetention::{ephemeral,persisted}`. Connection analysis classifies those
axes independently per sample source channel and event source/target pair. It
retains Tick -> Sequential dependencies for Tick scheduling, records Region/Coverage ->
Sequential materialization and random-access materialization separately, treats
persisted Tick outputs as stored boundaries, and proves contextual replay for
eligible Tick/ephemeral paths by traversing sequential dependencies. The retained
`BackgroundEvaluationPlan` keeps semantic SCCs separate from the background evaluation DAG and
records authored Tock execution versus generated replay. An unreproducible
Tick/ephemeral source feeding random-access demand requires an authored recorder.
The background executor itself has not landed at this checkpoint: Tock evaluation,
replay evaluation, persisted-data publication, missing-position neutral playback, and recording
consumption remain subsequent execution work.
Block-slice mismatches conservatively require materialization
until a later scheduler proves a shared subdivision. At the point this refactor
landed, the lowering capability gate still rejected ports/connections; the sample-
edge slice below was the first consumer of this analysis.

---

_Original lines 306–325:_

The storage planner consumes the storage decision already made by
`choose_sample_connection_storage_plan()`; it does not choose policy again.
Only Tick-to-Sequential branches receive sequential-storage representation handles
here; random-access and background-materialized branches remain unresolved for the later
background evaluation component executor. Whole-
port conversion is channel-granular: layout-only conversion and mono-to-stereo
duplication bind existing producer channels directly, while arithmetic conversion
materializes only its computed result channels. Semantic channel projection and
permutation preserve each source channel's storage producer identity and
independent read latency while complete target contributions normalize into
canonical target order. Feed-forward conversion kernels read resolved semantic
channels directly, including channels backed by different producer
representations, rather than gathering a contiguous conversion input. GraphJIT
uses `ChannelConversionRegistry` to validate supported semantic conversions but
does not invoke its contiguous-block conversion callback for these operations.
Detached composition writes into a persistent feedback timeline, including
conversion, permutation,
unequal-latency alignment, and migration. This does not reintroduce connection
helper nodes. External boundaries remain capability-gated rather than being
approximated with transient storage.

---

_Original lines 745–770:_

- **Samples:** ordinary internal Tick-to-Sequential transport is complete across direct and
  transient storage, fanout/deduplicated conversion, channel composition and
  projection/permutation, declared history/output latency, whole-graph latency
  compensation, compact carry/persistent rings, and `detach()` SCC feedback. A
  sample producer inside an SCC may also fan out to downstream acyclic identity or
  converted/history-bearing consumers. What remains is not another ordinary sample
  transport mode: mixed Tick/background and background-only delivery are planned
  by the background-evaluation topology and still require the executor work in
  coverage/background points 14-19 below. Root I/O is not a boundary-connection
  mode; it is expressed by concrete system/communication node types.
- **Events, feed-forward:** internal Tick-event direct/transient sequences, block
  adaptation, non-expanding conversion, fanout, stable multi-producer fan-in,
  compact retained carry, persistent rings, and retained converted fanout are
  implemented. Independent producers write bounded local sequences which are
  stable-merged in semantic source order after the final producer, so equal-time
  event ordering is deterministic before conversion/retention/fanout.
- **Events, cyclic:** event operations now carry their execution scope in the
  storage plan. Primitive-scoped operations run for every SCC slice;
  region-scoped operations run once at region entry or exit. This supports
  cyclic source history/latency, ingress and inter-region streams, split fanout
  scopes, same-SCC fan-in, converted/history-bearing feedback, and disconnected
  ports without execution planning inferring a window from buffer consumers.
- **Both kinds:** the root graph is required to have zero public/boundary ports.
  Device I/O and communication with other application modules enter through
  concrete node types, so there is no future root-boundary transport ABI to add.
  Random-access and background-materialized directions remain a separate lowering capability.

---

_Original lines 774–788:_

| Connection shape or feature | Current state | Storage behavior or remaining requirement |
| --- | --- | --- |
| One-source, exact-layout, zero-retention feed-forward | Implemented | Compatible consumers alias the producer representation directly. The producer still has addressable current-block backing, but the connection adds no copy. |
| Producer/consumer block-size mismatch | Implemented | The storage plan places the required block materialization before or after the relevant primitive while preserving absolute sample indices. A sliced producer can accumulate a root-call representation for unsliced or differently sliced consumers. |
| One producer with multiple consumers | Implemented | Identity fanout aliases one canonical representation. Equivalent converted branches share derived result channels and materialization work. |
| Channel projection, permutation, or duplication | Implemented | Each target channel binds directly to its resolved source channel and frame delay. Layout-only conversion does not gather or copy a synthetic contiguous input buffer. |
| Arithmetic channel/layout conversion | Implemented | Conversion reads the resolved semantic source channels and materializes only result channels that cannot be expressed as aliases. |
| Multi-source channel composition/fan-in | Implemented | The target layout is resolved channel by channel. Aliasable channels remain direct; arithmetic mixing/conversion materializes only the affected result channels, with latency alignment applied before composition. |
| Source history, output latency, and target read history/latency | Implemented | Timing analysis derives the exact retained horizon. Small horizons use stack working storage plus persistent carry; larger horizons use a full persistent timeline. Consumers retain one unconditional resolved-channel lookup path. |
| Unequal feed-forward path latency | Implemented | Whole-graph cumulative latency analysis assigns compiler-owned read compensation to faster branches before conversion, composition, projection, or fanout. |
| Detached feedback within one SCC | Implemented for internal Tick-to-Sequential samples | A fixed-capacity delayed timeline uses the same transient/carry/full-storage alternatives. Producer-home and branch-local writers support history, latency, conversion, permutation, composition, and nonzero `loop_extra_latency`. |
| Cyclic producer with ordinary downstream fanout | Implemented | The SCC timeline is updated slice by slice; downstream identity or converted/history-bearing branches are realized at the scope where the completed SCC result becomes available. |
| Acyclic ingress or an edge between execution regions | Implemented | Explicit before/after materialization placement carries the resolved channel representation across the schedule; persistent storage is used only when the semantic history/latency lifetime crosses root calls. |
| Mixed Tick/background or background-only sample delivery | Planned; Tick lowering capability-gated | The connection/background plan now preserves each contribution independently. Playback/materialization belongs to background execution rather than another sequential sample-buffer representation. |
| Unconnected sample port in Tick lowering | Implemented | An unconnected input binds to compiler-emitted constant sample data filled with its declared `default_value`. An unconnected output receives an ordinary writable buffer sized from its declared history/latency; retained samples use the same stack-plus-`NodeStorage` or full-`NodeStorage` choice as connected outputs. |

---

_Original lines 792–806:_

| Connection shape or feature | Current state | Storage behavior or remaining requirement |
| --- | --- | --- |
| Same-SCC, one-source, zero-retention exact-type feed-forward | Implemented | The cyclic producer appends into one aggregate sequence across all root-call slices. Same-region consumers select their current absolute-time slice directly. |
| Same-SCC non-expanding conversion | Implemented | A derived sequence is materialized after each producer slice, before its in-region consumer. |
| Same-SCC target history | Implemented | Canonical retained storage keeps restored root history and earlier-slice events visible. Exact-type consumers read that storage directly; a converted derived branch materializes `[slice-history, slice-end)` after each producer slice. |
| Same-SCC source history | Implemented | A history-bearing cyclic output writes one bounded invocation-local sequence. A slice-scoped stable merge inserts it into the retained canonical aggregate, so an event authored behind the previous slice tail does not violate append ordering. |
| Same-SCC source latency consumed by a non-detached target | Implemented | The same invocation-local merge keeps future-authored events sorted in the canonical retained timeline; exact consumers filter it directly and converted consumers receive a slice-scoped view. |
| Detached feedback within one SCC | Implemented for Tick sources | The delayed live span includes source/target history, authored latency, and `loop_extra_latency`, then selects the shared transient/carry/full storage planner. Exact consumers alias the delayed stream; non-expanding conversions materialize before the consumer slice. Temporal sources feed feedback from an invocation-local stream, so only newly authored events are delayed, and bounded insertion preserves time order across overlapping history. |
| Cyclic producer to acyclic consumer | Implemented | Materialize once at SCC exit from the complete root-call aggregate. Exact type, non-expanding conversion, outbound target history, and authored source latency compose with compact carry or a canonical persistent ring. |
| Acyclic producer entering a cyclic region | Implemented | Exact-type consumers read the completed root-call aggregate directly. Converted ingress is materialized once at target-region entry. |
| Edge spanning distinct cyclic regions | Implemented | The source aggregate remains live across regions. Conversion runs at source-region exit and the downstream region reads its absolute-time slices. |
| Multi-producer fan-in touching a cyclic region | Implemented | Acyclic producers merge once after their completed invocation; each cyclic-region stage merges bounded raw `EventOutputPortId` callback streams after that region's final producer on every slice. A compiler-private source-index sidecar on the canonical aggregate preserves semantic equal-time ordering even when execution-region order differs from source order. Compact carry and persistent rings retain the indices with their events. |
| One derived materialization consumed both inside the source SCC and downstream | Implemented | Representation sharing is keyed by conversion and execution scope. The in-SCC and SCC-exit branches receive distinct scope-correct derived representations. |
| Mixed Tick/background or background-only event delivery | Planned; Tick lowering capability-gated | Per-source/per-target delivery is retained in the background plan. Playback/materialization belongs to background execution rather than another sequential-storage kind. |
| Unconnected primitive event port | Implemented in Tick lowering | Inputs receive a reset zero-capacity sequence. Outputs receive a bounded sink sized from `max_events_per_index`, history, latency, and root block size, with normal overflow telemetry. |

---

_Original lines 821–857:_

- **Landed:** replace the sample/event implementation enums with the three
  storage plans—transient stack, transient stack plus persistent carry, and full
  persistent `NodeStorage`—while keeping aggregation/conversion/feedback as
  separate operation facts;
- make every event capacity a required compile-time result of
  `max_events_per_index` and the exact simultaneously-live temporal span; an
  invalid/unrepresentable result must fail compilation rather than select a
  fallback;
- **Landed:** move invocation-local sample and event backing out of
  `NodeStorage` and into live-range-packed generated-root stack arenas, with
  direct resolved-pointer bindings and no runtime storage-kind branch;
- **Landed:** plan feedback as an ordinary delayed derived stream using the same
  transient/carry/full alternatives, with event feedback sized from
  rate-times-live-span rather than `source_capacity * (latency + 1)`;
- **Landed:** each concrete `EventOutputPortId` owns its raw callback storage.
  Each `EventProducerGroupPlan` owns a separate fan-in representation. Source
  conversions run before the merge and the common connection conversion runs
  after the merge. This replaces the earlier event producer-home design, which
  is preserved in
  [`front_7_event_fan_in_producer_home.md`](historical/front_7_event_fan_in_producer_home.md);
- surface the existing per-logical-output saturating overflow counters; and
- **Landed:** the shared chooser now enumerates and scores all three
  candidates from copied bytes, addressed bytes, stack footprint, persistent
  footprint, and a configured stack bound while preserving the old crossover
  under default weights. Acyclic event fan-in supplies topology-local raw-output
  and aggregate footprints plus stable-merge copy counts.
  `GraphJitConfig` now supplies one cost model to sample, event, and feedback
  planning, and lowering enforces its stack limit against the final packed
  sample+event stack allocation, re-planning eligible buffers into `NodeStorage`
  when necessary. Event lowering then costs the concrete shared conversion and
  feedback operations before final storage realization: conversion output
  writes are counted once, full-persistent source reads and delayed-stream ring
  writes are explicit, compact feedback includes restore/commit copies, and
  identity fanout adds no copy. The remaining work is alias-versus-materialize
  comparison, weight calibration, and refining which eligible buffer is moved
  when several alternatives can satisfy the same limit. The fixed 64-event and
  16-KiB thresholds have been removed.

---

_Original lines 888–899:_

For a new combination, first extend semantic facts and scheduling legality, then
choose one of the three storage plans for each canonical or derived
representation. Identity aliasing, merge, conversion, block/SCC adaptation, and
feedback delay are explicit operations over those representations rather than
additional storage kinds.

Sample output authored latency is also a revision horizon. `OutputPort::update()`
may rewrite any of the preceding authored-latency frames, so canonical sample
storage retains that horizon across root calls. Detached copy/composition writers
unconditionally refresh the available authored-latency prefix together with the
current block; producer-home feedback needs no copy because revisions already hit
the persistent canonical ring directly.

---

_Original lines 943–954:_

Fresh compiler-owned persistent connection state is lifecycle-owned. Sample
feedback/carry/alignment raw regions and persistent event representations install
`NodeLayout` raw initializers; exact-shape persistent regions skip initialization
when migration restores their bytes. The generated Tick root contains no per-detach
first-call initialization guard. Transient event sequences are fixed stack/SSA
state for one root call and reset there. Initialized feedback samples
remain authoritative until the corresponding producer values have actually been
authored. Generated execution keeps one migratable, saturating authored extent for
each producer whose revision horizon is read by detached feedback. All detach writers
from that producer share it. SCC slices add their projected root-prefix count when
deciding which revision frames are valid, and the stored extent advances once per
complete root callback. There is no mutable warmup counter per detach.

---

_Original lines 963–1175:_

1. **Stable node-lowering phases.** **Landed.** Separate host-side inventory/analysis,
   declaration/layout planning, package callback-import planning, configuration
   planning, execution planning, and LLVM realization without widening the
   accepted graph shapes.
2. **Multiple zero-port primitives.** **Landed.** Add deterministic execution order,
   multiple canonical declarations/configurations, callbacks from several
   packages, and several selected callbacks from one package. Preserve per-primitive
   `skip_block` legality as scheduler metadata; the root itself exports only
   `tick_block`.
3. **Configuration relocations.** **Landed.** Reconstruct configured pointer fields
   from already-resolved retained-global relocation records. Retained globals are
   imported as deduplicated package roots, native pointer bytes are zeroed during
   planning, and immutable node configuration LLVM contains symbolic pointers,
   byte addends, and explicit null entries rather than native process addresses.
4. **Primitive maximum-block splitting.** **Landed.** Primitive execution steps
   carry their accepted maximum block size, and one LLVM-emission path slices
   both tick and skip invocations while advancing sample indices correctly.
5. **Stable connection-analysis plans.** **Landed.** Pure host-side planning now
   records node/dependency topology, deterministic SCC/region scheduling,
   producer-group/connection temporal facts, sample/event chooser requirements,
   and semantic liveness/storage requests before any package LLVM is consumed.
   Sequential-storage policy selection remains in
   `choose_*_connection_implementation()`; random-access and mixed-delivery
   directions are classified separately. Configured
   symbolic-node records are metadata only: execution planning follows concrete
   bundles and configured connections directly and never lowers legacy/internal
   symbolic nodes and runtime helpers.
6. **Simple feed-forward sample connections.** **Landed.** Internal whole-port
   Tick-to-Sequential sample edges realize `direct` and `transient_materialization` with
   bounded sample backing only. Reflected binding records hold concrete resolved
   per-channel pointer/stride slices; imported primitive wrappers reconstruct
   invocation-local `InputPort`/`OutputPort` facades from those pointers and the
   absolute sample index.
   No sample facade, cursor object, `SharedPortData`, or raw-region initializer is
   stored in `NodeStorage`.
7. **Stable sample-representation realization.** **Landed.** The point-6
   one-buffer-per-producer realization has been replaced by a producer-group
   storage plan with immutable representation handles, canonical producer
   representations, per-connection representation resolution, explicit transient
   lifetime semantics, and deterministic aligned byte-range packing in one
   transient arena. Dead ranges are reusable at sub-range granularity, including
   partial holes left by differently-sized representations. Primitive bindings no
   longer encode raw buffer identity. No retained
   representation is faked with transient storage; persistent/feedback/external
   kinds remain capability-gated for their dedicated later steps.
8. **Sample fanout, layout conversion, and channel composition.** **Landed for
   feed-forward Tick-to-Sequential branches.** One canonical producer-layout representation
   is written once; identity, layout-only, and mono-to-stereo consumers bind its
   channels directly. Arithmetic converted fanout still uses a deduplicated derived
   result representation. Pure semantic channel projection/permutation and
   aliasable conversion bind target channels directly to resolved producer channel
   slices, preserving each producer's independent capacity and read latency without
   gathering a synthetic target-layout representation. Mixed compositions are
   channel-selective: aliasable channels remain direct, while arithmetic conversion
   reads distinct resolved source channels and materializes only its result channels.
   Materialization is generated
   whole-project LLVM using absolute-position-addressed storage and contains no
   runtime converter object, heap allocation, or `OutputPort` conversion state.
9. **Sample history and latency.** **Landed for declared sample history/latency in Tick execution.**
   `compact_persistent_carry` uses one transient absolute-position-addressed working ring plus
   exactly the retained tail in persistent raw `NodeStorage`; the tail is restored
   before its producer and committed after producer-side materializations. Larger
   retention uses `persistent_ring`, binding primitives directly to one power-of-two
   persistent ring. Immutable input bindings carry authored history/read latency;
   aliasable converted branches read retained producer history directly, while
   arithmetic derived results materialize the historical window they actually need.
   Both modes use absolute sample-index addressing. The **currently landed** generation
   migration for compiler-owned raw regions is only an exact-shape copy keyed by the
   current storage plan; transient arenas never migrate. That implementation is not
   the final semantic contract for declared output latency or input/output history.
   Before optimization work proceeds, graph-revision reconciliation must preserve those
   port-visible windows as concrete-node-owned state even when the old/new storage
   representation, source connection, fan-in set, or retained size changes. Feed-forward whole-graph
   path-latency equalization is also landed: cumulative node/internal/output latency
   propagates through the schedule, faster branches receive compiler-owned read
   compensation, and that timing survives conversion, fanout, channel composition,
   history, and target-channel projection/permutation. Feedback/SCC latency is
   realized by point 12 below.
10. **Event-port realization refactor and simple event flow.** **Landed for direct, transient block adaptation, conversion, feed-forward fanout, and multi-producer fan-in.**
    Events use compiler-planned bindings over bounded representations; imported
    primitive wrappers reconstruct invocation-local event facades rather than
    persisting `EventSharedPortData`/port objects. Transient representations are
    lifetime-packed into a fixed generated-root stack arena, while bindings hold
    already-resolved pointers to stack or persistent storage. Exact-type, zero-retention,
    unsliced Tick producer groups realize direct bounded sequences. Sliced
    producers use a bounded invocation aggregate. Exact-type consumers alias it
    and select their absolute-time window without a copy; conversion creates an
    explicitly scoped derived sequence.
    Event conversion plans are preserved by semantic analysis and realized as
    explicit transient sequence operations; identical converted fanout branches
    share one derived representation/materialization. Tick event outputs are
    contractually emitted in nondecreasing forward order from the callback
    invocation's legal window begin. Each concrete `EventOutputPortId` writes a
    bounded raw callback sequence. Multi-producer event inputs convert each raw
    sequence to the `EventProducerGroupPlan::source_type`, then merge the
    converted sequences in semantic source order into a separate canonical
    aggregate. Retained aggregate storage, common connection conversion, and
    fanout all operate downstream of the merge. Fan-in spanning several
    execution regions stages raw or source-converted callback streams into one
    canonical aggregate as each region makes them available. Its compiler-private
    source-index sidecar lets later stages insert equal-time events at their
    semantic source position while authored ports continue to see an ordinary
    contiguous `TimedEvent` sequence.
    Implicit conversions are intentionally non-expanding: one source event may
    produce zero or one target event, never generate additional events.
11. **Event retention.** **Compact carry and persistent-ring identity retention landed.**
    Small retained windows use a transient working sequence plus a migration-identified
    persistent raw carry. The carry is restored before the producer, producer slices
    append into the working sequence, and commit filters exactly the next root
    invocation's `[end-history, end+latency)` window while preserving absolute event
    timestamps. Larger retained windows bind producer and consumers directly to one
    migration-identified persistent power-of-two ring. The ring stores monotonic
    read/write indices and expires only events older than the current retained-history
    boundary before producer execution, so no retained tail is copied at root-call
    boundaries. Event outputs declare a finite nonnegative `max_events_per_index`
    static sizing rate in `EventOutputProperties`; GraphJIT combines that rate with
    each representation's temporal span to derive static capacities and uses the
    retained representation capacity as input to storage-plan comparison. The
    declared maximum bounds total events in the represented window without
    constraining their timestamp distribution. Exceeding it has
    implementation-defined behavior and must never grow storage or allocate on
    the audio thread. The current implementation owns one saturating overflow
    counter per logical output and drops an event when its bounded producer
    representation is full; that response is not part of the port contract.
    Retained canonical representations may now feed transient consumer branches:
    compact-carry working sequences and persistent rings materialize the current root
    window plus each branch's declared input history, then apply the existing
    non-expanding conversion plan. Identical retained converted fanout branches share
    one transient representation. Derived capacity remains source-capacity-sized
    because the declared maximum does not require events to be distributed
    uniformly across timestamps. Event feedback storage lands in point 12; telemetry
    surfacing remains; transient event backing and direct-pointer binding are landed.
12. **SCC/feedback execution.** **Sample and Tick-event feedback landed.**
    Sample `detach()` now executes through feedback-aware SCC
    scheduling with nonzero reflected `scc_feedback_latency`, producer-home or
    branch-local retained timelines selected through the shared storage planner,
    source latency/history, channel conversion,
    projected/permuted composition, unequal-latency mixing alignment, exact-shape
    generation migration, and ordinary identity/converted/history fanout from an
    SCC producer into downstream acyclic regions. For internal Tick-to-Sequential sample
    connections this closes the normal transport surface; the remaining sample
    connection gates are random-access/background delivery directions; root I/O is represented by
    ordinary concrete system/communication nodes rather than boundary ports.
    Event feedback accepts Tick-produced exact or non-expanding converted streams,
    including source/target history, source latency, and same-SCC fan-in. The
    implementation covers same-delay
    detached fanout, burst retention, changing root-call sizes, and generation
    migration. Each slice's feedback append copies the events of the producer
    group's stream that became final during that slice, so every event is delayed
    once, even when a latent producer adds it among events it authored earlier
    (implementation status, 2026-11-10; the earlier root-call cursors copied the
    newly appended suffix). A cyclic producer may also
    fan out to an acyclic consumer through one SCC-exit materialization, including
    non-expanding conversion and target history backed by compact carry or a
    canonical persistent producer ring. Same-SCC non-detached conversion and
    temporal consumption run after each producer slice. Ingress conversion runs
    at region entry, inter-region conversion at source-region exit, and mixed
    in-SCC/downstream fanout receives distinct scope-correct derived
    representations. The audit matrix above is authoritative for the remaining
    combinations.
13. **Root I/O node integration.** Keep the configured project root zero-input and
    zero-output. Device I/O and communication with other application modules are
    ordinary concrete node definitions that own the relevant external resource or
    application-module bridge; GraphJit must not add a root boundary-binding ABI.
14. **Landed: legacy generated-node graph executor and dynamic concrete-port
    schema fallbacks deleted.** `ModuleLoader` publishes `ConfiguredGraph` and
    derives source introspection directly from it. The `GraphLowerer`/
    `GraphCompiler`/`RuntimeGraphRoot` path, obsolete generated routing nodes,
    type-erased runtime facades, old root ABI and legacy callback-context spans are
    gone. Static constexpr concrete-node ports are enforced in both public
    `IV_NODE` and internal builder entry points; dynamic topology, instances and
    per-instance connection metadata remain supported.
15. **Landed: independent port contracts and generalized connection planning.**
    Input access, output production, and output retention remain distinct through
    the builder, serialization, compiler records, per-channel tiling and GraphJit
    planning. Connection compatibility is classified per source channel/event pair;
    only Tick -> Sequential contributes same-slice scheduling and sequential storage,
    while Tock materialization/materialization and persisted Tick boundaries are retained
    as background facts. Unreproducible Tick/ephemeral -> RandomAccess demand is the
    remaining connection-level rejection and requires explicit recording.
16. **Landed checkpoint: replayability trait and contextual replay planning.** The
    checked-in trait currently opts in an existing `tick()`-only node with no `State`,
    no Random Access inputs, history or latency and a fixed-version pure/deterministic
    contract. GraphJit retains the generated `tick_block()` import, proves upstream
    availability through ordinary Sequential dependencies, stops at persisted
    boundaries, rejects replay cycles and records generated pointwise F/R plus
    background replay ordering. The target contract removes only the Random Access
    prohibition: such inputs become ordinary prepared replay dependencies, with
    authored conservative F/R where their address mapping is not mechanically
    pointwise. Contextual replayability remains a per-path compiler fact, not an
    output config field.
17. **In progress: subset-based storage inference and ordinary background evaluation.**
    Exact source/target port-atom incidence partitioning, capability joins, and
    immutable storage planning have landed. Source representations now
    select canonical persisted data/current-Tick views/materialized or transaction-local placement;
    direct views stay copy-free, while derived conversion/fan-in templates share only
    under an exact compile-time key, with materialized addressable results subsuming
    otherwise-identical materialized sequential results. The current monolithic executor substrate still owns active/pending `CompiledGraph` +
    `NodeStorage` realizations pending the internal decomposition of the `GraphExecutor`
    app module into `RealtimeExecutor` and `BackgroundExecutor` actors,
    stages pending storage without sampling live state, performs migration at explicit
    quiescent-boundary activation, and keeps activation out of its Tick entry point.
    The executor now also realizes compiler-planned background-evaluation accumulator records as a
    reusable `BackgroundEvaluationCall`, runs exact transactional forward/reverse propagation
    through the generated roots, accumulates fan-in/fan-out before the one-call-per-node
    callbacks. Committed semantic coverage is now separate from the standalone,
    executor-independent reusable propagation workspace: F/R produces a move-only
    prepared result exposing exact changes/requirements and immutable per-node
    activity. Reverse-demanded nodes receive `evaluate` only after both traversals
    succeed. No public executor operation commits the candidate after F/R alone.
    `BackgroundEvaluationTransaction` retains that prepared result and promotes it
    only at final transaction commit, together with persisted-data publication when a candidate
    is present.

---

_Original lines 1321–1343:_

    Treat each surviving input history and output history/latency window as though it
    were private state owned by that concrete node/port, regardless of how the steady
    storage planner aliases or shares it. Carry stable node/symbolic-member/port/channel
    identities plus realization metadata across generations, preserve the overlapping
    valid temporal range, and materialize temporary transition state when the new
    steady representation cannot itself expose inherited values. `RealtimeExecutor`
    activates the transition realization at the graph splice and, when its finite
    inherited-state horizon expires, switches at a safe root boundary to the already
    compiled steady realization. This correctness stage is mandatory before storage or
    code optimization work.
21. **Finish remaining authored-node semantics** (compiler-owned regions,
    activity/TTL, detach, events and skip scheduling).
22. **Add first-class primitive callback batching.** Add the typed batch ranges and
    trait-normalized scalar/batch helper pairs for Tick, skip, Tock and forward/reverse
    propagation; retain both compiler anchors; classify compatible resolved
    realizations; and let Tick/background schedulers group ready same-class nodes while
    retaining scalar fallback. Use symbolic-node member grouping as a hint but discover
    batching opportunities over the flattened concrete graph. See
    [Batched Node Callback Direction](./batched_node_callbacks_direction.md).
23. **Optimize** with measurement-driven batch sizing, cross-node SIMD, loop fusion,
    materialization placement, storage liveness and bounded immutable-value
    specialization only after state continuity and the remaining correctness semantics
    are established.

---

_Original lines 1681–1685:_

- authored Tick node `State`;
- history/latency/feedback carry selected for persistent placement;
- full fixed persistent sample/event buffers selected for realtime access;
- root/compiler-owned realtime activity state; and
- other fixed-size compiler-selected regions touched by the audio root.
