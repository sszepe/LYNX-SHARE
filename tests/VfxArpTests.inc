// LYNX's arpeggiators (core/Vfx.h, core/VfxArp.cpp): the Step Arpeggiator and the Euclidean Arpeggiator

#include "core/Vfx.h"

namespace vfxarp
{
using lynx::vfx::Event;

Event on (int key, int offset = 0, float velocity = 0.8f)
{
    Event e;
    e.type = Event::Type::on;
    e.offset = offset;
    e.voice.key = key;
    e.voice.velocity = velocity;
    e.id = lynx::vfx::inputId (key, 0);
    return e;
}

Event off (int key, int offset = 0)
{
    auto e = on (key, offset, 0.0f);
    e.type = Event::Type::off;
    return e;
}

struct Out
{
    bool on = true;
    int key = 0;
    long long sample = 0;
    float velocity = 0.0f;
};

// Runs the processor at 120 BPM, 48 kHz (a beat = 24000 samples, a 1/16 = 6000), in blocks of 500 samples from song
// position `fromSample`; `in` are (absolute sample, event) pairs. Returns what came out at absolute samples.
struct Runner
{
    std::unique_ptr<lynx::vfx::Processor> p;
    long long sample = 0;
    bool playing = true;
    std::vector<Out> outs;

    Runner (lynx::vfx::Kind kind, const std::vector<std::uint8_t>& state) : p (lynx::vfx::makeProcessor (kind, state)) {}

    void run (long long until, std::vector<std::pair<long long, Event>> in = {})
    {
        constexpr int block = 500;
        while (sample < until)
        {
            const auto n = (int) std::min<long long> (block, until - sample);
            std::vector<Event> events;
            for (auto& [at, e] : in)
                if (at >= sample && at < sample + n)
                {
                    auto copy = e;
                    copy.offset = (int) (at - sample);
                    events.push_back (copy);
                }
            lynx::vfx::Transport t;
            t.sampleRate = 48000.0;
            t.bpm = 120.0;
            t.ticks = (double) sample / 24000.0 * 960.0;
            t.playing = playing;
            lynx::vfx::EventList out;
            p->process (events.data(), (int) events.size(), n, t, out);
            out.sortByOffset();
            for (int k = 0; k < out.size(); ++k)
                if (out[k].type == Event::Type::on || out[k].type == Event::Type::off)
                    outs.push_back ({ out[k].type == Event::Type::on, out[k].voice.key, sample + out[k].offset, out[k].voice.velocity });
            sample += n;
        }
    }
    std::vector<Out> ons() const
    {
        std::vector<Out> v;
        for (const auto& o : outs)
            if (o.on)
                v.push_back (o);
        return v;
    }
    int offCount() const
    {
        int n = 0;
        for (const auto& o : outs)
            n += o.on ? 0 : 1;
        return n;
    }
    std::vector<int> keys() const
    {
        std::vector<int> v;
        for (const auto& o : ons())
            v.push_back (o.key);
        return v;
    }
};

std::vector<std::uint8_t> stepState (std::function<void (lynx::vfx::StepArpSettings&)> f)
{
    auto s = lynx::vfx::defaultStepArp();
    f (s);
    return lynx::vfx::writeStepArp (s);
}

std::vector<std::uint8_t> euclidState (std::function<void (lynx::vfx::EuclidArpSettings&)> f)
{
    auto s = lynx::vfx::defaultEuclidArp();
    f (s);
    return lynx::vfx::writeEuclidArp (s);
}

std::vector<std::pair<long long, Event>> chord (std::initializer_list<int> keys, long long at = 0)
{
    std::vector<std::pair<long long, Event>> v;
    for (const auto k : keys)
        v.push_back ({ at, on (k) });
    return v;
}
} // namespace vfxarp

