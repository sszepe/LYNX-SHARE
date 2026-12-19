// Note FX V3: test the actual native VFX scheduler with different block sizes,
// tempo changes, delayed expression, collision lifetimes and event overload.
#include "core/Vfx.h"

namespace vfxtiming
{
using namespace lynx::vfx;
using vfxarp::on;
using vfxarp::off;
using Input = std::pair<long long, Event>;
struct Output
{
    long long at = 0;
    Event e;
};

struct Runner
{
    std::unique_ptr<Processor> p;
    long long sample = 0;
    double tick = 0;
    int block = 17;
    double bpm = 120;
    bool playing = true;
    ProjectScale projectScale;
    std::vector<Output> out;

    Runner (Kind k, const NoteTimingSettings& s, int blockSize = 17)
        : p (makeProcessor (k, writeNoteTiming (k, s))), block (blockSize) {}

    void run (long long until, const std::vector<Input>& events = {})
    {
        while (sample < until)
        {
            const auto n = (int) std::min<long long> (block, until - sample);
            std::vector<Event> in;
            for (const auto& [at, e] : events)
                if (at >= sample && at < sample + n)
                {
                    auto ev = e;
                    ev.offset = (int) (at - sample);
                    in.push_back (ev);
                }
            std::stable_sort (in.begin(), in.end(), [] (const Event& a, const Event& b) {
                if (a.offset != b.offset) return a.offset < b.offset;
                return a.type == Event::Type::off && b.type != Event::Type::off;
            });
            Transport t;
            t.sampleRate = 1000;
            t.bpm = bpm;
            t.ticks = tick;
            t.playing = playing;
            t.projectScale = projectScale;
            EventList result;
            p->process (in.empty() ? nullptr : in.data(), (int) in.size(), n, t, result);
            // The scheduler must deliver ordered output, with releases before
            // attacks at shared boundaries (as required by Patcher's sorting).
            for (int i = 0; i < result.size(); ++i)
            {
                const auto& e = result[i];
                CHECK (e.offset >= 0 && e.offset < n);
                if (i > 0) CHECK (result[i - 1].offset <= e.offset);
                out.push_back ({ sample + e.offset, e });
            }
            sample += n;
            if (playing) tick += n * bpm / 60.0 * 960.0 / 1000.0;
        }
    }

    std::vector<long long> times (Event::Type type) const
    {
        std::vector<long long> result;
        for (const auto& o : out) if (o.e.type == type) result.push_back (o.at);
        return result;
    }

    void panic()
    {
        EventList result;
        p->releaseAll (result);
        for (int i = 0; i < result.size(); ++i) out.push_back ({ sample, result[i] });
    }

    bool balanced() const
    {
        std::array<int, 2049> sounding {};
        for (const auto& o : out)
        {
            const auto& e = o.e;
            if (e.type == Event::Type::program) continue;
            if (e.id <= 0 || e.id > 2048) return false;
            auto& count = sounding[(std::size_t) e.id];
            if (e.type == Event::Type::on)
            {
                if (count != 0) return false;
                ++count;
            }
            else if (e.type == Event::Type::off)
            {
                if (count != 1) return false;
                --count;
            }
            else if (e.type == Event::Type::prop && count != 1)
                return false;
        }
        return std::all_of (sounding.begin(), sounding.end(), [] (int n) { return n == 0; });
    }
};

NoteTimingSettings freeTime (Kind k, int ms)
{
    auto s = defaultNoteTiming (k);
    s.unit = NoteTimingSettings::milliseconds;
    s.timeMs = ms;
    return s;
}
Event coloured (Event e, int colour, int source = 0)
{
    e.voice.colour = colour;
    e.id = inputId (e.voice.key, colour) + source * 4096;
    return e;
}
bool same (const std::vector<Output>& a, const std::vector<Output>& b)
{
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i].at != b[i].at || a[i].e.type != b[i].e.type || a[i].e.id != b[i].e.id
            || a[i].e.voice.key != b[i].e.voice.key || a[i].e.voice.velocity != b[i].e.voice.velocity)
            return false;
    return true;
}
} // namespace vfxtiming

