# LYNX Note FX V10 — Performance modulation matrix

V10 is an incremental upgrade from the V9 Note FX matrix implementation.
It retains the existing V1–V9 device kinds, parameter identities and output
numbering. The V8 MIDI LFO, envelope, random generator, step sequencer, CC
mapper, transport/key synchronization and V7 chain recall remain in place.

## Install

Start from the source tree with the incremental Note FX patches through V9
already applied. Back up or commit your working changes, then run from the
LYNX repository root:

```bash
git apply --check lynx-note-fx-v9-to-v10.patch
git apply lynx-note-fx-v9-to-v10.patch
```

Use the actual path to the downloaded patch if it is not in the repository
root. Rebuild LYNX using its usual CMake configuration and dependencies.
This is source code, not a compiled plug-in or installer. Do not reapply the
earlier patches or apply V10 directly to a V6/V7/V8 tree.

## 1. Two-source matrix

The eight existing **Mod 1–8** outputs are unchanged. Each row has an
independent primary CC and an optional secondary CC, which is configured
in the lower route-settings panel. Each source has independent MIDI-channel
selection (Any or 1–16), CC number (0–119), polarity, signed depth, and a
five-point response curve.

For each enabled row the normalized destination is:

    clamp(base + depthA × shapeA(inputA) + depthB × shapeB(inputB), 0, 1)

The curve is interpolated at input positions 0%, 25%, 50%, 75% and 100%.
Its values are editable in 1% increments. For bipolar sources the shaped
value is transformed to 2 × shaped − 1 before multiplying by depth. The
base is a normalized percentage; depths are signed percentages. The
sum is clipped only after both contributions have been added.

A source that has not sent a matching CC contributes zero (even if
bipolar). Neither a row nor its linked destination is driven before the
first valid source event. Once valid, either active source can update
the row; values hold until the next event. Changing a source CC/channel
invalidates only that source. Bypass, disabling the row, and panic clear
held values and suppress new destination writes until input arrives again.

A row's slew uses the existing 0–2000 ms time constant, so both a source
movement and a scene movement can transition smoothly. The optional Send
toggle emits a MIDI CC on the row's chosen output CC and MIDI channel.
The direct normalized output exists regardless of Send. The row meter
shows primary (top), secondary (middle), and final output (bottom).

## 2. MIDI Learn

1. Select the corresponding Mod row in the lower route-settings panel.
2. Click **Learn primary** or **Learn second**.
3. Move a MIDI CC control whose events actually reach this matrix.
   The editor learns its CC number and 1-based MIDI channel. Learning a
   secondary source also enables it.
4. Click the armed Learn button again to cancel.

The learn event is a read-only token published by the processor; only
the editor changes state. The latest new CC (0–119) is learned, including
an unmatched CC or one received while the matrix is bypassed. MIDI
channel-mode messages are excluded. Pause other continuously moving CC
sources while learning so the desired hardware or software control is
the last event received. This is learn for a matrix source, not a new
system-wide hardware device manager.

## 3. Persistent compact Rack mapping

In an Instrument Rack, a Modulation Matrix's device context menu now
includes **Map modulation output**. Select Mod 1–8, a chain/device, and
its parameter. A checked item is mapped; selecting it again removes that
mapping. Destinations include ordinary effect parameters, running hosted
instrument/effect parameters, and nested rack macros. The compact menu
lists the first 256 hosted parameters and retained mappings of offline
devices. A regular Patcher map offers its existing wider parameter
selection and cable curve editor.

The matrix mappings are control wires in the existing Patcher document.
Rack compilation retains valid matrix wires, including curve and enabled
state, alongside generated MIDI, audio and macro wires. Chain and device
reordering retains the endpoint indices; removing either endpoint
removes its mappings and reindexes unaffected wires. Duplicating a chain
copies its internal matrix mappings, not links to other chains. The
project writer's existing Patcher wire representation saves these wires,
and load-time Rack compilation retains them. Matrix wires do not target
Rack-internal mixers/gates or native note processors; use MIDI events for
other native Note FX.

A MIDI Effect Rack has only MIDI devices, so it can still generate MIDI
CCs but does not normally have a directly mappable effect or instrument.
The Instrument Rack may map to a device in another chain or return.
Avoid assigning multiple independent controllers/macros to the same
destination unless intentionally using the host's last-write behavior.
Use one stable destination per normalized parameter and the dual-source
row for a defined sum.

## 4. Global cross-track controller links

Add **Modulation Matrix** as a standalone VFX channel and route incoming
CCs to it. On a supported destination (a track/mixer control or a hosted
parameter that provides the existing controller-link menu), open
**Link to internal controller**, then select the standalone matrix by
channel name and **Mod 1–8**. Repeat for additional destination parameters.