TEST (vfx_arp_states_round_trip)
{
    using namespace lynx::vfx;
    auto step = defaultStepArp();
    step.common = { 5, ArpCommon::upDown, 3, 40, true, ArpCommon::fromPlayed };
    step.steps = 12;
    step.step[3] = { false, -7, 33, 150 };
    CHECK (parseStepArp (writeStepArp (step)) == step);
    auto euclid = defaultEuclidArp();
    euclid.common.direction = ArpCommon::chord;
    euclid.layer[2] = { true, 13, 5, 4, 19, 64, 127, 180 };
    CHECK (parseEuclidArp (writeEuclidArp (euclid)) == euclid);
    // each reads only its own; a broken state is refused (the processor then plays the default)
    CHECK (! parseStepArp (writeEuclidArp (euclid)));
    CHECK (! parseEuclidArp (writeStepArp (step)));
    auto cut = writeStepArp (step);
    cut.resize (cut.size() - 3);
    CHECK (! parseStepArp (cut));
    CHECK (parseStepArp (defaultState (Kind::stepArp)) == defaultStepArp());
    CHECK (parseEuclidArp (defaultState (Kind::euclidArp)) == defaultEuclidArp());
    // values out of range come back in range
    auto wild = defaultEuclidArp();
    wild.layer[0].steps = 99, wild.layer[0].pulses = 99, wild.layer[0].rotation = -5;
    const auto back = parseEuclidArp (writeEuclidArp (wild));
    CHECK (back && back->layer[0].steps == 32 && back->layer[0].pulses == 32 && back->layer[0].rotation == 0);
    // the presets are all readable, and named
    for (const auto kind : { Kind::stepArp, Kind::euclidArp })
    {
        const auto presets = builtInPresets (kind);
        CHECK (presets.size() >= 6);
        for (const auto& p : presets)
            CHECK (! p.name.empty() && (kind == Kind::stepArp ? parseStepArp (p.fl).has_value() : parseEuclidArp (p.fl).has_value()));
    }
    CHECK (std::string (flName (Kind::stepArp)) == "Step Arpeggiator" && kindOfFlName ("Euclidean Arpeggiator") == Kind::euclidArp);
}

TEST (vfx_arp_euclidean_rhythms)
{
    using lynx::vfx::euclidHit;
    auto pattern = [] (int n, int k, int r) {
        std::string s;
        for (int i = 0; i < n; ++i)
            s += euclidHit (n, k, r, i) ? 'x' : '.';
        return s;
    };
    CHECK (pattern (8, 3, 0) == "x..x..x.");     // tresillo
    CHECK (pattern (8, 5, 0) == "x.x.xx.x");
    CHECK (pattern (8, 5, 2) == "x.xx.xx.");     // cinquillo
    CHECK (pattern (16, 4, 0) == "x...x...x...x...");
    CHECK (pattern (8, 3, 1) == "..x..x.x");     // one step later
    CHECK (pattern (4, 0, 0) == "....");
    CHECK (pattern (4, 9, 0) == "xxxx");
    for (int n = 1; n <= 32; ++n)
        for (int k = 0; k <= n; ++k)
        {
            const auto p = pattern (n, k, 0);
            CHECK ((int) std::count (p.begin(), p.end(), 'x') == k);
            // evenly spread: the gaps between hits differ by one step at most
            std::vector<int> hits;
            for (int i = 0; i < n; ++i)
                if (p[(std::size_t) i] == 'x')
                    hits.push_back (i);
            if (hits.size() >= 2)
            {
                int lo = 1 << 20, hi = 0;
                for (std::size_t h = 0; h < hits.size(); ++h)
                {
                    const auto gap = (h + 1 < hits.size() ? hits[h + 1] : hits[0] + n) - hits[h];
                    lo = std::min (lo, gap), hi = std::max (hi, gap);
                }
                CHECK (hi - lo <= 1);
            }
        }
}

TEST (vfx_step_arp_plays_the_held_notes_on_the_song_grid)
{
    using namespace vfxarp;
    using namespace lynx::vfx;
    Runner r (Kind::stepArp, stepState ([] (StepArpSettings& s) {
        for (auto& st : s.step)
            st = { true, 0, 100, 50 };
    }));
    r.run (6000 * 8, chord ({ 64, 60, 67 }));
    const auto ons = r.ons();
    CHECK ((r.keys() == std::vector<int> { 60, 64, 67, 60, 64, 67, 60, 64 }));
    for (std::size_t i = 0; i < ons.size(); ++i)
        CHECK (ons[i].sample == (long long) i * 6000 && std::abs (ons[i].velocity - 100.0f / 128.0f) < 1e-4f);
    // each note lasts half a step
    CHECK (r.outs.size() >= 2 && ! r.outs[1].on && r.outs[1].key == 60 && r.outs[1].sample == 3000);
    // the keys are let go: the arpeggio stops, what sounds ends
    r.run (6000 * 9, { { 6000 * 8, off (60) }, { 6000 * 8, off (64) }, { 6000 * 8, off (67) } });
    CHECK (r.offCount() == (int) r.ons().size());
    CHECK (! r.p->busy());
}

