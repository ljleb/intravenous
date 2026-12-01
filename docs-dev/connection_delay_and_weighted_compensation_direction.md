# Connection Delay And Weighted Latency Compensation

_Status: normative owner-approved design change, 2026-11-30. Not implemented.
The fixed-rate Sequential timing and shared logical trajectory model below are settled; the remaining integration questions
in §7 must be resolved before a complete implementation._

This replaces the necessary-feedback-cut contract of `.detach(L)` with authored
logical connection delay, `.delay(L)`, and automatic latency compensation over
all Sequential dependencies, including cyclic ones. The compiler must not select
an authored DSP function while selecting its execution strategy. A graph with
insufficient delay is invalid; the compiler must not insert a logical delay to
make it legal.

The [pre-change snapshot](./historical/connection_delay_before_weighted_compensation_2026-11-30/README.md)
preserves the earlier compensation-DAG, initialization, storage and validation
rules at `c312a8cc`. This is an intentional semantic change, not an observation
that the current source already implements a more general algorithm.

## 1. Authored logical delay

`port.delay(L)` specifies that a consumer observes the producer's logical output
at logical Sequential index `n - L` when consuming its input at logical Sequential
index `n`. This is a displacement along the actual shared invocation trajectory,
not subtraction from a circular project coordinate. An ordinary
connection has `L = 0`. The Sample and Event cases have the same timing meaning;
for Event streams this shifts the logical delivery position of each event by `L`.
The Sample operation must have defined prehistory, and Event prehistory is empty.

Every connection participates in automatic latency compensation. A positive `L`
**does not** identify a feedback cut, opt out of alignment, or prescribe a buffer
size. A delay can occur on an acyclic path, on several edges in a cycle, or on a
self-loop. The compiler may use the authored delay to accommodate processing
latency rather than adding the two together. This is not the former
`source_latency + loop_extra_latency` contract.

Keep the authored delay distinct from node history, reported processing latency,
computed `read_latency`, physical storage extent, and the maximum legal execution
slice. An ordinary delay node remains an authored DSP operation; it is not a
substitute for reporting a logical connection delay to this solver. A native node
must not claim a delay budget merely because its output depends on earlier inputs
unless its declared contract establishes that dependency.

The compiler solves on realized dependencies, not on symbolic presentation nodes,
subgraph boundaries or connection-editor wires. Source-specific delay information
must survive structural routing, conversion, channel projection, tiling, fanout,
fan-in, priority selection and output gain. No arbitrary source ordering, bundle
index, graph creation history or traversal order may determine the authored delay.

## 2. Fixed-rate Sequential reference model

For this section, all quantities are nonnegative integral sample counts except
signed differences of offsets. All nodes use one common rate and the smallest
legal invocation is one sample. The graph vertices are concrete callbacks and its
edges are concrete Sequential contributions, including parallel contributions.
The model assumes deterministic node operations and defined initial conditions.

For a contribution `e = (u, v)`:

- `d_e`: authored logical connection delay (`L` above);
- `c_e`: producer processing latency applicable to this contribution, including
  reported internal latency and the output's finalization horizon, counted once;
- `p_u`, `p_v`: compiler-selected nonnegative compensation offsets, in the same
  time units. A logical invocation at index `n` of `v` occurs at physical
  execution position `n + p_v` in this reference model;
- `r_e = d_e + p_v - p_u`: effective displacement in the physical execution
  coordinate, including applicable producer internal latency;
- `s_e = r_e - c_e`: remaining causal slack after accommodating processing latency.

The producer must finalize the logical output before or during the corresponding
consumer execution step. Thus the constraints on **every** contribution are:

```text
p_v >= p_u + c_e - d_e
s_e = d_e + p_v - p_u - c_e >= 0
```

The logical input is the producer's logical output at `n - d_e`, independent of
which feasible offsets the compiler uses. To see this, the consumer executes at
physical position `t = n + p_v`. Its producer invocation for that logical value
is at `t - r_e = n - d_e + p_u`. Subtracting `p_u` recovers `n - d_e`.

`r_e` is a reference-model displacement, not necessarily the field
`SampleSourceChannelTimingPlan::read_latency`. In the existing timing convention,
`internal_latency_samples` contributes to a producer's cumulative output latency
while its port latency denotes a finalization horizon. If internal latency `i_u`
means a logical output becomes authored `i_u` positions later, physical storage
must be addressed at `t - r_e + i_u`; its read latency is `r_e - i_u`, and the
remaining slack is that read latency minus the port finalization latency. Resolve
this mapping from the actual contracts of the producer and any route stages before
lowering. Do not count internal latency twice or confuse a value's authored index
with the time at which that value is final.

### One shared logical trajectory and node-visible time

