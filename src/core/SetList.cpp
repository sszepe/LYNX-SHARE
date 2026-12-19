#include "core/SetList.h"
#include "core/ClipLauncher.h"
#include "core/RemoteMap.h"

#include <algorithm>
#include <numeric>
#include <vector>

namespace lynx::setlist
{
namespace
{
int sceneCount (const ClipGrid& grid) noexcept { return (int) grid.scenes.size(); }

int lastSceneOf (const ClipGridSong& s) noexcept { return s.firstScene + std::max (1, s.sceneCount) - 1; }

// Sorts the songs by first scene; jumpSong follows its song to its new index.
void sortSongs (ClipGrid& grid)
{
    const auto n = grid.songs.size();
    std::vector<std::size_t> order (n);
    std::iota (order.begin(), order.end(), std::size_t { 0 });
    std::stable_sort (order.begin(), order.end(),
                      [&] (std::size_t a, std::size_t b) { return grid.songs[a].firstScene < grid.songs[b].firstScene; });
    std::vector<int> newIndex (n);
    for (std::size_t i = 0; i < n; ++i)
        newIndex[order[i]] = (int) i;
    std::vector<ClipGridSong> sorted;
    sorted.reserve (n);
    for (const auto i : order)
        sorted.push_back (grid.songs[i]);
    for (auto& s : sorted)
        if (s.jumpSong >= 0 && s.jumpSong < (int) n)
            s.jumpSong = newIndex[(std::size_t) s.jumpSong];
    grid.songs = std::move (sorted);
}

// Removes song `index`; jumps to it fall back to Stop, jumps past it move down.
void eraseSong (ClipGrid& grid, int index)
{
    grid.songs.erase (grid.songs.begin() + index);
    for (auto& s : grid.songs)
        if (s.end == SongEnd::jumpSong)
        {
            if (s.jumpSong == index)
            {
                s.end = SongEnd::stop;
                s.jumpSong = 0;
            }
            else if (s.jumpSong > index)
                --s.jumpSong;
        }
}

// Scenes move: newOf[old] is each scene's new row. Everything that names a scene follows it.
void permuteScenes (Song& song, const std::vector<int>& newOf)
{
    auto& grid = *song.clipGrid;
    const auto n = (int) newOf.size();
    const auto remap = [&] (int scene) { return scene >= 0 && scene < n ? newOf[(std::size_t) scene] : scene; };
    std::vector<ClipGridScene> scenes (grid.scenes.size());
    for (int i = 0; i < n; ++i)
        scenes[(std::size_t) newOf[(std::size_t) i]] = std::move (grid.scenes[(std::size_t) i]);
    grid.scenes = std::move (scenes);
    for (auto& sc : grid.scenes)
    {
        sc.follow.jumpA = remap (sc.follow.jumpA);
        sc.follow.jumpB = remap (sc.follow.jumpB);
    }
    for (auto& slot : grid.slots)
    {
        slot.scene = remap (slot.scene);
        slot.follow.jumpA = remap (slot.follow.jumpA);
        slot.follow.jumpB = remap (slot.follow.jumpB);
    }
    for (auto& m : song.remoteMappings)
        if (m.action == RemoteAction::clipSlot || m.action == RemoteAction::sceneLaunch)
            m.scene = remap (m.scene);
    for (auto& s : grid.songs)
        s.firstScene = remap (s.firstScene);
    sortSongs (grid);
}
} // namespace

// --- reading ------------------------------------------------------------------------------------------------------------

int songOf (const ClipGrid& grid, int scene) noexcept
{
    for (int i = 0; i < (int) grid.songs.size(); ++i)
        if (const auto& s = grid.songs[(std::size_t) i]; scene >= s.firstScene && scene <= lastSceneOf (s))
            return i;
    return -1;
}

int firstSceneOf (const ClipGrid& grid, int song) noexcept
{
    if (song < 0 || song >= (int) grid.songs.size())
        return -1;
    const auto first = grid.songs[(std::size_t) song].firstScene;
    return first >= 0 && first < sceneCount (grid) ? first : -1;
}

Range sceneRange (const ClipGrid& grid, int scene) noexcept
{
    Range r;
    const auto n = sceneCount (grid);
    if (n <= 0)
        return r;
    r.first = 0;
    r.last = n - 1;
    r.song = songOf (grid, scene);
    if (r.song >= 0)
    {
        const auto& s = grid.songs[(std::size_t) r.song];
        r.first = std::clamp (s.firstScene, 0, n - 1);
        r.last = std::clamp (lastSceneOf (s), r.first, n - 1);
    }
    return r;
}

EndOutcome followEnd (const ClipGrid& grid, int song) noexcept
{
    EndOutcome out;
    if (song < 0 || song >= (int) grid.songs.size())
        return out;
    const auto& s = grid.songs[(std::size_t) song];
    switch (s.end)
    {
        case SongEnd::loop: out.scene = firstSceneOf (grid, song); break;
        case SongEnd::stop: out.stops = true; break;
        case SongEnd::nextSong:
            out.scene = firstSceneOf (grid, song + 1);
            out.stops = out.scene < 0; // (the end of the set)
            break;
        case SongEnd::jumpSong:
            out.scene = firstSceneOf (grid, s.jumpSong);
            out.stops = out.scene < 0;
            break;
    }
    return out;
}

int stepSong (const ClipGrid& grid, int currentScene, int delta) noexcept
{
    const auto n = (int) grid.songs.size();
    if (n <= 0)
        return -1;
    if (const auto current = songOf (grid, currentScene); current >= 0)
        return std::clamp (current + delta, 0, n - 1);
    if (delta >= 0)
    {
        for (int i = 0; i < n; ++i)
            if (grid.songs[(std::size_t) i].firstScene > currentScene)
                return i;
        return n - 1;
    }
    for (int i = n - 1; i >= 0; --i)
        if (lastSceneOf (grid.songs[(std::size_t) i]) < currentScene)
            return i;
    return 0;
}

// --- editing ------------------------------------------------------------------------------------------------------------

int addSong (Song& song, int firstScene, int count, const std::string& name)
{
    if (! song.clipGrid)
        return -1;
    auto& grid = *song.clipGrid;
    const auto n = sceneCount (grid);
    if (firstScene < 0 || firstScene >= n || count < 1)
        return -1;
    count = std::min (count, n - firstScene);
    const auto last = firstScene + count - 1;
    // the other songs give up the scenes the new one takes (a song cut in two keeps its first part)
    for (int i = (int) grid.songs.size() - 1; i >= 0; --i)
    {
        auto& s = grid.songs[(std::size_t) i];
        const auto sLast = lastSceneOf (s);
        if (sLast < firstScene || s.firstScene > last)
            continue;
        if (s.firstScene < firstScene)
            s.sceneCount = firstScene - s.firstScene;
        else if (sLast > last)
        {
            s.sceneCount = sLast - last;
            s.firstScene = last + 1;
        }
        else
            eraseSong (grid, i);
    }
    ClipGridSong s;
    s.name = name;
    s.firstScene = firstScene;
    s.sceneCount = count;
    grid.songs.push_back (s);
    sortSongs (grid); // (the others' jumps follow their songs to their new indices)
    return songOf (grid, firstScene);
}

int splitSongAt (Song& song, int scene, const std::string& name)
{
    if (! song.clipGrid || scene < 0 || scene >= sceneCount (*song.clipGrid))
        return -1;
    const auto& grid = *song.clipGrid;
    auto end = sceneCount (grid); // (one past the new song's last scene)
    for (const auto& s : grid.songs)
        if (s.firstScene > scene)
        {
            end = s.firstScene;
            break;
        }
    // inside a song: the new one takes the rest of that song only
    if (const auto holder = songOf (grid, scene); holder >= 0)
        end = std::min (end, lastSceneOf (grid.songs[(std::size_t) holder]) + 1);
    return addSong (song, scene, end - scene, name);
}

bool removeSong (Song& song, int index)
{
    if (! song.clipGrid || index < 0 || index >= (int) song.clipGrid->songs.size())
        return false;
    eraseSong (*song.clipGrid, index);
    return true;
}

bool moveSong (Song& song, int from, int to)
{
    if (! song.clipGrid)
        return false;
    auto& grid = *song.clipGrid;
    const auto count = (int) grid.songs.size();
    if (from < 0 || from >= count || to < 0 || to >= count)
        return false;
    if (from == to)
        return true;
    normalise (grid);
    // the grid as blocks: each song one block, each scene outside the songs a block of its own
    struct Block
    {
        int first = 0, count = 1, song = -1;
    };
    std::vector<Block> blocks;
    const auto n = sceneCount (grid);
    for (int scene = 0; scene < n;)
    {
        if (const auto s = songOf (grid, scene); s >= 0)
        {
            const auto& gs = grid.songs[(std::size_t) s];
            blocks.push_back ({ gs.firstScene, std::max (1, gs.sceneCount), s });
            scene = gs.firstScene + std::max (1, gs.sceneCount);
        }
        else
            blocks.push_back ({ scene++, 1, -1 });
    }
    const auto blockOf = [&] (int s) {
        for (int i = 0; i < (int) blocks.size(); ++i)
            if (blocks[(std::size_t) i].song == s)
                return i;
        return -1;
    };
    const auto bFrom = blockOf (from);
    if (bFrom < 0 || blockOf (to) < 0)
        return false;
    // the moved song lands where song `to` is: before it when moving up, after it when moving down
    const auto moved = blocks[(std::size_t) bFrom];
    blocks.erase (blocks.begin() + bFrom);
    const auto target = blockOf (to);
    blocks.insert (blocks.begin() + (from < to ? target + 1 : target), moved);
    std::vector<int> newOf ((std::size_t) n);
    int row = 0;
    for (const auto& b : blocks)
        for (int k = 0; k < b.count; ++k)
            newOf[(std::size_t) (b.first + k)] = row++;
    permuteScenes (song, newOf);
    return true;
}

void scenesInserted (ClipGrid& grid, int at) noexcept
{
    for (auto& s : grid.songs)
        if (s.firstScene >= at)
            ++s.firstScene;
        else if (at <= lastSceneOf (s) + 1)
            ++s.sceneCount;
}

void sceneRemoved (ClipGrid& grid, int scene) noexcept
{
    for (int i = (int) grid.songs.size() - 1; i >= 0; --i)
    {
        auto& s = grid.songs[(std::size_t) i];
        if (s.firstScene > scene)
            --s.firstScene;
        else if (scene <= lastSceneOf (s) && --s.sceneCount <= 0)
            eraseSong (grid, i);
    }
}

void normalise (ClipGrid& grid)
{
    const auto n = sceneCount (grid);
    for (auto& s : grid.songs)
        s.sceneCount = std::max (1, s.sceneCount);
    sortSongs (grid);
    for (int i = (int) grid.songs.size() - 1; i >= 0; --i)
    {
        auto& s = grid.songs[(std::size_t) i];
        const auto nextFirst = i + 1 < (int) grid.songs.size() ? grid.songs[(std::size_t) i + 1].firstScene : n;
        s.sceneCount = std::min (s.sceneCount, std::min (nextFirst, n) - s.firstScene);
        if (s.firstScene < 0 || s.sceneCount <= 0)
            eraseSong (grid, i);
    }
    for (auto& s : grid.songs)
        if (s.jumpSong < 0 || s.jumpSong >= (int) grid.songs.size())
        {
            if (s.end == SongEnd::jumpSong)
                s.end = SongEnd::stop;
            s.jumpSong = 0;
        }
}
} // namespace lynx::setlist
