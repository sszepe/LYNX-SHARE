// Set list (core/SetList.h): songs of the clip grid as runs of scenes. Scene follow actions stay inside their song and
// the song's end action decides what follows its last scene; scenes inserted / removed / moved keep the songs on them.
// Uses grid181a's helpers (ClipLauncher181aTests.inc).

#include "core/SetList.h"

namespace setlisttests
{
using namespace lynx;

// Six scenes, one clip each on track 0 (pattern p % 4), every scene's follow action Next after one bar; songs A = scenes
// 0…2 and B = scenes 3…4, scene 5 in no song.
inline Song setSong()
{
    auto s = grid181a::patternSong();
    for (int scene = 0; scene < 6; ++scene)
        launcher::setClip (s, 0, scene, grid181a::patternClip (scene % 4));
    auto& grid = *s.clipGrid;
    grid.scenes.resize (6);
    for (auto& scene : grid.scenes)
    {
        scene.follow.enabled = true;
        scene.follow.a = FollowKind::next;
        scene.follow.ticks = grid181a::bar;
    }
    CHECK (setlist::addSong (s, 0, 3, "A") == 0);
    CHECK (setlist::addSong (s, 3, 2, "B") == 1);
    return s;
}
} // namespace setlisttests

TEST (setlist_songs_and_ranges)
{
    using namespace lynx;
    auto s = setlisttests::setSong();
    const auto& grid = *s.clipGrid;
    CHECK (grid.songs.size() == 2);
    CHECK (setlist::songOf (grid, 0) == 0 && setlist::songOf (grid, 2) == 0 && setlist::songOf (grid, 3) == 1);
    CHECK (setlist::songOf (grid, 4) == 1 && setlist::songOf (grid, 5) == -1);
    CHECK (setlist::firstSceneOf (grid, 1) == 3 && setlist::firstSceneOf (grid, 2) == -1);
    const auto r = setlist::sceneRange (grid, 4);
    CHECK (r.first == 3 && r.last == 4 && r.song == 1);
    const auto whole = setlist::sceneRange (grid, 5);
    CHECK (whole.first == 0 && whole.last == 5 && whole.song == -1);

    // next / previous song: clamped to the set; from a scene in no song, the nearest song that way
    CHECK (setlist::stepSong (grid, 1, 1) == 1 && setlist::stepSong (grid, 4, 1) == 1);
    CHECK (setlist::stepSong (grid, 4, -1) == 0 && setlist::stepSong (grid, 0, -1) == 0);
    CHECK (setlist::stepSong (grid, -1, 1) == 0);
    CHECK (setlist::stepSong (grid, 5, -1) == 1 && setlist::stepSong (grid, 5, 1) == 1);
    Song empty;
    launcher::ensureGrid (empty);
    CHECK (setlist::stepSong (*empty.clipGrid, 0, 1) == -1);

    // a new song over part of another: the other keeps the scenes before it
    auto t = setlisttests::setSong();
    CHECK (setlist::splitSongAt (t, 1, "A2") == 1);
    const auto& g2 = *t.clipGrid;
    CHECK (g2.songs.size() == 3);
    CHECK (g2.songs[0].name == "A" && g2.songs[0].firstScene == 0 && g2.songs[0].sceneCount == 1);
    CHECK (g2.songs[1].name == "A2" && g2.songs[1].firstScene == 1 && g2.songs[1].sceneCount == 2);
    CHECK (g2.songs[2].name == "B");
    // from a scene in no song: up to the grid's end
    CHECK (setlist::splitSongAt (t, 5, "C") == 3 && t.clipGrid->songs[3].sceneCount == 1);
    // a song over a whole other one replaces it
    CHECK (setlist::addSong (t, 3, 3, "BC") == 2 && t.clipGrid->songs.size() == 3);
    CHECK (setlist::addSong (t, 9, 1, "out") == -1);
}

