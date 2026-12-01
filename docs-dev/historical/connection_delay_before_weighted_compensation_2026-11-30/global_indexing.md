# Prior timing text: global_indexing.md

_Status: historical, non-normative. Source: `docs-dev/global_indexing.md` at `c312a8cc`; preserved 2026-11-30._

[Current source document](../../global_indexing.md) · [Replacement timing design](../../connection_delay_and_weighted_compensation_direction.md)

The following original excerpts preserve the superseded timing text and surrounding context. Source line numbers refer to the original document. Relative links in the original text are relative to its original location.

---

_Original lines 221–227:_

Tick generation migration also preserves the physical Sequential cursors for surviving
pace domains. Fresh representations begin with initialized prehistory; migrated
representations retain their authored frontier. A generated writer must not overwrite
fresh initialized prehistory with unauthored producer storage merely because both
representations have allocated ring slots. The frontier is one saturating extent per
revising producer and is shared by all of that producer's detached branches; it is not
per-connection validity state.
