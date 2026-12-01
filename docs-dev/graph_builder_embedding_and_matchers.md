# GraphBuilder Embedding, Hierarchy, And Project Port Matchers

> **2026-11-30 accepted design change:** [Connection Delay And Weighted Latency Compensation](./connection_delay_and_weighted_compensation_direction.md).
> Preserve authored logical delay metadata when importing/expanding connections. References to detach metadata describe the current source; the new timing must be solved on the complete realized graph, not separately at each imported boundary.
> [Pre-change snapshot](./historical/connection_delay_before_weighted_compensation_2026-11-30/graph_builder_embedding_and_matchers.md).

_Status: direct frozen-graph embedding, explicit handle translation, and the revised
Front 9 `ProjectNodePortMatcher` resolver are implemented. The resolver uses direct
scope lookup, named tiled children, and no `ProjectSubgraphSelector`. Structured
persistence and wire adapters remain follow-up work._

This document supplements [graph_builder.md](./historical/graph_builder.md),
[Earlier symbolic node design](./historical/virtual_nodes_channel_aware_graph_direction.md),
and [project_graph_application_architecture.md](./project_graph_application_architecture.md).

The implemented live-child/frozen-child importer described here is the current
checkpoint. The planned post-GraphJit/executor builder redesign is documented
in [scoped_graph_builder_and_subgraph_closure_direction.md](./scoped_graph_builder_and_subgraph_closure_direction.md).
That later design keeps direct `ConfiguredGraph` import, but replaces newly
constructed live child graphs with zero-copy same-`BuilderSession` nested-scope
finalization. It is intentionally deferred until the runtime work has landed and a
substantial optimization/profiling iteration has been completed.

## Implemented embedding checkpoint

> **Front 12 status (2026-11-06):** the scoped-builder migration is implemented and
> verified (Front 12 closed). A newly constructed module scope is finalized in place
> in its `BuilderSession`; only frozen `ConfiguredGraph` placement still goes through
> the importer described below. A registered-definition cache hit places the cached
> contents directly in the caller's scope without a synthetic wrapper subgraph, and
> imported symbolic-node IDs are qualified by their placement path or by their
> subgraph handle relative to the enclosing module, rather than by a session handle.
> The text below records the checkpoint that preceded the migration.

The builder now imports a frozen `ConfiguredGraph` directly; it does not rebuild
a temporary child `GraphBuilder`. Live-child and frozen-child insertion use the
same component importer for node bundles, sample/event connections, detach
state, and symbolic-node state. Each frozen placement returns an explicit
`ConfiguredGraphEmbedding` containing the synthetic parent root scope plus
local-to-parent node-bundle/scope and symbolic-node translations.

Imported symbolic-node records are cloned/remapped one-for-one and receive a
scope-qualified introspection ID. Their source and type identities remain
unchanged. This is deliberate: two embeddings of the same cached configured
graph may contain the same local symbolic declaration, but lowering must not
coalesce those declarations back into one root-scope symbolic node. Nested
subgraph bundles and tiled child bundles continue to translate through the
node-bundle mapping.

`GraphConnections` now consumes these preserved identities through structured project
matchers and `resolve_project_node_path()`. The implemented path uses scope-local
`ProjectSymbolicNodeSelector`, indexed
`ProjectSymbolicMemberSelector`, and named `ProjectTiledChildSelector` records. A selected
symbolic node supplies the route into its backing subgraph. The semantic path does not
use `ProjectSubgraphSelector`. The port matcher remains separate and selects a port plus
an optional sample channel.

The remaining work in this document is persistence/wire encoding for those
structured matchers plus richer compound-path/adversarial coverage as graph
shapes become more varied.

## One embedding mechanism

> **Current implementation note:** the shared live-child/frozen-child importer in
> this section remains the implemented checkpoint. In the later scoped-builder
> design, only frozen `ConfiguredGraph` placement needs import/remap; a newly
> constructed live child already resides in the parent `BuilderSession` and is
> finalized in place. The lower-level component remapping rules remain reusable.

`ConfiguredGraph` must be directly embeddable into a parent `GraphBuilder`.

