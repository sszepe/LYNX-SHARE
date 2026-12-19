// V5 native harmonization and generative Note FX, including real-time
// scheduling, note ownership, performance controls, and project state.
#include "core/NoteFxDashboard.h"

namespace vfxgen
{
using namespace lynx::vfx;
using S = NoteGenerativeSettings;
using vfxtiming::coloured;
using vfxarp::on;
using vfxarp::off;

struct Runner : vfxtiming::Runner
{
    Runner (Kind k, const S& s = {}, int blockSize = 17)
        : vfxtiming::Runner (Kind::noteChance, defaultNoteTiming (Kind::noteChance), blockSize)
    { p = makeProcessor (k, writeNoteGenerative (k, s)); }
    std::vector<int> keys (Event::Type type = Event::Type::on) const
    {
        std::vector<int> result;
        for (const auto& o : out) if (o.e.type == type) result.push_back (o.e.voice.key);
        return result;
    }
    void configure (Kind k, const S& s) { CHECK (p->configure (writeNoteGenerative (k, s))); }
};
constexpr std::array kinds { Kind::chordGenerator, Kind::diatonicTranspose, Kind::noteEcho,
                             Kind::velocityProcessor, Kind::voiceLimiter, Kind::noteAlternator };
Event prop (int key, Prop property, float v)
{
    auto e = on (key);
    e.type = Event::Type::prop;
    e.prop = property;
    e.value = v;
    return e;
}
} // namespace vfxgen

TEST (vfx_v5_state_dispatch_presets_and_old_ids)
{
    using namespace vfxgen;
    CHECK ((int) Kind::noteChance == 18 && (int) Kind::chordGenerator == 19 && (int) Kind::noteAlternator == 24);
    for (auto k : kinds)
    {
        CHECK (isNativeNoteEffect (k) && isNativeGenerativeEffect (k));
        CHECK (kindOfFlName (flName (k)) == k);
        CHECK (outputCount (k) == 1);
        CHECK (parseNoteGenerative (k, defaultState (k)) == defaultNoteGenerative (k));
        auto s = defaultNoteGenerative (k);
        s.enabled = false; s.chord = S::minor7; s.inversion = 2; s.spread = 1;
        s.root = 11; s.scale = 12; s.degrees = -14; s.blockOutside = true;
        s.echoSync = false; s.echoDry = false; s.echoTimeMs = 1511; s.echoTaps = 8; s.echoDecay = 25; s.echoPitchStep = -12;
        s.velocityGain = 170; s.velocityOffset = -30; s.velocityMin = 10; s.velocityMax = 88; s.compression = 50;
        s.accentEvery = 16; s.accentAmount = 32; s.voiceCount = 16; s.priority = S::lowest;
        s.alternateMode = S::channelCycle; s.cycleLength = 8; s.pitchStep = -24; s.channelStep = 15;
        const auto bytes = writeNoteGenerative (k, s);
        CHECK (parseNoteGenerative (k, bytes) == s);
        for (std::size_t n = 0; n < bytes.size(); ++n)
            CHECK (! parseNoteGenerative (k, { bytes.begin(), bytes.begin() + (std::ptrdiff_t) n }));
        auto trailing = bytes; trailing.push_back (0);
        CHECK (! parseNoteGenerative (k, trailing));
        auto future = bytes; future[4] = 3;
        CHECK (! parseNoteGenerative (k, future));
        for (auto other : kinds) if (other != k) CHECK (! parseNoteGenerative (other, bytes));
        auto bad = s; bad.velocityMin = 100;
        CHECK (! parseNoteGenerative (k, writeNoteGenerative (k, bad)));
        const auto wrapped = readState (writeState ({ k, 19, bytes, 42 }));
        CHECK (wrapped && wrapped->kind == k && wrapped->fl == bytes && wrapped->port == 19 && wrapped->tag == 42);
        auto p = makeProcessor (k, bytes);
        CHECK (p && p->kind() == k && ! p->configure (trailing));
        const auto presets = builtInPresets (k);
        CHECK (presets.size() >= 4);
        for (const auto& preset : presets) CHECK (parseNoteGenerative (k, preset.fl).has_value());
    }
}

