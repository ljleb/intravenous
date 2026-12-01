# Random-Access Port Data, Audio Value Types, And Input Contract Direction

> **2026-11-16 design supersession:** The intended windowed vs complete-buffer
> access and `computed`/`buffered` output realization contracts are defined by
> [Output Capabilities, Buffer Access, And Background Demand](./output_capabilities_and_background_demand.md). Historical whole-Region materialization and
> retention text is preserved in the [historical predecessor](./historical/output_ports_before_computed_buffered_2026-11-16.md). The
> checked-in implementation still follows the older buffer-only Region API.

_Status: normative port and storage direction. The active Front 3 source implements
the continuous node-facing contract through `ContinuousRegion<Value>`,
`WritableContinuousRegion<Value>`, `ContinuousCoverage<Value>`, and
`WritableContinuousCoverage<Value>`. It now implements the corresponding event
contract through `EventRegion`, `WritableEventRegion`, `EventCoverage`, and
`WritableEventCoverage`. The collaborator's last completed build and full run passed
all 641 tests. The subsequent migration, persisted-recording compatibility, generated
Region callback, and event-order corrections await collaborator compilation and test
execution._

Related documents:

- [Circular Global Timeline Indexing](./global_indexing.md)
- [Coverage, Random Access, And Background Evaluation](./coverage_and_background_evaluation.md)
- [Sequential Port Storage And Connection Planning](./sequential_port_storage_planning.md)
- [Graph JIT Direction](./graph_jit_direction.md)
- [DSP Execution And Storage Glossary](./dsp_execution_storage_glossary.md)
- [Node Interaction And Presentation Communication Direction](./node_interaction_and_presentation_communication_direction.md)

This direction has four goals:

1. make random-access audio data directly usable by algorithms that require
   contiguous buffers, without a page iterator or per-value accessor in the authored
   node API;
2. make the authored port configuration types express only valid contracts, while
   preserving the useful separation between input access, output production,
   retention, channel layout, and data kind;
3. extend continuous audio ports beyond scalar `iv::Sample` through the same style of
   closed registered type system already used for event and channel types, initially
   adding an FFT-block value type; and
4. make constructor-dependent value size and port pacing graph-resolved realization
   facts so GraphJit knows exact storage requirements before lowering.

## 1. Random-access sample data is Region or Coverage

A **Region** is one logical range with identity, element type and channel
layout. A **Coverage** is a list of zero or more Regions, including duplicates
and overlaps; `IndexCoverage` is their positional union. Logical Region
identity does **not** imply that the entire range is allocated or computed.

A `RegionInputConfig` consumes exactly one Region; a `CoverageInputConfig`
consumes the selected Region list. Both support a constrained content-access
capability:

- **Windowed access** exposes full logical Region metadata and only the
  explicitly prepared requested subranges. Each subrange may have a contiguous
  span, but the complete logical Region does not promise one pointer.
- **Complete-buffer access** exposes a contiguous pointer over every sample of
  each required Region, with the preparation and pinning completed before
  evaluation. This requires a compatible **buffered** output, or an explicit
  bounded materialization node. No computed output implicitly satisfies it.

A `RegionOutputConfig` publishes one logical Region; a
`CoverageOutputConfig` publishes an ordered list. Forward propagation
establishes logical Region structure and positional existence before value
production. Reverse propagation selects required input positions and
content windows. A small demand inside one huge Region may be computed
without allocating or initializing the whole Region. The runtime may
coalesce windows and reuse buffers when semantically sound, but never exposes
cached unrelated content to the callback. A selected Region keeps its
original full logical range and identity; a computed window is not a new
logical Region. The node-facing `coverage()` convenience remains the union
of selected **logical** Regions, not the smaller set of prepared windows.

For a Coverage of events, each logical Region retains its independent event
sequence, including empty Regions and equal-time event order. Overlapping
Regions do not alias each other's values. Output event capacity and complete
window semantics remain governed by the event port contract.

`OutputRealization::computed` supplies procedural values for requested
positions, potentially over the full global circle, with no proportionate
memory requirement. `OutputRealization::buffered` supplies an independently
addressable buffer-backed resource that can be prepared incrementally, and
can fulfill a whole-Region contiguous pointer requirement after explicit
complete preparation. These meanings are shared by Tick and Tock production.
No realization mode chooses cache lifetime. For exact compatibility, see
[Output Capabilities, Buffer Access, And Background Demand](./output_capabilities_and_background_demand.md).

## 2. Coverage regions may overlap

`Coverage` must stop requiring its Regions to be an exclusive/disjoint partition.
Overlap is valid and semantically meaningful.

For example, a Coverage may contain:

```text
Region A: [0, 100)
Region B: [50, 150)
```

without normalizing those Regions into disjoint pieces. A Coverage consumer receives
those Regions as separate contributions and is free to process them in that form.

Accordingly, `Coverage` is no longer adequately described as merely a canonical set
of covered positions. Region decomposition and multiplicity can matter because a
Sequential consumer combines overlapping contributions.

### Coverage ordering is an optional contract

A Coverage may additionally promise that its Regions are already sorted. Sorting is
not inherent to every Coverage because producers and consumers that do not need it
should not pay for it. **Whether a configured Coverage port is required/guaranteed to
be sorted is a realization property contributed through `constrain_ports()`, not a
fixed field of the static `constexpr` port schema.** The ordering constraint values are conceptually:

```cpp
enum class CoverageOrdering { unspecified, sorted };
```

The canonical sorted order is:

```text
primary:   lowest logical start index first
secondary: largest Region size first for equal starts
```

Equivalently, equal-start Regions are ordered by descending end position. Exact
duplicates need no stable relative order. Sortedness does **not** imply disjointness,
normalization, merging, or uniqueness: overlapping and duplicate Regions remain valid
contributions.

A single Region trivially satisfies a sorted-Coverage requirement. A consumer that
accepts unordered Coverage accepts either form. A consumer that requires sorted
Coverage may receive a naturally sorted producer directly; several individually
sorted fan-in producers can be combined with a k-way merge of Region descriptors
without copying their sample/audio backing. An unordered producer feeding a sorted
consumer requires descriptor sorting, but still does not require sample-value
materialization merely to establish order.