Do not rebuild a temporary `GraphBuilder` from a frozen graph merely to call an
existing child-embedding API. Instead, factor the current child graph importer
so both sources use one semantic remapping implementation:

```text
live child GraphBuilder state --\
                                -> child graph importer/remapper -> parent
frozen ConfiguredGraph --------/
```

The importer must preserve every semantic component represented by
`ConfiguredGraph`: node bundles, public interfaces, internal sample/event
connections, detach state, symbolic nodes, annotations/source identity, nested
subgraph scope, and tiled-child structure.

## Local handles remain local

Handles inside a cached `NodeInstance` are stable within that frozen configured
graph. They must not be rewritten when the graph is embedded.

Every embedding returns an explicit local-to-parent translation object.
Embedding the same cached instance twice therefore produces two mappings:

```text
cached local bundle 7
    |
    +-- embedding A -> parent bundle 31
    |
    `-- embedding B -> parent bundle 68
```

The mapping should cover every kind of identity needed by recursive project
path resolution, not only a root bundle offset. At minimum this includes:

- graph/scope handles;
- symbolic-node handles;
- node-bundle handles;
- concrete child-node handles where separately represented;
- tiled child identity.

The exact representation may use compact offsets where the mapping is truly
contiguous, but callers should consume an explicit translation API rather than
reconstructing offsets ad hoc.

## Preserve scope-local symbolic-node identity

Explicit nested child navigation is required by persistent project connections and
configuration references.

Current behavior that imports child symbolic nodes into one flattened parent
identity space is insufficient. A symbolic identity named `filter` inside two
different child scopes must remain distinguishable.

`GraphBuilder` and `ConfiguredGraph` therefore need an explicit nested scope model. The
representation can evolve, but it must preserve these invariants:

> Symbolic-node identity is resolved relative to a graph/subgraph scope, and
> embedding preserves the complete scope tree.

> `ProjectSymbolicNodeSelector` examines only direct symbolic nodes in the current subject
> scope. It does not search descendant scopes.

A conceptual structure is:

```text
root scope
  symbolic "voices"
    direct member 0 -> child subgraph scope
      symbolic "filter"
    direct member 1 -> child subgraph scope
      symbolic "filter"
```

Those two `filter` symbolic nodes are different path targets even if their local
source/type identity is the same.

## Direct-member order is stable identity

A symbolic node can represent several direct members. Once project persistence
can select a member by index, that order is externally observable stable
identity.

Reload/reconfiguration may replace the concrete implementation represented by a
member, but surviving semantic members must not be arbitrarily reordered.

Builder/configured-graph tests should make this invariant explicit.

The list of symbolic memberships on a bundle also preserves acquisition
order. Each entry refers to a symbolic record whose own member order is
independent of the bundle's list. Embedding translates the membership
handles in place so a later alias retains its priority even when its
record was created earlier by a different bundle.

## Tiled child structure is first-class

A tiled node bundle represents separately selectable child nodes. The builder
must preserve that distinction structurally rather than forcing later code to
infer it from port channel counts or an ad-hoc side table.

A project path needs two different selectors:

1. A `ProjectTiledChildSelector` chooses a tiled child by a stable semantic name such as
   `left`, `right`, `middle`, or `side`.
2. A port-channel selector chooses one concrete channel of a sample port on the nodes
   that the path matched.

Those operations are not interchangeable.

For example, these have different meaning:

```text
...#left / port "main" / channel 0
```

and:

```text
... / port "main" / channel 1
```

The first selects a tiled child node before selecting a port. The second stays
on the current matched node and selects a port channel.

### Member ports of the tiled channel type (planned)

_Direction stated by the repository owner on 2026-11-13; not implemented._

Today every sample port of a tiled member must be mono: each member's mono
output becomes one channel of the tiled node's output, and each mono input one
channel of its input. Tiling a module node whose output is already stereo is
therefore rejected.

A member may also expose sample ports of the **tiled channel type itself**:

- such an output of the tiled node is the **channel-wise sum** of the members'
  outputs, for example two stereo pan voices tiled to stereo produce one stereo
  output; and
- such an input of the tiled node is **broadcast channel-wise** to the same
  input of every member.

Sample ports of any other non-mono channel type stay rejected, so the semantics
are not extended further before a requirement calls for it. The validation that
enforces the mono rule today is in `GraphBuilderState` (tiled module members)
and `GraphBuilderNodeBundles` (tiled bundles); the sum and broadcast also reach
connection resolution and lowering.

## `ProjectNodePortMatcher`

Persistent whole-project connections use `ProjectNodePortMatcher` as the named
concept. Do not introduce a parallel generic port-address term for the
same role.

A matcher has three conceptual fields:

```text
instance id
recursive node-path matcher
port matcher
```

The concrete struct may further separate an optional port-channel selector if
that improves type safety.

The node path is an ordered sequence of semantic selectors. It contains:

- Scope-local `ProjectSymbolicNodeSelector` records.
- Indexed `ProjectSymbolicMemberSelector` records.
- Named `ProjectTiledChildSelector` records.

Each addressable subgraph has a backing symbolic node. Selecting that symbolic node makes
its subgraph the subject of the next selector. The semantic path does not select a
subgraph by its structural kind and index, so it does not contain
`ProjectSubgraphSelector`.

A serialized debug/UI spelling may resemble:

```text
&<uuid>.symbolic-a.symbolic-b[4]#left.symbolic-c:main:0
```

but project state should use structured fields rather than making one string the
normative parser/ABI.

## Matchers are set-valued

`ProjectNodePortMatcher` does not denote exactly one concrete channel.

Each path step transforms a set of candidate nodes and scopes. A symbolic node can
contain several direct members. Later steps apply to every surviving candidate. A
symbolic-node step searches only direct symbolic nodes in each candidate scope.

Conceptually:

```cpp
MatchSet current = embedding.root_set();
for (auto const& step : matcher.path)
    current = apply_step(current, step);
