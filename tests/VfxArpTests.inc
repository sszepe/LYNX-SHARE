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

TEST (vfx_unified_arp_state_modes_and_presets)
{
    using namespace lynx::vfx;
    auto s = defaultArpeggiator();
    CHECK (s.mode == ArpeggiatorSettings::standard);
    CHECK (s.basic.steps == 1 && s.basic.step[0].on);
    s.basic.common.rate = 5;
    s.basic.common.swing = 47;
    s.pattern.step[7] = { false, 12, 88, 90 };
    s.rhythm.layer[1] = { true, 11, 5, 2, 12, 80, 110, 75 };
    switchArpeggiatorMode (s, ArpeggiatorSettings::step);
    CHECK (s.pattern.common == s.basic.common);
    s.pattern.common.octaves = 3;
    switchArpeggiatorMode (s, ArpeggiatorSettings::euclidean);
    CHECK (s.rhythm.common == s.pattern.common);
    switchArpeggiatorMode (s, ArpeggiatorSettings::standard);
    CHECK (s.basic.common.octaves == 3 && s.basic.common.swing == 47);
    CHECK (! s.pattern.step[7].on && s.rhythm.layer[1].steps == 11);
    const auto bytes = writeArpeggiator (s);
    CHECK (parseArpeggiator (bytes) == s);
    for (std::size_t n = 0; n < bytes.size(); ++n)
        CHECK (! parseArpeggiator ({ bytes.begin(), bytes.begin() + (std::ptrdiff_t) n }));
    auto full = readState (writeState ({ Kind::arpeggiator, 7, bytes, 0 }));
    CHECK (full && full->kind == Kind::arpeggiator && full->port == 7 && full->fl == bytes);
    CHECK (kindOfFlName ("Arpeggiator") == Kind::arpeggiator);
    CHECK (kindOfFlName ("Step Arpeggiator") == Kind::stepArp);
    CHECK (kindOfFlName ("Euclidean Arpeggiator") == Kind::euclidArp);
    std::array<int, ArpeggiatorSettings::modeCount> counts {};
    for (const auto& p : builtInPresets (Kind::arpeggiator))
    {
        const auto preset = parseArpeggiator (p.fl);
        CHECK (preset.has_value());
        if (preset) ++counts[(std::size_t) preset->mode];
    }
    for (const auto n : counts) CHECK (n >= 4);
}

TEST (vfx_unified_arp_plays_each_mode_and_switches_held_notes)
{
    using namespace vfxarp;
    using namespace lynx::vfx;
    auto s = defaultArpeggiator();
    s.basic.step[0].gate = 200;
    Runner r (Kind::arpeggiator, writeArpeggiator (s));
    r.run (500, chord ({ 60, 64, 67 }));
    CHECK ((r.keys() == std::vector<int> { 60 }));
    CHECK (r.offCount() == 0);
    switchArpeggiatorMode (s, ArpeggiatorSettings::step);
    s.pattern.steps = 1;
    s.pattern.step[0] = { true, 12, 110, 50 };
    CHECK (r.p->configure (writeArpeggiator (s)));
    r.run (6500);
    CHECK (r.offCount() == 1);
    CHECK ((r.keys() == std::vector<int> { 60, 72 }));
    switchArpeggiatorMode (s, ArpeggiatorSettings::euclidean);
    s.rhythm.layer[0] = { true, 2, 2, 0, -12, 100, 0, 50 };
    s.rhythm.layer[1].on = s.rhythm.layer[2].on = false;
    CHECK (r.p->configure (writeArpeggiator (s)));
    r.run (12500);
    CHECK ((r.keys() == std::vector<int> { 60, 72, 48 }));
    r.run (20000, { { 13000, off (60) }, { 13000, off (64) }, { 13000, off (67) } });
    CHECK (r.offCount() == (int) r.ons().size() && ! r.p->busy());
}

TEST (vfx_unified_arp_coincident_layers_merge_same_colour_only)
{
    using namespace vfxarp;
    using namespace lynx::vfx;
    auto s = defaultArpeggiator();
    s.mode = ArpeggiatorSettings::euclidean;
    s.rhythm.common.direction = ArpCommon::chord;
    s.rhythm.layer[0] = { true, 1, 1, 0, 0, 100, 0, 25 };
    s.rhythm.layer[1] = { true, 1, 1, 0, 0, 100, 0, 50 };
    s.rhythm.layer[2].on = false;
    Runner r (Kind::arpeggiator, writeArpeggiator (s));
    r.run (4000, chord ({ 60 }));
    CHECK (r.ons().size() == 1 && r.offCount() == 1);
    CHECK (r.outs.back().sample == 3000);
    auto a = on (60), b = on (60);
    b.voice.colour = 1;
    b.id = inputId (60, 1);
    Runner two (Kind::arpeggiator, writeArpeggiator (s));
    two.run (4000, { { 0, a }, { 0, b } });
    CHECK (two.ons().size() == 2 && two.offCount() == 2);
}

