# Prior timing text: project_playback_and_presentation_grids_direction.md

_Status: historical, non-normative. Source: `docs-dev/project_playback_and_presentation_grids_direction.md` at `c312a8cc`; preserved 2026-11-30._

[Current source document](../../project_playback_and_presentation_grids_direction.md) · [Replacement timing design](../../connection_delay_and_weighted_compensation_direction.md)

The following original excerpts preserve the superseded timing text and surrounding context. Source line numbers refer to the original document. Relative links in the original text are relative to its original location.

---

_Original lines 98–108:_

Pausing, seeking, resuming, and explicit foreground relocation never
implicitly clear Tick `State`, Sequential history, delay/feedback state, or
physical storage cursors. From the perspective of an operation that does not
inspect `ctx.index`, successive successfully executed Tick values form one
continuous history; global-coordinate segments are joined at transport seams.
Each port still projects the selected global interval onto its resolved pace
lattice. The same shared relocation applies to **every** foreground Tick node:
there are no per-node, per-recorder, or independently advancing foreground
project cursors. While running, a requested foreground relocation must also
relocate the playhead (or be rejected as a separate operation), rather than
breaking alignment.

---

_Original lines 130–137:_

Shift+R invokes **Reset Graph State** for the whole graph, regardless of
selection. Prepare a fresh execution generation with its own `NodeStorage`
and `TockStateStorage` while the current graph continues rendering. Construct
fresh `State` objects and run their `initialize()` hooks during preparation.
Reset input and output port history, still-revisable writes within output
latency windows, and in-flight Sample and Event deliveries, including detached
connections. Use the graph's fresh-start semantics, including any authored
initial values in a detached Sample delay.
