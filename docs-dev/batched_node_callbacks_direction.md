# Batched Node Callback Direction

> **2026-11-30 accepted design change:** [Connection Delay And Weighted Latency Compensation](./connection_delay_and_weighted_compensation_direction.md).
> The new weighted timing solution determines causal dependencies and legal scheduling quanta before batching. Do not equate positive authored logical delay with available physical scheduling slack.
> Bind callback intervals to their logical coordinate strips, not the reference physical block. A transport seam may occur at different physical steps for differently compensated callbacks; do not invent a contiguous `ctx.index` interval across it. Exact paced/batch seam handling remains an integration question.
> [Pre-change snapshot](./historical/connection_delay_before_weighted_compensation_2026-11-30/batched_node_callbacks_direction.md).

_Status: implementation complete and verified on 2026-10-23. The collaborator's
full suite passed all 592 tests after the Front 4 background-delivery dependency
landed. The superseded pre-implementation and intermediate statuses are retained in
[Front 2 pre-implementation status](./historical/front_2_preimplementation_status.md)._

> **Superseding planning direction (2026-11-15):**
> [Suspendable coverage propagation](./automation_and_suspendable_coverage_direction.md)
> keeps existing synchronous batch callbacks but also permits coroutine scalar
> forward/reverse propagation. The old one-propagation-visit-per-node rule
> below is replaced by readiness-driven scheduling; the original wording is
> preserved [historically](./historical/coverage_before_suspendable_propagation_2026-11-15.md).

The traits layer and reflected compiler ABI provide normalized scalar and batch Tick
and skip operations. GraphJit invokes a compatible ready group through
`tick_block_batch()`. When any lane has TTL activity, the generated Tick root first
evaluates each lane's activity decision. This is the same per-primitive decision that
scalar emission makes. The root then invokes `tick_block_batch()` for the lanes that
tick and `skip_block_batch()` for the dormant lanes. Each call runs only when its lane
count is nonzero. A group with no activity-enabled lane emits no decision and no skip
call, and its lane slots and counts are compile-time constants.

[DSP Execution And Storage Glossary](./dsp_execution_storage_glossary.md) defines the execution terminology used here. This document complements [Graph JIT Direction](./graph_jit_direction.md), [Sequential Port Storage And Connection Planning](./sequential_port_storage_planning.md), and [Coverage, Random Access, And Background Evaluation](./coverage_and_background_evaluation.md).

## 1. Goal

Many useful DSP nodes are too small, too branchy, or otherwise poorly shaped to
benefit from useful SIMD within one instance. Several independent instances of the
same concrete node implementation often expose the better vectorization dimension:
process the same operation for several nodes at the same sample or logical work
position.

The batching contract therefore makes **multiple node instances of one compatible
concrete realization** a first-class callback unit. It serves two independent
optimization goals:

- cross-instance SIMD when the callback can operate lane-wise over several nodes;
- instruction-cache, instruction-prefetch, branch-target, and code-locality benefits
  even when the default batch adapter simply executes several ordinary block callbacks
  consecutively.

Batching is an optimization, never a semantic requirement. GraphJit must retain a
legal one-node path for every normalized operation and may choose scalar or batched
execution independently for different occurrences of the same node type.

A batch of size one is always legal.

## 2. Authored callback vocabulary

One concrete executable node type authors **exactly one primary callback family**.
Its optional nested `State` name and authored `initialize()`/`move()`/`release()`
context names are the same for either family; context capabilities and state
ownership are selected statically by the chosen family. This does not change
scalar-versus-batch callback normalization.
It chooses either one ordinary Tick form:

```cpp
void tick(TickSampleContext<MyNode> const&) const;
void tick_block(TickBlockContext<MyNode> const&) const;
static void tick_block_batch(TickBlockBatchContext<MyNode> const&);
```

The authored shape states the implementation form the node developer needs. It does
not determine the compiler-visible callback set: the node traits layer always
normalizes it to both block and batch-block operations.