TEST (vfx_timing_v3_serialization_and_presets)
{
    using namespace lynx::vfx;
    CHECK ((int) Kind::pitchMap == 13 && (int) Kind::noteLength == 14);
    CHECK (kindOfFlName ("Note Length") == Kind::noteLength);
    CHECK (kindOfFlName ("Note Repeat") == Kind::noteRepeat);
    CHECK (kindOfFlName ("Note Delay") == Kind::noteDelay);
    CHECK (kindOfFlName ("Humanize") == Kind::humanize);
    CHECK (kindOfFlName ("Note Chance") == Kind::noteChance);
    for (const auto k : { Kind::noteLength, Kind::noteRepeat, Kind::noteDelay, Kind::humanize, Kind::noteChance })
    {
        const auto def = defaultNoteTiming (k);
        CHECK (parseNoteTiming (k, defaultState (k)) == def);
        auto s = def;
        s.enabled = false;
        s.timeMs = 1234;
        s.division = 8;
        s.seed = 1234;
        s.jitterMs = 89;
        s.repeats = 31;
        s.probability = 37;
        const auto bytes = writeNoteTiming (k, s);
        CHECK (parseNoteTiming (k, bytes) == s);
        for (std::size_t n = 0; n < bytes.size(); ++n)
            CHECK (! parseNoteTiming (k, { bytes.begin(), bytes.begin() + (std::ptrdiff_t) n }));
        auto trailing = bytes;
        trailing.push_back (0);
        CHECK (! parseNoteTiming (k, trailing));
        CHECK (! parseNoteTiming (Kind::noteRange, bytes));
        const auto other = k == Kind::noteDelay ? Kind::noteLength : Kind::noteDelay;
        CHECK (! parseNoteTiming (other, bytes));
        auto invalid = s;
        invalid.seed = 0;
        CHECK (! parseNoteTiming (k, writeNoteTiming (k, invalid)));
        invalid = s;
        invalid.gate = 0;
        CHECK (! parseNoteTiming (k, writeNoteTiming (k, invalid)));
        invalid = s;
        invalid.probability = 101;
        CHECK (! parseNoteTiming (k, writeNoteTiming (k, invalid)));
        invalid = s;
        invalid.division = arpRateCount;
        CHECK (! parseNoteTiming (k, writeNoteTiming (k, invalid)));
        auto p = makeProcessor (k, {});
        CHECK (p && p->kind() == k);
        CHECK (! p->configure (trailing));
        const auto presets = builtInPresets (k);
        CHECK (presets.size() >= 5);
        for (const auto& preset : presets) CHECK (parseNoteTiming (k, preset.fl).has_value());
        const auto wrapper = readState (writeState ({ k, 4, bytes, 0 }));
        CHECK (wrapper && wrapper->kind == k && wrapper->port == 4 && wrapper->fl == bytes);
    }
}

TEST (vfx_note_length_fixed_maximum_and_minimum)
{
    using namespace lynx::vfx;
    using namespace vfxtiming;
    auto s = freeTime (Kind::noteLength, 100);
    s.lengthMode = NoteTimingSettings::fixed;
    auto release = off (60);
    release.voice.release = 0.8f;
    Runner a (Kind::noteLength, s);
    a.run (200, { { 0, on (60) }, { 20, release } });
    CHECK ((a.times (Event::Type::on) == std::vector<long long> { 0 }));
    CHECK ((a.times (Event::Type::off) == std::vector<long long> { 100 }));
    CHECK (a.out.back().e.voice.release == 0.8f && a.balanced() && ! a.p->busy());
    s.lengthMode = NoteTimingSettings::maximum;
    Runner b (Kind::noteLength, s);
    b.run (500, { { 0, on (60) }, { 20, off (60) }, { 200, on (61) }, { 400, off (61) } });
    CHECK ((b.times (Event::Type::off) == std::vector<long long> { 20, 300 }));
    CHECK (b.balanced() && ! b.p->busy());
    s.lengthMode = NoteTimingSettings::minimum;
    Runner c (Kind::noteLength, s);
    c.run (500, { { 0, on (60) }, { 20, off (60) }, { 200, on (61) }, { 400, off (61) } });
    CHECK ((c.times (Event::Type::off) == std::vector<long long> { 100, 400 }));
    CHECK (c.balanced() && ! c.p->busy());
}

