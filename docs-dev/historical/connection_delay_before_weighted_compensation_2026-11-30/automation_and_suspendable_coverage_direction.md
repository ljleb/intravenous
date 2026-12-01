# Prior timing text: automation_and_suspendable_coverage_direction.md

_Status: historical, non-normative. Source: `docs-dev/automation_and_suspendable_coverage_direction.md` at `c312a8cc`; preserved 2026-11-30._

[Current source document](../../automation_and_suspendable_coverage_direction.md) · [Replacement timing design](../../connection_delay_and_weighted_compensation_direction.md)

The following original excerpts preserve the superseded timing text and surrounding context. Source line numbers refer to the original document. Relative links in the original text are relative to its original location.

---

_Original lines 437–441:_

Tick nodes in a feedback SCC have effective full live coverage. The configured
nodes retain their rules. Explicit semantic SCC membership excludes ordinary
background Tick replay even when every member is intrinsically replayable.
An initialized `.detach()` remains part of realtime scheduling. Published
recordings can supply historical data without replaying the feedback producer.
