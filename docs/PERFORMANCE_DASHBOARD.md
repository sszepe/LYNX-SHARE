# Performance dashboard — V1

This is an optional view of the **current project**, not another renderer,
DJ deck, set-list engine, plugin host, controller layer, or audio route.
It is intended for performance preparation and live electronic music.
Install the dashboard feature independently of Performance Output V4.
When the PA feature is also installed, the dashboard shows the existing PA
status/controls; that remains a device-global output stage.

## Open and navigate

In the clip-launch grid, click **Perform** in the scene/Main column
header. The grid's normal controls and mapping hotspots are hidden while
the dashboard is open. The project keeps playing. The left column lists
the grid's visible tracks and shows playing, pending or recording state.
Choose a track to view its existing device chain. **Go to track** returns
to the grid, selects and reveals that track (the existing Device View
selection callback runs); **Grid** returns without changing selection.
Closing the dashboard does not stop music. Changing projects invalidates
the old dashboard and closes it on its next timer tick. A smaller host
window can use the dashboard's outer scrollbars.

The transport has Play, Stop, Stop clips, and a launch button for the
clip grid's currently selected **scene**, not another song. Existing
clip-launch quantisation and scene settings are used. Select another
scene in the grid or through the existing controller workflow. No song
transition or cross-song launch is introduced.

## Track controls

For a visible track that resolves to one non-master mixer insert via
the existing Device View chain, show volume, pan, mute and solo (using
the existing Session Mixer solo semantics). Shared inserts are still
shared: edits affect all signals on that insert. If no single insert
can be resolved, those controls are unavailable rather than changing
Main Out or an arbitrary insert. Stop clip uses the grid's normal
stop-track command.

An associated instrument channel gets its built-in channel arpeggiator
on/off, direction (Up, Down, Up/down, Random, Up/down repeat), and
quarter/eighth/sixteenth/thirty-second rate controls. Existing custom
rates are displayed as such and are not changed until an explicit edit.
The last non-off direction is remembered while the dashboard is open;
a stopped arp defaults to Up on a new dashboard session. This edits the
existing channel arp, not the arpeggiator inside a third-party plugin.
The audio clip instrument is not offered arp controls.

## Direct effects and instrument controls

All existing mixer effect slots of the selected insert are visible as
device rows. Each has a separate On/Off button and dry/wet slider.
Click the device's name to show its actual parameter names/values in
the parameter pane. There is no effect-picker dropdown. Filter cutoff,
resonance, delay, reverb, etc. are available if the specific installed
effect exposes them; V1 does not insert a new filter on every track.

A hosted instrument on the selected channel can be selected in the same
pane. Native effects use LYNX's EffectInfo metadata and value formatter.
Hosted devices use automatable JUCE host parameters (including CLAP
plugins that the current build exposes via this interface); there are
no plugin-specific guessed indexes. Search for names, e.g. cutoff,
resonance, feedback, arp, gate or mix. The pane displays 16 at a time
and searches at most the first 4096 host parameters. Native instruments'
internal parameters are not enumerated in V1; their channel arp is
available separately. Patcher's nested internal parameters and
non-automatable hosted parameters are not enumerated.

Volume and pan reuse the engine's live-level edit path; effect mix and
native parameter changes use ordinary Song edits. Hosted parameter
changes use the host's UI parameter path without publishing a new rack
for every movement. Existing automation display and hand-tweak rules
are reused; existing MIDI/Key Map Mode parameter tags refer to the
ordinary targets, not a second set of controls. Hardware mapping and
actual real-time performance must be tested on the target app.

## Prepare a project or a reusable template

While stopped, click **Pin** beside a parameter or an effect's Mix.
Up to 12 pinned controls appear in the right-hand panel and remain
available when another track or device is selected. Pinning/removing
controls is disabled while playing or counting in. The controls
themselves remain playable. Save your project or template normally;
the ordered list is persisted in its native project data under the
optional `performanceDashboard` property. A saved pin stores a control
identity, not another copy of its value or its MIDI assignment; actual
sound settings remain on their instrument/FX. A project with no pins
needs no extra property. DAWproject/FLP exports do not include the
dashboard layout. Old builds may ignore/drop this new optional field
when resaving; keep backups of your native template.

For durable pins, give mixer inserts and instrument channels distinct
names, and give repeated same-type effect slots distinct titles. A
persistent identity is a unique owner name plus effect/instrument
signature and exact parameter index/name. Reordering slots with a
unique identity is supported. If an owner/device is renamed, removed,
ambiguous or if a hosted parameter disappears/changes name, the pin is
unavailable until the original identity is restored or the pin is
removed and recreated. Never silently choose the first of duplicates.
A replacement with exactly the same named identity is treated as the
same semantic control. Every live slider validates current runtime
channel/slot identity before writing; no retained raw plugin object
is saved with the project.

V1 stores pins in a native project/template, not an external global
preset or Online Sessions synchronization protocol. UI track selection
and search are temporary. Use the existing PA controller presets for
hardware output control, which remain separate from this project view.

## Scope of later versions

No project-to-project transition runs in V1. A future transition
feature belongs in its own set-list/transition branch, with a **saved
project/template opt-in (default off)** and separate choices for
automatic transitions, manual performance-mixer blending, or hybrids.
A normal project should retain today's single-song playback when that
feature is disabled. A future dashboard can surface its controls only
when enabled. This patch does not add a non-functional toggle for an
engine that does not yet exist.

## Tests

From the repository root:

```bash
g++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -Isrc \
    tests/PerformanceDashboardTests.cpp -o /tmp/lynx-dashboard-tests
/tmp/lynx-dashboard-tests
```

This standalone test covers the independent layout encoding,
transactional validation, pin capacity, duplicates and unique-selector
reordering/ambiguity. It does not compile the JUCE dashboard or
serialize a full Song.

Full app and hardware acceptance checklist:

- Open a new empty project, a house template, and a project with an
  instrument/audio track, filter and delay; open/close the dashboard.
- Play clips and scenes, select tracks, return using Go to track.
- Drag faders, mix, cutoff, resonance and hosted CLAP/VST parameters;
  compare with the original mixer/editor and automation; test with an
  actual audio device at moderate levels.
- Toggle arp and change rate/direction on an instrument track while
  playing; check sustained notes, timing, note-off behavior and CPU.
- Pin and remove controls while stopped; confirm another track does
  not hide the pins. Save/reopen project and use saved template.
- Rename, remove, reorder and duplicate a pinned device, and reopen
  another song; ensure no stale or ambiguous pin writes to another
  target. Test MIDI Map Mode and normal controller use.
- Verify separate PA/cue routing and V4 status when PA is installed.
- Build both Windows portable and Debian native targets; test at the
  actual performance screen size. No new audio thread or transitions
  are introduced, but native parameter updates still use normal Song
  edits: check real-time load during a dense set.
