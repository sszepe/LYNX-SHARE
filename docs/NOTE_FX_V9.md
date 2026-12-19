# LYNX Note FX V9 — Modulation Matrix

Incremental patch for the V8 Note FX integration. V9 adds a native
eight-route **Modulation Matrix** that can distribute the V8 generators' MIDI
CCs to multiple destinations, or drive Patcher parameters directly through
existing normalized control cables. Existing V1–V8 device IDs and parameter
IDs are preserved. Modulation Matrix is appended as kind 30.

## 1. Matrix controls

Insert Modulation Matrix from the native Note FX device menu. Use the same
MIDI routing already used by the MIDI LFO, Envelope, Random, Steps and CC
Mapper from V8.

Each row, named **Mod 1** through **Mod 8**, has independent settings:

| Control | Range / function |
| --- | --- |
| Route | Enable or disable this row without deleting its settings |
| Input CC | 0–119 |
| Input channel | Any, or channel 1–16 |
| Polarity | Unipolar or bipolar |
| Base | 0–100% normalized offset |
| Depth | −100% to +100%, including inversion |
| Slew | 0–2000 ms one-pole time constant |
| MIDI CC Send | Enable the optional MIDI output for this row |
| Output CC | 0–119 |
| Output channel | 1–16 |
| Live in / out | Source bar (top), normalized output bar (bottom), output percentage |

A row's direct control output becomes active after its first matching source
CC. Repeating the same Input CC in several rows creates several destinations
from that source. An input set to Any uses the latest matching channel's
value. Source values are held until another matching event arrives. Source
and destination are normalized to 0–1 internally.

The two polarity modes differ before clipping the result to 0–1:

- Unipolar: output = base + depth × source.
- Bipolar: output = base + depth × (2 × source − 1).

Thus Base 50%, Depth 50%, Bipolar produces an output from 0 to 100%, with
center at 50%. Depth −50% inverts this behavior. When combining a base and
depth whose numerical span extends beyond 0–100%, the output saturates at
the endpoints. This is absolute normalized control, not the CLAP polyphonic
modulation API or additive modulation around a separately moving host base.

Global Enabled/Bypassed controls the matrix. Pass matched CC forwards the
original received CC as well as row-generated values; turn it off to
consume controllers matched by at least one enabled row. All unrelated
controllers, notes, expression and program events pass through unchanged.

Defaults enable the first row as CC 1 → Mod 1, but MIDI CC Send is off.
The default configuration therefore does not generate any new CC until a
row's Send is enabled. Built-in presets include:

- Default: first direct output ready for CC 1.
- Empty: all routes disabled.
- CC fan-out: CC 1 drives CC 74 and inverted CC 71.
- Bipolar dual: two opposite-polarity direct outputs centered at 50%.

## 2. MIDI CC destinations (standalone, rack or Patcher)

Connect a V8 MIDI LFO, Envelope, Random, Steps or CC Mapper to the matrix's
note/event input. Configure each source to output a distinct controller
number when separate sources are needed. Set matching row input CCs and
enable Send for the rows that should generate new CC.

Example: live filter and resonance motion:

1. MIDI LFO: sync 1/4 note, triangle, output CC 1.
2. Matrix Mod 1: Input CC 1, Bipolar, Base 50%, Depth +35%, Slew 20 ms,
   Send CC 74 on channel 1.
3. Matrix Mod 2: Input CC 1, Bipolar, Base 40%, Depth −25%, Slew 50 ms,
   Send CC 71 on channel 1.
4. Connect matrix MIDI output to an instrument that recognizes/learns these
   controllers. Adjust its MIDI assignments if necessary.
5. Turn off Pass matched CC if the instrument should not also receive CC 1.

Use distinct destination CC/channel pairs for independent routes. If rows
share a MIDI destination, changes overwrite one another rather than sum;
same-sample changed outputs are emitted in row order. A row can use both
its MIDI CC output and its direct control cable(s). Do not build feedback
loops by feeding routed controllers back to their own sources.

## 3. Direct plugin parameter mapping (regular Patcher)

For persistent direct mapping, insert the matrix in a **regular Patcher**
instrument or effect, not the generated compact Instrument/MIDI Effect Rack
Map.

- Cable a V8 modulation generator's MIDI output (or Patcher's Notes/MIDI
  input) to the matrix MIDI input, to supply controller events.
- In the Patcher Map, activate the intended hosted instrument/effect
  parameter input from **Inputs → Parameters**.
- Cable a matrix control pin **Mod 1 … Mod 8** to that parameter input.
  Multiple cables can be drawn from one Mod output to different parameter
  pins. Existing Patcher cable curves and scaling remain available.
- MIDI Send is not required for direct control cables.
- The plugin's parameter changes use Patcher's standard normalized,
  change-only setParameter path. The destination is the actual selected
  parameter input, not a guessed parameter number or an arbitrary CC.
  Verify mappings again if the receiving plugin is replaced.

Direct cables use Patcher's existing previous-piece control-output contract:
the last normalized output of a piece is seen in the next piece.
This is block-rate host parameter control, not per-sample plugin automation.
The optional MIDI CC path retains the V8 event sample offsets and
cross-rack host-port latency rules.

The compact Rack recompiles its generated graph during edits, so arbitrary
direct matrix cables would not persist there. V9 hides those controller pins
in generated Rack Maps and rejects such connections instead of silently
allowing them to disappear. Use the CC Send path for compact Racks or use a
regular Patcher for direct mappings. A standalone channel also uses CC
routing, not global project-wide direct parameter links.

