# Prior timing text: output_capabilities_and_background_demand.md

_Status: historical, non-normative. Source: `docs-dev/output_capabilities_and_background_demand.md` at `c312a8cc`; preserved 2026-11-30._

[Current source document](../../output_capabilities_and_background_demand.md) · [Replacement timing design](../../connection_delay_and_weighted_compensation_direction.md)

The following original excerpts preserve the superseded timing text and surrounding context. Source line numbers refer to the original document. Relative links in the original text are relative to its original location.

---

_Original lines 313–320:_

A `.detach()` connection is a stateful Sequential feedback delay with initialized
history. It belongs to realtime scheduling, not background replay. Even if its
neighboring Tick computations qualify intrinsically for replay, an unresolved
feedback SCC cannot be contextually replayed through its stateful delay.
GraphJit schedules the feedback SCC on the audio thread. Its Tick members have
effective full live coverage. Their authored rules remain part of the
configured graph. Explicit semantic SCC membership excludes ordinary
contextual background replay. The override is local to feedback SCCs.
