# Graph JIT Direction

> **2026-11-30 accepted design change:** [Connection Delay And Weighted Latency Compensation](./connection_delay_and_weighted_compensation_direction.md).
> The new design supersedes explicit feedback-cut selection and DAG-only compensation. Resolve weighted constraints before deriving scheduling and storage; descriptions of existing `FeedForwardLatency`, detached storage and scheduling below are implementation status, not the target contract.
> Lower callback coordinates from the shared logical trajectory (`G(t - p_v)` in the fixed-rate model), not a common current physical coordinate or a numeric subtraction from it. Scheduling choices must preserve node-visible time as well as data reads.
> [Pre-change snapshot](./historical/connection_delay_before_weighted_compensation_2026-11-30/graph_jit_direction.md).

> **2026-11-16 normative port/executor update:** [Output Capabilities, Buffer Access, And Background Demand](./output_capabilities_and_background_demand.md)
> supersedes older wording about output retention, whole-Region materialization,
> and Tick-only Sequential output declarations in this document. Source-status
> observations using `TickOutputConfig`/`OutputRetention` still describe the
> unmigrated implementation; they do not redefine the target contract. The
> displaced design is preserved in the [historical predecessor](./historical/output_ports_before_computed_buffered_2026-11-16.md).

_Status: current design direction for whole-project graph compilation and serialized executable realization._

[Batched Node Callback Direction](./batched_node_callbacks_direction.md) defines the planned normalized scalar/batch node callback API and the scheduling rules GraphJit will use to exploit it.


> **Random-access representation boundary:**
> [Random-Access Port Data, Audio Value Types, And Input Contract Direction](./random_access_port_data_direction.md)
> defines `ContinuousRegion<Value>` and `ContinuousCoverage<Value>` as the node-facing
> continuous views. `PersistedSampleRegion` and `PersistedEventChunk` remain owning
> runtime records. `ContinuousRegionStorageView` is their non-owning callback ABI.

Related documents:

- [DSP Execution And Storage Glossary](./dsp_execution_storage_glossary.md)
- [project_graph_application_architecture.md](./project_graph_application_architecture.md)
- [sequential_port_storage_planning.md](./sequential_port_storage_planning.md)
- [coverage_and_background_evaluation.md](./coverage_and_background_evaluation.md)
- [realtime_background_execution_and_queues.md](./realtime_background_execution_and_queues.md)
- [builder_lowering_pipeline_design.md](./historical/builder_lowering_pipeline_design.md)
- [intravenous-llvm-hot-reload-and-whole-graph-design.md](./historical/intravenous-llvm-hot-reload-and-whole-graph-design.md)
- [event_flows/README.md](./event_flows/README.md)

## Responsibility

`GraphJit` is an application module whose single responsibility is to
synchronously transform one complete configured project graph into one optimized
native executable graph generation.

It owns the whole-project LLVM/ORC compilation domain. It does **not** own:

- canonical desired project state;
- node-definition or node-instance caches;
- project connection declarations;
- live `NodeStorage`;
- active audio-pass state;
- safe-point activation/state migration policy.

Those responsibilities remain with `ProjectGraph`, `NodeDefinitions`,
`NodeInstances`, `GraphConnections`, and the `GraphExecutor` app module. Within
`GraphExecutor`, the internal `RealtimeExecutor` and `BackgroundExecutor` actors own
their respective runtime domains.

The application boundary should remain LLVM-free. Runtime request/result/event
types and `CompiledGraph` metadata belong in runtime-facing headers; the concrete
`GraphJit` application-module implementation may include LLVM/ORC privately in
its own target/header. A PImpl is not required merely to keep LLVM out of
`ProjectGraph` or event users when the app-module boundary already provides that
isolation.

### Planned observation-only replanning

[Vue Output Observation And Query Direction](./vue_output_observation_direction.md)
defines read-only observation requirements originating in the planned
`Observations` module. GraphJit must place requested live probes only while
the resolved output or Tick state field is valid and avoid per-node observation
work when no client needs it. Observation-only changes may compile incrementally;
re-use unaffected node storage, scratch layout, scheduling, and native-region
specializations. If observing an optimized-away output requires production or
materialization, update only the required graph elements rather than promise
a layout-neutral probe. The source remains semantically identical.

Current `plan_region_specialization()` rejects an existing Tick step when
`step.captures` is set (`"a step captures its outputs"`). Those Tick capture
records are **not automatically the representation of future UI probes**.
Do not globally disable native specialization merely because a Vue observation
is active: capture at a valid region boundary when possible, instrument the
specialized region when necessary and supported, or rebuild/fall back only for
the affected region when no compatible path exists. No blanket promise that
all probes preserve specialization is made. The first slice must measure
probe-only edits and native-region effects before selecting the overlay or
`RealtimeRootPlan` implementation.

GraphJit does not acquire observation client interests and cannot accept an
independently competing generation chain. `ProjectGraph` and `GraphExecutor`
retain their existing coordinated compilation and cutover contract. Persisted
and Tock/ephemeral window queries normally use existing background data paths
and do not require a realtime-root probe.

### Current implementation checkpoint

The application/compiler shell around whole-graph lowering has landed. `GraphJit`
owns a persistent project `LLJIT` with independently releasable resources.

Node code is compiled once per package build:
- `iv_package_finalize` writes the finalized package LLVM, then reduces the same
  module to node code: every node record's callbacks and a copy of every retained
  global.
- It optimizes that at O3 for the host CPU and writes `<package>.ivpkg.bc.node-code.o`.
  The object's only exports are `iv_package_node_code_records` and
  `iv_package_node_code_retained_globals` (`NodeCodeRecordData`,
  `NodeCodeRetainedGlobalData` in `module/abi.h`).
- `ModuleLoader` links the object into its own `JITDylib` beside the package's,
  with the same lifetime.
- `PackageRevision::node_code_records` and `node_code_retained_globals` carry the
  tables.

A project compilation then does the following:
- captures one exact `ConfiguredGraph`/`NodeDefinitionsSnapshot` generation;
- resolves registered concrete nodes to the accepted package revisions that created
  them;
- finds each node's node-code record by `NodeCodeKey`, and resolves symbolic
  configuration-pointer relocations to the node-code copies of retained globals;
- names each imported address (`__iv_node_code_<address>` for callbacks,
  `__iv_node_data_<address>` for globals) and declares those symbols in the project
  module, which contains no package code;
- verifies the generated project LLVM, optimizes it at O3 (without loop unrolling),
  and materializes it synchronously into a generation `JITDylib`. That `JITDylib`
  defines the imported symbols as absolute addresses, and `ProjectCodeLifetime` pins
  the revisions that own them;
- returns an immutable `CompiledGraph`.

This is implementation status as of 2026-11-07; the repository owner's build
and all 790 tests pass.

The lowering boundary is executable for the semantic identity case: an empty
project lowers to an empty canonical `NodeLayout` plus a materialized no-op root
`tick_block` operation and returns a real `CompiledGraph`. This
proves the complete lowering -> verification -> O3 -> ORC -> native-operation
path without introducing special runtime storage or lifecycle machinery.

The first deliberately narrow non-empty slice has also landed. A flat project
may contain several registered zero-port primitives, with no connections,
nested declarations, or auxiliary declaration-owned regions. Configured
`symbolic_nodes` records are treated as source/introspection metadata over the
already-lowered concrete bundles and ports; GraphJit does not instantiate
them as executable runtime nodes.
Configuration pointer fields are reconstructed from symbolic retained-global
relocations: native pointer bytes are discarded during host planning, selected
immutable retained globals are deduplicated as package import roots, and final
node configuration globals contain LLVM-relocatable pointers plus byte addends
(or explicit null pointers). Each primitive invokes its exact accepted
native `declare_node` callback into the one canonical `NodeLayoutBuilder`.
The current lowering implementation still places both `State` and `TockState` in
the canonical `NodeStorage`. That is now a migration point rather than the target
contract: `NodeStorage` should contain the packed audio-thread realization, while
`TockState` moves to separately owned background-thread storage. Generated Tick
operations should address `State` and other realtime persistent regions by final
layout offset; generated background roots receive the separately managed
`TockState` for the implicated node.

Implementation update (2026-10-21): the paragraph above records the former
Front 7 starting point and is superseded in current source. Lowering now emits a
separate `TockStateLayout`; `BackgroundExecutor` owns one compact
`TockStateStorage` allocation per generation, initializes and tears it down on
the background worker, and supplies each authored background callback with its
node's sidecar view through the generated background call frame. Canonical
`NodeStorage` now contains only realtime state and compiler-owned realtime
regions. Each generation starts with fresh `TockState`; no Tock migration
callback or migration path exists.
Root execution now uses the connection-aware deterministic SCC/region schedule;
acyclic regions execute in dependency order and cyclic regions use slice-major
execution bounded by their derived feedback quantum. Callback imports are grouped
per package before a compile-local package module is consumed once, and repeated uses of one package
callback share one imported root while still receiving distinct node
configuration/storage contexts. The reflected compiler callback ABI uses
explicit pointer/count span records rather than assuming an
implementation-specific `std::span` object representation. The checked-in package
compiler retains exactly one primary callback family per primitive. A Tick primitive
has Tick/skip anchors; a Tock primitive has Tock/propagation anchors and no realtime
schedule position. The
planned batch API adds a normalized batch anchor beside every applicable scalar anchor;
GraphJit then chooses scalar or batch calls from dependency/cost facts without testing
whether the node author wrote `tick()`, `tick_block()`, or `tick_block_batch()`.

This ownership is asymmetric under replay. GraphJit may reuse an eligible imported
Tick wrapper in an off-thread generated replay program, but it does not describe that
program as an implicit Tock callback. An authored Tock callback never backs an
implicit Tick callback. A module node groups separate Tick and Tock primitives when
the developer wants one higher-level authored unit.

Implementation update (2026-10-21): the earlier flat-layout restriction is also
superseded. Lowering records an explicit mapping from each top-level graph primitive
to the layout node returned by its declaration. Nested declarations retain their own
`NodeLayout` and `TockStateLayout` records. They do not become executable graph
primitives. Authored arrays and nested-state spans use the existing `NodeStorage`
machinery. This machinery owns initialization order, pointer patching, lifecycle, and
migration. The explicit map supplies generated Tick offsets and Tock sidecar slots.

The generated Tick root exports only `tick_block`: it is the scheduler and may use
primitive `skip_block()`/`skip_block_batch()` callbacks internally when activity/skip
semantics make that legal. A separate Tick-root `skip_block` ABI would invert that
ownership and is intentionally absent. Graphs with background-evaluation work
additionally export off-thread forward, reverse, and evaluation batch roots. Those
roots use the retained `BackgroundEvaluationPlan` orders, imported reflected Tock
callbacks, and the existing imported `tick_block()` wrapper for replay; executor-owned
batch frames still supply coverage accumulators and persisted-data bindings. Multi-node primitive
callback batching is a separate planned layer inside those generated roots, as defined
in [Batched Node Callback Direction](./batched_node_callbacks_direction.md).
Unsupported shapes still fail explicitly at the lowering boundary; they are
never compiled as no-ops.

General graph lowering remains the deliberately isolated compiler work. The
current lowerer is intentionally split at a stable internal phase boundary:
`lowering_plan.cpp` performs host-side graph inventory/validation, canonical
declaration/layout planning, package callback-import planning, immutable node
configuration planning, and root execution planning; `lowering.cpp` only
realizes that completed plan into LLVM and consumes the selected compile-local
package modules. Planning must succeed before the output module is mutated or a
package module is consumed. This is the first anti-monolith landing site for the
remaining compiler work.

Primitive maximum-block splitting has now landed on the existing execution
plan. Each primitive execution step carries its accepted maximum block size, and
LLVM realization owns the single slicing loop used by both tick and skip: a root
block is partitioned into consecutive primitive-sized slices with the sample
index advanced by each slice. This keeps subdivision out of callback/configuration
planning and gives port-context materialization one canonical per-slice invocation
boundary.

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

