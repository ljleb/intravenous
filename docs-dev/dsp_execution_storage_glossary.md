# DSP Execution And Storage Glossary

> **2026-11-30 accepted design change:** [Connection Delay And Weighted Latency Compensation](./connection_delay_and_weighted_compensation_direction.md).
> Use the new definitions of authored logical delay, processing latency, compensation offset, physical read latency and causal slack. Old `.detach()` names refer to source until migration.
> [Pre-change snapshot](./historical/connection_delay_before_weighted_compensation_2026-11-30/dsp_execution_storage_glossary.md).

> **2026-11-17 owner correction:** [Tick input-union coverage and feedback](./tick_input_union_and_feedback_direction.md) governs Tick coverage. Computing a value does not itself establish coverage; the full-live override is local to feedback SCCs. The full-only November 16 wording was erroneous.

_Status: normative terminology for current DSP, GraphJit, coverage, storage, and executor design documents._

This glossary names independent architectural properties directly. It intentionally
avoids using one broad adjective to imply several different facts at once.

The governing rule is:

> Use the narrowest term that states the property the sentence actually depends on.
> If a statement depends on several independent properties, state several properties.
> If no qualifier is needed, omit it.

The port model has three independent authored properties:

| Property | Alternatives | Meaning |
| --- | --- | --- |
| input access | **Sequential**, **Region**, **Coverage** | how a consumer may address supplied data |
| output production/shape | **Sequential**, **Region**, **Coverage** | the logical shape of data provided by an output |
| output realization | **Computed**, **Buffered** | whether the source promises only executable computation or an independently addressable buffer-backed resource |

A primitive's callback domain constrains its output shape: Tick permits only
Sequential outputs; Tock permits only Region or Coverage outputs. Both use
Computed or Buffered realization. Neither realization mode specifies whether
or how much the background executor caches. The normative
compatibility, demand and publication contract is [Output Capabilities, Buffer Access, And Background Demand](./output_capabilities_and_background_demand.md); earlier definitions
are preserved in the [historical predecessor](./historical/output_ports_before_computed_buffered_2026-11-16.md).

## Input access

### Sequential input / sequential consumption

A **Sequential** input consumes a bounded ordered stream during ordinary
execution. Any upstream gaps are resolved by that input's configured neutral or
manual fallback. Tock-produced sources are prepared in bounded windows before
realtime consumption.

### Region input / finite-region access

A **Region** input consumes exactly one logical Region with its full range and
identity. Region ordering is intrinsic (unlike configurable Coverage ordering).
The input can require **windowed** (bounded prepared content) or
**complete-buffer** (one fully prepared contiguous pointer) access. A Coverage
output never directly satisfies a Region input, even if it currently holds one
Region.

### Coverage input / coverage access

A **Coverage** input sees an ordered collection of zero or more explicitly
selected logical Regions, including overlapping/duplicate Regions. Its
ordering may be constrained by `CoverageOrdering`; its
`coverage()` is their positional `IndexCoverage` union. Its declared content
access may be windowed or require complete buffers for selected Regions.
Random Access inputs preserve absence; Sequential inputs alone resolve it.

## Output production/shape

### Sequential output / Sequential production

A **Sequential** output has the authored `SequentialOutputConfig` contract,
which replaces the former `TickOutputConfig` terminology. Its production is a
stream of ordered values produced by Tick on the audio thread. Tock cannot
declare a Sequential output: its Region or Coverage data may instead be prepared
for a Sequential consumer. Tick callbacks produce ordinary values at executed
positions. An acyclic computed output can declare a rule for where its values
are covered. Outputs without a rule and live Tick members of feedback SCCs
have full coverage. See
[Tick Output Coverage And Feedback](./tick_input_union_and_feedback_direction.md).
Recorded historical coverage remains a separate stored-data fact.

### Region output / Region production

A **Region** output has exactly one logical Region; full Region metadata does
not imply that its entire content is already materialized. A Region/buffered
output can satisfy a complete-buffer consumer after preparing and pinning the
whole requested Region.

### Coverage output / Coverage production

A **Coverage** output publishes zero or more logical Regions, preserving
multiplicity/overlap. Coverage-to-Region connections are forbidden. A
Coverage/buffered output does not become a single Region buffer.

