// DAWproject per-note expressions (core/DawProject.cpp: readNoteExpressions / writeNoteExpressions): a note's MPE curves
// (core/NoteCurves.h) go out as timelines inside the Note [XSD: note content = one timeline; several in a Lanes] and come
// back as the same curves; a file with Bitwig-style expressions (transpose in semitones, timbre −1..1, pressure 0..1)
// comes in as curves; what has no LYNX counterpart (gain, pan, formant) is reported.
// (bytesOf / zipOf / reported are in DawProject190jfTests.inc.)

#include "core/ClipLauncher.h"

// The song the round trip starts from: three tracks with pattern and audio clips, Bass A on the Playlist (the copy of
// the clip-grid export tests' song, so these tests do not need them)
namespace dawprojectmpesong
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
} // namespace dawprojectmpesong


namespace dawprojectmpe
{
inline bool near (float a, float b, float eps = 1.0e-3f) { return std::abs (a - b) <= eps; }

inline bool sameLane (const std::vector<lynx::NoteCurvePoint>& a, const std::vector<lynx::NoteCurvePoint>& b, float eps)
{
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (! near (a[i].tick, b[i].tick, 0.01f) || ! near (a[i].value, b[i].value, eps))
            return false;
    return true;
}

// The pattern note at `start` / `key` (nullptr when none)
inline const lynx::Note* noteAt (const lynx::Song& s, int pattern, std::int64_t start, int key)
{
    if (pattern < 0 || pattern >= (int) s.patterns.size())
        return nullptr;
    for (const auto& n : s.patterns[(std::size_t) pattern].notes)
        if (n.start == start && n.key == key)
            return &n;
    return nullptr;
}

inline int patternNamed (const lynx::Song& s, const std::string& name)
{
    for (std::size_t i = 0; i < s.patterns.size(); ++i)
        if (s.patterns[i].name == name)
            return (int) i;
    return -1;
}
} // namespace dawprojectmpe

TEST (dawproject_mpe_curves_round_trip)
{
    using namespace lynx;
    using namespace dawprojectmpe;
    auto song = dawprojectmpesong::gridSong (true); // Bass A is on the Playlist and in the grid
    auto& notes = song.patterns[0].notes;
    // note 1: all three curves, and a fine pitch under the pitch curve
    {
        NoteCurves c;
        c.lane (NoteCurveLane::pitch) = { { 0.0f, 0.0f }, { 240.0f, 200.0f }, { 480.0f, -150.0f } };
        c.lane (NoteCurveLane::timbre) = { { 0.0f, 0.5f }, { 120.0f, 0.9f }, { 360.0f, 0.2f } };
        c.lane (NoteCurveLane::pressure) = { { 0.0f, 0.0f }, { 100.0f, 0.75f }, { 400.0f, 0.3f } };
        notes[0].curves = c;
        notes[0].finePitch = 10.0f;
    }
    // note 2: only a pressure curve (one timeline, no Lanes); note 3: only its own fields (fine pitch, Mod X, Mod Y)
    {
        NoteCurves c;
        c.lane (NoteCurveLane::pressure) = { { 0.0f, 0.2f }, { 240.0f, 1.0f } };
        notes[1].curves = c;
    }
    notes[2].finePitch = -35.0f;
    notes[2].modX = 0.8f;
    notes[2].modY = 0.9f;
    const auto a1 = notes[0], a2 = notes[1], a3 = notes[2];

    const auto out = exportDawProject (song);
    const auto& xml = out.projectXml;
    CHECK (xml.find ("<Target expression=\"transpose\"/>") != std::string::npos && xml.find ("<Target expression=\"timbre\"/>") != std::string::npos
           && xml.find ("<Target expression=\"pressure\"/>") != std::string::npos);
    CHECK (xml.find ("unit=\"semitones\"") != std::string::npos);
    // fine pitch, Mod X and Mod Y above its centre are written now: no longer in the export notes
    CHECK (std::none_of (out.notes.begin(), out.notes.end(), [] (const std::string& n) { return n.find ("fine pitch") != std::string::npos; }));

    FlpImportReport report;
    DawProjectImportOptions io;
    io.common.report = &report;
    std::string err;
    const auto back = importDawProject (out.bytes, io, &err);
    CHECK (back.has_value());
    if (! back)
        return;
    CHECK (report.notReproduced.empty());
    const auto p = patternNamed (*back, "Bass A");
    const auto* b1 = noteAt (*back, p, a1.start, a1.key);
    const auto* b2 = noteAt (*back, p, a2.start, a2.key);
    const auto* b3 = noteAt (*back, p, a3.start, a3.key);
    CHECK (b1 != nullptr && b2 != nullptr && b3 != nullptr);
    if (b1 == nullptr || b2 == nullptr || b3 == nullptr)
        return;
    // the pitch curve comes back with the fine pitch folded in (the file has one transpose curve)
    std::vector<NoteCurvePoint> pitch;
    for (const auto& q : a1.curves->lane (NoteCurveLane::pitch))
        pitch.push_back ({ q.tick, q.value + a1.finePitch });
    CHECK (b1->finePitch == 0.0f && sameLane (b1->curves->lane (NoteCurveLane::pitch), pitch, 0.01f));
    CHECK (sameLane (b1->curves->lane (NoteCurveLane::timbre), a1.curves->lane (NoteCurveLane::timbre), 1.0e-4f));
    CHECK (sameLane (b1->curves->lane (NoteCurveLane::pressure), a1.curves->lane (NoteCurveLane::pressure), 1.0e-4f));
    CHECK (b2->curves->lane (NoteCurveLane::pitch).empty() && b2->curves->lane (NoteCurveLane::timbre).empty()
           && sameLane (b2->curves->lane (NoteCurveLane::pressure), a2.curves->lane (NoteCurveLane::pressure), 1.0e-4f));
    CHECK (! b3->curves.has() && near (b3->finePitch, -35.0f) && near (b3->modX, 0.8f) && near (b3->modY, 0.9f));
    // a plain note stays plain
    for (const auto& n : back->patterns[(std::size_t) p].notes)
        if (n.start != a1.start && n.start != a2.start && n.start != a3.start)
            CHECK (! n.curves.has() && n.finePitch == 0.0f && n.modX == 0.5f && n.modY == 0.5f);

    // the second trip writes the same file
    const auto again = exportDawProject (*back);
    CHECK (again.projectXml.find ("<Target expression=\"pressure\"/>") != std::string::npos);
    const auto third = importDawProject (again.bytes, io, &err);
    const auto* c1 = third ? noteAt (*third, patternNamed (*third, "Bass A"), a1.start, a1.key) : nullptr;
    CHECK (c1 != nullptr && *c1->curves == *b1->curves);
}

