# Note FX V2 — native pitch-processing devices

This feature extends Note FX V1's Arpeggiator and Note Range. The three
new independent devices are available in the existing built-in Note effect
picker, rack MIDI-effects menu and Patcher note graph. The original LYNX
channel arpeggiator and FL-compatible VFX Key Mapper remain unchanged.
All additions serialize using the native VFX state framework; the V1 kind
numbers and Note Range binary format are unchanged.

## Devices

### Note Transpose

- Signed transposition from -127 to +127 semitones.
- Direct -12, -1, reset, +1 and +12 buttons next to the adjustable value.
- Notes mapped outside MIDI 0–127 are blocked, not clamped to an unrelated
  pitch or folded into a different octave.
- Interval and octave presets.

### Scale Quantizer

- Direct root and 12 editable allowed-pitch-class buttons.
- 16 scale choices that preserve the selected root, including chromatic,
  major, natural/harmonic/melodic minor (ascending), the church modes,
  major/minor pentatonic, blues, whole-tone and the two diminished scales.
- **Nearest note** moves an out-of-scale input to the nearest allowed note,
  across octave boundaries if necessary. The two tie buttons choose lower
  or higher when both are equally close.
- **Block notes** drops an out-of-scale input instead. There must always
  be at least one enabled pitch class.
- The initial chromatic scale passes all pitches. The native preset menu
  also contains both quantization and blocking versions of each scale
  (in C; change the root in the editor afterward).

### Pitch Map

- Direct root selection and a bank of input pitch classes.
- One +/-24-semitone offset per class. The upper buttons enable or block
  each input class, and the fields show its output pitch class and offset.
- **Reset map** restores identity with all classes enabled, without
  changing the root or bypass state. **All notes on** only restores the
  class-enable mask, preserving the offsets.
- Mapping presets include unison, octave shifts, fifth/fourth, reflection
  around the preceding root and major-scale input filtering.
- Output note values outside MIDI's range are blocked.

## Common note-lifetime behavior

Each new device has a direct Enabled/Bypassed button. The bypassed mapping
is identity; this is a note-level bypass, not a bypass of the entire rack.
A change to the effective mapping safely releases sounding mapped notes,
and subsequent attacks follow the new mapping. Held inputs are tracked
until their physical release, without generating a second note-off.
An unchanged effective mapping is not interrupted. This V2 does not
automatically retrigger or continuously re-pitch a held chord on edits.

The four pitch effects share one allocation-free per-event note ledger
and a 128-entry pitch map compiled on the configuration thread. Mapped
unisons on the same MIDI colour/channel are merged. The remaining input
must release before the output note-off is emitted; the active owner
drives voice properties, and colours/channels are kept separate. Preserve
initial velocity, pan, fine pitch, Mod X/Y and release velocity, plus
supported VFX property events. This does not claim per-note MPE identity
at hardware/plugin endpoints that only understand channel/key addressing.

The host normally supplies an empty fixed-capacity output event list.
The shared processor now reserves space for the releases of tracked
inputs; in a saturated block, new note-ons and non-release events may
be skipped to prioritize releases. The ledger remains bounded as in V1.

## Example chains

A two-octave arpeggiated bass constrained to a musical key:

    Controller -> Arpeggiator -> Scale Quantizer -> Note Range -> Instrument

Select C minor in Scale Quantizer, then Note Range with Fold and C2–B3.
Place the range device last to constrain the final MIDI note number.

A transposed and customized hardware-controller layout:

    Controller -> Note Transpose -> Pitch Map -> Scale Quantizer -> Instrument

Order matters; Pitch Map can create an out-of-scale note if placed after
Scale Quantizer. Scale Quantizer can move notes across a range boundary
if placed after Note Range. Note Range limits MIDI note numbers, not
continuous expressive pitch bends.

## Applying and testing

Use the incremental V1-to-V2 patch if Note FX V1 is already installed.
Use the cumulative V2 patch only on the unmodified develop snapshot at
e101812a23fdb5287dc17a889688f157f78f7a4e (before the V1 patch).
Do not apply both alternatives.

The CMake target already compiles the shared VfxNoteRange.cpp from V1.
With a CMake build configured for tests:

    cmake --build <build-dir> --target lynx_tests
    ctest --test-dir <build-dir> -R '^lynx_tests$' --output-on-failure

V2 adds seven tests to the 14 V1 processor tests: state and preset
compatibility; every MIDI note at every semitone transposition; every
scale mask in every root and both tie directions and modes; pitch-map
offsets and mutes; expression, merged notes and bypass changes; a four
device chain; and output event capacity / balanced note releases.

The source snapshot lacks JUCE and other vendor dependencies. Full app
compilation, editor layout verification, controller routing, project save
and restore, transport, and rehearsal on the actual Windows build remain
required. Live arpeggiator MPE expression after attack, project-scale/key
change linkage, and Performance Dashboard mapping are not part of V2.

All work can be done in a local feature worktree without remote Git
operations.
