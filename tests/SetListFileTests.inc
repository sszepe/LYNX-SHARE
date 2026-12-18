// Set list of projects (core/SetListFile.h): the .lynxset text format, and next / previous song across the clip grid's
// songs and the set list's projects.

#include "core/SetListFile.h"

TEST (projectset_file_reads_and_writes)
{
    using namespace lynx::projectset;
    const auto text = "\xEF\xBB\xBF# a gig\n"
                      "[set]\n"
                      "name = Friday at the club\n"
                      "preload = on\n"
                      "plugins = off\n"
                      "program = yes\n"
                      "changes = discard\n"
                      "navigation = nested\n"
                      "\n"
                      "[song]\n"
                      "file = Opener/Opener.lynx\n"
                      "name = Opener\n"
                      "end = next\n"
                      "notes = capo 2; start with the pad = soft\n"
                      "[song]\n"
                      "; a comment\n"
                      "file = /gigs/Ballad.flp\n";
    const auto r = parse (text);
    CHECK (r.errors.empty());
    for (const auto& e : r.errors)
        std::printf ("  %s\n", e.c_str());
    const auto& l = r.list;
    CHECK (l.name == "Friday at the club" && l.preload && ! l.preloadPlugins && l.programChange && l.changes == Changes::discard);
    CHECK (l.navigation == Navigation::nested);
    CHECK (l.entries.size() == 2);
    if (l.entries.size() == 2)
    {
        CHECK (l.entries[0].file == "Opener/Opener.lynx" && l.entries[0].name == "Opener" && l.entries[0].end == EntryEnd::next);
        CHECK (l.entries[0].notes == "capo 2; start with the pad = soft");
        CHECK (l.entries[1].file == "/gigs/Ballad.flp" && l.entries[1].end == EntryEnd::stop);
        CHECK (displayName (l.entries[0]) == "Opener" && displayName (l.entries[1]) == "Ballad");
    }
    // written and read back the same
    const auto again = parse (write (l));
    CHECK (again.errors.empty() && again.list == l);

    // errors name their line; what can be read is kept
    const auto bad = parse ("name = early\n[set]\npreload = maybe\nnmae = x\n[gig]\nfile = y\n[song]\nend = later\n[song]\nfile = a.lynx\n");
    CHECK (bad.errors.size() == 6);
    CHECK (bad.errors.size() >= 1 && bad.errors[0].rfind ("line 1:", 0) == 0);
    CHECK (bad.list.entries.size() == 1 && bad.list.entries[0].file == "a.lynx");
    CHECK (bad.list.preload); // (the default stays)
    CHECK (parse ("[set]\nnavigation = unknown\n").errors.size() == 1);
    CHECK (parse ("[set]\n").list.navigation == Navigation::projects);
    CHECK (! parse ("[set]\n").list.preloadPlugins);
    for (const auto mode : { Navigation::projects, Navigation::scenes, Navigation::nested })
    {
        SetList x;
        x.navigation = mode;
        CHECK (parse (write (x)).list == x);
    }

    // a newline in a name or note does not break the file
    SetList odd;
    odd.entries.push_back ({ "x.lynx", "two\nlines", EntryEnd::stop, "a\r\nb" });
    const auto o = parse (write (odd));
    CHECK (o.errors.empty() && o.list.entries.size() == 1 && o.list.entries[0].name == "two lines");

    SetList m;
    for (const char* f : { "a", "b", "c" })
        m.entries.push_back ({ f });
    CHECK (moveEntry (m, 0, 2) && m.entries[0].file == "b" && m.entries[2].file == "a");
    CHECK (! moveEntry (m, 0, 3));
}

TEST (projectset_next_and_previous_cross_grid_songs_and_projects)
{
    using namespace lynx;
    using projectset::Step;
    projectset::SetList set;
    for (const char* f : { "a.lynx", "b.lynx", "c.lynx" })
        set.entries.push_back ({ f });

    // a project without grid songs: the set list's projects
    CHECK (projectset::step (nullptr, -1, &set, 1, 1).kind == Step::Kind::project && projectset::step (nullptr, -1, &set, 1, 1).index == 2);
    CHECK (projectset::step (nullptr, -1, &set, 1, -1).index == 0);
    CHECK (projectset::step (nullptr, -1, &set, 2, 1).kind == Step::Kind::none); // (the end of the set)
    CHECK (projectset::step (nullptr, -1, &set, 0, -1).kind == Step::Kind::none);
    CHECK (projectset::step (nullptr, -1, &set, 1, 0).kind == Step::Kind::project && projectset::step (nullptr, -1, &set, 1, 0).index == 1);
    CHECK (projectset::step (nullptr, -1, &set, -1, 1).index == 0); // (a project outside the set: its first)
    CHECK (projectset::step (nullptr, -1, nullptr, -1, 1).kind == Step::Kind::none);

    // a project with two grid songs (scenes 0…1 and 2…3)
    Song s;
    launcher::ensureGrid (s).scenes.resize (4);
    setlist::addSong (s, 0, 2, "A");
    setlist::addSong (s, 2, 2, "B");
    const auto* grid = &*s.clipGrid;
    // Projects only skips internal songs; scenes only never opens another project.
    CHECK (projectset::step (grid, 1, &set, 1, 1).kind == Step::Kind::project);
    CHECK (projectset::step (grid, 1, &set, 1, 1).index == 2);
    CHECK (projectset::step (grid, 3, &set, 1, 0).kind == Step::Kind::project);
    set.navigation = projectset::Navigation::scenes;
    CHECK (projectset::step (grid, 1, &set, 1, 1).kind == Step::Kind::gridSong);
    CHECK (projectset::step (grid, 3, &set, 1, 1).index == 1); // existing grid boundary behavior
    CHECK (projectset::step (nullptr, -1, &set, 1, 1).kind == Step::Kind::none);
    set.navigation = projectset::Navigation::nested;
    CHECK (projectset::step (grid, -1, &set, 1, 1).kind == Step::Kind::gridSong && projectset::step (grid, -1, &set, 1, 1).index == 0);
    CHECK (projectset::step (grid, 1, &set, 1, 1).kind == Step::Kind::gridSong && projectset::step (grid, 1, &set, 1, 1).index == 1);
    // past the last grid song: the next project; before the first: the previous project
    CHECK (projectset::step (grid, 3, &set, 1, 1).kind == Step::Kind::project && projectset::step (grid, 3, &set, 1, 1).index == 2);
    CHECK (projectset::step (grid, 0, &set, 1, -1).kind == Step::Kind::project && projectset::step (grid, 0, &set, 1, -1).index == 0);
    CHECK (projectset::step (grid, 2, &set, 1, -1).kind == Step::Kind::gridSong && projectset::step (grid, 2, &set, 1, -1).index == 0);
    // the current song again: the grid song that plays
    CHECK (projectset::step (grid, 3, &set, 1, 0).kind == Step::Kind::gridSong && projectset::step (grid, 3, &set, 1, 0).index == 1);
    // no set list: the grid's songs only
    CHECK (projectset::step (grid, 3, nullptr, -1, 1).kind == Step::Kind::gridSong);
    CHECK (projectset::step (grid, 3, nullptr, -1, 1).index == 1);
    CHECK (projectset::step (grid, 3, &set, 1, 2).kind == Step::Kind::none);
}