### Tick and Tock callbacks

**Tick** (`tick()`/`tick_block()`) names realtime sequential execution, including
stateful feedback; **Tock** (`tock_coverage()`) names background
position-addressed evaluation. Tick declares only Sequential outputs; Tock
declares only Region or Coverage outputs. Both share Computed/Buffered
realization. One concrete primitive has one primary callback domain; modules
compose domains. A deterministic, eligible Tick computation
may be contextually replayed off-thread, but that does not make a semantic
feedback SCC replayable.

### Scalar callback / batch callback

A **scalar callback** operates on one configured concrete node instance. A
**batch callback** operates on one or more compatible instances of the same
concrete node implementation and resolved callback-facing realization. Each
lane retains its own node/configuration, state, ports, and background requests.
Batching is an optimization, not a new DSP contract. See
[Batched Node Callback Direction](./batched_node_callbacks_direction.md).

## Output realization

### Computed output

A **computed** output supplies an executable calculation without requiring a
buffer proportional to its logical covered extent. Bounded transaction-local
buffers and executor-controlled caches are permitted. Complete logical Region
pointer access is **not** guaranteed. A computed Tick output is not
historically addressable unless its replay dependencies can be satisfied.
Optional computed pages favor reclamation. Expected reuse, including reuse
after incremental changes to a background subgraph, can justify retention.

### Buffered output