TEST (vfx_note_length_tempo_changes_and_zero_gate)
{
    using namespace lynx::vfx;
    using namespace vfxtiming;
    auto s = defaultNoteTiming (Kind::noteLength);
    s.unit = NoteTimingSettings::tempoSync;
    s.division = 3; // quarter note
    s.lengthMode = NoteTimingSettings::fixed;
    Runner r (Kind::noteLength, s, 71);
    r.run (250, { { 0, on (60) }, { 10, off (60) } });
    r.bpm = 60;
    r.run (900);
    CHECK ((r.times (Event::Type::off) == std::vector<long long> { 750 }));
    CHECK (r.balanced());
    s.unit = NoteTimingSettings::milliseconds;
    s.timeMs = 0;
    Runner shortGate (Kind::noteLength, s, 4);
    shortGate.run (10, { { 0, on (60) }, { 2, off (60) } });
    CHECK ((shortGate.times (Event::Type::on) == std::vector<long long> { 0 }));
    CHECK ((shortGate.times (Event::Type::off) == std::vector<long long> { 1 }));
    CHECK (shortGate.balanced());
}

TEST (vfx_note_repeat_gate_count_and_release_boundary)
{
    using namespace lynx::vfx;
    using namespace vfxtiming;
    auto s = defaultNoteTiming (Kind::noteRepeat);
    s.division = 7; // 1/16 at 120 BPM = 125 samples
    s.gate = 50;
    s.repeats = 3;
    Runner a (Kind::noteRepeat, s, 19);
    a.run (650, { { 0, on (60) }, { 600, off (60) } });
    CHECK ((a.times (Event::Type::on) == std::vector<long long> { 0, 125, 250 }));
    CHECK ((a.times (Event::Type::off) == std::vector<long long> { 63, 188, 313 }));
    CHECK (a.balanced() && ! a.p->busy());
    s.repeats = 0;
    s.gate = 100;
    Runner b (Kind::noteRepeat, s);
    b.run (400, { { 0, on (60) }, { 250, off (60) } });
    CHECK ((b.times (Event::Type::on) == std::vector<long long> { 0, 125 }));
    CHECK ((b.times (Event::Type::off) == std::vector<long long> { 125, 250 }));
    CHECK (b.balanced() && ! b.p->busy());
    s.gate = 50;
    Runner c (Kind::noteRepeat, s);
    c.run (400, { { 0, on (60) }, { 35, off (60) } });
    CHECK ((c.times (Event::Type::off) == std::vector<long long> { 35 }));
    CHECK (c.balanced());
}

TEST (vfx_note_repeat_tempo_change_and_properties_between_pulses)
{
    using namespace lynx::vfx;
    using namespace vfxtiming;
    auto s = defaultNoteTiming (Kind::noteRepeat);
    s.division = 7;
    s.gate = 30;
    auto property = on (60);
    property.type = Event::Type::prop;
    property.prop = Prop::pitch;
    property.value = 42.0f;
    Runner r (Kind::noteRepeat, s);
    r.run (50, { { 0, on (60) }, { 45, property } });
    r.bpm = 60;
    r.run (400, { { 240, off (60) } });
    CHECK ((r.times (Event::Type::on) == std::vector<long long> { 0, 200 }));
    CHECK ((r.times (Event::Type::off) == std::vector<long long> { 38, 240 }));
    CHECK (r.times (Event::Type::prop).empty()); // changed between gates; applies to next attack
    for (const auto& o : r.out)
        if (o.at == 200 && o.e.type == Event::Type::on) CHECK (o.e.voice.cents == 42.0f);
    CHECK (r.balanced());
}

TEST (vfx_note_delay_preserves_duration_expression_and_reused_input_ids)
{
    using namespace lynx::vfx;
    using namespace vfxtiming;
    auto s = freeTime (Kind::noteDelay, 40);
    auto attack = on (60);
    attack.voice.pan = 0.7f;
    attack.voice.modY = 0.8f;
    attack.voice.cents = 1.5f;
    auto property = attack;
    property.type = Event::Type::prop;
    property.prop = Prop::pitch;
    property.value = 25.0f;
    Runner r (Kind::noteDelay, s, 7);
    r.run (120, { { 0, attack }, { 5, property }, { 10, off (60) }, { 20, on (60) }, { 30, off (60) } });
    CHECK ((r.times (Event::Type::on) == std::vector<long long> { 40, 60 }));
    CHECK ((r.times (Event::Type::prop) == std::vector<long long> { 45 }));
    CHECK ((r.times (Event::Type::off) == std::vector<long long> { 50, 70 }));
    CHECK (r.out[0].e.voice.pan == 0.7f && r.out[0].e.voice.modY == 0.8f && r.out[0].e.voice.cents == 1.5f);
    CHECK (r.out[1].e.prop == Prop::pitch && r.out[1].e.value == 25.0f);
    CHECK (r.balanced() && ! r.p->busy());
}

