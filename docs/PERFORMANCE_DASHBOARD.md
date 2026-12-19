# Performance dashboard — V5

This is a view of the **current project** for performance preparation
and live electronic music. V5 adds a paged, integrated performance mixer
and return/send controls. V4 added explicit performance snapshots and
device-local MIDI assignments to V3's named banks and continuous macros.
Existing scene/project set-list navigation and the PA layer stay separate. It does not introduce another renderer, DJ deck,
set-list engine, plugin host, controller layer, or audio route.
The PA status/controls remain the separate, device-global output stage.

## Open and navigate

In the clip-launch grid, click **Perform** in the scene/Main column
header. The grid's normal controls and mapping hotspots are hidden while
the dashboard is open. The project keeps playing. The left column lists
the grid's visible tracks and shows playing, pending or recording state.
Choose a track to view its existing device chain. **Go to track** returns
to the grid, selects and reveals that track (the existing Device View
selection callback runs); **Grid** returns without changing selection.
Closing the dashboard does not stop music. If the clip-grid component
survives a project change, the dashboard discards its old track, device,
pin and search state, returns to bank 1, then reads the new project's layout. Dashboard MIDI
is disarmed on every project change; explicitly arm it again after checking
the new project's bank. The ordinary controller profiles remain active. If it is
destroyed or hidden by a workspace layout, open the grid and Perform
again. A project change during a slider drag closes the dashboard
rather than continuing the old gesture on the new project.
A smaller host window can use the dashboard's outer scrollbars.

The transport has Play, Stop, Stop clips and Launch scene. The scene
selector shows the current selected stored scene's index and name; the
arrows select without launching. Launch scene uses the existing grid
launch action, including quantisation, scene tempo/meter and the
grid's select-next-on-launch preference. Blank placeholder rows are
not offered as stored scenes.

### Set-list navigation

The header always displays the active mode, current project/song
and the next destination. The existing set-list window edits the
navigation mode:

- **Scenes:** step between the clip-grid's named songs in one project.
- **Projects:** step between projects in an open .lynxset.
- **Projects + scenes:** step through the current project's grid songs
  before moving to the neighbouring project.

Previous song, Restart and Next song call the existing navigator;
the same navigation rules, preload, and unsaved-project policy are
used by the existing controller actions. Previous/Next are disabled
at the boundaries instead of restarting the current scene song;
Restart is separate. A pending project preload is labelled preparing
or preloaded when it matches the next destination. The **Set list**
button opens the existing editor (creating an empty list if no list
is open). There is no additional automatic progression or crossfade.
Project navigation is disabled while recording, counting in, bouncing,
dragging a control, or when the runner's current entry has not caught
up with the newly opened project.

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

## Integrated performance mixer (V5)

Click **Mixer** in the dashboard navigation row. The same transport,
scene/set-list navigation, PA status, bank tabs, snapshot recall and
current-bank pins/macros remain available. **All controls** returns to the
device editor; **Pins only** leaves the mixer for the larger pin view.

The mixer shows six actual mixer inserts per page, in mixer order, and a
fixed right-hand Master indication. It operates on inserts, not independent
clip-grid lanes: two tracks sharing an insert share its level and sends.

- **Used** shows existing inserts used by the Song, plus configured return
  inserts. **All inserts** includes unused inserts; **Returns** shows the
  existing return tracks. The utility Current insert is excluded. Page
  arrows only change which controls are visible.
- **Refresh** recomputes the used insert list and existing send destinations.
  The list does not reshuffle merely because a fader changes. Opening,
  filtering or refreshing the view does not change any sound setting.
- Every editable strip has volume, pan, mute and exclusive solo. Faders
  and pan use the normal live level and automation paths. Mute/solo reuse
  the Session mixer actions. Solo/lock/deactivation state is shown; locked
  mute/solo switches and deactivated or ambiguously named inserts are not
  writable here.
- The upper send selector steps through existing non-Master audio-send
  destinations (return buses first). Each source strip shows the level of
  its route to that destination and whether it is pre- or post-fader.
  Absent, duplicate, zero-gain/sidechain and ambiguous routes cannot be
  raised from this view. The bottom of a valid send is practically silent
  (-120 dB or quieter), not a route deletion or a sidechain conversion.
  Create/enable/disable actual routes, set pre/post, and edit hardware sends
  in the regular mixer during preparation. Existing sends use the normal
  Session mixer Song-edit path, not a new DSP automation engine.
