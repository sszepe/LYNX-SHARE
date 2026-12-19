#pragma once

// Populate an empty dashboard bank with a native Note FX performance layout.
// Semantic selectors and existing macro/snapshot validation are reused.
#include "core/NoteFxDashboard.h"
#include <tuple>

namespace lynx::dashboard::noteFx
{
inline std::optional<Layout> performanceTemplate (const Song& song, int channel, int bank)
{
    using namespace vfx::performance;
    if (! Layout::validBank (bank) || channel < 0 || channel >= (int) song.channels.size()) return {};
    auto result = song.performanceDashboard;
    if (! result.pins (bank).empty()) return {}; // never overwrite a configured bank
    if (uniqueIndex (song.channels, [&] (const auto& c) { return c.name == song.channels[(std::size_t) channel].name; }) != channel)
        return {};
    const auto list = nodes (song, channel);
    const auto tryPin = [&] (int node, Id id) -> std::optional<Pin> {
        const auto a = address (song, channel, node, id);
        if (! a || ! resolve (song, a->pin)) return {};
        if (result.contains (a->pin, bank) || result.add (a->pin, bank)) return a->pin;
        return {};
    };
    // First six controls: bypass buttons for the first native effects.
    for (int node : list)
    {
        if (result.pins (bank).size() >= 6) break;
        tryPin (node, enabled);
    }
    const auto addMacro = [&] (int slot, const char* name, std::initializer_list<std::tuple<Id, int, int>> rules) {
        Macro m; m.name = name;
        // Prefer earlier parameter types; duplicate device types may share a macro.
        for (const auto& [id, zero, one] : rules)
            for (int node : list)
            {
                if (m.targets.size() >= 2) break; // leave room for other macros / switches
                if (auto pin = tryPin (node, id))
                    m.targets.push_back ({ *pin, zero, one });
            }
        if (! m.targets.empty()) return result.setMacro (bank, slot, std::move (m));
        return true;
    };
    // All endpoints are normalized, actual values use existing parameter ranges.
    // Motion changes probability and swing; space changes echo decay and gate.
    if (! addMacro (0, "Motion", { { probability, 350, 1000 }, { swing, 0, 400 } })) return {};
    if (! addMacro (1, "Echo space", { { echoDecay, 0, 800 }, { echoGate, 250, 750 } })) return {};
    if (! addMacro (2, "Dynamics", { { compression, 0, 600 }, { velocityGain, 300, 500 }, { modMax, 300, 900 }, { matrixDepth1, 500, 1000 } })) return {};
    if (! addMacro (3, "Variation", { { velocityJitter, 0, 300 }, { jitterMs, 0, 200 }, { repeatGate, 200, 800 }, { modMin, 0, 600 }, { modRate, 25, 300 }, { matrixBase1, 0, 1000 } })) return {};
    // Free slots: musical discrete actions; direct switches/values, not macros.
    for (const auto id : { followProjectKey, diatonicChord, chordType, degrees, lowNote, highNote, voiceCount,
                           rate, echoTaps, echoDry, cycleLength, pitchStep, fold, latch, inversion, matrixEnable1, matrixEnable2, matrixPassSource })
        for (int node : list)
            tryPin (node, id);
    if (result.pins (bank).empty()) return {};
    result.rename (bank, "Note FX");
    return result;
}
} // namespace lynx::dashboard::noteFx
