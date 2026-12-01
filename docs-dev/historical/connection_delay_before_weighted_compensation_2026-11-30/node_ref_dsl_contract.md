# Prior timing text: node_ref_dsl_contract.md

_Status: historical, non-normative. Source: `docs-dev/node_ref_dsl_contract.md` at `c312a8cc`; preserved 2026-11-30._

[Current source document](../../node_ref_dsl_contract.md) · [Replacement timing design](../../connection_delay_and_weighted_compensation_direction.md)

The following original excerpts preserve the superseded timing text and surrounding context. Source line numbers refer to the original document. Relative links in the original text are relative to its original location.

---

_Original lines 105–110:_

GraphBuilder lowers bundle ports to concrete ports only when creating concrete
edges, detach nodes, public outputs, or execution metadata. Native/tiled
boundaries are structural GraphJit routing: channel projection, permutation,
duplication, composition, and representation conversion lower directly rather than
through authored `ChannelPack`/`ChannelUnpack` nodes. Matching tiled ports may lower
to matching mono edges only when their channel types, not merely their widths, match.

---

_Original lines 117–190:_

- `g.node<"stable.id">(args...)` is the normal source-facing node-construction
  operation. It resolves a registered `IV_NODE` or `IV_MODULE` synchronously
  and returns `NodeRef`; its public result does not disclose which provider
  kind supplied the ID.
- `g.node<"stable.id", ChannelType>(args...)` requests a tiled registered
  `IV_NODE` bundle or a tiled `IV_MODULE` subgraph and still returns `NodeRef`.
  Every sample input/output of a tiled IV module must be
  mono so the enclosing bundle can promote matching ports consistently. If
  that condition is not met, the entire node-construction call fails without
  adding its attempted module children to the caller's graph.
- `g.node<Type>(args...)` constructs a private leaf by C++ type, or creates a
  subgraph from a class with `build_graph(GraphBuilder&) const`.
  `g.node<Type, ChannelType>(args...)` tiles a private leaf.
  See [Node Definitions and Instances](./node_definitions_and_instances_direction.md#future-package-identity-publication-and-type-construction-2026-11-15-clarification)
  and the [earlier DSL](historical/node_construction_before_package_private_types_2026-11-19.md).
- `g.subgraph(...)`, embedding, and module loading return `NodeRef` to one
  subgraph bundle.
- Tiled bundle construction requires a multichannel layout. Mono arithmetic
  creates one concrete node. `g.tile<mono>(source)` reuses the existing mono
  sample expression, including its connection settings.
- `ref(...)`, `connect_input`, and `connect_event_input` connect positional or
  named inputs. Named resolution is bundle-level for erased refs and static
  where typed information is available.
- `ref[i]` and `ref["name"_P]` select outputs. Typed refs preserve output
  channel/layout information; erased refs return an erased bundle port.
- In a sample context, a node ref selects its first sample output. An implicit
  conversion to `SamplePortRef` fails if it has no sample output. The output
  name is irrelevant. It does not need to be named `"main"`.
- In an event context, `event_port()` selects the first event output and fails
  if there is no event output. The event output name is irrelevant.
- An unqualified node argument to a node call, chaining operation, or public
  `outputs(...)` selects its first declared output across both kinds. An event
  output declared before the sample outputs is therefore the default.
- An unnamed Sample output in `outputs(...)` is named `value`. Unnamed
  channel assignments also use `value` as their shared port name. To keep the
  previous name for an existing project, declare the output as `"main"_P`
  explicitly. Projects that adopt the new name must update stored connections
  and output gains that refer to the old name.
- Named bindings select a kind: `"audio"_P = node` selects the first sample
  output, and `"points"_F = node` selects the first event output. Explicit
  output selection chooses a different source port when needed.
- `output_port_at(position)` returns the port kind and its index within that
  kind for one position in the mixed output declaration list. Existing sample
  and event indices remain separate.
- `std::get<I>(ref)` is available only for typed concrete/tiled refs with a
  constexpr output tuple; it is not available on erased `NodeRef`.
- `tiled[channel]` selects a concrete typed node; `tiled[port][channel]`
  selects a promoted-port channel.
- Sample/event chaining operators require exactly one matching target input.
  Bare node chaining returns the target node reference, so the next operation
  can select its first declared output across both kinds. Chaining from an
  explicit port returns the target's first output of the matching kind, or
  passes through the source port if the target has no output of that kind.
- Arithmetic creates ordinary builder nodes. Typed ports preserve channel type
  and layout; incompatible channel representations fail rather than silently
  flattening or selecting channels.
- Binary Sample arithmetic (`+`, `-`, `*`, and `/`) is pointwise and
  replayable. Outside a feedback component, the result has the union of its
  operands' coverages. Each absent operand still resolves through its
  Sequential input. For example, in `a | (a + b) | c`, the sum yields to
  `c` where both operands have a known gap.
- `a | b | c` creates a reusable Sample signal. At each value position it selects
  the first source with coverage. A covered zero counts as a value. A known gap
  advances to the next source, and unprepared data follows the ordinary Tick
  delivery rules. The acyclic output has the union of the source coverages.
  A scalar operand is a full-coverage constant. Use the result in named or
  positional connections or publish it through `outputs(...)`.
- `port.detach(loop_extra_latency)` detaches a sample or event stream with the declared extra feedback latency; `~port` uses the default latency of one sample. Sample detach also accepts an optional initial sample value. When omitted, lowering chooses the neutral value of one connected downstream sample input (if several differ, either is valid); when supplied, the override is the initial value for the detached sample storage. Bundle outputs are lowered first.
- `GraphBuilder::outputs(...)` and `SubgraphBuilder::outputs(...)` accept sample
  and event outputs in the same call. For example,
  `g.outputs("value"_P = curve, "points"_F = points)` declares a sample output
  followed by an event output. The public boundary retains this declaration
  order through subgraph use and graph serialization. Multiple outputs require
  names. Their symbolic/bundle identity never becomes a tile identity.