TEST (vfx_v5_chords_inversions_expression_and_collisions)
{
    using namespace vfxgen;
    S s;
    Runner a (Kind::chordGenerator, s);
    a.run (40, {{0,on (60)}, {5,prop (60, Prop::pitch, 23)}, {10,on (64)}, {15,off (60)}, {30,off (64)}});
    CHECK (a.keys() == std::vector<int> ({60,64,67,68,71}));
    CHECK (a.keys (Event::Type::off) == std::vector<int> ({60,67,64,68,71}));
    CHECK (a.times (Event::Type::prop) == std::vector<long long> ({5,5,5}));
    for (const auto& o : a.out) if (o.e.type == Event::Type::prop) CHECK (o.e.value == 23);
    CHECK (a.balanced() && ! a.p->busy());

    s.chord = S::minor7; s.inversion = 1; s.spread = 1;
    Runner b (Kind::chordGenerator, s);
    b.run (30, {{0,on (60)}, {15,off (60)}});
    CHECK (b.keys() == std::vector<int> ({63,79,70,84}));
    CHECK (b.balanced());

    s = {};
    Runner c (Kind::chordGenerator, s);
    c.run (25, {{0,coloured (on (124), 2)}, {0,coloured (on (124), 3)}, {10,coloured (off (124), 2)}, {10,coloured (off (124), 3)}});
    CHECK (c.keys() == std::vector<int> ({124,124}) && c.balanced());
}

TEST (vfx_v5_diatonic_exhaustive_reference_and_release)
{
    using namespace vfxgen;
    // Independent reference: build a sorted list of the absolute scale keys,
    // find its nearest index, then step in the list (no production helper).
    for (int root = 0; root < 12; ++root)
        for (int scale = 0; scale < (int) scaleChoices().size(); ++scale)
        {
            std::vector<int> allowed;
            for (int key = 0; key < 128; ++key)
                if (scaleChoices()[(std::size_t) scale].mask & (1u << ((key - root + 12) % 12)))
                    allowed.push_back (key);
            for (const int steps : { -14, -2, 0, 2, 14 })
                for (const bool block : { false, true })
                    for (int key = 0; key < 128; ++key)
                    {
                        S s; s.root = root; s.scale = scale; s.degrees = steps; s.blockOutside = block;
                        const auto nearest = std::min_element (allowed.begin(), allowed.end(), [key] (int a, int b) {
                            return std::abs (a - key) < std::abs (b - key);
                        });
                        const auto index = (int) (nearest - allowed.begin()) + steps;
                        int expected = -1;
                        if ((! block || *nearest == key) && index >= 0 && index < (int) allowed.size())
                            expected = allowed[(std::size_t) index];
                        CHECK (diatonicKey (key, s) == expected);
                    }
        }
    S s;
    Runner a (Kind::diatonicTranspose, s);
    a.run (30, {{0,on (60)}, {5,prop (60, Prop::pan, 0.4f)}, {20,off (60)}});
    CHECK (a.keys() == std::vector<int> ({64}));
    CHECK (a.times (Event::Type::prop) == std::vector<long long> ({5}) && a.balanced());
}

