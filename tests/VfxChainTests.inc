#include "core/NoteFxChain.h"
#include "core/NoteFxPerformanceTemplate.h"
#include "core/ProjectKey.h"

#include <set>
TEST (NativeV6HarmonyStateAndLegacy)
{
    using namespace lynx::vfx;
    auto s = defaultNoteGenerative (Kind::chordGenerator);
    const auto old = writeNoteGenerative (Kind::chordGenerator, s);
    CHECK (old[4] == 1);
    CHECK (parseNoteGenerative (Kind::chordGenerator, old) == s);
    s.diatonicChord = s.followProjectKey = true;
    s.chordVoices = 4;
    const auto bytes = writeNoteGenerative (Kind::chordGenerator, s);
    CHECK (bytes[4] == 2 && bytes.size() == old.size() + 12);
    CHECK (parseNoteGenerative (Kind::chordGenerator, bytes) == s);
    for (std::size_t n = 0; n < bytes.size(); ++n)
        CHECK (! parseNoteGenerative (Kind::chordGenerator, { bytes.begin(), bytes.begin() + (std::ptrdiff_t) n }));
    auto bad = bytes; bad[old.size()] = 3;
    CHECK (! parseNoteGenerative (Kind::chordGenerator, bad));
    s.diatonicChord = s.followProjectKey = false; s.chordVoices = 3;
    CHECK (writeNoteGenerative (Kind::chordGenerator, s) == old);
}

TEST (NativeV6ProjectScaleMaskAndFallback)
{
    using namespace lynx;
    Song song;
    CHECK (! projectkey::noteFxScale (song).valid());
    song.scaleHighlight = { 10, 9 }; // A natural minor, FL scale index 10
    const auto key = projectkey::noteFxScale (song);
    CHECK (key.valid() && key.root == 9 && key.mask == 0x05ad);
    vfx::NoteGenerativeSettings s;
    s.root = 0; s.scale = 1; s.degrees = 2;
    CHECK (vfx::diatonicKey (62, s, { 0, 0x05ad }) == 65);
    s.followProjectKey = true;
    CHECK (vfx::diatonicKey (60, s, { 0, 0x05ad }) == 63);
    CHECK (vfx::diatonicKey (60, s, { 0, 0 }) == 64);
    CHECK (vfx::diatonicKey (60, s, { 13, 0x05ad }) == 64);
    song.scaleHighlight = { 1, 0 }; // FL-only scale, not limited to native list
    CHECK (projectkey::noteFxScale (song).valid());
    CHECK (projectkey::noteFxScale (song).mask == 0x0bb5);
}

TEST (NativeV6DiatonicChordAndProjectKeyChange)
{
    using namespace vfxgen;
    S s;
    s.diatonicChord = s.followProjectKey = true;
    Runner a (Kind::chordGenerator, s);
    a.projectScale = { 0, 0x0ab5 };
    a.run (20, {{0,on (60)}});
    CHECK (a.keys() == std::vector<int> ({60,64,67}));
    a.projectScale = { 0, 0x05ad };
    // Two chords on different source notes, with the old chord still held.
    a.run (35, {{20,on (62)}});
    CHECK (a.keys() == std::vector<int> ({60,64,67,62,65,68}));
    a.run (60, {{40,off (60)}, {45,off (62)}});
    CHECK (a.balanced() && ! a.p->busy());
    s.chordVoices = 4; s.inversion = 1;
    Runner b (Kind::chordGenerator, s);
    b.projectScale = { 0, 0x05ad };
    b.run (20, {{0,on (60)}, {10,off (60)}});
    CHECK (b.keys() == std::vector<int> ({63,67,70,72}) && b.balanced());
    s.blockOutside = true;
    Runner c (Kind::chordGenerator, s);
    c.projectScale = { 0, 0x05ad };
    c.run (20, {{0,on (61)}, {10,off (61)}});
    CHECK (c.keys().empty() && ! c.p->busy());
}

TEST (NativeV6DiatonicTransposeKeepsHeldNoteIdentity)
{
    using namespace vfxgen;
    S s; s.followProjectKey = true;
    Runner a (Kind::diatonicTranspose, s);
    a.projectScale = { 0, 0x0ab5 };
    a.run (20, {{0,on (60)}});
    a.projectScale = { 0, 0x05ad };
    a.run (40, {{21,off (60)}, {22,on (60)}, {32,off (60)}});
    CHECK (a.keys() == std::vector<int> ({64,63}));
    CHECK (a.keys (Event::Type::off) == std::vector<int> ({64,63}));
    CHECK (a.balanced());
}

