// LYNX's arpeggiators (core/Vfx.h): the Step Arpeggiator and the Euclidean Arpeggiator. Note effects like the VFX
// plugins (same events, same hosts: a Channel Rack channel, a Patcher node, a rack's MIDI effect), with LYNX's own
// state. One engine holds the notes and keeps the grid; the two differ only in what a step plays.

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#include "core/Vfx.h"
#include "core/VfxDetail.h"

namespace lynx::vfx
{
using detail::Handoff;
using detail::put;
using detail::Reader;

namespace
{
constexpr std::uint32_t stepArpMagic = 0x50525341;   // "ASRP"
constexpr std::uint32_t euclidArpMagic = 0x50524541; // "AERP"
constexpr std::uint32_t unifiedArpMagic = 0x5052414c; // "LARP"
constexpr std::uint32_t arpVersion = 1;

struct Rate
{
    double beats;
    const char* name;
};
constexpr std::array<Rate, arpRateCount> rates { {
    { 4.0, "1/1" },
    { 2.0, "1/2" },
    { 4.0 / 3.0, "1/2T" },
    { 1.0, "1/4" },
    { 2.0 / 3.0, "1/4T" },
    { 0.5, "1/8" },
    { 1.0 / 3.0, "1/8T" },
    { 0.25, "1/16" },
    { 1.0 / 6.0, "1/16T" },
    { 0.125, "1/32" },
    { 1.5, "1/4D" },
    { 0.75, "1/8D" },
    { 0.375, "1/16D" },
} };

void writeCommon (std::vector<std::uint8_t>& out, const ArpCommon& c)
{
    for (const auto v : { c.rate, c.direction, c.octaves, c.swing, c.latch ? 1 : 0, c.velocityMode })
        put<std::int32_t> (out, v);
}

ArpCommon readCommon (Reader& r) noexcept
{
    ArpCommon c;
    c.rate = std::clamp (r.i32(), 0, arpRateCount - 1);
    c.direction = std::clamp (r.i32(), 0, (int) ArpCommon::directionCount - 1);
    c.octaves = std::clamp (r.i32(), 1, 4);
    c.swing = std::clamp (r.i32(), 0, 100);
    c.latch = r.i32() != 0;
    c.velocityMode = std::clamp (r.i32(), 0, (int) ArpCommon::velocityModeCount - 1);
    return c;
}
} // namespace

double arpRateBeats (int rate) noexcept { return rates[(std::size_t) std::clamp (rate, 0, arpRateCount - 1)].beats; }
const char* arpRateName (int rate) noexcept { return rates[(std::size_t) std::clamp (rate, 0, arpRateCount - 1)].name; }

const char* arpDirectionName (int direction) noexcept
{
    static const char* names[] = { "Up", "Down", "Up / down", "Down / up", "Random", "As played", "Chord" };
    return names[std::clamp (direction, 0, (int) ArpCommon::directionCount - 1)];
}

bool euclidHit (int steps, int pulses, int rotation, int index) noexcept
{
    if (steps <= 0 || pulses <= 0)
        return false;
    pulses = std::min (pulses, steps);
    const auto i = (((index + rotation) % steps) + steps) % steps;
    // (i · k mod n) < k: the k hits spread over n steps as evenly as they can (the same rhythm as Bjorklund's, rotated
    // so step 0 is a hit)
    return (int) (((long long) i * pulses) % steps) < pulses;
}

// ---------------------------------------------------------------------------------------------------------------
// State

StepArpSettings defaultStepArp()
{
    StepArpSettings s;
    // an accent on each beat, so a new one is heard as a pattern at once
    for (int i = 0; i < StepArpSettings::maxSteps; ++i)
        s.step[(std::size_t) i].velocity = i % 4 == 0 ? 110 : 85;
    return s;
}

std::vector<std::uint8_t> writeStepArp (const StepArpSettings& s)
{
    std::vector<std::uint8_t> out;
    put<std::uint32_t> (out, stepArpMagic);
    put<std::uint32_t> (out, arpVersion);
    writeCommon (out, s.common);
    put<std::int32_t> (out, s.steps);
    put<std::int32_t> (out, StepArpSettings::maxSteps);
    for (const auto& st : s.step)
        for (const auto v : { st.on ? 1 : 0, st.transpose, st.velocity, st.gate })
            put<std::int32_t> (out, v);
    return out;
}

std::optional<StepArpSettings> parseStepArp (const std::vector<std::uint8_t>& state)
{
    Reader r { state.data(), state.size() };
    if (r.u32() != stepArpMagic)
        return std::nullopt;
    if (const auto version = r.u32(); r.failed || version < 1)
        return std::nullopt;
    StepArpSettings s = defaultStepArp();
    s.common = readCommon (r);
    s.steps = std::clamp (r.i32(), 1, StepArpSettings::maxSteps);
    const auto stored = r.i32();
    if (r.failed || stored < 0 || stored > 1024)
        return std::nullopt;
    for (int i = 0; i < stored; ++i)
    {
        StepArpSettings::Step st;
        st.on = r.i32() != 0;
        st.transpose = std::clamp (r.i32(), -24, 24);
        st.velocity = std::clamp (r.i32(), 1, 127);
        st.gate = std::clamp (r.i32(), 5, 200);
        if (i < StepArpSettings::maxSteps)
            s.step[(std::size_t) i] = st;
    }
    if (r.failed)
        return std::nullopt;
    return s;
}

EuclidArpSettings defaultEuclidArp()
{
    EuclidArpSettings s;
    // a tresillo (3 in 8), with two more rhythms ready to switch on: 5 in 16 an octave up, 4 in 12 (against the 8)
    s.layer[0] = { true, 8, 3, 0, 0, 100, 115, 50 };
    s.layer[1] = { false, 16, 5, 2, 12, 80, 0, 35 };
    s.layer[2] = { false, 12, 4, 0, -12, 90, 0, 80 };
    return s;
}

std::vector<std::uint8_t> writeEuclidArp (const EuclidArpSettings& s)
{
    std::vector<std::uint8_t> out;
    put<std::uint32_t> (out, euclidArpMagic);
    put<std::uint32_t> (out, arpVersion);
    writeCommon (out, s.common);
    put<std::int32_t> (out, EuclidArpSettings::layerCount);
    for (const auto& l : s.layer)
        for (const auto v : { l.on ? 1 : 0, l.steps, l.pulses, l.rotation, l.transpose, l.velocity, l.accent, l.gate })
            put<std::int32_t> (out, v);
    return out;
}

std::optional<EuclidArpSettings> parseEuclidArp (const std::vector<std::uint8_t>& state)
{
    Reader r { state.data(), state.size() };
    if (r.u32() != euclidArpMagic)
        return std::nullopt;
    if (const auto version = r.u32(); r.failed || version < 1)
        return std::nullopt;
    EuclidArpSettings s = defaultEuclidArp();
    s.common = readCommon (r);
    const auto stored = r.i32();
    if (r.failed || stored < 0 || stored > 64)
        return std::nullopt;
    for (int i = 0; i < stored; ++i)
    {
        EuclidArpSettings::Layer l;
        l.on = r.i32() != 0;
        l.steps = std::clamp (r.i32(), 1, EuclidArpSettings::maxSteps);
        l.pulses = std::clamp (r.i32(), 0, l.steps);
        l.rotation = std::clamp (r.i32(), 0, l.steps - 1);
        l.transpose = std::clamp (r.i32(), -24, 24);
        l.velocity = std::clamp (r.i32(), 1, 127);
        l.accent = std::clamp (r.i32(), 0, 127);
        l.gate = std::clamp (r.i32(), 5, 200);
        if (i < EuclidArpSettings::layerCount)
            s.layer[(std::size_t) i] = l;
    }
    if (r.failed)
        return std::nullopt;
    return s;
}

ArpeggiatorSettings defaultArpeggiator()
{
    ArpeggiatorSettings s;
    s.basic.steps = 1;
    s.basic.common.velocityMode = ArpCommon::fromPlayed;
    s.pattern = defaultStepArp();
    s.rhythm = defaultEuclidArp();
    return s;
}

void switchArpeggiatorMode (ArpeggiatorSettings& s, ArpeggiatorSettings::Mode mode) noexcept
{
    if (mode < ArpeggiatorSettings::standard || mode >= ArpeggiatorSettings::modeCount)
        return;
    auto common = [&] () -> ArpCommon& {
        if (s.mode == ArpeggiatorSettings::step) return s.pattern.common;
        if (s.mode == ArpeggiatorSettings::euclidean) return s.rhythm.common;
        return s.basic.common;
    };
    const auto current = common();
    s.mode = mode;
    common() = current;
}

std::vector<std::uint8_t> writeArpeggiator (const ArpeggiatorSettings& s)
{
    std::vector<std::uint8_t> out;
    put<std::uint32_t> (out, unifiedArpMagic);
    put<std::uint32_t> (out, s.enabled ? arpVersion : 2);
    put<std::int32_t> (out, s.mode);
    auto basic = s.basic;
    basic.steps = 1;
    basic.step[0].on = true;
    basic.step[0].transpose = 0;
    for (const auto& bank : { writeStepArp (basic), writeStepArp (s.pattern), writeEuclidArp (s.rhythm) })
    {
        put<std::uint32_t> (out, (std::uint32_t) bank.size());
        out.insert (out.end(), bank.begin(), bank.end());
    }
    if (! s.enabled) put<std::int32_t> (out, 0);
    return out;
}

std::optional<ArpeggiatorSettings> parseArpeggiator (const std::vector<std::uint8_t>& state)
{
    Reader r { state.data(), state.size() };
    if (r.u32() != unifiedArpMagic) return std::nullopt;
    const auto version = r.u32();
    if (version != arpVersion && version != 2) return std::nullopt;
    const auto mode = r.i32();
    if (r.failed || mode < 0 || mode >= ArpeggiatorSettings::modeCount)
        return std::nullopt;
    auto bank = [&] () -> std::vector<std::uint8_t> {
        const auto size = r.u32();
        if (r.failed || size > r.left() || size > 65536)
        {
            r.failed = true;
            return {};
        }
        auto bytes = std::vector<std::uint8_t> (r.data + r.pos, r.data + r.pos + size);
        r.pos += size;
        return bytes;
    };
    const auto basic = parseStepArp (bank());
    const auto pattern = parseStepArp (bank());
    const auto rhythm = parseEuclidArp (bank());
    const auto enabled = version == 2 ? r.i32() : 1;
    if (r.failed || r.left() != 0 || ! basic || ! pattern || ! rhythm || (enabled != 0 && enabled != 1))
        return std::nullopt;
    ArpeggiatorSettings s { (ArpeggiatorSettings::Mode) mode, *basic, *pattern, *rhythm, enabled != 0 };
    s.basic.steps = 1;
    s.basic.step[0].on = true;
    s.basic.step[0].transpose = 0;
    return s;
}

// ---------------------------------------------------------------------------------------------------------------
// Presets

std::vector<Preset> arpPresets (Kind kind)
{
    std::vector<Preset> out;
    if (kind == Kind::arpeggiator)
    {
        auto add = [&] (const char* name, auto change) {
            auto s = defaultArpeggiator();
            change (s.basic);
            out.push_back ({ "Standard", name, writeArpeggiator (s) });
        };
        add ("Default", [] (StepArpSettings&) {});
        add ("Straight 8ths", [] (StepArpSettings& s) { s.common.rate = 5; s.step[0].gate = 70; });
        add ("Up / down two octaves", [] (StepArpSettings& s) { s.common.direction = ArpCommon::upDown; s.common.octaves = 2; });
        add ("Swung 16ths", [] (StepArpSettings& s) { s.common.swing = 55; });
        for (auto k : { Kind::stepArp, Kind::euclidArp })
            for (const auto& preset : arpPresets (k))
            {
                auto s = defaultArpeggiator();
                if (k == Kind::stepArp)
                {
                    s.mode = ArpeggiatorSettings::step;
                    s.pattern = *parseStepArp (preset.fl);
                }
                else
                {
                    s.mode = ArpeggiatorSettings::euclidean;
                    s.rhythm = *parseEuclidArp (preset.fl);
                }
                out.push_back ({ std::string (k == Kind::stepArp ? "Step / " : "Euclidean / ") + preset.folder,
                                 std::string (k == Kind::stepArp ? "Step: " : "Euclidean: ") + preset.name, writeArpeggiator (s) });
            }
        return out;
    }
    if (kind == Kind::stepArp)
    {
        auto add = [&] (const char* folder, const char* name, auto make) {
            auto s = defaultStepArp();
            make (s);
            out.push_back ({ folder, name, writeStepArp (s) });
        };
        add ("Basic", "Default", [] (StepArpSettings&) {});
        add ("Basic", "Straight 8ths", [] (StepArpSettings& s) {
            s.common.rate = 5;
            s.steps = 8;
            for (auto& st : s.step)
                st = { true, 0, 100, 60 };
        });
        add ("Basic", "Legato up / down", [] (StepArpSettings& s) {
            s.common.direction = ArpCommon::upDown;
            s.common.octaves = 2;
            for (auto& st : s.step)
                st = { true, 0, 96, 110 };
        });
        add ("Rhythm", "Gallop", [] (StepArpSettings& s) {
            s.steps = 4;
            const int vel[] = { 115, 80, 90, 0 };
            for (int i = 0; i < 4; ++i)
                s.step[(std::size_t) i] = { i != 3, 0, std::max (1, vel[i]), 40 };
        });
        add ("Rhythm", "Offbeat stabs", [] (StepArpSettings& s) {
            s.steps = 8;
            for (int i = 0; i < 8; ++i)
                s.step[(std::size_t) i] = { i % 2 == 1, 0, 105, 30 };
            s.common.direction = ArpCommon::chord;
        });
        add ("Rhythm", "Swung 16ths", [] (StepArpSettings& s) { s.common.swing = 55; });
        add ("Melodic", "Octave jumps", [] (StepArpSettings& s) {
            s.steps = 8;
            for (int i = 0; i < 8; ++i)
                s.step[(std::size_t) i] = { true, i % 2 == 1 ? 12 : 0, i % 2 == 1 ? 80 : 110, 45 };
        });
        add ("Melodic", "Fifths and octaves", [] (StepArpSettings& s) {
            s.steps = 8;
            const int t[] = { 0, 7, 12, 7, 0, 12, 7, 19 };
            for (int i = 0; i < 8; ++i)
                s.step[(std::size_t) i] = { true, t[i], i % 4 == 0 ? 115 : 88, 50 };
        });
        add ("Melodic", "Trance gate", [] (StepArpSettings& s) {
            s.common.direction = ArpCommon::asPlayed;
            const bool on[] = { 1, 0, 1, 1, 0, 1, 1, 0, 1, 0, 1, 1, 0, 1, 0, 1 };
            for (int i = 0; i < 16; ++i)
                s.step[(std::size_t) i] = { on[i], i >= 8 ? 12 : 0, i % 4 == 0 ? 120 : 90, 70 };
        });
    }
    else if (kind == Kind::euclidArp)
    {
        auto add = [&] (const char* folder, const char* name, auto make) {
            auto s = defaultEuclidArp();
            make (s);
            out.push_back ({ folder, name, writeEuclidArp (s) });
        };
        add ("Basic", "Default", [] (EuclidArpSettings&) {});
        auto only = [] (EuclidArpSettings& s, int steps, int pulses, int rotation) {
            s.layer[0] = { true, steps, pulses, rotation, 0, 100, 115, 50 };
            s.layer[1].on = s.layer[2].on = false;
        };
        // the world's rhythms Toussaint found to be Euclidean
        add ("World rhythms", "Tresillo (3 in 8)", [&] (EuclidArpSettings& s) { only (s, 8, 3, 0); });
        add ("World rhythms", "Cinquillo (5 in 8)", [&] (EuclidArpSettings& s) { only (s, 8, 5, 2); });
        add ("World rhythms", "Bossa (5 in 16)", [&] (EuclidArpSettings& s) { only (s, 16, 5, 0); });
        add ("World rhythms", "West African bell (7 in 12)", [&] (EuclidArpSettings& s) { only (s, 12, 7, 0); });
        add ("World rhythms", "Aksak (4 in 9)", [&] (EuclidArpSettings& s) { only (s, 9, 4, 0); });
        add ("World rhythms", "Samba (7 in 16)", [&] (EuclidArpSettings& s) { only (s, 16, 7, 0); });
        add ("Polyrhythms", "3 against 4", [] (EuclidArpSettings& s) {
            s.common.rate = 7;
            s.layer[0] = { true, 12, 3, 0, 0, 105, 120, 60 };
            s.layer[1] = { true, 12, 4, 0, 12, 85, 0, 40 };
            s.layer[2].on = false;
        });
        add ("Polyrhythms", "Three layers", [] (EuclidArpSettings& s) {
            for (auto& l : s.layer)
                l.on = true;
        });
        add ("Polyrhythms", "Phasing 7 and 8", [] (EuclidArpSettings& s) {
            s.common.direction = ArpCommon::upDown;
            s.layer[0] = { true, 8, 5, 0, 0, 100, 115, 45 };
            s.layer[1] = { true, 7, 3, 0, 12, 80, 0, 35 };
            s.layer[2].on = false;
        });
    }
    return out;
}

// ---------------------------------------------------------------------------------------------------------------
// The engine

namespace
{
// What a step plays: a note of the sequence for each lane that hits (the Step Arpeggiator has one lane, the
// Euclidean one a lane per layer)
struct Hit
{
    int lane = 0;
    int transpose = 0;
    int velocity = 100; // MIDI
    double gate = 0.5;  // in steps
};

struct Runtime
{
    ArpCommon common;
    Kind kind = Kind::stepArp;
    ArpeggiatorSettings::Mode mode = ArpeggiatorSettings::step;
    StepArpSettings step;
    EuclidArpSettings euclid;
    bool enabled = true;
};

class Arpeggiator final : public Processor
{
public:
    static constexpr int maxHeld = 32, maxSounding = 128, laneCount = EuclidArpSettings::layerCount;