TEST (vfx_v5_echo_tails_decay_gate_and_colour)
{
    using namespace vfxgen;
    S s; s.echoSync = false; s.echoTimeMs = 20; s.echoTaps = 3; s.echoDecay = 50; s.echoGate = 50;
    Runner a (Kind::noteEcho, s, 7), b (Kind::noteEcho, s, 31);
    auto note = coloured (on (60, 0, 0.8f), 5); note.voice.cents = 12;
    const auto release = coloured (off (60), 5);
    const auto property = coloured (prop (60, Prop::pitch, 27), 5);
    const std::vector<vfxtiming::Input> events {{0,note}, {2,property}, {5,release}};
    a.run (100, events); b.run (100, events);
    CHECK (vfxtiming::same (a.out, b.out));
    CHECK (a.times (Event::Type::on) == std::vector<long long> ({0,20,40,60}));
    CHECK (a.times (Event::Type::off) == std::vector<long long> ({5,30,50,70}));
    CHECK (a.times (Event::Type::prop) == std::vector<long long> ({2}));
    float velocity = 0.8f;
    for (const auto& o : a.out)
        if (o.e.type == Event::Type::on)
        {
            CHECK (std::abs (o.e.voice.velocity - velocity) < 0.0001f);
            CHECK (o.e.voice.colour == 5 && o.e.voice.cents == 12);
            velocity *= 0.5f;
        }
    CHECK (a.balanced() && b.balanced() && ! a.p->busy());

    // Dry held note and equal-pitch echo share its lifetime. Step pitch
    // creates independent voices while the dry note remains held.
    s.echoPitchStep = 7; s.echoTaps = 2; s.echoDry = false;
    Runner wet (Kind::noteEcho, s);
    wet.run (100, {{0,on (60)}, {3,off (60)}});
    CHECK (wet.keys() == std::vector<int> ({67,74}) && wet.balanced());
    s.echoDecay = 0;
    Runner silent (Kind::noteEcho, s);
    silent.run (100, {{0,on (60)}, {3,off (60)}});
    CHECK (silent.out.empty() && ! silent.p->busy());
}

TEST (vfx_v5_echo_tempo_change_and_transport_flush)
{
    using namespace vfxgen;
    S s; s.echoDry = false; s.echoSync = true; s.echoDivision = 7; s.echoTaps = 2; s.echoGate = 50;
    Runner a (Kind::noteEcho, s, 11);
    a.run (50, {{0,on (60)}, {10,off (60)}}); a.bpm = 60;
    a.run (330);
    CHECK (a.times (Event::Type::on) == std::vector<long long> ({200}));
    CHECK (a.times (Event::Type::off) == std::vector<long long> ({325}));
    a.tick += 960; a.run (600); // pending second echo is cancelled by seek
    CHECK (a.times (Event::Type::on) == std::vector<long long> ({200}));
    CHECK (a.balanced() && ! a.p->busy());

    Runner b (Kind::noteEcho, s);
    b.run (130, {{0,on (60)}, {5,off (60)}});
    CHECK (b.times (Event::Type::on) == std::vector<long long> ({125}));
    b.p->requestReleaseAll(); b.run (500);
    CHECK (b.times (Event::Type::off) == std::vector<long long> ({130}) && b.balanced());

    // When stopped the tempo-synced clock still advances; stopping a
    // running song flushes the tail rather than replaying old notes.
    Runner stopped (Kind::noteEcho, s);
    stopped.playing = false;
    stopped.run (300, {{0,on (60)}, {5,off (60)}});
    CHECK (stopped.times (Event::Type::on) == std::vector<long long> ({125,250}));
    stopped.playing = true; stopped.run (400);
    CHECK (stopped.balanced());
}

TEST (vfx_v5_velocity_compression_limits_accents_and_expression)
{
    using namespace vfxgen;
    S s; s.compression = 100; s.velocityOffset = -10; s.accentEvery = 2; s.accentAmount = 20;
    s.velocityMin = 60; s.velocityMax = 70;
    Runner a (Kind::velocityProcessor, s);
    a.run (50, {{0,on (60)}, {2,prop (60, Prop::velocity, 0.1f)}, {10,off (60)}, {15,on (61)},
                 {20,off (61)}, {25,on (62)}, {40,off (62)}});
    std::vector<int> velocities;
    for (const auto& o : a.out)
    {
        if (o.e.type == Event::Type::on) velocities.push_back ((int) std::lround (o.e.voice.velocity * 127));
        if (o.e.type == Event::Type::prop) CHECK (std::abs (o.e.value * 127 - 70) < 0.001f);
    }
    CHECK (velocities == std::vector<int> ({70,60,70}) && a.balanced());
    s = {}; s.velocityGain = 0;
    Runner b (Kind::velocityProcessor, s);
    b.run (12, {{0,on (60)}, {1,off (60)}});
    CHECK (std::abs (b.out[0].e.voice.velocity * 127 - 1) < 0.001f && b.balanced());
}

