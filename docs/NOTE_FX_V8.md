# LYNX Note FX V8 — Real-time modulation and performance control

Incremental development patch for the V7 Note FX and V5 Performance Dashboard
integration. Apply the previous V6-to-V7 patch first. V8 appends five native
device kinds and their parameter IDs, without renumbering V1–V7 devices or
dashboard parameters.

## 1. MIDI modulation devices

Insert these from the existing Note FX device menu, in a MIDI Effect Rack or
Instrument Rack before a receiving instrument. The devices can also be created
as standalone VFX channels and routed to a receiving MIDI port with the
existing routing workflow.

| Device | Main controls | Behavior |
| --- | --- | --- |
| MIDI LFO | Waveform (sine, triangle, saw, square), tempo sync, division or 0.02–20 Hz free rate | Repeating modulation, aligned to song ticks when synced and transport is playing |
| MIDI Envelope | Attack, decay, sustain, release | A shared note-gated ADSR; first held note triggers attack, last release starts release |
| MIDI Random | Sync division or free rate, seed | Repeatable sample-and-hold random value for each modulation period |
| MIDI Steps | Sync division or free rate, 1–16 steps, individual 0–127 step values | Advances one step per selected clock period, wraps through active steps |
| MIDI CC Mapper | Source CC, destination CC, MIDI channel, minimum and maximum, pass-source switch | Remaps matching incoming controller values to the selected destination and range |

All five devices have an Enable/Bypass switch, output CC (0–119), output MIDI
channel (1–16 UI; 0–15 internally), and 0–127 minimum and maximum. Setting the
minimum above the maximum inverts the modulation. Start with the Default,
Narrow range, or Inverted range preset. Output is standard 7-bit MIDI CC,
rather than audio, per-note MPE modulation, NRPN, or direct modulation of an
arbitrary host parameter.

The four generators leave note, note-property, program and incoming CC events
intact. They only add changed CC values, sampled on a bounded approximately
150 Hz grid (sample-rate rounding applies). Generated range changes use an
approximately 20 ms one-pole smoothing on the audio thread. The mapper
responds at the incoming event's offset rather than periodically sampling:
all other CCs pass through; enable Pass source CC to output the source as
well as the mapped controller. The receiver must actually implement the
selected CC; many hosted instruments require MIDI learn or their own MIDI
assignment configuration.

The fixed-capacity event path reserves space for input events ahead of
generated modulation. No dynamic allocations, mutexes, or random-system
calls are used by the modulation processor's audio callback. Parameter
state is exchanged through the existing native Note FX publication mechanism.
The ADSR tracks up to 256 simultaneous distinct held note identities;
additional note-ons still pass through but are not added to the gate ledger.

Synced LFOs, random and step modulation derive their phase from the current
transport tick and tempo during playback. While stopped they run from the
local clock; free-run does not reset at timeline loops. Seeking restores
synced phase, with the next update on the CC sampling grid. The envelope is
note-gated, not transport-triggered. Stopping/panic resets its note ledger
and envelope; the next processing call sends the baseline CC.

## 2. MIDI CC wiring

New VFX control events carry the controller number, normalized value, MIDI
channel and sample offset. Native Note FX processors preserve them without
treating the controller as a pitch; legacy processors are bypassed for these
events on their first output. CCs can be delivered to hosted MIDI receivers
and native instruments that consume the controller, through Patcher graph
edges and the existing standalone VFX MIDI-port routes. MIDI devices are
not guaranteed to react to all controller numbers.

A Patcher-to-host-port connection uses the existing next-chunk port-event
delivery path. Therefore CC timing within a rack is sample-offset routed,
but cross-rack host-port delivery retains the existing chunk latency. No new
physical MIDI hardware mapping, MIDI learn UI or plugin-specific direct
parameter modulation layer is introduced.

Example patch: place MIDI LFO before MIDI CC Mapper and an instrument;
configure the LFO for CC 1, mapper source CC 1, destination CC 74, range
30–100; assign CC 74 to cutoff at the receiving instrument. Map the LFO's
maximum CC and free rate to dashboard macros for live depth/rate control.

## 3. Smooth performance macro transitions

The Performance Dashboard's tools row has a Slew button cycling between
250 ms, 500 ms and Off (250 ms at panel creation). A macro containing only
eligible continuous controls is eased from their current actual values to
the new destination using smoothstep interpolation at the dashboard's
30 Hz message-thread refresh rate. New movements retarget from the current
values; different macros can run together, with the latest movement winning
when they share a destination.

