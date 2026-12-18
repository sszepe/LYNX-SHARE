# Performance output (PA), V3

Open the clip grid's **PA: STEREO / MONO / MONO BASS** status strip,
**Mixer > Performance output...**, or the Session Mixer's **Main Out >
Performance output...** chooser. The strip stays visible while in the
clip grid, including when its ordinary footer is hidden. It shows the
requested mode, mute, overload and limiter/restart state. The settings
are device controls, not project effects.

## V1 — output modes

- **Stereo**: unchanged normal stereo samples at 0 dB trim, with limiter
  and mute off (initial, neutral settings).
- **Dual mono**: both sides carry 0.5 × (left + right). Identical centred
  signals retain their sample amplitude; panned signals are attenuated
  and opposite-polarity signals cancel.
- **Mono bass**: a complementary one-pole high-pass filter on the Side
  signal narrows bass while preserving Mid and most treble width. Adjust
  the frequency between 40 and 250 Hz (default 120 Hz). This is a gradual
  stereo-width transition, not a brickwall crossover.
- **Output trim**: -24 to 0 dB. Mode, trim and bass changes ramp over
  about 20 ms.
- **Source correlation**: short-term correlation BEFORE any fold-down.
  Negative readings indicate mono compatibility risks; silence or one
  silent channel can make correlation undefined.

## V2 — venue profiles

1. Set the desired output mode, trim, bass frequency, limiter request and
   limiter ceiling.
2. Enter a venue name and press **Save / update**. This explicitly saves
   the current settings and marks the profile for next startup. Press
   Save / update again to keep later edits. No write happens on every
   slider tick.
3. Choose a saved venue and press **Load** to apply it and set it as the
   startup venue. **Delete** removes the selected profile without changing
   the currently audible settings. **Neutral stereo** clears the startup
   selection and requests neutral settings without unmuting the PA.

