# Note FX V4 — Performance Dashboard integration

## Patch baseline

Apply the incremental patch to a branch containing native Note FX V3 and
Performance Dashboard V5 (including V2–V4 and their prior dependencies).
This is not a replacement for the V3 Note FX patch or the V5 dashboard patch.
The integration uses the existing Dashboard project layout and its own MIDI
learn, banks, pickup, feedback, macros and snapshots.

## Setup

1. Insert the native Note FX into an instrument or MIDI rack, place it directly
   in a channel Patcher, or use a standalone VFX channel.
2. Select a Playlist/Clip Grid track with one identifiable instrument channel.
   Open Performance Dashboard. The Devices column includes **Note FX: ...**
   entries, alongside the existing instrument, mixer and effects.
3. Select a device to see its native controls. Turn the device on or off
   directly using Enabled. Pin useful controls while the transport is stopped.
4. Save the project or template. Pins can be assigned in any of the four
   existing dashboard banks, and reordered using the usual dashboard controls.
5. For a controller, open Dashboard MIDI Setup. Map a knob or fader to the
   corresponding Pin position; map a button to the corresponding Switch
   position for boolean controls. Arm Dashboard MIDI. Avoid conflicting normal
   remote mappings on the same physical control.
6. For snapshots, capture the desired bank, change its values, and recall
   the snapshot using the existing confirmation. Only selected pinned
   parameters are captured; this is not a complete Note FX preset.

The old built-in channel Arp controls still control the old channel arpeggiator;
the new Note FX Arpeggiator is a separate device.

## Native controls

| Device | Exposed controls (all include Enabled) |
| --- | --- |
| Arpeggiator | Mode, rate, direction, octaves, swing, latch, Standard gate |
| Note Range | Lowest note, highest note, Fold notes (off = Block) |
| Note Transpose | Semitones |
| Scale Quantizer | Root, Block notes, Prefer higher |
| Pitch Map | Root |
| Note Length | Tempo sync, milliseconds, sync division, length mode |
| Note Delay | Tempo sync, milliseconds, sync division |
| Note Repeat | Rate, gate, attacks (zero = while held) |
| Humanize | Timing jitter, velocity jitter |
| Note Chance | Probability |

Standard gate only affects the Standard arpeggiator bank. Time (ms) and
Sync division are stored independently; Tempo sync selects which is active.
Detailed patterns, Euclidean layer editing, pitch-class maps, scale masks,
presets and random seeds remain in their normal device editors.

Continuous-style native controls (swing, Standard gate, repeat gate,
probability, timing/velocity jitter and milliseconds) can be assigned to
existing macros. Discrete selections, note numbers, transposition, and
switches are direct pins, not interpolated macro targets. Snapshots use the
existing normalized thousandths representation, so a 4000 ms range can
round to the nearest 4 ms. MIDI values use the existing 7-bit control path.

## State, safety and compatibility

- No extra playback engine, hardware routing, or automation targets.
  Native controls edit their authoritative settings through the same
  message-thread song-publication path as the native device editors.
  Dashboard MIDI mappings work when the dashboard is open and armed; the
  global Link/Map mode is deliberately not offered for these new controls.
- Runtime identities protect captured callbacks from replaced/moved devices.
  Persistent pins instead use the unique channel name and the device kind,
  node label and node channel name; a move can resolve again, but renamed,
  missing or ambiguous devices are unavailable. Name duplicate devices
  distinctly in the Patcher/rack. Do not reuse the identity for an unrelated
  device and expect a saved pin to distinguish it.
- This version handles standalone native VFX channels and direct native VFX
  nodes inside a channel Patcher/instrument or MIDI rack. Arbitrarily nested
  racks, effects in mixer Patchers, multi-channel track selection, and
  legacy Step/Euclidean devices are not enumerated.
- Unified native Arpeggiator and Note Range now have actual saved bypass
  states in both the editor and dashboard. Old state bytes default to enabled;
  enabled states retain their old serialization. Disabled states use native
  version 2. A bypass change releases existing voices before switching paths;
  new notes pass through the identity ledger when bypassed. Held notes do not
  automatically restart. Re-attack them after changing bypass.
- Parameter changes may end sounding notes or cancel queued notes (notably
  Note Range, pitch effects and V3 timing effects). These are musical note
  controls, not click-free sample-accurate automation. Rehearse controller
  gestures with held chords before using them on stage.
- Existing project pin layouts continue to read in versions 1–4. A layout
  with native Note FX pins uses LYNX-DASHBOARD 5. Older builds cannot read
  that layout or the new disabled-state formats. Save a separate project
  copy before opening in an older build.
- The V4 Note FX patch does not change remote configuration or send network
  requests.

## Validation checklist

The native C++ suite includes V4 tests for every exposed parameter, zero
values, preservation of other settings, bypass and panic, saved pin/macro/
snapshot layout, and runtime identity/reordering/ambiguity. The existing
Note FX V1–V3 and Dashboard layout, bank, MIDI and mixer regression tests
remain included. Run the full local test/build workflow:

    git apply --check "$PATCH_DIR/lynx-note-fx-v3-to-v4.patch"
    git apply "$PATCH_DIR/lynx-note-fx-v3-to-v4.patch"
    git diff --check
    bash scripts/build-portable-dev.sh

In the Windows portable build, try the following:

- Add Arpeggiator + Note Chance to an instrument rack and a separate Note
  Repeat to a second track. Pin Enabled, Latch, Rate, Probability and Gate.
- Start a clip or play a chord; test bypass, latch, and a new note after
  re-enabling. Confirm no hanging notes. Test Stop and Panic.
- Map buttons and knobs with Dashboard MIDI Setup, arm, and test pickup and
  bank changes. Capture a snapshot and restore it both stopped and playing
  within the existing dashboard restrictions.
- Save/reopen the project and create a project from its template. Rename or
  duplicate a note device and confirm its now-ambiguous/missing old pin is
  unavailable rather than targeting a different note effect.
- Open the actual device editor and confirm its values match the dashboard.

The source-focused tests are not a full JUCE audio-device or Windows build.
