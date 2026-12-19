// Native Note FX V4: state-backed dashboard controls and safe live bypass.
#include "core/NoteFxDashboard.h"
#include <limits>

TEST (NativeNoteFxPerformanceParameterRoundTrips)
{
    using namespace lynx::vfx;
    namespace pf = lynx::vfx::performance;
    int devices = 0;
    for (auto k : insertableKinds)
    {
        const auto params = pf::parameters (k);
        if (params.empty()) continue;
        ++devices;
        for (auto p : params)
        {
            State s { k, 19, defaultState (k), 13 };
            CHECK (pf::value (s, p.id).has_value());
            CHECK (! pf::set (s, p.id, std::numeric_limits<float>::quiet_NaN()));
            for (float v : { 0.0f, 0.5f, 1.0f })
            {
                CHECK (pf::set (s, p.id, v));
                CHECK (pf::value (s, p.id).has_value());
                CHECK (makeProcessor (k, s.fl) != nullptr);
                const auto wrapped = readState (writeState (s));
                CHECK (wrapped && wrapped->port == 19 && wrapped->tag == 13 && wrapped->fl == s.fl);
                // Folded range endpoints are constrained, so their actual value
                // can differ from the requested value.
                if (p.id != pf::lowNote && p.id != pf::highNote)
                    CHECK (pf::actual (p, *pf::value (s, p.id)) == pf::actual (p, v));
                CHECK (! pf::format (p, v).empty());
            }
        }
    }
    CHECK (devices == 22);
}

TEST (NativeNoteFxPerformancePreservesUnrelatedFields)
{
    using namespace lynx::vfx;
    namespace pf = lynx::vfx::performance;
    auto arp = defaultArpeggiator();
    arp.pattern.step[7].transpose = -9;
    arp.rhythm.layer[1].rotation = 6;
    State s { Kind::arpeggiator, 1, writeArpeggiator (arp), 0 };
    CHECK (pf::set (s, pf::latch, 1));
    CHECK (pf::set (s, pf::octaves, 1));
    CHECK (pf::set (s, pf::arpMode, 1));
    const auto changed = parseArpeggiator (s.fl);
    CHECK (changed && changed->mode == ArpeggiatorSettings::euclidean);
    CHECK (changed->rhythm.common.latch && changed->rhythm.common.octaves == 4);
    CHECK (changed->pattern.step[7].transpose == -9 && changed->rhythm.layer[1].rotation == 6);

    auto timing = defaultNoteTiming (Kind::noteChance);
    timing.seed = 923;
    State chance { Kind::noteChance, 0, writeNoteTiming (Kind::noteChance, timing) };
    CHECK (pf::set (chance, pf::probability, 0.72f));
    const auto result = parseNoteTiming (chance.kind, chance.fl);
    CHECK (result && result->probability == 72 && result->seed == 923);
    auto broken = chance;
    broken.fl.pop_back();
    CHECK (! pf::value (broken, pf::probability));
    CHECK (! pf::set (broken, pf::probability, 0));
}

TEST (NativeNoteFxPerformanceArpBypassReleasesBothPaths)
{
    using namespace lynx::vfx;
    // The disabled state round-trips, legacy enabled bytes remain V1.
    auto s = defaultArpeggiator();
    const auto original = writeArpeggiator (s);
    CHECK (original[4] == 1 && parseArpeggiator (original)->enabled);
    s.basic.common.latch = true;
    vfxarp::Runner r (Kind::arpeggiator, writeArpeggiator (s));
    r.run (500, {{0, vfxarp::on (60)}, {100, vfxarp::off (60)}});
    CHECK (r.ons().size() == 1);
    s.enabled = false;
    auto bypass = writeArpeggiator (s);
    CHECK (bypass[4] == 2 && ! parseArpeggiator (bypass)->enabled);
    CHECK (r.p->configure (bypass));
    r.run (1000, {{700, vfxarp::on (67)}});
    CHECK (r.outs.size() == 3 && ! r.outs[1].on && r.outs[1].key == 60);
    CHECK (r.outs[2].on && r.outs[2].key == 67 && r.outs[2].sample == 700);
    // Turning it back on ends the direct note; old release is swallowed.
    s.enabled = true;
    CHECK (r.p->configure (writeArpeggiator (s)));
    r.run (1500, {{1200, vfxarp::off (67)}});
    CHECK (r.outs.size() == 4 && ! r.outs[3].on && r.outs[3].key == 67);
    r.run (6500, {{1500, vfxarp::on (64)}});
    CHECK (r.ons().back().key == 64);
    r.p->requestReleaseAll();
    r.run (13000);
    for (const auto& event : r.outs) CHECK (! event.on || event.sample < 6500);
}

