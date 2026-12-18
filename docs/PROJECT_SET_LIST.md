# Set lists: scenes and projects

The project-based feature is a dependent branch of the clip-grid set-list
feature. Do not apply set-list-all.patch on a branch that already contains
the scene set list. This feature incorporates the additions from
project-set-list.patch and preserves the existing scene grouping.

## Choose a workflow
* **Scenes only**: songs are scene groups in a single native project.
  Existing scene follow actions and song keys/controllers behave as before.
  Without an open .lynxset, this is always the behavior.
* **Projects only** (default for a new .lynxset): each item in File > Set list
  is a project. Next/previous/restart navigate the ordered project list, not
  the internal scene groups. Direct scene launch and scene follow actions
  remain available within each project.
* **Scenes then projects**: use the supplied two-level navigation, where stepping
  beyond a grid song group opens the neighboring project. At a boundary
  between projects, the new project starts at its first grid song if it has
  groups, otherwise its saved playback mode/arrangement. This is not a
  reverse jump to the last scene of the previous project.

The window's Song navigation selector is stored in the external .lynxset
file as navigation = projects, scenes or nested. Files without the key use
projects. Scene groups are still saved in the native project, not the
external .lynxset. A set references existing project files, rather than
copying them. Save beside the projects for relative paths; a template can
contain scene groups and dashboard pins, but a .lynxset is the gig's separate
playlist. Each file path is unique within a set in this version.

## Opening and changing projects
File > Set list opens the tool window. Add existing projects, arrange the
order, choose each entry's end action (stop by default or next), and save the
set. Open or double-click a selected entry to load it. When a project is
opened while playing, the supplied runner starts its first grid song if
available; otherwise it rewinds and plays. Ensure arrangement projects are
saved with the intended Song playback mode. Missing files and duplicate
resolved paths are rejected rather than silently selecting the wrong entry.

The supplied background reader preloads native .lynx projects and sample
data; hosted plugin preloading is now opt-in (default off) because it can
increase memory/CPU during a show. Other formats use the usual loader.
A changed-on-disk preload falls back to the normal open path. Preload
readiness does not guarantee a clickless or immediate switch. Test plugins,
audio interface settings, MIDI routing and memory under real conditions.

An arrangement without clip-grid song groups can stop or advance after its
end. The explicit loop region still loops. For a live project with scene
song groups, the timeline must not interrupt clip playback: the scene
groups' own end actions govern that project and the performer advances to
the next project explicitly. Scenes-only mode disables project end handling
and background project preloading. The existing unsaved-project policy
defaults to Ask; Save and Discard are explicit choices. Closing/replacing a
modified external set list requires saving it first in this version.

MIDI Program Change uses projects when enabled in a project navigation mode;
an out-of-range program is ignored rather than accidentally launching a
scene. Otherwise the existing scene Program Change setting still applies.
Keyboard song actions use the selected navigation mode; direct
clip-grid actions still target the grid.

## Dashboard and transitions
The dashboard is a separate branch. The current dashboard controls the
current project; reopening another project invalidates its old bindings.
A future integration should use the current navigation mode, current entry,
next entry and preload readiness exposed by SetListRunner, and show scene
song groups or project entries accordingly. The existing dashboard V1 is
not modified by this patch. PA V4 remains device-global.

No concurrent project rendering, deck mixer, crossfade, tail preservation,
tempo sync or transition activation flag is added here. A hard project switch
may have silence or cut tails. A future transition feature should be opt-in
on the native project/template, disabled by default; project and scene
navigation are independent of whether transitions are enabled. Design
automatic, manual and hybrid transitions separately and test on the target
audio interface before a live show.

## Acceptance checks
1. Run the existing core tests including SetListTests.inc and
   SetListFileTests.inc; confirm all three modes, both list file round-trips,
   boundaries and missing entries.
2. Build Windows portable and Debian native. Verify both set-list menus.
3. Close the external set list and step through a scene-only project; verify
   the same controls and follow actions as before.
4. Save/reopen a .lynxset with two distinct test projects, one containing
   scene groups. Switch between navigation modes; verify keys, Program
   Change, selected-entry open, stop/next, missing-file and dirty-project
   paths. Confirm an invalid project PC doesn't launch a scene.
5. In a long scene set, confirm an arrangement end does not load another
   project. Test arrangement stop/next and explicit loop regions separately.
6. Verify preload on/off, plugin opt-in, reordering/removing entries,
   replacing a file on disk, switching while recording/counting in,
   and closing/reopening a set. Confirm project/template dashboard pins and
   PA output routing remain correct after a switch.