- **Devices** returns to the existing parameter editor when the insert
  resolves to exactly one visible clip-grid track; the association is
  rechecked before navigation. Shared/group/return inserts without such
  a track do not jump to an arbitrary instrument.
- The stereo peak bars use the existing Session peak taps (the grid's
  ordinary mixer stops ticking while the dashboard is open). Bars decay,
  the peak line holds briefly, and **OVER** latches a sample peak at or above
  0 dBFS. This is a signal-level indication, not a proof of audible clipping,
  intersample true peak or PA limiter action. Reset OVER resets the current
  page and Master warnings; unshown inserts are not monitored. When pages
  or send destinations change the insert indicators start fresh.
- Master is read-only in this view to avoid an accidental global gain or
  routing change; these meters are before the separate PA output stage.
  The PA strip remains independent.

The visible mixer updates at 30 Hz; meters are not read while hidden. A
mouse drag is one existing engine undo gesture, and blocks dashboard MIDI
dispatch, snapshot recall, bank/page changes and competing dashboard
gestures until released. Normal controller profiles and ordinary MIDI
links retain their existing priority. V4's bank-relative MIDI assignments
can still move the pinned faders/macros and use pickup; V5 does not create
new per-strip controller mapping actions. Scroll-wheel fader changes are
disabled. Project change, insert rename/reorder and send topology changes
invalidate stale gestures; an insert without a unique name cannot receive
a write here. Since MixerTrack has no stable instance ID, projects should
use unique, descriptive mixer names and avoid structural edits during a
show. Identical-name replacement at the same index is not distinguishable
from the same insert by this guard.

No new project fields or layout text version are introduced. A project
template uses its normal mixer routing and the saved V4 dashboard banks
and snapshots. A snapshot only includes its existing pins, not all V5
mixer settings or the send selector. The used/return filter, page and
selected bus are temporary view state. Song-transition mixing and
crossfades are separate development work.

### Suggested V5 local smoke test

Make a safe test project with drums and bass on different named inserts,
one shared insert, and two return buses. Connect real audio sends and a
zero-gain sidechain in the ordinary mixer. While stopped, open Mixer and
switch filters/pages/buses; the project must not become modified merely
from viewing. Play at a low monitor level and verify stereo peaks, the
OVER reset, fader/pan, mute/solo, pre/post send labels and existing send
level control. Verify that a missing or zero-gain send is disabled.
Check that a fader drag makes one undo gesture and that switching scenes,
banks, filters, pages and projects never applies a new mixer setting.
Exercise a controller-pinned volume with pickup and compare the PA and
Master indications. Verify the return-to-Devices button, the behaviour
with shared inserts, and that hiding/reopening the dashboard leaves
playback and PA unchanged. Repeat the check on Windows portable and the
Debian build before using the mixer at a show.

## Direct effects and instrument controls

All existing mixer effect slots of the selected insert are visible as
device rows. Each has a separate On/Off button and dry/wet slider.
Click the device's name to show its actual parameter names/values in
the parameter pane. On/Off and Mix each have their own Pin button. There is no effect-picker dropdown. Filter cutoff,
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
In V2 you can also pin a named mixer insert's Volume and Pan, effect
Enabled (on/off) and the associated channel's built-in Arp switch.
Use the Arp row in the device pane to pin it. The switches operate the
same underlying effect and arp settings as the original controls.
The new switches are ordinary Song edits; they are not fabricated
automation or MIDI mapping targets.

### Four named control banks

V3 provides four banks, each with up to 12 ordinary pins and four
configured macros. Click a bank's tab to select it, even while playing.
A source control's Pin button refers to the current bank; the same
control may appear in multiple banks. Use the bank name field and
Rename while stopped. An old V1/V2 layout is loaded into bank 1;
banks 2–4 start empty. The active bank is a view choice, not a sound
setting, and changes no parameter. The dashboard starts in bank 1.

Use **Pins only** to expand the current bank into a dedicated
performance view with larger rows (two columns when wide enough);
**All controls** returns to the editor. Configured macros appear above
ordinary pins. While stopped, the arrows on a pin move it earlier or
later. Pin and macro editing is disabled during playback, recording,
count-in and bouncing. Bank switching is also disabled during a
slider gesture. The controls themselves remain playable.

### Configure a macro

1. While stopped, pin all desired parameters into the same bank.
2. Choose **Edit macros** in All controls, or Edit beside an existing
   macro. Select one of the four macro slots and enter its name.
