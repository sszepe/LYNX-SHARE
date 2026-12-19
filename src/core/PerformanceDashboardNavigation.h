#pragma once

// The dashboard is a presentation of the existing dual set-list navigator.
// No project switching or launch policy is implemented here.
#include "core/SetList.h"
#include "core/SetListFile.h"

namespace lynx::dashboard
{
struct SongNavigation
{
    projectset::Step current, previous, next, restart;
};
inline bool sameStep (projectset::Step a, projectset::Step b) noexcept
{
    return a.kind == b.kind && a.index == b.index;
}

// `entry` follows the actually loaded file; runnerEntry may still be stale
// until the MainComponent timer reports a just-opened project to the runner.
inline SongNavigation songNavigation (const ClipGrid* grid, int lastScene, const projectset::SetList* list,
                                      int entry, int runnerEntry) noexcept
{
    using Step = projectset::Step;
    const auto mode = list != nullptr ? list->navigation : projectset::Navigation::scenes;
    SongNavigation n;
    if (mode != projectset::Navigation::projects && grid != nullptr)
    {
        const int song = setlist::songOf (*grid, lastScene);
        if (song >= 0) n.current = { Step::Kind::gridSong, song };
    }
    if (n.current.kind == Step::Kind::none && mode != projectset::Navigation::scenes
        && list != nullptr && entry >= 0 && entry < (int) list->entries.size())
        n.current = { Step::Kind::project, entry };

    if (mode != projectset::Navigation::scenes && entry != runnerEntry) return n;
    n.previous = projectset::step (grid, lastScene, list, entry, -1);
    n.next = projectset::step (grid, lastScene, list, entry, 1);
    if (n.current.kind != Step::Kind::none)
        n.restart = projectset::step (grid, lastScene, list, entry, 0);
    // Scene-only steps clamp at the boundaries. Don't silently restart
    // the current song via Next/Previous: there is a separate Restart button.
    if (sameStep (n.previous, n.current)) n.previous = {};
    if (sameStep (n.next, n.current)) n.next = {};
    return n;
}
} // namespace lynx::dashboard