_Accepted owner clarification, 2026-11-30._ The reference-model `n` is a linear
logical Sequential index, not a `GlobalIndex` or `FractionalGlobalIndex`.
Let `G(n)` name the global coordinate of the logical invocation at `n` on the
one shared Tick trajectory. Transport seams change `G`, not the succession of
logical indices. At physical execution position `t`, a callback `v` with offset
`p_v` processes logical index `n = t - p_v` and observes:

```text
ctx.index = G(t - p_v)
input from u via delay(d_e) = logical output of u at n - d_e
```

The compiler-owned logical index and physical storage cursor are not additional
node-visible time coordinates. `ctx.index` remains the one global coordinate
visible to a callback. Different callbacks may observe different positions at
the same physical step, but cannot have independently controlled trajectories.
Time-dependent computations must agree with the corresponding explicit time
signal transported through a zero-authored-delay connection. This is required
for offset selection to be a scheduling optimization rather than a DSP change.

For example, let `G` traverse `100, 101, 102, 103, 500, 501, ...`. If A has
`p_A = 0` and B has `p_B = 2`, at the physical step when A sees 500 B sees 102;
two steps later B sees 500. There is one logical seam, not two independently
applied seeks. B must not see 498 or 499: `G(t) - p_B` invents positions that
were never traversed. At logical coordinate 500 a two-sample delayed read
consumes the value from the invocation at 102. Repeated visits to a global
coordinate remain distinct logical invocations.

