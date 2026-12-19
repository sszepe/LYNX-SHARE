# Note FX chain editor and live scene pads

In a MIDI Effect Rack or a non-drum Instrument Rack, select a chain and open
**Open Note FX chain editor...** from the add-device menu or the context menu
of a MIDI effect. The panel lists the native MIDI effects in signal order.
Select a device and choose Edit (or double-click). Use Add MIDI effect,
Save chain, Append chain, or Recall settings for portable native chain presets.
Recall only changes settings when the preset's kinds and order match the current
chain. Stop playback before managing chain presets; choose Refresh after a
chain or project edit. Other device types are not included in the portable preset.

Open the Modulation Matrix to see eight scene pads above its route editor.
Select an empty pad, configure the routes, and use Capture. In editing mode,
pads select the scene slot; Recall edits the saved settings. In Performance mode
a captured pad posts a transient scene launch to the running processor. The
audio thread applies the existing quantization and fade rules; the pad reports
saved, queued and active states, and the status shows transition progress.
The trigger CC and timeline/clip bindings continue to work. A same-sample
MIDI or clip launch takes precedence over a mouse launch. The scene request
does not edit the project or inject MIDI. The latest pending request wins.
Select a musical note length or enter exact ticks (960 per quarter note).
The Matrix editor scrolls if its full content does not fit the screen.

## Verification
Run `python3 tests/note_fx_native/run.py` for the native tests, including the
manual launch quantization/fade and state-validation regression cases.
For a desktop smoke test: open a rack, create two captured scenes, turn on
Performance, set quarter-note quantization and fade, start transport, click a
captured pad and verify queued status, the next boundary, and fade progress.
Repeat while stopped; bypass, stop/panic, and an uncaptured pad must not launch
a stale scene. Save and reload a portable chain and verify order and settings.
