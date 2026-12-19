# Note FX V5 — Harmony, dynamics and generative tools

This incremental patch requires Note FX V4 (which includes V1–V3 and
Performance Dashboard V5). It adds six native Note FX for a total of 16
current native Note FX devices, excluding legacy standalone arpeggiators.

Insert the new devices in the same places as other native Note FX: instrument
or MIDI racks, direct channel Patcher nodes, or standalone VFX channels.
Use the normal device editor to select a built-in preset and edit
parameters; a saved project/template retains the native state.

## Devices

| Device | Controls and behavior |
| --- | --- |
| Chord Generator | Twelve shapes: major, minor, sus2, sus4, diminished, augmented, major 7, minor 7, dominant 7, diminished 7, power chord and octave. Each played note is the chord root. Up to three inversions (limited by chord size); spread lifts alternate chord voices by one or two octaves. |
| Diatonic Transpose | Choose a root and one of 16 scales, then shift by -14 to +14 scale degrees. Out-of-scale notes are either blocked or quantized to the nearest scale note (ties down). The scale is independent of the project's key changes. |
| Note Echo | Optional original note, 1–8 taps, 1–2000 ms or tempo-synced interval, per-tap velocity decay, gate as a percentage of the interval and a cumulative pitch step of -12 to +12 semitones. Taps continue after the source note is released; the wet notes have fixed gates. |
| Velocity Processor | Gain 0–200%, offset -127 to +127, adjustable minimum and maximum (1–127), compression toward velocity 64 and an optional periodic accent every 1–16 attacks. Zero accent interval disables accents. |
| Voice Limiter | Keep 1–16 distinct output key/channel (colour) groups. Newest, oldest, highest or lowest priority. Held notes that lose priority can resume when a selected voice is released. |
| Note Alternator | Cycle 2–8 incoming attacks through pitch offsets (step -24 to +24 semitones) or MIDI channel/colour offsets (step 1–15; wraps through 16 channels). Does not create additional notes. |

All devices provide Enabled/Bypassed and built-in presets. For tempo-synced
Echo, the sync division is active instead of milliseconds. Accents and
alternator cycles count note attacks, not beats. For Note Echo, decay is
applied cumulatively (e.g. 50% means velocities of 50%, 25%, 12.5% of
the source, down to MIDI velocity 1; zero decay produces no wet taps).

## Dashboard integration

The new effects use the same device resolution and controls as Note FX V4.
Select the track and Note FX device, pin its parameters and map buttons or
knobs in Dashboard MIDI Setup. Store the pins and mappings in the project
or performance template. Banks and snapshots work through the existing
dashboard state, including stale-device checks. The V5 device parameters
are individual native pins, not generic plugin automation indices.

The existing normalized macro path also supports echo decay, gate and
time in milliseconds, velocity gain and offset, compression and accent
amount. Discrete choices (including chord type, priority, pitch/channel
steps), and switches are direct pins rather than interpolated macro targets.

**Live behavior:** a changed setting may release current voices and cancel
scheduled echo taps. Re-attack held notes after a parameter, preset or bypass
change. In particular these controls are not smooth, sample-accurate
automation; rehearse macro/fader gestures with held notes before using
them on stage. Tempo changes do not cancel beat-synced echo taps.

## MIDI and real-time behavior

- New native kind IDs are appended; existing device IDs are unchanged.
- Note-off handling uses the original input identity, not a recalculation
  based on the current settings. Overlapping output notes with the same
  key and colour share a reference-counted voice. A long dry note can
  therefore mask unison echo taps; use wet-only or a pitch step when
  retriggering is desired. Different colours remain distinct.
- Chord, transpose and alternator drop individual out-of-range MIDI pitches;
  they do not wrap/clamp them into unrelated notes. To constrain pitches by
  octave, place Note Range in Fold mode after these effects.
- Immediate voices carry per-note expression. Echo taps snapshot expression
  at the source attack; they do not follow later MPE modulation. Channel
  alternation changes the note colour; external MIDI routing still depends
  on the channel/track/instrument configuration.
- Stop, start, seek/loop discontinuities and panic clear the effect's
  sounding and pending notes. Bypass/configuration changes release old
  voices and retire held inputs until their note-off. Cycles restart on
  reset. Echo can run while transport is stopped.
- The processors use fixed ledgers (128 input slots, up to 9 output slots
  per input, at most 256 sounding key/colour groups) rather than allocate
  on the audio thread. Overload may drop new attacks; releases are
  prioritized to avoid stuck notes.

## Build and verification

Run the normal local build and test workflow, e.g.
`bash scripts/build-portable-dev.sh` from the feature worktree.
Use the existing test runner to include VfxGenerativeTests.inc. Test a
chain of Chord Generator → Diatonic Transpose → Note Range → Velocity
Processor → instrument. Also try wet-only Echo, Voice Limiter priority
switches, an alternator with multichannel routing, panic and transport
stop. Save/reload pins and verify MIDI mapping and snapshots.

Older projects keep their previous devices, native parameter IDs and
serialized settings. A project with V5 devices or V5 dashboard parameter
IDs is not intended for older builds; save a separate project copy.

No remote communication or repository publication is part of this patch.
