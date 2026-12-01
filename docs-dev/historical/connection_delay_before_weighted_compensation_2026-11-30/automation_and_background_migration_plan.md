# Prior timing text: automation_and_background_migration_plan.md

_Status: historical, non-normative. Source: `docs-dev/automation_and_background_migration_plan.md` at `c312a8cc`; preserved 2026-11-30._

[Current source document](../../automation_and_background_migration_plan.md) · [Replacement timing design](../../connection_delay_and_weighted_compensation_direction.md)

The following original excerpts preserve the superseded timing text and surrounding context. Source line numbers refer to the original document. Relative links in the original text are relative to its original location.

---

_Original lines 361–369:_

Owner framing: this is an unimplemented part of the existing coverage semantics
at the Sequential execution boundary, not a missing product decision. Three
states stay distinct: known uncovered (apply the declared fallback), covered and
materialized (use the upstream value), and covered but not materialized (missing
data; a separate playback-underrun concern that never activates manual
fallback). Warm and cold caches must not change whether a position is covered.
Fallback applies only where the **aggregate** of all contributions reaching
the destination is uncovered, after their latency, detach, pace, and channel
routing. Coverage transitions may occur inside a block.

---

_Original lines 656–664:_

The current source is an unfinished feature, not a tested checkpoint. Besides
the earlier transport changes, it now contains normalized coverage predicates,
coverage references retained through sample composition/detach planning, and
initial composition masking. Direct input resolution, manual fallback, module
resolution, event filtering, coverage selection for live versus recorded input
views, and code-replacement compatibility still need completion. The static
persisted-output declaration check is separate and complete in source. The
added tests cover that check and snapshot transport only. No build or test was
run; `git diff --check` passes.

---

_Original lines 802–810:_

Observed source constraint, 2026-11-15:
`populate_background_topology()` adds `input_union` and authored forward
coverage to the forward dependency graph. `BackgroundCoverageState` records
coverage over global indices. A Tick/ephemeral output feeding its own
Sequential input through `detach()` can therefore require coverage from prior
Tick execution. The existing background DAG rejects the resulting recursive
forward-coverage dependency. Adding coverage history to delayed signal storage
would be a further representation and realtime-cost decision, not an automatic
consequence of reusing the background planner.

---

_Original lines 1075–1105:_

- Four compile failures, "sample port planning left an unresolved primitive
  port": the final binding validation still required a slot-fed input without
  history to read its slot directly. Coverage resolution now gives such an input
  a private timeline whenever its source can be sparse, and the root already
  stages it there. The validation accepts that timeline.
- "Sample input timeline references an invalid buffer" (automation window): the
  coverage-resolution loop requested a timeline before a realtime-only
  connection's binding received its layout and history, so the request recorded
  the default stereo layout. It now takes both from the connection first.
- "Sample target channel has more than one source" (summed module boundaries):
  `resolve_module_inputs()` rewrote each authored connection into a public input
  so that it targeted the stage. Several connections into one public input then
  reached target normalization as separate whole-port routes. Authored
  connections now keep their public-input targets. Each stage instead reads the
  boundary's internal side of its public input, so structural routing sums the
  contributions with their conversions and detaches, as at any module boundary.
  A disconnected public input leaves its stage input disconnected, and a
  partially connected one connects only its connected channels.
- Three playback aborts on unknown coverage: the `TickPlayback` test harness
  published materialized windows without output coverage. It now publishes the
  coverage those windows imply for each upstream output, as a transaction would.
- Wrong live values with a nonzero neutral value
  (`ReplayResolvesStoredManualFallbackBeforeModuleFanout`): the fixture declared
  `neutral_value = 0.125` with additive combination. The authored contract
  requires the neutral value to be the combiner's identity, and Sequential
  fan-in reduces from it. Live slot playback did so (0.125 + 4); replay assigned
  the single contribution (4). An agent change that made the slot assign its
  first contribution broke the two `TickInvocationWorkspace` regressions that
  document the neutral-seeded reduction, so it was reverted. The fixture now
  pairs its nonzero neutral with `a + b - 0.125`, whose identity it is; the
  expected explicit-participation values follow that combiner.

---

_Original lines 1149–1151:_

Not yet implemented: skipping the stage's per-block copy when no consumer
retains history. Composed or converted consumers (for example a tile with a
constant zero) and detached consumers keep aliasing the stage output.