Ordering constraints must propagate through configured nodes as well as connections.
For example, a node that preserves descriptor order may constrain its output ordering
to equal the realized ordering of an input:

```cpp
void PreserveCoverageOrder::constrain_ports(
    ConstrainPortsContext<PreserveCoverageOrder>& ctx) const
{
    ctx.output<"out">().ordering() = ctx.input<"in">().ordering();
}
```

The input ordering can itself depend on the guarantees of the nodes connected to it,
and a downstream sorted requirement can therefore propagate transitively through an
arbitrary chain of order-preserving nodes. A node that intrinsically emits sorted
Coverage can anchor its output to `CoverageOrdering::sorted`; a node whose algorithm
requires sorted input can anchor the corresponding input requirement. The graph-wide
solver/planner joins these relations and inserts an ordering realization only where
the existing guarantees are insufficient. The exact constraint-lattice/proxy API is
left to the port-realization implementation, but sortedness must participate in the
same `constrain_ports()` solve as size, pace, history, and latency.

## 3. Sequential sample inputs define reduction semantics

A Sequential sample input is the place where multiple sample contributions are
collapsed into one ordered sample stream. Its config therefore owns both:

- the UI/default scalar metadata for the input; and
- the algebra used to combine fan-in and overlapping Coverage contributions.

The planned config shape is approximately:

```cpp
using SampleCombineValuesFn = Sample (*)(Sample, Sample);

struct SequentialSampleInputConfig {
    Sample default_value = 0.0;
    Sample min = -std::numeric_limits<Sample::storage>::infinity();
    Sample max = std::numeric_limits<Sample::storage>::infinity();

    Sample neutral_value = 0.0;
    SampleCombineValuesFn combine_values;
};
```

The field grouping is intentional:

```text
default_value
min
max

neutral_value
combine_values
```

Sequential input history is no longer part of this static `constexpr` access config.
History is a realization-dependent timing requirement contributed by
`constrain_ports()` after the configured node instance exists.

`default_value`, `min`, and `max` belong together and exist only on Sequential sample
inputs. They are presentation-relevant scalar metadata: the framework/default
presentation can use them to generate an appropriate parameter control without a
node-specific presentation definition.

`neutral_value` and `combine_values` also belong together. They define how the
Sequential input reduces multiple contributions.

The authored contract assumes:

```text
combine_values is associative
combine_values is commutative
neutral_value is its identity
```

For the usual additive audio input this is:

```text
neutral_value = 0
combine_values = addition
```

Other Sequential inputs may use multiplication or another operation satisfying the
same contract. Floating-point reassociation is allowed by the semantic contract;
bit-identical results across every legal reduction order are not implied.

### Fan-in and overlapping Coverage use the same combiner

The runtime does not need distinct semantics for:

- two connected producers contributing to one Sequential input; and
- two Regions in one producer Coverage overlapping the same requested position.

Both are sample contributions to the same Sequential input and are reduced with that
input's `combine_values` starting from `neutral_value`.

## 4. Coverage -> Sequential is bounded range rendering

A Coverage producer can directly feed a Sequential input. This conversion must not
materialize the Coverage's entire sparse logical extent.

For each bounded Sequential block/window requested by the consumer:

1. create/use only that bounded destination window;
2. initialize it to the input's `neutral_value`;
3. find every Region contribution intersecting that requested window;
4. combine the intersecting samples into the destination using `combine_values`;
5. leave positions with no contribution at `neutral_value`.

Thus overlapping Regions are combined rather than concatenated, and large gaps cost
no proportional sample storage.

For example, clips at `[0s,2s)` and `[4h,4h+1s)` do not imply a four-hour neutral-valued
buffer. A Sequential consumer may materialize only its current block or a bounded
prefetch window.

Background evaluation may choose to prepare perhaps dozens or hundreds of Sequential
blocks in advance so `tock*()` work is invoked less frequently when profitable. That
is a scheduling/cache choice. It does not change the semantic rule that storage is
bounded by the requested Sequential window rather than by the sparse Coverage hull.

## 5. Region/Coverage compatibility is asymmetric

The logical Region/Coverage shape compatibility does not depend on current
materialization or a temporary one-Region Coverage result:

| Output shape | Region input | Coverage input | Sequential input |
| --- | --- | --- | --- |
| Region | yes, if content-access capability is satisfied | yes, as one Region | yes, with bounded preparation |
| Coverage | **no** | yes, preserving all Regions | yes, with bounded reduction |
| Sequential/buffered recording | **no** | yes, via published recorded Coverage | yes |
| Sequential/computed | **no** | only through valid replay/addressable conversion | yes |

For a Region input that requires a complete contiguous pointer, only an
appropriate **buffered** Region output qualifies directly. A windowed input
may use computed or buffered Region data, subject to replay/availability.
An explicit materialization node is required for computed-to-buffered
conversion or for constructing a Region from a Coverage. A recorded
Sequential/buffered source is historical Coverage-shaped even when the
published recorded range currently happens to be contiguous. Neither
`persisted` naming nor incidental cache state changes this compatibility.

## 6. Continuous port values use a closed registered type system

Continuous ports should not be permanently hard-wired to `iv::Sample`. The
application should use the same closed-registry/plugin pattern already used for event
types and channel types: adding a supported transported value type adds one deliberate
registry case together with its storage semantics and any deliberately supported
conversion semantics.

The initial extension remains deliberately narrow:

```text
Sample
FractionalGlobalIndex
FFTBlock
```

The registry has one canonical declaration list. Each declaration contains the C++
value type, stable runtime identity, diagnostic name, fixed rank and channel
capability. That one declaration generates the runtime ID, compile-time trait,
runtime descriptor and value-type-domain membership. Adding a continuous value type
must not require editing an enum, a descriptor array, a trait specialization and
consumer switches separately. Consumers select behavior through the generated
descriptor or through a type-owned storage/port policy; they do not switch on known
value-type enumerators.