TEST (dawproject_mpe_bitwig_style_expressions_import)
{
    using namespace lynx;
    using namespace dawproject190jf;
    using namespace dawprojectmpe;
    // a note with transpose, timbre (−1..1), pressure in a Lanes; a note with one pitchBend timeline (normalized: the
    // MPE ±48 semitones); a note with only gain and pan (no LYNX counterpart, reported); a note whose one timbre point
    // at the start becomes its Mod X
    const std::string project = R"(<?xml version="1.0" encoding="UTF-8"?>
<Project version="1.0">
  <Application name="Bitwig Studio" version="5.2"/>
  <Transport><Tempo unit="bpm" value="120"/></Transport>
  <Structure>
    <Track id="t1" name="Lead" contentType="notes"><Channel id="c1" role="regular"/></Track>
  </Structure>
  <Arrangement id="a"><Lanes timeUnit="beats"><Lanes track="t1"><Clips>
    <Clip time="0" duration="8"><Notes>
      <Note time="0" duration="2" channel="0" key="60" vel="0.8" rel="0.5"><Lanes>
        <Points unit="semitones"><Target expression="transpose"/>
          <RealPoint time="0" value="0" interpolation="linear"/><RealPoint time="1" value="2" interpolation="linear"/></Points>
        <Points unit="linear"><Target expression="timbre"/>
          <RealPoint time="0" value="-1" interpolation="linear"/><RealPoint time="0.5" value="0" interpolation="linear"/><RealPoint time="1.5" value="1" interpolation="linear"/></Points>
        <Points unit="linear"><Target expression="pressure"/>
          <RealPoint time="0.25" value="0.6" interpolation="linear"/><RealPoint time="1" value="0.1" interpolation="linear"/></Points>
      </Lanes></Note>
      <Note time="2" duration="1" channel="0" key="64" vel="0.8"><Points unit="normalized"><Target expression="pitchBend"/>
        <RealPoint time="0" value="0.5"/><RealPoint time="0.5" value="0.75"/></Points></Note>
      <Note time="3" duration="1" channel="0" key="67" vel="0.8"><Lanes>
        <Points unit="linear"><Target expression="gain"/><RealPoint time="0" value="0.5"/></Points>
        <Points unit="linear"><Target expression="pan"/><RealPoint time="0" value="0.2"/></Points>
      </Lanes></Note>
      <Note time="4" duration="1" channel="0" key="72" vel="0.8"><Points unit="linear"><Target expression="timbre"/>
        <RealPoint time="0" value="0.5"/></Points></Note>
    </Notes></Clip>
  </Clips></Lanes></Lanes></Arrangement>
</Project>)";
    FlpImportReport report;
    DawProjectImportOptions io;
    io.common.report = &report;
    std::string err;
    const auto s = importDawProject (zipOf ({ { "project.xml", bytesOf (project) } }), io, &err);
    CHECK (s.has_value() && s->patterns.size() == 1);
    if (! s || s->patterns.empty())
        return;
    const auto* n1 = noteAt (*s, 0, 0, 60);
    const auto* n2 = noteAt (*s, 0, 1920, 64);
    const auto* n3 = noteAt (*s, 0, 2880, 67);
    const auto* n4 = noteAt (*s, 0, 3840, 72);
    CHECK (n1 != nullptr && n2 != nullptr && n3 != nullptr && n4 != nullptr);
    if (n1 == nullptr || n2 == nullptr || n3 == nullptr || n4 == nullptr)
        return;
    CHECK (sameLane (n1->curves->lane (NoteCurveLane::pitch), { { 0.0f, 0.0f }, { 960.0f, 200.0f } }, 0.01f));
    CHECK (sameLane (n1->curves->lane (NoteCurveLane::timbre), { { 0.0f, 0.0f }, { 480.0f, 0.5f }, { 1440.0f, 1.0f } }, 1.0e-4f));
    CHECK (sameLane (n1->curves->lane (NoteCurveLane::pressure), { { 240.0f, 0.6f }, { 960.0f, 0.1f } }, 1.0e-4f));
    CHECK (sameLane (n2->curves->lane (NoteCurveLane::pitch), { { 0.0f, 0.0f }, { 480.0f, 2400.0f } }, 0.5f));
    CHECK (! n3->curves.has());
    CHECK (! n4->curves.has() && near (n4->modX, 0.75f));
    CHECK (reported (report.notReproduced, "Per-note expressions other than pitch, timbre and pressure"));
}