TEST (vfx_note_delay_tempo_sync_and_merged_unisons)
{
    using namespace lynx::vfx;
    using namespace vfxtiming;
    auto s = defaultNoteTiming (Kind::noteDelay);
    s.division = 7;
    Runner tempo (Kind::noteDelay, s);
    tempo.run (100, { { 0, on (60) }, { 50, off (60) } });
    tempo.bpm = 60;
    tempo.run (300);
    CHECK ((tempo.times (Event::Type::on) == std::vector<long long> { 150 }));
    CHECK ((tempo.times (Event::Type::off) == std::vector<long long> { 250 }));
    CHECK (tempo.balanced());
    s = freeTime (Kind::noteDelay, 100);
    Runner merged (Kind::noteDelay, s);
    merged.run (250, {
        { 0, coloured (on (60), 0, 1) }, { 0, coloured (on (60), 1, 1) },
        { 25, coloured (on (60), 0, 2) }, { 25, coloured (off (60), 1, 1) },
        { 50, coloured (off (60), 0, 1) }, { 75, coloured (off (60), 0, 2) } });
    CHECK ((merged.times (Event::Type::on) == std::vector<long long> { 100, 100 }));
    CHECK ((merged.times (Event::Type::off) == std::vector<long long> { 125, 175 }));
    CHECK (merged.balanced() && ! merged.p->busy());
}

TEST (vfx_humanize_reproducibility_bounds_and_note_duration)
{
    using namespace lynx::vfx;
    using namespace vfxtiming;
    auto s = defaultNoteTiming (Kind::humanize);
    s.jitterMs = 50;
    s.velocityJitter = 25;
    s.seed = 123;
    std::vector<Input> events;
    for (int i = 0; i < 24; ++i)
    {
        events.push_back ({ i * 100, on (40 + i, 0, 0.6f) });
        events.push_back ({ i * 100 + 30, off (40 + i) });
    }
    Runner a (Kind::humanize, s, 7), b (Kind::humanize, s, 113);
    a.run (2500, events);
    b.run (2500, events);
    CHECK (same (a.out, b.out));
    CHECK (a.out.size() == 48 && a.balanced() && ! a.p->busy());
    for (std::size_t i = 0; i + 1 < a.out.size(); i += 2)
    {
        const auto& attack = a.out[i];
        const auto& release = a.out[i + 1];
        const auto inputTime = (long long) (attack.e.voice.key - 40) * 100;
        CHECK (attack.at >= inputTime && attack.at <= inputTime + 50);
        CHECK (release.at - attack.at == 30);
        CHECK (attack.e.voice.velocity >= 0.45f - 1e-6f && attack.e.voice.velocity <= 0.75f + 1e-6f);
    }
    s.seed = 321;
    Runner other (Kind::humanize, s);
    other.run (2500, events);
    CHECK (! same (other.out, a.out));
    CHECK (other.balanced());
}

TEST (vfx_note_chance_extremes_seed_and_block_partition)
{
    using namespace lynx::vfx;
    using namespace vfxtiming;
    auto s = defaultNoteTiming (Kind::noteChance);
    std::vector<Input> events;
    for (int i = 0; i < 100; ++i)
    {
        events.push_back ({ i * 5, on (60 + i % 12) });
        events.push_back ({ i * 5 + 2, off (60 + i % 12) });
    }
    s.probability = 0;
    Runner none (Kind::noteChance, s);
    none.run (600, events);
    CHECK (none.out.empty() && ! none.p->busy());
    s.probability = 100;
    Runner all (Kind::noteChance, s);
    all.run (600, events);
    CHECK (all.out.size() == 200 && all.balanced());
    s.probability = 50;
    s.seed = 567;
    Runner a (Kind::noteChance, s, 3), b (Kind::noteChance, s, 97);
    a.run (600, events);
    b.run (600, events);
    CHECK (same (a.out, b.out));
    CHECK (a.out.size() > 0 && a.out.size() < 200 && a.balanced());
    s.seed = 568;
    Runner other (Kind::noteChance, s);
    other.run (600, events);
    CHECK (! same (other.out, a.out) && other.balanced());
}

