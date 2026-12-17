// DAWproject export of the clip grid (core/DawProject.cpp): the grid's scenes go out as DAWproject Scenes
// [XSD: Scene → Lanes → ClipSlot (track, hasStop) → Clip] and come back the same through the import's readScenes:
// scene names and colours, each slot's clip on its track, pattern notes, audio clips, Loop with the Start marker,
// one-shot clips, deactivated clips and empty slots without a stop button. A song whose tracks only have grid clips
// still writes those tracks.

#include "core/ClipLauncher.h"
#include "core/DawProject.h"
#include "core/ZipLite.h"

namespace dawprojectscenes
{
inline lynx::Note noteOf (std::int64_t start, std::int64_t length, int key, int channel)
{
    lynx::Note n;
    n.start = start;
    n.length = length;
    n.key = key;
    n.velocity = 0.8f;
    n.channel = channel;
    return n;
}

// Bass (row 0) and Pad (row 1) instrument tracks, an audio track Loop (row 2); a grid of three scenes, nothing on the
// Playlist unless `withArrangement`
inline lynx::Song gridSong (bool withArrangement)
{
    using namespace lynx;
    Song s;
    s.channels.clear();
    s.patterns.clear();
    s.playlist.clear();
    s.playlistTracks.clear();
    s.mixer = Song::defaultMixer (0);
    s.arrangements = { Arrangement { "Arrangement", {}, 0, 0, {} } };
    s.bpm = 120.0;
    for (const auto* name : { "Bass", "Pad", "Loop" })
    {
        MixerTrack m;
        m.name = name;
        s.mixer.push_back (m);
    }
    for (int i = 0; i < 2; ++i)
    {
        ChannelDef ch;
        ch.name = i == 0 ? "Bass" : "Pad";
        ch.mixerTrack = i + 1;
        ch.instrument = InstrumentKind::synth;
        s.channels.push_back (ch);
    }
    ChannelDef audio;
    audio.name = "Loop";
    audio.instrument = InstrumentKind::audioClip;
    audio.samplePath = "/samples/Loop 120.wav";
    audio.volume = audioClipUnityVolume;
    audio.mixerTrack = 3;
    audio.sampler.declickMode = audioClipDeclickMode;
    s.channels.push_back (audio);
    const auto row = [&s] (const char* name, PlaylistTrackMode mode, int mixer, int channel) {
        PlaylistTrack t;
        t.name = name;
        t.mode = mode;
        t.mixerTrack = mixer;
        t.channel = channel;
        s.playlistTracks.push_back (t);
    };
    row ("Bass", PlaylistTrackMode::instrument, 1, 0);
    row ("Pad", PlaylistTrackMode::instrument, 2, 1);
    row ("Loop", PlaylistTrackMode::audio, 3, -1);

    Pattern bassA;
    bassA.name = "Bass A";
    bassA.notes = { noteOf (0, 480, 36, 0), noteOf (960, 480, 43, 0), noteOf (1920, 960, 41, 0) };
    s.patterns.push_back (bassA);
    Pattern pad;
    pad.name = "Pad";
    pad.notes = { noteOf (0, 3840, 60, 1), noteOf (0, 3840, 64, 1), noteOf (0, 3840, 67, 1) };
    s.patterns.push_back (pad);
    Pattern bassB;
    bassB.name = "Bass B";
    bassB.notes = { noteOf (0, 240, 38, 0), noteOf (480, 240, 38, 0) };
    s.patterns.push_back (bassB);

    const auto clipOf = [] (ClipKind kind, int track, std::int64_t length, std::int64_t offset, int pattern, int channel) {
        Clip c;
        c.kind = kind;
        c.track = track;
        c.length = length;
        c.offset = offset;
        c.pattern = pattern;
        c.channel = channel;
        return c;
    };
    launcher::ensureGrid (s);
    launcher::insertScene (s, 1);
    launcher::insertScene (s, 2);
    auto& grid = *s.clipGrid;
    grid.scenes[0].name = "Intro";
    grid.scenes[0].colour = 0xFF3366CC;
    grid.scenes[1].name = "Drop";
    grid.scenes[2].name = "Break";

    // Intro: Bass A looping its 2 bars; Pad looping 1 bar from beat 2 with the Start marker a beat in, named and
    // coloured; the audio loop
    launcher::setClip (s, 0, 0, clipOf (ClipKind::pattern, 0, 3840, 0, 0, -1));
    const auto padSlot = launcher::setClip (s, 1, 0, clipOf (ClipKind::pattern, 1, 1920, 960, 1, -1));
    grid.slots[(std::size_t) padSlot].name = "Pad A";
    grid.slots[(std::size_t) padSlot].colour = 0xFFCC9933;
    grid.slots[(std::size_t) padSlot].startMarker = 960;
    launcher::setClip (s, 2, 0, clipOf (ClipKind::audio, 2, 7680, 0, -1, 2));
    // Drop: Bass B once (Loop off); the Pad's slot is empty with no stop button (the pad plays on)
    const auto once = launcher::setClip (s, 0, 1, clipOf (ClipKind::pattern, 0, 960, 0, 2, -1));
    grid.slots[(std::size_t) once].loop = false;
    launcher::setStopButton (s, 1, 1, false);
    // Break: the Pad deactivated, with a gate launch mode (not in DAWproject)
    const auto off = launcher::setClip (s, 1, 2, clipOf (ClipKind::pattern, 1, 3840, 0, 1, -1));
    grid.slots[(std::size_t) off].active = false;
    grid.slots[(std::size_t) off].mode = LaunchMode::gate;

    if (withArrangement)
        s.playlist.push_back (clipOf (ClipKind::pattern, 0, 3840, 0, 0, -1)); // Bass A at bar 1
    return s;
}

inline int rowNamed (const lynx::Song& s, const std::string& name)
{
    for (std::size_t i = 0; i < s.playlistTracks.size(); ++i)
        if (s.playlistTracks[i].name == name)
            return (int) i;
    return -1;
}

inline std::vector<int> keysOf (const lynx::Song& s, const lynx::Clip* c)
{
    std::vector<int> keys;
    if (c != nullptr && c->kind == lynx::ClipKind::pattern && c->pattern >= 0 && c->pattern < (int) s.patterns.size())
        for (const auto& n : s.patterns[(std::size_t) c->pattern].notes)
            keys.push_back (n.key);
    std::sort (keys.begin(), keys.end());
    return keys;
}

inline std::size_t countOf (const std::string& text, const std::string& part)
{
    std::size_t n = 0;
    for (auto at = text.find (part); at != std::string::npos; at = text.find (part, at + part.size()))
        ++n;
    return n;
}
} // namespace dawprojectscenes