    Arpeggiator (Kind k, Runtime initial) : which (k), settings (std::move (initial)),
        thru (makeNoteRange (writeNoteRange ({ 0, 127, false, false }))) {}

    Kind kind() const noexcept override { return which; }

    bool configure (const std::vector<std::uint8_t>& state) override
    {
        auto r = parse (which, state);
        if (! r)
            return false;
        settings.publish (std::move (*r));
        return true;
    }

    static std::optional<Runtime> parse (Kind kind, const std::vector<std::uint8_t>& state)
    {
        Runtime r;
        r.kind = kind;
        if (kind == Kind::arpeggiator)
        {
            const auto s = parseArpeggiator (state);
            if (! s)
                return std::nullopt;
            r.mode = s->mode;
            r.enabled = s->enabled;
            if (s->mode == ArpeggiatorSettings::euclidean)
            {
                r.kind = Kind::euclidArp;
                r.euclid = s->rhythm;
                r.common = r.euclid.common;
            }
            else
            {
                r.kind = Kind::stepArp;
                r.step = s->mode == ArpeggiatorSettings::standard ? s->basic : s->pattern;
                r.common = r.step.common;
            }
        }
        else if (kind == Kind::stepArp)
        {
            const auto s = parseStepArp (state);
            if (! s)
                return std::nullopt;
            r.step = *s;
            r.common = s->common;
        }
        else
        {
            const auto s = parseEuclidArp (state);
            if (! s)
                return std::nullopt;
            r.mode = ArpeggiatorSettings::euclidean;
            r.euclid = *s;
            r.common = s->common;
        }
        return r;
    }

