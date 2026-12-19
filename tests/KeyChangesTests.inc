// LYNX extra (Bitwig 6's key changes along the arrangement): Snap to scale follows the key markers at each note's place
// (core/ScaleSnap.h scaleAlong), and the Piano roll can follow the Playlist's key markers under the pattern's clip
// (core/KeyRegions.h editorKeyMarkers).

namespace keychanges
{
inline lynx::Marker key (std::int64_t tick, int root, const char* scale)
{
    return lynx::keyregions::keyMarker (tick, { lynx::keyregions::State::key, { root, lynx::keyregions::flScaleNamed (scale) } });
}

inline lynx::Note note (std::int64_t start, int key)
{
    lynx::Note n;
    n.start = start;
    n.key = key;
    n.length = 96;
    return n;
}

inline lynx::Clip patternClip (int pattern, std::int64_t start, std::int64_t length, std::int64_t offset = 0)
{
    lynx::Clip c;
    c.kind = lynx::ClipKind::pattern;
    c.pattern = pattern;
    c.start = start;
    c.length = length;
    c.offset = offset;
    return c;
}

constexpr std::int64_t bar = 4 * 96;
} // namespace keychanges

TEST (keychanges_snap_follows_the_key_marker_at_each_place)
{
    using namespace lynx;
    using namespace keychanges;
    // C major from the start, F# major from bar 2 (no key in the toolbar)
    const std::vector<Marker> markers { key (0, 0, "Major (Ionian)"), key (bar, 6, "Major (Ionian)") };
    const scalesnap::Scale editor { 0, 0, true };
    const auto along = scalesnap::scaleAlong (markers, editor);

    CHECK (along (0).active() && along (bar).active());
    CHECK (scalesnap::drawKey (along (0), 61) == 60);       // C# → C in C major (a tie goes down)
    CHECK (scalesnap::drawKey (along (bar), 61) == 61);     // C# is in F# major
    CHECK (scalesnap::drawKey (along (bar), 60) == 59);     // C → B (E# = F is the other neighbour: tie goes down)
    CHECK (scalesnap::drawKey (along (bar - 1), 66) == 65); // F# → F, still C major just before the marker

    // the snap switch off: nothing snaps, also inside a key region
    const auto off = scalesnap::scaleAlong (markers, scalesnap::Scale { 0, 0, false });
    CHECK (scalesnap::drawKey (off (bar), 60) == 60);
}

TEST (keychanges_a_marker_scale_lynx_does_not_list_still_snaps)
{
    using namespace lynx;
    using namespace keychanges;
    // FL's "Major Bulgarian" (0 2 5 6 8 9 11): its degrees come from the marker, not from LYNX's own scale list
    const std::vector<Marker> markers { key (0, 0, "Major Bulgarian") };
    const auto along = scalesnap::scaleAlong (markers, scalesnap::Scale { 0, 0, true });
    const auto s = along (0);
    CHECK (s.active());
    CHECK (scalesnap::drawKey (s, 64) == 65);              // E is out, F (5) nearest above... E-1 = D# out, E+1 = F in
    CHECK (scalesnap::drawKey (s, 66) == 66);              // F# (6) is in
    CHECK (scalesnap::stepKey (s, 60, 1) == 62);           // C → D
    CHECK (scalesnap::stepKey (s, 62, 1) == 65);           // D → F
}

TEST (keychanges_default_and_black_notes_markers)
{
    using namespace lynx;
    using namespace keychanges;
    const auto defaultMarker = keyregions::keyMarker (bar, { keyregions::State::editor, {} });
    const auto blackNotes = keyregions::keyMarker (2 * bar, { keyregions::State::none, {} });
    const std::vector<Marker> markers { key (0, 2, "Major (Ionian)"), defaultMarker, blackNotes };
    // the toolbar scale: C major (LYNX's own list)
    int cMajor = 0;
    for (int i = 0; i < (int) notetools::scales().size(); ++i)
        if (std::string (notetools::scales()[(std::size_t) i].name) == "Major")
            cMajor = i;
    const auto along = scalesnap::scaleAlong (markers, scalesnap::Scale { 0, cMajor, true });
    CHECK (scalesnap::drawKey (along (0), 65) == 64);       // D major: F → E (tie down; F# above)
    CHECK (scalesnap::drawKey (along (bar), 66) == 65);     // Default: the toolbar's C major, F# → F
    CHECK (scalesnap::drawKey (along (2 * bar), 66) == 66); // Black notes: no scale, nothing snaps
    CHECK (! along (2 * bar).active());
}

