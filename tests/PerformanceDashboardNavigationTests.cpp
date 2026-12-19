// Compile with core/SetList.cpp and core/SetListFile.cpp; no JUCE UI needed.
#include "core/PerformanceDashboardNavigation.h"
#include <cassert>
#include <iostream>

using namespace lynx;
using namespace lynx::dashboard;
using Step = projectset::Step;

int main()
{
    ClipGrid grid;
    grid.scenes.resize (8);
    grid.songs.resize (2);
    grid.songs[0].name = "Intro"; grid.songs[0].firstScene = 0; grid.songs[0].sceneCount = 4;
    grid.songs[1].name = "Peak"; grid.songs[1].firstScene = 4; grid.songs[1].sceneCount = 4;
    projectset::SetList list;
    list.entries.resize (3);
    const auto none = Step {};
    const auto scene = [] (int i) { return Step { Step::Kind::gridSong, i }; };
    const auto project = [] (int i) { return Step { Step::Kind::project, i }; };
    // No set list: preserve scene-only semantics; no wrap/restart at boundary.
    auto n = songNavigation (&grid, -1, nullptr, -1, -1);
    assert (sameStep (n.current, none) && sameStep (n.next, scene (0)) && sameStep (n.restart, none));
    n = songNavigation (&grid, 1, nullptr, -1, -1);
    assert (sameStep (n.current, scene (0)) && sameStep (n.previous, none) && sameStep (n.next, scene (1)));
    n = songNavigation (&grid, 7, nullptr, -1, -1);
    assert (sameStep (n.next, none) && sameStep (n.previous, scene (0)) && sameStep (n.restart, scene (1)));
    // Project navigation ignores inner scene groups.
    list.navigation = projectset::Navigation::projects;
    n = songNavigation (&grid, 1, &list, 1, 1);
    assert (sameStep (n.current, project (1)) && sameStep (n.previous, project (0)) && sameStep (n.next, project (2)));
    assert (sameStep (n.restart, project (1)));
    n = songNavigation (nullptr, -1, &list, -1, -1);
    assert (sameStep (n.next, project (0)) && sameStep (n.current, none));
    n = songNavigation (&grid, 1, &list, 1, 0);
    assert (sameStep (n.current, project (1)) && sameStep (n.next, none) && sameStep (n.restart, none));
    n = songNavigation (&grid, 1, &list, 2, 2);
    assert (sameStep (n.next, none));
    // Nested mode stays in the project until the scene song boundary.
    list.navigation = projectset::Navigation::nested;
    n = songNavigation (&grid, 0, &list, 1, 1);
    assert (sameStep (n.current, scene (0)) && sameStep (n.next, scene (1)) && sameStep (n.previous, project (0)));
    n = songNavigation (&grid, 7, &list, 1, 1);
    assert (sameStep (n.next, project (2)) && sameStep (n.restart, scene (1)));
    n = songNavigation (&grid, -1, &list, 1, 1);
    assert (sameStep (n.current, project (1)) && sameStep (n.next, scene (0)));
    n = songNavigation (nullptr, -1, &list, 1, 1);
    assert (sameStep (n.next, project (2)) && sameStep (n.previous, project (0)));
    list.navigation = projectset::Navigation::scenes;
    n = songNavigation (&grid, 7, &list, 1, 0);
    assert (sameStep (n.next, none) && sameStep (n.previous, scene (0)));
    std::cout << "Dashboard scene, project and nested navigation tests passed.\n";
}
