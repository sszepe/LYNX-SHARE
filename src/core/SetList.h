#pragma once

// Set list (LYNX extra): songs of the clip grid. A song is a run of scenes (ClipGridSong, in Song.h); the grid's songs
// are its set list, in scene order. Launching a song launches its first scene (with that scene's tempo and meter, as
// any scene launch). Scene follow actions stay inside the song they start from, and the song's end action says what
// comes after its last scene: loop the song, stop, the next song, or a chosen song. So a whole set plays hands-free
// (every song's end action Next song), or song by song from a foot switch (end action Loop or Stop, then Next song).
//
// Message thread, except sceneRange / songOf / followEnd, which the launcher's audio thread calls on the published grid
// (no allocation).

#include <string>

#include "core/Song.h"

namespace lynx::setlist
{
// --- reading (audio thread safe) --------------------------------------------------------------------------------------

// The song holding `scene` (index in grid.songs), −1 when the scene is in none.
int songOf (const ClipGrid& grid, int scene) noexcept;
// The first scene of song `song` (−1 = no such song, or its scenes are past the grid's).
int firstSceneOf (const ClipGrid& grid, int song) noexcept;
// The scenes a scene follow action from `scene` chooses among: its song's, or the whole grid's when it is in none.
struct Range
{
    int first = 0, last = -1; // inclusive; last < first: none
    int song = -1;
};
Range sceneRange (const ClipGrid& grid, int scene) noexcept;
// What Next after the last scene of song `song` leads to: the scene to launch (−1 = none) or a stop.
struct EndOutcome
{
    bool stops = false;
    int scene = -1;
};
EndOutcome followEnd (const ClipGrid& grid, int song) noexcept;

// The song `delta` songs away from the song holding scene `currentScene` (next: +1, previous: −1), clamped to the set
// (no wrap: the end of the set stays there). With no current song (−1, or a scene in none), +1 is the first song after
// that scene (the first song when currentScene < 0) and −1 the last song before it. −1 when the grid has no songs.
int stepSong (const ClipGrid& grid, int currentScene, int delta) noexcept;

// --- editing ------------------------------------------------------------------------------------------------------------

// A new song over scenes [firstScene, firstScene + sceneCount): the scenes it would share with other songs are taken
// from them (a song left with none goes). Returns its index, −1 when the range is not in the grid.
int addSong (Song& song, int firstScene, int sceneCount, const std::string& name);
// "New song from here": a song from `scene` to the scene before the next song (or the grid's last scene). The song that
// held `scene` keeps the scenes before it. Returns the new song's index, −1 when `scene` is not in the grid.
int splitSongAt (Song& song, int scene, const std::string& name);
// The song goes from the set list; its scenes and clips stay.
bool removeSong (Song& song, int index);
// Moves song `from` to set position `to` (its scenes and their clips move with it, as do the jumps and mappings that
// point at them). Returns false when either index is not a song.
bool moveSong (Song& song, int from, int to);

// Keep the songs on their scenes when scenes come and go (ClipLauncher's insertScene / removeScene call these): a scene
// inserted inside a song (after its first scene, up to just after its last) joins it; a removed scene leaves its song,
// and a song with no scene left goes.
void scenesInserted (ClipGrid& grid, int at) noexcept;
void sceneRemoved (ClipGrid& grid, int scene) noexcept;

// Sorts the songs by first scene, cuts overlaps and ranges past the grid, drops empty songs and keeps jumpSong in
// range (a loaded file is checked with it).
void normalise (ClipGrid& grid);
} // namespace lynx::setlist
