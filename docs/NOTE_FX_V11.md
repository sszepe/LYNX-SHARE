# LYNX Note FX V11 — Visual performance modulation workspace

V11 extends the V10 native Modulation Matrix rather than adding a second
device. Eight Mod outputs are retained, each with **four** independently
enabled CC input lanes, A–D (32 source slots total). The modulation sources
already introduced in V8 (LFO, envelope, random, step sequencer and CC mapper),
timeline/clip key changes and the V10 Rack/global mapping infrastructure
remain available.

## Install

Start from the LYNX source tree with the incremental Note FX patches
through V10 already applied. Commit or back up your working tree, then
run from the repository root:

```bash
git apply --check lynx-note-fx-v10-to-v11.patch
git apply lynx-note-fx-v10-to-v11.patch
```

Use the actual filesystem path to the downloaded patch if necessary.
Rebuild with the application's usual CMake configuration and dependencies.
This is a source upgrade, not a compiled installer. Do not apply V11
directly to V9 or an earlier version.

## 1. Four independent modulation sources

The top table retains the familiar eight routes with primary CC, channel,
polarity, base, depth, slew, optional CC send and output. Each row has a
five-bar live display (four input values plus the normalized output).

The lower panel selects a Mod row and one of its sources A–D. Click a
source card in the diagram or select its letter to edit it.

| Control | Function |
| --- | --- |
| Input on | Enable/disable the selected source without deleting its settings |
| CC | 0–119 (default A=1, B=2, C=3, D=4) |
| Channel | Any or channel 1–16 |
| Polarity | Unipolar or bipolar |
| Depth | Signed percentage (−100% to +100%) |
| Response curve | Five editable values at 0%, 25%, 50%, 75%, 100% input |
| Combine | Sum, Average, Strongest (one algorithm per Mod output) |
| MIDI Learn | Learn the selected source from a new incoming CC |

V10's primary source is A and secondary source is B. C and D are initially
disabled. Unlike V10, A can also be disabled; at least one source must
receive a matching CC before the row can drive a destination. Each source
holds its own most recent matching event. Missing/inactive lanes contribute
nothing. Changing a source CC/channel or disabling a source invalidates
only that lane. Re-enabling requires a new matching event. Bypass, row
disable and panic clear the row as before.

The incoming CC is looked up against all enabled lanes. The same CC can
intentionally feed multiple lanes or multiple rows. With Pass matched CC
off, the raw matched event is consumed once, not once per lane.
Unmatched events, notes and expression events retain their existing behavior.

### Combination laws

Compute a contribution for each enabled source that has received a value:

    contribution = signed depth × shaped value

For a bipolar lane, shaped value is transformed to 2 × shaped − 1 first.
Then:

- Sum = base + the sum of all valid contributions.
- Average = base + the arithmetic mean of valid contributions. An enabled,
  received source with zero depth still counts in the denominator; an
  enabled source that has not received a value does not.
- Strongest = base + the contribution with the greatest absolute
  magnitude. The sign is retained. Equal magnitudes resolve in A–D order.

The final sum/mean/winner is clipped to 0–100% once. No valid input means
the row is inactive, not an automatic write of its base or zero. The
existing one-pole slew is applied to the combined target and handles
source changes, combine-mode changes and scene edits. MIDI CC send
remains optional and is rate-limited as in V10.

## 2. Visual curve editing and source diagram

The response editor plots five fixed horizontal input positions. Drag
a handle vertically to change the corresponding output percentage. The
curve and live-input marker preview the change during the gesture; the
state commits once when the mouse is released (one undoable edit, not a
continuous flood of project changes). For exact 1% edits choose an input
position in the percent selector and type or step its output value.
**Linear** resets the selected source to 0/25/50/75/100.

The source diagram shows the four current CC/channel assignments, source
activity, active combine law, and the selected Mod output's percentage.
Clicking a source selects it for curve editing or MIDI Learn. It also
indicates whether the lane has an optional MIDI CC output.

MIDI Learn works for any source. Select the Mod row/source, click MIDI
Learn, and move a CC controller routed to this device. The last new CC
event identifies the number and MIDI channel; the selected source is
enabled automatically. Clicking Cancel learn cancels the arm.
Pause competing continuously moving CC generators during the learn
gesture. Learning changes state on the message thread, never the audio
thread.

## 3. Destination routing and live meters

V10 destinations remain unchanged:

- **Graphical Patcher:** connect Mod 1–8 pins to hosted plugin or effect
  parameter pins through the existing control cable editor. With View >
  Activity enabled, each active Matrix control cable now displays its own
  mapped normalized percentage. The value comes from the running graph's
  last processed control signal, after the cable's response curve, not
  from an assumption based on the unprocessed incoming CC. Different
  cable curves can therefore show different percentages from one row.
- **Compact Rack:** use the matrix device context menu > Map modulation
  output. V10's persistent cable mappings, topology rebuilds, chain
  duplication and deletion behavior are preserved.
- **Global links:** use a standalone matrix and the existing Link to
  internal controller menu for cross-track parameters (V10 behavior).
  Nested Rack pins are still local; they are not exported directly as
  global sources.
- **MIDI CC:** turn on Send and choose the output CC and channel.