The sample-edge realization uses an important whole-project-JIT-specific ABI:
canonical `NodeStorage` contains only compiler-selected cross-call sample state,
never `SharedPortData`, `InputPort`, or `OutputPort` objects. GraphJit creates
per-node sample binding records containing capacities/layout facts and concrete
per-channel pointer/stride slices resolved by the generated root. Contiguous
representations currently populate those slices from one storage base, but the
ABI does not require channels of one logical port to share a representation. The
wrapper reconstructs
short-lived node-API `InputPort`/`OutputPort` values for that primitive invocation,
anchored to the absolute sample index. Those
facades have no cross-call identity; after whole-project inlining/O3 they are
expected to scalarize into address/index arithmetic. The direct and transient
materialization choices therefore allocate only bounded sample backing. There is
no audio-thread heap allocation, lazy initialization, placement construction,
persistent façade cursor, or `SharedPortData` tax.

The `choose_sample_connection_storage_plan()` and
`choose_event_connection_storage_plan()` functions are the storage
policy boundary; GraphJit derives their requirement inputs and realizes their
returned choices rather than creating a competing policy layer. The old `Graph`
implementation is reference material only and must not constrain this runtime
representation. In particular, legacy fanout/cursor/storage objects should not be
carried forward merely to keep the old executor compiling.

The sample realization now has its own stable storage-plan layer in
`graph_jit/sample_storage_plan.{h,cpp}`. Primitive bindings refer to immutable
**sample representation handles**, not raw buffer identities or producer-group
storage objects. Every Tick producer group owns a canonical representation;
each realized
Tick-to-Sequential connection resolves to a representation handle. Identity Tick-to-Sequential
fanout branches resolve to that canonical representation. Point 8 adds explicit
derived transient representations for whole-port channel/layout conversions;
identical converted fanout branches share one derived representation and one
post-producer materialization operation without changing the primitive ABI.
Direct and transient-materialization representations are assigned exact byte ranges
inside one compile-time transient arena from their inclusive schedule live
intervals. The offline allocator tracks only currently-live ranges and places each
new representation in the lowest aligned free gap, so dead ranges can be split,
combined, and partially reused rather than leaving a historical whole-entry size
reserved. Equal-start allocations are considered size/alignment-first to reduce
fragmentation. Overlapping lifetimes never alias. The arena high-water mark and
all representation offsets are finalized before LLVM emission. The generated
root allocates that fixed arena in its stack frame and resolves each primitive
binding to a concrete representation pointer; audio-thread execution contains no
allocator bookkeeping or storage-class branch. The current packer is a
deterministic lowest-gap heuristic rather than a globally optimal interval-packing
solver; correctness and sub-range reuse are contractual, while globally minimal
arena size remains an optimization opportunity if measurements justify it.
Only compact carry and explicitly selected full persistent buffers belong in
`NodeStorage`. Event stack buffers are packed separately. Their intervals are
derived from the callbacks and merge/materialization/feedback operations that
actually access them rather than from the complete producer-group interval, so
raw callback and converted buffers can reuse stack bytes as soon as their last
reader has run. Producer overflow counters remain independent persistent
telemetry.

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

### Planned value-type, port-size, pace, history, latency, and Coverage-ordering constraint analysis

The next port-generalization step should add graph-wide constraints over the static
port schemas before storage planning. `inputs()` and `outputs()` remain
`static constexpr`, so GraphJit/source introspection knows the exact port names,
each port's closed finite set of supported registered value types,
access/production contracts, and specialized context shapes.
A configured node instance may contribute constructor-dependent relationships through
one concrete callback:

```cpp
void constrain_ports(ConstrainPortsContext<MyNode>& ctx) const;
```

The initial continuous value registry contains scalar `Sample`, scalar `FractionalGlobalIndex`
and one-dimensional `FFTBlock`. `FractionalGlobalIndex` is the fractional global-sample
coordinate type; it retains the full integer global-index width plus 64 fractional
bits. Each registered type defines the rank and storage meaning of its `size()`;
`Sample` and `FractionalGlobalIndex` have no dynamic dimension while `FFTBlock::size()` is the
number of frequency values in one transported FFT block.

A port may statically declare either one registered value type or a finite set such as
`{Sample, FractionalGlobalIndex}`. The selected member is a graph-realization fact, not a runtime
per-value tag. Direct connections contribute equality between the source and target
value-type variables, so connectivity intersects/propagates their finite domains.
`constrain_ports()` may relate value types across a node in the same way:

```cpp
ctx.equal(
    ctx.input<"in">().value_type(),
    ctx.output<"out">().value_type());
```