TEST (keychanges_moved_notes_step_along_their_own_key)
{
    using namespace lynx;
    using namespace keychanges;
    const std::vector<Marker> markers { key (0, 0, "Major (Ionian)"), key (bar, 0, "Minor Natural (Aeolian)") };
    const auto along = scalesnap::scaleAlong (markers, scalesnap::Scale { 0, 0, true });
    Pattern p;
    p.notes.push_back (note (0, 64));   // E in C major
    p.notes.push_back (note (bar, 62)); // D in C minor
    CHECK (scalesnap::moveBySteps (p, { 0, 1 }, 1, along) == 1);
    CHECK (p.notes[0].key == 65); // E → F (C major)
    CHECK (p.notes[1].key == 63); // D → Eb (C minor)
    CHECK (scalesnap::moveBySteps (p, { 0, 1 }, -2, along) == -2);
    CHECK (p.notes[0].key == 62); // F → E → D
    CHECK (p.notes[1].key == 60); // Eb → D → C

    // the group stops together at the keyboard's end
    Pattern top;
    top.notes.push_back (note (0, 127));
    top.notes.push_back (note (bar, 60));
    CHECK (scalesnap::moveBySteps (top, { 0, 1 }, 1, along) == 0);
    CHECK (top.notes[1].key == 60);
}

TEST (keychanges_move_the_notes_onto_the_scale_uses_each_notes_key)
{
    using namespace lynx;
    using namespace keychanges;
    const std::vector<Marker> markers { key (0, 0, "Major (Ionian)"), key (bar, 0, "Minor Natural (Aeolian)") };
    // the command works with the snap switch off too (the UI passes on = true)
    const auto along = scalesnap::scaleAlong (markers, scalesnap::Scale { 0, 0, true });
    Pattern p;
    p.notes.push_back (note (0, 63));   // Eb in C major → D (tie down)
    p.notes.push_back (note (bar, 64)); // E in C minor → Eb (tie down)
    p.notes.push_back (note (bar, 67)); // G stays
    scalesnap::snapNotes (p, { 0, 1, 2 }, along);
    CHECK (p.notes[0].key == 62);
    CHECK (p.notes[1].key == 63);
    CHECK (p.notes[2].key == 67);
}

TEST (keychanges_spans_over_a_marker_list)
{
    using namespace lynx;
    using namespace keychanges;
    const std::vector<Marker> markers { key (bar, 0, "Major (Ionian)"), key (3 * bar, 9, "Minor Natural (Aeolian)") };
    const auto s = keyregions::spans (markers, 4 * bar);
    CHECK (s.size() == 3);
    CHECK (s[0].from == 0 && s[0].to == bar && s[0].state.kind == keyregions::State::editor);
    CHECK (s[1].from == bar && s[1].to == 3 * bar && s[1].state.kind == keyregions::State::key && s[1].state.value.root == 0);
    CHECK (s[2].from == 3 * bar && s[2].state.value.root == 9);
    // the Pattern overload still gives the same
    Pattern p;
    p.markers = markers;
    CHECK (keyregions::spans (p, 4 * bar).size() == 3);
}

TEST (keychanges_followed_clip_is_the_playing_one_else_the_first)
{
    using namespace lynx;
    using namespace keychanges;
    Song song;
    song.patterns.resize (2);
    song.playlist.push_back (patternClip (0, 8 * bar, 2 * bar));
    song.playlist.push_back (patternClip (1, 0, 2 * bar));
    song.playlist.push_back (patternClip (0, 2 * bar, 2 * bar));
    CHECK (keyregions::followedClip (song, 0, 0) == 2);           // not playing: the earliest clip of pattern 0
    CHECK (keyregions::followedClip (song, 0, 9 * bar) == 0);     // the clip under the song position
    CHECK (keyregions::followedClip (song, 0, 3 * bar) == 2);
    CHECK (keyregions::followedClip (song, 1, 9 * bar) == 1);
    CHECK (keyregions::followedClip (song, 5, 0) == -1);          // no clip
}