Storage and port behavior that differs by value type belongs to the same extension as
new declarations or specializations owned by that type. A type extension may therefore
add its own storage and authored-access declarations, but it must not modify an existing
storage dispatcher merely to teach it another enumerator. Missing required behavior is
a compile-time or realization-time error at the registry boundary, not a fallback to
`Sample` behavior.

Each extension names one trivially copyable storage-element type, its alignment, valid
resolved dimensions, channel/audio capability, and—where audio-capable—the sample
support represented by one transported value. Generic realization code consumes those
extension-owned facts through the generated descriptor. It does not inspect a known
value-type enumerator. For the preliminary types, `Sample` stores `Sample`,
`FractionalGlobalIndex` stores `FractionalGlobalIndex`, and `FFTBlock` stores a
resolved-length array of `FFTBin`.

`FractionalGlobalIndex` is the scalar Q64.64 coordinate of the circular global
sample-index domain. It addresses multirate execution and continuous storage, and may
also be transported as ordinary graph data naming a coordinate. Its representation
retains the full integer global-index width and adds 64 fractional bits, so fractional
positions do not sacrifice the existing global-index range. `GlobalIndex` remains the
compact integer-coordinate subtype used where fractional positions are impossible.

Image/video values are explicitly deferred. They should not force premature answers
about image pacing, pixel layouts, channel semantics, or GraphJit video-kernel
optimization while the audio system is still being completed. `FractionalGlobalIndex` is not an
audio amplitude type, but it belongs in the same transported-value registry because it
uses the same port/storage/lowering machinery.

### Implicit conversions on wires

_Accepted design, 2026-11-28._

Each required continuous port resolves to one registered value type for the instance.
All wires on that port use that resolved type at the port boundary. Resolve port
declarations, constructor anchors, and node-authored type equalities first. Then
use those domains to identify every wire that can match directly. Require all
such matches together. If they conflict, report ambiguity and identify the
conflicting ports. Wire order, the number of matching wires, and the availability
of conversions have no bearing on which type is inferred. A required port with
multiple remaining types is also ambiguous.

For example, an output that offers `Sample` and `FractionalGlobalIndex` can
resolve to `Sample` when it feeds a `Sample` input. If it also feeds a fixed
`FractionalGlobalIndex` input, report ambiguity. The same rule applies when an
input with both alternatives receives from two sources with different fixed
types. An author can pin a type or insert an explicit converter to resolve the
conflict.