`tick()` remains a first-class authoring form. It is not obsolete merely because
GraphJit schedules blocks. For a pointwise node, the traits-generated batch adapter
can place lane iteration inside the sample loop, giving LLVM an explicit
cross-instance vectorization dimension. Depending on the graph and schedule, that may
be as efficient as or more efficient than an authored `tick_block()`.

A node may additionally customize skip behavior by authoring **at most one** of:

```cpp
void skip_block(SkipBlockContext<MyNode> const&) const;
static void skip_block_batch(SkipBlockBatchContext<MyNode> const&);
```

If neither is authored, the existing generated neutral/silence skip behavior remains
the semantic default. The traits layer still exposes both normalized skip operations,
so GraphJit may batch skipped nodes as readily as active nodes.

or one authored Tock form:

```cpp
void tock_coverage(TockCoverageContext<MyNode>&) const;
static void tock_coverage_batch(TockCoverageBatchContext<MyNode>&);
```

It cannot author both families. Tick primitives declare only Tick outputs, and Tock
primitives declare only Region/Coverage outputs. A module node is the composition
mechanism when one authored abstraction should group realtime and background work.
This restriction does not make output production cease to be a port-schema axis; it
makes one executable primitive homogeneous in the execution domain that owns those
outputs.

Background replay does not weaken this rule. An eligible Tick primitive may be invoked
off-thread through its normalized Tick operation, but that is a generated replay plan,
not an implicit authored Tock callback. Conversely, an authored Tock callback never
produces or backs an implicit Tick callback.

Each authored coverage-propagation direction independently chooses its scalar or
batched form:

```cpp
void propagate_forward_coverage(
    PropagateForwardCoverageContext<MyNode>&) const;
static void propagate_forward_coverage_batch(
    PropagateForwardCoverageBatchContext<MyNode>&);

void propagate_reverse_coverage(
    PropagateReverseCoverageContext<MyNode>&) const;
static void propagate_reverse_coverage_batch(
    PropagateReverseCoverageBatchContext<MyNode>&);
```

A node may alternatively author the corresponding scalar
`propagate_forward_coverage()` or `propagate_reverse_coverage()` with a
suspendable coroutine task result instead of `void`. The concrete task ABI is
an implementation decision. The initial suspendable contract does **not**
require coroutine `_batch()` implementations. Where a propagation operation
is compiler-generated rather than authored, it continues to participate in
normalization without allocating a coroutine frame unnecessarily.

Batch callbacks are `static`: no arbitrary lane is the distinguished `this` object.
Every instance in the batch is a peer and is available through its lane view.

## 3. Batch context shape

Every public batch context is a small range of lane proxies. It provides:

```cpp
std::size_t size() const noexcept;
bool empty() const noexcept;
Lane operator[](std::size_t lane) const noexcept;
iterator begin() const noexcept;
iterator end() const noexcept;
```

`begin()`/`end()` are part of the public contract, not just conveniences. Ordinary
lane-wise adapters and authored callbacks should be able to use normal range
iteration:

```cpp
for (auto lane : ctx) {
    auto input = lane.input<"in">();
    auto output = lane.output<"out">();
    // ...
}
```

The iterator may return a lightweight lane proxy by value; the API does not promise a
stable `Lane&` object or contiguous lane objects.

`operator[]` remains available for sample-major/lane-minor code and explicit SIMD
implementations:

```cpp
for (std::size_t i = 0; i < block_size; ++i) {
    for (std::size_t lane_index = 0; lane_index < ctx.size(); ++lane_index) {
        auto lane = ctx[lane_index];
        // process lane at logical position i
    }
}
```

### Tick batch context

Conceptually:

```cpp
template<class Node>
class TickBlockBatchContext {
public:
    class Lane {
    public:
        [[nodiscard]] Node const& node() const noexcept;
        [[nodiscard]] TickBlockContext<Node> context() const noexcept;

        template<fixed_string Name>
        [[nodiscard]] auto input() const;

        template<fixed_string Name>
        [[nodiscard]] auto output() const;

        template<std::size_t Index>
        [[nodiscard]] auto input() const;

        template<std::size_t Index>
        [[nodiscard]] auto output() const;

        [[nodiscard]] decltype(auto) state() const
        requires (!std::is_void_v<typename NodeState<Node>::Type>);
    };

    [[nodiscard]] std::size_t size() const noexcept;
    [[nodiscard]] bool empty() const noexcept;
    [[nodiscard]] Lane operator[](std::size_t) const noexcept;
    [[nodiscard]] iterator begin() const noexcept;
    [[nodiscard]] iterator end() const noexcept;
};
```

The forwarding accessors are intentionally shaped like `TickBlockContext<Node>`, so
an authored batch implementation does not need a second port vocabulary. `node()`
provides the configured node instance that would otherwise have been `this` in a
scalar member callback. `state()` is lane-specific.

`Index` is declaration order across the node's single input or output schema, including
both sample and event ports. Neither scalar nor batch Tick contexts expose raw public
sample/event port ranges. Fixed-arity generic algorithms expand the constexpr schema
indexes at compile time, while reflected port spans remain private implementation
bindings.

The batch API makes no public promise that node objects, states, port buffers, or lane
records are contiguous. GraphJit remains free to change their physical layout. An
implementation may internally use structure-of-arrays records, arrays of pointers, or
another representation as long as the public lane semantics are preserved.

### Skip batch context

`SkipBlockBatchContext<Node>` follows the same range/lane structure as the Tick batch
context, with each lane exposing the corresponding `SkipBlockContext<Node>` facade and
configured node instance. It is a first-class authored API even if the first users are
only the traits-generated adapters.

This permits specialized batch skip implementations to accelerate decay, state
advancement, silence generation, or other skip semantics across several instances.

### Tock and propagation batch contexts

`TockCoverageBatchContext<Node>`, `PropagateForwardCoverageBatchContext<Node>`, and
`PropagateReverseCoverageBatchContext<Node>` use the same range shape. Each lane owns
or references the exact scalar context that would have been supplied for that node:

```cpp
for (auto lane : ctx) {
    auto& scalar = lane.context();
    auto const& node = lane.node();
    // equivalent semantics to invoking the scalar callback for this node
}
```

The lane forwards the useful scalar-context accessors directly where that improves
source ergonomics. In particular, a Tock lane exposes `input<Name>()`,
`output<Name>()`, and `state()` with the same meaning as
`TockCoverageContext<Node>`.

Different lanes may carry different requested/changed coverage and different
background-owned `State`. Coverage equality is not a batch-compatibility requirement.

## 4. Semantic equivalence of scalar and batch forms

A native batch callback is an optimized implementation of independent scalar node
invocations. For every lane, its externally visible result must be the same as the
normalized scalar operation for that lane under the same inputs, state, and
realization.

Therefore:

- lane count must not change the semantic result of a lane;
- lane ordering must not create a graph-visible dependency between lanes;
- a node instance appears at most once in one **batch invocation** for a given
  scheduled operation; this does not prohibit a planning operation from being
  resumed or re-invoked with newly resolved requirements in one transaction;
- GraphJit may split one candidate group into several batches or scalar invocations;
- GraphJit may invoke a batch-only authored implementation with exactly one lane.

A batch implementation may of course use SIMD registers, vector libraries, shared
lookup work, or other implementation techniques across lanes. Those optimizations must
not make the graph semantics depend on which compatible neighbours happened to be
batched with a lane.

This equivalence rule is what makes scheduling fallback legal.

## 5. Trait normalization is the only authored-shape boundary

No code outside the node trait/helper layer should branch on whether a node author
wrote `tick()`, `tick_block()`, or `tick_block_batch()`.

The canonical Tick helper surface is:

```cpp
do_tick_block(...);
do_tick_block_batch(...);
```

with these derivations:

| Authored Tick form | `do_tick_block()` | `do_tick_block_batch()` |
| --- | --- | --- |
| `tick()` | loop samples using the existing pointwise transition | loop samples, then lanes |
| `tick_block()` | direct scalar callback | ordinary `for (auto lane : batch)` loop over scalar block callbacks |
| `tick_block_batch()` | invoke the native batch callback with one lane | direct native batch callback |

The `tick()`-derived batch ordering is intentional:

```cpp
for (std::size_t sample = 0; sample < block_size; ++sample) {
    for (auto lane : batch) {
        do_tick(lane.node(), lane.sample_context(sample));
    }
}
```

The inner loop consists of independent instances of the same pointwise operation at
the same logical sample position. That gives LLVM a straightforward opportunity to
vectorize across nodes. A lane-major wrapper would preserve semantics but lose much of
the reason for retaining `tick()` as an optimized authoring form.

For an authored `tick_block()`, the default batch implementation is deliberately just
the ordinary lane loop. It does not need a special SIMD facade:

```cpp
for (auto lane : batch) {
    do_tick_block(lane.node(), lane.context());
}
```

For an authored `tick_block_batch()`, the scalar helper constructs a one-lane batch
facade and calls the native batch callback. No caller needs a separate fallback.

The equivalent normalized helper pairs are:

```cpp
do_skip_block(...);
do_skip_block_batch(...);

do_tock_coverage(...);
do_tock_coverage_batch(...);

do_propagate_forward_coverage(...);
do_propagate_forward_coverage_batch(...);

do_propagate_reverse_coverage(...);
do_propagate_reverse_coverage_batch(...);
```

Skip derivation follows the same scalar/batch rules. If the node authors neither skip
form, `do_skip_block()` implements the generic skip semantics and
`do_skip_block_batch()` loops that normalized scalar helper across lanes.

Tock and propagation derivation also follows the same rule: scalar-only authors get a
lane loop; batch-only authors get a one-lane scalar adapter; compiler-generated
propagation participates as another normalized implementation rather than creating a
special GraphJit path.

`if constexpr`/concept tests for authored callback shape belong inside this trait/helper
layer only.

## 6. Compiler-visible callback anchors

Every accepted concrete node implementation should expose both normalized scalar and
batch compiler anchors for each applicable operation. Conceptually:

```cpp
struct NodeCompilerOperations {
    // ...
    tick_block;
    tick_block_batch;
    skip_block;
    skip_block_batch;
    tock_coverage;
    tock_coverage_batch;
    propagate_forward_coverage;
    propagate_forward_coverage_batch;
    propagate_reverse_coverage;
    propagate_reverse_coverage_batch;
};
```

The exact reflected ABI remains an implementation detail, but the package compiler
must retain LLVM definitions for both choices. GraphJit then selects an operation from
scheduling/cost facts rather than from authored callback syntax.
The conceptual fields are optional by execution domain: Tick/skip and
Tock/propagation primary anchors are mutually exclusive on one primitive record.

The reflected batch ABI should carry an explicit pointer/count or equivalent stable
span record for lanes. It must not assume the object representation of
`std::span`/iterators or materialize a public array of `TickBlockContext<Node>` merely
because that is convenient for C++ source. The typed package wrapper may reconstruct
lane proxies lazily from compact reflected records.

## 7. Batch compatibility

GraphJit may place primitive invocations in one native batch only when they use the
same concrete node implementation and the same callback-facing **resolved execution
realization**.

The compatibility key includes facts that can change callback shape or indexing, for
example:

- `NodeCodeKey` / concrete implementation identity;
- resolved port value types and dynamic value sizes;
- resolved port paces;
- resolved history and latency;
- the common project sample rate, resolved port pace, and type-owned sample support;
- resolved per-port block extents for the selected dyadic interval;
- execution/SCC phase facts that affect callback-visible semantics.

Configured values, domain-owned `State`, port addresses, and requested
`IndexCoverage` need not be equal across lanes.

Consequently, instances of the same C++ node type that resolve to different FFT sizes,
pace domains, or other callback-facing realizations normally belong to different batch
classes.

