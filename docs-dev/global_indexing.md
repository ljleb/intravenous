# Circular Global Timeline Indexing

> **2026-11-30 accepted design change:** [Connection Delay And Weighted Latency Compensation](./connection_delay_and_weighted_compensation_direction.md).
> The accepted weighted connection timing and shared logical trajectory supersede simultaneous node-visible relocation. The circular domain and continuous Sequential history remain. The prior contract is preserved in the [shared-coordinate snapshot](./historical/connection_delay_before_shared_trajectory_2026-11-30/global_indexing.md).
> [Pre-change snapshot](./historical/connection_delay_before_weighted_compensation_2026-11-30/global_indexing.md).

_Status: normative design for integer global coordinates, finite index ranges, and
positional coverage._

This document supersedes the zero-origin, saturating, begin/end timeline arithmetic
preserved in
[Historical Linear And Saturating Global Index Semantics](./historical/linear_global_index_semantics.md).

## Global coordinates

`GlobalIndex` is the integer coordinate of samples and events in the global DSP
timeline. It stores exactly one `uint64_t`. Advancement and retreat use unsigned
modulo-2^64 arithmetic, so the successor of bit pattern `UINT64_MAX` is bit pattern
zero.

The same bits have an explicit two's-complement `int64_t` interpretation. This lets a
clip place data before signed zero—for example, a filter impulse response may begin at
a negative coordinate to express required latency—without reducing the available
64-bit coordinate domain or introducing a separate negative-timeline representation.

The type exposes named construction and observation:

```cpp
GlobalIndex::from_bits(std::uint64_t)
GlobalIndex::from_signed(std::int64_t)
index.bits()
index.signed_value()
static_cast<std::int64_t>(index)
```

The signed conversion is explicit. `GlobalIndex` deliberately has no relational
operators and no implicit integer conversion. There is no context-free total ordering
on a circular domain, and expressions such as `a < b`, `a + offset`, or
`std::min(a, b)` must not silently select signed or unsigned linear semantics.

Modular movement and distance are operations of the type:

```cpp
index.advanced_by(extent)
index.retreated_by(extent)
index.forward_distance_to(other)
index.signed_distance_to(other)
```

`signed_distance_to()` is only meaningful when the caller's known finite horizon fits
inside `int64_t`. It is useful for classifying an event as before or after the origin
of a bounded callback window; it does not define global ordering.

Buffer offsets, frame counts, storage offsets, compiler execution positions, queue
cursors, capture sequences, generation numbers, and other non-timeline integers remain
ordinary linear integer types.

## Fractional global coordinates

`FractionalGlobalIndex` extends the same circular global domain with 64 binary
fractional bits. It is the one node-visible Q64.64 coordinate for Tick and Tock
execution, and it may also be transported as ordinary graph data whose value names a
coordinate. Those are contextual roles of one number rather than distinct coordinate
concepts.

A resolved absolute pace exponent `+k` selects a lattice using `k` fractional bits; a
negative exponent selects an aligned subset of integer project positions. The initial
realizable exponent range is `[-64, +64]`, and graph compilation rejects a revision
outside it. Port pace constrains which `FractionalGlobalIndex` values belong to a
particular global execution lattice; it does not define another index type.

## Sequential execution order

Tick is an ordered sequence of invocations. Normally one invocation's global interval
ends where the next begins. A resume, running seek, explicit foreground relocation, loop,
or other global-coordinate seam may instead make the next `FractionalGlobalIndex` jump
to another global coordinate. During intentional playback pause, Tick keeps executing
and normally advancing its own global coordinate. **A seek while paused changes only
the selected playhead**, not the next Tick global coordinate. Resume realigns the
next Tick coordinate to that playhead; a seek while running relocates both. The
foreground has one shared logical trajectory of global coordinates, not one
independently controlled trajectory per node or recorder. Compensation can stagger
when callbacks process its positions.

