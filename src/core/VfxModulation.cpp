#include "core/Vfx.h"
#include "core/VfxDetail.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace lynx::vfx
{
namespace
{
constexpr std::uint32_t magic = 0x444f4d4c; // LMOD
bool valid (const ModulationSettings& s) noexcept
{
    auto in = [] (int v, int lo, int hi) { return v >= lo && v <= hi; };
    return in (s.cc, 0, 119) && in (s.sourceCc, 0, 119) && in (s.channel, 0, 15)
        && in (s.division, 0, arpRateCount - 1) && in (s.rateMilliHz, 20, 20000)
        && in (s.wave, 0, 3) && in (s.minimum, 0, 127) && in (s.maximum, 0, 127)
        && in (s.stepCount, 1, 16) && in (s.attackMs, 0, 10000) && in (s.decayMs, 0, 10000)
        && in (s.sustain, 0, 127) && in (s.releaseMs, 0, 10000) && s.seed > 0
        && std::all_of (s.steps.begin(), s.steps.end(), [&] (int v) { return in (v, 0, 127); });
}
double randomValue (std::uint64_t cycle, int seed) noexcept
{
    auto x = cycle ^ ((std::uint64_t) (unsigned) seed << 32);
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    x ^= x >> 31;
    return (double) (x >> 40) / 16777215.0;
}
double unitPhase (double x) noexcept { return x - std::floor (x); }

class Modulator final : public Processor
{
public:
    Modulator (Kind k, ModulationSettings s) : which (k), state (s), cfg (s),
        lo ((double) s.minimum), hi ((double) s.maximum) {}
    Kind kind() const noexcept override { return which; }
    bool configure (const std::vector<std::uint8_t>& bytes) override
    {
        if (auto parsed = parseModulation (which, bytes)) { state.publish (*parsed); return true; }
        return false;
    }
    bool busy() const noexcept override
    {
        return cfg.enabled && (which == Kind::midiLfo || which == Kind::midiRandom || which == Kind::midiSteps
            || (which == Kind::midiEnvelope && (heldCount > 0 || envStage != idle || last != cfg.minimum)));
    }
    void requestReleaseAll() noexcept override { reset.store (true, std::memory_order_release); }
    void releaseAll (EventList&) noexcept override
    {
        held.fill ({}); heldCount = 0; phase = 0; envStage = idle; envelope = 0; last = -1; untilUpdate = 0;
    }
    void process (const Event* events, int count, int n, const Transport& t, EventList& out) noexcept override
    {
        if (reset.exchange (false, std::memory_order_acq_rel)) releaseAll (out);
        if (state.take())
        {
            const auto next = state.get();
            if (next.cc != cfg.cc || next.channel != cfg.channel || next.enabled != cfg.enabled)
                last = -1;
            cfg = next; // gate ledger survives settings changes; no note is killed by modulation edits
        }
        const double sr = std::isfinite (t.sampleRate) ? std::clamp (t.sampleRate, 1000.0, 768000.0) : 48000.0;
        const double bpm = std::isfinite (t.bpm) ? std::clamp (t.bpm, 1.0, 999.0) : 120.0;
        const double perSample = bpm * 960.0 / (60.0 * sr);
        const double tick = std::isfinite (t.ticks) ? std::clamp (t.ticks, -1.0e12, 1.0e12) : 0.0;
        const int interval = std::max (1, (int) (sr / 150.0)); // at most 150 changed MIDI values/sec per generator
        const double period = arpRateBeats (cfg.division) * 960.0;
        const double inc = cfg.sync ? perSample / period : (double) cfg.rateMilliHz / (1000.0 * sr);
        if (cfg.sync && t.playing) phase = tick / period;
        const double slew = 1.0 - std::exp (-1.0 / (0.020 * sr));
        int pos = 0;
        auto map = [&] (double v) { return (int) std::lround (std::clamp (lo + (hi - lo) * std::clamp (v, 0.0, 1.0), 0.0, 127.0)); };
        auto emit = [&] (int value, int offset, int reserved) {
            if (out.size() + reserved >= EventList::capacity || value == last) return;
            out.add (controlEvent (cfg.cc, cfg.channel, (float) value / 127.0f, offset));
            last = value;
        };
        auto handle = [&] (const Event& e) {
            if (which == Kind::midiEnvelope)
            {
                if (e.type == Event::Type::on) gate (e.id, e.voice.key, e.voice.colour, true);
                else if (e.type == Event::Type::off) gate (e.id, e.voice.key, e.voice.colour, false);
            }
            if (cfg.enabled && which == Kind::midiCcMap && e.type == Event::Type::control
                && e.voice.key == cfg.sourceCc && std::isfinite (e.value))
            {
                if (cfg.passSource && out.size() + (count - pos) + 1 < EventList::capacity) out.add (e);
                auto value = (int) std::lround (cfg.minimum + (cfg.maximum - cfg.minimum) * std::clamp (e.value, 0.0f, 1.0f));
                if (out.size() < EventList::capacity) out.add (controlEvent (cfg.cc, cfg.channel, (float) value / 127.0f, e.offset));
                return;
            }
            if (out.size() < EventList::capacity) out.add (e);
        };
        if (which == Kind::midiCcMap)
        {
            for (; pos < count;) { const auto& e = events[pos++]; handle (e); }
            return;
        }
        for (int i = 0; i < n; ++i)
        {
            while (pos < count && events[pos].offset <= i) { const auto& e = events[pos++]; handle (e); }
            if (which == Kind::midiEnvelope) advanceEnvelope (sr);
            lo += ((double) cfg.minimum - lo) * slew;
            hi += ((double) cfg.maximum - hi) * slew;
            if (cfg.enabled && (--untilUpdate <= 0 || last < 0))
            {
                untilUpdate = interval;
                double value = 0;
                const auto f = unitPhase (phase);
                switch (which)
                {
                    case Kind::midiLfo:
                        switch (cfg.wave)
                        {
                            case ModulationSettings::triangle: value = 1 - std::abs (2 * f - 1); break;
                            case ModulationSettings::saw: value = f; break;
                            case ModulationSettings::square: value = f < .5 ? 1 : 0; break;
                            default: value = .5 - .5 * std::cos (6.283185307179586 * f); break;
                        }
                        break;
                    case Kind::midiEnvelope: value = envelope; break;
                    case Kind::midiRandom:
                        value = randomValue ((std::uint64_t) (std::int64_t) std::floor (phase), cfg.seed); break;
                    case Kind::midiSteps:
                    {
                        const auto step = (std::int64_t) std::floor (phase);
                        const auto index = (step % cfg.stepCount + cfg.stepCount) % cfg.stepCount;
                        value = cfg.steps[(std::size_t) index] / 127.0; break;
                    }
                    default: break;
                }
                emit (map (value), i, count - pos);
            }
            phase += inc;
            // Keep the free clock in an exactly representable, bounded range.
            if (phase > 1.0e12) phase = 0;
        }
        for (; pos < count;) { const auto& e = events[pos++]; handle (e); }
    }
private:
    struct Held { bool used = false; int id = 0, key = 0, channel = 0; };
    enum Stage { idle, attack, decay, sustain, release };
    void gate (int id, int key, int channel, bool on) noexcept
    {
        auto existing = std::find_if (held.begin(), held.end(), [&] (const Held& h) { return h.used && h.id == id && h.key == key && h.channel == channel; });
        if (on)
        {
            if (existing != held.end()) return;
            auto free = std::find_if (held.begin(), held.end(), [] (const Held& h) { return ! h.used; });
            if (free == held.end()) return;
            *free = { true, id, key, channel };
            if (heldCount++ == 0) { envStage = attack; stageStart = envelope; stageTime = 0; untilUpdate = 0; }
        }
        else if (existing != held.end())
        {
            existing->used = false;
            if (--heldCount == 0) { envStage = release; stageStart = envelope; stageTime = 0; untilUpdate = 0; }
        }
    }
    void advanceEnvelope (double sr) noexcept
    {
        const double targetSustain = cfg.sustain / 127.0;
        for (int limit = 0; limit < 3; ++limit)
        {
            const auto ms = envStage == attack ? cfg.attackMs : envStage == decay ? cfg.decayMs : cfg.releaseMs;
            if (envStage == idle) { envelope = 0; return; }
            if (envStage == sustain) { envelope = targetSustain; return; }
            const auto target = envStage == attack ? 1.0 : envStage == decay ? targetSustain : 0.0;
            const auto duration = sr * ms / 1000.0;
            if (duration > 0 && stageTime < duration)
            {
                stageTime = std::min (duration, stageTime + 1);
                envelope = stageStart + (target - stageStart) * stageTime / duration;
                if (stageTime < duration) return;
            }
            envelope = target; stageStart = target; stageTime = 0;
            envStage = envStage == attack ? decay : envStage == decay ? sustain : idle;
            if (duration > 0) return;
        }
    }

    const Kind which;
    detail::Handoff<ModulationSettings> state;
    ModulationSettings cfg;
    double lo = 0, hi = 127, phase = 0, envelope = 0, stageStart = 0, stageTime = 0;
    Stage envStage = idle;
    std::array<Held, 256> held {};
    int heldCount = 0, untilUpdate = 0, last = -1;
    std::atomic<bool> reset { false };
};
}
ModulationSettings defaultModulation (Kind kind) noexcept
{
    ModulationSettings s;
    if (kind == Kind::midiSteps || kind == Kind::midiRandom) s.division = 7;
    return s;
}
std::vector<std::uint8_t> writeModulation (Kind kind, const ModulationSettings& s)
{
    std::vector<std::uint8_t> out;
    detail::put<std::uint32_t> (out, magic);
    detail::put<std::uint32_t> (out, 1);
    detail::put<std::uint32_t> (out, (std::uint32_t) kind);
    for (int v : { (int) s.enabled, (int) s.sync, (int) s.passSource, s.cc, s.channel, s.sourceCc,
                   s.division, s.rateMilliHz, s.wave, s.minimum, s.maximum, s.seed, s.stepCount,
                   s.attackMs, s.decayMs, s.sustain, s.releaseMs })
        detail::put<std::int32_t> (out, v);
    for (int v : s.steps) detail::put<std::int32_t> (out, v);
    return out;
}
std::optional<ModulationSettings> parseModulation (Kind kind, const std::vector<std::uint8_t>& bytes)
{
    if (! isNativeModulationEffect (kind)) return {};
    detail::Reader r { bytes.data(), bytes.size() };
    if (r.u32() != magic || r.u32() != 1 || r.u32() != (std::uint32_t) kind) return {};
    ModulationSettings s;
    const auto enabled = r.i32(), sync = r.i32(), pass = r.i32();
    if ((enabled != 0 && enabled != 1) || (sync != 0 && sync != 1) || (pass != 0 && pass != 1)) return {};
    s.enabled = enabled != 0; s.sync = sync != 0; s.passSource = pass != 0;
    for (int* v : { &s.cc, &s.channel, &s.sourceCc, &s.division, &s.rateMilliHz, &s.wave, &s.minimum,
                    &s.maximum, &s.seed, &s.stepCount, &s.attackMs, &s.decayMs, &s.sustain, &s.releaseMs })
        *v = r.i32();
    for (int& v : s.steps) v = r.i32();
    return ! r.failed && r.left() == 0 && valid (s) ? std::optional<ModulationSettings> (s) : std::nullopt;
}
std::unique_ptr<Processor> makeModulationProcessor (Kind k, const std::vector<std::uint8_t>& bytes)
{
    if (! isNativeModulationEffect (k)) return {};
    return std::make_unique<Modulator> (k, parseModulation (k, bytes).value_or (defaultModulation (k)));
}
std::vector<Preset> nativeModulationPresets (Kind k)
{
    if (! isNativeModulationEffect (k)) return {};
    auto s = defaultModulation (k);
    std::vector<Preset> result { { "Modulation", "Default", writeModulation (k, s) } };
    s.minimum = 40; s.maximum = 95;
    result.push_back ({ "Modulation", "Narrow range", writeModulation (k, s) });
    s.minimum = 127; s.maximum = 0;
    result.push_back ({ "Modulation", "Inverted range", writeModulation (k, s) });
    return result;
}
} // namespace lynx::vfx