TEST (vfx_v5_voice_limiter_all_priorities_and_held_restore)
{
    using namespace vfxgen;
    const std::vector<vfxtiming::Input> events {{0,on (60)}, {10,on (64)}, {20,on (55)},
                                              {30,off (55)}, {40,off (64)}, {50,off (60)}};
    const std::array<std::vector<int>, 4> expected {{
        {60,64,55,64,60}, {60}, {60,64,60}, {60,55,60}
    }};
    for (int i = 0; i < S::priorityCount; ++i)
    {
        S s; s.priority = i;
        Runner a (Kind::voiceLimiter, s);
        a.run (60, events);
        CHECK (a.keys() == expected[(std::size_t) i]);
        CHECK (a.balanced() && ! a.p->busy());
    }

    // Highest priority is calculated for the whole sample's chord;
    // no spuriously transmitted lower-priority same-sample attacks.
    S s; s.priority = S::highest;
    Runner chord (Kind::voiceLimiter, s);
    chord.run (30, {{0,on (60)}, {0,on (64)}, {0,on (67)}, {10,off (67)}, {20,off (64)}, {20,off (60)}});
    CHECK (chord.keys() == std::vector<int> ({67,64}) && chord.balanced());
}

TEST (vfx_v5_voice_limiter_counts_distinct_outputs)
{
    using namespace vfxgen;
    S s; s.voiceCount = 2;
    Runner a (Kind::voiceLimiter, s);
    a.run (70, {{0,coloured (on (60), 0, 1)}, {1,coloured (on (60), 0, 2)}, {2,on (62)},
                 {3,coloured (on (60), 1)}, {20,coloured (off (60), 1)},
                 {30,coloured (off (60), 0, 1)}, {40,coloured (off (60), 0, 2)}, {50,off (62)}});
    // Different colours count separately, overlapping same-colour notes do not.
    std::array<int, 2049> sounding {};
    int groups = 0;
    for (const auto& o : a.out)
    {
        if (o.e.type == Event::Type::on) { ++groups; ++sounding[(std::size_t) o.e.id]; }
        if (o.e.type == Event::Type::off) { --groups; --sounding[(std::size_t) o.e.id]; }
        CHECK (groups >= 0 && groups <= 2);
    }
    CHECK (groups == 0 && a.balanced());
}

TEST (vfx_v5_alternator_pitch_and_colours_reset)
{
    using namespace vfxgen;
    S s; s.cycleLength = 3; s.pitchStep = 7;
    Runner a (Kind::noteAlternator, s);
    a.run (45, {{0,on (60)},{4,off (60)},{10,on (60)},{14,off (60)},
                {20,on (60)},{24,off (60)},{30,on (60)},{34,off (60)}});
    CHECK (a.keys() == std::vector<int> ({60,67,74,60}) && a.balanced());

    s.alternateMode = S::channelCycle; s.channelStep = 3;
    Runner b (Kind::noteAlternator, s);
    const auto event = coloured (on (60), 14);
    const auto offEvent = coloured (off (60), 14);
    b.run (35, {{0,event},{4,offEvent},{10,event},{14,offEvent},{20,event},{24,offEvent},{30,event}});
    b.p->requestReleaseAll(); b.run (60, {{40,event},{44,offEvent}});
    std::vector<int> colours;
    for (const auto& o : b.out) if (o.e.type == Event::Type::on) colours.push_back (o.e.voice.colour);
    CHECK (colours == std::vector<int> ({14,1,4,14,14}) && b.balanced());
}