This uses LYNX's existing controller-link Automation and curve mapping,
rather than adding another real-time routing system. The normalized value
is evaluated on the host's existing previous-processing-piece contract;
it is not sample-accurate CLAP parameter modulation. No destination is
driven by an invalid/uninitialized matrix output. The persisted matrix
source marker prevents a link from treating an unrelated instrument type
at the old channel index as its controller. Normal channel removal and
reindexing follow existing Automation behavior. The controller menu has a
runtime identity guard for stale selections.

Only standalone matrices are enumerated as global sources. A matrix inside
a Rack/Patcher can drive local links or emit MIDI CC; it does not export
its hidden nested pins globally. Use a standalone matrix for cross-track
direct links. Avoid feedback MIDI routes.

## 5. Performance scenes and dashboard morph

- Edit the base and two depths of any desired rows, then **Capture A**.
- Make the alternate settings and **Capture B**.
- Enable **Morph A/B** and move the morph slider from 0% (A) to 100% (B).
- Add **Matrix morph** to a Performance Dashboard pin/macro to control the
  same position via the existing capture and macro smoothing features.
- The eight second-depth parameters can also be pinned and macro-mapped.

Scenes contain the base, primary depth, and secondary depth of all eight
rows. CC assignments, polarity, curve shapes, enable flags, destinations,
and slew are not interpolated. The audio processor interpolates levels at
0.1% position resolution without rounding the intermediate levels to whole
percentages. While morphing, the base/depth controls display effective
levels and direct edits are locked; use the morph position instead.
Disabling morph latches the current interpolated levels rounded to whole
percentages so normal editing can resume. Capture A/B is available again.

Existing V9 presets remain. **Additive motion** provides a two-source
starting configuration; **Curved morph** supplies shaped inputs and two
captured scenes. Presets store matrix state, not the surrounding graph's
destination wires. Rack/Project state stores the graph mappings.

### Example: modulated EBM filter

- Set a V8 MIDI LFO to output CC 1 (synced to the project).
- Set a MIDI envelope to output CC 11, and route both to the matrix.
- Select Mod 1: primary CC 1, any channel, bipolar, depth +25%;
  secondary CC 11, any channel, unipolar, depth +35%; base 30%;
  slew 30 ms.
- Map Mod 1 to filter cutoff. At input 0.5 for both, a linear curve
  gives 47.5% output. Edit the primary or secondary curve to shape the
  movement, then capture two base/depth combinations for live morphing.
- Map a second row to resonance or effect mix. Keep the output range
  conservative and avoid conflicting parameter writers.

## 6. State and compatibility

The V9 LMTX v1 binary state is still read and, without V10 settings, emitted
byte-for-byte in the same format (336 bytes). The extended LMTX v2 state
stores both inputs, curves and two scenes. Invalid, truncated, out-of-range,
or trailing data fails closed. All data is fixed-size while the processor
runs; a triple-buffered mailbox publishes edits without allocating settings
objects on the audio thread. No new device kind is required.

Keep a backup before saving projects with V10 extensions. Older LYNX
versions do not understand v2 matrix states or the new persistent Rack
mappings. Use V10 to reopen these projects.

## 7. Validation and limits

- 90/90 extracted native Note FX and actual Patcher graph cases passed,
  including all 83 V1–V9 cases plus seven V10 tests.
- Four standalone Performance Dashboard suites passed.
- A targeted AddressSanitizer/UndefinedBehaviorSanitizer matrix stress
  harness passed, including 8,000 concurrent settings publications with
  curve changes, source changes, scene morphing and panic resets.
- The incremental patch applied cleanly to an independent V9 worktree;
  the resulting diff was byte-identical to the delivered patch.
- RackRenderer translation-unit syntax check passed (C++23,
  -fpermissive, matching the extract's earlier check).
- The rack graph test uses a mock hosted instrument and effect, not a
  commercial plug-in; it checks actual Patcher graph routing after a
  Rack rebuild. Persistence tests exercise the document representation,
  not a full JUCE project-file save/reload.
- The full source checkout, JUCE and plug-in SDK dependencies are not
  present in this workspace. The desktop editor, physical MIDI devices,
  whole-project serialization and cross-track live controller links have
  not been integration-tested in a running LYNX build. Rebuild and smoke
  test them before using V10 in a live set.

Suggested desktop smoke test: open a V9 project; insert a V10 matrix;
learn both sources; change curves, map a Rack destination; save/reopen;
duplicate/reorder the chain; link a standalone matrix to a mixer
parameter; check no write before input; capture scenes; map morph to a
dashboard macro; and confirm smooth behavior when stopping, seeking,
bypassing and panicking.