Eligible targets are continuous hosted-plugin parameters, mixer level/pan,
and MIDI modulation range, free rate and envelope parameters. Macro target
identity, availability, bank and project are revalidated before each update.
Other native-note transformations and mixed macros containing ineligible
targets retain the existing immediate behavior; this avoids repeated
note-lifetime-changing reconfiguration. Discrete controller parameters,
waveforms, step counts, bypass and other switches are not interpolated.

Direct knob dragging, project/bank/layout changes, editing, hiding and
snapshot recall cancel pending ramps. The first model update uses the
existing undoable edit path and later ticks use non-undoable continuation;
host writes retain the existing UI-to-host mechanism. The slew duration is
a dashboard-session setting, not a new serialized song/macro field.

This is smooth message-rate performance control, not sample-accurate
automation, plugin DSP parameter smoothing or a snapshot morph. Native
generator min/max smoothing operates separately on the audio thread.
Snapshot recall remains the confirmed, immediate V7 workflow.

## 4. Timeline and clip-specific keys

Enable the existing Follow project key switch on Scale Quantizer, Diatonic
Transpose or the scale-aware Chord Generator. V8 expands the supplied scale
context to include:
- arrangement key markers at the actual played note/strike tick;
- pattern-local key markers at the note/strike's position within the pattern;
- launched clip-grid slot keys (own scale if enabled; project scale when
  inherited; explicit no-key fallback when Scale Mode is off).

For ordinary arrangement clips, a pattern marker overrides the timeline
marker, which overrides the project key. For launched grid clips, the
pattern marker overrides the clip-grid scale, not the unrelated arrangement
timeline. A Default pattern marker restores the relevant inherited scale.
An explicit no-scale marker makes a follow-enabled device use its own
configured fallback. Devices with Follow project key disabled retain their
local settings.

The scale root and mask travel with each incoming attack, rather than a
single mutable per-project selection for every source. This permits clips
with differing keys to be processed concurrently. Existing note IDs are
used in the standalone and instrument-rack ingress paths when provided;
held notes retain their generated pitches and release mappings as in V7.
Existing note-merge rules for identical mapped pitches and colour, and
legacy port/echo/arpeggiator identity behavior, still apply.

The sync clock remains the transport clock rather than automatically
restarting an independent LFO for each launched clip. Key changes affect
new musical attacks; they do not transpose notes already held and do not
alter the CC numbers or ranges.

## 5. Apply and validate

From the fully patched V7 source checkout:

```bash
git apply --check lynx-note-fx-v7-to-v8.patch
git apply lynx-note-fx-v7-to-v8.patch
```

Rebuild the normal LYNX CMake project. The patch adds the modulation source
file to its existing core target. The five serialized Kind IDs are appended
as 25 through 29. Each device uses an LMOD v1 state with validation of
length, type, booleans and numeric ranges. Existing V7 chain preset storage
and dashboard pins continue through the existing validation/serialization
paths; V8 adds the new devices to those paths.

### Verification performed in the development workspace

- Clean apply to a separate pristine V7 checkout, with whitespace check.
- 73/73 native Note FX regression tests passed (66 previous plus seven V8
  tests): state, invalid/truncated bytes, parameter roundtrip, transport and
  free-clock phase, deterministic random/steps, overlapping envelope gates
  and reset, CC map/passthrough, per-source held-note identity, scale
  precedence, and easing.
- Four standalone dashboard layout/snapshot/MIDI/mixer tests passed.
- C++ syntax checks passed for Patcher, RackRenderer and Scheduler in the
  available source extract (the latter two need the fixture's permissive
  compiler flag).

The native test harness substitutes the unavailable FL preset importer and
script factory to exercise the native processors. The workspace is a source
extract without the full JUCE/dependency checkout, so no complete LYNX GUI
build, DAW audio playback, physical MIDI device test, or GUI interaction
test was performed. The dashboard editor integration is source-level only.
New labels use the English fallback where a locale has no translation yet.

Recommended integration or acceptance test in the actual LYNX checkout:
connect a MIDI-monitor/test instrument after a modulation device, verify
CC values and channel in the monitor, scrub/loop the timeline, play two
launched clips in different keys, move a dashboard macro under load,
confirm snapshot recall is immediate, then verify transport stop releases
all voices and the envelope returns to baseline.