TEST (vfx_v5_live_bypass_set_changes_and_panic)
{
    using namespace vfxgen;
    for (auto kind : kinds)
    {
        S s; s.echoSync = false; s.echoTimeMs = 30;
        Runner a (kind, s);
        a.run (10, {{0,on (60)}});
        a.configure (kind, s); // identical settings must not cut a held note
        a.run (20);
        for (auto at : a.times (Event::Type::off)) CHECK (at < 10);
        s.enabled = false;
        a.configure (kind, s);
        a.run (50, {{21,off (60)}, {25,on (63)}, {35,off (63)}});
        const auto times = a.times (Event::Type::on);
        CHECK (! times.empty() && times.back() == 25 && a.keys().back() == 63);
        CHECK (a.balanced() && ! a.p->busy());
        a.run (60, {{52,on (67)}});
        a.p->requestReleaseAll(); a.run (70);
        CHECK (a.balanced() && ! a.p->busy());
    }
}

TEST (vfx_v5_overload_reserves_note_offs)
{
    using namespace vfxgen;
    S s; s.chord = S::major7; s.spread = 1;
    Runner a (Kind::chordGenerator, s, 1024);
    std::vector<vfxtiming::Input> notes;
    for (int i = 0; i < 128; ++i)
    {
        const int pitch = 16 + (i % 8) * 7;
        notes.push_back ({ 0, coloured (on (pitch), i / 8) });
        notes.push_back ({ 200, coloured (prop (pitch, Prop::pitch, 19), i / 8) });
        notes.push_back ({ 400, coloured (off (pitch), i / 8) });
    }
    a.run (600, notes);
    CHECK (! a.keys().empty() && a.keys().size() <= 256);
    CHECK (a.balanced() && ! a.p->busy());

    s = {}; s.echoSync = false; s.echoTimeMs = 1; s.echoTaps = 8; s.echoDecay = 100; s.echoPitchStep = 1; s.echoGate = 100;
    Runner b (Kind::noteEcho, s, 1000);
    b.run (600, notes);
    CHECK (b.balanced() && ! b.p->busy());
}

TEST (vfx_v5_performance_pins_and_preserved_state)
{
    using namespace lynx;
    namespace pf = lynx::vfx::performance;
    namespace db = lynx::dashboard;
    vfx::State state { vfx::Kind::noteEcho, 7, vfx::defaultState (vfx::Kind::noteEcho), 42 };
    CHECK (pf::set (state, pf::echoTaps, 1));
    CHECK (pf::set (state, pf::echoDecay, 0));
    CHECK (pf::set (state, pf::unit, 0));
    const auto conf = vfx::parseNoteGenerative (state.kind, state.fl);
    CHECK (conf && conf->echoTaps == 8 && conf->echoDecay == 0 && ! conf->echoSync && conf->echoDry);
    CHECK (state.port == 7 && state.tag == 42);
    Song song;
    ChannelDef ch;
    vfx::makeChannel (ch, vfx::Kind::noteEcho);
    song.channels.push_back (ch);
    const auto decay = db::noteFx::address (song, 0, -1, pf::echoDecay);
    const auto dry = db::noteFx::address (song, 0, -1, pf::echoDry);
    CHECK (decay && dry && dry->pin.kind == db::Kind::noteFxSwitch && db::noteFx::resolve (song, decay->pin) == decay);
    CHECK (db::noteFx::set (song, *decay, 0.25f) && std::abs (db::noteFx::value (song, *decay) - 0.25f) < 0.001f);
    db::Layout layout;
    CHECK (layout.add (decay->pin, 2) && layout.add (dry->pin, 2));
    CHECK (layout.setMacro (2, 0, {"Tail", {{decay->pin, 0, 1000}}}));
    CHECK (layout.setSnapshot (2, 0, {"Dry", {{decay->pin, 250}, {dry->pin, 0}}}));
    db::Layout restored;
    CHECK (restored.fromText (layout.toText()) && restored == layout);
}
