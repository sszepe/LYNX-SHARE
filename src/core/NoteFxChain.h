#pragma once

// Native-only portable Note FX presets. No plugin loading, routing, instrument,
// project identity, macros or file paths are represented in this format.
#include "core/Rack.h"
#include "core/NoteFxPerformance.h"
#include <locale>
#include <sstream>
#include <string_view>

namespace lynx::notefxchain
{
struct Device
{
    vfx::Kind kind;
    std::vector<std::uint8_t> bytes;
    bool operator== (const Device&) const = default;
};
using Chain = std::vector<Device>;
inline constexpr std::size_t maxDevices = 16, maxDeviceBytes = 32768, maxTextBytes = 1100000;

inline bool valid (const Device& d)
{
    using K = vfx::Kind;
    if (d.bytes.empty() || d.bytes.size() > maxDeviceBytes) return false;
    switch (d.kind)
    {
        case K::arpeggiator: return vfx::parseArpeggiator (d.bytes).has_value();
        case K::noteRange: return vfx::parseNoteRange (d.bytes).has_value();
        case K::noteTranspose: return vfx::parseNoteTranspose (d.bytes).has_value();
        case K::scaleQuantizer: return vfx::parseScaleQuantizer (d.bytes).has_value();
        case K::pitchMap: return vfx::parsePitchMap (d.bytes).has_value();
        default:
            if (vfx::isNativeTimingEffect (d.kind)) return vfx::parseNoteTiming (d.kind, d.bytes).has_value();
            if (d.kind == vfx::Kind::modulationMatrix) return vfx::parseMatrix (d.bytes).has_value();
            if (vfx::isNativeModulationEffect (d.kind)) return vfx::parseModulation (d.kind, d.bytes).has_value();
            if (vfx::isNativeGenerativeEffect (d.kind)) return vfx::parseNoteGenerative (d.kind, d.bytes).has_value();
            return false;
    }
}
inline bool valid (const Chain& c)
{
    return ! c.empty() && c.size() <= maxDevices
        && std::all_of (c.begin(), c.end(), [] (const Device& d) { return valid (d); });
}
inline std::string write (const Chain& c)
{
    if (! valid (c)) return {};
    constexpr char digits[] = "0123456789abcdef";
    std::string result = "LYNX-NOTE-CHAIN 1\n" + std::to_string (c.size()) + "\n";
    for (const auto& d : c)
    {
        result += std::to_string ((int) d.kind) + " ";
        for (auto v : d.bytes) { result += digits[v >> 4]; result += digits[v & 15]; }
        result += '\n';
    }
    return result;
}
inline std::optional<Chain> read (std::string_view text)
{
    if (text.empty() || text.size() > maxTextBytes || text.find ('\0') != std::string_view::npos) return {};
    std::istringstream in { std::string (text) };
    in.imbue (std::locale::classic());
    std::string magic, hex, extra;
    int version = 0, count = 0;
    if (! (in >> magic >> version >> count) || magic != "LYNX-NOTE-CHAIN" || version != 1
        || count < 1 || count > (int) maxDevices) return {};
    const auto nibble = [] (char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    Chain result;
    for (int i = 0; i < count; ++i)
    {
        int kind = -1;
        if (! (in >> kind >> hex) || kind < 0 || kind >= vfx::kindCount || hex.empty()
            || hex.size() % 2 != 0 || hex.size() > maxDeviceBytes * 2) return {};
        Device d { (vfx::Kind) kind, {} };
        d.bytes.reserve (hex.size() / 2);
        for (std::size_t j = 0; j < hex.size(); j += 2)
        {
            const int a = nibble (hex[j]), b = nibble (hex[j + 1]);
            if (a < 0 || b < 0) return {};
            d.bytes.push_back ((std::uint8_t) (a * 16 + b));
        }
        if (! valid (d)) return {};
        result.push_back (std::move (d));
    }
    if (in >> extra) return {};
    return result;
}
inline bool canUse (const PatcherDoc& doc, int chain)
{
    const auto* r = rack::rackOf (doc);
    return r && ! r->drum && r->kind != RackDoc::Kind::audioEffect && chain >= 0 && chain < (int) r->chains.size();
}
inline std::optional<Chain> capture (const PatcherDoc& doc, int chain)
{
    if (! canUse (doc, chain)) return {};
    Chain result;
    std::vector<int> seen;
    for (int i : rack::devices (*rack::rackOf (doc), chain))
    {
        if (i < 0 || i >= (int) doc.nodes.size() || std::find (seen.begin(), seen.end(), i) != seen.end()) return {};
        seen.push_back (i);
        const auto& node = doc.nodes[(std::size_t) i];
        if (! node.generator || node.channel.instrument != InstrumentKind::vfx) continue;
        const auto s = vfx::readState (node.channel.pluginState);
        // Reject unsupported VFX rather than silently save a different sequence.
        if (! s || ! valid (Device { s->kind, s->fl }) || result.size() >= maxDevices) return {};
        result.push_back ({ s->kind, s->fl });
    }
    return valid (result) ? std::optional<Chain> (std::move (result)) : std::nullopt;
}

inline bool append (PatcherDoc& doc, int chain, const Chain& preset)
{
    if (! canUse (doc, chain) || ! valid (preset)) return false;
    // Transactional copy. Use the existing rack compiler to place these in
    // order, after the current MIDI devices but before instruments/audio FX.
    auto next = doc;
    for (const auto& d : preset)
    {
        PatchNode node;
        node.generator = true;
        vfx::makeChannel (node.channel, d.kind);
        node.channel.pluginState = vfx::writeState ({ d.kind, 0, d.bytes, 0 });
        const auto base = node.channel.name;
        auto name = base;
        int n = 2;
        auto taken = [&] {
            return std::any_of (next.nodes.cbegin(), next.nodes.cend(), [&] (const PatchNode& old) {
                return old.label == name || (old.generator && old.channel.name == name);
            });
        };
        while (taken()) name = base + " " + std::to_string (n++);
        node.channel.name = node.label = name;
        if (rack::addDevice (next, chain, std::move (node)) < 0) return false;
    }
    doc = std::move (next);
    return true;
}

// Recall settings only when every native MIDI effect matches in chain order.
// No nodes are created/deleted, so routing, names, instance IDs, macros and
// existing dashboard selectors keep their structural targets.
inline bool compatible (const PatcherDoc& doc, int chain, const Chain& preset)
{
    if (! valid (preset)) return false;
    const auto current = capture (doc, chain);
    if (! current || current->size() != preset.size()) return false;
    for (std::size_t i = 0; i < preset.size(); ++i)
        if ((*current)[i].kind != preset[i].kind) return false;
    return true;
}

inline bool recall (PatcherDoc& doc, int chain, const Chain& preset)
{
    if (! compatible (doc, chain, preset)) return false;
    auto next = doc;
    std::size_t pos = 0;
    for (int i : rack::devices (*rack::rackOf (next), chain))
    {
        auto& node = next.nodes[(std::size_t) i];
        if (! node.generator || node.channel.instrument != InstrumentKind::vfx) continue;
        auto state = vfx::readState (node.channel.pluginState);
        // Keep the LVFX wrapper (including MIDI port and runtime tag).
        if (! state || pos >= preset.size() || state->kind != preset[pos].kind) return false;
        if (state->fl != preset[pos].bytes)
        {
            state->fl = preset[pos].bytes;
            node.channel.pluginState = vfx::writeState (*state);
        }
        ++pos;
    }
    if (pos != preset.size()) return false;
    doc = std::move (next);
    return true;
}

struct Preset { const char* name; Chain devices; };
inline std::vector<Preset> builtIns()
{
    using K = vfx::Kind;
    using S = vfx::NoteGenerativeSettings;
    auto gen = [] (K k, const S& s) { return Device { k, vfx::writeNoteGenerative (k, s) }; };
    auto timing = [] (K k, const vfx::NoteTimingSettings& s) { return Device { k, vfx::writeNoteTiming (k, s) }; };
    const Device range { K::noteRange, vfx::writeNoteRange ({ 48, 71, true, true }) };
    auto h = vfx::defaultNoteGenerative (K::chordGenerator);
    h.diatonicChord = h.followProjectKey = true;
    auto vel = vfx::defaultNoteGenerative (K::velocityProcessor);
    vel.compression = 30; vel.velocityMin = 35; vel.velocityMax = 110;
    auto arp = vfx::defaultArpeggiator();
    arp.basic.common.rate = 7; arp.basic.common.swing = 8; arp.basic.step[0].gate = 60;
    const Device arpeggio { K::arpeggiator, vfx::writeArpeggiator (arp) };
    auto limit = vfx::defaultNoteGenerative (K::voiceLimiter);
    limit.voiceCount = 1; limit.priority = S::lowest;
    auto chance = vfx::defaultNoteTiming (K::noteChance); chance.probability = 80;
    auto echo = vfx::defaultNoteGenerative (K::noteEcho); echo.echoDry = false; echo.echoTaps = 3; echo.echoDecay = 60; echo.echoPitchStep = 12;
    auto alt = vfx::defaultNoteGenerative (K::noteAlternator); alt.pitchStep = 12;
    auto length = vfx::defaultNoteTiming (K::noteLength); length.unit = vfx::NoteTimingSettings::tempoSync; length.division = 7;
    length.lengthMode = vfx::NoteTimingSettings::maximum;
    const Device quantizer { K::scaleQuantizer, vfx::writeScaleQuantizer ({ 0, 0x0fff, false, false, true, true }) };
    auto straight = arp;
    straight.basic.common.swing = 0;
    straight.basic.step[0].gate = 55;
    auto swung = straight;
    swung.basic.common.swing = 24;
    swung.basic.step[0].gate = 40;
    auto steady = chance; steady.probability = 100;
    auto pulseVel = vel; pulseVel.accentEvery = 4; pulseVel.accentAmount = 18;
    auto variationVel = pulseVel; variationVel.accentEvery = 3;
    return {
        { "Project harmony", { gen (K::chordGenerator, h), range, gen (K::velocityProcessor, vel) } },
        { "Mono bass", { range, gen (K::voiceLimiter, limit), timing (K::noteLength, length), gen (K::velocityProcessor, vel) } },
        { "Rhythmic arpeggio", { gen (K::chordGenerator, h), arpeggio, timing (K::noteChance, chance), range } },
        { "Octave cascade", { gen (K::noteAlternator, alt), gen (K::noteEcho, echo), gen (K::velocityProcessor, vel) } },
        { "Generative pulse", { timing (K::noteChance, chance), arpeggio, timing (K::noteLength, length), gen (K::velocityProcessor, vel) } },
        { "Scale-locked pulse", { { K::arpeggiator, vfx::writeArpeggiator (straight) }, quantizer, timing (K::noteChance, steady), timing (K::noteLength, length), gen (K::velocityProcessor, pulseVel) } },
        { "Scale-locked variation", { { K::arpeggiator, vfx::writeArpeggiator (swung) }, quantizer, timing (K::noteChance, chance), timing (K::noteLength, length), gen (K::velocityProcessor, variationVel) } }
    };
}
} // namespace lynx::notefxchain