The meter displays the mapped signal used by the Patcher's control stage,
not the target plug-in's own parameter feedback or its actual audible
state. It is piece-rate, with the established previous-piece control
contract; the Activity view refreshes at its existing 10–30 Hz cadence.
Inactive or disabled links, missing sources, topology mismatches and panic
hide the chip. Rack/Patcher/global links continue to obey the host's
existing precedence rules. Avoid multiple independent writers to the
same destination; combine sources in a single row instead.

The lower matrix diagram visualizes sources feeding one Mod lane. Actual
arbitrary destination drag-routing is done in the existing Patcher graph,
rather than adding a separate competing connection database.

## 4. Eight-scene performance bank

Each scene slot (1–8) stores the base and **all four depths** of each of the
eight Mod rows. The scene selector marks captured slots.

1. Choose a scene slot, set the desired levels, and click Capture.
2. Select another slot and capture an alternative set of levels.
3. Recall any captured slot when morph is off; the row slew smooths the
   change. Clear a captured slot to reuse it.
4. Choose different captured scenes in the A and B selectors; they
   need not be adjacent or the original 1/2 pair.
5. Turn on Morph A/B and move the slider from 0% to 100%.

While morph is active, capture/recall/clear and endpoint selection are
locked, and level controls show their interpolated values. Use the
existing Matrix morph dashboard pin/macros to perform the transition.
Switching morph off latches the current levels, rounded to whole
percentages. The underlying DSP interpolates continuous values at 0.1%
morph-position resolution. The pair selectors refuse an identical A
and B; if swapping endpoints, choose another slot temporarily or set the
other endpoint first.

Scenes store levels only. Routing, source IDs, enable flags, polarity,
curves, combination mode, CC send and slew do not change between scenes.
This is deliberate to avoid changing signal topology during a live
morph. V10's A/B scenes map directly to Scene 1 and Scene 2; no manual
migration is needed.

## 5. Performance Dashboard controls and presets

The existing Matrix morph, row enable, primary/secondary depth, base
and slew parameter identities stay stable. V11 appends 16 new continuous
parameters, **Mod 1–8 third depth** and **Mod 1–8 fourth depth**, compatible
with the existing dashboard pin, macro and snapshot mechanisms. Level
writes remain blocked while scene morph owns the levels. Use the morph
parameter for a smooth performance sweep.

All V9/V10 matrix presets remain available. New presets:
- Four source motion: four enabled lanes with signed depths and slew.
- Strongest scene pair: strongest-contribution mode with two captured
  nondefault scene slots and a selectable morph pair.

## 6. Example: evolving EBM instrument Rack

Route the existing MIDI generators into one matrix:

| Source | CC | Polarity | Depth |
| --- | --- | --- | --- |
| A: synced LFO | 1 | Bipolar | +20% |
| B: envelope | 2 | Unipolar | +35% |
| C: random | 3 | Bipolar | +10% |
| D: step modulation | 4 | Unipolar | −15% |

Use a 35% base, Sum mode, a 40 ms slew, and connect Mod 1 to a filter cutoff.
Shape the envelope curve to emphasize attack motion. With shaped inputs
A=0.5, B=0.8, C=0.5 and D=1.0, the resulting output is 48%. Assign Mod 2
to resonance or drive with a restrained depth. Capture Scene 1 for a
conservative mix and Scene 5 for higher envelope depth; choose those
slots as A/B. Put Matrix morph on a performance dashboard macro.

## 7. State and compatibility

The existing V1 and V2 LMTX binary formats remain readable and are emitted
unchanged when no V11-only features are in use. V3 is written when required
by extra source state, a disabled primary lane, combine modes, additional
scene slots/depths, or a nondefault morph pair. V3 keeps the V2 prefix
layout and appends the new fields; strict version, range, flag and
complete-length validation rejects malformed state. The settings mailbox,
routes, scene bank and input values use fixed-size storage. The new
per-cable meter allocates only during graph construction and uses atomic
publication while processing.

Do not reopen and save a project using V3 matrix settings in V10 or
earlier. Old builds cannot understand V3 and will not reproduce those new
settings. Back up the project before upgrading.

## 8. Validation

- 97/97 native Note FX and actual Patcher graph tests passed — all 90
  previous cases plus seven V11 tests.
- All four standalone Performance Dashboard suites passed.
- A separately compiled V10 and V11 binary-state comparison produced
  identical bytes for representative legacy V1 and V2 settings.
- Targeted AddressSanitizer/UndefinedBehaviorSanitizer matrix stress passed,
  including 8,000 concurrent UI settings updates while rendering,
  switching combine modes, changing curves and source assignments,
  morphing between nondefault scenes and clearing notes.
- RackRenderer translation-unit syntax check passed (C++23,
  -fpermissive, as in the earlier extract checks).
- The incremental patch was checked/applied to an independent V10
  worktree and the resulting diff compared byte-for-byte.

The provided source extract lacks the complete JUCE desktop build and
external plug-in dependencies. The GUI, live hardware, project-file
save/reload, and full cross-track integration have not been tested inside
a running desktop build. The optional cable meter was tested in the real
Patcher graph with mock hosted targets, not against a commercial plug-in.
Before using this release on stage, build and test in LYNX: learn all
four inputs, drag/type curve points, connect two differently curved
destinations, enable Activity and compare meters, capture/recall
nonadjacent scenes, morph with a dashboard macro, save and reopen the
project, and verify bypass, panic, timeline seeking and clip changes.
