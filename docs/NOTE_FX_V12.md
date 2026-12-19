# LYNX Note FX V12 — timeline and live scene performance

V12 completes a new opt-in performance scene engine on the existing V11
Modulation Matrix. All earlier devices remain in place: arpeggiators, note
range and pitch processing, note timing, repeats, humanize, chance, chord
and diatonic tools, echo, velocity, voice limiting, alternation, MIDI LFO,
ADSR, seeded random, step modulation, CC mapping, the four-source modulation
matrix, Rack/Patcher links, macro easing, and source-aware key changes.

## 1. Quick start

In a Matrix editor:

1. Set a route, e.g. enable Mod 1 and source A on CC 1. Set base and
   the source depths. For a hardware destination, enable Send and pick an
   output CC and channel; for a native/hosted parameter, connect Mod 1 in
   Patcher as before.
2. Select Scene 1 and Capture. Change the base and depths; select Scene 8
   and Capture. Recall Scene 1 to return to the stored starting levels.
3. Enable **Performance**. This switches off manual A/B morph if active;
   its current interpolated levels are latched as the initial values.
4. Set Scene CC to 20, channel to Any, Quantize ticks to 960, Fade ticks to
   960. Send channel CC 1 first to initialize the modulation source. Send
   CC 20 with raw value 7 to request Scene 8. The request starts on the
   next quarter-note boundary and fades for one quarter note.
5. The status shows the queued or target scene. The row meter shows the
   actual normalized output, not merely a scene name.

**Quantized scene performance** is a new preset with Scene 1 and 2
captured, CC 20 routing, one-quarter quantization and one-quarter fade.
Send CC 20 value 0 or 1.

## 2. Trigger and timing reference

| Control | Range / meaning |
|---|---|
| Performance | Opt-in runtime recall; manual A/B morph and performance switching are mutually exclusive |
| Scene CC | -1 = disabled, 0–119 = chosen MIDI CC |
| Channel | Any or MIDI 1–16 |
| Pass trigger | Forward recognized scene messages to downstream MIDI; off consumes them |
| Quantize ticks | 0 = immediate, 1–15360 ticks; 960 = quarter |
| Fade ticks | 0 = instant, 1–15360 ticks; linear interpolation of all scene levels |
| Binding slot | Eight entries each for clip bindings and absolute timeline cues |
| Clip UID | Stable hexadecimal Playlist clip ID, 16 hex digits |
| Clip scene | Disabled or Scene 1–8 |
| Timeline tick | Absolute nonnegative integer song tick |
| Cue scene | Disabled or Scene 1–8 |

Common straight grids: 240 ticks = sixteenth, 480 = eighth, 960 = quarter,
1920 = half, 3840 = four quarters. Grid is anchored to song tick zero, not
to a time-signature-aware bar calculation. A 3/4 bar would be 2880 ticks.
The duration follows tempo, including changes between blocks. When stopped,
MIDI/clip requests start immediately, using the current BPM for the fade.
Timeline cues only run during playback.

Raw CC values 0–7 recall scenes 1–8 respectively. A recognized trigger
must refer to a captured scene; it is reserved and never also evaluated as
an ordinary matrix source. Unrecognized values and mismatched channels
continue through ordinary CC handling. This design makes scene control
independent from V11's normal pass-source switch. Use a button/encoder
mapping that sends these exact raw values rather than a 0–127 sweep.

Each scene stores eight bases and four signed source depths per route, not
source routing, output assignments, curves or slew settings. Transitions
interpolate those levels in floating point. The current level is used as
the source for an interrupted transition; the target of an in-progress
transition is reported as the active scene. Existing route slew still
applies *after* scene interpolation. No outputs are sent until at least one
enabled input has provided a valid value. CC is seven-bit and duplicate
values are suppressed; direct parameter links remain graph-piece-rate.

## 3. Clip-specific scene snapshots

1. Play the Playlist clip while its MIDI path reaches this Matrix.
2. Choose a binding slot. Click **Use last clip** to copy the most recently
   observed nonzero clip UID into the UID field (or type the hexadecimal UID).
3. Choose a captured clip scene, click **Apply clip**. Choose Disabled and
   Apply clip to remove the entry.