3. Choose up to four continuous pinned targets. For each, enter the
   normalized output percent at macro 0% and macro 100%.
4. Save macro. Saving changes only the dashboard layout, never the sound.
5. Move the macro's slider in the bank. Every assigned target follows
   its individual range. Clear slot followed by Save macro removes the
   assignments. Cancel leaves the saved layout unchanged.

Example, a macro called "Build":

| Target | At macro 0% | At macro 100% |
| --- | ---: | ---: |
| Bass filter cutoff | 20% | 70% |
| Lead delay mix | 10% | 45% |
| Percussion reverb mix | 5% | 30% |
| Pad filter resonance | 60% | 25% |

The percent is the host/model's normalized parameter position, **not**
a percentage of Hz, dB or milliseconds. Reversed endpoints deliberately
invert a target. Choose sensible ranges at soundcheck, especially for
volume and resonance. For a mixer fader, the editor defaults the top
endpoint to 80% (unity), not positive gain. The editor does not infer a
safe cutoff/resonance range for a third-party plugin.

Only continuous pin kinds are assignable; effect Enabled and Arp
switches remain ordinary pins. Hosted parameters reporting themselves
as discrete are not suitable for macros; the editor marks them and
rejects new assignments. Each target may be used by only one macro
in the current bank. A target used in a macro cannot be removed
until the corresponding assignment is removed. Reordering pins
never changes the assigned target. Unavailable targets from pasted
layouts are preserved without silently retargeting them.

A macro position is inferred from the current target values (including
the normal automation display), not stored as a separate sound value.
Mixed indicates targets are not at a common position, for example
after changing a parameter separately. Moving that macro explicitly
applies its ranges and may change multiple values at once. Merely
viewing a macro, opening a project or changing banks does not write
any target. If any target cannot be resolved, the whole macro is
unavailable. Targets are preflighted before each movement and hosted
targets are revalidated after native model edits. Native controls are
batched into one model edit per movement; mixer-only sets use the
live-level path, hosted controls retain the ordinary host UI path.
This is a message-thread gesture, not a sample-accurate or atomic
multi-plugin DSP operation. V4's dedicated dashboard MIDI layer can address macro slots with
absolute CC pickup. It does not create a new automation lane or a DSP
modulation target.

### Performance snapshots

Each bank has four named snapshot slots. A snapshot stores the **current
values of all ordinary pins in that bank**, including effect and channel
arp On/Off, as normalized thousandths or explicit switch values. It does
not store a second macro value, plugin preset/state, arp rate/direction,
transport position, PA settings or audio routing.

1. With playback stopped and dashboard MIDI disarmed, select a bank
   and snapshot slot in All controls.
2. Enter a snapshot name and click Capture. Capturing a populated slot
   requires a second click to overwrite it. Capture fails if the bank
   is empty or any target is missing/ambiguous.
3. During playback or preparation, select a snapshot slot and click
   Recall, then Confirm recall. Cancel leaves all values unchanged.
4. Clear snapshot while stopped removes the saved values without
   changing the sound. Clear any snapshots or macros referencing a pin
   before removing that pin.

No snapshot is recalled automatically on project open, bank selection,
scene launch, or set-list navigation. A recall is immediate, not a
fade: soundcheck volume/resonance/delay feedback before recalling
during a performance. Recording, session recording, counting in,
bouncing and active slider gestures block recall. All targets are
preflighted; an unavailable/ambiguous target disables the whole
operation. Native changes use one model edit, hosted changes use the
existing UI-to-host path and are revalidated after publication; this is
not an atomic multi-plugin audio-thread transaction. An enabled arp
recalls its last known non-off direction (or Up), not its old rate or
direction. MIDI pickup is reset on recall.

### Hardware MIDI setup

The dashboard uses a separate, local map file
`performance-dashboard-midi.txt` in the same LYNX settings folder as
PA MIDI. It is not part of a Song, and the map is never automatically
armed. Up to 64 bindings across unique input devices are saved.
No upstream, network, or vendor-specific profile operation is used.

1. Stop playback. Open **All controls / MIDI setup**. Choose an enabled,
   uniquely named MIDI input and action.
2. Choose **Learn** and move an unused **absolute CC** for macro/pin
   values, or press and release an unused note/CC button for a switch,
   bank or track selection. For note learn the release must arrive.
   Learn expires after 15 seconds and does not execute the action.
3. Confirm **Assign**. The map is saved to local settings atomically.
   Choose Feedback only if the device's active mode supports standard
   note/CC LED, ring or motor feedback.