Inactive/uninitialized, disabled and reset rows do not write zero or the
base value to a connected parameter. The graph skips inactive outputs
entirely, invalidates the last sent cache, and re-arms when the next valid
source value arrives. Bypassing or resetting stops modulation while retaining
the receiving parameter's last value; it does not restore a saved original
value. Changes from a new configuration enter the ordinary audio
publication and previous-piece control timing.

## 4. Performance Dashboard

V9 appends stable parameter IDs for all eight rows' enable, base, depth and
slew, plus the global Pass matched CC switch. Pin these values through the
existing Note FX dashboard parameter list. Base, depth and slew support
macro assignment and the V8 optional 250/500 ms dashboard transitions.
Switches remain discrete.

The Note FX setup template offers row 1 depth in the Dynamics macro and
row 1 base in the Variation macro when available and room remains.
Add the desired rows manually for more customized performance layouts.
The template does not overwrite existing banks.

Macro endpoints are normalized, so a depth from normalized 0.5 to 1.0 is
0% to +100%; normalized 0.0 to 1.0 spans −100% to +100%.

The matrix's own slew is separate from dashboard transition time: it moves
the actual routed destination at the audio processing rate. A slew time
constant of 100 ms moves about 63% of a step after 100 ms, about 95% after
300 ms. The first matching input activates the mapped value immediately;
subsequent source/base/depth changes slew from the current value. The
fixed-point input/output CC messages are 7-bit; the direct output and slew
calculation use normalized floating-point values.

## 5. Real-time design and compatibility

- Fixed eight route states and lock-free triple-buffered configuration.
  No allocation or destruction of a settings object on the matrix audio
  callback, even while the UI rapidly republishes edits.
- Continuous double-precision slew accumulation and convergence snap
  prevent long time constants from stalling short of their destination.
- Unchanged generated MIDI values are suppressed. Zero-slew rows and first
  source activation react at the input sample offset. Slewed rows send
  changed MIDI values on a bounded grid of up to about 150 updates/sec per
  route. Direct control outputs retain more precision than MIDI CC.
- Input events have priority over optional generated events at the fixed
  event-list capacity. A deferred latest value can be sent in a later piece.
- Lock-free live meter reads do not access the audio-thread route state
  or alter processing. The editor refreshes its input/output meters at 30 Hz.
- Route/source changes, bypass and panic invalidate stale held source values;
  automatic sleep checks also notice pending matrix edits and resets.
- Matrix state uses a strict fixed-length LMTX v1 format; invalid settings
  load transparent inactive routes, with no unsolicited CC or parameter write.
- Existing Note FX chain presets can save/recall the new device's state.
  Chain preset recall remains V7's stopped, ordered, matching-device recall.
  Graph cables are part of the Patcher document, not a Note FX chain preset.
- Timeline sync and per-source clip key processing retain V8 behavior. The
  matrix consumes the generated CCs from whichever V8 synced source is
  connected. No independent clip-phase reset is introduced.

## 6. Apply and verify

From a fully patched V8 source checkout:

```bash
git apply --check lynx-note-fx-v8-to-v9.patch
git apply lynx-note-fx-v8-to-v9.patch
```

Rebuild the normal LYNX CMake project. The new core source is registered in
the existing core target. The patch also registers the V9 native and
Patcher graph regression tests in the existing test suite.

### Workspace verification

- Clean incremental application to a pristine V8 baseline; whitespace check.
- Native suite: 83/83 pass, including the 73 V8-and-earlier cases, the
  strict matrix state and dashboard-pin tests, fan-out and channel filter,
  passthrough/consumption, bipolar math, slew/capacity/reset, long-slew
  convergence, concurrent publication, dashboard setup and actual Patcher
  direct-control routing test.
- The Patcher test runs the real Patcher graph with fake hosted instrument
  and effect receivers; it checks multiple direct parameters, cable curves,
  previous-piece timing, no initial/bypassed parameter writes, reset and
  rearm, and rejection of invalid/generated-Rack connections.
- Focused AddressSanitizer and UndefinedBehaviorSanitizer matrix stress
  passed with concurrent state publication and route resets (leak detection
  disabled in this execution environment; not a full application sanitizer run).
- Four standalone dashboard layout, bank/macro, snapshot/MIDI and mixer
  suites pass. Patcher compilation and RackRenderer / Scheduler syntax
  checks passed against the source extract.
- The native fixture replaces unavailable FL preset/script functionality,
  and the graph fixture supplies limited unrelated dependency stubs with
  real Layer and delay-line code. No actual hosted plugin or audio device
  is loaded in the tests.

A complete LYNX JUCE GUI build, Windows build, live hardware MIDI session,
and actual VST/CLAP plugin-host verification were not available in this
source extract. The new editor and Patcher pin UI are source-level
integrations; visual rendering/interaction and plugin-specific behavior
must still be checked in the full application. New UI labels use English
fallback in languages without updated translation catalogs.

Suggested real-application acceptance: send a synced LFO into two matrix
rows, observe both meters, monitor the MIDI CC output, connect a regular
Patcher Mod pin to separate instrument and effect parameters, sweep a
dashboard depth macro while transport is playing, change source channel,
stop/panic, and verify that bypass does not unexpectedly move a
destination. Save/reopen the regular Patcher to verify direct cable and
matrix-state persistence.