    bool busy() const noexcept override
    { return heldCount > 0 || soundingCount > 0 || thru->busy() || panic.load (std::memory_order_relaxed); }
    void requestReleaseAll() noexcept override { panic.store (true, std::memory_order_release); }

    void releaseAll (EventList& out) noexcept override
    {
        endAll (0, out);
        thru->releaseAll (out);
        heldCount = 0;
        downCount = 0;
        lastStep = noStep;
        counter.fill (0);
        startNow = false;
        freeBeats = 0.0;
    }

    void process (const Event* in, int count, int n, const Transport& t, EventList& out) noexcept override
    {
        const auto oldMode = settings.get().mode;
        const auto wasEnabled = settings.get().enabled;
        const auto changed = settings.take();
        const auto modeChanged = changed && oldMode != settings.get().mode;
        if (panic.exchange (false, std::memory_order_acq_rel) || wasEnabled != settings.get().enabled)
            releaseAll (out);
        if (changed)
        {
            if (modeChanged)
            {
                // Finish the old mode's notes and reset the arp order, without losing the held chord.
                endAll (0, out);
                counter.fill (0);
                startNow = false;
            }
            // latch switched off: the keys no longer held stop
            if (! settings.get().common.latch)
                dropReleased();
        }
        const auto& r = settings.get();
        const auto sampleRate = t.sampleRate > 0.0 ? t.sampleRate : 44100.0;
        const auto beatsPerSample = std::max (1.0, t.bpm) / 60.0 / sampleRate;
        const auto songBeats = t.ticks / 960.0;

        // Bypass uses the native identity pitch ledger, not raw event pass-through:
        // overlapping notes, matching offs/expressions and bounded overload stay safe.
        if (! r.enabled)
        {
            if (t.playing != wasPlaying || (t.playing && songBeats < lastPos - 1e-6))
                thru->releaseAll (out);
            thru->process (in, count, n, t, out);
            wasPlaying = t.playing;
            lastPos = t.playing ? songBeats + n * beatsPerSample : 0.0;
            return;
        }

        if (! t.playing && wasPlaying) // (the song stopped: what it played ends; a free run starts from the next note)
        {
            endAll (0, out);
            heldCount = downCount = 0;
            lastStep = noStep;
        }
        else if (t.playing && ! wasPlaying) // (the song started: the grid is the song's from here)
        {
            endAll (0, out);
            lastStep = noStep;
        }
        else if (t.playing && songBeats < lastPos - 1e-6) // (a loop jumped back)
        {
            endAll (0, out);
            lastStep = noStep;
        }
        wasPlaying = t.playing;

        if (count == 0 && ! busy())
        {
            lastPos = t.playing ? songBeats + n * beatsPerSample : 0.0;
            return;
        }

        const auto stepBeats = arpRateBeats (r.common.rate);
        if (modeChanged)
        {
            // Switch on the next grid boundary (or immediately if already on one).
            const auto pos = t.playing ? songBeats : freeBeats;
            const auto g = stepAt (pos, stepBeats, r.common.swing);
            lastStep = std::abs (pos - stepStart (g, stepBeats, r.common.swing)) < 1e-8 ? noStep : g;
        }
        int next = 0;
        for (int s = 0; s < n; ++s)
        {
            while (next < count && in[next].offset <= s)
                input (in[next++], s, t.playing ? songBeats + s * beatsPerSample : freeBeats, stepBeats, r, out);
            const auto pos = t.playing ? songBeats + s * beatsPerSample : freeBeats;
            if (startNow)
            {
                startNow = false;
                if (heldCount > 0)
                    trigger (lastStep, s, std::max (startAt, pos), stepBeats, r, out);
            }
            if (heldCount > 0)
            {
                const auto g = stepAt (pos, stepBeats, r.common.swing);
                if (g != lastStep)
                {
                    lastStep = g;
                    trigger (g, s, stepStart (g, stepBeats, r.common.swing), stepBeats, r, out);
                }
            }
            endDue (pos, s, out);
            if (! t.playing)
                freeBeats += beatsPerSample;
        }
        while (next < count)
            input (in[next++], std::max (0, n - 1), t.playing ? songBeats + n * beatsPerSample : freeBeats, stepBeats, r, out);
        if (startNow) // (notes on the block's last sample: the step plays at the next block's start)
            lastStep = noStep;
        startNow = false;
        lastPos = t.playing ? songBeats + n * beatsPerSample : 0.0;
        if (! t.playing && heldCount == 0 && soundingCount == 0)
            freeBeats = 0.0;
    }

private:
    static constexpr long long noStep = std::numeric_limits<long long>::min();