TEST (NativeV6ChainBuiltInsAndStrictFileParsing)
{
    using namespace lynx;
    using namespace notefxchain;
    const auto presets = builtIns();
    CHECK (presets.size() == 7);
    for (const auto& p : presets)
    {
        CHECK (valid (p.devices));
        const auto text = write (p.devices);
        CHECK (! text.empty() && read (text) == p.devices);
        CHECK (! read (text + "unexpected"));
        CHECK (! read (text.substr (0, text.size() - 3)));
        auto bad = text; bad[16] = '9';
        CHECK (! read (bad));
        auto nul = text; nul += '\0';
        CHECK (! read (nul));
        for (const auto& d : p.devices)
            CHECK (vfx::makeProcessor (d.kind, d.bytes) != nullptr);
    }
    CHECK (! read ("LYNX-NOTE-CHAIN 1\n1\n0 00000000\n"));
    CHECK (! read ("LYNX-NOTE-CHAIN 1\n17\n"));
    CHECK (! read ("LYNX-NOTE-CHAIN 1\n1\n19 ABC\n"));
    CHECK (! read (std::string (maxTextBytes + 1, 'x')));
}

TEST (NativeV6ChainAppendAndCapture)
{
    using namespace lynx;
    using namespace notefxchain;
    auto doc = rack::makeRack (RackDoc::Kind::instrument);
    PatchNode inst; inst.generator = true; inst.channel.instrument = InstrumentKind::synth;
    const auto id = inst.channel.instance.id;
    CHECK (rack::addDevice (doc, 0, inst) >= 0);
    const auto preset = builtIns().front().devices;
    CHECK (append (doc, 0, preset));
    CHECK (capture (doc, 0) == preset);
    const auto list = rack::devices (*rack::rackOf (doc), 0);
    CHECK (list.size() == preset.size() + 1);
    CHECK (doc.nodes[(std::size_t) list.back()].channel.instance.id == id);
    CHECK (append (doc, 0, preset));
    const auto copy = capture (doc, 0);
    CHECK (copy && copy->size() == preset.size() * 2);
    std::set<std::string> names;
    for (const auto i : rack::devices (*rack::rackOf (doc), 0))
        if (doc.nodes[(std::size_t) i].channel.instrument == InstrumentKind::vfx)
            CHECK (names.insert (doc.nodes[(std::size_t) i].channel.name).second);
    const auto count = doc.nodes.size();
    CHECK (! append (doc, 0, {{ vfx::Kind::script, { 1 } }}));
    CHECK (doc.nodes.size() == count);
    auto midi = rack::makeRack (RackDoc::Kind::midiEffect);
    CHECK (append (midi, 0, preset) && capture (midi, 0) == preset);
    auto audio = rack::makeRack (RackDoc::Kind::audioEffect);
    CHECK (! append (audio, 0, preset));
}

TEST (NativeV6PerformanceTemplateAndSharedMacros)
{
    using namespace lynx;
    using namespace lynx::dashboard;
    Song song;
    ChannelDef c; c.name = "Performance"; c.instrument = InstrumentKind::patcher;
    c.patcher = rack::makeRack (RackDoc::Kind::instrument);
    const auto presets = notefxchain::builtIns();
    CHECK (notefxchain::append (c.patcher, 0, presets[2].devices));
    song.channels.push_back (std::move (c));
    const auto layout = noteFx::performanceTemplate (song, 0, 1);
    CHECK (layout && layout->pins (1).size() <= Layout::maxPins);
    CHECK (layout->macro (1, 0).targets.size() == 2);
    CHECK (layout->macro (1, 0).targets[0].pin.device != layout->macro (1, 0).targets[1].pin.device);
    for (const auto& pin : layout->pins (1)) CHECK (noteFx::resolve (song, pin));
    Layout restored;
    CHECK (restored.fromText (layout->toText()) && restored == *layout);
    song.performanceDashboard = *layout;
    CHECK (! noteFx::performanceTemplate (song, 0, 1));
    CHECK (noteFx::performanceTemplate (song, 0, 2));
    song.channels.push_back (song.channels[0]);
    CHECK (! noteFx::performanceTemplate (song, 0, 3));
}
