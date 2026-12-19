#pragma once

// Set list of projects (LYNX extra): a .lynxset file lists projects in the order a gig plays them. The app keeps one
// set list open beside the project; the next project is read, its samples decoded and its plugins created in the
// background while the current one plays (engine/SetListRunner.h), so going to it takes a moment, not a full load.
//
// A song (entry) either waits for you at its end (the transport stops there instead of looping back) or goes on to the
// next project by itself and plays it. Navigation can address the project list, the clip grid songs alone,
// or the grid songs followed by the next project. This is navigation, not a simultaneous-project transition engine.
//
// The file is plain text, so it can be written by hand and kept beside the projects:
//
//   # LYNX SHARE set list
//   [set]
//   name = Friday at the club
//   # read the next project in the background (default on); third-party plugin preloading is opt-in because it
//   # can use substantial extra memory
//   preload = on
//   plugins = off
//   # MIDI Program Change n opens project n (0 = the first)
//   program = off
//   # projects, scenes or nested
//   navigation = projects
//   # unsaved changes when leaving a project: ask, save or discard
//   changes = ask
//   [song]
//   # relative to the set list file's folder, or absolute
//   file = Opener/Opener.lynx
//   name = Opener
//   # at the song's end: stop (wait there) or next (open the next project and play it)
//   end = next
//   notes = capo 2, start with the pad
//
// Lines starting with # or ; are comments. Values run to the end of the line.
//
// No JUCE: the app reads and writes the file and resolves the paths.

#include <string>
#include <vector>

#include "core/Song.h"

namespace lynx::projectset
{
enum class EntryEnd : std::uint8_t { stop, next };
enum class Changes : std::uint8_t { ask, save, discard };
enum class Navigation : std::uint8_t { projects, scenes, nested };
constexpr bool usesProjects (Navigation mode) noexcept { return mode != Navigation::scenes; }

struct Entry
{
    std::string file; // as written: relative to the set list's folder, or absolute
    std::string name; // empty: the file's name
    EntryEnd end = EntryEnd::stop;
    std::string notes;
    bool operator== (const Entry&) const = default;
};

struct SetList
{
    std::string name;
    bool preload = true, preloadPlugins = false, programChange = false;
    Changes changes = Changes::ask;
    Navigation navigation = Navigation::projects;
    std::vector<Entry> entries;
    bool operator== (const SetList&) const = default;
};

struct ParseResult
{
    SetList list;
    std::vector<std::string> errors; // "line 7: unknown key 'nmae'"; an unknown line is skipped, the rest is kept
};
ParseResult parse (const std::string& text);
std::string write (const SetList& list);

// The name an entry shows: its own, else the file's name without folder and extension.
std::string displayName (const Entry& e);

// Next / previous song with both levels (keys, controllers): `delta` +1 or −1, or 0 for "the current song again".
// Project mode ignores grid songs for navigation; scene mode (also no open .lynxset) preserves ordinary grid steps.
// Nested mode stays within the grid when possible, then steps to the neighbouring project. A project may itself
// contain scenes: choosing a project does not delete or disable any of its internal clip-grid data.
struct Step
{
    enum class Kind : std::uint8_t { none, gridSong, project };
    Kind kind = Kind::none;
    int index = -1;
};
// `grid`: the open project's grid (nullptr: none); `lastScene`: the scene its launcher launched last (−1 = none);
// `set`: the open set list (nullptr: none); `entry`: the set list entry that is open (−1 = the project is not in it).
Step step (const ClipGrid* grid, int lastScene, const SetList* set, int entry, int delta) noexcept;

// Moves entry `from` to `to` (both in range); false otherwise.
bool moveEntry (SetList& list, int from, int to);
} // namespace lynx::projectset
