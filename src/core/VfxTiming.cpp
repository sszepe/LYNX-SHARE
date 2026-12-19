#include "core/Vfx.h"
#include "core/VfxDetail.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace lynx::vfx
{
namespace
{
constexpr std::uint32_t timingMagic = 0x4d49544c; // "LTIM"
constexpr std::uint32_t timingVersion = 1;
using S = NoteTimingSettings;

bool valid (const S& s) noexcept
{
    return (s.unit == S::milliseconds || s.unit == S::tempoSync)
        && s.timeMs >= 0 && s.timeMs <= 4000
        && s.division >= 0 && s.division < arpRateCount
        && s.lengthMode >= S::fixed && s.lengthMode <= S::minimum
        && s.gate >= 1 && s.gate <= 100
        && s.repeats >= 0 && s.repeats <= 32
        && s.probability >= 0 && s.probability <= 100
        && s.jitterMs >= 0 && s.jitterMs <= 100
        && s.velocityJitter >= 0 && s.velocityJitter <= 100
        && s.seed >= 1 && s.seed <= 65535;
}

enum class Clock { none, seconds, beats };
struct Deadline
{
    Clock clock = Clock::none;
    double time = 0;
    bool pending() const noexcept { return clock != Clock::none; }
};
struct Duration
{
    Clock clock = Clock::seconds;
    double amount = 0;
};

// Two monotonic clocks, independent of absolute song position. Beat deadlines
// follow tempo changes without rescheduling; second deadlines preserve real time.
// The host transports ticks separately so we can detect a seek/loop/stop.
struct Frame
{
    double seconds = 0, beats = 0, secStep = 1.0 / 44100.0, beatStep = 140.0 / (60.0 * 44100.0);
    int size = 0;
    double now (Clock c, int at) const noexcept
    {
        return c == Clock::beats ? beats + at * beatStep : seconds + at * secStep;
    }
    Deadline after (int at, Duration d) const noexcept { return { d.clock, now (d.clock, at) + d.amount }; }
    Deadline nextSample (int at) const noexcept { return { Clock::seconds, now (Clock::seconds, at + 1) }; }
    int offset (Deadline d) const noexcept
    {
        if (! d.pending()) return size;
        const double base = d.clock == Clock::beats ? beats : seconds;
        const double step = d.clock == Clock::beats ? beatStep : secStep;
        const double samples = (d.time - base) / step;
        if (samples <= 1e-7) return 0;
        if (samples >= size + 1e-7) return size;
        return std::clamp ((int) std::ceil (samples - 1e-7), 0, size);
    }
    bool due (Deadline d, int at) const noexcept { return d.pending() && offset (d) <= at; }
};

Duration durationOf (const S& s) noexcept
{
    return s.unit == S::tempoSync ? Duration { Clock::beats, arpRateBeats (s.division) }
                                 : Duration { Clock::seconds, s.timeMs / 1000.0 };
}

class TimingProcessor final : public Processor
{
public:
    // The host's output list has 1024 events. Reserve note-off space and
    // use bounded storage; no per-note allocations or per-sample polling.
    static constexpr int maxSlots = 256;
    static constexpr int maxProps = 1024;

    TimingProcessor (Kind kind, S initial) : which (kind), settings (initial)
    {
        resetRandom();
    }

    Kind kind() const noexcept override { return which; }
    bool configure (const std::vector<std::uint8_t>& state) override
    {
        const auto next = parseNoteTiming (which, state);
        if (! next) return false;
        settings.publish (*next);
        return true;
    }

    bool busy() const noexcept override
    {
        return releaseRequested.load (std::memory_order_relaxed)
            || std::any_of (slots.begin(), slots.end(), [] (const Slot& s) { return s.active; });
    }

    void requestReleaseAll() noexcept override { releaseRequested.store (true, std::memory_order_relaxed); }

    void releaseAll (EventList& out) noexcept override
    {
        releaseRequested.store (false, std::memory_order_relaxed);
        flush (out, false);
        seconds = beats = 0;
        haveTransport = false;
        resetRandom();
    }

    void process (const Event* in, int count, int n, const Transport& t, EventList& out) noexcept override
    {
        if (releaseRequested.exchange (false, std::memory_order_relaxed))
        {
            flush (out, false);
            resetRandom();
        }
        const auto previous = settings.get();
        if (settings.take() && previous != settings.get())
        {
            // A disabled effect is identity. Editing its inactive controls
            // should not disturb dry notes that are already sounding.
            if (previous.enabled || settings.get().enabled)
                flush (out, true);
            resetRandom();
        }

        const auto sampleRate = std::isfinite (t.sampleRate) && t.sampleRate > 0 ? t.sampleRate : rate;
        const auto sr = std::clamp (std::isfinite (sampleRate) ? sampleRate : 44100.0, 1.0, 1000000.0);
        const auto bpm = std::clamp (std::isfinite (t.bpm) ? t.bpm : 120.0, 1.0, 1000.0);
        Frame f { seconds, beats, 1.0 / sr, bpm / (60.0 * sr), std::max (0, n) };

        // Flush on start/stop and forward or backward discontinuities. The
        // stopped clock is free-running, so changing the playhead while
        // stopped does not disturb a live controller chord.
        const bool seek = haveTransport && t.playing && wasPlaying
                       && std::isfinite (t.ticks) && std::isfinite (expectedTick)
                       && std::abs (t.ticks - expectedTick) > 2.0;
        if (haveTransport && (t.playing != wasPlaying || seek))
        {
            flush (out, false);
            resetRandom();
        }
        haveTransport = true;
        wasPlaying = t.playing;
        expectedTick = t.ticks + f.size * f.beatStep * 960.0;

        int next = 0;
        int cursor = 0;
        while (cursor < f.size)
        {
            int at = next < count ? std::clamp (in[next].offset, 0, f.size - 1) : f.size;
            for (const auto& s : slots)
                if (s.active)
                {
                    at = std::min (at, f.offset (s.attack));
                    at = std::min (at, f.offset (s.release));
                }
            for (int i = 0; i < propCount; ++i)
                at = std::min (at, f.offset (properties[(std::size_t) i].when));
            if (at >= f.size) break;
            at = std::max (at, cursor);

            // Input (including releases at this sample) is handled first.
            // Then output offs precede new attacks, including repeat gates.
            while (next < count && std::clamp (in[next].offset, 0, f.size - 1) <= at)
                receive (in[next++], at, f, out);

            for (std::size_t i = 0; i < slots.size(); ++i)
            {
                auto& s = slots[i];
                if (! s.active || ! f.due (s.release, at)) continue;
                if (s.sounding)
                {
                    endSound (i, at, out);
                    s.release = {};
                }
                else if (s.attack.pending())
                {
                    // A very short delayed note may quantize on and off to
                    // the same sample. Deliver the attack, then at least a
                    // one-sample gate; otherwise downstream off-first sorting
                    // would leave an unmatched note-on.
                    s.release = s.attack;
                }
                else
                    s.release = {};
            }

            for (std::size_t i = 0; i < slots.size(); ++i)
                if (slots[i].active && f.due (slots[i].attack, at))
                    attack (i, at, f, out);

            int kept = 0;
            for (int i = 0; i < propCount; ++i)
            {
                const auto p = properties[(std::size_t) i];
                auto& s = slots[p.slot];
                if (! s.active || s.cancelled || s.token != p.token) continue;
                if (f.due (p.when, at))
                    property (p.slot, p.event, at, out);
                else
                    properties[(std::size_t) kept++] = p;
            }
            propCount = kept;

            for (auto& s : slots)
                if (s.active && ! s.held && ! s.sounding && ! s.attack.pending() && ! s.release.pending())
                    s = {};
            // Any new deadline at this sample is either handled above or
            // forced to the next sample. Progress even in a zero-time corner case.
            cursor = at + 1;
        }
        // Compact stale expressions for slots that ended on the last event.
        int kept = 0;
        for (int i = 0; i < propCount; ++i)
        {
            const auto& p = properties[(std::size_t) i];
            const auto& s = slots[p.slot];
            if (s.active && ! s.cancelled && s.token == p.token)
                properties[(std::size_t) kept++] = p;
        }
        propCount = kept;
        seconds += f.size * f.secStep;
        beats += f.size * f.beatStep;
    }

private:
    struct Slot
    {
        bool active = false, held = false, sounding = false, cancelled = false;
        int input = 0, attacks = 0;
        std::uint32_t token = 0;
        Voice voice;
        float releaseVelocity = 0.5f;
        Duration shift;
        Deadline attack, release, minimumUntil;
    };
    struct Group
    {
        int refs = 0;
        int owner = -1;
    };
    struct PendingProperty
    {
        std::size_t slot = 0;
        std::uint32_t token = 0;
        Deadline when;
        Event event;
    };

    static bool validVoice (const Voice& v) noexcept { return v.key >= 0 && v.key < 128 && v.colour >= 0 && v.colour < 16; }
    static int groupIndex (const Voice& v) noexcept { return inputId (v.key, v.colour); }
    static Event mapped (Event e, const Slot& s, int at) noexcept
    {
        e.offset = at;
        e.output = 0;
        e.id = groupIndex (s.voice) + 1;
        e.voice = s.voice;
        return e;
    }
    bool direct() const noexcept { return ! settings.get().enabled || which == Kind::noteChance; }

    int findHeld (const Event& e) const noexcept
    {
        for (std::size_t i = 0; i < slots.size(); ++i)
        {
            const auto& s = slots[i];
            if (s.active && s.held && s.input == e.id && s.voice.key == e.voice.key && s.voice.colour == e.voice.colour)
                return (int) i;
        }
        return -1;
    }

    void receive (const Event& e, int at, const Frame& f, EventList& out) noexcept
    {
        if ((e.type == Event::Type::program || e.type == Event::Type::control))
        {
            if (out.size() + soundingGroups < EventList::capacity)
            {
                auto pass = e;
                pass.offset = at;
                pass.output = 0;
                out.add (pass);
            }
            return;
        }
        if (! validVoice (e.voice)) return;
        const auto current = findHeld (e);
        const auto& conf = settings.get();
        if (e.type == Event::Type::on)
        {
            if (current >= 0) return; // identical held input: no unmatched duplicate attack
            const auto free = std::find_if (slots.begin(), slots.end(), [] (const Slot& s) { return ! s.active; });
            if (free == slots.end()) return;
            auto& s = *free;
            s = {};
            s.active = s.held = true;
            s.input = e.id;
            s.voice = e.voice;
            s.releaseVelocity = e.voice.release;
            s.token = ++nextToken;
            if (conf.enabled && which == Kind::noteChance && randomUnit() * 100.0 >= conf.probability)
            {
                s.cancelled = true;
                return;
            }
            if (conf.enabled && which == Kind::noteDelay)
                s.shift = durationOf (conf);
            else if (conf.enabled && which == Kind::humanize)
            {
                s.shift = { Clock::seconds, randomUnit() * conf.jitterMs / 1000.0 };
                const auto multiplier = 1.0 + (randomUnit() * 2.0 - 1.0) * conf.velocityJitter / 100.0;
                if (conf.velocityJitter != 0 && s.voice.velocity > 0.0f)
                    s.voice.velocity = (float) std::clamp (s.voice.velocity * multiplier, 1.0 / 127.0, 1.0);
            }
            s.attack = f.after (at, s.shift);
            return;
        }
        if (current < 0) return; // blocked, retired or unknown input
        auto& s = slots[(std::size_t) current];
        if (e.type == Event::Type::prop)
        {
            if (! s.cancelled && propCount < maxProps)
                properties[(std::size_t) propCount++] = { (std::size_t) current, s.token, f.after (at, s.shift), e };
            return;
        }
        if (e.type != Event::Type::off) return;
        s.held = false;
        if (s.cancelled) return;
        s.releaseVelocity = e.voice.release;
        if (direct() || which == Kind::noteDelay || which == Kind::humanize)
            s.release = f.after (at, s.shift);
        else if (which == Kind::noteRepeat)
        {
            s.attack = {};
            if (s.sounding) s.release = f.after (at, {});
            else s.release = {};
        }
        else if (which == Kind::noteLength)
        {
            if (conf.lengthMode == S::maximum)
            {
                if (s.sounding || s.attack.pending()) s.release = f.after (at, {});
            }
            else if (conf.lengthMode == S::minimum && s.sounding)
                s.release = s.minimumUntil.pending() && ! f.due (s.minimumUntil, at) ? s.minimumUntil : f.after (at, {});
            // Fixed gate (and a pending minimum attack) end at their target.
        }
    }

    bool beginSound (std::size_t i, int at, EventList& out) noexcept
    {
        auto& s = slots[i];
        if (s.sounding) return true;
        auto& g = groups[(std::size_t) groupIndex (s.voice)];
        if (g.refs == 0)
        {
            // A new group needs both an on and space for its eventual off.
            if (out.size() + soundingGroups + 2 > EventList::capacity) return false;
            Event e;
            e.type = Event::Type::on;
            out.add (mapped (e, s, at));
            g.owner = (int) i;
            ++soundingGroups;
        }
        ++g.refs;
        s.sounding = true;
        return true;
    }

    void endSound (std::size_t i, int at, EventList& out) noexcept
    {
        auto& s = slots[i];
        if (! s.sounding) return;
        s.sounding = false;
        const auto key = groupIndex (s.voice);
        auto& g = groups[(std::size_t) key];
        if (--g.refs == 0)
        {
            Event e;
            e.type = Event::Type::off;
            auto off = mapped (e, s, at);
            off.voice.release = s.releaseVelocity;
            out.add (off);
            g.owner = -1;
            --soundingGroups;
        }
        else if (g.owner == (int) i)
        {
            g.owner = -1;
            for (std::size_t k = 0; k < slots.size(); ++k)
                if (slots[k].sounding && groupIndex (slots[k].voice) == key)
                {
                    g.owner = (int) k;
                    break;
                }
        }
    }

    void attack (std::size_t i, int at, const Frame& f, EventList& out) noexcept
    {
        auto& s = slots[i];
        const auto due = s.attack;
        s.attack = {};
        if (s.cancelled) return;
        const auto& conf = settings.get();
        const bool repeat = conf.enabled && which == Kind::noteRepeat;
        if (repeat && ! s.held) return;
        // A repeat may share its key/colour with another upstream voice;
        // group refcounting avoids shortening that other voice.
        const auto started = beginSound (i, at, out);
        if (repeat)
        {
            const auto interval = arpRateBeats (conf.division);
            const auto base = due.clock == Clock::beats ? due.time : f.now (Clock::beats, at);
            if (s.attacks < 32) ++s.attacks;
            if (conf.repeats == 0 || s.attacks < conf.repeats)
                s.attack = { Clock::beats, std::max (base + interval, f.now (Clock::beats, at + 1)) };
            if (started)
                s.release = { Clock::beats, std::max (base + interval * conf.gate / 100.0, f.now (Clock::beats, at + 1)) };
        }
        else if (started && conf.enabled && which == Kind::noteLength)
        {
            auto d = durationOf (conf);
            d.amount = std::max (d.amount, d.clock == Clock::beats ? f.beatStep : f.secStep);
            const auto target = f.after (at, d);
            if (conf.lengthMode == S::fixed)
                s.release = target;
            else if (conf.lengthMode == S::maximum)
                s.release = s.held ? target : f.nextSample (at);
            else
            {
                s.minimumUntil = target;
                s.release = s.held ? Deadline {} : target;
            }
        }
        if (! started && ! repeat)
        {
            s.cancelled = true;
            s.release = {};
        }
        else if (started && f.due (s.release, at))
            s.release = f.nextSample (at);
    }

    void property (std::size_t i, Event e, int at, EventList& out) noexcept
    {
        auto& s = slots[i];
        switch (e.prop)
        {
            case Prop::velocity: s.voice.velocity = e.value; break;
            case Prop::pitch: s.voice.cents = e.value; break;
            case Prop::pan: s.voice.pan = e.value; break;
            case Prop::modX: s.voice.modX = e.value; break;
            case Prop::modY: s.voice.modY = e.value; break;
        }
        if (s.sounding && groups[(std::size_t) groupIndex (s.voice)].owner == (int) i
            && out.size() + soundingGroups < EventList::capacity)
            out.add (mapped (e, s, at));
    }

    void flush (EventList& out, bool keepHeld) noexcept
    {
        for (std::size_t i = 0; i < slots.size(); ++i)
        {
            auto& s = slots[i];
            endSound (i, 0, out);
            if (keepHeld && s.active && s.held)
            {
                s.cancelled = true;
                s.attack = s.release = s.minimumUntil = {};
            }
            else
                s = {};
        }
        groups.fill ({});
        soundingGroups = 0;
        propCount = 0;
    }

    void resetRandom() noexcept
    {
        randomState = (std::uint32_t) settings.get().seed * 0x9e3779b9u ^ 0x85ebca6bu;
        if (randomState == 0) randomState = 1;
    }
    double randomUnit() noexcept
    {
        randomState ^= randomState << 13;
        randomState ^= randomState >> 17;
        randomState ^= randomState << 5;
        return randomState / 4294967296.0;
    }

    const Kind which;
    detail::Handoff<S> settings;
    std::array<Slot, maxSlots> slots {};
    std::array<Group, 16 * 128> groups {};
    std::array<PendingProperty, maxProps> properties {};
    int propCount = 0, soundingGroups = 0;
    std::uint32_t nextToken = 0, randomState = 1;
    double seconds = 0, beats = 0, expectedTick = 0;
    bool haveTransport = false, wasPlaying = false;
    std::atomic<bool> releaseRequested { false };
};
} // namespace

NoteTimingSettings defaultNoteTiming (Kind kind) noexcept
{
    S s;
    if (kind == Kind::noteDelay || kind == Kind::noteRepeat)
        s.unit = S::tempoSync;
    return s;
}

std::vector<std::uint8_t> writeNoteTiming (Kind kind, const NoteTimingSettings& s)
{
    std::vector<std::uint8_t> out;
    detail::put<std::uint32_t> (out, timingMagic);
    detail::put<std::uint32_t> (out, timingVersion);
    detail::put<std::uint32_t> (out, (std::uint32_t) kind);
    for (const auto v : { s.enabled ? 1 : 0, s.unit, s.timeMs, s.division, s.lengthMode, s.gate,
                          s.repeats, s.probability, s.jitterMs, s.velocityJitter, s.seed })
        detail::put<std::int32_t> (out, v);
    return out;
}

std::optional<NoteTimingSettings> parseNoteTiming (Kind kind, const std::vector<std::uint8_t>& bytes)
{
    if (! isNativeTimingEffect (kind)) return std::nullopt;
    detail::Reader r { bytes.data(), bytes.size() };
    if (r.u32() != timingMagic || r.u32() != timingVersion || r.u32() != (std::uint32_t) kind)
        return std::nullopt;
    S s;
    const auto enabled = r.i32();
    s.enabled = enabled != 0;
    s.unit = r.i32();
    s.timeMs = r.i32();
    s.division = r.i32();
    s.lengthMode = r.i32();
    s.gate = r.i32();
    s.repeats = r.i32();
    s.probability = r.i32();
    s.jitterMs = r.i32();
    s.velocityJitter = r.i32();
    s.seed = r.i32();
    if (r.failed || r.left() != 0 || (enabled != 0 && enabled != 1) || ! valid (s))
        return std::nullopt;
    return s;
}

std::vector<Preset> nativeTimingPresets (Kind kind)
{
    std::vector<Preset> out;
    auto add = [&] (const char* folder, const std::string& name, S s) {
        out.push_back ({ folder, name, writeNoteTiming (kind, s) });
    };
    auto s = defaultNoteTiming (kind);
    switch (kind)
    {
        case Kind::noteLength:
            for (const int ms : { 30, 60, 125, 250, 500 })
            {
                s.timeMs = ms;
                s.unit = S::milliseconds;
                s.lengthMode = S::maximum;
                add ("Maximum", std::to_string (ms) + " ms", s);
                s.lengthMode = S::fixed;
                add ("Fixed", std::to_string (ms) + " ms fixed", s);
            }
            s.lengthMode = S::minimum;
            s.timeMs = 125;
            add ("Minimum", "125 ms minimum", s);
            s.lengthMode = S::fixed;
            s.unit = S::tempoSync;
            for (int d : { 3, 5, 7, 9 })
            {
                s.division = d;
                add ("Tempo sync", std::string (arpRateName (d)) + " fixed", s);
            }
            break;
        case Kind::noteRepeat:
            for (int d : { 3, 5, 6, 7, 8, 9 })
            {
                s.division = d;
                s.repeats = 0;
                add ("While held", arpRateName (d), s);
                s.repeats = 4;
                add ("Bursts", std::string (arpRateName (d)) + " x4", s);
            }
            break;
        case Kind::noteDelay:
            s.unit = S::milliseconds;
            for (int ms : { 10, 25, 50, 100, 250, 500 })
            {
                s.timeMs = ms;
                add ("Free time", std::to_string (ms) + " ms", s);
            }
            s.unit = S::tempoSync;
            for (int d : { 3, 5, 6, 7, 8, 9 })
            {
                s.division = d;
                add ("Tempo sync", arpRateName (d), s);
            }
            break;
        case Kind::humanize:
            s.jitterMs = 3; s.velocityJitter = 5; add ("Humanize", "Tight", s);
            s.jitterMs = 10; s.velocityJitter = 10; add ("Humanize", "Subtle", s);
            s.jitterMs = 20; s.velocityJitter = 25; add ("Humanize", "Loose", s);
            s.jitterMs = 0; s.velocityJitter = 15; add ("Humanize", "Velocity only", s);
            s.jitterMs = 15; s.velocityJitter = 0; add ("Humanize", "Timing only", s);
            break;
        case Kind::noteChance:
            for (int chance : { 0, 10, 25, 50, 75, 90, 100 })
            {
                s.probability = chance;
                add ("Chance", std::to_string (chance) + "%", s);
            }
            break;
        default: break;
    }
    return out;
}

std::unique_ptr<Processor> makeTimingProcessor (Kind kind, const std::vector<std::uint8_t>& state)
{
    if (! isNativeTimingEffect (kind)) return nullptr;
    return std::make_unique<TimingProcessor> (kind, parseNoteTiming (kind, state).value_or (defaultNoteTiming (kind)));
}
} // namespace lynx::vfx
