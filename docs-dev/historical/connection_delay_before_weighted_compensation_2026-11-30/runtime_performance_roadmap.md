# Prior timing text: runtime_performance_roadmap.md

_Status: historical, non-normative. Source: `docs-dev/runtime_performance_roadmap.md` at `c312a8cc`; preserved 2026-11-30._

[Current source document](../../runtime_performance_roadmap.md) · [Replacement timing design](../../connection_delay_and_weighted_compensation_direction.md)

The following original excerpts preserve the superseded timing text and surrounding context. Source line numbers refer to the original document. Relative links in the original text are relative to its original location.

---

_Original lines 123–129:_

   This path currently rejects output history/latency, feedback producer order,
   materialized/composed and non-project-rate samples, and event transition storage.
   Specialization also repeats cold package parsing/lowering; record its measured cost
   before deciding whether a reusable host-side lowering artifact is justified. The
   application-side staging owner still has to call the now-complete
   context-to-specialization-to-stage contract when that runtime integration front is
   connected.

---

_Original lines 282–317:_

   **Front 7 routing friction resolved (2026-10-21):** `ConfiguredGraph` already keeps
   the authored connection segments and structural bundle information. GraphJit will
   traverse that structure once while it builds ordinary connection plans. It will not
   retain another general route graph. Each concrete source dependency can contain at
   most one detach. Repeated serial detaches are errors because both cannot be
   necessary to break cycles on the same dependency. The existing concrete-graph
   validation that rejects unnecessary detaches remains authoritative after bundle
   expansion.

   **Front 7 non-detached routing implemented in source (2026-10-21; human
   verification pending):** GraphJit now traverses subgraph boundaries and tiled
   bundles during connection analysis. Execution and lowering inventory only concrete
   primitives. Sample routes use one fused coefficient transform in realtime and
   background materialization. Event routes use one concatenated conversion program.
   Tiled sample inputs project after conversion. Tiled event inputs broadcast, and
   tiled event outputs merge. Focused connection-plan tests cover these paths.

   **Front 7 per-source detach implementation (2026-10-22; collaborator verification
   pending):** configured sample channels and event sources now own their optional
   detach settings. Structural traversal carries those settings to concrete sources
   while it fuses sample transforms and event conversion programs. GraphJit validates
   and binds each removed dependency separately. Equal settings across all event
   sources retain one shared feedback buffer. Mixed settings keep source-index data
   for ordinary branches selected from retained producer-group storage. Each detached
   branch reads the exact callback-local or source-converted representation that feeds
   the producer-group merge, and ordinary and delayed streams merge immediately before
   the consumer. The event conversion still runs once after that merge. Event fan-in formed from existing
   `EventPortRef` values preserves each expression's detach settings. Filtered runtime
   helper tests cover every sequence/ring source and target combination. A full
   GraphJit fixture covers an ordinary acyclic source combined with one detached SCC
   source. The rejected conversion-split model is
   preserved in
   [`historical/front_7_single_route_detach_split_false_start.md`](historical/front_7_single_route_detach_split_false_start.md).
   The superseded implementation that filtered detached branches out of the sorted
   producer-group sequence is preserved in
   [`historical/front_7_merged_event_detach_filter.md`](historical/front_7_merged_event_detach_filter.md).

---

_Original lines 353–364:_

   **Front 7 detach semantics correction (2026-10-21):** `detach()` marks dependencies
   that GraphJit removes to break a cycle. It does not create a storage operation.
   Therefore, equal detach settings do not need an authored identity.
   `g.tile<stereo>(l, r).detach(1)` and
   `g.tile<stereo>(l.detach(1), r.detach(1))` must produce the same configured
   representation. A mixture of detached and undetached sample contributions needs
   per-contribution detach settings if Front 7 accepts it. Storage planning remains
   free to combine or separate retained values. Calling `detach()` on an expression
   that contains any detached contribution is an error, including when the settings
   are equal. The superseded identity proposal is
   preserved in
   [`historical/front_7_detach_identity_false_start.md`](historical/front_7_detach_identity_false_start.md).

