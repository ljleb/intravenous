# Prior timing text: graph_builder_embedding_and_matchers.md

_Status: historical, non-normative. Source: `docs-dev/graph_builder_embedding_and_matchers.md` at `c312a8cc`; preserved 2026-11-30._

[Current source document](../../graph_builder_embedding_and_matchers.md) · [Replacement timing design](../../connection_delay_and_weighted_compensation_direction.md)

The following original excerpts preserve the superseded timing text and surrounding context. Source line numbers refer to the original document. Relative links in the original text are relative to its original location.

---

_Original lines 31–36:_

The builder now imports a frozen `ConfiguredGraph` directly; it does not rebuild
a temporary child `GraphBuilder`. Live-child and frozen-child insertion use the
same component importer for node bundles, sample/event connections, detach
state, and symbolic-node state. Each frozen placement returns an explicit
`ConfiguredGraphEmbedding` containing the synthetic parent root scope plus
local-to-parent node-bundle/scope and symbolic-node translations.

---

_Original lines 78–81:_

The importer must preserve every semantic component represented by
`ConfiguredGraph`: node bundles, public interfaces, internal sample/event
connections, detach state, symbolic nodes, annotations/source identity, nested
subgraph scope, and tiled-child structure.
