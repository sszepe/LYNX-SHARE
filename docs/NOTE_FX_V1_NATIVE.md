# Note FX V1 — native MIDI devices

This feature combines the Step and Euclidean arpeggiator contribution with a
standard arpeggiator and the previously designed pitch-range filter. It uses
LYNX's existing VFX processing and project-state infrastructure, not an
external plugin. Existing channel arpeggiator settings are unchanged.

## Insert and play

Use the built-in **Arpeggiator** or **Note Range** in the plugin picker
(category Note effect), the MIDI-effects menu of an instrument/MIDI rack, or
a Patcher note connection. As a Channel Rack VFX channel, route its MIDI
output to an instrument using the output-port selector.

Example for a strict two-octave generated bassline:

    MIDI input -> Arpeggiator -> Note Range -> Instrument

Put Note Range after the arp if the generated notes must remain within the
range, including the arp's octave expansion and transpositions. Putting the
limiter first constrains the input chord only.

## Arpeggiator

The three direct mode buttons select a single active mode:

- **Standard:** continuously advances through the held notes; velocity and
  gate apply to each note.
- **Step:** 1–32 steps, with individual enable, transpose, velocity, and gate.
  Shift, randomize, and reset controls are available.
- **Euclidean:** up to three independent rhythm layers with 1–32 steps,
  pulses, rotation, transpose, velocity, accent, and gate.

All modes share the rate, direction, octave count, swing, latch, and velocity
source controls. These settings carry over when switching modes. Each mode's
pattern-specific settings are retained in the saved device state. The change
ends currently sounding arp voices and starts the new mode on the next grid
boundary, keeping the held chord. Stopped transport free-runs from the first
note. Latch keeps the released chord until a replacement chord or latch off.
Presets are grouped by mode in the existing preset menu.

Previously saved standalone Step Arpeggiator and Euclidean Arpeggiator kinds
still load and retain their original editors. New inserts show the combined
device instead. The original channel arpeggiator remains separate. Live
per-note MPE expression after an arp attack is not implemented by this V1
scheduler; initial voice properties are copied by the native VFX path.

## Note Range

The lower and upper MIDI note bounds are inclusive. Select **Block notes**
to discard notes outside the bounds, or **Fold notes** to move them by whole
octaves into the bounds while preserving pitch classes. The 1- and 2-octave
buttons set a range of exactly 12 or 24 chromatic pitches from the selected
lowest note, limited to MIDI 0–127. Custom ranges are also available. Folding
requires at least 12 pitches. Default: C3–B4 (MIDI 48–71), Fold.

Example for C4–B4 (60–71):

| Incoming MIDI note | Block | Fold |
|---|---|---|
| C3 (48) | discarded | C4 (60) |
| E4 (64) | E4 (64) | E4 (64) |
| G5 (79) | discarded | G4 (67) |

Folded notes landing on the same pitch and MIDI colour/channel are merged
into one sounding note. The final input release sends its note-off, so a
second input folding to the same output does not prematurely stop the note.
The first note supplies attack properties and the active owner supplies
voice-property events; this avoids claiming distinct MPE note IDs for a
key-addressed endpoint. Changing the effective range releases existing
mapped notes and applies the new mapping to new attacks. Held inputs are
tracked until release. Panic/flush ends notes and resets the ledger.

The note limiter constrains MIDI note numbers, not expressive pitch-bend or
continuous synthesis modulation. The remaining V1 pitch helpers (scale,
transpose, pitch map) are still independent core helpers; their native
editors are not added by this feature.

## Build and regression checks

The change is based on the source snapshot of develop at
e101812a23fdb5287dc17a889688f157f78f7a4e. Apply the combined patch *instead of*
applying the separate arpeggiator patch and the earlier Note FX core patch.
If the earlier standalone core header is already present and identical,
skip that one file during patch application.

Use the existing local WSL portable build workflow. With a normal CMake
configuration having tests enabled:

    cmake --build <build-dir> --target lynx_tests
    ctest --test-dir <build-dir> -R '^lynx_tests$' --output-on-failure

The test suite includes the contributed step/euclidean regression tests
plus unified modes, live switching, coincident layer hits, short gates
after late attacks, state round trips, presets, note bounds, range folding,
collisions, expression routing and release handling.

On the first app build, also verify the three insertion paths, undo/redo,
project save/reopen, changing modes while holding a controller chord, play
and stop, range setting changes on sustained notes, and routing into a real
instrument. The source archive did not include JUCE or the complete vendor
dependencies, so full Windows/WSL application compilation and UI verification
are still required. Do not rely on new modes for a show before a local
controller/transport rehearsal.

No remote operations are needed.