After type resolution, a mismatched wire requires a conversion for its ordered
pair and permission from the destination. Closed continuous value type extensions
own the declarations and implementations of conversions, including their numeric
semantics. There is at most one implicit conversion per ordered pair. Implicit
conversion neither chains through a third type nor changes the wire's timing or
coverage. Convert covered values before destination composition and fallback.
A public Sequential module input still supplies its covered fallback in a gap
after conversion. See [Sequential module-input coverage](./automation_and_background_migration_plan.md#coverage-after-sequential-module-input-resolution-selected).
A semantic transform such as a waveform to an FFT spectrum remains a DSP node.

The first conversion is `Sample` to `FractionalGlobalIndex`. Resampler Position
inputs accept it as an absolute coordinate measured in project samples. The
conversion retains the fraction representable in Q64.64, wraps finite coordinates
on the global index circle, and maps non-finite values to coordinate zero. An
explicit converter for the same pair uses the same operation.

[Earlier design](historical/continuous_value_type_matching_before_wire_conversions_2026-11-28.md)

Sparse isolated values do not require a fourth continuous-data representation. If a
node needs sparse sample/value occurrences, define an event type carrying the value
and use the existing event-time/index semantics.

Procedural/randomly addressable computation likewise does not require another access
form. The existing constrained replayable-Tick mechanism is the current way to
recompute eligible Tick producers for arbitrary requested coverage. A possible
future `tack()`/`tack_block()` split may make replayability explicit, but it is not the
current direction.

### Type-owned observation operations (planned)

Registered continuous value types explicitly opt into a finite set of
observation operations meaningful for their value/shape. Event types provide
their own compatible operation set; the two type registries need not merge,
but clients see one capability model. Reusable generic templates can implement
common operations while the type extension supplies shape-specific behavior.
No universal `Sample`/`FFTBlock` visualization switch belongs in GraphJit.

The registered operation describes its result/quality semantics, parameter
schema, and source-form eligibility. Resolved Tick ephemeral, Tock ephemeral,
and persisted output forms use different capture/query backends. `Sample` may
support latest/level/waveform alternatives; event types may support exact
bounded events or explicitly lossy activity/density projections. Sparse and
exact-envelope waveforms are not silently interchangeable. No observation
operation changes authored retention, port storage semantics, or connections.

The authoritative observation module, Vue interest, window-query, and batching
contracts are in
[Vue Output Observation And Query Direction](./vue_output_observation_direction.md).

### Type-dependent `size()` is a realization fact

Each registered continuous value type has a fixed rank known from its type definition,
but its concrete dimensions may be realization-dependent. Call this property simply
**size** rather than introducing a universal `format` object.

For the initial types:

```text
Sample
    scalar; no dynamic dimensions

FractionalGlobalIndex
    scalar; no dynamic dimensions

FFTBlock
    rank 1
    size = number of frequency-domain values in one block
```

### `FFTBlock` has a canonical library-neutral bin representation

One frequency-domain value in an `FFTBlock` is a complex bin. Its canonical C++
element type is:

```cpp
using FFTBin = std::complex<Sample::storage>;
```

Consequently, `FFTBlock::size()` counts complex bins. It does not count underlying
real scalars, a transform library's work-buffer elements, or a configured time-domain
transform length. The preliminary canonical layout represents a real-valued
time-domain transform as the complete nonredundant half-spectrum: exactly `N / 2 + 1`
explicit `FFTBin` values, including DC and Nyquist, for even transform length `N`.
Accordingly:

```text
time-domain transform length = 2 * (FFTBlock::size() - 1)
```

A 1024-sample transform therefore has `FFTBlock::size() == 513` and occupies 1026
`Sample::storage` scalars. The mathematically-zero imaginary components of DC and
Nyquist remain present. They are ordinary homogeneous `FFTBin` elements, not endpoint
fields with a special packed interpretation.

`std::complex<Sample::storage>` is deliberate rather than incidental ABI leakage from
one FFT implementation. The C++ complex-number contract guarantees a trivially
copyable value and array-oriented access to consecutive real/imaginary scalar pairs.
That gives graph storage one stable interleaved-complex representation which can be
passed directly to libraries whose public contract accepts the same representation,
and can be adapted without inspecting private library objects when a C API names an
equivalent complex type.

The canonical representation is not required to match every FFT library's native
working layout. Split-complex planes, packed real-transform arrays, library-internal
unordered spectra, padding, and scratch space are realization details at the FFT node,
not alternate meanings of `FFTBlock`. Those representations must not cross an
ordinary port connection, enter persisted Region/Coverage data, or become a runtime
layout tag carried by each value.

An FFT implementation selected for a compiled node realization must describe the
requirements relevant to direct use of graph storage:

- the native input and output layout of the transform;
- the required address alignment and any required padding;
- whether the operation is in-place or out-of-place and whether it destroys input;
- the amount and lifetime of auxiliary scratch storage; and
- the transform's scaling/normalization convention.

GraphJit may let that implementation consume or produce an `FFTBlock` in place only
when the canonical bin layout, resolved bin count, alignment, capacity, lifetime, and
mutation rules all satisfy the implementation's documented contract. Exact
`std::complex<Sample::storage>` APIs are the straightforward direct case. A
scalar-interleaved API may also be direct when its contract matches the C++
array-oriented representation. A split-complex API may be direct when it accepts the
corresponding strided view; otherwise it requires a split-plane materialization.
Packed or unordered real-transform formats—including the common 1024-scalar packed
representation of a 1024-sample real transform—require canonicalization before the
value is published to the graph.

When direct use is not legal, the compiled realization owns pre-sized transient
scratch and any required conversion operation. This is not an audio-thread fallback:
the transform plan, alignment, storage extent, and conversion path are chosen before
activation, and execution performs no dynamic allocation. The planner may co-locate
or reuse scratch with destination storage when ordinary alias, lifetime, and mutation
analysis proves that safe, but the node-facing `FFTBlock` view exposes only its
logical complex bins.

Backend-specific normalization is handled by the explicit transform node and its
owning IV package so that changing the chosen library does not change the graph value's
numerical meaning. A continuous-value extension does not own or select an FFT backend.
Likewise, direct compatibility must come from a C++ or library guarantee; equal
`sizeof` and `alignof` values alone do not authorize reinterpretation. This keeps
library interoperability and zero-copy execution available without making JUCE,
FFTW, vDSP, PFFFT, or any other backend's scratch representation part of the graph
type system.

Forward and inverse FFTs are explicit nodes. Core does not insert a transform because
a connection crosses between `Sample` and `FFTBlock`, and the `FFTBlock` extension
does not link an implementation library. An FFT node's IV package alone owns its
backend include files, native library dependency, plans, scratch and conversions.

Do not generate a distinct C++/registry type for every FFT size. `FFTBlock` remains
one registered value type; a particular 1024-sample real-transform realization
resolves `size() == 513`. The type implementation/GraphJit may still specialize kernels for a
finite set of useful FFT sizes internally without making those specializations part
of port type identity.

The resolved size must be known **before** GraphJit chooses transient stack backing,
aliases representations, or promotes large values to fixed persistent realtime
storage. A graph revision with an unresolved or contradictory required size fails
before lowering rather than falling back to audio-thread dynamic allocation.

### Static port shape and instance-dependent constraints stay separate

`inputs()` and `outputs()` remain `static constexpr`. They define the stable authored
interface shape that lets the framework instantiate concrete specialized context
classes for `tick*()`, `tock*()`, declaration, and port-constraint callbacks. A port
schema may declare either one registered value type or a **closed finite set** of
supported value types. The set is static even when the realized member is not.

Node callbacks therefore remain concrete functions, not `auto&` function templates.
The planned scalar/batch callback forms remain concrete as well: batch callbacks use
typed range contexts such as `TickBlockBatchContext<Node>` and
`TockCoverageBatchContext<Node>`, with trait-generated scalar/batch adapters defined in
[Batched Node Callback Direction](./batched_node_callbacks_direction.md).

A configured node instance may additionally define:

```cpp
void constrain_ports(ConstrainPortsContext<MyNode>& ctx) const;
```

This phase contributes constraints over the statically known ports without changing
port count, names, each port's declared finite value-type set, or callback context
shape. In addition to size/pace/history/latency/order constraints, a multi-type port
has a value-type constraint variable whose domain is exactly its declared set.

Direct connectivity equates source and target value type. Two ports whose declared
sets overlap can therefore propagate a selected type through graph connectivity. A
node can relate several of its own ports in `constrain_ports()` in the same way:

```cpp
ctx.equal(
    ctx.input<"in">().value_type(),
    ctx.output<"out">().value_type());
```

An instance may also anchor one alternative from configuration. These finite domains
and authored equalities determine which wire matches can participate in the
[implicit conversion rules](#implicit-conversions-on-wires).

For example, an FFT node may anchor the size selected by its constructor:

```cpp
void FFT::constrain_ports(ConstrainPortsContext<FFT>& ctx) const
{
    ctx.output<"spectrum">().size() = fft_size_;
}
```

A size-preserving spectral processor does not need the FFT size repeated in its
constructor:

```cpp
void SpectralGain::constrain_ports(
    ConstrainPortsContext<SpectralGain>& ctx) const
{
    ctx.output<"out">().size() = ctx.input<"in">().size();
}
```

For the common two-sided case, the constraint proxies returned by `size()`, `pace()`,
`history()`, and `latency()` support assignment as equality shorthand. Assignment adds
a constraint; it does not mutate an already-resolved port value. `ctx.equal(...)` remains
the clearer primitive for N-way equality and accepts constraint variables and constants.
A node with two inputs and two outputs can express one equivalence class directly:

```cpp
ctx.equal(
    ctx.input<"a">().size(),
    ctx.input<"b">().size(),
    ctx.output<"x">().size(),
    ctx.output<"y">().size(),
    fft_size_);
```

If one call contains different constants, the constraint context can reject it
immediately. Contradictions that only become visible after graph connections and
other nodes' constraints are joined are graph-compilation errors. The initial solver
may be mostly equality classes plus constants; the mechanism deliberately leaves
room for registered type-specific constraints later when a real use case requires
them.

After the graph-wide solve, `declare()` observes concrete resolved sizes through its
specialized context, for example:

```cpp
auto const fft_size = ctx.input<"in">().size();
ctx.local_array<&State::scratch>(fft_size);
```

`declare()` consumes the solved result; it should not both create an unresolved size
relationship and depend on that same relationship having already been solved.

### Multi-type buffer access is explicit and specializes away

A port that declares exactly one value type keeps the ordinary concrete typed buffer
API. It should not acquire a variant-like interface merely because some other ports
support alternatives.

A port whose static schema declares more than one value type instead exposes explicit
type discrimination and typed access for only those declared alternatives, for
example:

```cpp
auto out = ctx.output<"out">();

if (out.is<iv::Sample>()) {
    auto samples = out.as<iv::Sample>();
    // ...
} else {
    auto positions = out.as<iv::FractionalGlobalIndex>();
    // ...
}
```

`is<T>()` / `as<T>()` are available only on a multi-type port, and only for `T` in
that port's declared finite set. By storage planning and LLVM lowering, however, every
realized port has exactly one selected concrete type. GraphJit makes that selection a
static constant in the generated realization so ordinary constant propagation and
dead-code elimination remove the unused authored branches. There is no per-value or
per-callback runtime variant dispatch requirement, and storage planning never allocates
an abstract union buffer: it sees the selected type's concrete element size, alignment,
rank and other storage semantics.

The same `constrain_ports()` phase also contributes exact per-port `pace()`,
Sequential-input `history()`, Tick-output `latency()`, and Coverage `ordering()`
constraints. These are realization facts rather than static port-schema fields.
Ordering may be anchored locally or related to another port so that sortedness can
propagate transitively through graph connections and order-preserving nodes. For an
overlap FFT configured
with transform size `N` and hop `H`, a complete-window implementation may constrain
`input.history() = N - H`; if it does not emit a zero-padded startup frame, it may also
constrain a positive output latency so the first authored FFT block can be finalized by
a later invocation. Dyadic pace resolution, audio sample-rate basis, `tick()` legality,
and per-port `tick_block()` sizes are specified in
[Graph JIT Direction](./graph_jit_direction.md#planned-value-type-port-size-pace-history-latency-and-coverage-ordering-constraint-analysis)
and [Sequential Port Storage And Connection Planning](./sequential_port_storage_planning.md#planned-pace-aware-tick_block-contract).

### `FractionalGlobalIndex` enables explicit coordinate sampling without changing pace

`FractionalGlobalIndex` values make fractional/random source addressing ordinary graph data.
A canonical resampler shape is:

```text
positions : Sequential FractionalGlobalIndex
source    : Random Access Sample
output    : Tick/ephemeral Sample
```

For each output position, the node samples `source` at the corresponding fractional
`FractionalGlobalIndex`, using the node's explicitly defined interpolation and out-of-coverage
policy. The position stream may increase, decrease, repeat, jump or otherwise warp
time. A rate/BPM signal can therefore feed an integral-like node that produces
`FractionalGlobalIndex`; negative rate naturally produces decreasing coordinates. Stutters,
scrubbing, variable-speed playback and granular/time-warping structures can be built
from the same coordinate interface.

This does not redefine port `pace()`. Pace still states an exact transport-rate
relationship and performs no resampling. `FractionalGlobalIndex` is instead a value whose
meaning is a coordinate used by nodes that explicitly choose to sample another input.

#### Complete-buffer Tick resampling

`Linear Resampler` and `Stereo Linear Resampler` take a Sequential
`FractionalGlobalIndex` on `position` and `Coverage<Sample>` on `source`.
GraphJit selects complete-buffer access when their preparation lead is zero. `position` and `out` have
equal pace. The interpolator selects its two taps on the resolved sample grid of
`source`. `Transport Position` emits the exact invocation coordinate at its
resolved pace. An authored Tick node can generate any coordinate sequence through
the same port.
[Earlier project-rate constraints](./historical/tick_resampler_first_proposal_2026-11-26.md)

`prepared_window_at(index)` on a continuous Random Access input returns a
borrowed typed window from the first logical Region containing `index`, if
that Region has a prepared value there. Use the input's `coverage()` to
distinguish an uncovered position from a covered position whose value is still
unprepared. Use `regions()` and explicit Region selection when an algorithm
needs a different interpretation of overlapping Regions.

The builtin resamplers use linear interpolation. Each uncovered tap supplies
zero. A coordinate on the source sample grid reads one tap. An uncovered position
input produces silence. The resampler takes the source coordinate directly from
`position`, with no offset based on output time. `GlobalIndex` arithmetic
supplies the next tap across either integer representation seam. The complete-buffer
view is ready before the callback, so the resamplers add zero output latency. A `buffered` declaration
alone does not make a new write immediately available. These nodes read the
selected published version, including for a recorded source.

GraphJit can replay the same callback in the background when it can reproduce
the `position` stream and bind the complete `source` buffer. Replay currently
requires project-rate `position` and `out`. The source sample grid is independent.

#### Live resampling from computed sources

`Linear Resampler` and `Stereo Linear Resampler` take no preparation argument.
GraphJit follows the authored source routes through module boundaries. It
chooses zero project samples when the source is unconnected or all producers
are buffered. If any producer is computed, it chooses one compiled realtime
root block in project samples. Deferred Tick currently requires project-rate
`position` and `out`.

GraphJit gets the `source` sample grid from the connected producers.
For example, a buffer at twice the project rate supplies two source samples
per project sample while `position` and `out` can stay at project rate.
See [the port pace rules](graph_jit_direction.md) and the
[earlier constructor-based proposal](historical/tick_resampler_first_proposal_2026-11-26.md).

In `constrain_ports()`, the node gets a constraint value from
`ctx.input<"source">().preparation_lead()`. It assigns that value to the
Sequential history of `position` and the finalization latency of `out`.
GraphJit resolves all three before it plans storage and initializes Tick.
Both modes run the same callback. With a zero lead, it reads the published
buffer directly. With a positive lead, it submits requests for a later call.

An algorithm can add a nonnegative sample count to the lead constraint. For
example, on a project-rate `position` port, `history() = lead + 2` retains two
more positions before the position associated with a due request. The extra
history has no effect on the request deadline.

`ctx.request_input<"source">()` submits exact tap positions. It returns
due requests and a view of their prepared values and coverage. An empty
due list means there is no result to consume. A due request with no taps
means the earlier position was uncovered. A request with taps can still
resolve to a gap in the source. A covered tap that misses the deadline
prevents the foreground callback from running.

Replay prepares due taps off the audio thread and runs the same callback
through the last position needed to finalize the selected output. It drops
requests whose deadlines fall beyond that position. Foreground requests
keep their original source coordinates when playback seeks.
[Earlier resampler designs](./historical/tick_resampler_first_proposal_2026-11-26.md)

Curve authoring should likewise keep curve definition separate from evaluated value
representation. One curve clip/event representation may be sampled/evaluated into
either `Sample` or `FractionalGlobalIndex`. That can initially be exposed through separate
concrete evaluator nodes hidden behind one module/presentation choice, or through one
evaluator whose output declares `{Sample, FractionalGlobalIndex}` and resolves its selected type
from graph constraints. The curve editing/clip machinery itself need not be duplicated
solely because the eventual dense value type differs.

### FFT blocks keep the existing audio channel model

`ChannelTypeId` remains meaningful for both scalar sample streams and FFT-block
streams. The project does not need to make channel layout a universal property of all
future registered value types merely to support FFT data.

A stereo FFT is naturally represented as one planar FFT block per channel. GraphBuilder
may continue using its existing channel-type tiling machinery, so ordinary tiled
spectral nodes operate as one concrete channel member per tile. No alternate
frequency-interleaved FFT representation is required for the initial design.

Existing channel conversions remain aliasing or linear operations applied over the
FFT values/bins. In particular, averaging two FFT blocks is equivalent to FFT of the
averaged time-domain samples, apart from floating-point reassociation details. This
preserves room for GraphJit to move/fuse legal linear channel operations around FFT
boundaries when profitable without changing authored semantics.

Tiling is itself an explicit value-type constraint. Every continuous port duplicated
by a tiled node or tiled subgraph must resolve to a registered audio-capable value
type. For example, tiling intersects `{Sample, FractionalGlobalIndex}` with the
audio-capable domain and therefore selects `Sample`; tiling
`{Sample, FFTBlock}` leaves both alternatives for other graph constraints to resolve.
An empty intersection is diagnosed at realization. Event ports remain outside this
continuous-value constraint.

A scalar control shared by every tile is not a tiled port. It belongs outside the
tiled leaf and must be connected through an explicit shared/broadcast structure. This
keeps `FractionalGlobalIndex` scalar and prevents channel duplication or channel
conversion from becoming an accidental property of scalar coordinate values.

## 7. Authored continuous port configs are typed and toolable

`Node::inputs()` and `Node::outputs()` return heterogeneous tuples of concrete port
configuration types. Node authors declare registered continuous value types as
template arguments to concise `input<Types...>()` and `output<Types...>()` helpers.
Type erasure begins during reflection, after the authored declarations have been
statically validated; it is not present in a leaf node's declaration.

Access, production, and retention choices must be scoped so ordinary C++ completion
shows the legal values at each argument position. The API must not add unqualified
global objects named `sequential`, `region`, `coverage`, `tick`, `ephemeral`, or
`persisted`.

The intended spelling is:

```cpp
static constexpr auto inputs()
{
    return std::tuple{
        input<Sample>(
            "gain",
            InputAccess::sequential,
            {
                .default_value = 1.0f,
                .min = 0.0f,
                .max = 2.0f,
                .neutral_value = 0.0f,
            }),

        input<FractionalGlobalIndex>(
            "position",
            InputAccess::sequential,
            {.default_value = {}}),

        input<FFTBlock>(
            "spectrum",
            InputAccess::region),
    };
}

static constexpr auto outputs()
{
    return std::tuple{
        output<Sample>(
            "audio",
            OutputProduction::tick),

        output<FFTBlock>(
            "spectrum",
            OutputProduction::region,
            OutputRetention::persisted),
    };
}
```

`OutputRetention` is an ordinary scoped enum because retention is an independent data
axis and does not choose the C++ type of the output declaration:

```cpp
enum class OutputRetention {
    ephemeral,
    persisted,
};
```

Input access and output production do choose different concrete declaration types. A
normal enum value passed as a function argument cannot select a function's return
type. They are therefore scoped, enum-like typed tokens rather than unscoped globals:

```cpp
struct InputAccess {
    struct Sequential {};
    struct Region {};
    struct Coverage {};

    inline static constexpr Sequential sequential {};
    inline static constexpr Region region {};
    inline static constexpr Coverage coverage {};
};

struct OutputProduction {
    struct Tick {};
    struct Region {};
    struct Coverage {};

    inline static constexpr Tick tick {};
    inline static constexpr Region region {};
    inline static constexpr Coverage coverage {};
};
```

The distinct token types select distinct authored config types:

```text
SequentialInputConfig<Types...>
RegionInputConfig<Types...>
CoverageInputConfig<Types...>

TickOutputConfig<Types...>
RegionOutputConfig<Types...>
CoverageOutputConfig<Types...>
```

Consequently, Sequential-only options cannot appear on Region or Coverage inputs, and
Tick-only semantics cannot appear on Region or Coverage outputs. There is no authored
runtime `kind x access x production` variant. Event declarations remain separate
typed configurations and do not acquire continuous-value-only fields for symmetry.

The helper's template arguments determine the option types, so callers use designated
initializers without spelling framework-internal `*_options` type names. Each
registered continuous value extension defines the exact options meaningful for that
type. `default_value`, `min`, and `max` are scalar presentation metadata and are legal
only for rank-zero element types. A rank-zero type exposes only the meaningful subset:
`Sample` supports all three, while circular `FractionalGlobalIndex` supports a default
but no context-free minimum or maximum. Any type with a nonzero-dimensional `size()`
exposes none of these fields. Attempting to initialize an unsupported field is a
compile-time error.

A multi-type port lists one option initializer per configured type in the same order
as the adjacent template argument list. Omitting all option initializers selects every
extension's defaults:

```cpp
input<Sample, FractionalGlobalIndex>(
    "value",
    InputAccess::sequential,
    {.default_value = 0.0f, .min = -1.0f, .max = 1.0f},
    {.default_value = {}})

input<Sample, FractionalGlobalIndex>(
    "value",
    InputAccess::sequential)
```

Reflection visits these concrete tuple elements and produces the homogeneous,
type-erased configured-graph representation used by dynamic graph construction,
archives, RPC, and GraphJit. The configured graph records stable registered type
identities and the selected access/production semantics; it does not force the
authored declaration back into the invalid cross-product representation.

A configured Tick node contributes its required output `history()` and `latency()` in
`constrain_ports()`. A configured Sequential consumer similarly contributes its
history requirement there. This allows constructor values and graph-resolved port
sizes and paces to determine temporal windows without changing the static callback
shape.

`CoverageOrdering` remains a configured-realization constraint rather than a static
field of the authored config. A Coverage input may constrain the ordering it requires,
a Coverage producer may constrain the ordering it guarantees, and an
ordering-preserving node may relate the two in `constrain_ports()`.

## 8. Sequential reduction is configurable per input

Every registered continuous value extension, regardless of rank, supplies a default
Sequential neutral value or neutral-initialization operation and a default
`combine_values` operation.
Those defaults make ordinary additive inputs concise. They do not fix every input to
addition. Each authored Sequential input can override both parts of its reduction
algebra.

For a scalar `Sample` input, the intended syntax is:

```cpp
input<Sample>(
    "gain_product",
    InputAccess::sequential,
    {
        .neutral_value = 1.0f,
        .combine_values = &multiply_samples,
    })
```

The authored contract remains:

```text
combine_values is associative
combine_values is commutative
neutral_value is its identity
```

The operation belongs to the individual Sequential input because fan-in meaning is
operation-dependent. The continuous value extension owns the typed option and
executable representations. It must not force every logical value type into the
scalar `Sample(Sample, Sample)` shape.

For a dynamically sized logical value such as `FFTBlock`, the static declaration
cannot contain a scalar-style default or a complete resolved-size neutral block. Its
extension instead types `neutral_value` as a non-owning initializer operation over one
resolved logical block and `combine_values` as an operation over two resolved logical
blocks. Realization supplies the resolved bin count before neutral initialization, and
the initializer is invoked once for each logical value in the destination storage.
This permits a neutral block to depend on its resolved size and bin position. It is not
restricted to one repeated bin value. The authored field names retain their semantic
meaning while the extension supplies their valid types and lowering behavior. The
superseded uniform-bin interpretation is preserved in
[historical documentation](./historical/fft_uniform_neutral_fill.md).

The materialized executable configuration contains only the trivially copyable values
and ordinary function/operation references needed by generated runtime/JIT code. It
does not store `std::function` or another owning, runtime-erased callable. A configured
combiner target is compiled into the node/package LLVM module and relocated normally.
Whole-graph LLVM can specialize, desymbolicize, or inline a statically known operation.

Frontend/reflection metadata does not need to serialize or expose executable function
pointers. It records the presentation and value metadata that is semantically useful
outside the generated DSP module. Both the dynamically sized neutral initializer and
the block combiner remain executable behavior in the compiled node implementation.
Their configured metadata alternative is therefore stateless.

## 9. Buffer realization is distinct from logical Region shape

The authored API must not expose a page store or demand that the whole logical
Region be physically contiguous unless a node explicitly declares
complete-buffer access. A windowed input can obtain contiguous **windows**;
a buffered Region input can obtain one complete contiguous Region once
prepared and pinned. The output's `computed`/`buffered` property selects its
connection capability, **not** eviction policy or a fixed storage geometry.

The background executor selects a shared buffered-data storage backend for
both realtime-recorded and Tock-produced `buffered` outputs. Eligible finite
Regions may use sparse Linux symbolic mappings: later page-aligned requests
populate final buffer offsets without copying previously completed unchanged
pages. The choice is constrained by configurable per-view and aggregate
virtual-address reservation limits, a separate process-wide VMA/fragmentation
budget, physical backing/reclamation budgets and prepared realtime residency.
Physically consecutive page runs should be mapped in runs rather than one
VMA per page; scattered replacements, pinned snapshots and other process
mappings still consume kernel VMA headroom. Obsolete backing may be recycled
only after all snapshot/read pins and authoritative-data obligations permit it;
exceeding a mapping limit selects windowed/segmented storage where that
satisfies the declared input access capability. A complete-buffer consumer
must receive a genuinely contiguous, prepared and pinned Region or an explicit
resource failure, never a window masquerading as a whole pointer. See
[Output Capabilities, Buffer Access, And Background Demand](./output_capabilities_and_background_demand.md), §8.

A Tock-produced full-circle `computed` Region requires no full-circle
allocation; a Sequential consumer requires only prepared rolling windows.
A `buffered` source can similarly remain partially uncomputed and discard
recoverable cached data when unused. Sparse mappings, ring buffers, file
backing, copy-on-write and recomputation are executor choices, not additional
output flags or imposed Region geometry.
The current `PersistedDataStore`, `PersistedSampleRegion`,
`PersistedEventChunk` and page-index implementations remain source-state
records to migrate, not a normative requirement for authored port shapes.

## 10. Region count is evaluation data, not realtime layout data

The number of Regions in a Coverage is not assumed to be available during
`declare()` and should not become a `NodeLayout` sizing input merely to support
background processing.

Connectivity/fan-in arity may be a realization fact and can legitimately affect
packed realtime `State`. Region decomposition depends on evaluated/random-access
contents and belongs to background work.

If a Tock node needs one background object per Region, its separately owned
background `State` can dynamically resize during the appropriate `tock*()` callback:

```text
coverage/content changes
    -> tock*() observes the new Region set
    -> Tock State resizes/rebuilds acceleration data
```

This does not change `NodeLayout` or force `NodeStorage` replacement.

## 11. Current source boundary

The active Front 3 source carries logical Region lists through propagation, storage
selection, background evaluation, persisted publication, and Tick random-access
materialization. `ContinuousRegionStorageView` is the reflected non-owning record.
The four typed facades named in the status expose that record to node code.

For a Random Access continuous input, `build_background_storage_plan()` keeps direct
sample routes only when one source view already has the input port's complete channel
layout. A connection that needs channel tiling, permutation, or conversion uses a
`SampleMaterializationPlan` with the target layout. The callback therefore receives a
complete Region buffer, not unrelated mono buffers that only cover the same logical
positions.

`BackgroundConnectionPlan::sample_projections` retains the semantic contribution
boundaries created when configured sample connections normalize into one target-port
connection. Source channels inside one `SampleProjectionPlan` form one complete value,
so their Region ranges intersect. Different `SampleProjectionPlan` records remain
different Region contributions. Their ranges do not intersect with each other merely
because storage planning normalized them into one connection.

A `RegionInputConfig` accepts at most one such `SampleProjectionPlan`. More than one
projection creates more than one logical contribution, even if every source output is
a Region output or the ranges are equal. `populate_background_topology()` rejects that
connection before runtime storage planning.

When a consumer requests sorted Coverage, the runtime uses stable sorting. The
canonical key orders Region begins in signed order and orders equal begins by larger
extent first. Exact duplicate ranges retain their producer order.

The authored forward-propagation facade uses one typed name. A Region output accepts
`output.publish(GlobalIndexRange)`. A Coverage output accepts
`output.publish(span<GlobalIndexRange const>)`. The overload is selected statically by
the output's `OutputProduction`. This API is the same for continuous and event ports.
The reflected `OutputCoverageChange` record retains separate internal function
pointers for generated execution, but node code cannot select positional publication
for an authored Region or Coverage output.

`IndexCoverage` remains the positional union for demand and invalidation. It does not
replace either continuous or event logical Region lists. `PersistedSampleRegion` and
`PersistedEventChunk` remain owning runtime records and do not become node-facing port
types.

`BackgroundStorageRealization::seal()` validates externally supplied continuous
storage against the full planned `ChannelLayout` and `ContinuousValueStorageGeometry`.
It also derives coverage from the supplied `ContinuousRegionStorageView` list and
requires that list to cover every selected position. A summary `IndexCoverage` cannot
claim positions that have no matching Region buffer.

`BackgroundCoverageState::Migration::commit()` reconstructs a changed continuous
input with the same route and projection rules as
`BackgroundPropagationWorkspace`. Its `InputCoverageChangeRequest` carries the
current logical Region list as well as the positional union. A stable-input rewire
therefore cannot erase Region decomposition before the reconciliation callback.

`TickMaterializedSampleInput` and `TickMaterializedEventInput` carry-forward also
retain complete logical Regions.
For a previous `TickMaterializedSampleRegion`, any intersecting demand retains the
whole Region only when changed coverage does not touch it. A touched Region is
recomputed. The runtime does not keep a positional prefix or suffix of that Region.
Produced and retained records are placed by an explicit current materialized-record
order. The current Sequential Tick-input path builds it from its positional produced
and retained request windows in signed-canonical order. The lower-level carry-forward
operation can also preserve an explicitly supplied nonadjacent order such as
`[recomputed A, retained C, recomputed B]` for continuous and event records.

Before reverse propagation, `BackgroundPropagationWorkspace::require_output()`
widens a requirement on an authored Region/Coverage output to every complete logical
Region it intersects. The closure applies to continuous and event ports. This makes
the Region list received by the reverse callback agree with the complete Region
buffers later selected for the evaluation callback. It does not widen a replayed
Tick output: Tick coverage is positional rather than a logical Region list.

`BackgroundCoverageState::prepare_migration_from()` transfers an output Region list
only when the stable port retains the same `OutputProductionKind`. This check applies
to event outputs as well as continuous outputs. A `BackgroundEventReadView` or
`BackgroundEventWriteView` with nonempty coverage must describe that coverage with
its Region list and provide the corresponding per-Region callback.

Contextual replay is deliberately different at this internal boundary. A replayed
Tick output still publishes positional `IndexCoverage` through
`OutputCoverageChange::publish_coverage()`. The typed authored facade does not expose
that operation to a Region or Coverage output. Its storage selection uses only the
requested replay ranges. If the Tick output is persisted, staging applies each
selected record through `PersistedDataStore::Candidate::overwrite()` so a partial
replay can split an older positional record without changing the authored
Region/Coverage replacement rules.

Event Regions are anonymous and interchangeable unless their position in the current
list matters to the node. List position is preserved through one propagation,
evaluation, persistence, and Tick-materialization path, but it is not a stable
cross-evaluation identifier. Explicit optional identifiers, dynamically created
identifiers, UI discovery, and selection by identifier are deferred. They can be
added as metadata without weakening the anonymous case.

The source also retains one explicit limitation. Background contextual replay of a
Sequential continuous input still supports only `Sample` at project rate. This is a
Front 7 replay boundary, not a Region or Coverage representation rule.

Migration should preserve the broader architectural invariants already established:

- node Tick callbacks do not perform or discover background work; admission of a
  whole Tick root may wait for required prepared data and underrun the physical audio
  deadline instead of executing with fabricated fallback values;
- random-access materialization/publication occurs off the audio thread;
- Tock-owned `State` remains separately owned background state and may allocate dynamically;
- `NodeStorage` remains the packed fixed-layout audio-thread realization;
- output retention remains independent of Tick/Tock production;
- connection validation rejects requirements the producer cannot satisfy directly
  unless an explicit adaptation/recording/materialization policy exists.

Persisted-data ownership and version publication remain executor concerns. The
runtime binding must not expose physical storage-tree boundaries as authored Region
boundaries.