This keeps authored batch code simple: it may rely on the same structural realization
for every lane without requiring a heterogeneous per-lane metadata branch for facts
GraphJit already knows statically.

## 8. Tick scheduling and batch discovery

Batching changes the preferred topological schedule because all members of a batch
must be ready before the batch callback begins.

For compatible nodes:

```text
P1 -> A1
P2 -> A2
P3 -> A3
P4 -> A4
```

GraphJit should prefer, when legal and profitable:

```text
P1 P2 P3 P4
A1 A2 A3 A4   <- one batch invocation
```

over an alternating schedule that repeatedly leaves and re-enters the same callback
implementation.

The scheduler therefore treats a compatible batch class as a locality opportunity
inside the normal dependency constraints. Candidate members of one batch must form an
antichain with respect to dependencies that have to be satisfied within that execution
phase: no batch may hide a required ordering between two lanes.

Configured symbolic-node structure may provide a cheap and high-quality pre-grouping
hint. For example, several concrete members of one symbolic node often share the same
type and realization. That hint is not the semantic discovery boundary. GraphJit must
also find compatible concrete nodes elsewhere in the flattened project graph.

Batching is cost-model driven. A heterogeneous graph may make a large batch class
expensive to collect because doing so delays useful dependants or increases live
storage. GraphJit may therefore choose any mixture such as:

```text
A1 A2 A3 A4 -> batch
A5          -> scalar block
A6 A7       -> another batch
```

The scalar and batch callbacks are both retained specifically so scheduling can make
that decision after whole-graph dependencies are known.

Even the synthesized batch-over-`tick_block()` path can be profitable without data
SIMD because adjacent execution improves instruction-cache locality, instruction
prefetching, branch-target locality, and often configuration/state locality.

Skip scheduling uses the same mechanism. Once activity/TTL lowering chooses a skip
operation, compatible skipped nodes may be collected into `skip_block_batch()` rather
than forcing scalar skip callbacks.

The first lowering pass also compares the physical callback storage for all lanes.
It uses `SampleTransientAllocationPlan`, `SamplePersistentAllocationPlan`, and
`EventTransientAllocationPlan` to identify overlapping byte ranges. Shared read-only
inputs are legal. A group stays scalar if a writable range overlaps another lane or
if a lane uses the shared contiguous-input scratch area. Front 16 can plan storage
lifetimes and batch choices together when measurements justify the extra storage.

## 9. Pace-aware Tick batching

Port pacing is resolved before batch compatibility is decided. Every lane in one Tick
batch has the same callback-facing resolved pace realization and therefore the same
per-port block extents for that invocation quantum.

For pointwise `tick()`, GraphJit may form a batch only after the existing `tick()`
legality rule proves the relevant sequential ports have compatible equal pace. The
traits-generated sample-major/lane-minor adapter then preserves the normal one-sample
transition exactly.

A native `tick_block_batch()` can support a node whose ports have heterogeneous paces
within the node, just as a native `tick_block()` can. The common-realization rule means
the corresponding input/output block sizes are nevertheless consistent across lanes.

## 10. Background Tock and propagation batching

Background evaluation should use the same batching principle rather than retaining a
permanent one-node ABI distinction.

After forward or reverse accumulation determines which nodes are ready in a phase, the
background scheduler may bucket ready nodes by compatible batch class and invoke:

```cpp
do_propagate_forward_coverage_batch(...);
do_propagate_reverse_coverage_batch(...);
do_tock_coverage_batch(...);
```

Each lane still carries its own exact changed/required/requested `IndexCoverage`,
bindings, and Tock state. A batch callback is not one shared `IndexCoverage` over
several nodes.

The historical one-visit-per-node batching invariant is superseded for
suspendable propagation. A suspended forward/reverse scalar operation may
resume as additional required information becomes ready, and separate output
coverage results may become internally ready independently. Compatible
**ready** synchronous operations can still be batched without conflating
individual lane requirements. The scheduler should use ready-frontier bucketing
rather than violating actual dependency ordering merely to construct a larger batch.

