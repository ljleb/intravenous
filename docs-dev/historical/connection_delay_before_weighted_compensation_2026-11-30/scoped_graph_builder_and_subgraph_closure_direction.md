# Prior timing text: scoped_graph_builder_and_subgraph_closure_direction.md

_Status: historical, non-normative. Source: `docs-dev/scoped_graph_builder_and_subgraph_closure_direction.md` at `c312a8cc`; preserved 2026-11-30._

[Current source document](../../scoped_graph_builder_and_subgraph_closure_direction.md) · [Replacement timing design](../../connection_delay_and_weighted_compensation_direction.md)

The following original excerpts preserve the superseded timing text and surrounding context. Source line numbers refer to the original document. Relative links in the original text are relative to its original location.

---

_Original lines 474–479:_

- sample/event connection ports in an ancestor/outside scope;
- public output expressions that reference outside bundles;
- detach/feedback expressions that reference outside the subtree;
- symbolic/introspection membership that cannot be represented locally;
- configuration objects containing illegal live builder/session references;
- any equivalent future graph-semantic reference.

---

_Original lines 520–522:_

Registered `g.node(...)` calls currently rely heavily on detached configuration
and frozen embedding. After this migration, cache lookup and live construction
must be separated.

---

_Original lines 783–788:_

- append/copy the configured graph's local bundles into the live session;
- translate configured-local handles to fresh live handles;
- import sample/event connections, detach state, public boundary data,
  annotations, symbolic-node state, and nested scope identity;
- return explicit translation/embedding information where project matchers need
  it.