    struct Held
    {
        int input = 0; // the input voice id
        Voice voice;
        std::uint32_t order = 0;
        bool down = true; // (latch: false once released)
    };
    struct Sounding
    {
        int id = 0, key = 0;
        double end = 0.0; // song (or free-run) beats
        Voice voice;
    };

    // ---- the grid (swing: the odd steps start later by swing % of half a step)
    static double swingDelay (double stepBeats, int swing) noexcept { return stepBeats * 0.5 * swing / 100.0; }
    static double stepStart (long long g, double stepBeats, int swing) noexcept
    {
        return (double) g * stepBeats + ((g & 1) != 0 ? swingDelay (stepBeats, swing) : 0.0);
    }
    static long long stepAt (double pos, double stepBeats, int swing) noexcept
    {
        auto g = (long long) std::floor (pos / stepBeats + 1e-9);
        if ((g & 1) != 0 && pos < stepStart (g, stepBeats, swing) - 1e-9)
            --g;
        return g;
    }

    // ---- held notes
    void input (const Event& e, int offset, double pos, double stepBeats, const Runtime& r, EventList& out) noexcept
    {
        if ((e.type == Event::Type::program || e.type == Event::Type::control))
        {
            auto passed = e; // (passed on)
            passed.offset = offset;
            out.add (passed);
            return;
        }
        if (e.type == Event::Type::on)
        {
            const auto wasEmpty = heldCount == 0;
            if (r.common.latch && downCount == 0) // (latch: a new chord replaces the one that was held)
                heldCount = 0;
            const auto startsAfresh = heldCount == 0;
            for (int i = 0; i < heldCount; ++i)
                if (held[(std::size_t) i].input == e.id && held[(std::size_t) i].down)
                    --downCount;
            remove (e.id);
            if (heldCount < maxHeld)
            {
                held[(std::size_t) heldCount++] = { e.id, e.voice, arrivals++, true };
                ++downCount;
            }
            if (startsAfresh)
                for (auto& c : counter)
                    c = 0;
            if (wasEmpty)
            {
                if (! wasPlaying)
                {
                    // free run: the first step plays now (the clock restarts; what still sounds keeps its length)
                    for (int i = 0; i < soundingCount; ++i)
                        sounding[(std::size_t) i].end -= freeBeats;
                    freeBeats = 0.0;
                    lastStep = noStep;
                    pos = 0.0;
                }
                // a note just after a step started (a little late on the beat) still plays that step, once the
                // other notes of the chord on this sample are in
                const auto g = stepAt (pos, stepBeats, r.common.swing);
                lastStep = g;
                if (const auto start = stepStart (g, stepBeats, r.common.swing); pos - start <= stepBeats * 0.25 + 1e-9)
                {
                    startNow = true;
                    startAt = start;
                } // (else it waits for the next step)
            }
        }
        else if (e.type == Event::Type::off)
        {
            for (int i = 0; i < heldCount; ++i)
                if (held[(std::size_t) i].input == e.id && held[(std::size_t) i].down)
                    --downCount;
            if (r.common.latch)
            {
                for (int i = 0; i < heldCount; ++i)
                    if (held[(std::size_t) i].input == e.id)
                        held[(std::size_t) i].down = false;
            }
            else
                remove (e.id);
        }
    }