The profiles are in `performance-output-profiles.txt` under LYNX's normal
settings folder (using `PluginHost::settingsFolder()`, so it follows the
fork's portable-settings path where supported). They are not stored in
projects. The file is versioned and replaced via a temporary file; an
invalid/unsupported file is left intact and profile writes are disabled
until the file is corrected or moved aside and LYNX is restarted. An
invalid existing file also starts the PA muted.

The last explicitly saved/loaded profile is automatically restored before
the device starts. **A restored venue starts with the PA muted.** Release
the mute deliberately when routing and levels are confirmed. If there is
no active saved venue, a new instance starts in neutral stereo, with the
limiter and mute off. Mute is a runtime latch, not part of a profile.
Loading, saving, deleting or resetting a profile never releases mute.

Profiles contain only PA DSP settings, not physical channel numbers,
driver/device settings, mixer routes, MIDI mappings or set lists. This
deliberately avoids silently changing hardware or project routing.

## V3 — safety stage

- **MUTE PA / UNMUTE PA**: controls both selected physical Main Out
  channels (or the selected single channel). Mute reaches zero in ~5 ms
  after the audio callback receives the request. Unmute ramps up over
  ~30 ms. Transport, clip playback and separate hardware cues continue.
  The latch survives a device restart in the same engine.
- **PA inter-sample limiter**: optional, linked across the physical PA
  pair, after routing, shared contributions and global device gains.
  It estimates inter-sample peaks using 4x, 32-tap windowed-sinc
  reconstruction, with a conservative positive/negative contribution
  bound that remains valid during gain changes. A ~5 ms lookahead and
  ~100 ms release reduce peaks without hard clipping. It has a small
  additional internal guard margin and may attenuate some waveforms
  **more** than a mastering limiter.
- **Ceiling**: -6 to -0.5 estimated dBTP, default -1.0. Enable/disable
  and ceiling changes take effect at the **next device start**. The PA
  strip/panel shows a pending restart until the requested configuration
  is active. Stop playback and reopen the device through Audio Settings
  (or restart LYNX after saving the profile) before a show. Do not change
  driver/device or hardware routing while performing.
- Limiter adds approximately 5 ms to the PA path only when active.
  Device heard-latency and MIDI synchronisation use this added delay.
  Separate hardware outputs remain undelayed, so parallel analogue paths
  can require external time alignment. The limiter does not alter graph
  plugin-delay compensation or offline exports.
- **PA peak**: 4x estimated inter-sample peaks on the chosen physical
  outputs after safety processing, before the existing clipping stage.
  Overload latches when the estimate reaches 0 dBTP or an invalid
  sample is detected. **Clear overload** clears the latch. A limiter
  gain-reduction readout is shown when the limiter is active.

The limiter is a conservative software safety tool, **not an
ITU-R BS.1770-certified true-peak meter/limiter**, nor a hearing/speaker
protection guarantee. Its meter is an estimate and different reconstruction
filters/analogue stages can produce different peaks. It cannot prevent
overload later in a mixer, amplifier or PA. Use normal venue gain staging,
a hardware mute and the venue's own loudspeaker protection.

## Routing and scope

The mode/trim stage processes only the graph master before routing.
The limiter/mute/peak stage follows routing and all device gains, and acts
on the selected **physical master output(s)**. Any cue/direct contribution
that shares those physical channels is also limited and muted. Separate
cue/direct channels bypass both stages. If a separate direct channel is
connected to the club PA, it is **not** silenced by MUTE PA. Check the
physical configuration before using it. In an audio callback held silent
for an export, the delayed PA buffer is discarded. The latency-ping
diagnostic is disabled while PA mute/limiter is active; a ping interrupted
by safety controls is not saved as a valid measurement.

At least two graph output channels are required for stereo fold-down.
For a single physical PA cable, keep the first stereo interface pair
active, select a single-channel Main Out route, then choose Dual mono.
For separate headphones, route Cue Out to its own physical pair.
Keep the master-output target fixed during the show.

Offline audio and DAWproject exports do not use this device-only
processor. The visible status strip is specific to the clip grid,
not a new global toolbar/arrangement view. The PA panel labels are
currently English. Real-time multi-device and hardware integration
still need testing on the target build.

## Standalone DSP and profile tests

From the repository root:

```bash
g++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -Isrc \
    tests/PerformanceOutputModeTests.cpp -o /tmp/lynx-performance-output-tests
/tmp/lynx-performance-output-tests
```

These tests do not require JUCE. They exercise neutral bypass, mono
fold-down, smoothing, trim, mono bass, source correlation, peak/overload,
single-channel behavior, profile serialization and invalid-file rejection,
mute ramps, route changes, restart-pending state, fixed limiter delay,
linked gain, inter-sample overload and randomized burst stress at 44.1,
48 and 96 kHz. Representative limiter tests also use an independent
longer 8x sinc reconstruction. They are not a full application build,
certification test or a substitute for real interface tests.

### Venue acceptance checklist

- Save, close and reopen LYNX; verify the profile restores and starts
  muted. Verify a neutral installation starts as normal.
- Stop playback, switch limiter on/off or change ceiling, reopen the
  device, and confirm the status reflects the active configuration.
- Route Main Out to 1/2 and cue to 3/4. Use a moderate test signal;
  confirm MUTE PA silences 1/2 but not 3/4, and unmute is gradual.
- Repeat on a single physical output and a non-default stereo pair.
- Compare stereo, dual mono and mono bass while listening for cancellation.
- Confirm the Windows portable build's settings folder holds the
  profile file and that another project does not change the mode.
- Check recording, MIDI timing, hardware monitoring and export parity
  on the actual device. Do not use the limiter as a substitute for
  PA protection or switch device configurations during a performance.

## V4: PA MIDI assignments

Choose **Performance output → MIDI…** while stopped. PA MIDI is disabled
by default. Select an enabled MIDI input and an action, press **Learn control**,
move the intended control, check its channel and number, then **Save binding**.
Repeat for other actions and enable PA MIDI when ready. Changes are saved
globally in `performance-output-midi.txt` alongside venue profiles. They do
not belong to songs, and switching venue profiles does not replace them.
Disable or remove assignments while stopped; if the mapping file is invalid,
LYNX leaves it intact and disables the mappings. Back it up and remove or
repair it with LYNX closed before retrying.

| Action | MIDI input / feedback |
| --- | --- |
| Stereo, Dual mono, Mono bass | Note/CC button; selected-mode LED |
| Output trim (−24 to 0 dB) | Absolute CC with soft takeover; current position |
| Bass frequency (40–250 Hz) | Absolute CC with soft takeover; current position |
| PA mute | Note/CC button; mute LED |
| PA unmute | Separate momentary button, hold 0.5–5 s and release; no output feedback |
| Clear overload | Momentary button; no feedback |
| Overload, limiter active, restart pending | LED-only address; input is consumed but has no action |

For remote unmute, release the button once after connecting/learning,
then hold and release deliberately. A subsequent mute, audio device restart,
missing active master output, or pending limiter restart prevents unmute.
The limiter enable/ceiling, profile loading and device reconfiguration remain
on the PA panel rather than on MIDI buttons. The on-screen PA mute remains
available. Use a hardware emergency mute at the venue; MIDI is not a
fail-safe physical control.

### Controller coexistence

PA owns only the exact learned input device, MIDI channel, type (note or CC)
and number when enabled. Other controls work normally. It takes precedence
over project MIDI links on that exact address. An address used by any input
or feedback entry in a controller profile, including an inactive layer, is
protected: choose an unused address, or deliberately free one in a **copy**
of the profile. A conflicting mapping becomes inactive rather than silently
stealing a profile control. Duplicate device names are suspended. Feedback
uses LYNX's existing paired controller MIDI output; check the assignment
status to confirm a matching port.

- **BCF2000**: use an unused fader programmed for absolute 7-bit CC. Assign
  output trim and enable position feedback for the motor fader if desired.
  Check the actual returned values and disable firmware MIDI echo/thru.
- **BCR2000**: use an unused encoder in absolute 7-bit CC mode. Assign bass
  frequency or trim, with position feedback for its ring if supported by
  that preset. Relative encoder and 14-bit protocols are not part of V4.
- **Launchpad Mini MK3 / X** with the clip-launching profile: the default
  profile already reserves the clip grid and associated buttons. To dedicate
  two top-row buttons to PA mute/unmute, make a personal copy of the profile
  under Settings/Controllers, rename its `name`, and remove its input lines
  `cc 96 ch 1 = transport.play` and `cc 97 ch 1 = clips.stop`, and the two
  corresponding feedback lines for `transport.play` (CC 96) and `clips.stop`
  (CC 97). Reload controller profiles and explicitly select the renamed copy
  for the MIDI/programmer interface. Learn CC 96 as PA mute (LED on value 5,
  typically red), CC 97 as PA unmute (feedback always off). Check the actual
  addresses/palette on the hardware. This **replaces** the two hardware
  transport/stop-all assignments only; the clip pads, scenes, navigation
  and Stop layer remain available. No built-in profiles are modified.

LED feedback is ordinary note-on velocity / CC value, with zero for off
and a configurable on value 1–127 for discrete status. Continuous controls
receive 0–127. MIDI feedback is sent only when its value changes, with a
short echo-suppression window; keep device MIDI thru/echo off. The mute
action always wins, even if an echoed mute LED causes another mute.

### V4 acceptance checklist (in addition to V3)

- With PA MIDI disabled, confirm existing controllers and project MIDI
  links behave exactly as before. Save/reopen to verify mappings persist.
- Learn a dedicated trim fader; change trim with the mouse and verify the
  fader does not jump the value until it crosses the current position.
- Select different modes via the UI and check LED feedback on the paired
  MIDI output; verify disconnected inputs suspend and reconnect cleanly.
- Confirm a profile-reserved address is rejected, including a Launchpad
  clip pad. Test profile switching and ordinary controller maps.
- Test mute/unmute at low monitoring level first, including quick tap,
  held release, a second mute during the hold, device restart, and pending
  limiter changes. Verify the controller never unmutes from feedback.
- Verify feedback-only addresses never modify the audio settings; check
  the limiter active, overload and restart-pending indicators.
- Test both Windows portable builds and Debian native builds with real
  interfaces/controllers before relying on any of these features live.

The standalone command above now also tests mapping persistence and
strict input validation, soft takeover, feedback, device/address matching
and guarded unmute. Full application and hardware testing are still
necessary.

## V4.1: reusable PA controller layouts

**Performance output → MIDI… → select your MIDI input → Presets…**

A controller preset stores only PA MIDI addresses/actions and feedback
preferences. It is not a venue profile, a controller session profile, a
hardware configuration dump or a project. It never switches physical
audio outputs, changes PA processing/venue settings, or starts music.
All edits require stopped transport; applying a layout additionally
requires the global PA MIDI checkbox to be **off**. Select the input and
layout, review the addresses, explicitly confirm replacement and apply.
Only the chosen input's PA entries are replaced. Other input mappings
remain intact. A controller-profile collision rejects the entire layout.
After checking addresses, return to MIDI, deliberately re-enable PA MIDI
and test at low level. No layout is selected automatically.

### Included programmable layouts

The channel/CC numbers below are **LYNX custom conventions, not claims
about hardware factory defaults**. They are keyboard/controller-side
programming instructions. No hardware editor files, automatic SysEx,
controller firmware changes or native MASCHINE integration are included.
Use V4 MIDI learn for a layout that differs, and save that layout as your own.

| Control / action | BCF2000 | BCR2000 | MASCHINE JAM |
| --- | --- | --- | --- |
| Trim | spare fader | spare absolute encoder | spare absolute-CC touch strip |
| Bass frequency | spare encoder | spare absolute encoder | spare absolute-CC touch strip |
| Stereo, dual mono, mono bass | 3 momentary buttons | 3 momentary buttons | 3 momentary buttons |
| Mute, unmute, clear overload | 3 momentary buttons | 3 momentary buttons | 3 momentary buttons |

Program each on channel 16 **only if that channel is free on that device**:
trim CC102, bass frequency CC103, stereo CC104, dual mono CC105,
mono bass CC106, mute CC107, unmute CC108, clear overload CC109.
Continuous values are absolute 0–127, buttons are momentary 127 down / 0 up.
BCF/BCR templates return normal MIDI position/state feedback except on
unmute and clear; test the fader/ring/LED and disable hardware echo/thru.
JAM's generic template uses no output feedback by default: configure
Controller Editor's MIDI template and test in MIDI mode, not the native
MASCHINE integration. Native protocols/relative/14-bit modes are not V4.
Unused mixer controls must remain free; a profile that owns those
addresses should be adjusted deliberately, not force-overridden.

**Launchpad Mini MK3 / X:** both layouts use Programmer channel 1 CC96
as mute (red palette 5) and CC97 as guarded unmute. The default clip
profile uses them for play/pause and stop-all. Follow the V4 instructions
above to free those exact input AND feedback entries in a personal copy.
Verify the actual hardware mode/address. Without that change the preset
will be rejected. Your other launching, navigation, scene and Stop-layer
controls should remain unchanged.

**Keith McMillen K-Board-C:** the MPE-safe layout has zero PA assignments.
Applying it deliberately removes any PA mappings on the selected
keyboard, not MIDI instrument routing or other controller assignments.
The K-Board-C uses musical key, pressure, tilt/bend, sustain and MPE
member-channel messages; do not turn these into venue mute or trim
commands. Use a separate device for PA control. This is a safe clearing
layout, not a new MPE engine feature.

**Synthstrom Deluge:** set up an empty MIDI clip on an unused channel
(the example is 16), assign one Gold knob to CC20 (trim) and the other
to CC21 (mono-bass frequency). Save the MIDI clip as a reusable MIDI
preset in the Deluge. Use it as a manual control surface; do not record
or play CC automation into PA controls. No unmute/mute, mode change or
feedback is assigned by this layout. A sequencer could otherwise
trigger PA changes at unintended times. Use a different channel or CC
via MIDI learn if the example addresses are occupied. Firmware versions
can differ; check your MIDI clip settings.

### Save your own portable layouts

Choose the input containing the desired learned mappings, open Presets,
enter a unique name and click Save / update. Same-name saves update the
named layout. All mappings for that input are saved, including feedback
and LED palette values; a zero-entry preset is valid (clears PA mappings).
After selecting another input, e.g. a port name on Windows rather than
Debian, recall that saved layout only if the physical controller sends
the same MIDI data. A selected user preset can be deleted without removing
any active assignments. User layouts are saved in
`performance-output-midi-presets.txt` alongside the active mapping file.
Copy these files with LYNX closed between portable installations as needed.
An invalid preset file is preserved and user-preset editing disabled;
built-in layouts and current active mappings remain available.

Physical master/cue channel routing stays in Audio Device settings. Check
it independently on every interface and venue. The controller layouts
are not a substitute for checking physical PA cables or hardware mute.

### Reference documentation

- Novation Launchpad X / Mini default MIDI mappings:
  https://userguides.novationmusic.com/hc/en-gb/articles/23731456402962-Launchpad-X-s-default-MIDI-mappings
  and https://userguides.novationmusic.com/hc/en-gb/articles/23731330800146-Launchpad-Mini-s-default-MIDI-mappings
- Native Instruments MASCHINE JAM manual (Controller Editor MIDI templates):
  https://www.native-instruments.com/fileadmin/ni_media/downloads/manuals/maschine/MASCHINE_JAM_Manual_English_2016_09_30.pdf
- Keith McMillen K-Board-C manual (Editor/MPE):
  https://files.keithmcmillen.com/downloads/k-board/K-Board-C-Manual_v1.2.1.pdf
- Deluge Community guidebook, MIDI out and preset setup:
  https://delugecommunity.com/guidebook/18-midi/08-midi-out-settings/
  and https://delugecommunity.com/guidebook/03-clips/04-presets/

### V4.1 regression and acceptance

Run the earlier standalone test command; it now verifies the seven
built-ins, per-input isolation, disabled-only replacement, rebinding a
saved layout to a new device name, empty MPE-safe clearing, strict
serialization, same-name update/deletion and rejection of over-capacity
or malformed layouts. On hardware, also check that selection alone does
nothing, a profile collision makes no changes, and applying a preset
does not enable the mappings or change the current venue/PA state.
Verify controller-specific feedback and exact channel/number at low
monitoring level. Full native/portable JUCE and hardware tests are still
needed.