4. Close setup and click **Arm MIDI**. Move absolute controls toward
   the current value until pickup. Buttons require a fresh zero/release
   before they fire a positive edge (the first press can therefore only
   arm a button). Disarm when done. The dashboard status reports pickup.

Actions:
- Bank 1–4: switch the visible bank, with no parameter write.
- Macro 1–4: absolute CC to that macro **slot** in the selected bank.
- Pin value 1–12: absolute CC to ordinary pin position in that bank;
  it ignores on/off pins.
- Pin switch 1–12: momentary note/CC button to an on/off pin at that
  position; it ignores continuous pins.
- Previous/Next track: select the neighbouring dashboard track.

Macro/pin hardware addressing is bank-relative. Changing banks or
recalling snapshots resets pickup and discards queued movements.
Mixed macros are deliberately not driven by hardware until aligned by
an explicit UI move. An unavailable target cannot move anything or
send a motor to zero. A competing mouse/automation/other-controller
change re-arms absolute pickup. During an active mouse gesture the
dashboard discards incoming movements, and disables setup edits while
MIDI is armed. The input thread only queues bounded events; the GUI
message thread dispatches the existing UI/model/host operations (up to
30 Hz while armed, not sample accurate). Queue overflow, device-list
changes, new conflicts, project switches, and normal MIDI/PA learn
pre-emption disarm the dashboard. Closing or hiding it also disarms.

PA and regular profile/linked input addresses are reserved first.
An MPE-configured input is left entirely to musical expression. Sustain,
sostenuto, soft-pedal and channel-mode CCs are not assignable.
Existing Launchpad/BCF/BCR/Maschine Jam/other profiles are not overwritten;
use free addresses on the device, a dedicated bank/input, or configure
a generic controller input with learn. No particular manufacturer's
CC/note layout is assumed. The BCF can receive ordinary CC motor feedback
when enabled in its working hardware mode; LED/ring/other feedback uses
standard note/CC messages sent through the existing paired output.
Recent exact feedback echoes are ignored, but check for hardware
loopbacks before enabling feedback. Feedback is off by default; no
device-specific SysEx, MCU or MPE feedback is fabricated.

Copy device preset copies the selected input's assignment table as
LYNX-DASHBOARD-MIDI text. Paste device preset retargets that table to the
selected input after validation and a second Replace device click.
This lets you create reusable controller configurations without
hard-coding hardware assumptions or storing local device names in
project templates. Existing profile/PA conflicts reject replacement.
No MIDI assignment to snapshot recall is provided: snapshot recall is
an explicit, confirmed UI action.

### Reuse a layout

Save the project or template normally. Names, pins, order and macro
definitions are persisted in the native `performanceDashboard`
property. A saved pin stores a semantic identity, not its sound value
or its MIDI assignment. Actual sound settings remain with the
instrument/FX. V3 also offers:

- **Copy layout**: copies all four banks and macro definitions, excluding
  saved snapshot values, as LYNX-DASHBOARD text. You can paste it into a plain-text file for a
  reusable standalone layout, or copy it to a different project.
- **Copy with snapshots**: copies the complete bank/macro/snapshot setup,
  including explicitly captured normalized values.
- **Paste layout**: while stopped and disarmed, read and validate the
  clipboard. Click Replace layout to confirm replacing the entire
  current layout (including any saved snapshots), or Cancel paste.
  No sound parameters or snapshots are applied. A
  stale or malformed clipboard layout cannot silently overwrite it.
  Matching named devices/pins resolve in the destination project;
  nonmatching ones are shown as unavailable.

V4 reads V1, V2 and V3 layouts. Bank 1 only, with default bank names and no
macros, keeps the appropriate V1/V2 encoding. Named banks, extra banks
or macros use the V3 encoding. A layout with a saved snapshot uses the
V4 encoding. A project without dashboard configuration
needs no extra property, but a layout only in bank 2–4 is saved.
Older builds may ignore/drop newer layouts when resaving. Keep backups.
DAWproject/FLP exports do not include dashboard layouts.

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

Layouts are project/template data or manually exchanged text, not a
second global sound preset or Online Sessions synchronization protocol. UI track selection
and search are temporary. Use the existing PA controller presets for
hardware output control, which remain separate from this project view.

## Scope of later versions

No simultaneous project-to-project transition runs in V4. A future transition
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

g++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -Isrc \
    tests/PerformanceDashboardV3Tests.cpp -o /tmp/lynx-dashboard-v3-tests