    void remove (int input) noexcept
    {
        int kept = 0;
        for (int i = 0; i < heldCount; ++i)
            if (held[(std::size_t) i].input != input)
                held[(std::size_t) kept++] = held[(std::size_t) i];
        heldCount = kept;
    }

    void dropReleased() noexcept
    {
        int kept = 0;
        for (int i = 0; i < heldCount; ++i)
            if (held[(std::size_t) i].down)
                held[(std::size_t) kept++] = held[(std::size_t) i];
        heldCount = kept;
    }

    // ---- the sequence: the held notes in the direction's order, over the octaves
    int ordered (const Runtime& r, std::array<int, maxHeld>& into) const noexcept
    {
        for (int i = 0; i < heldCount; ++i)
            into[(std::size_t) i] = i;
        const auto byOrder = r.common.direction == ArpCommon::asPlayed;
        std::sort (into.begin(), into.begin() + heldCount, [&] (int a, int b) {
            const auto& x = held[(std::size_t) a];
            const auto& y = held[(std::size_t) b];
            if (byOrder)
                return x.order < y.order;
            return x.voice.key != y.voice.key ? x.voice.key < y.voice.key : x.order < y.order;
        });
        return heldCount;
    }

    // the held note and octave at sequence position `c` of a lane (−1: none)
    int pick (const Runtime& r, long long c, int& octave) noexcept
    {
        std::array<int, maxHeld> order {};
        const auto n = ordered (r, order);
        if (n == 0)
            return -1;
        const auto octaves = std::clamp (r.common.octaves, 1, 4);
        const auto total = n * octaves;
        auto at = [&] (int i) { // position in the rising sequence → held index
            octave = i / n;
            return order[(std::size_t) (i % n)];
        };
        switch (r.common.direction)
        {
            case ArpCommon::down:
            {
                const auto i = total - 1 - (int) (c % total);
                return at (i);
            }
            case ArpCommon::upDown:
            case ArpCommon::downUp:
            {
                if (total == 1)
                    return at (0);
                const auto period = 2 * total - 2;
                auto i = (int) (c % period);
                if (i >= total)
                    i = period - i;
                if (r.common.direction == ArpCommon::downUp)
                    i = total - 1 - i;
                return at (i);
            }
            case ArpCommon::random:
            {
                random ^= random << 13;
                random ^= random >> 17;
                random ^= random << 5;
                return at ((int) (random % (std::uint32_t) total));
            }
            case ArpCommon::up:
            case ArpCommon::asPlayed:
            default: return at ((int) (c % total));
        }
    }