A **buffered** output supplies an independently addressable buffer-backed data
resource. Its extent may be populated partially and on demand; complete Region
pointer access is possible only after that entire requested Region is prepared.
Realized buffers are not necessarily permanently resident in RAM; cache lifetime
belongs to the executor. Tick/Sequential/buffered writes form ordinary
recording data, published coherently by the background actor. Those committed
Sequential/buffered contents are non-recomputable. Region/Coverage buffered
contents are recomputable for the same selected snapshot and receive cache
priority over computed results. See the [2026-11-17 reconstruction policy](./output_capabilities_and_background_demand.md#reconstruction-and-cache-priority-owner-decision-2026-11-17).
Buffered pages favor retention within resource budgets. Memory pressure can
reclaim reconstructible Region/Coverage payloads. It cannot discard the only
recoverable copy of Sequential/buffered recording data.

The final authored enum is `OutputRealization::{computed, buffered}`. The
existing source name `OutputRetention` and values `ephemeral`/`persisted` are
migration inputs, not the intended contract. Buffer ownership, immutable
versioning, authoritative recording data and cache eviction remain separate
executor responsibilities.

## Port value type, size and pacing

### Registered continuous value type

A port's **registered continuous value type** determines the representation and
storage semantics of one transported dense value. The registry is closed/explicit in
the same architectural sense as the event- and channel-type registries. The planned
initial set includes scalar `Sample`, scalar `FractionalGlobalIndex`, and `FFTBlock`.

A static port schema may declare one concrete value type or a closed finite set of
supported value types. A multi-type port's selected member is resolved by graph
constraints before storage planning/LLVM lowering; it is not a per-value runtime tag.
Direct connections initially require equal resolved value types. Explicit DSP or
conversion nodes perform representation changes unless a future design deliberately
adds an implicit conversion.

### GlobalIndex

`GlobalIndex` is the strong 64-bit integer coordinate of samples and events in the
circular global timeline. Its bits advance modulo 2^64 and may be interpreted
explicitly as two's-complement `int64_t`; it has no context-free relational ordering.
[Circular Global Timeline Indexing](./global_indexing.md) defines its range, ordering,
and coverage algebra.

### FractionalGlobalIndex

`FractionalGlobalIndex` is the scalar Q64.64 coordinate of the global sample-index
domain. It retains the full integer global-index width and adds 64 fractional bits. It
may locate generated execution/storage or be transported as graph data. A transported
coordinate's numeric value may point somewhere other than the coordinate where that
value is stored, as in a resampler's position stream.

### Port value size

A port value's **size** is the registered value-type-specific fixed-rank extent of one
transported value in the active realization. Scalar `Sample` has no dynamic extent;
an FFT block has one dimension whose resolved value is its frequency-value count.
Size is structural realization data and must be resolved before GraphJit chooses
storage or lowers code.

Do not use **size** to mean the number of transported values in one `tick_block()`
invocation; that quantity is the port's block size.

### Port pace

A port's **pace** is a power-of-two relative quantity of transported values consumed
or produced per local logical node step. It is represented and solved as a signed
base-2 exponent. Different ports of one node may have different paces. Pace
establishes execution/index-domain relationships; it does not perform resampling or
otherwise compute new signal values.

Pace is a graph-resolved realization fact contributed through port constraints and
connections. Connections equate absolute pace exponents, and exponent differences
around a cycle must sum to zero. Non-power-of-two conversion is explicit resampling or
coordinate-driven Random Access sampling, not port pace.

Authored `port.pace() = n` constrains the local ratio between that port and one logical
step of its node. Authored `port.pace().absolute() = n` instead anchors that port's
graph-wide transported-value pace. Both accept only power-of-two factors. One absolute
anchor fixes the otherwise-free uniform scale of a connected pace component; a wholly
unanchored component defaults that one scale to project pace one.

### Fractional global coordinate

`FractionalGlobalIndex` is the Q64.64 circular coordinate used to address generated
work and continuous storage in the shared power-of-two time domain. The same type may
also be transported as graph data naming a coordinate. Resolved absolute pace
exponents are initially restricted to `[-64, +64]`; graph realization rejects a
revision outside that range.

### Per-port block size

A port's **block size** is the number of transported values presented to or produced by
that port during one `tick_block()` invocation. Under heterogeneous pacing there is no
single node-wide block size. The specialized Tick-block context exposes the resolved
count per port, and that count may be zero when the selected dyadic interval contains
no position from the port's lattice.

For an FFT-block port, `size() == 513` and `block_size() == 4` means four transported
FFT blocks, each containing the complete nonredundant complex spectrum of a
1024-sample real transform.

A Sequential input's **history-inclusive block** is the contiguous view consisting of
its resolved history immediately followed by the current block. The provisional API
name is `block_extended()`. It is a Sequential view, not a Region or Coverage;
GraphJit may alias existing storage or materialize the finite view when contiguity
requires it.

### Project sample rate, transport cadence, and sample support

The **project sample rate** is the one execution parameter exposed as
`ctx.sample_rate`. Port pace does not change it. A port's **transport cadence** is the
number of values selected from its dyadic lattice per unit of project time. Its
**sample support** is the number of time-domain project samples represented by one
value. Only pace is constrained in the initial design. For example, at a 48 kHz
project rate an overlap FFT with length 1024 and hop 512 transports 93.75 `FFTBlock`
values per second, while every block represents 1024 samples.

Distinct physical sample-rate domains and fractional resampling are deferred. The
superseded per-port-basis proposal is preserved in
[Per-Port Audio Sample-Rate Basis Proposal](./historical/per_port_audio_sample_rate_basis_proposal.md).

## Graph relations and execution structures

The design uses three distinct graph relations. They must not be collapsed into one
"execution domain" graph.

### Semantic dependency graph / semantic SCC

The **semantic dependency graph** contains the logical sample/event dependencies
needed to reason about semantic cycles. It is independent of output production,
input access, and scheduling mechanism. All delayed connections remain semantic dependencies even when resolved causal
slack permits them to read finalized values from earlier execution slices.

A **semantic SCC** is a strongly connected component of that relation.

### Same-Tick scheduling graph

The **same-Tick scheduling graph** contains dependencies that must order ordinary
Tick production within the same execution slice. In the current port model,
Tick-to-Sequential contributions are the ordinary same-Tick scheduling dependencies.

Use **same-Tick dependency**, **Tick schedule**, or **same-Tick scheduling graph**
when scheduling order is the property that matters. Under the preliminary
published-snapshot Random Access implementation, a Tick-to-Random-Access connection
does **not** create a same-Tick dependency: the consumer sees its callback-pinned
published snapshot available at callback entry, not the producer's current block. A future recent-capture
overlay that promises same-Tick Random Access visibility would add such a dependency
explicitly.

### Background evaluation DAG

The **background evaluation DAG** contains the dependencies required to satisfy
coverage demand outside the ordinary same-Tick schedule. It can contain authored
Tock execution, generated Tick replay, and dependencies traversed while proving or
executing replay. Valid persisted outputs may terminate traversal as stored
boundaries.

The background evaluation DAG is not the semantic dependency graph and is not a
second audio-thread scheduler.

### Background evaluation component

A **background evaluation component** is a statically planned component of the
background evaluation DAG with retained forward/reverse/evaluation ordering and
port metadata.

## Project transport coordinate semantics (clarified 2026-11-30)

[Project Playback And Presentation Grids](./project_playback_and_presentation_grids_direction.md)
separates the **applied project playhead** from the shared logical Tick trajectory.
They are aligned at the reference position while running, independent while paused.
A paused seek changes only the applied playhead; a running seek or resume inserts
one seam in the shared Tick trajectory. A callback's `ctx.index` names its logical
invocation on that trajectory (`G(t - p_v)` in the fixed-rate model), so callbacks
can encounter the same seam at different physical steps. Neither the logical
Sequential index nor the physical storage cursor is node-visible time. The latter
preserves retained history across global-coordinate seams. A recorder does not
create an independently controlled trajectory. Background-to-Sequential delivery
selects at the applied playhead while paused; Random Access views retain
ordinary positional semantics. Deadline failures do not advance physical
Sequential history.

## Scheduling contexts

### Audio thread / audio-thread execution

Use **audio thread** only when the scheduling or hard execution constraint actually
matters: no blocking, no request-sized allocation, pre-provisioned Tick recording,
or safe-boundary publication.

Do not use Tick as a synonym for the audio thread. Tick callbacks may also be reused
for background replay.

### Background worker / background evaluation

**Background evaluation** is the off-audio-thread work that propagates coverage
changes and requirements, executes Tock or replay work, materializes required data,
and publishes completed versions.

A **background worker** is a runtime worker that performs such work. The semantic
term is background evaluation; the number or implementation of worker threads is a
runtime choice unless a document states otherwise.

### Async capacity manager

The **async capacity manager** is non-app-module runtime infrastructure that provisions
and reclaims stable fixed-capacity blocks off the realtime path. It is independent of
background-evaluation progress: a slow background worker increases pending ownership
rather than changing the producer's no-allocation rule.

Each producer has a **producer reserve** of ready blocks. The producer supplies:

```text
C = maximum producer burst that must fit without new provisioning
L = low ready-capacity watermark
H = refill target
```

`C` is a structural bound used to derive/validate reserve policy. `L` covers tolerated
manager detection/scheduling delay plus safety margin and `H` supplies refill
headroom/hysteresis. Allocation/slab granularity is manager-owned implementation detail,
not a semantic per-producer parameter. The intended relationship is `C << L < H`.

The manager may keep allocation/release accounting private. Queue users do not require
one shared atomic logical size. Completed blocks return from the single background
worker through a released-block stream and are reclaimed/reassigned by the manager.

### Graph executor / realtime and background actors

`GraphExecutor` is the execution app module. It owns complete prepared `ExecutionGeneration` objects and application-facing staging/coordination.

Its internal `RealtimeExecutor` owns realtime mutable execution state, active/pending
realtime generations, pass-boundary activation, and realtime producer endpoints.

Its internal `BackgroundExecutor` owns its worker thread, background mutable evaluation
state, independently queued producer inputs, persisted-data computation/publication,
and immutable persisted-state versions returned to realtime.

The two actors share no mutable state object. Cross-boundary data is immutable after
publication or ownership-transferred by pointer. Their handoffs are internal runtime
communication, not app-module event propagation.

## Coverage and change propagation

### Global position / range

Use **global position** or **global range** for the coordinate system in which
sample/event data and coverage are addressed. Use **sample index** when an actual
integer sample coordinate is specifically meant.

### Coverage

**Coverage** is the exact set of global positions for which an output semantically
exists and can be requested. `IndexCoverage` is the C++ positional-set type for this
concept. `ContinuousCoverage<Value>` is the data-bearing node view. It preserves the
logical Region list.

Positional coverage is independent of persisted record boundaries and storage
placement.

### Requested coverage

**Requested coverage** is the covered output region that a consumer or internal
completion operation requires to be available or computed.

### Changed region

A **changed region** is a sound region superset whose semantic value or coverage may
have changed. It may be exact, but exactness is an optimization rather than a semantic
requirement. Every actually affected position must be included. Retained-record
replacement must not widen the already-reported downstream semantic change merely
because a physical record is split or replaced.

### Invalidation

**Invalidation** marks previously valid data as not current for a target semantic
version. It does not imply immediate destruction of the currently published readable
representation.

Use **semantic invalidation** when distinguishing semantic staleness from storage
layout or allocation changes.

### Forward coverage propagation

**Forward coverage propagation** maps current input coverage, changed-input
may-change regions, and semantic/configuration change causes to exact output coverage
and a sound may-change superset for output values. It may conservatively over-report
affected positions but must never under-report them.

For authored Tock nodes this is provided by `propagate_forward_coverage()`; eligible
Tick replay uses compiler-generated propagation from its replay declaration.

### Reverse coverage propagation

**Reverse coverage propagation** maps requested output coverage to required input
coverage. It is a sound may-read upper bound and is value-blind under the current
design; conservative over-request is legal while under-request is a correctness error.

For authored Tock nodes this is provided by `propagate_reverse_coverage()`; eligible
Tick replay uses compiler-generated propagation.

### Replay

**Replay** is background recomputation of an eligible Tick implementation using its
already generated/imported `tick_block()` wrapper. Intrinsic replayability is a node
trait; contextual replayability additionally depends on the whole upstream graph and
available data. Random Access inputs do not inherently prevent replayability: they are
dependencies that must be resolved to immutable addressable views before the replay
invocation. The audio-thread Tick path likewise sees only already-prepared Random
Access views and never runs Tock or request-driven materialization.

### Recorded Sequential/buffered boundary

A **recorded Sequential/buffered boundary** is finalized Tick-produced
buffer-backed data that can satisfy downstream historical Random Access demand
without replaying its live producer. It is a terminal stored boundary for
actually recorded positions available in the selected coherent data version. Its positional writes derive zero or more maximal contiguous Regions from
`IndexCoverage`; overlapping and touching writes merge. It therefore has Coverage
shape and cannot directly satisfy a Region input.

## Background evaluation and publication

### Background evaluation transaction

A **background evaluation transaction** is one coherent unit of invalidation-root
and demand-root collection, forward/reverse propagation, and required Tock/replay
evaluation against one coherent semantic/data-version view. When persisted state is
changed, the same transaction completes and publishes the corresponding candidate.

Forward/reverse propagation produces **prepared coverage**. It is not authoritative
until final commit promotes that coverage together with the successor persisted-state/
data snapshot and the domain-specific release of selected producer-queue prefixes.
Failure, cancellation, or stale-base rejection promotes none of that committed state.

This term describes atomic evaluation/publication semantics; it does not imply a
database transaction implementation.

A transaction may batch many roots and many disjoint regions. **Batch** is therefore
not a separate architectural domain; it describes work coalesced into one
transaction or callback invocation.

### Semantic version

A **semantic version** identifies the graph/configuration/resource/sample-rate
semantics under which values are meaningful. Do not qualify this as a coverage or
storage version: it is intentionally broader.

### Data version

A **data version** identifies one immutable published persisted-data root produced by
a completed background evaluation transaction. Use the conceptual pair
`(semantic_version, data_version)`.

### Candidate / published

A **candidate** is a not-yet-published successor being completed under a target
semantic/data version. **Published** data is the immutable version externally or
sequentially readable as the current completed result.

Published snapshots may describe known covered positions not yet
materialized, but they never expose incomplete **required windows** as
readable data. A candidate becomes published only with its promised requested
windows valid for the coherent semantic/data version.

### Reader pin

A **reader pin** keeps an immutable published representation alive while a reader
uses it. Superseded storage versions may be reclaimed after their pins disappear.
For Tick readers, pin acquisition/release and final retired-version reclamation must
be audio safe: no allocation, blocking, unbounded locking, or synchronous final-owner
destruction occurs on the audio thread.

## Storage representations and lifetimes

### `NodeStorage`

`NodeStorage` is the canonical fixed-layout **audio-thread** storage owned for an
executable realization. A logical graph revision may briefly have transition and
steady realizations, each with its own canonical `NodeStorage`. It contains realtime
`State` and compiler-selected persistent regions used by generated audio-thread
execution, packed for locality and low callback overhead.

It is not the owner of a Tock primitive's `State`, background workspaces,
dynamically sized persisted-output data, or recording capture backlogs. Tock
`State` is separately owned background acceleration state and may use dynamic
allocation. Tick and Tock primitives author the same optional nested `State`
name, but its storage and lifecycle capabilities follow the callback family.
Tock state may be migrated on the background worker after prior evaluation has
finished, or initialized fresh when migration is unsafe.

### Persisted data store, sample region, and event chunk

The **persisted data store** is the canonical retained/versioned owner for every
persisted sample or event output. Tick and Tock production feed the same store and
publish one coherent immutable root; production mode does not create another retained
read path.

A **persisted sample region** is one immutable contiguous sample payload for an
explicit `GlobalIndexRange` and channel layout. A **persisted event chunk** is one
immutable explicit range plus its complete ordered event set, which may be empty.
Neither record is a fixed-width page, and neither record boundary is determined by the
realtime root block size.

For a Tock Region or Coverage output, the persisted store also keeps the ordered
logical list of these records. That list preserves overlap and exact duplicates.
Physical range-index records and signed-seam slices do not define the list exposed to
node callbacks.

Validity is version-specific. An older readable root may remain pinned while a
successor candidate is incomplete or stale. Backing storage may be RAM,
mmap/file-backed storage, immutable chunks, compression, or another retained-data
backend without changing the sample-region/event-chunk semantics.

Do not confuse a cached computed intermediate with an authored buffered
resource. Source types named `PersistedSampleRegion` and
`PersistedEventChunk` remain implementation identifiers during migration;
they do not impose authored cache-retention semantics.

### Transaction-local materialization

A **transaction-local materialization** is an ephemeral concrete representation
created for one background evaluation transaction and reusable by consumers within
that transaction.

For a Tock/ephemeral or replayed Tick/ephemeral result feeding a background-only
Random Access consumer, the preliminary implementation may use a
**transaction-local materialization** so the consumer receives the
required addressable representation. If Random Access occurs during Tick execution,
the addressable representation must instead be materialized and selected before the
callback. Replayable Tick work may avoid or fuse materialization where the consumer
contract permits it. A transaction-local materialization is not persisted data and
carries no retention guarantee beyond the transaction/readers
that require it.

### Materialized sequential data / materialized addressable window

**Materialized sequential data** is background-produced data made available before a
future Sequential consumer runs. It is a delivery/materialization role, not an
output-retention mode; the source may be ephemeral or persisted.

For a Tock/ephemeral source, a bounded rolling **materialized sequential window** may be
sufficient when all Tick-time consumers are Sequential. If any Tick-time consumer
requires Random Access, the materialization must instead provide an immutable
**materialized addressable window**. The latter can also provide sequential slices, so
one addressable materialization may satisfy both uses for the same source subset.
Persisted sources normally need no separate playback copy: Sequential consumers can
view the appropriate pinned persisted sample regions or event chunks directly.

### Tick materialization snapshot

A **`TickMaterializationSnapshot`** is the immutable callback-lifetime owner/view set
for Tick-visible ephemeral advance materialization. It is selected at the root
boundary and remains alive through every callback reader. It is not a published
persisted-data version, has no persisted retention guarantee, and must not be called a
"published materialization." The concrete snapshot records its compiled generation
and source persisted-data version. Background packages it with that exact immutable
data root in one latest-version mailbox owner; realtime adopts only a compatible pair
at a pass boundary. Promotion and adoption relink already-built owners without
allocation, and explicit non-audio reclamation destroys returned pair owners.

### Current Tick representation

A **current Tick representation** is the mutable/current-block representation written
by Tick production and read by same-Tick Sequential consumers after the required
same-Tick dependency has executed. It is not a published persisted snapshot and is
never the baseline backing for a Random Access input.

### Producer reserve / pending queue / produced block chain / pinned prefix

A **producer reserve** is the producer-facing set/chain of already allocated writable
blocks assigned by the async capacity manager. Realtime code only acquires from this
reserve; it does not resize or provision it.

A **pending queue** is the background-facing ordered chain of already published work
for one producer. Producer reserve and pending queue are two ownership roles of the
same logical SPSC transport; they need not be one public container object.

Backing block capacities are powers of two. A producer may use a block directly for
final sample/event payload rather than first writing another retained buffer and copying
it into transport storage.

A **produced block chain** is one or more fully initialized producer-private blocks
linked together before publication. The producer passes both first and last where
convenient. Publishing the chain is one cheap pointer operation; individual entries
inside the private chain do not require atomic publication.

A **pinned queue prefix** is the finite `(first,last)` block range selected by
`BackgroundExecutor` before one background workload begins. Later insertion may link
new blocks after `last`, but the selected workload still ends at the remembered
`last`; background execution does not discover more work while processing the prefix.

Different producer queues are pinned independently. There is deliberately no atomic
relationship between the prefixes selected from different queues. An item published
concurrently with workload selection may belong to either the current or a later
background pass. If a future feature requires atomic visibility across queues, that
requirement must be designed explicitly rather than added implicitly to the queue
primitive.

For a Tick/persisted recording output, invocation-local disposition distinguishes
three cases: an untouched output publishes nothing and preserves the prior RAM recording;
an ordinarily written output publishes payload data that overwrites the addressed
range; `write_void()` publishes an explicit authoritative erase for that range. This
is fixed recording semantics, not recorder policy. An explicitly authored empty
Tick/persisted event block remains an ordinary authoritative empty event payload rather
than a recorder void; merely omitting event output authoring leaves it untouched.
Disposition covers the entire addressed Tick callback block. A scalar `tick()` block
contains one sample. Output history/latency may widen the mutable storage window, but
does not widen the recorded overwrite or erase range. Tock/persisted output instead
authors exact arbitrary coverage and does not use Tick recording disposition.

A **queue-capacity failure** means a producer could not obtain already-provisioned
blocks for work that semantically had to be published. Later replenishment cannot
recreate the missed work. Tick/persisted therefore treats such a miss as a broken
retention guarantee, and recording treats it as an incomplete recording; resource
exhaustion never authorizes intentional loss.

Block ownership follows:

```text
AsyncCapacityManager -> ProducerReserve -> producer-private -> PendingQueue
                     -> released-block stream -> AsyncCapacityManager
```

The background consumer does not splice released blocks directly into a realtime
producer reserve. It releases committed blocks to non-realtime reclamation, and the
capacity manager owns recycling/reassignment.

### Graph-generation cutover / closed producer queue

A **graph-generation cutover** is the authoritative realtime pass-boundary transition
from one complete prepared `ExecutionGeneration` to the next. Both internal actor
realizations and every required route/reserve/migration resource are prepared before
the successor pointer becomes pending. The realtime boundary publishes final
old-generation chains, publishes the already-prepared successor generation pointer to
`BackgroundExecutor`, and swaps the active realtime realization.

A **closed producer queue** is an old-generation queue after that cutover. No producer
can append further items to it, so it has a finite tail even though the background
worker may not have drained it yet. The worker may finish old-generation selected work
and drain closed old-generation queues before applying the prepared background
migration. No global atomic snapshot across those queues is implied.

Queued data is always interpreted by the generation that produced it. Stable logical
identity controls whether retained recording/persisted state survives the transition;
generation-local compiled indices do not. A disappeared producer stops future writes
without erasing a surviving destination, while a disappeared destination is retired
after remaining old-generation work is interpreted under the old graph.

A **generation-compatible persisted-state version** is an immutable background
publication tagged/bound to the graph generation whose realtime bindings may consume
it. Background publishes these through a latest-version mailbox: if several compatible
versions are produced before realtime consumes one, only the newest pending version
must be retained. A late final old-generation version is transition input for
background migration, not a version that can become active in a newer realtime
generation.

### Published-snapshot Random Access

The preliminary Random Access implementation reads one immutable selected/pinned
published representation. For persisted outputs that representation is the
persisted-data snapshot. Pending candidates, current Tick buffers, and pending realtime-produced queue blocks do not extend Random Access coverage or visibility.
A Tick callback therefore cannot observe a newly produced Tick/persisted block until
a successor data version containing it has been published and a later callback/read
context selects that version.

A future optimization may overlay a bounded recent set of newly produced queue
payloads on top of the published persisted-data snapshot so a later node in the
**same Tick** can Random-Access newly finalized data. That optimization requires a
same-Tick producer-to-consumer dependency, a source-selection branch (published
persisted region/chunk versus recent queued payload; ordered merge for events), and
pass-boundary-safe
ownership/reclamation. It is deliberately not part of the preliminary implementation.

### Port atom / incidence partition

A **port atom** is a maximal source or target subset whose members have identical
connection incidence and therefore identical correctness requirements before
storage coalescing. Sample channels are the natural initial source elements; event
ports may remain whole-port atoms unless routing semantics introduce a finer split.

An **incidence partition** splits overlapping fan-in/fan-out selections into port
atoms before storage is chosen. Storage requirements are then joined across every
use of each atom. Equivalent atoms may later share a storage policy or allocation;
partitioning for correctness and coalescing for efficiency are separate stages.

### Node-owned port state

**Node-owned port state** is the semantic history/latency state of a surviving
concrete node's ports across graph revisions. A Sequential input owns its resolved
history and its in-flight values: the values its sources have finalized that its
resolved physical read latency beyond the source’s finalization latency has not
yet let it read. The authored logical delay is not itself this storage extent. (The superseded input
wording is preserved in
[historical/input_owned_history_only_2026-11-08.md](historical/input_owned_history_only_2026-11-08.md).)
A Tick sample output owns its last `history + latency` authored values before
its next tick, each filed at the index it was authored for; latency marks the newest of
them as still revisable. A Tick event output owns the events at its last
`history + latency` positions before its next tick; latency marks the newest of those
positions as still open to further events. (The superseded sample-output finalization-index wording is preserved in
[historical/tick_output_finalization_index_2026-11-07.md](historical/tick_output_finalization_index_2026-11-07.md),
and the superseded event-output latency/future-window wording in
[historical/event_output_future_window_2026-11-09.md](historical/event_output_future_window_2026-11-09.md).)
Sample and event streams follow one lifetime and ownership model; they differ only in
what one position holds, what a fresh position holds, and how contributions to one
position combine.
This is an **as-if private state** rule: storage lowering may alias or share the data with
producer timelines or other representations, but graph replacement must preserve the
same observable state that private node-local storage would have preserved.

Connection topology is not the identity of this state. Rewiring changes future
routing while still-visible destination history remains unchanged until it ages out.
A stable identity is rooted in user-instance/concrete-node/symbolic-member and
port/channel-or-event-stream identity plus the state role. Storage representation,
capacity, offset, incidence partition and ordinary connection identity are not part of
that semantic identity.

### Transition realization / steady realization

A **transition realization** is a temporary compiled realization of a new
logical graph revision that contains extra bounded state needed to preserve inherited
node-owned port state which the steady representation cannot directly expose.
A **steady realization** is the compiled realization used after all transition-only
state has expired.

Both represent the same logical graph revision. GraphJit should compile both in the
original rebuild when both are necessary; `RealtimeExecutor` activates the transition
form at the splice and later reconciles currently evolved state into the already-
compiled steady form at a safe root callback boundary. Expiry is defined by absolute
semantic positions/ranges, even if a fixed-block implementation also precomputes the
equivalent callback count. A newer graph revision that arrives before expiry starts
from the active transition realization, not from its pending steady successor.

## Source availability

### Live source

Use **live source** only when historical values are not inherently
reproducible from the selected recorded inputs. An unreproducible
Tick/Sequential/computed source needs an explicit Sequential/buffered
recording boundary before it can satisfy historical Random Access demand.

Do not use **live** as a synonym for Tick, Sequential, or audio-thread execution.

## Style conventions

- Prefer **Tick** and **Tock** for callback/execution domains and
  **Sequential**, **Region**, **Coverage** for output production/shape.
  Preserve lowercase spelling in exact code identifiers such as `tick()`,
  `tick_block()`, and `tock_coverage()`, and in established shorthand where the
  surrounding document intentionally mirrors source/config notation.
- Use **random access** as a noun and **random-access** as an adjective.
- Use **computed** and **buffered** for authored output realization, never as
  an instruction to retain or evict cached results. `persisted` is a legacy
  source identifier; **persistent** remains ordinary storage/process lifetime.
- Use **data version** for the coherent immutable persisted-data root.
- Prefer **global position/range** when discussing coordinate semantics; use
  **sample index** when the integer sample coordinate itself matters.
- Do not infer thread placement from a port contract. State **audio thread** or
  **background** when scheduling is relevant.