TEST (vfx_note_range_state_and_exhaustive_mapping)
{
    using namespace lynx::vfx;
    using namespace vfxarp;
    CHECK (parseNoteRange (defaultState (Kind::noteRange)) == NoteRangeSettings {});
    CHECK ((! parseNoteRange (writeNoteRange ({ 60, 65, true }))));
    CHECK ((! parseNoteRange (writeNoteRange ({ 71, 60, false }))));
    CHECK ((! parseNoteRange (writeNoteRange ({ -1, 62, false }))));
    CHECK (parseNoteRange (writeNoteRange ({ 60, 60, false })).has_value());
    CHECK (kindOfFlName ("Note Range") == Kind::noteRange);
    for (const auto& p : builtInPresets (Kind::noteRange))
        CHECK (parseNoteRange (p.fl).has_value());
    for (const bool fold : { false, true })
        for (const int width : { 12, 24 })
            for (const int low : { 0, 47, 60, 128 - width })
            {
                const auto high = low + width - 1;
                auto p = makeProcessor (Kind::noteRange, writeNoteRange ({ low, high, fold }));
                Transport t;
                for (int k = 0; k < 128; ++k)
                {
                    const Event events[] { on (k, 0, 0.63f), off (k, 10) };
                    EventList out;
                    p->process (events, 2, 32, t, out);
                    const bool allow = fold || (k >= low && k <= high);
                    CHECK (out.size() == (allow ? 2 : 0));
                    if (allow && out.size() == 2)
                    {
                        CHECK (out[0].type == Event::Type::on && out[1].type == Event::Type::off);
                        CHECK (out[0].id == out[1].id && out[0].voice.key == out[1].voice.key);
                        CHECK (out[0].voice.key >= low && out[0].voice.key <= high);
                        CHECK ((out[0].voice.key - k) % 12 == 0);
                        if (k >= low && k <= high) CHECK (out[0].voice.key == k);
                        CHECK (out[0].voice.velocity == 0.63f);
                    }
                    CHECK (! p->busy());
                }
            }
}

TEST (vfx_note_range_collisions_expression_and_settings_change)
{
    using namespace lynx::vfx;
    using namespace vfxarp;
    auto p = makeProcessor (Kind::noteRange, writeNoteRange ({ 60, 71, true }));
    Transport t;
    EventList out;
    auto send = [&] (const Event& e) { p->process (&e, 1, 16, t, out); };
    auto a = on (48), b = on (72);
    a.voice.pan = 0.5f;
    a.voice.modX = 0.8f;
    a.voice.cents = 12.5f;
    send (a);
    send (b);
    CHECK (out.size() == 1 && out[0].voice.key == 60);
    CHECK (out[0].voice.pan == a.voice.pan && out[0].voice.modX == a.voice.modX && out[0].voice.cents == a.voice.cents);
    const int id = out[0].id;
    auto prop = b;
    prop.type = Event::Type::prop;
    prop.prop = Prop::pitch;
    prop.value = 25.0f;
    send (prop);
    CHECK (out.size() == 1); // non-owner cannot alter the merged voice
    send (off (48));
    CHECK (out.size() == 1); // the second folded input is still held
    send (prop);
    CHECK (out.size() == 2 && out[1].type == Event::Type::prop && out[1].voice.key == 60 && out[1].id == id);
    send (off (72));
    CHECK (out.size() == 3 && out[2].type == Event::Type::off && out[2].id == id);
    out.clear();
    send (a);
    auto c = on (60);
    c.voice.colour = 2;
    c.id = inputId (60, 2);
    send (c);
    CHECK (out.size() == 2 && out[0].id != out[1].id);
    CHECK (p->configure (writeNoteRange ({ 64, 75, true })));
    p->process (nullptr, 0, 16, t, out);
    CHECK (out.size() == 4 && out[2].type == Event::Type::off && out[3].type == Event::Type::off);
    send (off (48));
    c.type = Event::Type::off;
    send (c);
    CHECK (out.size() == 4 && ! p->busy()); // retired inputs do not emit a second off
    out.clear();
    send (on (48));
    CHECK (out.size() == 1 && out[0].voice.key == 72);
    p->releaseAll (out);
    CHECK (out.size() == 2 && out[1].type == Event::Type::off && ! p->busy());
    out.clear();
    send (programEvent (27));
    CHECK (out.size() == 1 && out[0].type == Event::Type::program && out[0].value == 27);
}

TEST (vfx_arp_late_short_gate_never_releases_before_attack)
{
    using namespace vfxarp;
    using namespace lynx::vfx;
    auto s = defaultArpeggiator();
    s.basic.step[0].gate = 5;
    Runner r (Kind::arpeggiator, writeArpeggiator (s));
    r.run (5000, chord ({ 60 }, 1000));
    CHECK (r.outs.size() == 2);
    CHECK (r.outs[0].on && ! r.outs[1].on);
    CHECK (r.outs[0].sample == 1000 && r.outs[1].sample == 1300);
}
