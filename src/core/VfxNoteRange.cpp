#include "core/Vfx.h"
#include "core/VfxDetail.h"
#include "core/NoteFxPitchV1.h"

#include <cstdlib>

namespace lynx::vfx
{
namespace
{
constexpr std::uint32_t rangeMagic = 0x474e524c; // "LRNG"
constexpr std::uint32_t transposeMagic = 0x52544e4c; // "LNTR"
constexpr std::uint32_t scaleMagic = 0x4c43534c; // "LSCL"
constexpr std::uint32_t mapMagic = 0x50414d4c; // "LMAP"
constexpr std::uint32_t rangeVersion = 1; // also used for the initial version of each V2 native format
namespace pitch = lynx::notefxv1;

pitch::Range rangeOf (const NoteRangeSettings& s) noexcept
{
    return { s.low, s.high, s.fold ? pitch::RangeMode::fold : pitch::RangeMode::block };
}

pitch::Scale scaleOf (const ScaleQuantizerSettings& s) noexcept
{
    return { s.root, s.mask, s.block ? pitch::ScaleMode::block : pitch::ScaleMode::nearest, s.preferHigher };
}
pitch::PitchMap mapOf (const PitchMapSettings& s) noexcept
{
    return { s.root, s.offsets, s.mask };
}

struct PitchConfiguration
{
    pitch::KeyTable table;
    std::optional<pitch::Scale> follow; // only enabled project-follow quantizers
};

std::optional<PitchConfiguration> tableOf (Kind kind, const std::vector<std::uint8_t>& state)
{
    pitch::Chain chain;
    chain.size = 1;
    auto& stage = chain.stages[0];
    std::optional<pitch::Scale> follow;
    switch (kind)
    {
        case Kind::noteRange:
        {
            const auto s = parseNoteRange (state);
            if (! s) return std::nullopt;
            stage.kind = pitch::Kind::range;
            stage.range = rangeOf (*s);
            stage.bypass = ! s->enabled;
            break;
        }
        case Kind::noteTranspose:
        {
            const auto s = parseNoteTranspose (state);
            if (! s) return std::nullopt;
            stage.kind = pitch::Kind::transpose;
            stage.transpose = { s->semitones };
            stage.bypass = ! s->enabled;
            break;
        }
        case Kind::scaleQuantizer:
        {
            const auto s = parseScaleQuantizer (state);
            if (! s) return std::nullopt;
            stage.kind = pitch::Kind::scale;
            stage.scale = scaleOf (*s);
            stage.bypass = ! s->enabled;
            if (s->enabled && s->followProjectKey) follow = stage.scale;
            break;
        }
        case Kind::pitchMap:
        {
            const auto s = parsePitchMap (state);
            if (! s) return std::nullopt;
            stage.kind = pitch::Kind::pitchMap;
            stage.pitchMap = mapOf (*s);
            stage.bypass = ! s->enabled;
            break;
        }
        default: return std::nullopt;
    }
    if (auto table = pitch::compile (chain))
        return PitchConfiguration { *table, follow };
    return {};
}

// One real-time event adapter for all native pitch effects. Maps are compiled
// before publication; only the fixed table and bounded note ledger run on the audio thread.
class NativePitchProcessor final : public Processor
{
public:
    NativePitchProcessor (Kind kind, PitchConfiguration configuration) : which (kind), settings (configuration),
                                                                         appliedFollow (configuration.follow)
    {
        voices.configureTable (settings.get().table, [] (const pitch::Output&) noexcept {});
    }

    Kind kind() const noexcept override { return which; }
    bool configure (const std::vector<std::uint8_t>& state) override
    {
        const auto table = tableOf (which, state);
        if (! table)
            return false;
        settings.publish (*table);
        return true;
    }

    bool busy() const noexcept override { return voices.activeInputs() > 0 || panic.load (std::memory_order_relaxed); }
    void requestReleaseAll() noexcept override { panic.store (true, std::memory_order_release); }
    void releaseAll (EventList& out) noexcept override
    {
        voices.reset ([&] (const pitch::Output& v) noexcept { emitOff (v, 0, 0.5f, out); });
    }

