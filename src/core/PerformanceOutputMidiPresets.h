#pragma once

// A controller preset is an input-independent PA assignment table. It cannot
// enable PA MIDI, change venue/DSP settings, or change physical audio routing.
#include "core/PerformanceOutputMidi.h"

namespace lynx::performanceoutput
{
inline constexpr const char* presetInput = "@preset";
struct MidiControllerPreset
{
    std::string name;
    std::vector<MidiBinding> bindings;
    std::string instructions; // built-in guidance only, not saved
};

inline MidiBinding presetCc (int channel, int number, MidiAction action, bool feedback = false, int ledOn = 127)
{
    return { { presetInput, false, channel - 1, number }, action, feedback, ledOn };
}

inline bool validControllerPreset (const MidiControllerPreset& p)
{
    if (p.name.empty() || p.name.size() > 96
        || std::all_of (p.name.begin(), p.name.end(), [] (unsigned char c) { return c == ' '; })
        || std::any_of (p.name.begin(), p.name.end(), [] (unsigned char c) { return c < 32 || c == 127; }))
        return false;
    MidiBindingStore table;
    for (const auto& b : p.bindings)
        if (b.address.device != presetInput || ! table.add (b)) return false;
    return true;
}

inline const std::vector<MidiControllerPreset>& builtInMidiControllerPresets()
{
    // Programmable devices intentionally use our custom channel/CC convention,
    // NOT a guessed vendor factory map. The user programs or learns them first.
    static const std::vector<MidiControllerPreset> presets {
        { "Behringer BCF2000 - PA fader",
          { presetCc (16, 102, MidiAction::trim, true), presetCc (16, 103, MidiAction::bassHz, true),
            presetCc (16, 104, MidiAction::stereo, true), presetCc (16, 105, MidiAction::dualMono, true),
            presetCc (16, 106, MidiAction::monoBass, true), presetCc (16, 107, MidiAction::mute, true),
            presetCc (16, 108, MidiAction::unmute), presetCc (16, 109, MidiAction::clearOverload) },
          "Custom B-Control preset, NOT factory or Mackie mode. Program an absolute 7-bit fader, encoder and momentary buttons to the listed CCs; verify motor/LED feedback. Use a channel unused by the controller profile." },
        { "Behringer BCR2000 - PA encoders",
          { presetCc (16, 102, MidiAction::trim, true), presetCc (16, 103, MidiAction::bassHz, true),
            presetCc (16, 104, MidiAction::stereo, true), presetCc (16, 105, MidiAction::dualMono, true),
            presetCc (16, 106, MidiAction::monoBass, true), presetCc (16, 107, MidiAction::mute, true),
            presetCc (16, 108, MidiAction::unmute), presetCc (16, 109, MidiAction::clearOverload) },
          "Custom B-Control preset. Set the two encoders to absolute 7-bit CC (not relative) and buttons to momentary 127/0; verify ring/LED feedback. Do not overwrite occupied mixer controls." },
        { "Launchpad Mini MK3 - PA + clip grid",
          { presetCc (1, 96, MidiAction::mute, true, 5), presetCc (1, 97, MidiAction::unmute) },
          "Programmer interface only. In a COPY of the clip-launching profile remove both CC96/97 input and feedback assignments before selecting it. This sacrifices hardware play/pause and stop-all, not clip pads. Test the red mute LED." },
        { "Launchpad X - PA + clip grid",
          { presetCc (1, 96, MidiAction::mute, true, 5), presetCc (1, 97, MidiAction::unmute) },
          "Programmer interface only. In a COPY of the clip-launching profile remove both CC96/97 input and feedback assignments before selecting it. This sacrifices hardware play/pause and stop-all, not clip pads. Test the red mute LED." },
        { "MASCHINE JAM - PA strips",
          { presetCc (16, 102, MidiAction::trim), presetCc (16, 103, MidiAction::bassHz),
            presetCc (16, 104, MidiAction::stereo), presetCc (16, 105, MidiAction::dualMono),
            presetCc (16, 106, MidiAction::monoBass), presetCc (16, 107, MidiAction::mute),
            presetCc (16, 108, MidiAction::unmute), presetCc (16, 109, MidiAction::clearOverload) },
          "Custom Controller Editor MIDI template, not native MASCHINE mode. Set two touch strips to absolute CC and unused buttons to momentary 127/0. Feedback remains off until explicitly tested." },
        { "K-Board-C - preserve MPE",
          {},
          "No PA bindings by design. Applying this preset clears PA mappings for the chosen keyboard only. Preserve musical notes, pressure, pitch bend, tilt/CC74, sustain and MPE member channels. Use another device for PA." },
        { "Synthstrom Deluge - manual PA CCs",
          { presetCc (16, 20, MidiAction::trim), presetCc (16, 21, MidiAction::bassHz) },
          "Custom MIDI clip/preset: use channel 16 only if free, upper/lower Gold knobs on CC20/21. No feedback or remote unmute; keep this clip unsequenced and free of CC automation. Learn alternatives if the channel is occupied." }
    };
    return presets;
}

// Whole-device replacement is transactional. Other inputs and the global
// enable state are preserved; never silently arm input on a running rig.
inline std::optional<MidiBindingStore> replaceControllerPreset (const MidiBindingStore& current,
                                                               const std::string& input,
                                                               const MidiControllerPreset& preset)
{
    if (current.enabled || ! MidiAddress { input, false, 0, 0 }.valid() || ! validControllerPreset (preset))
        return {};
    MidiBindingStore next;
    for (const auto& b : current.bindings)
        if (b.address.device != input && ! next.add (b)) return {};
    for (auto b : preset.bindings)
    {
        b.address.device = input;
        if (! next.add (std::move (b))) return {};
    }
    return next;
}

class MidiControllerPresetStore
{
public:
    static constexpr std::size_t maxPresets = 32, maxTextSize = 262144;
    const std::vector<MidiControllerPreset>& all() const noexcept { return presets; }
    const MidiControllerPreset* find (const std::string& name) const noexcept
    {
        const auto i = std::find_if (presets.begin(), presets.end(), [&] (const auto& p) { return p.name == name; });
        return i == presets.end() ? nullptr : &*i;
    }