---

_Original lines 374–414:_

   **Front 7 verification follow-up (2026-10-22; collaborator re-run pending):** the
   first complete 572-test run passed 555 tests. A preserved event fan-in target had a
   linear transient lifetime even though `EventMergePlan::preserve_existing_target`
   extends it across repeated slices of one cyclic `ExecutionRegionPlan`; its lifetime
   now covers the complete SCC region, which prevents earlier primitives on the next
   slice from overwriting the accumulated sequence through arena reuse. Tock-only
   primitives are also excluded from realtime sample/event binding records and from
   disconnected Tick sample/event, transient-lifetime, and execution-operation
   planning; their ports use the supplied `BackgroundNodeCall` bindings. Projected
   sample-detach, migration-identity, producer-home region-count, conversion-count,
   packed-stack diagnostic, and no-op transition tests now assert the current
   representation. No extra realtime operation was added. Human compilation and
   full-suite verification remain pending.

   **Second Front 7 verification follow-up (2026-10-22; collaborator re-run pending):**
   566 of 572 tests passed. Routed sample-feedback alignment identities no longer have
   the old `:samples` suffix, so the two migration-test lookups now match the current
   identity. Mixed event detach now appends from the exact per-source representation;
   it does not keep a numeric cursor into a sorted fan-in sequence where a later SCC
   slice can insert an event before that cursor. Retained event-input realizations now
   record which output-latency requirements supply their producer-group future
   interval. A supplemental cold `EventRealtimePortStateTransfer` seeds each surviving
   future into that input storage at cutover; steady callback-local merging is
   unchanged and does not duplicate retained events. The compact-retention test
   matches each output/input realization to its own persistent region. Raw-output
   costing also includes the callback-local telemetry sequence when
   full `NodeStorage` is selected, so an unavoidable stack limit reaches the final
   packed-stack diagnostic. Collaborator compilation and full-suite verification are
   pending.

   **Front 7 full-suite verification and adversarial completion audit (2026-10-22):**
   the next collaborator run compiled and passed all 572 tests. New focused tests now
   cover four previously unexercised Front 7 contracts: rejection of two serial
   detach records revealed by subgraph-boundary expansion, per-source rejection of an
   unnecessary detach in a connection that also contains a necessary detach, and
   exact-generation migration of compiler-owned activity/TTL state. Event activity now
   also requires empty input windows to remain skippable and a later non-empty input
   window to wake the primitive. The tests do not change source semantics. Their
   collaborator build and execution remain pending.
   Front 7 is source-complete at its current dependency boundary; normalized block
   replayability remains ordered after Front 2's normalized batch operations.

---

_Original lines 627–635:_

## Detached sample delay while scrubbing

The project delay knob sends a connection edit for each accepted position. The
working ring has a power-of-two capacity, but `SampleConnectionPlan` carries the
exact detach delay. GraphJit uses it in the consumer binding, routed sample
composition, `SequentialCoverageSource::read_latency`, and the extent of the
input's in-flight state. Compact carry also stores an exact retained extent.
Making only the consumer binding adjustable would leave those other uses at the
old delay.

---

_Original lines 652–661:_

`SampleFeedbackQueue` implements the bounded delivery tags for a ring indexed by
destination position. It keeps authored absence distinct from a fresh position
and invalidates a discarded or newly exposed tail without touching its sample
bytes. The tag storage costs four bits per frame. This is a lower-layer
implementation milestone. GraphJit still runs the fixed-delay feedback plans.
The next step is to route each editable detach's finalized contributions into
the destination-indexed queue, then carry its live end and resolved history into
`PreparedRealtimePortStateTransition`. Existing transition windows use the
compile-time `RealtimePortStateRequirement::in_flight_samples`. They need the
queue end at activation when a live edit can change it after preparation.