For Tock evaluation, every lane receives the complete input Regions
explicitly selected through reverse planning, independently of other
materialized/cached Regions. Its input `coverage()` is the positional union
of those Regions, not a separate narrow reverse-required mask. Scalar and
batch execution must produce equivalent values for overlapping requested
output positions at the same semantic snapshot, regardless of batch grouping.

Small propagation callbacks are particularly good batching candidates because the
instruction-front-end overhead of repeatedly switching among node implementations may
otherwise dominate the useful work.

## 11. Replayability

Replayability is a semantic property of the normalized Tick block operation, not of
which authoring spelling created it. The node declaration accepts `tick()`,
`tick_block()`, or `tick_block_batch()` when the other replay restrictions hold. The
whole-graph planner separately validates the resolved timing restrictions.

An authored `tick_block()` does not become unreplayable merely because it mixes values
within one block. Block callbacks are invoked at legal multiples of their configured
invocation quantum; replay can align/split requested work to those quanta rather than
pretending the callback is sample-addressable.

A node that authors only `tick_block_batch()` remains scalar-replayable through the
one-lane `do_tick_block()` adapter. If several compatible replay nodes are ready
simultaneously, a later background scheduler may use the normalized batch operation as
well.

Retaining `tick()` is useful precisely because it provides stronger pointwise structure
that the traits layer can exploit for automatic cross-node vectorization. There is no
design requirement to phase it out.

## 12. Initial implementation sequence

1. Add batch context/range types with lane proxies, `size()`, `operator[]`,
   `begin()`, and `end()`.
2. Extend node concepts/validation so each primitive accepts exactly one primary
   family: one of `tick()`/`tick_block()`/`tick_block_batch()`, or one of
   `tock_coverage()`/`tock_coverage_batch()`. Tick and Tock output declarations must
   match that family. Skip/propagation accept their corresponding optional
   scalar-or-batch forms.
3. Add the complete normalized `do_*` scalar/batch helper pairs. Keep every authored
   callback-shape `if constexpr` inside that layer.
4. Retain both scalar and batch compiler anchors in package bitcode/reflection and
   import both into GraphJit.
5. Add compatible-batch classification and deterministic ready-node grouping without
   changing scheduling semantics. Symbolic-node member groups may seed candidates but
   cannot be the only discovery path.
6. Lower scalar versus batch choices from a simple conservative cost model, including
   first-class batched skip execution.
7. Extend background propagation/evaluation roots to invoke batched forward, reverse,
   and Tock operations from their ready frontiers.
8. Add measurement-driven batch sizing, SIMD/fusion decisions, storage-layout
   co-optimization, and richer replay batching only after the semantic path is covered
   by tests.

## 13. Summary invariants

1. Node authors choose the implementation shape; GraphJit sees normalized scalar and
   batched operations.
2. `tick()`, `tick_block()`, `tick_block_batch()`, `tock_coverage()`, and
   `tock_coverage_batch()` form one exclusive primary choice: a primitive selects one
   Tick form or one Tock form. `tick()` remains a supported optimized form.
3. `skip_block_batch()` is a first-class authored callback. With no custom skip
   callback, both normalized skip forms are still generated.
4. Batch contexts are ordinary ranges with `size()`, `operator[]`, `begin()`, and
   `end()`; lane proxies expose the corresponding scalar context and configured node.
5. A batch of size one is always legal.
6. Native batch semantics are lane-wise equivalent to normalized scalar semantics, so
   GraphJit may freely split or scalarize a candidate batch.
7. Batch membership requires the same concrete implementation and callback-facing
   resolved realization, not identical configuration/state/coverage values.
8. Symbolic-node grouping is a scheduling hint, not the discovery boundary.
9. Traits-generated batching over `tick()` is sample-major/lane-minor; generated
   batching over scalar block/coverage callbacks is a straightforward lane loop.
10. Authored callback-shape detection never escapes the node trait/helper layer.
