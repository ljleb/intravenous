# Prior timing text: tick_input_union_and_feedback_direction.md

_Status: historical, non-normative. Source: `docs-dev/tick_input_union_and_feedback_direction.md` at `c312a8cc`; preserved 2026-11-30._

[Current source document](../../tick_input_union_and_feedback_direction.md) · [Replacement timing design](../../connection_delay_and_weighted_compensation_direction.md)

The following original excerpts preserve the superseded timing text and surrounding context. Source line numbers refer to the original document. Relative links in the original text are relative to its original location.

---

_Original lines 57–60:_

Use the semantic dependency graph, including authored `.detach()` edges, to
identify feedback strongly connected components (SCCs). A feedback component
contains multiple mutually dependent nodes or an actual self-loop; singleton
acyclic components are not feedback.