TEST (setlist_follow_actions_stay_in_their_song)
{
    using namespace lynx;
    auto s = setlisttests::setSong();
    auto& grid = *s.clipGrid;
    // inside a song: its scenes only
    CHECK (launcher::sceneFollowTarget (grid, 1, FollowKind::next, 0, 0).scene == 2);
    CHECK (launcher::sceneFollowTarget (grid, 3, FollowKind::previous, 0, 0).scene == 4);
    CHECK (launcher::sceneFollowTarget (grid, 4, FollowKind::first, 0, 0).scene == 3);
    CHECK (launcher::sceneFollowTarget (grid, 0, FollowKind::last, 0, 0).scene == 2);
    for (std::uint32_t r = 0; r < 20; ++r)
    {
        const auto any = launcher::sceneFollowTarget (grid, 1, FollowKind::any, 0, r).scene;
        CHECK (any >= 0 && any <= 2);
        const auto other = launcher::sceneFollowTarget (grid, 3, FollowKind::other, 0, r).scene;
        CHECK (other == 4);
    }
    // jump still goes anywhere
    CHECK (launcher::sceneFollowTarget (grid, 1, FollowKind::jump, 5, 0).scene == 5);
    // a scene in no song: the whole grid, as before
    CHECK (launcher::sceneFollowTarget (grid, 5, FollowKind::next, 0, 0).scene == 0);

    // the end actions of song A (Next after scene 2)
    grid.songs[0].end = SongEnd::loop;
    CHECK (launcher::sceneFollowTarget (grid, 2, FollowKind::next, 0, 0).scene == 0);
    grid.songs[0].end = SongEnd::stop;
    CHECK (launcher::sceneFollowTarget (grid, 2, FollowKind::next, 0, 0).stops);
    grid.songs[0].end = SongEnd::nextSong;
    CHECK (launcher::sceneFollowTarget (grid, 2, FollowKind::next, 0, 0).scene == 3);
    grid.songs[1].end = SongEnd::nextSong; // (the last song: the end of the set stops)
    CHECK (launcher::sceneFollowTarget (grid, 4, FollowKind::next, 0, 0).stops);
    grid.songs[1].end = SongEnd::jumpSong;
    grid.songs[1].jumpSong = 0;
    CHECK (launcher::sceneFollowTarget (grid, 4, FollowKind::next, 0, 0).scene == 0);
}

TEST (setlist_a_set_plays_through_and_the_player_knows_the_song)
{
    using namespace lynx;
    constexpr auto bar = grid181a::bar;
    auto s = setlisttests::setSong();
    s.clipGrid->songs[0].end = SongEnd::nextSong;
    s.clipGrid->songs[1].end = SongEnd::stop;
    grid181a::Run r (std::move (s));
    r.command (launcher::Command::Type::launchScene, 0, 1);
    r.until (bar / 2);
    CHECK (r.runtime.player.lastLaunchedScene() == 1 && r.runtime.lastScene.load() == 1);
    r.until (bar + bar / 2); // scene 2 (A's last)
    CHECK (r.runtime.tracks[0].playing.load() == 2);
    r.until (2 * bar + bar / 2); // A ends: Next song = B's first scene
    CHECK (r.runtime.tracks[0].playing.load() == 3 && r.runtime.lastScene.load() == 3);
    CHECK (setlist::songOf (*r.song.clipGrid, r.runtime.lastScene.load()) == 1);
    r.until (3 * bar + bar / 2);
    CHECK (r.runtime.tracks[0].playing.load() == 4);
    r.until (4 * bar + bar / 2); // B ends: Stop
    CHECK (r.runtime.tracks[0].playing.load() == -1);
    CHECK (r.runtime.lastScene.load() == 4); // (kept after the stop: "next song" steps from there)
}

TEST (setlist_scene_edits_keep_songs_on_their_scenes)
{
    using namespace lynx;
    auto s = setlisttests::setSong();
    // inside A (after its first scene): A grows, B moves down
    CHECK (launcher::insertScene (s, 2) == 2);
    CHECK (s.clipGrid->songs[0].sceneCount == 4 && s.clipGrid->songs[1].firstScene == 4);
    // just after A's last scene (a duplicate of it): A grows
    CHECK (launcher::insertScene (s, 4) == 4);
    CHECK (s.clipGrid->songs[0].sceneCount == 5 && s.clipGrid->songs[1].firstScene == 5);
    // before A's first scene: A moves, it does not grow
    CHECK (launcher::insertScene (s, 0) == 0);
    CHECK (s.clipGrid->songs[0].firstScene == 1 && s.clipGrid->songs[0].sceneCount == 5);
    // B loses its scenes one by one, then goes; a jump to it falls back to Stop
    s.clipGrid->songs[0].end = SongEnd::jumpSong;
    s.clipGrid->songs[0].jumpSong = 1;
    const auto b = s.clipGrid->songs[1].firstScene;
    CHECK (launcher::removeScene (s, b) && s.clipGrid->songs.size() == 2 && s.clipGrid->songs[1].sceneCount == 1);
    CHECK (launcher::removeScene (s, b) && s.clipGrid->songs.size() == 1);
    CHECK (s.clipGrid->songs[0].end == SongEnd::stop);
    // a duplicated scene inside a song stays in it
    const auto before = s.clipGrid->songs[0].sceneCount;
    CHECK (session::duplicateScene (s, 1) == 2 && s.clipGrid->songs[0].sceneCount == before + 1);
}