    // ---- a step
    void trigger (long long g, int offset, double start, double stepBeats, const Runtime& r, EventList& out) noexcept
    {
        std::array<Hit, laneCount> hits {};
        int hitCount = 0;
        if (r.kind == Kind::stepArp)
        {
            const auto& s = r.step;
            const auto steps = std::clamp (s.steps, 1, StepArpSettings::maxSteps);
            const auto index = (int) (((g % steps) + steps) % steps);
            const auto& st = s.step[(std::size_t) index];
            if (live.watching.load (std::memory_order_relaxed))
                live.push ({ 0, (float) index, 0.0f });
            if (st.on)
                hits[(std::size_t) hitCount++] = { 0, st.transpose, st.velocity, st.gate / 100.0 };
        }
        else
        {
            for (int l = 0; l < laneCount; ++l)
            {
                const auto& layer = r.euclid.layer[(std::size_t) l];
                if (! layer.on)
                    continue;
                const auto steps = std::clamp (layer.steps, 1, EuclidArpSettings::maxSteps);
                const auto index = (int) (((g % steps) + steps) % steps);
                if (live.watching.load (std::memory_order_relaxed))
                    live.push ({ (std::uint8_t) l, (float) index, 0.0f });
                if (euclidHit (steps, layer.pulses, layer.rotation, index))
                {
                    const auto velocity = index == 0 && layer.accent > 0 ? layer.accent : layer.velocity;
                    hits[(std::size_t) hitCount++] = { l, layer.transpose, velocity, layer.gate / 100.0 };
                }
            }
        }
        for (int h = 0; h < hitCount; ++h)
            play (hits[(std::size_t) h], offset, start, stepBeats, r, out);
    }