TEST (vfx_step_arp_steps_rest_transpose_and_set_the_velocity)
{
    using namespace vfxarp;
    using namespace lynx::vfx;
    Runner r (Kind::stepArp, stepState ([] (StepArpSettings& s) {
        s.steps = 4;
        s.step[0] = { true, 0, 120, 50 };
        s.step[1] = { false, 0, 100, 50 }; // a rest: the sequence does not move on
        s.step[2] = { true, 12, 64, 50 };
        s.step[3] = { true, 0, 100, 200 }; // legato: two steps long
    }));
    r.run (6000 * 8, chord ({ 60, 62 }));
    CHECK ((r.keys() == std::vector<int> { 60, 74, 60, 62, 72, 62 }));
    const auto ons = r.ons();
    CHECK (ons.size() == 6 && ons[0].sample == 0 && ons[1].sample == 12000 && ons[2].sample == 18000 && ons[3].sample == 24000);
    CHECK (ons.size() == 6 && std::abs (ons[0].velocity - 120.0f / 128.0f) < 1e-4f && std::abs (ons[1].velocity - 0.5f) < 1e-4f);
    // the legato note (step 4) lasts two steps: it still sounds while the next one plays
    bool legato = false;
    for (const auto& o : r.outs)
        legato = legato || (! o.on && o.key == 60 && o.sample == 18000 + 12000);
    CHECK (legato);
    // the played velocity, when asked
    Runner played (Kind::stepArp, stepState ([] (StepArpSettings& s) { s.common.velocityMode = ArpCommon::fromPlayed; }));
    played.run (6000, { { 0, on (60, 0, 0.3f) } });
    CHECK (played.ons().size() == 1 && std::abs (played.ons()[0].velocity - 0.3f) < 1e-6f);
}

TEST (vfx_step_arp_directions_and_octaves)
{
    using namespace vfxarp;
    using namespace lynx::vfx;
    auto keysFor = [] (int direction, int octaves, int steps) {
        Runner r (Kind::stepArp, stepState ([&] (StepArpSettings& s) {
            s.common.direction = direction;
            s.common.octaves = octaves;
        }));
        r.run (6000LL * steps, chord ({ 60, 64, 67 }));
        return r.keys();
    };
    CHECK ((keysFor (ArpCommon::down, 1, 4) == std::vector<int> { 67, 64, 60, 67 }));
    CHECK ((keysFor (ArpCommon::upDown, 1, 6) == std::vector<int> { 60, 64, 67, 64, 60, 64 }));
    CHECK ((keysFor (ArpCommon::downUp, 1, 6) == std::vector<int> { 67, 64, 60, 64, 67, 64 }));
    CHECK ((keysFor (ArpCommon::up, 2, 7) == std::vector<int> { 60, 64, 67, 72, 76, 79, 60 }));
    // as played: the order the keys came in
    Runner asPlayed (Kind::stepArp, stepState ([] (StepArpSettings& s) { s.common.direction = ArpCommon::asPlayed; }));
    asPlayed.run (6000 * 3, { { 0, on (67) }, { 10, on (60) }, { 20, on (64) } });
    CHECK ((asPlayed.keys() == std::vector<int> { 67, 60, 64 }));
    // chord: every held note at once, the next octave each step
    const auto c = keysFor (ArpCommon::chord, 2, 2);
    CHECK (c.size() == 6 && std::count (c.begin(), c.end(), 72) == 1 && std::count (c.begin(), c.end(), 60) == 1);
    // random: only held notes, in range
    for (const auto k : keysFor (ArpCommon::random, 2, 32))
        CHECK (k == 60 || k == 64 || k == 67 || k == 72 || k == 76 || k == 79);
}