There are two project-coordinate trajectories (the applied playhead and the shared
logical Tick trajectory), plus compiler-owned linear Sequential indices and physical
storage cursors. In the fixed-rate reference model, `G(n)` maps a logical Sequential
index `n` to its global coordinate and `ctx.index` for callback `v` at physical step
`t` is `G(t - p_v)`, with compensation offset `p_v`. See the
[weighted timing contract](./connection_delay_and_weighted_compensation_direction.md#one-shared-logical-trajectory-and-node-visible-time).
Only successfully executed Tick values advance the physical cursor. At a jump in
global coordinates, retained Sequential samples/events/history are joined by
physical invocation order, even when their project addresses are no longer adjacent.
Output revision/finalization follows that physical order while recorded positions
retain their original addresses across seams. A missed execution deadline does not
insert fabricated values into this history.

The selected playback position, its seconds/sample display, and the planned
control boundary are specified in
[Project Playback And Presentation Grids](./project_playback_and_presentation_grids_direction.md).
That contract does not replace the node-visible coordinate or the physical
Sequential cursor described here.

The global coordinate and Sequential order are intentionally different facts:

```text
node-visible position       FractionalGlobalIndex = G(n)
logical Sequential index   compiler-owned index n into the shared trajectory
physical Sequential order  compiler-owned linear storage/execution cursor
```

Neither linear index is a second node time coordinate or exposed to node authors.
The physical cursor only addresses rings, carries, invocation queues, and other representations whose
meaning is "the preceding/following transported value in Tick invocation order". A physical cursor may be shared when the compiler can address every
represented value correctly from it. Equal pace alone does not establish that
property across staggered seams. The concrete cursor sharing and paced coordinate
projection plan remains an implementation question.

Within one callback, each port's node-visible beginning and value count are the
projection of that callback's logical global interval onto that port's lattice. After a global
seam, a slow lattice therefore resumes at its next legal global lattice point. Its
physical storage cursor nevertheless follows the preceding Tick value, so Sequential
history crosses the seam without being cleared or reinterpreted as a globally adjacent
range.

A delayed live Sequential input takes its coverage from the same retained
logical invocation as its value. With `.delay(L)`, that is `n - L` in the
shared trajectory, lowered to the corresponding physical storage position. After
a seek, subtracting the delay from the new global index does not find that position. This rule does not change the
project positions used for Random Access or positional background replay.

For `G = [100, 101, 102, 103, 500, 501, ...]`, a callback offset by two samples
observes 102 when the unshifted reference reaches 500. It encounters the same
103-to-500 seam two physical steps later. It never observes 498 or 499 merely
because compensation is active. Preserve the actual strips, not a numeric
offset from the current project coordinate. All callbacks traverse the same
logical seam subject to their pace lattices; each still advances its State in
Sequential order. This is the accepted design, not a claim about current source.

## Finite ranges

`GlobalIndexRange` is the half-open modular range:

```text
[begin, begin advanced by extent)
```

It stores `begin` plus a `uint64_t extent`, never a begin/end pair. A range may cross
bit-pattern zero without becoming invalid or requiring a split. `extent == 0` is the
only empty representation; equality of `begin` and `end()` does not determine
emptiness.

Containment and offsets are range-relative:

```cpp
range.contains(index)
range.offset_of(index)
```

Globally addressed Region/Coverage and persisted ranges use this representation. Inside
one uninterrupted Tick segment, a callback at origin `B` with history `H`, block size
`N`, and latency `L` has the global window:

```text
begin  = B retreated by H
extent = H + N + L
```

It is not clamped at signed or unsigned zero. Across a Tick discontinuity,
Sequential history/latency are instead relative to invocation order and need not form
one globally contiguous `GlobalIndexRange` with the current block.

## Explicit orderings

Algorithms that require a linear order select one explicitly:

- `SignedGlobalIndexOrder` orders coordinates by their two's-complement signed value.
  Persistence directories, human presentation, and canonical positional coverage use
  this order.
- `RangeRelativeIndexOrder` orders coordinates by forward distance from a stated
  origin. Event streams and work inside one finite callback/query range use this
  order.

Persisted binary data stores the raw 64 bits. Human-readable and JSON surfaces use
signed decimal strings unless a schema explicitly calls for raw bits; strings avoid
both ambiguity and JSON-number precision loss above 2^53.

## Positional coverage and sample coverage

`IndexCoverage` is canonical set algebra over `GlobalIndexRange`. It represents exact
existence, requests, changes, invalidation, and event availability. It removes overlap
and multiplicity internally and uses signed-canonical order only as a stable
representation choice. A modular input range may be split at the signed-order seam
without changing its set meaning.

Its canonical ranges are held in an immutable path-copied interval tree. Copying an
`IndexCoverage` shares that tree; including or excluding a finite range replaces only
the tree paths and canonical ranges touched by the operation. Ordered iteration uses a
bounded non-allocating iterator. Persisted roots, background transactions, and node
coverage views therefore use the same positional algebra without flattening a
persistent store-specific representation into a vector.

Data-bearing random-access continuous values use `ContinuousCoverage<Value>`, as
described by [Random-Access Port Data Direction](./random_access_port_data_direction.md).
The view preserves its `ContinuousRegion<Value>` objects, contiguous backing,
overlap, multiplicity, and ordering contract. The runtime must not normalize this
list as a positional set.

The integer indexing vocabulary is therefore:

```text
GlobalIndex
GlobalIndexRange
FractionalGlobalIndex
FractionalGlobalIndexRange
IndexCoverage
ContinuousRegion<Value>
ContinuousCoverage<Value>
```

`FractionalGlobalIndex` may itself locate execution or be transported as a continuous
port value. When transported, its value may name a coordinate other than the
`FractionalGlobalIndex` position at which it is stored. Physical Sequential storage is
addressed by its hidden invocation-order cursor, not by either coordinate value.

## Lowering, persistence, and reload

GraphJit lowers `GlobalIndex` as an i64 bit pattern. Index add/subtract operations are
wrapping operations and must not carry LLVM `nuw` or `nsw` promises. Generated and
runtime ABIs preserve the exact bits.

Event chunks are indexed and ordered relative to an explicit chunk/query origin.
Fixed-width sample pages are not part of the continuous representation.
`PersistedSampleRegion` owns retained bytes. `ContinuousRegionStorageView` binds those
bytes to `ContinuousRegion<Value>` and `ContinuousCoverage<Value>`.

Generation cutover and state migration describe surviving timeline data relative to a
cutover origin or by modular ranges. Reload logic must not classify inherited data by
raw unsigned comparison against zero or the cutover coordinate.

Tick generation migration also preserves the physical Sequential cursors for surviving
pace domains. Fresh representations begin with initialized prehistory; migrated
representations retain their authored frontier. A generated writer must not overwrite
fresh initialized prehistory with unauthored producer storage merely because both
representations have allocated ring slots. The frontier is one saturating extent per
revising producer and is shared by all of that producer's detached branches; it is not
per-connection validity state.

The superseded direct-global-storage interpretation is preserved in
[Global Timeline As Sequential Storage Address](./historical/global_timeline_as_sequential_storage_address.md).
