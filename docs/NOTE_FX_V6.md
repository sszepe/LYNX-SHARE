# Note FX V6 — Reusable performance chains and project harmony

Apply this incremental patch on a branch containing Note FX V5, including
the earlier Note FX and Performance Dashboard patches. It does not add
another audio engine, device kind or rack type. The 16 native Note FX
devices keep their existing kind IDs.

## 1. Reusable Note FX chain presets

Open the device-add (+) menu in a **MIDI Effect Rack** or **Instrument Rack**
chain. Choose **Note FX chain presets**. The five included chains are:

| Preset | Ordered devices |
| --- | --- |
| Project harmony | Chord Generator (project scale triads), Note Range (two-octave fold), Velocity Processor |
| Mono bass | Note Range, Voice Limiter (lowest note priority), Note Length, Velocity Processor |
| Rhythmic arpeggio | Chord Generator (project scale triads), Arpeggiator, Note Chance, Note Range |
| Octave cascade | Note Alternator, wet-only Note Echo (ascending octave steps), Velocity Processor |
| Generative pulse | Note Chance, Arpeggiator, Note Length, Velocity Processor |

All preset insertion happens while playback and recording are stopped.
A preset **appends** to the existing MIDI effects in the chosen chain
before its instrument and audio effects. Nothing is replaced. Use one
empty MIDI chain for a clean starting point. The rack compiler creates
the connections just as it does for individually inserted effects.
New device names are unique in the rack, to avoid ambiguous dashboard
pins. Repeated insertion is intentional and adds another copy.

**Save Note FX chain...** saves the native MIDI FX sequence, including
settings and bypass states, in a small standalone `.lynxnotechain` file.
The default folder is the application's local Presets/Note FX folder,
as resolved by the existing platform settings path (including portable
mode). Files may be stored wherever you choose and copied between systems.

**Append Note FX chain...** opens this file. The loader validates the format
version, size, number of devices, native state and effect type before
making any project changes. It rejects unsupported or corrupted effects
rather than loading only part of the preset. The edit is one undo step.
Capture saves the native VFX sequence only; it does not save instruments,
audio effects, chain zones, macros, hardware MIDI setup, port routing,
device identity or dashboard pins. Drum Racks, Audio Effect Racks, and
legacy/FL-only VFX are not supported by this preset workflow yet.
Use the normal project/template save for the complete performance setup.

## 2. Scale-aware chord generation

In Chord Generator, switch **Diatonic chord** on to stack every second
degree of the selected scale instead of using a fixed chord shape.
Choose 2, 3 or 4 voices. The original fixed chord type remains stored
and becomes active again when Diatonic chord is off.
Inversions move the lowest stack voices up by an octave and Chord spread
raises alternating voices as in V5. Different scales (especially
pentatonic or whole-tone) can produce unconventional voicings.

Example in C major with three voices:

- C produces C–E–G.
- D produces D–F–A.
- E produces E–G–B.

In C natural minor, C produces C–E-flat–G. Out-of-scale source notes
are snapped to the nearest scale note (ties to the lower pitch), or
blocked if Block notes is enabled. Out-of-MIDI-range generated pitches
are dropped individually. Use Note Range afterward for octave folding.

## 3. Follow project key

Chord Generator (diatonic mode) and Diatonic Transpose have a
**Follow project key** switch. By default it is off, preserving V5
behavior. When on, the effect reads the project's authoritative key
and complete scale mask from the published song snapshot. This is
the project-wide key edited by the existing project Key control.
The effect's own root and scale remain saved as a fallback whenever
the project has no chosen key. The fallback can still be edited.

The actual project scale is not limited to the sixteen native fallback
scales. The mask is compiled when the rack snapshot is built, not
allocated or looked up in an audio callback.

New attacks use the latest project key; already sounding notes retain
their pitches and release identities. Updating the project's key alone
does not flush the effect's ledger. Existing notes are not retuned or
retriggered. Changing effect settings, presets or bypass state retains
the existing V5 release behavior. Individual pattern key markers, clip
scale overrides and automatic timeline key changes are **not** followed
by this version. They need a separate per-source-note context, especially
when clips in different keys play at once. The existing Scale Quantizer
and Pitch Map retain their local scales.

## 4. One-click performance bank

In Performance Dashboard select a track with one identifiable instrument
channel, select an **empty** dashboard bank, then click **Note FX setup**
while stopped and MIDI is disarmed. The bank is populated with up to 12
valid native controls, including bypass buttons and (where appropriate)
musical parameter pins. Four suggested macros are available when their
parameters exist:

| Macro | Possible targets |
| --- | --- |
| Motion | Note Chance probability, Arpeggiator swing |
| Echo space | Echo decay and gate |
| Dynamics | Velocity compression and gain |
| Variation | Humanize timing/velocity jitter, Note Repeat gate |

The preset chooses up to two matching targets per macro with conservative
normalized endpoints. It never writes device parameter values, overwrites
an existing populated bank, recalls a snapshot, arms MIDI, or assigns
hardware controls. Unresolved/ambiguous devices are skipped. The normal
dashboard macro editor allows you to adjust endpoints and targets.
The existing MIDI Setup maps your physical controller buttons and knobs
to the generated pins/switches/macros. Save the project/template to store
the resulting layout and controller setup.

As in V4/V5, dashboard resolution supports a standalone channel and direct
native VFX nodes in the channel Patcher/rack. Nested racks may play
project-key-aware effects but are not automatically enumerated in dashboard
banks. Macros change real device settings and may cut held notes or cancel
an echo tail. They are not sample-accurate or click-free automation.
Audition the new macro ranges before performance use.

## 5. Compatibility and verification

- All six V5 generative effects preserve their prior state encoding when
  their V6 fields are untouched. Extended harmony state uses LGEN version
  2; V5 does not interpret it. Keep a project backup if opening older builds.
- The V6 dashboard IDs for Follow project key, Diatonic chord and Chord
  voices are appended. Layouts containing those pins require V6.
- Existing native state and chain presets are validated before use.
- Chain files remain separate from any hosted plug-in preset formats.
- No remote or upstream operations are involved.

Build with the usual local portable build script. In a V6 build, try
two different project keys with a held chord, then release the chord
and attack again. Save/load a chain into a populated Instrument Rack;
verify the original instrument, MIDI FX, and audio slots remain.
Test the preset bank, macro edit, snapshot recall, and MIDI mapping
with your actual controller. Verify missing/invalid chain files and
undo/redo while stopped.