TEST (setlist_moving_a_song_moves_its_scenes)
{
    using namespace lynx;
    auto s = setlisttests::setSong();
    auto& grid = *s.clipGrid;
    grid.scenes[0].name = "A1";
    grid.scenes[3].name = "B1";
    grid.scenes[4].name = "B2";
    grid.scenes[5].name = "free";
    grid.songs[0].end = SongEnd::jumpSong;
    grid.songs[0].jumpSong = 1;
    grid.scenes[5].follow.a = FollowKind::jump;
    grid.scenes[5].follow.jumpA = 3; // (B's first scene)
    RemoteMapping m;
    m.action = RemoteAction::sceneLaunch;
    m.scene = 4;
    s.remoteMappings.push_back (m);
    const auto* clipB1 = launcher::clipAt (grid, 0, 3);
    CHECK (clipB1 != nullptr);
    const auto patternB1 = clipB1 != nullptr ? clipB1->pattern : -1;

    CHECK (setlist::moveSong (s, 1, 0));
    // B now holds scenes 0…1 and A 2…4; the free scene stays last
    CHECK (grid.songs.size() == 2 && grid.songs[0].name == "B" && grid.songs[0].firstScene == 0 && grid.songs[0].sceneCount == 2);
    CHECK (grid.songs[1].name == "A" && grid.songs[1].firstScene == 2 && grid.songs[1].sceneCount == 3);
    CHECK (grid.scenes[0].name == "B1" && grid.scenes[1].name == "B2" && grid.scenes[2].name == "A1" && grid.scenes[5].name == "free");
    const auto* moved = launcher::clipAt (grid, 0, 0);
    CHECK (moved != nullptr && moved->pattern == patternB1);
    // what pointed at B still does
    CHECK (grid.songs[1].end == SongEnd::jumpSong && grid.songs[1].jumpSong == 0);
    CHECK (grid.scenes[5].follow.jumpA == 0);
    CHECK (s.remoteMappings[0].scene == 1);
    // and back
    CHECK (setlist::moveSong (s, 0, 1));
    CHECK (grid.songs[0].name == "A" && grid.scenes[0].name == "A1" && grid.scenes[3].name == "B1");
    CHECK (! setlist::moveSong (s, 0, 5));
}

TEST (setlist_normalise_repairs_a_loaded_list)
{
    using namespace lynx;
    ClipGrid grid;
    grid.scenes.resize (5);
    ClipGridSong a, b, c, d;
    a.name = "late";
    a.firstScene = 3;
    a.sceneCount = 9; // (past the grid)
    b.name = "early";
    b.firstScene = 0;
    b.sceneCount = 4; // (overlaps "late")
    b.end = SongEnd::jumpSong;
    b.jumpSong = 0; // ("late", before sorting)
    c.name = "outside";
    c.firstScene = 7;
    d.name = "bad jump";
    d.firstScene = 4;
    d.end = SongEnd::jumpSong;
    d.jumpSong = 12;
    grid.songs = { a, b, c, d };
    setlist::normalise (grid);
    CHECK (grid.songs.size() == 3);
    CHECK (grid.songs[0].name == "early" && grid.songs[0].sceneCount == 3);
    CHECK (grid.songs[1].name == "late" && grid.songs[1].firstScene == 3 && grid.songs[1].sceneCount == 1);
    CHECK (grid.songs[0].end == SongEnd::jumpSong && grid.songs[0].jumpSong == 1);
    CHECK (grid.songs[2].name == "bad jump" && grid.songs[2].end == SongEnd::stop);
}

TEST (setlist_controller_profiles_name_the_song_commands)
{
    using namespace lynx::controller;
    const auto parsed = parseProfile ("[device]\nname = Foot switch\n[input]\ncc 80 = song.previous\ncc 81 = song.next\ncc 82 = song.restart\n", "foot");
    CHECK (parsed.ok());
    CHECK (parsed.profile.bindings.size() == 3);
    if (parsed.profile.bindings.size() == 3)
    {
        CHECK (parsed.profile.bindings[0].action == Action::command && parsed.profile.bindings[0].arg == (int) Command::previousSong);
        CHECK (parsed.profile.bindings[1].arg == (int) Command::nextSong && parsed.profile.bindings[2].arg == (int) Command::restartSong);
    }
}