/tmp/lynx-dashboard-v3-tests

g++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -Isrc \
    tests/PerformanceDashboardV4Tests.cpp -o /tmp/lynx-dashboard-v4-tests
/tmp/lynx-dashboard-v4-tests

g++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -Isrc \
    tests/PerformanceDashboardNavigationTests.cpp src/core/SetList.cpp \
    src/core/SetListFile.cpp -o /tmp/lynx-dashboard-navigation-tests
/tmp/lynx-dashboard-navigation-tests
```

These tests cover V1/V2/V3/V4 layout encoding, snapshot validation,
MIDI map/preset serialization, pickup, button edges and echo suppression, transactional validation,
bank and pin capacity, duplicate and reordered selectors, macro ranges
and inverse/mixed display, layout interchange and dashboard navigation
across scenes, projects and combined sets. They do not
compile the JUCE dashboard or serialize a full Song.
`tests/PerformanceDashboardMidiInboxTests.cpp` additionally checks the
bounded inbox (ownership, learn, note releases, queue overflow), using
the JUCE core include/link flags from your normal build. The host-side
logic test can use a SpinLock-only stand-in; that does not verify actual
JUCE MIDI threading or hardware I/O. If the direct
navigation-test compilation needs additional project include paths or
link dependencies on your build, use the normal app/test build flags.

Full app and hardware acceptance checklist:

- Open a new empty project, a house template, and a project with an
  instrument/audio track, filter and delay; open/close the dashboard.
- Play clips and scenes, select tracks, return using Go to track.
- Drag faders, mix, cutoff, resonance and hosted CLAP/VST parameters;
  compare with the original mixer/editor and automation; test with an
  actual audio device at moderate levels.
- Toggle arp and change rate/direction on an instrument track while
  playing; check sustained notes, timing, note-off behavior and CPU.
- Pin volume, pan, effect On/Off, cutoff and Arp from different tracks.
  Reorder while stopped, switch to Pins only, save and reopen. Check
  that FX and arp switching also works in active playback.
- Try each navigation mode, including the first/last item, empty lists,
  a scene outside any song, the end of one nested project, and the
  next project with unsaved edits or incomplete preload. Check previous,
  restart, next and scene selector actions. Confirm that no old
  project controls survive a change.
- Pin and remove controls while stopped; confirm another track does
  not hide the pins. Save/reopen project and use saved template.
- Rename, remove, reorder and duplicate a pinned device, and reopen
  another song; ensure no stale or ambiguous pin writes to another
  target. Test MIDI Map Mode and normal controller use.
- Rename banks, add pins in multiple banks, edit a macro with two native
  parameters and two hosted parameters, then test forward and inverse
  ranges. Select a different bank while playing and verify no sound move.
- Adjust one target directly and confirm the macro shows Mixed. Rename
  or delete one target and verify the whole macro is unavailable; other
  pins remain usable. Clear a macro and remove its pin. Save/reopen
  a project whose first bank is empty and fourth bank has controls.
- Copy a layout and paste into a matching template, cancel once then
  confirm; confirm invalid clipboard text does not replace the layout.
  Test a destination with missing devices and verify no sound changes.
- Capture snapshots in a populated bank and a bank containing switches;
  test overwrite/cancel, change values, recall with confirmation, record
  while playing and confirm recall is blocked. Rename a target and
  verify recall refuses entirely. Save/reopen project and check no
  snapshot fires on open/scene/project/bank selection.
- Learn unused absolute CC and note buttons on a generic controller.
  Confirm the first button release is required, bank switching does not
  move sound values, wrong pin kind is ignored, and pickup follows UI
  changes and explicit snapshot recall. Try a mixed macro.
- Enable feedback on one motor/LED with the output paired, observe
  echo handling, disconnect/reconnect, and check re-arm is explicit.
  Try an address held by PA, MPE, ordinary MIDI Map Mode and an active
  controller profile. Verify those paths remain unchanged.
- Copy/paste a device preset to a second input, reject a conflict and
  check local assignments persist while no project stores device names.
  Hide/close the dashboard and switch projects; dashboard input must
  be disarmed. Test on a moderate-level rehearsal before a club show.
- Verify separate PA/cue routing and PA V4 status when installed.
- Build both Windows portable and Debian native targets; test at the
  actual performance screen size. No new audio thread or transitions
  are introduced, but native parameter updates still use normal Song
  edits: check real-time load during a dense set.