4. Switch to another clip or restart playback, then play the bound clip.

A binding follows the existing stable UID when a clip moves. A copied
clip with a different UID needs its own binding. A performance mode clip
with no stable UID cannot bind. The scene request occurs on the first
note attack after the source clip changes; repeated notes from the same
clip do not continually restart it. An overlapping different source clip
or a live note resets the last-attack identity. Latching is channel/node
wide, not per voice; when multiple mapped clips attack on the same sample,
the last matching event in the host's ordered input wins. A silent clip
does not trigger just by passing its start edge. These choices avoid
altering the timeline's existing note/clip schema and preserve the
source-scale context for harmony effects.

## 4. Timeline cues

Choose a binding slot, set **Timeline tick** and **Cue scene**, then
**Apply cue**. This is separate from the clip binding in the same slot.
Disable and apply to remove a cue. Eight independent cues are available.

For a 4/4 project, ticks 0, 15360 and 30720 are the starts of bars 1, 5
and 9. Assign Scene 1, Scene 2 and Scene 8 at those positions respectively.
Cue transitions begin at their exact absolute tick (sample-rounded) and
use Fade ticks; they do not wait for the quantization grid.

On playback start, seek or loop discontinuity the engine clears pending
recalls and immediately chases the latest captured cue at/before the
current song position. Before the first cue the configured base levels
are restored. The existing per-route slew may smooth that recall. On
continuous playback, a cue begins its normal fade. A cue clears an older
queued recall; incoming scene/clip requests at that sample can supersede
it. A later quantized request replaces an earlier pending request. A
request for the already-targeted scene cancels a different pending
request, without restarting its current fade. A stop cancels pending
quantization; a completed/in-flight scene can remain while stopped.
A reset/panic clears source values and runtime scene state; if playback
continues the current timeline cue can be chased again. Editing settings
resets runtime scene selection and re-chases the timeline on playback.

These are a compact in-device timeline scene automation system, not a
new DAW-wide automation recorder. Native host automation lane recording
and a visual clip-launch-grid scene assignment editor are not added in V12.
Existing V10/V11 dashboard morph controls and live mappings are retained.

## 5. Data and integration

- LMTX v4 appends 24 bytes of performance settings, eight 12-byte clip
  records, and eight 8-byte timeline cue records to the V3 body. The
  previously serialized V1/V2/V3 format is preserved byte-for-byte when no
  V12-only settings are used. Parser strictly bounds values, rejects
  duplicate active clip UIDs and cue ticks, and fails closed on truncated
  or extra bytes. Uncaptured scene references are stored but inert.
- Stable 64-bit source clip UID travels alongside the original
  sourceScaleRoot/mask on scheduled Playlist note events through
  RackRenderer and Patcher routes. Legacy live inputs carry zero.
  Direct dispatch, queued MIDI ports, internal note processors, and
  returned Patcher port events propagate the UID where those routes
  preserve the native Note FX voice event. External plugin-generated
  MIDI cannot recover an absent originating clip UID.
- The fixed triple-buffer mailbox remains single message-thread producer,
  single audio-thread consumer. Scene transitions and routing use bounded
  fixed storage; no MIDI callback allocations are required for new logic.
- The eight output IDs and V11 performance parameter IDs remain stable.
  Old projects with default performance settings run the previous
  modulation engine behavior. V12 opt-in settings require V12 to read.

## 6. Reproducible tests

From the full source snapshot:

```sh
python3 tests/note_fx_native/run.py --jobs 3
```

For the focused matrix sanitizer stress test (Linux, GCC):

```sh
g++ -std=c++23 -O1 -g -fsanitize=address,undefined \
    -fno-omit-frame-pointer -pthread -Isrc \
    tests/note_fx_native/matrix_stress.cpp src/core/VfxMatrix.cpp \
    -o matrix-stress
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 ./matrix-stress
```

The test-only harness runs the real core note processors and mock-hosted
Patcher targets, not the unavailable JUCE app. LeakSanitizer cannot
operate under the restricted execution environment; the command verifies
ASan/UBSan with leak detection disabled. Full GUI builds, real MIDI
hardware and live multi-track end-to-end sessions require the full upstream
LYNX build and dependencies. See README_NOTE_FX.md for archive scope.
