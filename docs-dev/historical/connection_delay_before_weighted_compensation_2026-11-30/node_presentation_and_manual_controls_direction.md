# Prior timing text: node_presentation_and_manual_controls_direction.md

_Status: historical, non-normative. Source: `docs-dev/node_presentation_and_manual_controls_direction.md` at `c312a8cc`; preserved 2026-11-30._

[Current source document](../../node_presentation_and_manual_controls_direction.md) · [Replacement timing design](../../connection_delay_and_weighted_compensation_direction.md)

The following original excerpts preserve the superseded timing text and surrounding context. Source line numbers refer to the original document. Relative links in the original text are relative to its original location.

---

_Original lines 289–319:_

Hold Alt when dropping a new connection or moving an existing end to set the
connection's feedback detach. The cursor cable and the compatible drop preview
use dashes while Alt requests a detach. Alt-click an endpoint port to toggle an authored
connection. If several connections at that port can be toggled, open the port's
connection chooser. Toggling preserves the connection ID and both endpoint
selectors. A newly detached connection uses one sample of extra loop latency,
following `port.detach()` in the [node-reference DSL](./node_ref_dsl_contract.md#expression-rules).
Draw detached connections dashed with the usual endpoint gradient, including
a shared wire that contains a detached connection. Error highlighting takes
precedence. Draw pending ordinary wires dotted. GraphJit validates the
feedback path against the realized graph.

The port connection chooser shows a **Feedback delay** knob on each
detached connection. The knob and socket use the regular port control layout,
including the socket cutout around the knob. When a port has one detached
connection, the same control appears in the port popover. When a row also has
a manual value knob, it remains available on the other side of the label.
The delay knob and its enlarged preview use a left-to-right gradient. On an
input, the gradient runs from saturated green to the socket's yellow. On an
output, it runs from the socket's blue to saturated green.
The enlarged preview title uses `Port name | Feedback delay`.
The editor uses the full display name in knob titles and status hints.
In a port row it uses the short name when the full name exceeds the available
width. If neither fits, the row ellipsizes the label. Generated positional
ports use their generated label or port number.
[Earlier optional-label design](historical/optional_port_display_name_2026-11-25.md)
The value below the knob is in samples.
The delay knob sends whole-sample updates during a scrub. While a write
is in flight, keep the latest requested delay so a fast scrub cannot queue
obsolete values.
Each accepted write uses the same undo history as other connection edits.

---

_Original lines 440–444:_

When GraphJit rejects a feedback cycle, show a compilation error in the graph
editor and mark the participating connections and their sockets red. Include
source-authored connections and their folded sockets wherever they are visible.
Use a stronger mark for the connection just added or moved if it participates
in the failure. Highlighting follows the current configured generation.

---

_Original lines 1269–1273:_

The owner selected module-input support as part of the first Vue manual-control
feature. A manual value on a module's public input enters at that input, before
its internal routing and channel conversions. It is not a replacement for the
values of whichever internal leaf inputs happen to consume it. Internal fanout,
projection, conversions, and detach operations retain their semantics.