TEST (vfx_timing_seek_stop_panic_and_bypass_retire_pending_notes)
{
    using namespace lynx::vfx;
    using namespace vfxtiming;
    auto s = freeTime (Kind::noteDelay, 100);
    Runner delay (Kind::noteDelay, s);
    delay.run (50, { { 0, on (60) } });
    CHECK (delay.p->busy() && delay.out.empty());
    delay.tick = 10000; // forward seek, while playing
    delay.run (200, { { 80, off (60) } });
    CHECK (delay.out.empty() && ! delay.p->busy());
    delay.run (250, { { 220, on (61) } });
    delay.panic();
    delay.run (500, { { 400, off (61) } });
    CHECK (delay.out.empty() && ! delay.p->busy());

    s = defaultNoteTiming (Kind::noteRepeat);
    s.gate = 100;
    Runner repeat (Kind::noteRepeat, s);
    repeat.run (40, { { 0, on (60) } });
    repeat.playing = false;
    repeat.run (300);
    CHECK ((repeat.times (Event::Type::on) == std::vector<long long> { 0 }));
    CHECK ((repeat.times (Event::Type::off) == std::vector<long long> { 40 }));
    CHECK (repeat.balanced() && ! repeat.p->busy());
    repeat.run (340, { { 310, on (62) } }); // stopped live free-run
    s.enabled = false;
    CHECK (repeat.p->configure (writeNoteTiming (Kind::noteRepeat, s)));
    repeat.run (400, { { 350, off (62) }, { 360, on (63) } });
    CHECK ((repeat.times (Event::Type::on) == std::vector<long long> { 0, 310, 360 }));
    CHECK ((repeat.times (Event::Type::off) == std::vector<long long> { 40, 340 }));
    s.gate = 37; // inactive controls must not interrupt dry identity mapping
    CHECK (repeat.p->configure (writeNoteTiming (Kind::noteRepeat, s)));
    repeat.run (500, { { 450, off (63) } });
    CHECK ((repeat.times (Event::Type::off) == std::vector<long long> { 40, 340, 450 }));
    CHECK (repeat.balanced() && ! repeat.p->busy());
}

TEST (vfx_timing_event_capacity_prioritizes_note_releases)
{
    using namespace lynx::vfx;
    using namespace vfxtiming;
    auto s = defaultNoteTiming (Kind::noteRepeat);
    s.division = 9;
    s.gate = 100;
    Runner r (Kind::noteRepeat, s, 1000);
    r.bpm = 1000;
    std::vector<Input> input;
    for (int k = 20; k < 52; ++k)
    {
        input.push_back ({ 0, on (k) });
        input.push_back ({ 1000, off (k) });
    }
    r.run (1000, input);
    CHECK (r.out.size() <= EventList::capacity && r.out.size() > 900);
    r.run (1100, input);
    CHECK (r.balanced() && ! r.p->busy());
}

