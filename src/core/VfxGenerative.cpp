#include "core/Vfx.h"
#include "core/VfxDetail.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace lynx::vfx
{
namespace
{
using S = NoteGenerativeSettings;
constexpr std::uint32_t magic = 0x4e45474c; // "LGEN"
constexpr std::uint32_t version = 1, harmonyVersion = 2;

struct Shape { const char* name; int count; std::array<int, 4> notes; };
constexpr std::array<Shape, S::chordCount> shapes {{
    { "Major", 3, { 0, 4, 7, 0 } },
    { "Minor", 3, { 0, 3, 7, 0 } },
    { "Sus2", 3, { 0, 2, 7, 0 } },
    { "Sus4", 3, { 0, 5, 7, 0 } },
    { "Diminished", 3, { 0, 3, 6, 0 } },
    { "Augmented", 3, { 0, 4, 8, 0 } },
    { "Major 7", 4, { 0, 4, 7, 11 } },
    { "Minor 7", 4, { 0, 3, 7, 10 } },
    { "Dominant 7", 4, { 0, 4, 7, 10 } },
    { "Diminished 7", 4, { 0, 3, 6, 9 } },
    { "Power chord", 2, { 0, 7, 0, 0 } },
    { "Octave", 2, { 0, 12, 0, 0 } }
}};

bool valid (const S& s) noexcept
{
    const auto between = [] (int v, int lo, int hi) { return v >= lo && v <= hi; };
    return between (s.chord, 0, S::chordCount - 1) && between (s.inversion, 0, 3) && between (s.spread, 0, 2)
        && between (s.root, 0, 11) && between (s.scale, 0, (int) scaleChoices().size() - 1)
        && between (s.degrees, -14, 14) && between (s.chordVoices, 2, 4)
        && between (s.echoTimeMs, 1, 2000) && between (s.echoDivision, 0, arpRateCount - 1)
        && between (s.echoTaps, 1, 8) && between (s.echoDecay, 0, 100)
        && between (s.echoGate, 1, 100) && between (s.echoPitchStep, -12, 12)
        && between (s.velocityGain, 0, 200) && between (s.velocityOffset, -127, 127)
        && between (s.velocityMin, 1, 127) && between (s.velocityMax, s.velocityMin, 127)
        && between (s.compression, 0, 100) && between (s.accentEvery, 0, 16) && between (s.accentAmount, 0, 63)
        && between (s.voiceCount, 1, 16) && between (s.priority, 0, S::priorityCount - 1)
        && between (s.alternateMode, 0, S::alternateModeCount - 1) && between (s.cycleLength, 2, 8)
        && between (s.pitchStep, -24, 24) && between (s.channelStep, 1, 15);
}

constexpr bool validKey (int key) noexcept { return key >= 0 && key < 128; }
constexpr bool validVoice (const Voice& v) noexcept { return validKey (v.key) && v.colour >= 0 && v.colour < 16; }

float velocityOf (float velocity, int accent, const S& s) noexcept
{
    const double input = std::clamp ((double) (std::isfinite (velocity) ? velocity : 0.0f), 0.0, 1.0) * 127.0;
    const auto compressed = 64.0 + (input - 64.0) * (1.0 - s.compression / 100.0);
    return (float) (std::clamp (std::round (compressed * s.velocityGain / 100.0 + s.velocityOffset + accent),
                              (double) s.velocityMin, (double) s.velocityMax) / 127.0);
}

enum class Clock { none, seconds, beats };
struct Duration { Clock clock = Clock::seconds; double amount = 0.0; };
struct Deadline
{
    Clock clock = Clock::none;
    double when = 0.0;
    bool pending() const noexcept { return clock != Clock::none; }
};
struct Frame
{
    double seconds, beats, secStep, beatStep;
    int size;
    Deadline after (int offset, Duration d = {}) const noexcept
    {
        const double now = d.clock == Clock::beats ? beats + offset * beatStep : seconds + offset * secStep;
        return { d.clock, now + d.amount };
    }
    int offset (Deadline d) const noexcept
    {
        if (! d.pending()) return size;
        const double base = d.clock == Clock::beats ? beats : seconds;
        const double step = d.clock == Clock::beats ? beatStep : secStep;
        const double n = (d.when - base) / step;
        if (n <= 1.0e-7) return 0;
        if (n >= size + 1.0e-7) return size;
        return std::clamp ((int) std::ceil (n - 1.0e-7), 0, size);
    }
    bool due (Deadline d, int at) const noexcept { return d.pending() && offset (d) <= at; }
};

class GenerativeProcessor final : public Processor
{
    // Bounded ledger. All on/off pairs share one lease per output key/colour
    // because some downstream instruments cannot release individual unisons.
    // 128 inputs, up to 9 output voices/input (dry + 8 taps); cap live groups
    // at 256, and budget the current block for their future offs.
    static constexpr int maxInputs = 128, maxVoices = 9, maxGroups = 256;
    struct Output
    {
        bool used = false, sounding = false, follows = true;
        Voice voice;
        Deadline attack, release;
        Duration gate;
    };
    struct Input
    {
        bool active = false, held = false, retired = false;
        int id = 0, accent = 0;
        std::uint64_t serial = 0;
        Voice voice;
        std::array<Output, maxVoices> outputs {};
    };
    struct Group { int refs = 0, owner = -1; };

public:
    GenerativeProcessor (Kind k, S initial) : which (k), settings (initial) {}
    Kind kind() const noexcept override { return which; }
    bool configure (const std::vector<std::uint8_t>& bytes) override
    {
        if (auto s = parseNoteGenerative (which, bytes)) { settings.publish (*s); return true; }
        return false;
    }
    bool busy() const noexcept override
    {
        return panic.load (std::memory_order_relaxed)
            || std::any_of (inputs.begin(), inputs.end(), [] (const Input& v) { return v.active; });
    }
    void requestReleaseAll() noexcept override { panic.store (true, std::memory_order_release); }
    void releaseAll (EventList& out) noexcept override
    {
        panic.store (false, std::memory_order_relaxed);
        flush (out, false);
        seconds = beats = 0.0;
        haveTransport = false;
    }

    void process (const Event* in, int count, int n, const Transport& t, EventList& out) noexcept override
    {
        if (panic.exchange (false, std::memory_order_acq_rel)) flush (out, false);
        const auto old = settings.get();
        projectScale = t.projectScale; // used only for new attacks; existing output identities remain unchanged
        if (settings.take() && old != settings.get())
        {
            if (old.enabled || settings.get().enabled) flush (out, true);
            phase = accentPhase = 0;
        }
        const double sr = std::clamp (std::isfinite (t.sampleRate) && t.sampleRate > 0.0 ? t.sampleRate : 44100.0, 1.0, 1000000.0);
        const double bpm = std::clamp (std::isfinite (t.bpm) ? t.bpm : 120.0, 1.0, 1000.0);
        Frame f { seconds, beats, 1.0 / sr, bpm / (60.0 * sr), std::max (0, n) };
        const bool seek = haveTransport && t.playing && wasPlaying
                       && std::isfinite (t.ticks) && std::isfinite (expectedTick)
                       && std::abs (t.ticks - expectedTick) > 2.0;
        if (haveTransport && (seek || t.playing != wasPlaying)) flush (out, false);
        haveTransport = true;
        wasPlaying = t.playing;
        expectedTick = t.ticks + f.size * f.beatStep * 960.0;

        int next = 0, cursor = 0;
        while (cursor < f.size)
        {
            int at = next < count ? std::clamp (in[next].offset, 0, f.size - 1) : f.size;
            for (const auto& v : inputs)
                if (v.active)
                    for (const auto& o : v.outputs)
                        if (o.used)
                            at = std::min ({ at, f.offset (o.attack), f.offset (o.release) });
            if (at >= f.size) break;
            at = std::max (at, cursor);
            bool selectionChanged = false;
            while (next < count && std::clamp (in[next].offset, 0, f.size - 1) <= at)
                selectionChanged = receive (in[next++], at, f, out) || selectionChanged;

            if (selectionChanged && limiter()) reconcile (at, f);

            // Ends before attacks at the same sample, even across input slots.
            for (std::size_t i = 0; i < inputs.size(); ++i)
                if (inputs[i].active)
                    for (int j = 0; j < maxVoices; ++j)
                    {
                        auto& o = inputs[i].outputs[(std::size_t) j];
                        if (o.used && f.due (o.release, at))
                        {
                            end (i, j, at, out);
                            o = {};
                        }
                    }
            for (std::size_t i = 0; i < inputs.size(); ++i)
                if (inputs[i].active)
                    for (int j = 0; j < maxVoices; ++j)
                    {
                        auto& o = inputs[i].outputs[(std::size_t) j];
                        if (! o.used || ! f.due (o.attack, at)) continue;
                        const auto due = o.attack;
                        o.attack = {};
                        if (! begin (i, j, at, out)) { o = {}; continue; }
                        if (! o.follows)
                        {
                            // Schedule the fixed echo gate from the intended
                            // beat/second deadline; tempo changes follow beats.
                            const double oneSample = o.gate.clock == Clock::beats ? f.beatStep : f.secStep;
                            const auto minimum = f.after (at + 1, { o.gate.clock, 0 });
                            o.release = { o.gate.clock, std::max (due.when + std::max (o.gate.amount, oneSample),
                                                                 minimum.when) };
                        }
                    }
            for (auto& v : inputs)
                if (v.active && ! v.held && std::none_of (v.outputs.begin(), v.outputs.end(), [] (const Output& o) { return o.used; }))
                    v = {};
            cursor = at + 1;
        }
        seconds += f.size * f.secStep;
        beats += f.size * f.beatStep;
    }

private:
    bool limiter() const noexcept { return settings.get().enabled && which == Kind::voiceLimiter; }
    static int groupIndex (const Voice& v) noexcept { return inputId (v.key, v.colour); }
    static int ownerIndex (std::size_t i, int j) noexcept { return (int) i * maxVoices + j; }
    int find (const Event& e) const noexcept
    {
        for (std::size_t i = 0; i < inputs.size(); ++i)
        {
            const auto& v = inputs[i];
            if (v.active && v.held && v.id == e.id && v.voice.key == e.voice.key && v.voice.colour == e.voice.colour)
                return (int) i;
        }
        return -1;
    }
    static Event mapped (Event e, const Output& o, int at) noexcept
    {
        e.offset = at;
        e.output = 0;
        e.id = groupIndex (o.voice) + 1;
        e.voice = o.voice;
        return e;
    }
    void addVoice (Input& v, Voice voice, Deadline attack, bool follows = true, Duration gate = {}) noexcept
    {
        if (! validVoice (voice)) return;
        auto found = std::find_if (v.outputs.begin(), v.outputs.end(), [] (const Output& o) { return ! o.used; });
        if (found != v.outputs.end())
            *found = { true, false, follows, voice, attack, {}, gate };
    }
    void generate (Input& v, int at, const Frame& f) noexcept
    {
        const auto& s = settings.get();
        const auto now = f.after (at);
        if (! s.enabled) { addVoice (v, v.voice, now); return; }
        auto voice = v.voice;
        switch (which)
        {
            case Kind::chordGenerator:
            {
                if (s.diatonicChord)
                {
                    auto harmony = s;
                    const int count = s.chordVoices;
                    std::array<int, 4> keys {};
                    // Inversions move the lowest scale-stack voices up by one octave.
                    // Invalid pitches are omitted, not clamped to unrelated notes.
                    for (int i = 0; i < count; ++i)
                    {
                        harmony.degrees = 2 * i;
                        keys[(std::size_t) i] = diatonicKey (v.voice.key, harmony, scaleForVoice (v.voice, projectScale));
                        if (keys[(std::size_t) i] >= 0 && i < std::min (s.inversion, count - 1))
                            keys[(std::size_t) i] += 12;
                    }
                    std::sort (keys.begin(), keys.begin() + count, [] (int a, int b) {
                        return (a < 0 ? 10000 : a) < (b < 0 ? 10000 : b);
                    });
                    for (int i = 0; i < count; ++i)
                    {
                        if (keys[(std::size_t) i] < 0) continue;
                        voice.key = keys[(std::size_t) i] + (i % 2 ? 12 * s.spread : 0);
                        addVoice (v, voice, now);
                    }
                    break;
                }
                const auto& chord = shapes[(std::size_t) s.chord];
                auto notes = chord.notes;
                const int inversion = std::min (s.inversion, chord.count - 1);
                for (int i = 0; i < inversion; ++i) notes[(std::size_t) i] += 12;
                std::sort (notes.begin(), notes.begin() + chord.count);
                for (int i = 0; i < chord.count; ++i)
                {
                    voice.key = v.voice.key + notes[(std::size_t) i] + (i % 2 != 0 ? 12 * s.spread : 0);
                    addVoice (v, voice, now);
                }
                break;
            }
            case Kind::diatonicTranspose:
                voice.key = diatonicKey (voice.key, s, scaleForVoice (voice, projectScale));
                addVoice (v, voice, now);
                break;
            case Kind::noteEcho:
            {
                if (s.echoDry) addVoice (v, voice, now);
                const Duration interval = s.echoSync ? Duration { Clock::beats, arpRateBeats (s.echoDivision) }
                                                     : Duration { Clock::seconds, s.echoTimeMs / 1000.0 };
                const Duration gate { interval.clock, interval.amount * s.echoGate / 100.0 };
                double gain = 1.0;
                for (int i = 1; i <= s.echoTaps; ++i)
                {
                    gain *= s.echoDecay / 100.0;
                    if (gain <= 0.0 || v.voice.velocity <= 0.0f) continue;
                    voice = v.voice;
                    voice.velocity = (float) std::clamp (v.voice.velocity * gain, 1.0 / 127.0, 1.0);
                    voice.key += i * s.echoPitchStep;
                    addVoice (v, voice, f.after (at, { interval.clock, interval.amount * i }), false, gate);
                }
                break;
            }
            case Kind::velocityProcessor:
                v.accent = s.accentEvery != 0 && accentPhase == 0 ? s.accentAmount : 0;
                if (s.accentEvery != 0) accentPhase = (accentPhase + 1) % s.accentEvery;
                voice.velocity = velocityOf (voice.velocity, v.accent, s);
                addVoice (v, voice, now);
                break;
            case Kind::noteAlternator:
                if (s.alternateMode == S::pitchCycle) voice.key += phase * s.pitchStep;
                else voice.colour = (voice.colour + phase * s.channelStep) % 16;
                phase = (phase + 1) % s.cycleLength;
                addVoice (v, voice, now);
                break;
            case Kind::voiceLimiter: break; // batch selection after all input at this sample
            default: break;
        }
    }

    bool receive (const Event& e, int at, const Frame& f, EventList& out) noexcept
    {
        if ((e.type == Event::Type::program || e.type == Event::Type::control))
        {
            if (out.size() + liveGroups < EventList::capacity)
            {
                auto p = e;
                p.offset = at; p.output = 0;
                out.add (p);
            }
            return false;
        }
        if (! validVoice (e.voice)) return false;
        const int found = find (e);
        if (e.type == Event::Type::on)
        {
            if (found >= 0) return false;
            const auto free = std::find_if (inputs.begin(), inputs.end(), [] (const Input& v) { return ! v.active; });
            if (free == inputs.end()) return false;
            auto& v = *free;
            v = {};
            v.active = v.held = true;
            v.id = e.id;
            v.serial = ++serial;
            v.voice = e.voice;
            generate (v, at, f);
            return true;
        }
        if (found < 0) return false;
        auto& v = inputs[(std::size_t) found];
        if (e.type == Event::Type::prop)
        {
            if (! v.retired && std::isfinite (e.value))
            {
                update (v.voice, e.prop, e.value);
                for (int j = 0; j < maxVoices; ++j)
                {
                    auto& o = v.outputs[(std::size_t) j];
                    // Echo taps are snapshots of the attack; the dry path
                    // and all immediate devices track per-note expressions.
                    if (! o.used || ! o.follows) continue;
                    float value = e.value;
                    if (e.prop == Prop::velocity && settings.get().enabled && which == Kind::velocityProcessor)
                        value = velocityOf (value, v.accent, settings.get());
                    update (o.voice, e.prop, value);
                    if (o.sounding && groups[(std::size_t) groupIndex (o.voice)].owner == ownerIndex ((std::size_t) found, j)
                        && out.size() + liveGroups < EventList::capacity)
                    {
                        auto p = mapped (e, o, at);
                        p.value = value;
                        out.add (p);
                    }
                }
            }
            return false;
        }
        if (e.type != Event::Type::off) return false;
        v.held = false;
        for (auto& o : v.outputs)
            if (o.used && o.follows)
            {
                o.voice.release = e.voice.release;
                if (o.sounding) o.release = f.after (at);
                else o = {}; // zero-length attack/release at the same sample
            }
        return true;
    }

    static void update (Voice& v, Prop p, float value) noexcept
    {
        switch (p)
        {
            case Prop::velocity: v.velocity = value; break;
            case Prop::pitch: v.cents = value; break;
            case Prop::pan: v.pan = value; break;
            case Prop::modX: v.modX = value; break;
            case Prop::modY: v.modY = value; break;
        }
    }

    void reconcile (int at, const Frame& f) noexcept
    {
        const auto& s = settings.get();
        std::array<int, maxInputs> candidates {};
        int count = 0;
        for (std::size_t i = 0; i < inputs.size(); ++i)
            if (inputs[i].held && ! inputs[i].retired) candidates[(std::size_t) count++] = (int) i;
        std::sort (candidates.begin(), candidates.begin() + count, [&] (int a, int b) {
            const auto& x = inputs[(std::size_t) a];
            const auto& y = inputs[(std::size_t) b];
            if (s.priority == S::highest && x.voice.key != y.voice.key) return x.voice.key > y.voice.key;
            if (s.priority == S::lowest && x.voice.key != y.voice.key) return x.voice.key < y.voice.key;
            return s.priority == S::oldest ? x.serial < y.serial : x.serial > y.serial;
        });
        // Limit distinct MIDI key/colour groups, including overlapping unisons.
        std::array<bool, 2048> wantedKeys {};
        int wantedCount = 0;
        for (int k = 0; k < count && wantedCount < s.voiceCount; ++k)
        {
            const auto i = candidates[(std::size_t) k];
            const auto key = (std::size_t) groupIndex (inputs[(std::size_t) i].voice);
            if (! wantedKeys[key]) { wantedKeys[key] = true; ++wantedCount; }
        }
        for (auto& v : inputs)
            if (v.active)
            {
                const bool wanted = v.held && ! v.retired && wantedKeys[(std::size_t) groupIndex (v.voice)];
                auto& o = v.outputs[0];
                if (wanted && ! o.used) addVoice (v, v.voice, f.after (at));
                else if (! wanted && o.used)
                {
                    if (o.sounding) o.release = f.after (at);
                    else o = {};
                }
            }
    }

    bool begin (std::size_t i, int j, int at, EventList& out) noexcept
    {
        auto& o = inputs[i].outputs[(std::size_t) j];
        auto& g = groups[(std::size_t) groupIndex (o.voice)];
        if (g.refs == 0)
        {
            if (liveGroups >= maxGroups || out.size() + liveGroups + 2 > EventList::capacity) return false;
            Event e; e.type = Event::Type::on;
            out.add (mapped (e, o, at));
            g.owner = ownerIndex (i, j);
            ++liveGroups;
        }
        ++g.refs;
        o.sounding = true;
        return true;
    }

    void end (std::size_t i, int j, int at, EventList& out) noexcept
    {
        auto& o = inputs[i].outputs[(std::size_t) j];
        if (! o.sounding) return;
        o.sounding = false;
        const int key = groupIndex (o.voice);
        auto& g = groups[(std::size_t) key];
        if (--g.refs == 0)
        {
            Event e; e.type = Event::Type::off;
            out.add (mapped (e, o, at));
            g.owner = -1;
            --liveGroups;
        }
        else if (g.owner == ownerIndex (i, j))
        {
            g.owner = -1;
            for (std::size_t k = 0; k < inputs.size() && g.owner < 0; ++k)
                if (inputs[k].active)
                    for (int l = 0; l < maxVoices; ++l)
                    {
                        const auto& other = inputs[k].outputs[(std::size_t) l];
                        if (other.sounding && groupIndex (other.voice) == key)
                        { g.owner = ownerIndex (k, l); break; }
                    }
        }
    }

    void flush (EventList& out, bool keepHeld) noexcept
    {
        for (std::size_t i = 0; i < inputs.size(); ++i)
        {
            auto& v = inputs[i];
            if (! v.active) continue;
            for (int j = 0; j < maxVoices; ++j) end (i, j, 0, out);
            if (keepHeld && v.held)
            {
                v.retired = true;
                v.outputs.fill ({});
            }
            else v = {};
        }
        groups.fill ({});
        liveGroups = 0;
        phase = accentPhase = 0;
        if (! keepHeld) serial = 0;
    }

    ProjectScale projectScale;
    const Kind which;
    detail::Handoff<S> settings;
    std::array<Input, maxInputs> inputs {};
    std::array<Group, 2048> groups {};
    int liveGroups = 0, phase = 0, accentPhase = 0;
    std::uint64_t serial = 0;
    std::atomic<bool> panic { false };
    double seconds = 0.0, beats = 0.0, expectedTick = 0.0;
    bool haveTransport = false, wasPlaying = false;
};
} // namespace

const char* generativeChordName (int chord) noexcept
{
    return shapes[(std::size_t) std::clamp (chord, 0, S::chordCount - 1)].name;
}
const char* generativePriorityName (int priority) noexcept
{
    constexpr std::array names { "Newest", "Oldest", "Highest", "Lowest" };
    return names[(std::size_t) std::clamp (priority, 0, S::priorityCount - 1)];
}
const char* generativeAlternateModeName (int mode) noexcept
{
    return mode == S::channelCycle ? "MIDI channel" : "Pitch";
}
ProjectScale effectiveScale (const S& s, ProjectScale project) noexcept
{
    if (s.followProjectKey && project.valid()) return project;
    if (s.root < 0 || s.root > 11 || s.scale < 0 || s.scale >= (int) scaleChoices().size()) return {};
    return { s.root, scaleChoices()[(std::size_t) s.scale].mask };
}
int diatonicKey (int key, const S& s, ProjectScale project) noexcept
{
    const auto scale = effectiveScale (s, project);
    if (! validKey (key) || ! scale.valid() || s.degrees < -14 || s.degrees > 14) return -1;
    const auto inScale = [&] (int k) { return validKey (k) && (scale.mask & (1u << ((k - scale.root + 12) % 12))) != 0; };
    if (! inScale (key))
    {
        if (s.blockOutside) return -1;
        for (int d = 1; d <= 12; ++d)
        {
            if (inScale (key - d)) { key -= d; break; }
            if (inScale (key + d)) { key += d; break; }
        }
    }
    const int step = s.degrees < 0 ? -1 : 1;
    int remain = std::abs (s.degrees);
    while (remain > 0)
    {
        key += step;
        if (! validKey (key)) return -1;
        if (inScale (key)) --remain;
    }
    return key;
}

S defaultNoteGenerative (Kind) noexcept { return {}; }

std::vector<std::uint8_t> writeNoteGenerative (Kind kind, const S& s)
{
    std::vector<std::uint8_t> out;
    detail::put<std::uint32_t> (out, magic);
    const bool extended = s.followProjectKey || s.diatonicChord || s.chordVoices != 3;
    detail::put<std::uint32_t> (out, extended ? harmonyVersion : version);
    detail::put<std::uint32_t> (out, (std::uint32_t) kind);
    for (const int v : { s.enabled ? 1 : 0, s.chord, s.inversion, s.spread, s.root, s.scale, s.degrees, s.blockOutside ? 1 : 0,
                         s.echoSync ? 1 : 0, s.echoDry ? 1 : 0, s.echoTimeMs, s.echoDivision, s.echoTaps, s.echoDecay,
                         s.echoGate, s.echoPitchStep, s.velocityGain, s.velocityOffset, s.velocityMin, s.velocityMax,
                         s.compression, s.accentEvery, s.accentAmount, s.voiceCount, s.priority, s.alternateMode,
                         s.cycleLength, s.pitchStep, s.channelStep })
        detail::put<std::int32_t> (out, v);
    if (extended)
        for (const int v : { s.followProjectKey ? 1 : 0, s.diatonicChord ? 1 : 0, s.chordVoices })
            detail::put<std::int32_t> (out, v);
    return out;
}

std::optional<S> parseNoteGenerative (Kind kind, const std::vector<std::uint8_t>& bytes)
{
    if (! isNativeGenerativeEffect (kind)) return {};
    detail::Reader r { bytes.data(), bytes.size() };
    if (r.u32() != magic) return {};
    const auto ver = r.u32();
    if ((ver != version && ver != harmonyVersion) || r.u32() != (std::uint32_t) kind) return {};
    S s;
    const auto enabled = r.i32();
    s.chord = r.i32(); s.inversion = r.i32(); s.spread = r.i32();
    s.root = r.i32(); s.scale = r.i32(); s.degrees = r.i32();
    const auto block = r.i32(), sync = r.i32(), dry = r.i32();
    s.echoTimeMs = r.i32(); s.echoDivision = r.i32(); s.echoTaps = r.i32(); s.echoDecay = r.i32();
    s.echoGate = r.i32(); s.echoPitchStep = r.i32();
    s.velocityGain = r.i32(); s.velocityOffset = r.i32(); s.velocityMin = r.i32(); s.velocityMax = r.i32();
    s.compression = r.i32(); s.accentEvery = r.i32(); s.accentAmount = r.i32();
    s.voiceCount = r.i32(); s.priority = r.i32(); s.alternateMode = r.i32();
    s.cycleLength = r.i32(); s.pitchStep = r.i32(); s.channelStep = r.i32();
    for (int flag : { enabled, block, sync, dry }) if (flag != 0 && flag != 1) return {};
    s.enabled = enabled != 0; s.blockOutside = block != 0; s.echoSync = sync != 0; s.echoDry = dry != 0;
    if (ver == harmonyVersion)
    {
        const auto follow = r.i32(), diatonic = r.i32();
        s.chordVoices = r.i32();
        if ((follow != 0 && follow != 1) || (diatonic != 0 && diatonic != 1)) return {};
        s.followProjectKey = follow != 0;
        s.diatonicChord = diatonic != 0;
    }
    if (r.failed || r.left() != 0 || ! valid (s)) return {};
    return s;
}

std::unique_ptr<Processor> makeGenerativeProcessor (Kind kind, const std::vector<std::uint8_t>& bytes)
{
    if (! isNativeGenerativeEffect (kind)) return nullptr;
    return std::make_unique<GenerativeProcessor> (kind, parseNoteGenerative (kind, bytes).value_or (defaultNoteGenerative (kind)));
}

std::vector<Preset> nativeGenerativePresets (Kind kind)
{
    if (! isNativeGenerativeEffect (kind)) return {};
    std::vector<Preset> result;
    auto s = defaultNoteGenerative (kind);
    const auto add = [&] (const char* folder, const std::string& name) { result.push_back ({ folder, name, writeNoteGenerative (kind, s) }); };
    switch (kind)
    {
        case Kind::chordGenerator:
            for (int i = 0; i < S::chordCount; ++i) { s.chord = i; add ("Chords", generativeChordName (i)); }
            s.chord = S::minor7; s.spread = 1; add ("Voicings", "Open minor 7");
            s.chord = S::major7; s.inversion = 1; add ("Voicings", "Open inverted major 7");
            s = defaultNoteGenerative (kind); s.diatonicChord = true; s.followProjectKey = true;
            add ("Project harmony", "Scale triads");
            s.chordVoices = 4; add ("Project harmony", "Scale sevenths");
            break;
        case Kind::diatonicTranspose:
            for (int scale = 1; scale <= 4; ++scale)
                for (int degree : { -2, 2, 4 })
                {
                    s.scale = scale; s.degrees = degree;
                    add (scaleChoices()[(std::size_t) scale].name, (degree > 0 ? "+" : "") + std::to_string (degree) + " degrees");
                }
            s = defaultNoteGenerative (kind); s.followProjectKey = true;
            add ("Project harmony", "Third above");
            s.degrees = 4; add ("Project harmony", "Fifth above");
            break;
        case Kind::noteEcho:
            add ("Echo", "Three taps");
            s.echoDry = false; s.echoTaps = 4; s.echoPitchStep = 12; s.echoDecay = 70; add ("Echo", "Octave staircase");
            s.echoSync = false; s.echoTimeMs = 100; s.echoPitchStep = 0; s.echoTaps = 2; add ("Echo", "Short double");
            s.echoSync = true; s.echoDivision = 11; s.echoTaps = 6; s.echoDecay = 75; add ("Echo", "Dotted cascade");
            break;
        case Kind::velocityProcessor:
            add ("Dynamics", "Unity");
            s.compression = 50; add ("Dynamics", "Compression");
            s = {}; s.velocityMin = 80; s.velocityMax = 110; add ("Dynamics", "Tight range");
            s = {}; s.accentEvery = 4; s.accentAmount = 20; add ("Dynamics", "Every fourth accent");
            break;
        case Kind::voiceLimiter:
            for (int i = 0; i < S::priorityCount; ++i) { s.priority = i; add ("Mono", generativePriorityName (i)); }
            s.priority = S::newest; s.voiceCount = 4; add ("Poly", "Four voices");
            s.voiceCount = 8; add ("Poly", "Eight voices");
            break;
        case Kind::noteAlternator:
            add ("Pitch", "Octave alternation");
            s.pitchStep = -12; add ("Pitch", "Lower octave");
            s.pitchStep = 7; s.cycleLength = 3; add ("Pitch", "Fifth staircase");
            s.alternateMode = S::channelCycle; s.cycleLength = 4; add ("Channels", "Four-channel round robin");
            break;
        default: break;
    }
    return result;
}
} // namespace lynx::vfx
