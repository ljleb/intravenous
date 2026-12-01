# Prior timing text: vue_client_implementation_stages.md

_Status: historical, non-normative. Source: `docs-dev/vue_client_implementation_stages.md` at `c312a8cc`; preserved 2026-11-30._

[Current source document](../../vue_client_implementation_stages.md) · [Replacement timing design](../../connection_delay_and_weighted_compensation_direction.md)

The following original excerpts preserve the superseded timing text and surrounding context. Source line numbers refer to the original document. Relative links in the original text are relative to its original location.

---

_Original lines 416–467:_

- The accepted primary layout has time on the horizontal axis and one child node
  per row, ordered vertically. `TimelineScopePresentation` is the generic
  graph/subgraph presentation. The project root uses the same presentation host
  as its children.
- `GraphEditorProvider` still reads `graph.getScope` through the existing
  `WorkspaceSession`, refreshes on `graph.changed`, and reloads after a server
  restart. The scope contains desired nodes and connections; continuous ports
  include value-type metadata. No second server or graph owner was added.
- The timeline allocates unscaled child display regions. `PresentationHost`
  selects `compact` from width first; otherwise allocated height selects
  `nano`, `mini`, or `editable` unless a host supplies an explicit view choice.
  The height thresholds and initial row heights are provisional layout tuning.
- The initial horizontal scale is 0.01 seconds per CSS pixel, a tuning value.
  Resizing changes the visible time extent without changing that scale. The
  ruler describes display coordinates only, with no fabricated output data or
  playback position. Output observation remains absent.
- The ruler and lanes share a scrolling container so their display regions
  remain aligned when the node list needs a vertical scrollbar. Individual lane
  contents do not require a time grid; the earlier implementation is recorded in
  [Primary Timeline Before The Default Lane](./historical/vue_timeline_before_default_lane_2026-11-12.md).
- The owner's viewport bindings are implemented: native vertical scrolling;
  Alt+scroll vertical zoom; Shift+scroll horizontal scroll; Ctrl+scroll horizontal
  zoom; and held middle-button movement to pan both axes. Zoom anchors at the
  pointer where scroll bounds allow. Wheel line/page units are normalized.
  When modifiers are combined, Ctrl takes precedence over Alt, then Shift.
- In a detached editor, `GraphEditor.vue` consumes Alt key presses and releases
  before the webview forwards them to the VS Code workbench. Graph pointer
  events still carry Alt for zoom gestures. A docked editor forwards Alt as usual.
- Middle-button release, cancellation, lost capture, or window blur ends panning.
  A quick middle click neither changes the viewport nor enables a persistent
  movement mode. No clip-editing, node-reordering, or connection gestures were
  added.
- Ctrl and Alt middle drags use pointer lock to draw a cursor that wraps within
  the timeline viewport. The native helper places the system cursor at the last
  wrapped position after release. If the helper lacks cursor placement support,
  the browser restores the cursor to the press position. If the browser denies
  pointer lock, the drag uses pointer capture.
  [Earlier release behavior](./historical/vue_middle_drag_before_wrapped_cursor_release_2026-11-18.md).
- Plain and Shift middle drags use the same pointer lock. Plain panning wraps
  within the viewport. Shift panning wraps within the visible lane when the
  lane handles vertical panning.
- Horizontal position/scale, lane height, and vertical scroll position are saved
  in the existing frontend layout file under `timeline`. Navigation neither
  modifies project intent nor requests graph compilation. The earlier unbound
  viewport checkpoint is preserved in
  [Startup Status Before Classified Scope State](./historical/vue_startup_status_before_classified_scope_state_2026-11-12.md).
- The old `GraphScopePresentation` canvas source and its stored geometry are
  retained for a future alternative view; the primary timeline neither uses
  those coordinates nor generates new free-position node locations.
- Module-instance scope reads and opening a child as another editor root remain
  incomplete. Steps 3–5 also remain: graph mutation interactions, retirement of
  `ModulesViewProvider`, and the first undo/redo slice.

---

_Original lines 597–604:_

The owner reported a first-open connection chooser appearing at the screen
origin when Shift-hovering a grouped slot whose first port was connected.
The prior code accepted detached or zero-sized row rectangles as popup origins
and allowed nested hover during positioning. `NodePorts` now rejects those
rectangles and keeps a panel hidden and noninteractive until its first-row
alignment is committed. It rechecks the version after reading geometry as
well. This prevents a nested chooser from using an unpositioned port row.
Confirmation of the reported first-open sequence remains a manual UI check.