TEST (NativeNoteFxPerformanceRangeBypassAndPanic)
{
    using namespace lynx::vfx;
    NoteRangeSettings s {60, 71, true};
    auto p = makeProcessor (Kind::noteRange, writeNoteRange (s));
    CHECK (p != nullptr);
    Transport t;
    EventList out;
    auto on = vfxarp::on (48);
    p->process (&on, 1, 128, t, out);
    CHECK (out.size() == 1 && out[0].voice.key == 60);
    s.enabled = false;
    const auto bytes = writeNoteRange (s);
    CHECK (bytes[4] == 2 && parseNoteRange (bytes) == s);
    CHECK (p->configure (bytes));
    out.clear();
    auto oldOff = vfxarp::off (48);
    p->process (&oldOff, 1, 128, t, out);
    CHECK (out.size() == 1 && out[0].type == Event::Type::off && out[0].voice.key == 60);
    out.clear();
    p->process (&on, 1, 128, t, out);
    CHECK (out.size() == 1 && out[0].voice.key == 48);
    p->requestReleaseAll();
    out.clear(); p->process (nullptr, 0, 128, t, out);
    CHECK (out.size() == 1 && out[0].type == Event::Type::off && out[0].voice.key == 48);
}

TEST (NativeNoteFxDashboardLayoutCompatibility)
{
    using namespace lynx::dashboard;
    const Pin arp { Kind::noteFxSwitch, "Bass", "NoteFX:node:9:3:Arp:Arp", 0, "Enabled" };
    const Pin chance { Kind::noteFxParam, "Drums", "NoteFX:channel:18", lynx::vfx::performance::probability, "Probability" };
    const Pin rate { Kind::noteFxParam, "Bass", "NoteFX:node:9:3:Arp:Arp", lynx::vfx::performance::rate, "Rate" };
    Layout l;
    CHECK (l.add (arp, 1) && l.add (chance, 1) && l.add (rate, 1));
    CHECK (l.setMacro (1, 0, {"Variation", {{chance, 200, 1000}}}));
    CHECK (! l.setMacro (1, 1, {"Invalid", {{arp, 0, 1000}}}));
    CHECK (! l.setMacro (1, 1, {"Invalid", {{rate, 0, 1000}}}));
    CHECK (l.setSnapshot (1, 0, {"Intro", {{arp, 1000}, {chance, 250}, {rate, 500}}}));
    CHECK (l.toText().starts_with ("LYNX-DASHBOARD 5\n"));
    Layout restored;
    CHECK (restored.fromText (l.toText()) && restored == l);
    CHECK (restored.fromText (l.withoutSnapshots().toText()));
    CHECK (! restored.fromText ("LYNX-DASHBOARD 4\n" + l.toText().substr (17)));
    Layout old;
    CHECK (old.fromText ("LYNX-DASHBOARD 1\n0 \"Mix\" \"device\" 0 \"Mix\"\n"));
    CHECK (old.toText().starts_with ("LYNX-DASHBOARD 1\n"));
}

TEST (NativeNoteFxDashboardResolvesAndRejectsStaleNodes)
{
    using namespace lynx;
    namespace db = lynx::dashboard::noteFx;
    namespace pf = lynx::vfx::performance;
    Song song;
    ChannelDef root;
    root.instrument = InstrumentKind::patcher;
    root.name = "Bass";
    PatchNode arp;
    arp.generator = true;
    arp.label = "My Arp";
    vfx::makeChannel (arp.channel, vfx::Kind::arpeggiator);
    PatchNode chance;
    chance.generator = true;
    chance.label = "My Chance";
    vfx::makeChannel (chance.channel, vfx::Kind::noteChance);
    root.patcher.nodes.push_back (arp);
    root.patcher.nodes.push_back (chance);
    song.channels.push_back (root);
    const auto a = db::address (song, 0, 1, pf::probability);
    CHECK (a && db::resolve (song, a->pin) == a);
    CHECK (db::set (song, *a, 0.99f) && std::abs (db::value (song, *a) - 0.99f) < 0.001f);
    // Reordering resolves by signature, not previous slot.
    std::swap (song.channels[0].patcher.nodes[0], song.channels[0].patcher.nodes[1]);
    CHECK (! db::stillValid (song, *a) && ! db::set (song, *a, 0.0f));
    const auto moved = db::resolve (song, a->pin);
    CHECK (moved && moved->node == 0 && moved->instance == a->instance);
    // An ambiguous duplicate cannot be pinned; a replaced instance cannot
    // be controlled by a captured callback.
    auto duplicate = song.channels[0].patcher.nodes[0];
    duplicate.channel.instance.renew();
    song.channels[0].patcher.nodes.push_back (duplicate);
    CHECK (! db::resolve (song, a->pin));
    song.channels[0].patcher.nodes.pop_back();
    song.channels[0].patcher.nodes[0].channel.instance.renew();
    CHECK (! db::stillValid (song, *moved));
    song.channels[0].name = "Changed";
    CHECK (! db::resolve (song, a->pin));
}