    void process (const Event* in, int count, int, const Transport& transport, EventList& out) noexcept override
    {
        if (panic.exchange (false, std::memory_order_acq_rel)) releaseAll (out);
        if (settings.take())
        {
            const auto emit = [&] (const pitch::Output& v) noexcept { emitOff (v, 0, 0.5f, out); };
            if (appliedFollow != settings.get().follow) voices.retire (emit);
            appliedFollow = settings.get().follow;
            voices.configureTable (settings.get().table, emit);
        }
        // Resolve source-specific harmony for new attacks only. The held-note
        // ledger remains unchanged, even if two clips use different keys.
        for (int i = 0; i < count; ++i)
        {
            const auto& e = in[i];
            // The host gives each processor an empty, bounded output list. Reserve
            // room for the offs of tracked inputs, including after a map change.
            // Under overload, skip new ons/expressions rather than dropping releases.
            const auto room = EventList::capacity - out.size();
            const auto reserved = (int) voices.activeInputs();
            if ((e.type == Event::Type::program || e.type == Event::Type::control))
            {
                if (room <= reserved) continue;
                auto p = e;
                p.output = 0;
                out.add (p);
                continue;
            }

            // Patcher gives each upstream note its own input ID. The final MIDI
            // endpoint is key/colour-addressed, so folded unisons share a lifetime.
            const pitch::Input input { 0, e.voice.colour, e.voice.key, (std::uint64_t) (std::uint32_t) e.id + 1 };
            if (e.type == Event::Type::on)
            {
                if (room <= reserved + 1) continue;
                auto scale = appliedFollow;
                const auto key = scaleForVoice (e.voice, transport.projectScale);
                if (scale && key.valid())
                {
                    scale->root = key.root; scale->mask = key.mask;
                }
                else scale.reset();
                const auto r = scale ? voices.noteOnMapped (input, pitch::applyScale (input.key, *scale))
                                     : voices.noteOn (input);
                if (r.emits())
                    out.add (mapped (e, r.output));
            }
            else if (e.type == Event::Type::off)
            {
                const auto r = voices.noteOff (input);
                if (r.emits())
                    out.add (mapped (e, r.output));
            }
            else if (e.type == Event::Type::prop && room > reserved)
                if (const auto v = voices.expression (input))
                    out.add (mapped (e, *v));
        }
    }

private:
    static Event mapped (Event e, const pitch::Output& v) noexcept
    {
        e.output = 0;
        e.id = inputId (v.key, v.channel) + 1;
        e.voice.key = v.key;
        e.voice.colour = v.channel;
        return e;
    }
    static void emitOff (const pitch::Output& v, int offset, float release, EventList& out) noexcept
    {
        Event e;
        e.type = Event::Type::off;
        e.offset = offset;
        e.voice.release = release;
        out.add (mapped (e, v));
    }