An instance may also anchor one alternative from constructor/module configuration.
GraphJit applies those constraints before it selects the wires that can match
directly and solves those matches together. Conflicting direct matches and
unresolved required port types reject the graph revision. Only after type
resolution can a mismatched wire use a destination-permitted conversion from
the closed type extensions. See [Implicit conversions on wires](./random_access_port_data_direction.md#implicit-conversions-on-wires).

GraphJit must resolve both selected value type and every required type-dependent size
before transient-arena packing, alias selection, persistent-realtime placement, or
LLVM lowering.

`ConstrainPortsContext` exposes only constraint expressions, not solved realization
values. For ordinary two-sided constraints, assignment is shorthand for equality:

```cpp
ctx.output<"spectrum">().size() = configured_fft_size;
ctx.output<"out">().size() = ctx.input<"in">().size();
```

The left-hand side is a constraint proxy; this syntax adds an equality relation rather
than mutating a resolved value. The explicit `ctx.equal(...)` primitive remains
variadic for larger equivalence classes:

```cpp
ctx.equal(
    ctx.input<"a">().size(),
    ctx.input<"b">().size(),
    ctx.output<"x">().size(),
    ctx.output<"y">().size(),
    configured_fft_size);
```

Different constants in one local equality are an immediate configuration error. The
same applies when repeated assignment/equality constraints bind one local variable to
different constants.
Conflicts or unresolved variables that appear only after connection/value-type
constraints are joined reject the graph revision during compilation. Ordinary
spectral processors can therefore equate input/output FFT sizes and inherit one
upstream/downstream anchor instead of storing the FFT size in every node constructor.
`declare()` runs after resolution and may read concrete `ctx.input<...>().size()` /
`ctx.output<...>().size()` values when sizing `State` storage.

For callback code, single-type ports retain their ordinary concrete typed buffer API.
Only ports whose static schema lists more than one value type expose explicit
`is<T>()` / `as<T>()` accessors, and only for alternatives declared by that port. The
resolved value type is emitted as a static constant in the generated realization.
Authored branches that cover the finite alternatives can therefore be folded and the
unused paths removed by ordinary LLVM constant propagation/dead-code elimination.
Storage planning never allocates a runtime variant buffer: after the solve it sees the
selected concrete type's element size, alignment, rank and storage semantics.

The same constraint phase owns **port pace, Sequential-input history, Tick-output
latency, and Coverage ordering/sortedness**. None of these belongs in
`static constexpr inputs()/outputs()` once it can depend on constructor configuration
or another resolved port property. A Coverage output may, for example, preserve the
realized ordering of an input:

```cpp
ctx.output<"out">().ordering() = ctx.input<"in">().ordering();
```

The input ordering can itself depend on connected producers, so a downstream sorted
Coverage requirement may propagate transitively through several order-preserving
nodes. An intrinsically sorted producer or a sorted-input requirement anchors the
corresponding constraint. The solver/planner then determines where natural guarantees
and k-way descriptor merge suffice and where an explicit ordering realization is
required. The exact ordering lattice/proxy spelling may be refined with the solver,
but ordering participates in the same graph-wide realization pass as the other port
properties.

Pace is an exact power-of-two quantity of transported values per local logical node
step; it is not sample-rate conversion and must not imply interpolation/filtering.
Inputs and outputs may have different paces, which represents dyadic FFT hop ratios and
over/under-sampled graph regions without helper nodes. Authored factors are positive
integer powers of two; GraphJit stores and solves their signed base-2 exponents. Equality
is again variadic, for example:

```cpp
ctx.equal(
    ctx.input<"a">().pace(),
    ctx.input<"b">().pace(),
    ctx.output<"out">().pace());
```

A rate-changing node may bind different ports to different exact quantities, for
example:

```cpp
ctx.input<"in">().pace() = 1;
ctx.output<"out">().pace() = 2;
```

`pace()` names that local port-to-node ratio. A node whose port is an external
reference for the project timeline may instead anchor the port's absolute transported-
value pace:

```cpp
ctx.output<"audio">().pace().absolute() = 1;
```

Both forms accept only power-of-two factors. The chained `absolute()` operation does
not change the meaning of `pace()` elsewhere: assigning `pace()` directly remains a
local ratio, while assigning `pace().absolute()` fixes the resolved graph-wide pace of
that particular port. Device input/output nodes and other true timeline references are
the normal authors of absolute anchors; ordinary processing nodes should express only
their local ratios.

or an STFT may bind its scalar input pace to a configured hop size and its FFT output
pace to one when that hop is a power of two. Non-dyadic ratios are explicit resampling
or coordinate-driven Random Access sampling rather than port pace. Pace arithmetic is
signed integer exponent addition/subtraction, so callback subdivision cannot
accumulate index drift.
The authored pace is local to its owning node's logical step; it is not an absolute
graph-wide rate. GraphJit therefore solves a weighted exponent relation:

```text
absolute transported-value rate of port
    = effective execution rate of owning node * authored local port pace
```

A connection equates the two ports' **absolute** transported-value pace exponents. It
does not equate their local pace constants directly. For example, an oversampler with
input pace one and output pace two may connect to an ordinary downstream filter whose
input and output paces are both one. The connection makes the filter's execution-domain
exponent one greater than the oversampler's input-domain exponent; it does not produce
the false contradiction `2 == 1`. Exponent differences around a cycle must sum to zero.
Otherwise graph compilation rejects the revision.

A continuous Region or Coverage input can declare
`ctx.input<"source">().pace() = iv::independent_pace` in `constrain_ports`.
Its absolute pace follows the connected producers.
Every producer that feeds that input must resolve to the same absolute pace.
GraphJit follows this rule through the public ports and boundary ports of
subgraphs. An explicit local pace constraint on the path still applies.
A disconnected independent input uses project pace unless an absolute pace
constraint sets its rate.

After all local ratios and connections have been applied, each connected rate
component has at most one remaining degree of freedom: uniform scaling of every
absolute pace in that component. An explicit `pace().absolute()` constraint fixes that
scale. A component without an absolute anchor receives the canonical project-rate
scale of one. Several disconnected unanchored components each receive that same
canonical scale independently. The solver must not default an unresolved ratio inside
a component; such a ratio is a missing local node constraint, not component-wide scale
freedom. Conflicting absolute anchors reject the graph revision.

Canonical unanchored scaling is independent of bundle and connection insertion order.
After solving the relative execution exponents of one component, GraphJit translates
them together so the component's slowest logical node has execution exponent zero
(project pace one). This translation preserves every port ratio and connection
equality. An explicit absolute anchor replaces this default normalization.

A resolved absolute exponent must remain in the range supported by the dyadic global-
time coordinate; the initial Q64.64 coordinate supports exponents from -64 through
+64. Graphs outside that range are rejected during realization rather than allowed to
overflow or alias their global positions.

Generated Tick execution covers one half-open dyadic global-time interval. Every node
in that execution observes the same temporal interval, while each port facade contains
the zero or more values from its own resolved dyadic lattice that fall in the interval.
For example, a 256-project-sample interval contains 256 project-rate samples, 512
samples from a 2x port, and either zero or one values from a port whose cadence is one
value per 512 project samples. Native `tick_block()` therefore need not leave a generic
partial actor firing or unconsumed connection value across root callbacks. Algorithms
that require preceding values declare history and receive it through
`block_extended()`; output revision remains described by latency.

The execution coordinate is `FractionalGlobalIndex`: the wrapping 64-bit project
`GlobalIndex` plus 64 binary fractional bits. The same type may be transported as graph
data naming another coordinate. Execution address and transported value are contextual
roles, not incompatible coordinate types. A pace exponent `+k` uses `k` fractional
bits and has 2^(64+k) positions over one complete project-timeline cycle; a negative
exponent selects aligned subsets of integer project positions.

For a configured overlap FFT with transform length `N` and hop `H`, one ordinary
complete-window contract is:

```cpp
auto in = ctx.input<"audio">();
auto out = ctx.output<"spectrum">();

out.size() = N;
in.pace() = H;
out.pace() = 1;
in.history() = N - H;
out.latency() = 1; // for N=1024, H=512 and no zero-padded startup frame
```

The exact latency is part of the node's authored timing semantics, not an automatic FFT
formula. A node that intentionally treats pre-start history as freshly initialized
neutral/zero samples may emit an initial zero-padded frame and use zero output latency.
A node that promises only windows containing real input values must delay finalization
until enough input has arrived. In the `N=1024`, `H=512` case, the first invocation
consumes samples `[0,512)` but cannot finalize the first full-real-data FFT; the next
invocation sees `[0,512)` as history plus `[512,1024)` as the current block and may
revise/finalize the previous FFT output slot.

Because history and latency are solved realization properties, replacing a configured
node from an `on_message` handler may change them naturally. Replacing `FFT{1024,512}`
with another configured FFT causes size/pace/history/latency constraints to be solved
again, storage to be replanned, and the overlapping still-visible node-owned port state
to migrate under the ordinary graph-revision rules. No special history/latency mutation
path is required.

Port pace, the project sample rate, and the sample support represented by one value
have separate meanings. Only pace is a graph-constrained property in the initial
design. It determines transported-value cadence and the lattice positions that fall in
one execution interval. `ctx.sample_rate` remains the unchanged project/execution
sample rate for every node; a faster or slower port pace does not rewrite it and does
not imply resampling. The continuous-value extension owns only the sample-support
relationship intrinsic to its representation. For example, an overlap FFT with
transform length 1024 and hop 512 at a 48 kHz project rate transports 93.75 FFT values
per second, and each value represents 1024 time-domain samples.

Fractional sample-rate conversion and distinct physical sample-rate domains are
deferred. A future feature that needs them must add explicit resampling semantics and a
separate accepted representation; it must not reinterpret pace. The superseded
per-port sample-rate-basis proposal is preserved in
[Per-Port Audio Sample-Rate Basis Proposal](./historical/per_port_audio_sample_rate_basis_proposal.md).

The preliminary canonical `FFTBlock` layout is the complete nonredundant spectrum of a
real-valued time-domain block: `N / 2 + 1` homogeneous complex `FFTBin` values including
explicit DC and Nyquist bins. `FFTBlock::size()` is that complex-bin count, so the
represented even time-domain transform length is `2 * (size() - 1)`. A 1024-sample
transform therefore stores 513 complex bins, or 1026 scalar `Sample::storage` values.
The mathematically-zero imaginary components of DC and Nyquist remain present; there is
no special packed endpoint representation in the semantic port value. An explicit FFT
node's IV package may consume or produce its library's native packed form and convert it
at the node boundary. The continuous-value extension owns no FFT implementation.
Benchmarking may later select faster adapter paths without changing this canonical
graph representation. No transform is inserted implicitly because a connection
crosses between `Sample` and `FFTBlock`.

Pacing and resampling remain separate operations. Dyadic pacing establishes the exact
global-time lattice and transported-value count of each port. A resampler is explicit
DSP that computes new values; non-power-of-two ratios use explicit coordinate-driven
sampling rather than expanding the pace algebra. Future non-audio work may build on the same exact index-domain machinery, but
image/video value types and video-specific scheduling are out of scope for the
initial audio implementation.

A configured realization that defines pointwise `tick()` is legal only when the
relevant sequential Tick ports resolve to one compatible pace. This is a graph-
compilation check, not necessarily a source-introspection error: if a newly requested
revision resolves a `tick()` node to incompatible paces, compilation fails, the UI
receives the diagnostic, and the previous active revision remains untouched. A node
whose valid configurations can require heterogeneous paces should author adaptive
`tick_block()` instead.

For native `tick_block()`, block extent becomes a **per-port** resolved quantity.
The specialized context should expose, for example:

```cpp
auto in_frames  = ctx.input<"in">().block_size();
auto out_frames = ctx.output<"out">().block_size();
```

`block_size()` counts transported values participating in this invocation. It is not
the same as type-dependent `size()`: an FFT output may have `size() == 513` and
`block_size() == 4`, meaning four FFT values, each containing the nonredundant spectrum
of a 1024-sample real transform. GraphJit derives every port's `block_size()` by
projecting the selected dyadic interval onto its resolved lattice. An oversampler may
consume `N` input values and produce `2N`; an STFT may consume `512K` scalar samples and
produce `K` FFT blocks. A sufficiently slow port may receive zero values in one
invocation.

A Sequential input with history also needs an explicit history-inclusive contiguous view
for algorithms such as FFTs. A provisional API name is `block_extended()`:

```cpp
auto current = ctx.input<"audio">().block();
auto analysis = ctx.input<"audio">().block_extended();
```

`block()` covers the newly consumed `block_size()` values. `block_extended()` covers
the preceding resolved `history()` in Tick invocation order plus the current block. A
resume/seek seam may make those retained values globally non-adjacent while they remain
Sequentially adjacent. It remains a
Sequential-input API, not a Region/Coverage view. GraphJit should satisfy the contiguous
view by directly aliasing suitable producer/ring storage when possible and by
materializing a transient contiguous buffer only when the selected backing wraps or is
otherwise non-contiguous. Requesting history therefore does not imply a node-owned
`State` copy.
With zero declared history, the same operation is available and equals `block()`.

Pointwise `tick()` has the same `block_extended()` operation, defined as declared
history followed by its one current value. It does not expose operations whose meaning
requires a block: `block()`, `block_size()`, indexed current-block access, block event
subranges, event insertion at a block offset, or bulk block output. A batch lane has
block semantics and therefore uses the block facade. Operations meaningful in both
point and block callbacks keep one name, signature, and definition.

Tick and Tock expose the same `FractionalGlobalIndex` coordinate concept. The Tick graph
continues running while playback is paused and normally advances that coordinate; on
resume or a running seek the next Tick callback may observe an abrupt global jump;
a paused seek changes only the applied playhead. Sequential
sample storage does not use the global bits as its ring cursor. Generated execution
uses hidden linear cursors per resolved pace so node history, output revision, and
feedback remain continuous across the jump. These cursors are storage-order facts, not
another node-facing timeline.

Playback pause does not freeze Tick or require audio-thread Tock evaluation.
Background-fed Sequential Sample inputs select the **applied held playhead position**
and preserve real source Coverage and value availability. Background-fed Sequential
Events deliver occurrences once on an applied paused seek; unchanged held positions do
not retrigger them. The binding maps selected Event timestamps into the current
foreground callback coordinate so existing event consumers can process them. Random
Access Region/Coverage views remain normally pinned and available, not empty.
Known-absent positions use their declared per-input fallback; known-covered but
unprepared positions do not. On resume, the next applicable root uses the prepared
selected snapshot and repositions the **single** Tick global coordinate to the held
playhead, without clearing its physically contiguous Sequential history. Seeking while
paused does **not** reposition `ctx.index`; seeking while running relocates both.
See [Project Playback](./project_playback_and_presentation_grids_direction.md).

For delayed block-valued outputs, the generalized Tick-output facade should preserve the
existing `OutputPort::update()` semantic: a value within the resolved latency horizon may
be revised by a later invocation. The exact FFT-block API can be type-specialized, but a
complete-window FFT with one-block latency must be able to replace/finalize the
provisional output block authored by the preceding call.

The checked-in lowering projects one root interval independently for every continuous
port and supplies each binding's resulting `block_size()`, global lattice beginning,
and hidden physical Sequential beginning. The earlier common-block implementation
checkpoint is retained in
[Port-realization status before type-owned Tick execution](./historical/port_realization_status_before_type_owned_tick_execution.md).

### Tick/Sequential port realization rules

The remaining port work should preserve these invariants:

- **Storage contains data, not API facades.** Invocation-local sample/event
  data use the fixed generated-root stack frame. History/latency carry, full
  persistent buffers, and genuinely cross-call implementation state use
  `NodeStorage`. `InputPort`/`OutputPort` are invocation-local authored-node API
  adapters over the selected concrete pointer.
- **Bindings are immutable compiler facts.** Port implementation kind, offsets,
  capacities, layouts, history/latency parameters, and branch relationships are
  immutable records of the realtime root's `RealtimeRootPlan`, built once per
  graph revision. The root resolves each binding to its already-selected stack or
  `NodeStorage` pointer before invoking the node; fetching a port must not branch
  between storage classes. Only concrete base pointers and the current sample
  index/block size are dynamic values. (Changed 2026-11-10 by the human
  co-author's decision to replace the per-edit generated root with precompiled
  root execution; the LLVM-visible wording is preserved in
  [historical/generated_realtime_root_2026-11-10.md](historical/generated_realtime_root_2026-11-10.md).)
- **No audio-thread setup.** Root execution performs no heap allocation, lazy
  initialization, ownership changes, or first-call construction. Compiler-owned
  persistent sample/event state declares `NodeLayout` raw-region initializers and
  is initialized (or exact-shape migrated) by `NodeStorage` before activation.
  Per-root sequence resets and SCC cursors are execution semantics, not deferred
  graph construction. Any bounded invocation-
  local facade values are ordinary inline/stack/SSA values generated by the
  imported wrapper and are not lifecycle-managed runtime objects.
- **Producer groups own storage representations.** Fanout consumers reference one
  producer-group representation or explicit derived branches; there is no default
  one-buffer/one-object-per-edge model.
- **Conversions and fanout materialization are explicit storage choices.** A
  producer writes its canonical source-layout representation once. Identity and
  aliasable converted/remapped branches bind its channels directly; arithmetic
  conversions use planned derived-result operations. Conversion is not hidden as
  mutable state inside `OutputPort`.
- **Transient and persistent state stay distinct in storage and semantically.**
  Current-block scratch is stack-frame storage and never migration state.
  `NodeStorage` holds either the exact carry crossing calls or an explicitly
  selected full persistent port buffer.
- **Direct is allowed to have backing.** With the authored node API, producer output
  still needs an addressable current-block representation. `direct` means no extra
  connection copy/materialization between producer and consumer. A later fusion/SSA
  optimization may eliminate even that backing where profitable.

The shell continues to use the root-operation and canonical realtime
`NodeLayout`/`NodeStorage` contract specified in this document: `CompiledGraph`
carries the finalized `NodeLayout` plus the root `tick_block` operation, which
pairs the application's realtime root code with the generation's immutable
`RealtimeRootPlan` (2026-11-10; see the historical note above). Realtime
state lifecycle stays in `NodeStorage`; background-only lifecycle such as
`TockState` is owned separately by `BackgroundExecutor`. Primitive `skip_block` callbacks
are internal scheduling tools, not root operations. Whole-project lowering must not
reintroduce a second **realtime** node-storage layout or a synthetic project-wide
coverage/Tock ABI merely to expose internal Tock outputs.

### Current connection capability audit

The current internal Tick/Sequential connection surface is intentionally asymmetric:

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

#### Tick/Sequential sample capability matrix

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

#### Tick-event SCC capability matrix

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

#### Remaining event-connection work

The remaining work should be treated as compatibility between semantic windows,
execution regions, and the existing storage representations—not as a request
for one universal event buffer.

Remaining semantic capability work:

1. Lower the already-planned mixed Tick/background and background-only event
   deliveries through the background executor and materialized-playback path.

Efficiency and observability work that does not change event semantics:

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

#### Event-connection implementation map

Use these phase boundaries when extending the matrix:

- [`graph/realtime_port_planning.h`](../src/intravenous/graph/realtime_port_planning.h)
  contains the shared storage-kind vocabulary, data-specific requirement
  records, and pure policy choosers. It must not acquire topology-specific
  lowering logic.
- [`graph_jit/connection_plan.h`](../src/intravenous/graph_jit/connection_plan.h)
  and [connection analysis in `graph_jit.cpp`](../src/intravenous/graph_jit/graph_jit.cpp#L6340)
  derive logical event connections, producer groups, SCC schedule facts,
  retention requirements, and implementation choices before storage lowering.
- [`graph_jit/lowering_plan.h`](../src/intravenous/graph_jit/lowering_plan.h)
  and [lowering planning in `graph_jit.cpp`](../src/intravenous/graph_jit/graph_jit.cpp#L26254)
  realize event representations and operations, apply explicit capability
  gates, and place work at primitive or region entry/exit scope.
- [`graph/builder/event_conversion_runtime.h`](../src/intravenous/graph/builder/event_conversion_runtime.h)
  and [`event_conversion_runtime.cpp`](../src/intravenous/graph/builder/event_conversion_runtime.cpp)
  own bounded conversion, visible-window materialization, and stable merge
  leaves used by generated code.
- [`graph/builder/event_retention_runtime.h`](../src/intravenous/graph/builder/event_retention_runtime.h)
  and [`event_retention_runtime.cpp`](../src/intravenous/graph/builder/event_retention_runtime.cpp)
  own compact-carry restore/commit, persistent-ring pruning, and feedback suffix
  append behavior.
- [`node/build_request.h`](../src/intravenous/node/build_request.h) and
  [`ports.h`](../src/intravenous/ports.h) reconstruct invocation-local event
  facades over the compiler-selected raw representation. They are the authored
  node API contract, not the storage-policy layer.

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

The sequential callback contract is part of lowering correctness, not merely a
node-helper detail. A reflected sample facade is reconstructed at the primitive
invocation's absolute `sample_index`. For a native `tick_block()` callback, input
cursors remain anchored there for the duration of the callback and block accessors
address later frames explicitly. Sequential `OutputPort::push*()` calls advance
the output's authored cursor, while static/direct block writes are committed once
when the callback returns. A node that implements only `tick()` is executed by
`do_tick_block()` as one-sample context per frame, advancing input/output
cursors after every call. Primitive maximum-block slicing reconstructs the same
facades at each slice index, so authored-latency revision must remain valid across
both slice and root-call boundaries. The generated implementation publishes exactly
one transported value per output per pointwise `tick()`. Native `tick_block()` receives
each continuous port's independently projected `block_size()`. Pointwise `tick()` is
valid only for a realization whose relevant ports resolve to one compatible pace.
Release execution still need not maintain a redundant dynamic production-count check
once GraphJit has proven and lowered those counts.

`skip_block()` uses the same block anchoring. A custom skip callback owns its own
output semantics; when one is absent the generic helper generates silence for
every channel of every sample output and advances inputs by the skipped block.
GraphJit's generated root does not yet schedule primitive skips, so this remains a
generic callback contract until activity/TTL lowering lands.

Implementation update (2026-10-21): the paragraph above records the former
checkpoint. The generated root now schedules primitive skips for nodes with an
enabled TTL. An instance TTL takes precedence over the node-type TTL. If neither
value exists, the root adds no activity state, scans, or branches. A future
project or user setting will add a configurable default. The exact owner of that
default remains open. Generated lowering already shares compact continuous and
event activity facts across equal unchanged representation windows.

The planned batch callback layer preserves these exact scalar semantics while exposing
normalized `do_tick_block_batch()` and `do_skip_block_batch()` operations. `tick()`
generates a sample-major/lane-minor batch loop to expose cross-instance SIMD; native
`tick_block()` and scalar skip callbacks generate an ordinary lane loop; a node that
authors only a native batch form receives scalar behavior through a one-lane batch
facade. Both compiler anchors remain available, so GraphJit may cluster compatible
ready nodes for SIMD/instruction locality or fall back to scalar execution when a
heterogeneous dependency schedule makes batching unprofitable. Authored callback-shape
checks remain entirely inside the node trait/helper API. See
[Batched Node Callback Direction](./batched_node_callbacks_direction.md).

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

### Ordered implementation sequence

The implementation order is intentional. Each structural refactor should land
before the feature family that depends on it, so whole-graph lowering does not
accumulate one-off paths that must be disentangled later.
This is a hint, not a hard constraint. Use your own good judgement if ever in doubt.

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

    Immutable before/after-node materialization placement, compact runtime binding
    slots and replay schedule constraints/slots now live in the compiled background
    plan and are validated without LLVM. The executor-level canonical sample/event
    data store now owns one immutable published root, private structurally shared
    candidates, semantic/data versions, stale-base rejection, pre-registered
    non-owning reader pins and deferred non-audio reclamation. Address-stable runtime
    sample/event views and sparse transaction-owned backing now interpret each
    `PortStoragePlan` index, bind non-owning published-data readers, preserve the
    stable/generation-local identity boundary and validate required views before the
    realization is sealed. The realization now executes compiler-retained operations
    exactly once: direct delivery stays copy-free, sample operations apply planned
    latency/conversion/projection assembly, and event operations reuse the common
    conversion plus stable semantic-order k-way merge primitives. The generated
    evaluate root now invokes transaction-supplied prepare/finalize hooks immediately
    around each active authored-Tock invocation or complete replay loop. Each hook
    receives only an opaque `BackgroundStorageOperationFrame`; that frame retains the
    node's immutable before/after operation spans and executes them in compiler order.
    Forward/reverse propagation remains hook-free, and generated code receives no
    executor, store or transaction pointer. The transaction-local
    `BackgroundEvaluationCallFrame` now owns those operation frames, binds the dense
    runtime slots to sealed-storage Tock facades, and reserves the compiler-sized
    reflected sample/event arrays for replay. Logical binding coverage is supplied
    separately from storage coverage so direct read latency and output fan-out remain
    explicit. Replay regions are accepted only as an ordered, nonempty schedule whose
    entries satisfy the compiled maximum block size. The call-frame owner now derives
    isolated power-of-two raw sample/event buffers from that schedule, fills replay
    inputs after the placed prepare operations, flushes outputs before the placed
    finalize operations, and binds an empty replay state rather than live realtime
    state. The complete transaction pins one data snapshot, completes persisted-data
    demands between forward and reverse propagation, invokes the generated root with
    prepared activity and privately stages produced or erased exact ranges only when
    persisted state changes. Data-free operations do not advance the data version, but
    revalidate their pinned base before coverage promotion; stale publication is
    rejected. Selected pinned inputs are sealed only when compatible published data
    contain their complete requested ranges. Before any publication, the transaction rejects incomplete selected
    sample/channel production and any callback write that missed its selected storage
    or exceeded an event bound. Multi-output replay flushes only each output's selected
    coverage from the node-wide union schedule. Semantic coverage is promoted only
    after any required persisted-data publication succeeds. In the target split,
    `BackgroundExecutor` exposes only that end-to-end operation. The Tick root ABI receives one narrow
    callback-scoped invocation record containing only resolved sequential and Random
    Access views. `RealtimeExecutor` pre-registers its persisted-data reader slot off the realtime
    thread, pins one published root for the complete generated-root call, and keeps
    that pin in a non-copyable `TickInvocationFrame`; neither the frame owner nor the
    store crosses the generated ABI. Immutable per-node dynamic Sequential and Random
    Access sample/event slot ranges have now landed. Random Access lowering is active,
    and Sequential lowering now overlays compact dynamic slots onto each imported
    primitive's complete stack-local input-binding array so unaffected and mixed live
    inputs remain intact. Sequential sample callback binding is active: the
    realization-owned workspace preallocates one bounded playback ring per external
    sample slot, copies the callback window plus authored history from the coherent
    materialization/data root, and preserves each logical input's neutral value for
    missing frames. Sequential event callback binding is active as well: each slot
    owns a power-of-two bounded sequence sized from its selected aggregate event rate
    and the specialization's maximum block size, then copies only the callback's
    absolute-time window; missing data is the empty sequence. The realization-owned workspace
    resolves persisted identities and allocates its address-stable view arrays off the
    audio thread; published roots retain precomputed exact output coverage, so Random
    Access callback binding only retargets direct persisted-data views to the one
    pinned snapshot.
    Background transactions now freeze compiler-routed derived/fan-in/converted and
    ephemeral Random Access results, together with direct background-only Sequential
    materializations, into an immutable `TickMaterializationSnapshot`. Mixed
    `current_tick` composites remain generated-root work because they also consume live
    Tick sources. The snapshot is promoted through a separate pre-registered-reader store. Promotion is a
    no-fail owner relink after any persisted-data publication; retired owners are reclaimed
    explicitly off the audio thread. `TickInvocationFrame` pins both roots for the
    callback, and materialized bindings are accepted only when the snapshot's
    generation and recorded data version match the active realization and pinned data
    root. Retained Sequential sample and event slots are now both supplied through
    bounded callback binding without exposing either snapshot owner.
    Final commit
    advances prepared coverage, persisted-data publication and release of the selected
    producer-queue prefixes together; every failure advances none. Background ephemeral Random Access may use
    transaction-local addressable materialization; Tick-time ephemeral Random Access
    must be materialized before the callback. Playback never blocks, reclaims retired
    storage or invokes Tock.
18. **Tick/persisted recording transport and disposition semantics landed.**
    Realtime-produced persistence uses producer reserves and background pending
    queues. The old capture store, capture-output registry, sequence/frontier log and
    `TickInvocationWorkspace` compatibility adapter have been deleted. The runtime uses
    `RealtimeExecutor` for realtime
    generation/storage and producer endpoints, `BackgroundExecutor` for the
    worker/background evaluation/persisted-state owner, and non-app-module
    `AsyncCapacityManager` infrastructure for producer-specific blocks.

    Each realtime producer advertises `C/L/H`; capacity is provisioned ahead of demand
    in power-of-two blocks and allocator slab granularity remains manager-internal. The producer builds complete block chains privately,
    writing sample/event data directly into them where layout permits, then publishes
    the chain at a realtime pass boundary. The generated ABI receives only compact
    producer/binding operations; no executor, queue owner or capacity manager enters
    generated code.

    The internal `RealtimeExecutor -> BackgroundExecutor` handoff connects
    each already initialized incoming chain to that producer's SPSC queue with one
    cheap publication/pointer operation. It does not synchronously run background
    evaluation. `BackgroundExecutor` independently pins one finite `(first,last)`
    prefix from each relevant producer queue when selecting a workload. There is no
    atomic cross-queue snapshot; later arrivals are later work. If cross-queue atomic
    visibility is ever required, stop and design that feature explicitly.

    Preserve fixed recorder semantics: `untouched` publishes nothing and preserves the
    prior RAM recording; ordinary writes overwrite the addressed range; `write_void()`
    publishes an explicit erase. An explicitly authored zero-event Tick/persisted
    block remains ordinary authoritative empty event data. Resource exhaustion is a recording/persistence
    failure and never permission to drop a written block.

    A Tick/persisted output is the recording output; there is no separate recorder
    port kind, retention mode or runtime policy. An explicit recorder is an ordinary
    authored node that consumes live Sequential input and writes Tick/persisted output.
    Invocation-local `OutputDisposition` is implemented only by the statically
    specialized Tick/persisted sample/event accessors and carried by their reflected
    output bindings. Ephemeral Tick and Tock output writes perform no disposition
    update. Reflected invocation-binding construction resets the state to `untouched`,
    while repeated accessor construction within that invocation preserves it. An
    ordinary write (including an explicit empty event-block write) marks it `written`,
    and `write_void()` marks it `voided`; the generated post-step operation can
    therefore observe authored state without a recorder-specific node API.
    The low-level generic sample/event port objects carry no disposition pointer or
    state. Tick disposition covers the entire addressed callback block (one sample for
    scalar `tick()`); output history/latency does not widen the recorded range. Tock
    continues to author exact arbitrary coverage.

    Background commit applies exactly the selected queue prefixes, publishes a
    coherent immutable persisted-state/data version when appropriate, and then releases
    completed prefixes through non-realtime reclamation. The published version reaches
    `RealtimeExecutor` as an immutable pointer and becomes active only at a legal
    realtime pass boundary.

    Remaining recording work stays on the existing Tick/persisted transport. It must
    not reintroduce a recording-specific store or an alternate
    `TickInvocationWorkspace` construction path.
19. **Generation reconciliation.** Rebind compatible stable persisted stores across
    generations. Persisted generated/finalized data remains retained throughout its
    covered lifetime; coverage removal is the only semantic deletion condition.
    Superseded storage versions are reclaimed after their readers release them.
20. **In progress: implement concrete-node port-state continuity and transition realizations.**
    Connection analysis now retains the optional stable graph/symbolic-node/direct-
    member identity of every authored concrete node, not only nodes selected for
    background evaluation. Background planning reuses that authoritative identity;
    anonymous concrete nodes receive no bundle-index-derived substitute. Derive the
    stable direction/port/channel-or-event state identities and cold realization
    views from this graph-wide identity next.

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

The detailed, normative dependency order is
[coverage_and_background_evaluation.md §32](./coverage_and_background_evaluation.md#32-implementation-landing-order).
The two compiler JIT **stages** below must not be confused with the deprecated
legacy graph **executor**, which is to be removed completely.

## Two sequential JIT stages, two ownership domains

The application intentionally has two JIT stages with different purposes.

The existing package/configuration JIT is analogous to a compile-time
metaprogram JIT:

```text
package C++ / retained package LLVM
        |
        v
package/configuration JIT
        |
        | execute registered construction/configuration callbacks
        v
ConfiguredGraph structures and configured values
```

The project graph JIT consumes the resulting graph description and the retained
primitive implementation LLVM:

```text
ConfiguredGraph
+ exact provider/code provenance
        |
        v
whole-project lowering and explicit graph analyses
        |
        v
specialized root-node LLVM + background-evaluation component executors
        |
        v
GraphJit ORC
        |
        v
native CompiledGraph
```

The first JIT executes configuration code. The second JIT compiles the DSP
program described by that configuration.

The first JIT's configuration code is **not** what project code calls. Node code
consists of each node type's normalized Tick, skip, and batch operations, its
background callbacks, and their callback closures. It depends only on the package
build, never on a graph edit. The package build therefore compiles it once, with the
host target, and the accepted `PackageRevision` carries it. `PackageJit` returns
self-contained immutable revisions
([Package Pipeline Architecture](./package_pipeline_architecture.md)), so node code
reaches `GraphJit` inside the one request from `ProjectGraph`. Delivering it to
`GraphJit` along any other edge would make one package refresh enter `GraphJit`
twice ([Event Propagation Tree Constraint](./event_propagation_tree_constraint.md)).
The superseded design, in which `GraphJit` compiled it on a separate delivery event,
is preserved in
[GraphJit Package Code Delivery](./historical/graph_jit_package_code_delivery_2026-11-07.md).

A per-edit project compilation produces only the graph-dependent part:
- the root, or data that a precompiled root consumes;
- fused code that spans node types, where the tick scheduling and batch cost model
  ([Batched Node Callback Direction](./batched_node_callbacks_direction.md) §8;
  "tick packing" in the human co-author's words) chooses fusion. Fused code is
  cached by its content, so an edit elsewhere does not regenerate it.

Whole-project inlining across node types is therefore not the default; it is one of
the cost model's choices, and measurement must justify it. Whether inlining pays
depends on the packing: some batch operations prefer sample-major iteration over
many lanes, others one lane's block at a time. The governing rule is to speed up
without sacrificing generality. This is an accepted change, adopted "for now" by the
human co-author on 2026-11-07. The superseded requirement is preserved in
[GraphJit Whole-Project Inlining Requirement](./historical/graph_jit_whole_project_inlining_2026-11-07.md),
and the measurements are under Front 16 in
[implementation_fronts_direction.md](./implementation_fronts_direction.md).

The accepted native node declaration/lifecycle callbacks remain useful for the
canonical `NodeLayout`/`NodeStorage` contract and must stay pinned by the exact
accepted package revisions.

The two JITs may share non-app-module LLVM utility code, target setup, optimizer
helpers, object-cache helpers, or memory-manager helpers. They should not share
application-module ownership merely because both use ORC.

## Project-JIT ownership

`PackageJit` owns the persistent `ModuleLoader` and therefore the shared
package/configuration ORC state. A shared package `LLJIT` survives individual
package revisions, while each accepted `PackageRevision` pins its
revision-specific package code/resources and finalized compiler artifact.

The whole-project graph JIT uses the analogous lifetime pattern in its own
domain:

```text
GraphJit
    |
    v
shared project LLJIT
    |
    +-- project generation N JITDylib/resources
    +-- project generation N+1 JITDylib/resources
    +-- project generation N+2 JITDylib/resources
```

A single `LLJIT` owned by `GraphJit` may live for the application lifetime. Each
compiled project generation has independently releasable ORC resources through a
generation-specific `JITDylib`/`ResourceTracker` lifetime object.

Old and new generations must be able to coexist while `RealtimeExecutor` finishes a
pass, materializes `NodeStorage` migration, or retains active/pending generations.
A `CompiledGraph` therefore pins its code/resource lifetime rather than exposing
naked function pointers whose lifetime is implicit.

## Configuration commits before serialized executable compilation

The owner revised this contract on 2026-11-16 to separate authoritative
configuration from executable readiness. The superseded synchronous-publication
contract and rationale are preserved in
[the historical snapshot](historical/graph_jit_direction_before_async_configured_publication_2026-11-16.md).

`ProjectGraph` constructs and commits a valid immutable `ConfiguredGraph`
synchronously. Its ports, connections, construction values and presentation
metadata are authoritative immediately; they do not wait for LLVM or audio
activation. A failed configuration does not commit a valid successor and retains
its diagnostics. Compilation failure does not roll back committed configuration:
the previous executable continues while the new configuration reports failure.

One serialized `ProjectGraph` compiler worker handles whole-project compilation
and manual-control specialization. Each request pins the exact configured graph,
provider definitions and executable observation/control requirements. Pending
obsolete requests are replaced. LLVM compilation and executor storage/migration
preparation run without holding the project edit mutex. The worker revalidates
the current target before publishing a prepared executor generation; stale
completed work is discarded off the audio thread. Already accepted executor
chain links retain the existing ordered cutover and migration protocol.

`GraphJit::compile()` itself remains a synchronous compiler operation returning
one immutable `CompiledGraph`; the worker invokes it in its own propagation
cause after configuration publication. This does not weaken the requirement to
measure and remove unnecessary compiler work.

Configured generation, prepared executable generation and actual audio
activation are distinct states. Runtime-dependent controls and observations
must preserve their generation identity. In particular, data from an older
executable cannot be presented as a measurement of a newly configured port.

### Planned observation-aware incremental realization

The initial observation scope is **supported reflected Tick `Node::State` fields
and resolved output-port values**, not Tock state or input-value observation.
The normative operation/source/lifetime contract is
[Vue Output Observation And Query Direction](./vue_output_observation_direction.md),
and the integration point is described under
[Planned observation-only replanning](#planned-observation-only-replanning).

`Observations` reconciles clients' desired interests before requesting any
compiler work. `ProjectGraph` schedules the necessary serialized compilation after configuration publication,
`GraphJit` changes only the affected executable capture/production work, and
`GraphExecutor` performs its ordinary ordered activation. Where no executable
requirements changed, no GraphJit compilation is needed. A non-invasive capture
may preserve the prior schedule/storage/specialization; an otherwise eliminated
output may require limited realization changes. Existing Tick capture rejection
from native-region specialization must not be imposed indiscriminately on the
new observation-probe representation. Benchmark both options before deciding
whether a separate observation overlay or a root-plan change is preferable.

Every compile request from `ProjectGraph` includes the currently accepted
**executable live-probe requirements** by semantic source and operation. This
also applies to builds caused by node/connection edits, package refresh, and
project replay. `GraphJit` resolves the applicable probes against the same
`ConfiguredGraph` being compiled; it does not rely on a second, post-cutover
compile to restore observations. Persisted-window and sparse background queries
that do not affect the executable graph are not compilation inputs. See
[Vue Output Observation And Query Direction](./vue_output_observation_direction.md#accepted-observation-requirements-are-realization-inputs).

This includes control-code recompilation for hover/dynamic inputs and settled
constant specialization, not only structural edits. The compiled result must
remain tied to the executable probe requirements used to produce it, so a
stale control-code result cannot replace probes accepted after compilation
began. When the structural project generation is unchanged, its identity alone
does not establish this freshness. Separately, the observation consumer must
identify the **active compiled execution/probe bindings**, not merely the
structural project generation, and learn of cutovers even if no observed source
emits a value. The representation of those checks and activation status is
left to implementation.

These are planned semantics, not a claim that UI probes already exist in source.

## Exact-generation consistency

`GraphJit` must compile exactly the provider/code generations used to construct
the supplied `ConfiguredGraph`.

It must **not** ask `NodeDefinitions` for whatever definitions happen to be
current when compilation begins. Doing so would both create an unwanted
application-module dependency and make one project transaction vulnerable to a
mixed definition generation.

The compile input therefore carries the same immutable definition generation
used to construct the graph, and configured registered nodes carry exact
provider/code identity. Each accepted `PackageRevision` pins both its native
callbacks/lifetime and the finalized bitcode used by the project JIT. That bitcode
is optimizer-ready Clang LLVM that `iv_package_finalize` has already simplified with
LLVM's pre-link pipeline, once per package build, because no graph edit can change
that work. Every retained root keeps its body, so project optimization can still
inline and specialize it. The superseded O0 contract is preserved in
[Package Bitcode O0 Contract](./historical/package_bitcode_o0_contract_2026-11-07.md).

The invariant is:

> One root graph is configured, declared, and compiled against one coherent
> definition world.

## The compiled project masquerades as one root node

The optimized project graph should use the existing root-node execution model
instead of defining a parallel project-kernel object model.

The generated project root has no public inputs or outputs:

```text
project root
    inputs  = {}
    outputs = {}
```

The optimized root keeps ordinary node semantics, but declaration is consumed as a
compile-time layout contract rather than materialized as a runtime JIT entrypoint.
Runtime behavior is therefore:

```text
compile time: declare/layout planning
runtime:      NodeStorage initialize()/move()/release()
runtime:      generated tick_block() (owns child tick/skip decisions)
```

The root remains zero-port at the project graph boundary, but its native Tick ABI
also receives one narrow invocation frame for dynamic background-derived bindings.
That frame contains only compact immutable views selected for this callback: pinned
published-data inputs and any `TickMaterializationSnapshot` bindings. It contains no
an executor pointer, data-store pointer, transaction object, or storage-discovery API.
GraphJit retains the compile-time node-port-to-slot mapping; the executor fills the
slots before entering the generated root.

The constituent nodes retain their own declaration and lifecycle semantics.
Declaration is performed during lowering, before final LLVM emission: the compiler
invokes each exact accepted native `declare_node` callback into one
`NodeLayoutBuilder`, adds compiler-owned raw regions, then finalizes the
`NodeLayout`. This preserves each node's state structures, lifecycle callbacks,
dependencies, and nested-state relationships while making every final storage
offset available as a constant to LLVM. `NodeStorage` remains responsible for
invoking initialization, move/migration, release, and destruction in the order
described by that layout. Do not replace that orchestration with monolithic
generated project initialize/move/release functions.

The root node has no project-visible background-evaluation output ports, therefore it has no
project-wide `tock_coverage()` operation. Internal requestable outputs remain
addressable through immutable `CompiledGraph` metadata described below; they are
not exposed by pretending that the zero-port project root has synthetic outputs.

## One canonical fixed-layout realtime `NodeLayout` and `NodeStorage` model

There is exactly one **fixed-layout realtime** storage model for each executable
realization: the existing `NodeLayout`/`NodeStorage` machinery. A logical graph
revision may temporarily have both a transition and a steady executable realization,
but each realization uses this same canonical audio-thread storage model rather than
introducing a second graph-kernel state arena.

`NodeStorage` is intentionally narrower than "all persistent runtime memory". Its
job is to pack the structures needed by generated audio-thread execution as tightly
and access-locally as practical: authored `State`, compiler-selected cross-call
sample/event carry, feedback/activity state, and other fixed regions the audio root
actually needs. Request-sized objects, dynamically growing background data,
persisted-output data, and Tock-owned `State` are not part of this packed realtime
arena.

`GraphJit` must not introduce `CompiledGraphNodeStorageLayout`,
`GraphKernelStorage`, or another parallel fixed **audio-thread** state arena.
Lowering populates one `NodeLayoutBuilder` per executable realization and finalizes
it before emitting realtime storage accesses into LLVM. Each completed `NodeLayout`
becomes part of its `CompiledGraph`, and `RealtimeExecutor` creates/owns the
corresponding `NodeStorage` while that realization can be active or is needed for a
handoff.

### Domain-owned `State`: realtime packed storage or background sidecar

An authored concrete primitive has one optional nested `State` type. The validated
exclusive Tick/Tock primary callback family determines its storage domain:

- Tick `State` contributes to realtime `NodeLayout`/`NodeStorage` and uses the
  existing realtime migration and execution guarantees.
- Tock `State` occupies separately owned background storage, not realtime
  `NodeStorage`. It may allocate dynamically, including structures sized by actual
  input coverage/content, without changing `NodeLayout` or forcing an audio-thread
  storage migration.

For Tock, `initialize(InitializationContext<Node> const&)` can establish
configuration/resource-dependent acceleration. Input-content-derived cache entries
must be established or validated by background work. Tock `State` is non-semantic:
output values, coverage, and dependency propagation must be correct when it is
freshly initialized or discarded. Preserving it across generations is an optional
performance optimization, not semantic output migration.

The lifecycle templates `InitializationContext<Node>`, `MoveContext<Node>`, and
`ReleaseContext<Node>` select their domain at compile time. Their common authored
surface includes `state()` (and `previous_state()` for move); realtime-only storage
accessors are absent for Tock. `TockCoverageContext<Node>` uses the same `state()`
spelling for its background-owned state. A compatible Tock state may be migrated by
an authored `move()` or a safely valid implicit move after predecessor background
work finishes; otherwise the successor is initialized fresh. A move must invalidate
or rebuild cache entries that do not remain valid for the successor's inputs,
configuration, or semantic version.

Source introspection records one `State` structure and its execution domain. Only
Tick state participates in `NodeLayout` placement. Background layout/lifecycle
metadata remains distinct even if the implementation renames its old
`TockStateLayout`/`TockStateStorage` records. These are runtime ownership details,
not separate authored state types.

The 2026-11-16 source pass implements the unified authored API and optional
background-owned Tock migration. Runtime sidecar record names remain distinct.
Private preparation initializes fresh state; a drained ordered cutover can invoke
an authored move. Full build and owner verification remain pending in the
[stage checkpoint](vue_client_implementation_stages.md#state-lifecycle-source-checkpoint-2026-11-16).

The source before that pass uses `TockState`, `TockInitializationContext`,
`TockReleaseContext`, and fresh-only `TockStateStorage::initialize()`; a Tock
`move()` path is not implemented yet. Those names and the current behavior are an
implementation checkpoint, not the intended lifecycle contract. See the
[historical state/lifecycle direction](./historical/node_state_lifecycle_before_unification_2026-11-12.md).

Fixed-size project-owned memory whose contents must cross **audio-thread root calls**
should use the same realtime `NodeLayout` / `NodeStorage`, including for example:

- authored Tick node `State`;
- history/latency/feedback carry selected for persistent placement;
- full fixed persistent sample/event buffers selected for realtime access;
- root/compiler-owned realtime activity state; and
- other fixed-size compiler-selected regions touched by the audio root.

Background-owned memory is a sidecar even when it happens to have a fixed size.
Examples include Tock-owned `State`, reusable background-evaluation
workspaces, transaction frames, and dynamically sized persisted-output storage.
Persisted output continues to use executor-owned stable data stores because its size
follows semantic coverage
and retained authoritative content rather than one realtime `NodeLayout`.

Tick/persisted finalized data satisfies Random Access through the published
persisted-data snapshot; replayable Tick/ephemeral output can satisfy it through
background replay where upstream data is available. Tick/persisted recording uses
executor/runtime-owned slab-backed producer reserves and pending queues. Pending queue
blocks are not a second Random Access source: newly recorded Tick/persisted data
becomes visible only after publication into the canonical data store.

Invocation-local Tick-execution sample/event buffers occupy compile-time byte ranges
in the generated root stack. Sample and event ranges are lifetime-packed within
their data class, then placed as two aligned subranges of one root allocation. If
the resulting byte count exceeds the configured limit, lowering re-runs storage
selection so eligible **realtime** buffers use full `NodeStorage`; if the remaining
conversion/merge buffers still do not fit, compilation fails. Execution never
allocates a replacement dynamically on the audio-thread path.

This gives the whole-project compiler control over realtime storage declaration
order. The current layout builder packs regions in declaration order while solving
`initialize_order` separately from dependency information, so lowering can co-locate
data in approximately the order generated O3 audio code will access it without
conflating storage locality with lifecycle ordering. Background-owned `State`
placement is not part of that optimization problem.

### No compiler-owned façade initialization path

Compiler-owned raw regions are bytes with semantic storage meaning, not a place
to persist C++ port façade objects. GraphJit should prefer immutable LLVM binding
records plus already-resolved stack or `NodeStorage` pointers over raw-region
initializers or pointer fixup passes. The generated root supplies the selected
concrete pointer to the imported node wrapper, which derives invocation-local API
views without branching on storage class.

If a future storage representation genuinely requires nontrivial persistent
runtime state, it should be modeled explicitly in the connection/storage plan and
given ordinary bounded storage/lifecycle semantics. Do not add a generic
first-call or pre-audio façade-construction mechanism merely because the old Graph
represented connections as mutable C++ objects.

### Compiler-owned raw regions

The authored `DeclarationContext::local_array()` API associates an allocation
with a typed `std::span` field in node `State`. Generated project code should not
be forced to manufacture a C++ state field merely to reserve a compiler-private
region whose address is known by constant offset.

`NodeLayoutBuilder` should therefore gain a low-level aligned-region declaration
primitive suitable for compiler-generated root storage. It should produce an
ordinary `NodeLayout::Region` in the same layout and allocation as every other
node region. Generated LLVM can then address the resulting storage by constant
offset after declaration/layout is complete, while `local_array()` remains the
typed authored convenience API.

This is an extension of `NodeLayout`, not a second storage system.

Truly request-sized caller input/output objects are not embedded in `NodeStorage`;
their size may not be bounded at graph-compilation time. Background workspaces also
remain outside `NodeStorage` even when bounded/reusable: fixed size alone is not a
reason to pollute the packed audio-thread arena. Realtime compiler-owned workspaces
that genuinely survive audio-root calls are different and may use ordinary
`NodeLayout` regions.

## Port history and latency are node-owned semantic state

Output history grants reads of earlier values. Output latency grants writes to
pending positions. Both windows end at the current position and can overlap.
For example, a node that revises and reads its two newest pending values
declares history of two and latency of two. With zero history,
`ContinuousOutputPort::get()` rejects reads even when latency is positive.
The current output block exposes write-only cells, which also prevent reads
of provisional data left by earlier callbacks.
[Earlier read rule](./historical/tick_resampler_first_proposal_2026-11-26.md)

Port history and latency are configured/resolved **effect requirements**, not declarations that a
particular connection buffer must exist. Their graph-revision semantics must be
observationally equivalent to a simple conceptual implementation in which each
concrete node privately owns its port-related state alongside its authored `State`:

```text
concrete node
    +-- authored State
    +-- each Sequential input's resolved history and in-flight values
    +-- each Tick sample output's last history + latency authored values
    `-- each Tick event output's events at its last history + latency positions
```

A Tick output owns state only before its next tick; latency only marks the newest of
its positions as still open to authoring: a sample output revises them through
`OutputPort::update()`, and an event output adds events to them. A sample output's
storage files each value at the index it was authored for. Each consumer
observes them through its `read_latency`. (Settled 2026-11-07 for sample outputs; the
superseded wording is preserved in
[historical/tick_output_finalization_index_2026-11-07.md](historical/tick_output_finalization_index_2026-11-07.md).
Settled 2026-11-09 for event outputs; the superseded latency/future window is
preserved in
[historical/event_output_future_window_2026-11-09.md](historical/event_output_future_window_2026-11-09.md).)

Sample and event streams follow one lifetime and ownership model. They differ only in
what one position holds, what a fresh position holds, and how contributions to one
position combine; see
[Sequential Port Storage Planning](./sequential_port_storage_planning.md), section
"Sample and event streams share one lifetime and ownership model".

The storage planner remains free to alias several of those conceptual states onto one
producer timeline, a compact carry, a full ring, a derived fan-in result, or another
representation. Steady execution should continue to minimize copies. **Semantic
ownership does not imply one copy.** The ownership rule exists so graph
replacement has a representation-independent answer about which values must survive.

For example, if a graph switches at absolute position `P` from:

```text
A.out -> C.in(history = 64)
```

to:

```text
B.out -> C.in(history = 64)
```

then immediately after activation `C.in[P-64, P)` remains the resolved history that C
actually observed before the splice. When compiler-owned read compensation delays
`C.in` by `c` positions, `C.in` also owns the `c` values A had finalized that it had
not yet read; those fill positions `[P, P + c)`, and B's values follow them. Without
compensation, positions from `P` onward use the new connection. Rewiring does not
reinterpret C's past as B data. (Newly settled 2026-11-08; see
[Sequential Port Storage Planning](./sequential_port_storage_planning.md), section
"Port windows are semantically node-owned even when storage is shared".) The same rule applies to
fan-in: if C previously observed an `A+B` composition and the new graph supplies
`A+D`, its still-visible history remains the old resolved `A+B` values until they age
out.

Likewise, a surviving output owns its resolved history and latency state, as listed
above. Changing consumers must not discard that state. When a resolved history/latency
extent itself changes, migration preserves the intersection of the old valid semantic
range with the new required range; newly exposed range receives the normal fresh-state
initialization semantics, and no-longer-observable range may be discarded. storage
ring capacity, compact/full representation choice, root block size, fanout count, and
connection incidence are not semantic identities.

Compiler-managed port-state identity must therefore be rooted in the stable concrete
node path already present in configured/project graph metadata. After matching the
owner, identify the port within its direction and kind by a unique nonempty name.
For unnamed ports or duplicate names, include the configured port index. Keep the
channel index or event stream and the state role, such as `input_history`,
`output_history`, or `output_latency`. Each realization addresses storage using its
own configured index. Connection edits and allocation changes can preserve the
destination's state. See the [earlier positional rule](historical/positional_port_migration_identity_2026-11-23.md).

Each compiled realization must carry cold metadata that explains how those semantic
state pieces are represented in that realization. A state piece may be a contiguous
region, a ring range, a channel view into a shared producer representation, or a
resolved/composed view that has no dedicated steady-state buffer. Any optimization
that aliases or eliminates a conceptual private port-state buffer must still emit
enough realization metadata to recover the semantic window during a later graph
replacement. The realtime kernel never consults the identity map. `RealtimeExecutor`
uses it only when reconciling executable realizations, and may copy/materialize the
same underlying stored data more than once if several node-owned semantic states
previously shared it.

### Transition and steady realizations of one graph revision

A new logical graph revision may require a temporary compiled realization solely to
preserve inherited node-owned port state. This happens when the steady storage
representation cannot itself express the old values. The compiler may therefore
produce up to two executable realizations for one logical revision:

```text
old revision G0
      |
      | splice at P
      v
G1 transition realization
      |
      | inherited transition-only state expires
      v
G1 steady realization
```

For the rewiring example above, steady G1 may optimally let `C.in` read B's producer
storage directly. The transition realization may additionally own a 64-sample carry
containing C's pre-splice resolved input, or it may temporarily pin/read suitable
old-generation storage when that is cheaper and semantically exact. As new B-derived
samples arrive the inherited range ages out. Once no transition-only state remains
observable, it is legal to activate the steady realization that contains no such
carry/old-generation dependency.

This is not a second semantic graph edit and should not require a later compilation.
GraphJit has the old realization, the new logical graph, the splice position, and all
finite history/latency windows during the original rebuild, so it can pre-plan and
compile both realizations together when necessary. The handoff horizon is defined in
absolute timeline positions and activation occurs at the first legal root callback
boundary at or beyond the last inherited state's expiry. A fixed-block implementation
may precompute an equivalent block count, but callback count is not the semantic
coordinate.

Two realizations are not mandatory. If the G1 steady representation can directly
receive every surviving state piece, `RealtimeExecutor` migrates into it and activates it
without a transition realization. Conversely, state that remains observable
indefinitely is ordinary G1 state, not transition-only state, and must be represented
by the steady realization. At the later transition-to-steady handoff, authored `State`
and any other still-live node/port state have evolved under G1 and must be reconciled
from the transition realization into the steady one; only the transition-only inherited
portion is known to have expired.

If another project revision arrives before the current transition expires, that new
revision names the previously accepted destination as its predecessor. `ProjectGraph`
and `GraphExecutor` preserve the revision order. They do not replace or discard an
accepted intermediate transition. Reconciliation still uses the predecessor's actual
semantic state when its ordered cutover occurs; it must never reconstruct history from
an older logical graph.

The replaceable-pending rule that preceded this decision is preserved in
[Front 8 Replaceable Pending Transition False Start](./historical/front_8_replaceable_pending_transition_false_start_2026-11-01.md).

This continuity work is a **correctness prerequisite for optimization**. The eventual
NodeStorage cleanup is a separate task. The first implementation may retain existing
compiler-owned raw-region and `NodeStorage` special cases internally, provided their
migration/reconciliation behavior implements the node-owned semantic rule above.
Only after this rule is tested across rewiring, fan-in/fanout changes, size changes,
and representation changes should GraphJit invest further in eliminating/aliasing
state or other storage/code optimizations.

## Background evaluation is internal to the generated project

The normative port schema and execution semantics are in
[coverage_and_background_evaluation.md](./coverage_and_background_evaluation.md#13-authored-port-schema-retention-and-replayability).
`SequentialInputConfig`, `RegionInputConfig`, and `CoverageInputConfig` select
consumer access; `TickOutputConfig`, `RegionOutputConfig`, and
`CoverageOutputConfig` select producer form; the output's `OutputRetention` is
separate. The checked-in source uses these independent contracts directly.

An ordinary Tick/ephemeral stream may feed a Sequential input. It needs authored
persistence or an explicit recorder only when it is **unreproducible** and downstream
Random Access demand reaches it. Tick/persisted data satisfies that demand through
the canonical published persisted-data snapshot. Contextually replayable
Tick/ephemeral and Tock/ephemeral data use immutable addressable materialization;
background-only consumers may use transaction-local storage while Tick-time consumers
require materialized data. Tock/persisted uses the same canonical persisted-data read path as
Tick/persisted. Per-channel tiling preserves each member's contract without implicit
retention.

`TickReplayMode` declares deterministic replay without node `State` or output
history. Replay can bind bounded Sequential input history and resolve
Region or Coverage input requests. It can run past a requested range to finalize output
latency. See [the replay contract](./coverage_and_background_evaluation.md#13-authored-port-schema-retention-and-replayability)
and [the earlier restrictions](./historical/tick_resampler_first_proposal_2026-11-26.md).

GraphJit reuses the **existing** generated and LLVM-imported `tick_block()` wrapper in
background evaluation. It generates forward and reverse coverage propagation
from the replay declaration and resolved port constraints. Upstream availability
determines whether each output can replay.

The planned batch normalization removes the callback-spelling restriction from the
long-term replay model. Replay eligibility should be stated against normalized
`do_tick_block()` semantics, so an otherwise eligible native `tick_block()` can replay
at legal invocation quanta and a `tick_block_batch()`-only node can replay through its
one-lane scalar adapter. `tick()` remains valuable because it exposes stronger
pointwise structure for automatic cross-node vectorization. The detailed migration is
in [Batched Node Callback Direction](./batched_node_callbacks_direction.md).

`tock_coverage()` and its propagation callbacks **never run on the audio thread**.
Background workers materialize data. An audio-thread sequential input reads an existing
published data as-is even if stale, and substitutes that input's `neutral_value`
for a missing position. The Tick callback never recomputes or discovers missing background data.
A known-covered but unprepared required window prevents admitting the Tick root;
waiting for it can miss a device deadline (an underrun) but is not ordinary
uncovered-input fallback. Control and graph-replacement paths remain live.
A persisted output never evicts generated/finalized covered data for memory
pressure, age or invalidation. All persisted outputs use the canonical persisted-data
store; recomputed/finalized records replace old published versions atomically. Coverage
removal alone ends the retention obligation, and old storage versions remain until
reader pins are released.

The same preparation rule applies to Tick nodes with Random Access inputs, including
replayable ones. Before the generated root enters an audio-thread `tick_block()`
invocation, every Random Access port is already bound to its callback-pinned persisted
or `TickMaterializationSnapshot` Region/Coverage view. Tick can submit positions
for later callbacks. The worker prepares their values and coverage before delivery.
During background replay, the worker prepares due requests between Tick calls.
The imported Tick wrapper always receives its selected input view before it runs.

Storage selection is performed over **overlapping port subsets**, not
one connection at a time. GraphJit partitions source/target channel incidence into
port atoms, joins the independent capabilities required by every fan-out/fan-in
use, then deduplicates conversions/compositions and coalesces equivalent
atoms. This allows one Tock/ephemeral subset with Tick-time Random Access to require
an addressable materialized window without promoting unrelated channels, while a
Tick/persisted subset can simultaneously retain current Tick storage for Sequential
consumers and canonical persisted data for Random Access.

The preliminary Tick-time Random Access path pins a published data snapshot at the
root callback boundary. Newly queued Tick/persisted data from that callback is not
visible until persisted-state/data publication and a later snapshot selection. A
same-Tick recent-data overlay is a later optional optimization, not baseline semantics.

An explicit recording node for an unreproducible Sequential source authors an ordinary
Tick/persisted output; it does not introduce another port or transport category.
Tick/persisted outputs use producer-specific reserve/pending-queue SPSC transports. A background pass
independently pins one finite prefix per relevant producer queue and commits its
ordinary background transaction once. The data version advances on commit, not queue
insertion. A persisted-data candidate may copy or adopt compatible queue payload data, but
consumers see the canonical persisted-data/recording abstraction rather than a
separate queue-storage read path.

Background evaluation keeps one generated statically ordered root.
`BackgroundExecutor` selects and orchestrates each finite workload, while the
generated root owns the compiler-fixed node/materialization order inside that
workload. `BackgroundEvaluationPlan` retains
compact runtime binding slots plus each direct/materialization operation's placement
before or after the relevant node. Around an applicable node invocation, generated
code calls narrow transaction-supplied prepare/finalize hooks carried by
`BackgroundEvaluationCall`. The hook receives only an opaque transaction-local
operation frame; it may realize already-planned views and execute conversion,
projection, fan-in or deterministic merge operations, but it receives no executor,
data-store or transaction-owner pointer. Runtime code must not reconstruct this
schedule by walking `ConfiguredGraph` or lowering internals.

The immutable plan retains the replay binding slot and applicable root/primitive
maximum block size. The transaction lowers its dynamic replay requirements to an
explicit invocation schedule split to that limit. The imported generated
`tick_block()` wrapper is never called once with an arbitrarily coalesced coverage
region that exceeds its compiled block contract.

### Value specialization over immutable temporal data

This section describes a later general specialization capability. Front 14 does not
need a cache of compiled variants or a catalog of temporal value tuples. Its initial
manual-control policy is defined in the next section.

GraphJit may later generate several code specializations inside one structural
compiled graph while all variants share the same `NodeLayout`, `NodeStorage`,
initialization, lifecycle, and persistent bindings. Switching specialization must
therefore require no state migration.

Candidate specialization values include settled controls, piecewise-constant
automation, small immutable tables, mode/bypass values, and other immutable
low-cardinality temporal data. A specialization is valid only for the temporal
regions/revisions that prove those values immutable; a generic path remains
available when no specialization applies.

Candidate buffers should be analyzed in lockstep over the defined project/render
domain. Compile only value tuples that actually occur rather than the Cartesian
product of each candidate's possible values. Candidate selection is globally
budgeted by compile time/code size and should prefer values that add useful LLVM
constants with few additional observed cases. Transition density/run length and
the size of the downstream optimization cone matter in addition to value
cardinality.

Independent specialization cones need not form whole-graph Cartesian products:
GraphJit may specialize separate regions independently when candidate values do
not interact until a cheap join. Very large immutable arrays should normally stay
in immutable external storage rather than being copied into every code variant;
small/high-value constants may be embedded directly.

Only code-only facts are eligible for this scheme. A value that changes
`NodeLayout`, state identity, initialization, lifecycle, or graph structure is a
structural recompilation input instead.

### Manual-control dynamic-input compilation

The manual-control policy is specified in
[node_presentation_and_manual_controls_direction.md](./node_presentation_and_manual_controls_direction.md).
A settled participating manual value is a constant-specialization candidate. Hover
requests compilation with an exact `dynamic_inputs` set, but hover does not activate
the result.

Front 14 initially keeps one active executable graph and one logically current
replacement request. An interaction can start before compilation finishes. In that
case, the UI retains the latest desired value while the active graph keeps using its
existing constant value. There is no generic execution path that applies a dynamic
value to code that does not support it.

The required `dynamic_inputs` set contains every control with an ongoing interaction
or a released gesture retained by its own client's hover. Another client's hover
does not extend that retention. Hover can supersede predictive work, but cannot
remove a required input or supersede a required settled replacement. Each compilation
carries exact request and project-revision identity. The worker cancels obsolete
work when possible and otherwise discards its result.

Pointer release closes the undo gesture. Leaving the knob requests a replacement
with the latest settled constants and authored connections immediately. If the pointer
already left before release, release requests that replacement. The active dynamic
code continues during compilation. There is no idle/debounce timer. The owner accepted
this policy on 2026-11-14; the
[superseded debounce policy](./historical/manual_control_debounce_before_hover_settling_2026-11-14.md)
is retained with provenance. Regrabbing a matching dynamic variant reuses the accepted
code; equality of dynamic input IDs alone is insufficient if another settled constant
has changed.

The active and replacement code share the canonical `NodeLayout` and `NodeStorage`.
They must preserve compatible persistent-state semantics, not only identical offsets.
Temporary code overlap exists only for safe activation and reclamation. Front 14 does
not keep a cache of old control specializations. Front 16 can add reuse only after
measurements show a benefit.

### Output gain specialization (owner requirement, 2026-11-16)

A gain-capable output has a project-controlled scalar gain, default exactly
`1`, with no authored minimum or maximum. At a settled value of `1`, GraphJit
must emit the same gain-free executable operation path as if the control did
not exist: **no multiply, per-sample gain read, gain-specific branch, or
wrapper**. A non-unity value or active gesture permits only the necessary
specialized/dynamic gain work. Preserve existing control compilation,
GraphExecutor activation, and coherent versions across realtime and background
consumers. Do not introduce gain operations for output types without a defined
scalar gain meaning. See
[Output Gain Controls](./vue_presentation_refinement_direction.md#3-output-gain-controls-and-graphjit-specialization).
This is intended behavior, not a current implementation claim; eventual
verification should inspect emitted code as well as audio values at unity,
non-unity, and during gesture transitions.

Apply the selected gain to authored connection consumers for every gain-capable
output shape and realization, including buffered data retained before the gain
changed. Preserve source backing and node state. Direct output observations read
the node's original value. For Region and Coverage outputs, choose Tick for
realtime-only connections and Tock for all connections when any path requires
background preparation. See the [current output gain contract](./output_gain_implementation.md#accepted-contract)
and the [earlier observation contract](./historical/output_gain_before_connection_observation_2026-11-19.md).

The owner approved route-based gain composition on 2026-11-23. A consumer
receives the gains on the route it selects. Parallel outputs can expose the
same concrete signal with independent gains. On a serial route, a consumer
tapping an intermediate output receives the gains up to that output. The
wiring determines these routes independently of the order of knob edits.

GraphJit should fold consecutive settled gains into one scalar where no
consumer reads an intermediate value. If a control becomes interactive,
specialization can unfold the relevant gain so its live value keeps its own
interpolation. Keep each authored control's value and identity through folding
and unfolding. Reuse a prepared gain snapshot where background consumers
require it. See the [builder and connection status](./output_gain_implementation.md#named-node-ref-occurrences-2026-11-23).

## Lowering boundary

Each graph primitive supplies one `NodeLayout` record and one `TockStateLayout`
record in primitive order. A declaration can allocate local arrays and bind
shared arrays. The former [nested declaration API](historical/nested_node_declarations_2026-11-24.md)
was removed on 2026-11-24. Configure separately scheduled nodes through
`GraphBuilder` and keep a node's private data in its typed `State` or local arrays.

The lowering result should carry immutable metadata sufficient for runtime work
without rediscovering project topology. In addition to ordinary Tick schedule
metadata it needs, as applicable:

- stable background-planning port identities and generation-local indices;
- output production and retention per output, plus destination access/delivery facts per connection contribution;
- generated batched forward/reverse/tock traversal entrypoints and constant
  context-layout facts;
- background evaluation component/order information;
- compact runtime binding-slot maps for background and Tick invocation frames;
- explicit before-node/after-node placement of direct-view, conversion,
  projection, fan-in and deterministic event-merge operations;
- replay invocation binding slots and applicable compiled maximum block sizes used
  to build legal transaction-local schedules;
- per-node/per-port background evaluation transaction accumulator offsets/layout;
- semantic SCC IDs/validation products;
- canonical persisted-data store bindings for Tick/persisted and Tock/persisted outputs;
- persisted-output reverse-cut/semantic-compatibility binding facts;
- port-atom incidence partitions plus joined source/target storage-capability facts;
- stable concrete-node port-state identities and cold realization descriptors for
  input history and output history/latency, including their valid semantic ranges;
- optional transition-realization requirements and finite expiry positions when a
  steady binding cannot directly represent inherited node-owned state;
- direct/transient plans for tock/ephemeral outputs;
- complete persisted-data bindings for Tick/persisted and Tock/persisted outputs;
- realtime-produced queue output identities/bindings and block metadata layout;
- immutable data-version bindings/publication metadata and reader-pin requirements;
- producer-queue provisioning/publication/reclamation integration facts; and
- event fan-in ordering/capacity facts.

Project sample rate is part of background-computed output semantics and must be supplied to
`tock_coverage()` and propagation where mappings depend on it.

## `CompiledGraph`

`CompiledGraph` remains the immutable JIT artifact: generated machine code plus
compiler metadata. The name describes compilation, not random-access semantics.

It owns no mutable dynamic persisted-output or transaction data. It describes
how a generation binds to executor-owned canonical persisted-data storage,
Tick-capture resources, and transaction workspaces. It also carries the cold
port-state realization metadata needed to reconcile concrete-node-owned history and
latency across graph revisions; that metadata is not part of the hot generated
storage-access path.
Stable stored-output identity is derived from stable project node/member/output
identity, not generation-local primitive IDs. This applies to tick/persisted as
well as tock/persisted outputs; neither is a best-effort cache.

## Executor boundaries

GraphJit produces immutable compilation artifacts; mutable runtime ownership lives in
one `GraphExecutor` app module with two internal execution actors.

One successful compilation is prepared as one complete `ExecutionGeneration` before
it can become pending. The prepared generation contains the realtime/background
realizations plus all topology-derived routes, producer endpoints, pre-sized
background input descriptors, migration metadata, reserve requirements and cutover
linkage needed by both actors. There is no semantically visible half-staged generation.

### `RealtimeExecutor`

`RealtimeExecutor` owns:

- the active and optional pending `ExecutionGeneration*` realtime realization and
  canonical realtime `NodeStorage`;
- graph-revision realtime state reconciliation, transition/steady realizations and
  safe-boundary activation;
- callback/pass-lifetime immutable persisted/materialization views;
- producer-specific `ProducerReserve` endpoints for realtime-to-background work; and
- at most the newest compatible pending immutable persisted-state pointer from
  background.

Executable replacement must preserve concrete-node-owned port state. Input history
belongs to the surviving destination input; output history and latency state, as listed
in "Port history and latency are node-owned semantic state", belong to the surviving
source output. Connection rewiring, fan-in/fanout changes, or a different steady
storage representation do not themselves reset those windows. `RealtimeExecutor`
reconciles overlapping valid semantic ranges from the old realization into the new
revision, materializing transition-only state when necessary.

Realtime-produced data uses blocks already provisioned into the producer reserve. The
producer may write final audio/event payload directly into those blocks, build a
private chain with ordinary stores, and publish the complete chain at a pass boundary.
The actor never allocates/resizes/reclaims on the realtime path.

### `BackgroundExecutor`

`BackgroundExecutor` owns:

- its worker thread and current background generation;
- ordered `ExecutionGeneration*` cutovers already performed by realtime;
- background-only mutable evaluation/Tock state;
- canonical persisted/recorded state and immutable publication roots;
- one producer-specific background `PendingQueue` per compiled producer;
- pre-sized descriptors that remember finite `(first,last)` selected queue prefixes;
- propagation/evaluation workspaces and transaction-local candidates; and
- persisted-state version production.

Each pending queue is pinned independently. There is deliberately no atomic snapshot
across queues. Once the selected terminal block and immutable non-queue inputs have
been remembered, current background work is immutable while producers continue
publishing later chains.

The background-to-realtime result path is a latest-version mailbox, not a queue of
versions. When several coherent immutable persisted versions are produced before
realtime reaches a pass boundary, only the newest compatible pending version must be
retained. Superseded versions are reclaimed off realtime.

### Generation cutover

At a legal realtime pass boundary, `RealtimeExecutor` publishes all final old-generation
chains, publishes the already-prepared successor `ExecutionGeneration*` as an ordered
cutover, then swaps its active realtime realization. No dynamic allocation is required
at that boundary.

Generation objects themselves may carry intrusive successor linkage, avoiding a
separate cutover allocation. Once an actual cutover occurs it must remain ordered while
background lags. Old-generation endpoints are then closed, giving their pending queues
finite tails. Background finishes/drains old-generation work under the old graph,
applies the prepared stable-identity migration, then consumes new-generation queues.

Node lifecycle failure during a generation handoff is process-fatal. Authored
`initialize()`, `move()`, and `release()` operations may throw internally, including
allocator failures, but their erased runtime callbacks catch at the node boundary only
to record the operation and node identity before entering the installed terminate
handler. That handler records the active exception and stacktrace, flushes the server
diagnostic log, and aborts. The handoff does not return an error value: after any
lifecycle operation has mutated or released state, neither generation is a defined
rollback target. Successful callbacks and the final migration commit are therefore
exposed as `noexcept`, with diagnostic work confined to the exceptional path.

Newly settled (2026-11-08): node lifecycle work runs outside the audio thread
whenever it can. Only an operation that reads the predecessor's final state, or
mutates or destroys the predecessor's node storage, runs between audio callbacks:
`move()`, the predecessor's `release()`, the copy of migrated raw regions, and the
`initialize()` of a node that depends on any of them. Every other successor node,
including one whose identity matches a predecessor it does not move from, runs
`initialize()` while the successor is prepared.

A removed producer therefore simply stops producing after the boundary; it does not
erase retained state at a surviving destination. A removed destination is retired only
after remaining old-generation work has been interpreted under the old graph. Stable
logical identity, not installation order or generation-local indices, determines the
result.

### Capacity/reclamation infrastructure

`AsyncCapacityManager` owns off-realtime block provisioning/reclamation. Producer
requirements are expressed by the maximum burst `C`, low ready-capacity watermark `L`
and refill target `H`; allocator slab granularity is manager-internal. `C` validates or
derives policy and normal operation maintains ready reserve above `L`, refilling toward
`H`.

The forward path remains one reserve/pending queue per producer. Because there is one
background releasing actor and one capacity manager, released blocks from all producer
queues may share one SPSC return stream. Block metadata identifies which reserve/type
receives recycled capacity.

The detailed normative contract is in
[realtime_background_execution_and_queues.md](./realtime_background_execution_and_queues.md).

## Failure semantics

A project mutation may successfully update desired/configured project state and
still fail during `GraphJit` compilation.

In that case:

- `ProjectGraph` retains the desired revision and compile diagnostics;
- neither `RealtimeExecutor` nor `BackgroundExecutor` is given a partial failed generation;
- the previous complete executable generation may continue running;
- a later project/definition change retries the entire root-build transaction.

Desired graph revision and active executable revision are therefore distinct
state even though compilation itself is synchronous.

Runtime staging after a successful compile is also transactional with respect to
acceptance. `GraphExecutor::stage()` constructs realtime and background state as one
complete `ExecutionGeneration`. A failure before acceptance leaves the ordered chain
tail unchanged and the previous executable generation continues. After acceptance,
the generation is not replaceable and must reach its ordered realtime cutover unless
the process terminates.

## Compiler pipeline

`GraphJit` should orchestrate compiler phases, but deterministic graph analyses
and heuristics belong in ordinary testable compiler functions rather than in ORC
callbacks.

A target pipeline is:

```text
ConfiguredGraph
    |
    v
logical whole-graph lowering
    |
    v
dependency / schedule / SCC / region analysis
    |
    +--> background evaluation components + forward-invalidation/reverse-demand order analysis
    |
    v
history / latency / event-window analysis
    |
    v
connection implementation + liveness/reuse planning
    |
    v
canonical declaration/layout planning
    |
    +--> accepted native declare_node callbacks
    +--> compiler-owned raw regions
    +--> finalized NodeLayout + constant offsets
    |
    v
specialized project-root + background-evaluation-component LLVM generation
    |
    v
graph-specific optimization / -O3 / target optimization
    |
    v
ORC materialization
    |
    v
resolve generated root/component operations
    |
    v
CompiledGraph + finalized NodeLayout
```

Realtime node state and compiler-selected audio-thread regions whose contents cross
audio-root calls become one packed `NodeLayout`/`NodeStorage`. Invocation-local
realtime representations instead use the statically packed generated-root stack
frame. Background-owned state (Tock `State`, evaluation workspaces, persisted data,
etc.) is intentionally outside this realtime allocation model and follows its own
lifetimes. Pure realtime storage analyses may still decide which logical values need
stack or `NodeStorage`, their size/alignment, liveness, and desirable layout before
LLVM/declaration generation; they do not create a parallel realtime state arena.

See [sequential_port_storage_planning.md](./sequential_port_storage_planning.md) for
the rule that logical connections do not imply buffers, and
[coverage_and_background_evaluation.md](./coverage_and_background_evaluation.md) for exact coverage/change
propagation, exact-range candidate completeness/versioning, reverse demand, and
batched tock semantics that lowering specializes.
