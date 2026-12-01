# Prior timing text: dsp_execution_storage_glossary.md

_Status: historical, non-normative. Source: `docs-dev/dsp_execution_storage_glossary.md` at `c312a8cc`; preserved 2026-11-30._

[Current source document](../../dsp_execution_storage_glossary.md) · [Replacement timing design](../../connection_delay_and_weighted_compensation_direction.md)

The following original excerpts preserve the superseded timing text and surrounding context. Source line numbers refer to the original document. Relative links in the original text are relative to its original location.

---

_Original lines 88–95:_

**Tick** (`tick()`/`tick_block()`) names realtime sequential execution, including
stateful `.detach()` feedback; **Tock** (`tock_coverage()`) names background
position-addressed evaluation. Tick declares only Sequential outputs; Tock
declares only Region or Coverage outputs. Both share Computed/Buffered
realization. One concrete primitive has one primary callback domain; modules
compose domains. A deterministic, eligible Tick computation
may be contextually replayed off-thread, but that does not make a `.detach()`
feedback cycle replayable.

---

_Original lines 248–251:_

The **semantic dependency graph** contains the logical sample/event dependencies
needed to reason about semantic cycles. It is independent of output production,
input access, and scheduling mechanism. Explicit detach/feedback edges remain
semantic dependencies even when they are removed from same-Tick scheduling.

---

_Original lines 705–725:_

**Node-owned port state** is the semantic history/latency state of a surviving
concrete node's ports across graph revisions. A Sequential input owns its resolved
history and its in-flight values: the values its sources have finalized that its
read delay beyond their latency, whether compiler-owned compensation or an authored
`detach()` delay, has not yet let it read. (The superseded input
wording is preserved in
[historical/input_owned_history_only_2026-11-08.md](historical/input_owned_history_only_2026-11-08.md).)
A Tick sample output owns its last `history + latency` authored values before
its next tick, each filed at the index it was authored for; latency marks the newest of
them as still revisable. A Tick event output owns the events at its last
`history + latency` positions before its next tick; latency marks the newest of those
positions as still open to further events. (The superseded sample-output finalization-index wording is preserved in
[historical/tick_output_finalization_index_2026-11-07.md](historical/tick_output_finalization_index_2026-11-07.md),
and the superseded event-output latency/future-window wording in
[historical/event_output_future_window_2026-11-09.md](historical/event_output_future_window_2026-11-09.md).)
Sample and event streams follow one lifetime and ownership model; they differ only in
what one position holds, what a fresh position holds, and how contributions to one
position combine.
This is an **as-if private state** rule: storage lowering may alias or share the data with
producer timelines or other representations, but graph replacement must preserve the
same observable state that private node-local storage would have preserved.