TEST (vfx_step_arp_swing_late_notes_and_latch)
{
    using namespace vfxarp;
    using namespace lynx::vfx;
    // swing 50 %: the odd steps start a quarter of a step late
    Runner swing (Kind::stepArp, stepState ([] (StepArpSettings& s) { s.common.swing = 50; }));
    swing.run (6000 * 4, chord ({ 60 }));
    const auto sw = swing.ons();
    CHECK (sw.size() == 4 && sw[0].sample == 0 && sw[1].sample == 6000 + 1500 && sw[2].sample == 12000 && sw[3].sample == 18000 + 1500);
    // a chord a little late on a step still plays it; one late by more than a quarter waits for the next step
    Runner late (Kind::stepArp, defaultState (Kind::stepArp));
    late.run (6000, chord ({ 60 }, 1000));
    CHECK (late.ons().size() == 1 && late.ons()[0].sample == 1000);
    Runner later (Kind::stepArp, defaultState (Kind::stepArp));
    later.run (6000 * 2, chord ({ 60 }, 2000));
    CHECK (later.ons().size() == 1 && later.ons()[0].sample == 6000);
    // latch: the arpeggio goes on after the keys are let go; the next chord replaces it
    Runner latch (Kind::stepArp, stepState ([] (StepArpSettings& s) { s.common.latch = true; }));
    latch.run (6000 * 4, { { 0, on (60) }, { 0, on (64) }, { 100, off (60) }, { 100, off (64) } });
    CHECK ((latch.keys() == std::vector<int> { 60, 64, 60, 64 }));
    latch.run (6000 * 7, { { 6000 * 4, on (70) }, { 6000 * 4 + 100, off (70) } });
    CHECK ((latch.keys() == std::vector<int> { 60, 64, 60, 64, 70, 70, 70 }));
    CHECK (latch.p->busy());
    // latch switched off: the released notes stop
    latch.p->configure (defaultState (Kind::stepArp));
    latch.run (6000 * 9);
    CHECK (latch.keys().size() == 7 && ! latch.p->busy());
}

TEST (vfx_step_arp_free_runs_while_stopped_and_ends_its_notes)
{
    using namespace vfxarp;
    using namespace lynx::vfx;
    Runner r (Kind::stepArp, defaultState (Kind::stepArp));
    r.playing = false;
    r.sample = 123456; // (the song position does not matter while stopped)
    r.run (123456 + 6000 * 3, chord ({ 60, 67 }, 123456 + 777));
    const auto ons = r.ons();
    CHECK (ons.size() == 3 && ons[0].sample == 123456 + 777 && ons[1].sample == 123456 + 777 + 6000);
    // releaseAll ends everything (nothing hangs)
    EventList out;
    r.p->releaseAll (out);
    int offs = r.offCount();
    for (int k = 0; k < out.size(); ++k)
        offs += out[k].type == Event::Type::off ? 1 : 0;
    CHECK (offs == (int) ons.size() && ! r.p->busy());
    // the song stops while it plays: its notes end, the arpeggio stops
    Runner s (Kind::stepArp, stepState ([] (StepArpSettings& st) { st.step[0].gate = 200; }));
    s.run (1000, chord ({ 60 }));
    s.playing = false;
    s.run (2000);
    CHECK (s.ons().size() == 1 && s.offCount() == 1 && ! s.p->busy());
}

TEST (vfx_euclid_arp_plays_its_rhythms)
{
    using namespace vfxarp;
    using namespace lynx::vfx;
    // tresillo (3 in 8), the first step accented
    Runner r (Kind::euclidArp, defaultState (Kind::euclidArp));
    r.run (6000 * 16, chord ({ 60, 64, 67 }));
    const auto ons = r.ons();
    std::vector<long long> at;
    for (const auto& o : ons)
        at.push_back (o.sample / 6000);
    CHECK ((at == std::vector<long long> { 0, 3, 6, 8, 11, 14 }));
    CHECK ((r.keys() == std::vector<int> { 60, 64, 67, 60, 64, 67 }));
    CHECK (ons.size() == 6 && std::abs (ons[0].velocity - 115.0f / 128.0f) < 1e-4f && std::abs (ons[1].velocity - 100.0f / 128.0f) < 1e-4f);
    // two layers: each walks the notes on its own
    Runner two (Kind::euclidArp, euclidState ([] (EuclidArpSettings& s) {
        s.layer[0] = { true, 4, 1, 0, 0, 100, 0, 50 };  // every 4th step
        s.layer[1] = { true, 3, 1, 0, 12, 100, 0, 50 }; // every 3rd, an octave up
        s.layer[2].on = false;
    }));
    two.run (6000 * 12, chord ({ 60, 62 }));
    std::vector<std::pair<long long, int>> got;
    for (const auto& o : two.ons())
        got.push_back ({ o.sample / 6000, o.key });
    std::sort (got.begin(), got.end());
    CHECK ((got == std::vector<std::pair<long long, int>> { { 0, 60 }, { 0, 72 }, { 3, 74 }, { 4, 62 }, { 6, 72 }, { 8, 60 }, { 9, 74 } }));
    // no pulses: silence
    Runner none (Kind::euclidArp, euclidState ([] (EuclidArpSettings& s) { s.layer[0].pulses = 0; }));
    none.run (6000 * 8, chord ({ 60 }));
    CHECK (none.ons().empty());
}