    const Kind which;
    std::atomic<bool> panic { false };
    detail::Handoff<PitchConfiguration> settings;
    std::optional<pitch::Scale> appliedFollow;
    pitch::Processor<512> voices { pitch::Voices::mergeMidi };
};
} // namespace

std::vector<std::uint8_t> writeNoteRange (const NoteRangeSettings& s)
{
    std::vector<std::uint8_t> out;
    detail::put<std::uint32_t> (out, rangeMagic);
    detail::put<std::uint32_t> (out, s.enabled ? rangeVersion : 2);
    detail::put<std::int32_t> (out, s.low);
    detail::put<std::int32_t> (out, s.high);
    detail::put<std::int32_t> (out, s.fold ? 1 : 0);
    if (! s.enabled) detail::put<std::int32_t> (out, 0);
    return out;
}

std::optional<NoteRangeSettings> parseNoteRange (const std::vector<std::uint8_t>& state)
{
    detail::Reader r { state.data(), state.size() };
    if (r.u32() != rangeMagic) return std::nullopt;
    const auto version = r.u32();
    if (version != rangeVersion && version != 2) return std::nullopt;
    const auto low = r.i32(), high = r.i32(), fold = r.i32();
    const auto enabled = version == 2 ? r.i32() : 1;
    const NoteRangeSettings s { low, high, fold != 0, enabled != 0 };
    if (r.failed || r.left() != 0 || (fold != 0 && fold != 1) || (enabled != 0 && enabled != 1) || ! rangeOf (s).valid())
        return std::nullopt;
    return s;
}

std::vector<Preset> noteRangePresets()
{
    std::vector<Preset> out;
    for (const bool fold : { false, true })
        for (int octave = 0; octave <= 8; ++octave)
            for (int width : { 1, 2 })
            {
                const int low = octave * 12;
                const int high = low + width * 12 - 1;
                if (high > 127)
                    continue;
                // MIDI 60 = C4 (as the VFX editor displays).
                const std::string name = (fold ? "Fold " : "Block ") + std::string ("C") + std::to_string (octave - 1)
                                         + " / " + std::to_string (width) + (width == 1 ? " octave" : " octaves");
                out.push_back ({ fold ? "Fold" : "Block", name, writeNoteRange ({ low, high, fold }) });
            }
    return out;
}

std::vector<std::uint8_t> writeNoteTranspose (const NoteTransposeSettings& s)
{
    std::vector<std::uint8_t> out;
    detail::put<std::uint32_t> (out, transposeMagic);
    detail::put<std::uint32_t> (out, rangeVersion);
    detail::put<std::int32_t> (out, s.semitones);
    detail::put<std::int32_t> (out, s.enabled ? 1 : 0);
    return out;
}

std::optional<NoteTransposeSettings> parseNoteTranspose (const std::vector<std::uint8_t>& state)
{
    detail::Reader r { state.data(), state.size() };
    if (r.u32() != transposeMagic || r.u32() != rangeVersion)
        return std::nullopt;
    const auto semitones = r.i32(), enabled = r.i32();
    if (r.failed || r.left() != 0 || (enabled != 0 && enabled != 1) || ! pitch::Transpose { semitones }.valid())
        return std::nullopt;
    return NoteTransposeSettings { semitones, enabled != 0 };
}

std::vector<std::uint8_t> writeScaleQuantizer (const ScaleQuantizerSettings& s)
{
    std::vector<std::uint8_t> out;
    detail::put<std::uint32_t> (out, scaleMagic);
    detail::put<std::uint32_t> (out, s.followProjectKey ? 2 : rangeVersion);
    detail::put<std::int32_t> (out, s.root);
    detail::put<std::uint32_t> (out, s.mask);
    for (const bool flag : { s.block, s.preferHigher, s.enabled })
        detail::put<std::int32_t> (out, flag ? 1 : 0);
    if (s.followProjectKey) detail::put<std::int32_t> (out, 1);
    return out;
}

std::optional<ScaleQuantizerSettings> parseScaleQuantizer (const std::vector<std::uint8_t>& state)
{
    detail::Reader r { state.data(), state.size() };
    if (r.u32() != scaleMagic) return std::nullopt;
    const auto version = r.u32();
    if (version != rangeVersion && version != 2) return std::nullopt;
    const auto root = r.i32();
    const auto mask = r.u32();
    const auto block = r.i32(), higher = r.i32(), enabled = r.i32();
    const auto follow = version == 2 ? r.i32() : 0;
    if (r.failed || r.left() != 0 || mask > pitch::chromatic
        || (block != 0 && block != 1) || (higher != 0 && higher != 1) || (enabled != 0 && enabled != 1)
        || (follow != 0 && follow != 1))
        return std::nullopt;
    const ScaleQuantizerSettings s { root, (std::uint16_t) mask, block != 0, higher != 0, enabled != 0, follow != 0 };
    if (! scaleOf (s).valid()) return std::nullopt;
    return s;
}

std::vector<std::uint8_t> writePitchMap (const PitchMapSettings& s)
{
    std::vector<std::uint8_t> out;
    detail::put<std::uint32_t> (out, mapMagic);
    detail::put<std::uint32_t> (out, rangeVersion);
    detail::put<std::int32_t> (out, s.root);
    detail::put<std::uint32_t> (out, s.mask);
    detail::put<std::int32_t> (out, s.enabled ? 1 : 0);
    for (const auto offset : s.offsets)
        detail::put<std::int32_t> (out, offset);
    return out;
}

std::optional<PitchMapSettings> parsePitchMap (const std::vector<std::uint8_t>& state)
{
    detail::Reader r { state.data(), state.size() };
    if (r.u32() != mapMagic || r.u32() != rangeVersion)
        return std::nullopt;
    const auto root = r.i32();
    const auto mask = r.u32();
    const auto enabled = r.i32();
    if (r.failed || mask > pitch::chromatic || (enabled != 0 && enabled != 1))
        return std::nullopt;
    PitchMapSettings s;
    s.root = root;
    s.mask = (std::uint16_t) mask;
    s.enabled = enabled != 0;
    for (auto& offset : s.offsets)
        offset = r.i32();
    if (r.failed || r.left() != 0 || ! mapOf (s).valid())
        return std::nullopt;
    return s;
}

const std::array<ScaleChoice, 16>& scaleChoices() noexcept
{
    // Bit positions are semitones above the selected root (not absolute MIDI pitch).
    static constexpr std::array<ScaleChoice, 16> scales {{
        { "Chromatic", 0x0fff },
        { "Major", 0x0ab5 },             // 0 2 4 5 7 9 11
        { "Natural minor", 0x05ad },     // 0 2 3 5 7 8 10
        { "Harmonic minor", 0x09ad },    // 0 2 3 5 7 8 11
        { "Melodic minor", 0x0aad },     // 0 2 3 5 7 9 11 (ascending)
        { "Dorian", 0x06ad },            // 0 2 3 5 7 9 10
        { "Phrygian", 0x05ab },          // 0 1 3 5 7 8 10
        { "Lydian", 0x0ad5 },            // 0 2 4 6 7 9 11
        { "Mixolydian", 0x06b5 },        // 0 2 4 5 7 9 10
        { "Locrian", 0x056b },           // 0 1 3 5 6 8 10
        { "Major pentatonic", 0x0295 },  // 0 2 4 7 9
        { "Minor pentatonic", 0x04a9 },  // 0 3 5 7 10
        { "Blues", 0x04e9 },             // 0 3 5 6 7 10
        { "Whole tone", 0x0555 },        // 0 2 4 6 8 10
        { "Diminished W-H", 0x0b6d },    // 0 2 3 5 6 8 9 11
        { "Diminished H-W", 0x06db }     // 0 1 3 4 6 7 9 10
    }};
    return scales;
}

std::vector<Preset> nativePitchPresets (Kind kind)
{
    if (kind == Kind::noteRange)
        return noteRangePresets();
    std::vector<Preset> out;
    if (kind == Kind::noteTranspose)
    {
        for (const int semitones : { -24, -12, -7, -5, -2, -1, 0, 1, 2, 5, 7, 12, 24 })
        {
            const auto name = semitones == 0 ? std::string ("Unison") : (semitones > 0 ? "+" : "") + std::to_string (semitones) + " semitones";
            out.push_back ({ std::abs (semitones) == 12 || std::abs (semitones) == 24 ? "Octaves" : "Intervals",
                             name, writeNoteTranspose ({ semitones, true }) });
        }
    }
    else if (kind == Kind::scaleQuantizer)
    {
        out.push_back ({ "Project harmony", "Project key (nearest)", writeScaleQuantizer ({ 0, 0x0fff, false, false, true, true }) });
        out.push_back ({ "Project harmony", "Project key (block)", writeScaleQuantizer ({ 0, 0x0fff, true, false, true, true }) });
        for (const auto& scale : scaleChoices())
            for (const bool block : { false, true })
            {
                const auto name = std::string (scale.name) + (block ? " (block)" : " (nearest)");
                out.push_back ({ block ? "Block" : "Nearest", name, writeScaleQuantizer ({ 0, scale.mask, block, false, true }) });
            }
    }
    else if (kind == Kind::pitchMap)
    {
        auto add = [&] (const char* name, PitchMapSettings s) {
            out.push_back ({ "Mappings", name, writePitchMap (s) });
        };
        add ("Identity", {});
        PitchMapSettings s;
        s.offsets.fill (7);
        add ("Perfect fifth up", s);
        s.offsets.fill (-5);
        add ("Perfect fourth down", s);
        s.offsets.fill (12);
        add ("Octave up", s);
        s.offsets.fill (-12);
        add ("Octave down", s);
        for (int i = 0; i < 12; ++i)
            s.offsets[(std::size_t) i] = -2 * i;
        add ("Mirror around root", s);
        s = {};
        s.mask = 0x0ab5;
        add ("Major scale inputs only", s);
    }
    return out;
}

std::unique_ptr<Processor> makePitchProcessor (Kind kind, const std::vector<std::uint8_t>& state)
{
    if (! isNativePitchEffect (kind))
        return nullptr;
    auto table = tableOf (kind, state);
    if (! table)
        table = tableOf (kind, defaultState (kind));
    if (! table)
        return nullptr;
    return std::make_unique<NativePitchProcessor> (kind, *table);
}

std::unique_ptr<Processor> makeNoteRange (const std::vector<std::uint8_t>& state)
{
    return makePitchProcessor (Kind::noteRange, state);
}
} // namespace lynx::vfx