TEST (dawproject_scenes_round_trip)
{
    using namespace lynx;
    using namespace dawprojectscenes;
    for (const auto withArrangement : { true, false })
    {
        const auto a = gridSong (withArrangement);
        const auto out = exportDawProject (a);
        CHECK (! out.bytes.empty());
        // the XML: three Scenes, the five clips and the empty slot without a stop button, in ClipSlots
        CHECK (countOf (out.projectXml, "<Scene ") == 3);
        CHECK (countOf (out.projectXml, "<ClipSlot ") == 6);
        CHECK (countOf (out.projectXml, "hasStop=\"false\"") == 1);
        CHECK (out.projectXml.find ("name=\"Intro\"") != std::string::npos && out.projectXml.find ("loopEnd=") != std::string::npos);
        CHECK (out.projectXml.find ("scenes are not written") == std::string::npos);
        // what DAWproject has no place for is listed
        bool launchNote = false;
        for (const auto& n : out.notes)
            launchNote = launchNote || n.find ("launch modes") != std::string::npos;
        CHECK (launchNote);

        FlpImportReport report;
        DawProjectImportOptions io;
        io.common.report = &report;
        io.common.fileExists = [] (const std::string& p) { return p == "/samples/Loop 120.wav"; };
        std::string err;
        auto back = importDawProject (out.bytes, io, &err);
        CHECK (back.has_value() && err.empty());
        if (! back)
            continue;
        auto& b = *back;
        CHECK (b.clipGrid.has_value());
        if (! b.clipGrid)
            continue;
        auto& grid = *b.clipGrid;
        CHECK (grid.scenes.size() == 3);
        if (grid.scenes.size() < 3)
            continue;
        CHECK (grid.scenes[0].name == "Intro" && grid.scenes[0].colour == 0xFF3366CC);
        CHECK (grid.scenes[1].name == "Drop" && grid.scenes[2].name == "Break");

        const auto bass = rowNamed (b, "Bass"), padRow = rowNamed (b, "Pad"), loopRow = rowNamed (b, "Loop");
        CHECK (bass >= 0 && padRow >= 0 && loopRow >= 0);
        if (bass < 0 || padRow < 0 || loopRow < 0)
            continue;

        // Intro
        const auto* c00 = launcher::clipAt (grid, bass, 0);
        CHECK (c00 != nullptr && c00->kind == ClipKind::pattern && c00->length == 3840 && c00->offset == 0);
        CHECK ((keysOf (b, c00) == std::vector<int> { 36, 41, 43 }));
        CHECK (launcher::settingsAt (grid, bass, 0) != nullptr && launcher::settingsAt (grid, bass, 0)->loop);
        const auto* c10 = launcher::clipAt (grid, padRow, 0);
        CHECK (c10 != nullptr && c10->length == 1920 && c10->offset == 960);
        CHECK ((keysOf (b, c10) == std::vector<int> { 60, 64, 67 }));
        if (const auto* s = launcher::settingsAt (grid, padRow, 0))
            CHECK (s->loop && s->startMarker == 960 && s->name == "Pad A" && s->colour == 0xFFCC9933 && s->active);
        else
            CHECK (false);
        const auto* c20 = launcher::clipAt (grid, loopRow, 0);
        CHECK (c20 != nullptr && c20->kind == ClipKind::audio && c20->length == 7680);
        CHECK (c20 != nullptr && c20->channel >= 0 && c20->channel < (int) b.channels.size()
               && b.channels[(std::size_t) c20->channel].samplePath == "/samples/Loop 120.wav");

        // Drop: Bass B once; the Pad's slot keeps playing (no stop button)
        const auto* c01 = launcher::clipAt (grid, bass, 1);
        CHECK (c01 != nullptr && c01->length == 960);
        CHECK ((keysOf (b, c01) == std::vector<int> { 38, 38 }));
        CHECK (launcher::settingsAt (grid, bass, 1) != nullptr && ! launcher::settingsAt (grid, bass, 1)->loop);
        CHECK (launcher::clipAt (grid, padRow, 1) == nullptr && ! launcher::hasStopButton (grid, padRow, 1));
        CHECK (launcher::hasStopButton (grid, loopRow, 1));

        // Break: the Pad deactivated (not muted)
        const auto* c12 = launcher::clipAt (grid, padRow, 2);
        CHECK (c12 != nullptr && ! c12->muted);
        CHECK (launcher::settingsAt (grid, padRow, 2) != nullptr && ! launcher::settingsAt (grid, padRow, 2)->active);
        CHECK (launcher::clipAt (grid, bass, 2) == nullptr);

        // the arrangement is written as before, next to the grid
        int bassOnPlaylist = 0;
        for (const auto& c : b.playlist)
            bassOnPlaylist += c.kind == ClipKind::pattern && c.track == bass ? 1 : 0;
        CHECK (bassOnPlaylist == (withArrangement ? 1 : 0));
    }
}

TEST (dawproject_scenes_grid_only_tracks)
{
    using namespace lynx;
    using namespace dawprojectscenes;
    // a sketch made only in the clip grid: every track is still written, with its instrument's channel
    const auto out = exportDawProject (gridSong (false));
    for (const auto* name : { "name=\"Bass\"", "name=\"Pad\"", "name=\"Loop\"" })
        CHECK (out.projectXml.find (std::string ("<Track ") ) != std::string::npos && out.projectXml.find (name) != std::string::npos);
    bool leftOut = false;
    for (const auto& n : out.notes)
        leftOut = leftOut || n.find ("play nothing on the Playlist") != std::string::npos || n.find ("Patterns not placed") != std::string::npos;
    CHECK (! leftOut);
    // an empty grid (one scene, no clips) writes one empty Scene and imports with no grid
    Song s = gridSong (false);
    s.clipGrid.reset();
    launcher::ensureGrid (s);
    const auto e = exportDawProject (s);
    CHECK (countOf (e.projectXml, "<Scene ") == 1 && countOf (e.projectXml, "<ClipSlot ") == 0);
    const auto back = importDawProject (e.bytes);
    CHECK (back.has_value() && ! back->clipGrid.has_value());
}