---

_Original lines 722–729:_

The initial implementation used Shift-hover to open the chooser, as recorded
in the following paragraphs. Right-click replaced that gesture on 2026-11-25.
`NodePorts` opens the same connection chooser for attached and detached
connections. The port list opens on hover and stays mounted under its nested
chooser. Right-clicking a connection row, Escape, and Back to ports close only
the chooser. Moving outside both panels dismisses the nested pair.
`GraphEditor` no longer tracks Shift for port hover. See the
[current gestures](./node_presentation_and_manual_controls_direction.md#disconnection-and-endpoint-movement).

---

_Original lines 919–1009:_

1. Run `Intravenous: Open Graph Editor`. Check that child nodes occupy separate
   rows under one horizontal time ruler.
2. Resize the editor vertically. Lane heights must stay fixed, with a vertical
   scrollbar when they do not fit. Width changes can still select `compact`.
3. Check a node list long enough to scroll vertically. The ruler and lane display
   regions must remain aligned. Check that the left-side copy button copies the
   full node identity and diagnostics, while the lane itself has no UUID text.
4. Reload the VS Code window and trigger a package refresh. The editor must
   return and refresh its nodes.
5. Check that there are no permanent interaction hints, spatial zoom percentage,
   fabricated output graphics, or unassigned editing gestures.
6. Exercise each viewport binding, then reload the window after navigation is
   saved. Middle-button release must stop movement immediately; a quick click
   must never start browser autoscroll or a persistent movement mode.
7. Start with uncached packages, then introduce a real build failure and recover.
   Waiting definitions must stay neutral. Confirmed failures must turn red and
   clear after recovery, including when an older graph remains active.
8. Use the Command Palette for Add Node, Edit Node, Delete Node, New Package,
   Open Node Source, Delete Connection, and Save Project Now. The editor has
   no permanent action toolbar or lane edit button. The copy-debug button remains.
9. Check yellow input circles and blue output circles against the side panel.
   Hover over a grouped slot. Its panel must extend from the slot without an arrow/count
   label or a change in lane height.
10. Drag from an individual port to a compatible port, in both directions.
    A grouped destination must expose the opposite direction. Direct targets
    must remain available under the pointer. After release, check the filled
    applied-state circle and connection tooltip. An unapplied desired connection
    has a dashed circle. Select a lane to inspect its incoming and outgoing wires.
11. Cancel a drag with Escape, release outside a port, or switch away from the
    webview. These actions must submit no connection. A quick primary click
    must also submit nothing. Middle-button scrolling must still work.
12. Select a lane with incoming and outgoing connections. Hover over a connected
    grouped slot in another lane. A wire to that slot must separate into wires
    to the exposed connected rows, then combine again when it closes. The
    original lane stays selected. Scroll or zoom vertically and check that the
    endpoints follow their controls. Port dragging and copy-debug clicks must
    retain their original actions.
13. Reload the webview. Open a grouped slot whose first port has a connection.
    Right-click the exposed port. The list and chooser must align with their
    opening controls on the first attempt. Repeat with several connections.
14. Press near the text of a port row and drag to create a connection. The
    preview must start at the port circle, not the press coordinates. A
    stationary click must still submit nothing. If the source list closes,
    the preview must follow the source's grouped slot.
15. Focus another editor, then right-click a connected port in the webview.
    Move the pointer into the chooser and over a detached connection's delay
    knob. The chooser must stay open. Click outside to dismiss it. Open it
    again and verify that Escape dismisses it and lane selection stays intact.
16. Start a new connection from a port list that overlaps another lane. The
    list must close on press, and the uncovered destination must be usable
    before release. Repeat from a connection chooser. The source group must
    stay closed while the pointer remains on it; leave and re-enter it while
    moving an input end, then choose a different input in that same group.
    Destination lists must still open on hover. A click without movement and
    Escape must make no connection change.
17. Hover over a folded group, then right-click a port inside its list. Verify
    that the list stays mounted, and right-clicking inside the chooser closes
    only that chooser. Open another port's chooser without leaving the list.
    A single detached connection
    has a delay knob on both levels. During a cable drag, verify that compatible
    destination groups open on hover and Alt updates the dashed preview.
18. Start a new connection at an input. Its fixed end must stay yellow and
    the preview must use the same simple curve as a finished wire. Move across
    the input/output columns, including through an expanded popover: the
    cursor colour must follow its position without switching merely because
    it crossed a popover boundary. Repeat from an output and while moving an
    existing connection end. Self-connections must use the same cubic rule;
    aligned endpoints may be straight. Theme changes must update the gradient.
19. Focus another editor or window, then press a port once and drag. That
    first press must start the gesture and retain pointer capture while the
    source popover closes. Repeat from an individual handle, a port row, and
    a connection row. Genuine focus loss, Escape, and lost pointer capture
    must still cancel the gesture.
20. Drag a new connection from an output and pass over other output groups.
    They must retain their normal colour and must not open input popovers. Hover a compatible
    input group; it must retain its colour and open its own inputs. Rows of a
    different sample/event kind must be muted. Repeat from an input toward
    outputs and while moving an existing end. Cancel the drag and check that
    normal colours return, with filled and dashed states preserved.
21. Drag over an eligible individual port, including one exposed in a destination
    popover. A faint cable must show the completed connection at its circle
    while the original cable follows the pointer. The popover must stay open.
    Move between rows and away from the list: only the current eligible row
    receives this preview. Check both drag directions, self-connections, and
    reattachment. Incompatible targets must not receive a preview. Release or
    cancel: both temporary cables must disappear, with no edit on cancellation.
22. Check cable endpoints on inputs and outputs, including collapsed groups,
    exposed port rows, and connection-chooser entries. Each cable must meet
    the right edge of an input circle or the left edge of an output circle
    without crossing its interior. Repeat for the fixed end while dragging
    and both ends of the faint destination preview.

---

_Original lines 1280–1318:_

- `ProjectGraph` configures implicit authored defaults for eligible public
  Sequential Sample inputs. Hover and an unchanged gesture do not create saved
  records. A changed first gesture records absence-to-value as one history
  entry; undo restores the authored default. A round trip to that implicit
  default within an uninterrupted gesture removes its new record/history.
- `graph.getScope` exposes manual-control eligibility, availability, stored value,
  participation policy, and whether the value currently participates. Vue uses
  this metadata rather than guessing eligibility from a Sample type name.
  Direct Tock-leaf controls remain outside the existing Tick control backend.
- Structural routing retains module-input manual contributions through internal
  conversion, projection, nested boundaries, and detach operations. Concrete
  destinations receive those connection contributions before any direct leaf
  manual contribution uses the leaf's authored combine operation. No authored
  control nodes are inserted.
- Uniform settled module-input contributions can use immutable input bindings.
  Timeline and delay storage is planned before execution; constant/dynamic
  code variants retain the same NodeLayout. Compatible source/target route
  identities preserve their state through existing raw-region migration.
- The realtime root latches each semantic control's target once per audio
  callback, including fanout to several destinations and primitive slices.
- `WorkspaceSession.manualControls` owns queued control requests and interaction
  identities independently of Vue. Unsent pointer values coalesce, mutations
  use the latest acknowledged revision, and rejected mutations are not replayed.
  Closing a panel finalizes its last desired value; socket loss discards local
  gestures, while the backend retains the last accepted durable value.
- The graph webview owns pointer/keyboard gestures outside presentation widgets.
  Generic mini/editable lanes expose numeric fields and scrub handles. A mode
  change or widget remount does not end a drag. `useManualInput(name)` exposes
  the same semantic capability to future specialized components.
- Scope refreshes preserve compatible gestures and explicitly invalidate
  removed/incompatible inputs. Acknowledged values remain visible until the
  read model catches up; other clients' later edits and undo are authoritative.

Added source tests cover queue ordering/coalescing, late replies after
connection loss, owner isolation, rejected updates and initial grabs, removal,
component remounts, pointer bounds, RPC revisions, implicit-default history,
module channel conversion, ordinary-source participation, detach fanout, and
constant-to-dynamic execution using the same storage. The runtime regression
reuses the existing package fixture; it adds no package build fixture.

---

_Original lines 1340–1353:_

The owner built the feature and reported 921 of 923 C++ tests passing. The two
failures identified test-fixture mistakes: an acyclic detach in the planner
fixture, and a shorthand Constant alias absent from the runtime fixture's
package definitions. Both fixtures now use real feedback cycles; the runtime
fixture explicitly uses its already registered Constant and FeedbackGain nodes.
Its immutable-input variant remains ordinary fanout without a temporal cut.

Review also found that manual-only contributions could disappear from the
ordinary detach validation after routing. A manual route now retains the
ordinary source bundles in its same detached expression, and validation checks
that those dependencies actually close a cycle. This retains the cycle proof
through target-projection normalization and rejects acyclic manual-only detach.
A light regression covers that rejection. These fixes have not been built or
run by the agent; owner verification remains pending.

---

_Original lines 1738–1773:_

- `ConfiguredManualControl::override_connections` represents the temporary
  producer independently of durable participation. Structural routing replaces
  only the selected input's source; the authored connections remain available
  for restoration. Module conversion and temporal cuts remain in the route.
- Detach validity is checked against the authored graph before source
  replacement. Opening a valid feedback cycle during a gesture preserves its
  authored delay; an originally invalid acyclic detach remains rejected.
- Hover-only controls are excluded from the activated dynamic set while any
  gesture is active. Existing cancellation/request identities reject late
  results after a gesture ends or its client disconnects.
- `GraphExecutor::can_replace_realtime_code()` preflights layout and Tick
  invocation-slot/capture compatibility. A participation metadata change alone
  does not require moving storage when the persistent layout remains compatible.
- A storage-changing variant is compiled as a normal accepted successor from
  the configured graph, preserving node placements and message handlers without
  reconstructing them through `NodeInstances`. Existing node lifecycle migration
  and semantic port-state transfers preserve state and consumed input history.
  This uses ordinary background-generation preparation as well as realtime
  preparation; no separate allocator or page mapping was introduced.
- This first implementation performs a steady compilation for preflight, then
  a transition compilation when migration is needed. Transition compilation
  serializes project control events to keep its values and predecessor fixed;
  audio continues running the previous realization. Accepted successors follow
  the existing cutover ordering, including waiting for a predecessor's transition
  phase to finish. These costs remain candidates for profiling, not new latency
  guarantees. `IV_EDIT_TIMING` includes the storage-changing successor's cold
  compilation/staging timings; realtime migration cost is not yet measured here.

Regressions cover source isolation/restoration, module delay preservation,
invalid-detach rejection during override, stale storage-changing results,
cross-client hover isolation, migration scheduling, Tick invocation compatibility,
and consumed history across normal/override/restored execution while an unaffected
consumer keeps reading the shared source. Builds and tests remain owner-run;
only source inspection and `git diff --check` have been performed in this pass.
The radial knobs, popover placement, numeric entry/reset, and status hints remain
the next UI phase of the accepted plan.

---

_Original lines 1915–1924:_

Detached-window pointer lock resolved (2026-11-14):

- The owner confirmed that the editor backport fixed detached-window pointer lock,
  then installed a normal fixed VSCodium release. The editor package definition
  now lives in the owner's `/etc/nixos` configuration.
- Editor patch scripts, their tests, package definitions, the generated editor
  link, and the temporary test profile were removed from this repository.
  `vscode/client` continues to build the extension.
- The investigation and superseded status are preserved in the
  [historical host-workaround record](historical/vscodium_pointer_lock_host_workaround_2026-11-14.md).

---

_Original lines 1928–1935:_

- Project activation warns about detached-window knob pointer lock when the
  desktop editor's VS Code core version predates 1.133.0. This release contains
  upstream fix #329240. Both VS Code and VSCodium expose that core version.
- The warning is also written to the Intravenous output channel. It offers the
  main-window fallback and does not block startup. Browser hosts and unrecognized
  custom version labels do not receive an unsupported-version claim.
- Added focused regressions for the release boundary, prereleases, newer editor
  versions, and unrecognized labels. Tests and client typechecks remain owner-run.

---

_Original lines 1984–1997:_

- The next log gets past compiler-record lookup and reports multiple sources at
  a structural sample input. The oscillator module contributes 17 voices with
  repeated `g.outputs(...)` calls. Structural routing now preserves the sum.
- Explicit transform dimensions represent all producer channels. They no longer
  require a registered speaker layout for the combined producer list. Per-edge
  conversions, detach settings, and module manual-control policy remain retained.
  Large native sums use compiler-sized root scratch instead of a speaker-sized
  temporary array. Small sums keep their existing fixed array.
- Added planner and execution regressions for module output sums and input fan-in.
  The previous new fixture used an invalid public `node<Type>()` call. Corrected
  it to use the internal concrete-construction function. Its shared setup failure
  explains the owner's dependent tests marked “Not Run.”
- Builds, tests, and live signal confirmation remain owner-run. Stage 3 stays
  active, with the audio investigation ahead of the specialized presentation.