TEST (keychanges_playlist_key_markers_seen_through_a_clip)
{
    using namespace lynx;
    using namespace keychanges;
    // Playlist: A minor from bar 1, F major from bar 5, G major from bar 9
    const std::vector<Marker> songMarkers { key (0, 9, "Minor Natural (Aeolian)"), key (4 * bar, 5, "Major (Ionian)"),
                                            key (8 * bar, 7, "Major (Ionian)") };
    // a clip from bar 3 to bar 7 that skips the pattern's first bar
    const auto clip = patternClip (0, 2 * bar, 4 * bar, bar);
    const auto inClip = keyregions::clipKeyMarkers (songMarkers, clip);
    CHECK (inClip.size() == 2);
    CHECK (inClip[0].tick == 0 && keyregions::stateOf (inClip[0]).value.root == 9);       // the key where the clip starts
    CHECK (inClip[1].tick == bar + 2 * bar && keyregions::stateOf (inClip[1]).value.root == 5); // bar 5 of the song
    // a Playlist without key markers gives none
    CHECK (keyregions::clipKeyMarkers ({}, clip).empty());
    // a key marker right at the clip's start counts as the key at its start
    const auto atStart = keyregions::clipKeyMarkers (songMarkers, patternClip (0, 4 * bar, bar));
    CHECK (atStart.size() == 1 && atStart[0].tick == 0 && keyregions::stateOf (atStart[0]).value.root == 5);
}

TEST (keychanges_editor_key_markers_follow_the_playlist_only_with_the_option)
{
    using namespace lynx;
    using namespace keychanges;
    Song song;
    song.patterns.resize (1);
    song.patterns[0].markers.push_back (key (2 * bar, 2, "Other Dorian")); // the pattern's own: D Dorian from its bar 3
    song.playlist.push_back (patternClip (0, 4 * bar, 4 * bar));
    song.markers().push_back (key (0, 0, "Major (Ionian)"));
    song.markers().push_back (key (5 * bar, 7, "Major (Ionian)"));

    // off (FL's behaviour): only the pattern's own
    const auto own = keyregions::editorKeyMarkers (song, 0, false, 0);
    CHECK (own.size() == 1 && own[0].tick == 2 * bar);
    CHECK (keyregions::stateAt (own, 0).kind == keyregions::State::editor);

    // on: C major from the clip's start, G major from the pattern's bar 2, then the pattern's own D Dorian
    const auto both = keyregions::editorKeyMarkers (song, 0, true, 0);
    CHECK (both.size() == 3);
    CHECK (keyregions::stateAt (both, 0).value.root == 0);
    CHECK (keyregions::stateAt (both, bar).value.root == 7);
    CHECK (keyregions::stateAt (both, 3 * bar).value.root == 2);

    // at the same place the pattern's own marker wins
    song.patterns[0].markers.push_back (key (0, 4, "Major (Ionian)"));
    const auto same = keyregions::editorKeyMarkers (song, 0, true, 0);
    CHECK (keyregions::stateAt (same, 0).value.root == 4);

    // the snap along them: G major in the pattern's bar 2 (F is out of it: F → E, a tie goes down; F# is in)
    const auto along = scalesnap::scaleAlong (same, scalesnap::Scale { 0, 0, true });
    CHECK (scalesnap::drawKey (along (bar), 65) == 64);
    CHECK (scalesnap::drawKey (along (bar), 66) == 66);

    // a pattern with no clip: only its own, option on or not
    song.patterns.resize (2);
    CHECK (keyregions::editorKeyMarkers (song, 1, true, 0).empty());
    CHECK (keyregions::editorKeyMarkers (song, 7, true, 0).empty()); // (out of range)
}