    void play (const Hit& hit, int offset, double start, double stepBeats, const Runtime& r, EventList& out) noexcept
    {
        auto& c = counter[(std::size_t) hit.lane];
        const auto end = start + std::max (0.05, hit.gate) * stepBeats;
        if (r.common.direction == ArpCommon::chord) // (every held note at once; each step the next octave)
        {
            const auto octave = (int) (c % std::clamp (r.common.octaves, 1, 4));
            for (int i = 0; i < heldCount; ++i)
                sound (held[(std::size_t) i].voice, octave, hit, offset, end, r, out);
        }
        else
        {
            int octave = 0;
            if (const auto i = pick (r, c, octave); i >= 0)
                sound (held[(std::size_t) i].voice, octave, hit, offset, end, r, out);
        }
        ++c;
    }

    void sound (const Voice& from, int octave, const Hit& hit, int offset, double end, const Runtime& r, EventList& out) noexcept
    {
        const auto key = from.key + 12 * octave + hit.transpose;
        if (key < 0 || key > 127)
            return;
        // the same key still sounding (a long gate, two layers on one note): it ends first
        for (int i = 0; i < soundingCount; ++i)
            if (sounding[(std::size_t) i].key == key && sounding[(std::size_t) i].voice.colour == from.colour)
            {
                auto& s = sounding[(std::size_t) i];
                for (int e = out.size() - 1; e >= 0; --e)
                    if (out[e].type == Event::Type::on && out[e].id == s.id && out[e].offset == offset)
                    {
                        // Coincident layers targeting the same note share one note-on and the longer gate.
                        s.end = std::max (s.end, end);
                        return;
                    }
                endAt (i, offset, out);
                break;
            }
        if (soundingCount >= maxSounding)
            endAt (0, offset, out);
        Voice v = from;
        v.key = key;
        if (r.common.velocityMode == ArpCommon::fromSteps)
            v.velocity = (float) std::clamp (hit.velocity / 128.0, 0.0, 1.0);
        Event e;
        e.type = Event::Type::on;
        e.offset = offset;
        e.output = 0;
        e.id = nextId++;
        if (nextId > 1 << 30)
            nextId = 1;
        e.voice = v;
        out.add (e);
        sounding[(std::size_t) soundingCount++] = { e.id, key, end, v };
    }