A callback must see the coordinate strip of its logical invocation; any block
spanning a seam must be represented using the existing legal callback/pace
contract, not a fictitious contiguous global interval. Input coverage, transport
selection, authored output addresses and finalization must follow the same
logical invocation. The transport boundary establishes a single shared seam;
compensation, early Tick and background preparation may stagger its physical
execution but must not move, duplicate or omit it. The exact retention/lookup
representation is an implementation decision, not a required per-sample queue.
See [Global Indexing](./global_indexing.md#sequential-execution-order) and
[Project Playback](./project_playback_and_presentation_grids_direction.md).

The previously unresolved shared-coordinate alternative is preserved in the
[prior weighted direction](./historical/connection_delay_before_shared_trajectory_2026-11-30/connection_delay_and_weighted_compensation_direction.md).

### Canonical compensation offsets

With freely delayable callbacks and the lower bound `p_v >= 0`, set each `p_v`
to the componentwise least feasible value. Equivalently, add a virtual origin
with zero-weight edges to all vertices and find maximum path weights, with each
real edge weighted `c_e - d_e`. A feasible maximum is finite when there is no
positive-weight cycle; it defines a unique least solution even when several paths
attain the same weight. This minimizes the offset of every vertex simultaneously
in this model. Alternative feasible offsets are valid optimizations only if all
observable logical values, boundary timing and initialization are preserved.

For acyclic zero-authored-delay graphs, this reduces to ordinary longest-path
compensation (accounting for the existing internal/output-latency split). An
intentional delay can absorb processing latency on an acyclic route too. Fixed
boundary offsets, alignment between exposed outputs and delivery deadlines are
additional constraints, not grounds for silently modifying `d_e`.

## 3. Feasibility and causality are separate checks

For a directed cycle `C`, summing the inequalities cancels all compensation
offsets. Therefore:

```text
sum(d_e for e in C) >= sum(c_e for e in C)
```

is necessary and, with the reference-model lower bounds and no additional boundary
constraints, sufficient for the compensation inequalities to have a solution.
However, equality leaves every contribution in the cycle with zero causal slack.
Opaque sequential callbacks cannot in general solve a simultaneous system of
algebraic equations. IV does not assign a meaning by running one callback first,
adding a sample, or selecting an arbitrary algebraic solution.

The **accepted causal validity condition** in the one-sample reference model is
strict, for every directed cycle:

```text
sum(d_e for e in C) > sum(c_e for e in C)
```

Proof: for any feasible offsets,

```text
sum(s_e for e in C) = sum(d_e - c_e for e in C)
```

because the offsets telescope. Since every `s_e >= 0`, a positive cycle sum
implies that at least one contribution in each cycle has positive slack. The
subgraph of zero-slack edges is a DAG. Conversely, a zero-sum cycle has only
zero-slack edges for every feasible solution, and a negative-sum cycle has no
feasible solution. Positive slack supplies finalized earlier data at the one-sample
granularity; zero slack requires the producer to execute before the consumer at
that position. No explicit feedback-cut selection is required. The result applies
to each cycle, not just the sum over an SCC, and self-loops are cycles too.

Rejecting equality is about causal execution, not a claim that every implicit
algebraic equation is mathematically ambiguous. Some such equations have unique
solutions, but that is not the authored callback contract.

### Analysis and diagnostics

Compute the semantic SCCs of the full realized graph. Solve the signed difference
constraints using checked linear time extents, not signed comparisons on circular
`GlobalIndex` values. A general reference procedure is longest-path relaxation
from the virtual origin (or Bellman–Ford with inverted weights), followed by a
cycle check on the tight, zero-slack subgraph. A positive-weight cycle makes
compensation impossible; a tight directed cycle makes causal execution impossible.
This detects the strict criterion without enumerating elementary cycles. Process
acyclic portions topologically and exploit the condensation graph when useful;
there is no requirement to ship the reference algorithm or to enumerate all
possible schedules.

Diagnostics should identify a realized witness cycle and its authored delay and
processing-latency totals, including a zero-slack equality case. At the reference
sample granularity the minimum aggregate shortfall is `sum(c_e) - sum(d_e) + 1`
when the cycle is invalid. This is diagnostic information about that cycle, not
an automatic mutation or a promise that changing one edge will fix every cycle.

## 4. Worked examples

### Two-node cycle, unequal processing and logical delays

| Contribution | `c_e` | `d_e` | `p_v - p_u` | `r_e` | `s_e` |
| --- | ---: | ---: | ---: | ---: | ---: |
| A → B | 5 | 3 | 2 | 5 | 0 |
| B → A | 2 | 11 | -2 | 9 | 7 |

The least offsets are `p_A = 0`, `p_B = 2`. The logical recurrences use
`a[n - 3]` at B and `b[n - 11]` at A, independent of scheduling. The authored loop
delay is 14 samples, processing consumes 7, and 7 remain as causal slack. The
physical read displacement is not necessarily equal to the authored delay.

Changing the second logical delay to 4 gives total authored delay 7 and total
processing latency 7. The least offsets still satisfy the inequalities, but the
second edge now has zero slack too. Reject that graph. A second delay of 3 makes
the inequalities themselves infeasible.

### Diamond in a feedback loop

Consider A → B → D, A → C → D, D → A. Suppose B → D reports 100 samples of
processing latency and all other contributions report zero. Only D → A declares
logical delay, 101 samples. The least offsets are `p_A = p_B = p_C = 0`,
`p_D = 100`. The B and C contributions to D are aligned (the C route receives
100 samples of physical compensation); D → A retains one sample of causal slack.
Both elementary cycles are legal. Setting D → A to 100 makes the B cycle tight;
setting it to 99 makes that cycle infeasible. The fact that the C cycle has
positive slack does not rescue the B cycle.

### Acyclic intentional delay

A source supplies a dry contribution to a sum and a wet contribution through an
effect that reports 64 samples of processing latency. If the wet contribution has
zero authored delay, the sum offset is 64 and the dry path is aligned by 64.
If the wet route instead declares 100 samples of logical delay, the available
budget covers the effect's 64 samples; the least sum offset is zero and the wet
route has 36 samples of remaining slack. Logically, dry is undelayed and wet is
100 samples late. The authored logical displacement is independent of the effect’s reported
processing latency. The old extra-delay number is not interchangeable with
`.delay(L)`; the compiler may absorb some or all processing latency into the
authored logical delay.

## 5. Scheduling, storage and background execution

Keep the full semantic dependency graph for SCC membership, coverage rules,
reachability and replay eligibility. The same-Tick dependency graph is derived
from solved timing and the proposed invocation quantum, not from `d_e > 0`.
At one-sample granularity the zero-slack graph is sufficient for ordering; longer
slices must establish that every consumed value is finalized at the point of use.
Use batching, fusion, slicing, and storage placement to exploit the available
slack, without changing logical dependencies or adding delay. An SCC with enough
slack for scalar callbacks is not automatically legal for a batch-only callback
whose minimum invocation is longer.

The resolved physical read timing determines each consumer's history and in-flight
window, each producer's retention and finalized frontier, Event delivery windows,
and transition storage. Preserve the as-if-private port ownership rule from
[Sequential Port Storage And Connection Planning](./sequential_port_storage_planning.md).
Do not allocate a ring just because the user wrote `.delay(L)`. Sample and Event
streams share the timing contract; Event ordering, channel conversion and initial
state still follow their respective semantic rules.

The full semantic feedback SCC remains non-replayable through ordinary contextual
Tick replay and retains its full-live coverage rule. Positive authored delay on an
acyclic route is not itself a feedback SCC. Prepared Tock inputs, buffered recording
boundaries and early Tick execution must use the same resolved timing and snapshot
coordinates as foreground delivery; none may independently choose a feedback cut. Early
Tick preparation must evaluate the same logical trajectory, including its seam
indices, as subsequent foreground consumption. Positional Tock queries keep
their own query coordinates; they do not acquire a live transport offset.
This decision does not authorize new background replay of stateful nodes or a new
Random Access dependency contract.

## 6. Current implementation and feature boundary

At `c312a8cc`, `src/intravenous/graph_jit/graph_jit.cpp` uses `DetachedPaths` and
`validate_detached_connections()` to require each removed dependency to close a
cycle through ordinary connections. `FeedForwardLatency::build()` aligns in
`plan_.schedule.callback_order.region_order`; `collect_continuous_route()` and
`collect_event_route()` exclude routes with detached sources from the ordinary
alignment path. `align_bundle()` combines `source_latency` with the source's
cumulative path latency and `internal_latency_samples`. The current approach is
therefore not just a different spelling of the accepted weighted model.

`ConfiguredSampleConnectionDetach`, `ConfiguredEventConnectionDetach` and their
`loop_extra_latency` fields describe old per-source delay metadata. `SamplePortRef`
and `EventPortRef` in `src/intravenous/graph/builder/port_refs.h` expose `detach()`;
`src/intravenous/project/project_connection_types.h` and
`src/intravenous/project/persistence/project_connection_json.cpp` carry the old
field into project editing and persistence. `SampleSourceChannelTimingPlan`,
`EventDeliveryPlan`, and existing feedback storage/lowering consume the old timing
facts. These are concrete migration surfaces, not prescribed replacement class
names. The current code, package source, saved projects and tests remain unchanged
by this documentation edit.

Implementation is one coherent timing feature across authored DSL, configured
and project records, structural expansion, weighted analysis, callback ordering,
Sample/Event lowering, revision continuity, prepared delivery, reflection,
persistence, editor controls and in-repository callers/fixtures. Follow the
[Front 7 coordination entry](./implementation_fronts_direction.md#accepted-connection-delay-redesign-2026-11-30-not-implemented)
and [development workflow](./development_workflow.md). Backward compatibility is
not required. In particular, do not keep a second public operation that secretly
chooses a feedback cut just to preserve old examples.

## 7. Integration questions before implementation

These are unresolved contracts, not permission to relax the accepted timing model.
The fixed-rate proof alone does not establish the complete IV implementation.

- **Shared trajectory implementation.** The node-visible time contract is now
  settled in §2: use `G(t - p_v)`, not `G(t)` or arithmetic subtraction from
  `G(t)`. The current source's simultaneous callback coordinate must change.
  Determine how the runtime retains and binds logical coordinate strips and
  transport selections across paced callbacks, early execution, recording and
  revisions. This is an integration task, not a choice between time semantics.
- **Pace and invocation granularity.** Existing dyadic pace lattices, minimum
  legal callback blocks, and phase alignment impose constraints not modeled by
  integer single-rate slack. Settle the public unit of `L` across paced routes
  and how to lift the constraints into a common exact coordinate. Reject an
  unrealizable graph rather than rounding an authored logical delay silently.
- **External boundaries.** Specify fixed live-device/control availability,
  observable sink latency/alignment, prepared playback windows, audible seek
  timing and live-control application.
  Recording addresses are already defined by the authoring logical invocation;
  boundary delivery and availability remain open. If boundary anchors or
  deadlines make the weighted solution impossible, diagnose that separately from an invalid internal cycle.
- **Logical prehistory and state continuity.** Preserve Sample/Event initialization
  independently of offset selection and physical buffer representation. Settle the
  Sample initial-value API and deterministic defaults for multiple consumers with
  different neutral values, including conversions and composed sources. The old
  arbitrary downstream-neutral choice is insufficient for the stronger guarantee.
  Determine how a change in solved offsets interacts with surviving node State,
  input-owned in-flight values, revision windows, resets and graph cutovers; no
  silently duplicated/lost samples or events. Establish startup validity and
  preparation requirements before using alternative offsets as an optimization.
- **Serial connection expressions and route stages.** The old one-detach-per-source
  restriction followed from cut minimality, which no longer applies. Successive
  logical displacements add in the simple pure-delay recurrence, but initialization,
  conversion, projection, priority selection and pace can make stage placement
  observable. Settle how `.delay(L)` composes through nested subgraphs and mixed
  expressions without inventing an authored node identity or losing route facts.
  The exact shorthand (`~port`), editor default delay and initialization overloads
  are not part of the accepted core decision.

Once these contracts are settled and the complete feature is implemented, write
regressions for unequal delays, equality rejection, insufficient delay, every-cycle
rather than aggregate-SCC validation, multiple/acyclic authored delays, zero-delay
DAG equivalence, alternative legal schedules, mixed Sample/Event inputs, paced
routes, startup, graph edits/cutovers, live/early/background delivery and persisted
logical positions. Include direct `ctx.index` versus explicit coordinate-signal
equivalence, delayed reads across a seek (including repeated visits), staggered
observation of a single seam, pause/resume and held selection, and recording
finalization across a seam. Compare alternative feasible offsets with equivalent
logical input trajectories and boundary timing. These are semantic verification targets, not speculative test APIs.