TEST (vfx_timing_repeat_delay_range_chain)
{
    using namespace lynx::vfx;
    using namespace vfxtiming;
    auto repeat = defaultNoteTiming (Kind::noteRepeat);
    repeat.repeats = 3;
    repeat.gate = 50;
    std::array<std::unique_ptr<Processor>, 3> chain;
    chain[0] = makeProcessor (Kind::noteRepeat, writeNoteTiming (Kind::noteRepeat, repeat));
    chain[1] = makeProcessor (Kind::noteDelay, writeNoteTiming (Kind::noteDelay, freeTime (Kind::noteDelay, 40)));
    chain[2] = makeProcessor (Kind::noteRange, writeNoteRange ({ 60, 71, true }));
    std::vector<Output> result;
    auto attack = coloured (on (48, 0, 0.66f), 3);
    auto expression = attack;
    expression.type = Event::Type::prop;
    expression.prop = Prop::modY;
    expression.value = 0.9f;
    const auto release = coloured (off (48), 3);
    const std::vector<Input> input { { 0, attack }, { 20, expression }, { 400, release } };
    for (int sample = 0; sample < 500; sample += 13)
    {
        const auto n = std::min (13, 500 - sample);
        Transport t;
        t.sampleRate = 1000;
        t.bpm = 120;
        t.ticks = sample * 1.92;
        t.playing = true;
        EventList a, b;
        for (const auto& [at, event] : input)
            if (at >= sample && at < sample + n)
            {
                auto e = event;
                e.offset = (int) at - sample;
                a.add (e);
            }
        for (auto& p : chain)
        {
            b.clear();
            a.sortByOffset();
            p->process (a.size() == 0 ? nullptr : &a[0], a.size(), n, t, b);
            a = b;
        }
        for (int i = 0; i < a.size(); ++i)
            result.push_back ({ sample + a[i].offset, a[i] });
    }
    std::vector<long long> ons, offs, props;
    for (const auto& o : result)
    {
        CHECK (o.e.voice.key == 60 && o.e.voice.colour == 3 && o.e.id == inputId (60, 3) + 1);
        if (o.e.type == Event::Type::on)
        {
            ons.push_back (o.at);
            CHECK (o.e.voice.velocity == 0.66f);
        }
        else if (o.e.type == Event::Type::off) offs.push_back (o.at);
        else if (o.e.type == Event::Type::prop)
        {
            props.push_back (o.at);
            CHECK (o.e.prop == Prop::modY && o.e.value == 0.9f);
        }
    }
    CHECK ((ons == std::vector<long long> { 40, 165, 290 }));
    CHECK ((offs == std::vector<long long> { 103, 228, 353 }));
    CHECK ((props == std::vector<long long> { 60 }));
    for (auto& p : chain) CHECK (! p->busy());
}

TEST (vfx_timing_identical_configuration_and_loop_reset)
{
    using namespace lynx::vfx;
    using namespace vfxtiming;
    auto s = freeTime (Kind::noteDelay, 70);
    Runner r (Kind::noteDelay, s);
    r.run (30, { { 0, on (60) } });
    CHECK (r.p->configure (writeNoteTiming (Kind::noteDelay, s)));
    r.run (100, { { 50, off (60) } });
    CHECK ((r.times (Event::Type::on) == std::vector<long long> { 70 }));
    r.tick = 0; // loop to an earlier song position while delayed voice is sounding
    r.run (200);
    CHECK ((r.times (Event::Type::off) == std::vector<long long> { 100 }));
    CHECK (r.balanced() && ! r.p->busy());

    s = freeTime (Kind::noteLength, 200);
    s.lengthMode = NoteTimingSettings::fixed;
    Runner a (Kind::noteLength, s);
    a.run (40, { { 0, on (60) } });
    s.timeMs = 100;
    CHECK (a.p->configure (writeNoteTiming (Kind::noteLength, s)));
    a.run (350, { { 60, off (60) }, { 100, on (60) }, { 110, off (60) } });
    CHECK ((a.times (Event::Type::on) == std::vector<long long> { 0, 100 }));
    CHECK ((a.times (Event::Type::off) == std::vector<long long> { 40, 200 }));
    CHECK (a.balanced() && ! a.p->busy());
}

TEST (vfx_timing_routed_panic_flushes_without_transport_change)
{
    using namespace lynx::vfx;
    using namespace vfxtiming;
    auto s = freeTime (Kind::noteDelay, 80);
    Runner pending (Kind::noteDelay, s);
    pending.run (30, { { 0, on (60) } });
    pending.p->requestReleaseAll();
    pending.run (200);
    CHECK (pending.out.empty() && ! pending.p->busy());

    s = defaultNoteTiming (Kind::noteRepeat);
    s.gate = 100;
    Runner repeat (Kind::noteRepeat, s);
    repeat.run (40, { { 0, on (60) } });
    repeat.p->requestReleaseAll(); // same transport position/playing state
    repeat.run (300);
    CHECK ((repeat.times (Event::Type::on) == std::vector<long long> { 0 }));
    CHECK ((repeat.times (Event::Type::off) == std::vector<long long> { 40 }));
    CHECK (repeat.balanced() && ! repeat.p->busy());
}
