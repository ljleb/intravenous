# Continuous value type matching before implicit wire conversions

_Historical. Preserved 2026-11-28 when the owner approved direct-match priority
and implicit conversions declared by closed type extensions. The replacement is
[Continuous port values](../random_access_port_data_direction.md#implicit-conversions-on-wires)._

From `random_access_port_data_direction.md`, section 6:

> The initial direction does **not** add implicit conversions between registered value
> types. A direct connection requires the source and target to resolve to the same value
> type. When a representation change is useful, an explicit conversion/DSP node owns its
> rounding, overflow, precision and other semantic choices. This is intentionally
> conservative: a one-way implicit conversion such as `Sample -> FractionalGlobalIndex` can be
> added later without changing either type's representation if experience shows that it
> is universally useful. A semantic transform such as waveform <-> FFT remains a DSP
> node rather than an implicit type conversion.

From the same document, “Static port shape and instance-dependent constraints stay separate”:

> An instance may also anchor one alternative from configuration. The graph-wide solve
> intersects all such finite domains and equalities. An empty intersection is a graph
> constraint error; a value-type variable that is still ambiguous when lowering needs a
> constructor/UI/module choice rather than an arbitrary compiler-selected default.

From `graph_jit_direction.md`, “Planned value-type, port-size, pace, history,
latency, and Coverage-ordering constraint analysis”:

> An instance may also anchor one alternative from constructor/module configuration.
> Empty intersections and still-ambiguous required value types reject the graph revision;
> GraphJit does not silently select a preferred type. The initial design also performs no
> implicit conversion between distinct registered value types: an explicit conversion or
> DSP node is required when source and target types differ.