    void endAt (int i, int offset, EventList& out) noexcept
    {
        const auto& s = sounding[(std::size_t) i];
        Event off;
        off.type = Event::Type::off;
        off.offset = offset;
        off.output = 0;
        off.id = s.id;
        off.voice = s.voice;
        off.voice.release = 0.5f;
        out.add (off);
        for (int k = i + 1; k < soundingCount; ++k)
            sounding[(std::size_t) (k - 1)] = sounding[(std::size_t) k];
        --soundingCount;
    }

    void endDue (double pos, int offset, EventList& out) noexcept
    {
        for (int i = 0; i < soundingCount;)
            if (pos >= sounding[(std::size_t) i].end - 1e-9)
                endAt (i, offset, out);
            else
                ++i;
    }

    void endAll (int offset, EventList& out) noexcept
    {
        while (soundingCount > 0)
            endAt (soundingCount - 1, offset, out);
    }

    Kind which;
    Handoff<Runtime> settings;
    std::unique_ptr<Processor> thru; // allocated on creation, never in process()
    std::atomic<bool> panic { false };
    std::array<Held, maxHeld> held {};
    int heldCount = 0, downCount = 0;
    std::uint32_t arrivals = 0;
    std::array<Sounding, maxSounding> sounding {};
    int soundingCount = 0;
    std::array<long long, laneCount> counter {}; // each lane's position in the sequence
    long long lastStep = noStep;
    double freeBeats = 0.0, lastPos = 0.0;
    bool startNow = false; // (a step starts once the sample's notes are in)
    double startAt = 0.0;
    bool wasPlaying = false;
    int nextId = 1;
    std::uint32_t random = 0x9E3779B9u;
};
} // namespace

std::unique_ptr<Processor> makeArpeggiator (Kind kind, const std::vector<std::uint8_t>& state)
{
    auto r = Arpeggiator::parse (kind, state);
    if (! r)
        r = Arpeggiator::parse (kind, defaultState (kind));
    return std::make_unique<Arpeggiator> (kind, std::move (*r));
}
} // namespace lynx::vfx
