# Note FX V7 — Project-scale quantization and non-destructive chain recall

Apply the incremental V5-to-V6 patch first; this patch starts from the
complete Note FX V6 and Performance Dashboard V5 integration. It changes no
device kind IDs and introduces no new device type.

## Project-key-aware Scale Quantizer

Open Scale Quantizer and turn on **Follow project key**. In Nearest note mode,
incoming pitches snap to the project's selected scale. In Block notes mode,
notes outside that scale are muted. Lower/Higher on tie still determines the
direction of equal-distance nearest notes. The project key is the same
project-wide Key control used by V6's Chord Generator/Diatonic Transpose.

Local root and allowed notes remain editable as **Fallback root** and
**Fallback notes**. They are used if the project has no valid key. All valid
project scales are supported, including scales outside the 16 local presets.
The new Project key (nearest) / Project key (block) device presets use a
chromatic fallback (no pitch restriction until the project has a key).

The current key is supplied as a small mask in the existing transport context.
For new attacks, the mapper uses a bounded search of at most 11 semitones.
It does not allocate, lock, rebuild a 128-note table or retire sounding voices
on key changes. Held notes keep their attack pitch, identity, release and
expression target; two sources mapped to the same output key/channel share its
lifetime. Changing local parameters, Follow project key or bypass may end
sounding notes, just as in previous native pitch devices.

Follow project key is available as a dashboard switch, including the Note FX
setup workflow when there is room in the bank. Root continues to control the
local fallback. Existing native parameter IDs and dashboard layouts remain
unchanged. Per-clip keys, automatic timeline key changes and Pitch Map's
reference root are not changed by V7.

## Recall settings in an existing rack

In a MIDI Effect Rack or Instrument Rack chain, open the (+) device menu,
**Note FX chain presets > Recall settings (same devices)**.

- Choose a matching built-in preset. Only built-ins whose complete ordered
  native MIDI FX sequence matches the existing chain appear.
- Or choose **Apply settings from chain file...** and select an existing
  .lynxnotechain file. Its native MIDI FX kinds and their order must match
  the chain exactly. A malformed, unknown, different-length or differently
  ordered preset is rejected before the project is modified.
- The recall updates native device state (including bypass) in one undoable
  edit. It does not create, remove, reorder, rename or renew devices. MIDI
  ports, runtime instance IDs, instrument/audio devices, routing, zones,
  rack macros and dashboard pin/mapping structures remain as they were.
  Snapshot values stored in the dashboard are not changed.
- This remains a stopped-only operation, with the same project open-count
  and rack-state guards as V6 append. Stale menu/file selections are refused.
- The original Append and Save actions remain available. Preset files are
  unchanged. Unsupported/legacy VFX in a chain prevent recall. There is no
  partial-match recall and no unattended or real-time preset morphing.

Save a copy of the current chain first if you want to exchange several variants.
A matching preset replaces current native settings, so previously saved
dashboard snapshots may deliberately restore earlier values.

## New matching built-in chains

Both chains use **Arpeggiator → Scale Quantizer → Note Chance → Note Length →
Velocity Processor**. Their Scale Quantizer follows the project key, with a
chromatic fallback; set the project key to hear the scale constraint.

| Setting | Scale-locked pulse | Scale-locked variation |
| --- | --- | --- |
| Arpeggiator rate | 1/16 | 1/16 |
| Swing | 0% | 24% |
| Arpeggio gate | 55% | 40% |
| Chance | 100% | 80% |
| Accent interval | 4th attack | 3rd attack |
| Accent increase | 18 velocity units | 18 velocity units |

Try a sustained EBM bass note or chord on a synth, with a project key set to
natural minor. Append one of the chains into an empty instrument rack chain,
then recall the other while stopped. Both have the same topology, so this is a
simple way to audition groove variations without discarding controller pins.
The velocity accent counts attacks that reach the Velocity Processor.

## Compatibility and local validation

- Scale Quantizer's LSCL version 1 bytes are unchanged when key follow is off.
  Version 2 appends a validated 0/1 field. Older V6 builds cannot read the
  version 2 state. Keep a project backup if opening older builds.
- .lynxnotechain version 1 remains the container format. Older builds will
  reject a chain containing the new quantizer state, not silently load it.
- Reused dashboard switch ID: Follow project key. No new parameter IDs.
- The fixture tests cover old/new state, malformed input, all 128 MIDI keys
  in nearest/block modes and both tie directions, arbitrary project masks,
  missing key fallback, bypass, held-note expression and releases, collisions,
  chain matching and rejection, per-device wrappers, rack structure and
  dashboard addresses.
- The fixture is a source-only extract, not the full LYNX checkout. The real
  Windows/JUCE build, device-editor geometry and controller hardware behavior
  must be verified with the normal local build workflow.

Suggested integration:

    git apply --check /path/to/lynx-note-fx-v6-to-v7.patch
    git apply /path/to/lynx-note-fx-v6-to-v7.patch
    git diff --check
    bash scripts/build-portable-dev.sh

After building, verify the quantizer UI with multiple project keys, play and
hold notes across a key change, switch bypass and panic, test file recall and
undo/redo, and confirm dashboard/physical control targets on the two matching
chains. No remote publication was performed.
