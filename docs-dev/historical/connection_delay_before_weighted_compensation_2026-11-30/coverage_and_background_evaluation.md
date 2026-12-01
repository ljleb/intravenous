# Prior timing text: coverage_and_background_evaluation.md

_Status: historical, non-normative. Source: `docs-dev/coverage_and_background_evaluation.md` at `c312a8cc`; preserved 2026-11-30._

[Current source document](../../coverage_and_background_evaluation.md) · [Replacement timing design](../../connection_delay_and_weighted_compensation_direction.md)

The following original excerpts preserve the superseded timing text and surrounding context. Source line numbers refer to the original document. Relative links in the original text are relative to its original location.

---

_Original lines 119–124:_

> Tock evaluation and coverage/dependency discovery run exclusively off the
> audio thread. Live Tick Sequential streams produce samples continuously;
> background-prepared Sequential windows must be ready before realtime use.
> Stateful `.detach()` feedback is scheduled in realtime, not replayed through
> an unresolved background cycle. A cache miss is never an audio-thread request
> to run Tock, allocate or block.

---

_Original lines 1306–1315:_

A Tick/Sequential/buffered output is an ordinary recording producer.
`write_void()` erases positions, `untouched` preserves previously recorded
positions, and writes overwrite addressed positions; queue staging precedes
immutable background publication. Historical recording reads are
Coverage-shaped and cannot directly feed Region inputs. An unreproducible
Tick/Sequential/computed stream requires an explicitly authored buffered
recording boundary for historical Random Access demand. An eligible Tick
computation may instead be replayed where every upstream dependency is
reproducible and the replay DAG is acyclic. Feedback `.detach()` is a
non-replayable history boundary.

---

_Original lines 1987–1991:_

This is an efficiency rule, not a semantic requirement to collapse distinct graph
relations into one. Explicit-DAG validation, detach legality, same-Tick
dependencies, and complete semantic dependency relations answer different
questions. Detach validation may still require pre-feedback reachability. Share
indices/storage/traversal scratch where the edge relation actually matches.

---

_Original lines 2028–2041:_

The following remain semantic requirements, not optional optimizations:
static constexpr concrete schemas; Sequential outputs for Tick and
Region/Coverage outputs for Tock; computed/buffered output realization; a separate
windowed/complete-buffer Random Access input capability; Coverage-to-Region
prohibition; explicit bounded materialization where required; exact
`IndexCoverage` and sound forward/reverse propagation; no incidental cache
influence on selected Tock inputs; partial demand-complete buffered
publication; separately preserved recorded snapshot data; contextual replay
with no unresolved delayed feedback SCCs; background-only Tock and
propagation; immutable prepared input windows in Tick; audio-safe
publication/reader pins and reclamation; and exact committed producer-queue
prefix semantics. The earlier strict retention/whole-Region rules are
preserved in historical documentation and superseded by
[Output Capabilities, Buffer Access, And Background Demand](./output_capabilities_and_background_demand.md).

---

_Original lines 2435–2461:_

   Before optimization, define port history/latency exactly as if each surviving
   concrete node privately owned that state. Carry stable user-instance/symbolic-member/
   port/channel-or-event identities plus cold realization metadata; preserve the
   overlapping valid temporal range across rewiring, fan-in/fanout changes, size
   changes, and compact/ring/alias representation changes. When the steady new graph
   cannot directly represent inherited state, compile a transition realization with
   temporary materialized state and a finite absolute-position expiry horizon, plus
   the final steady realization. `RealtimeExecutor` performs the splice and the later
   safe-boundary handoff without requiring another compilation. This stage is a
   correctness prerequisite and does not require first simplifying `NodeStorage`.
7. **Finish generation reconciliation and remaining authored-node cases.** Rebind
   compatible persisted output stores and finish remaining nested-state, feedback,
   event, detach, activity/TTL and skip semantics. Preserve persisted generated/
   finalized data throughout its covered lifetime; coverage removal remains the only
   semantic deletion condition for persisted output data.
8. **Add first-class scalar/batch callback normalization and scheduling.** Add the
   batch context ranges and complete `do_*` scalar/batch helper pairs for Tick, skip,
   Tock and forward/reverse propagation; retain both callback anchors in package LLVM;
   classify compatible concrete realizations; and let Tick/background schedulers group
   ready same-class nodes while retaining scalar fallback. Treat symbolic-node member
   grouping as a discovery hint, not the only batching boundary. The detailed API and
   invariants are in
   [Batched Node Callback Direction](./batched_node_callbacks_direction.md).
9. **Optimize only after transition correctness is established.** Refine batch sizing,
   cross-node SIMD, fusion, retained-record placement, transient reuse, storage aliasing/liveness
   and immutable-value specialization only after graph-version state continuity is
   covered by tests.

---

_Original lines 2465–2494:_

1. Input access is Sequential/Region/Coverage. Tick output production is
   Sequential; Tock output production is Region/Coverage. Both share
   `computed`/`buffered` realization.
2. A computed output provides computation, not proportional storage or full
   logical Region buffer pointers. A buffered output provides independently
   accessible data, but neither mode forces eager computation or cache policy.
3. Coverage outputs never feed Region inputs. Complete-buffer Region access
   needs a buffered Region source (or an explicit bounded materialization
   node). Windowed Region/Coverage access preserves logical Region identity.
4. Exact `IndexCoverage`, logical Region decomposition, reverse demand and
   already-materialized positions are independent. The executor computes only
   what consumers and actual dependencies require.
5. Published buffered snapshots can be partially materialized. Every
   promised requested window is complete, pinned and version-consistent.
   Uncomputed covered positions are not gaps; missing realtime preparation
   is an underrun, not Sequential fallback.
6. The executor controls caching and must retain or reconstruct all semantic
   information required by selected snapshots. Recording is a normal
   Tick/Sequential/buffered output, not a third category.
7. Tick and Tock output shapes are disjoint; realization modes are shared.
   Tick Sequential production is continuous and its `.detach()` feedback history
   remains non-replayable; Tock and coverage/dependency propagation remain
   on background workers. Realtime consumers use prepared bounded windows.
8. Contextual Tick replay, where supported, requires deterministic and
   acyclic dependencies or a published recorded boundary, independently of
   output shape and realization.
9. The existing static graph and storage analysis, queue publication, Tock
   binding, coherence and change-propagation requirements remain, except
   where superseded explicitly by
   [Output Capabilities, Buffer Access, And Background Demand](./output_capabilities_and_background_demand.md).