return resolve_port_channels(current, matcher.port);
```

Resolution therefore returns zero, one, or many concrete sample/event ports or
channels.

Zero matches are a normal dangling/unresolved result, not a reason to delete the
persisted connection.

## Connection semantics

A project sample connection contains:

- an explicit output/source channel type;
- a list of output-side `ProjectNodePortMatcher`s;
- an explicit input/target channel type;
- a list of input-side `ProjectNodePortMatcher`s.

All concrete channels selected by output-side matchers contribute to the source
expression and are summed according to ordinary graph connection semantics.
That source is then applied/broadcast to all concrete channels selected by the
input-side matchers.

Channel type/layout conversion remains explicit graph semantics; matcher
resolution itself should not silently redefine channel type.

Equivalent event-port matcher structures are implemented using event type
identity rather than sample channel type.

## `GraphConnections` transaction

`GraphConnections` receives a root builder only after `NodeInstances` has
finished embedding the complete requested node set for the current transaction.
It also receives the complete external instance-id -> embedding mapping and uses
its own complete desired connection set for the transaction. `ProjectGraph` may
carry a mutation/replay batch into the transaction, but it does not duplicate
that canonical connection intent.

It then:

1. consumes the current requested connection batch for this transaction;
2. resolves every ordered semantic path against that complete embedding state;
3. records unresolved diagnostics without deleting desired connections;
4. applies every resolvable cross-node sample/event connection to the same root
   builder;
5. returns one batched result to `ProjectGraph`.

There is no app event from `NodeInstances` directly to `GraphConnections`; both
are invoked once by `ProjectGraph` in the same root-build transaction.

## Matcher/embedding coverage checkpoint

The current frozen-embedding and semantic `GraphConnections` tests cover the
core invariants needed by the in-memory `ProjectNodePortMatcher` model. Before
that matcher model is serialized as persistent/wire state, coverage should
continue to prove at least:

1. a frozen `ConfiguredGraph` embeds through the same importer as a live child;
2. embedding the same frozen graph twice creates distinct parent objects while
   preserving its local identities;
3. the returned translation maps resolve every preserved local object needed by
   project paths;
4. nested symbolic-node scopes survive embedding and remain separate namespaces;
5. direct-member order is preserved;
6. tiled children remain structurally identifiable after embedding;
7. paths can navigate symbolic node -> member -> named tile -> symbolic node repeatedly without a
   structural `ProjectSubgraphSelector`;
8. port-channel selection remains distinct from tile-child selection.