    bool save (std::string name, const MidiBindingStore& current, const std::string& input)
    {
        if (! MidiAddress { input, false, 0, 0 }.valid()) return false;
        MidiControllerPreset p { std::move (name), {}, {} };
        for (auto b : current.bindings)
            if (b.address.device == input)
            {
                b.address.device = presetInput;
                p.bindings.push_back (std::move (b));
            }
        return upsert (std::move (p));
    }
    bool erase (const std::string& name)
    {
        const auto i = std::find_if (presets.begin(), presets.end(), [&] (const auto& p) { return p.name == name; });
        if (i == presets.end()) return false;
        presets.erase (i);
        return true;
    }

    std::string toText() const
    {
        std::ostringstream o;
        o.imbue (std::locale::classic());
        o << "LYNX-PA-CONTROLLER-PRESETS 1\n";
        for (const auto& p : presets)
        {
            o << std::quoted (p.name) << ' ' << p.bindings.size() << '\n';
            MidiBindingStore table;
            for (const auto& b : p.bindings) table.add (b);
            const auto body = table.toText();
            const auto start = body.find ('\n', body.find ('\n') + 1);
            o << body.substr (start + 1);
        }
        return o.str();
    }
    bool fromText (const std::string& text)
    {
        if (text.size() > maxTextSize) return false;
        std::istringstream input (text);
        input.imbue (std::locale::classic());
        std::string line;
        if (! std::getline (input, line) || strip (line) != "LYNX-PA-CONTROLLER-PRESETS 1") return false;
        MidiControllerPresetStore next;
        while (std::getline (input, line))
        {
            std::istringstream row (strip (line));
            row.imbue (std::locale::classic());
            MidiControllerPreset p;
            int count = -1;
            row >> std::ws;
            if (row.peek() != '"' || ! (row >> std::quoted (p.name) >> count)
                || count < 0 || count > (int) MidiBindingStore::maxBindings || next.find (p.name)) return false;
            row >> std::ws;
            if (! row.eof()) return false;
            std::string body = "LYNX-PA-MIDI 1\n0\n";
            for (int i = 0; i < count; ++i)
            {
                if (! std::getline (input, line)) return false;
                body += strip (line) + '\n';
            }
            MidiBindingStore table;
            if (! table.fromText (body)) return false;
            p.bindings = std::move (table.bindings);
            if (! next.upsert (std::move (p))) return false;
        }
        *this = std::move (next);
        return true;
    }
private:
    std::vector<MidiControllerPreset> presets;
    static std::string strip (std::string s) { if (! s.empty() && s.back() == '\r') s.pop_back(); return s; }
    bool upsert (MidiControllerPreset p)
    {
        if (! validControllerPreset (p)) return false;
        const auto i = std::find_if (presets.begin(), presets.end(), [&] (const auto& a) { return a.name == p.name; });
        if (i != presets.end()) { *i = std::move (p); return true; }
        if (presets.size() >= maxPresets) return false;
        presets.push_back (std::move (p));
        return true;
    }
};
} // namespace lynx::performanceoutput
