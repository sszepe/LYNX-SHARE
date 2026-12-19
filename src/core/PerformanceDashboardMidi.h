#pragma once

// Device-local dashboard assignments and absolute MIDI pickup. Pure C++;
// no audio thread operations, plug-in pointers or project identities.
#include "core/PerformanceDashboardState.h"
#include <cstdint>
#include <optional>

namespace lynx::dashboard
{
enum class MidiAction : int
{
    bank1 = 0, bank4 = 3,
    macro1 = 4, macro4 = 7,
    pin1 = 8, pin12 = 19,
    switch1 = 20, switch12 = 31,
    previousTrack = 32, nextTrack = 33,
    count = 34
};
inline bool valid (MidiAction a) noexcept { return (int) a >= 0 && (int) a < (int) MidiAction::count; }
inline bool bankAction (MidiAction a) noexcept { return a >= MidiAction::bank1 && a <= MidiAction::bank4; }
inline bool macroAction (MidiAction a) noexcept { return a >= MidiAction::macro1 && a <= MidiAction::macro4; }
inline bool pinAction (MidiAction a) noexcept { return a >= MidiAction::pin1 && a <= MidiAction::pin12; }
inline bool switchAction (MidiAction a) noexcept { return a >= MidiAction::switch1 && a <= MidiAction::switch12; }
inline bool continuous (MidiAction a) noexcept { return macroAction (a) || pinAction (a); }
inline bool feedbackAction (MidiAction a) noexcept { return bankAction (a) || continuous (a) || switchAction (a); }
inline std::string actionName (MidiAction a)
{
    if (bankAction (a)) return "Bank " + std::to_string ((int) a + 1);
    if (macroAction (a)) return "Macro " + std::to_string ((int) a - (int) MidiAction::macro1 + 1);
    if (pinAction (a)) return "Pin value " + std::to_string ((int) a - (int) MidiAction::pin1 + 1);
    if (switchAction (a)) return "Pin switch " + std::to_string ((int) a - (int) MidiAction::switch1 + 1);
    return a == MidiAction::previousTrack ? "Previous track" : a == MidiAction::nextTrack ? "Next track" : "Unknown";
}

struct MidiAddress
{
    std::string device;
    bool note = false;
    int channel = 0, number = 0; // zero based
    bool operator== (const MidiAddress&) const = default;
    bool valid() const noexcept
    {
        // Never claim sustain/sostenuto/soft pedals, or channel-mode CCs.
        return validText (device, 256) && channel >= 0 && channel < 16 && number >= 0 && number < 128
            && (note || (number < 120 && number != 64 && number != 66 && number != 67));
    }
    bool matches (const std::string& d, bool n, int ch, int num) const noexcept
    { return device == d && note == n && channel == ch && number == num; }
};
struct MidiBinding
{
    MidiAddress address;
    MidiAction action = MidiAction::bank1;
    bool feedback = false;
    bool operator== (const MidiBinding&) const = default;
    bool valid() const noexcept
    {
        return address.valid() && dashboard::valid (action) && (! continuous (action) || ! address.note)
            && (! feedback || feedbackAction (action));
    }
};
class MidiMap
{
public:
    static constexpr std::size_t maxBindings = 64, maxTextSize = 65536;
    const std::vector<MidiBinding>& bindings() const noexcept { return entries; }
    bool upsert (MidiBinding b)
    {
        if (! b.valid()) return false;
        auto found = entries.end();
        for (auto i = entries.begin(); i != entries.end(); ++i)
        {
            const bool sameAction = i->address.device == b.address.device && i->action == b.action;
            if (i->address == b.address && ! sameAction) return false;
            if (sameAction) found = i;
        }
        if (found != entries.end()) { *found = std::move (b); return true; }
        if (entries.size() >= maxBindings) return false;
        entries.push_back (std::move (b)); return true;
    }
    bool remove (const std::string& device, MidiAction action)
    {
        const auto i = std::find_if (entries.begin(), entries.end(), [&] (const MidiBinding& b) {
            return b.action == action && b.address.device == device;
        });
        if (i == entries.end()) return false;
        entries.erase (i); return true;
    }
    MidiMap onlyDevice (const std::string& d) const
    {
        MidiMap out;
        for (const auto& b : entries) if (b.address.device == d) out.entries.push_back (b);
        return out;
    }
    bool replaceDevice (const std::string& device, const MidiMap& preset)
    {
        if (! validText (device, 256) || preset.entries.empty()) return false;
        const auto source = preset.entries.front().address.device;
        auto next = *this;
        std::erase_if (next.entries, [&] (const MidiBinding& b) { return b.address.device == device; });
        for (auto b : preset.entries)
        {
            if (b.address.device != source) return false; // no ambiguous multi-device preset
            b.address.device = device;
            if (! next.upsert (std::move (b))) return false;
        }
        *this = std::move (next); return true;
    }
    std::string toText() const
    {
        std::ostringstream o; o.imbue (std::locale::classic());
        o << "LYNX-DASHBOARD-MIDI 1\n";
        for (const auto& b : entries)
            o << std::quoted (b.address.device) << ' ' << (int) b.address.note << ' ' << b.address.channel << ' '
              << b.address.number << ' ' << (int) b.action << ' ' << (int) b.feedback << '\n';
        return o.str();
    }
    bool fromText (const std::string& text)
    {
        if (text.size() > maxTextSize) return false;
        std::istringstream input (text); input.imbue (std::locale::classic());
        std::string line;
        const auto strip = [] (std::string s) { if (! s.empty() && s.back() == '\r') s.pop_back(); return s; };
        if (! std::getline (input, line) || strip (line) != "LYNX-DASHBOARD-MIDI 1") return false;
        MidiMap next;
        while (std::getline (input, line))
        {
            std::istringstream row (strip (line)); row.imbue (std::locale::classic());
            int note = -1, action = -1, feedback = -1;
            MidiBinding b;
            row >> std::ws;
            if (row.peek() != '"' || ! (row >> std::quoted (b.address.device) >> note >> b.address.channel >> b.address.number >> action >> feedback)
                || (note != 0 && note != 1) || (feedback != 0 && feedback != 1)) return false;
            row >> std::ws;
            if (! row.eof()) return false;
            b.address.note = note != 0; b.action = (MidiAction) action; b.feedback = feedback != 0;
            const auto before = next.entries.size();
            if (! next.upsert (std::move (b)) || next.entries.size() != before + 1) return false;
        }
        *this = std::move (next); return true;
    }
    bool operator== (const MidiMap&) const = default;
private:
    std::vector<MidiBinding> entries;
};

inline int midiPosition (float normalized) noexcept
{
    if (! std::isfinite (normalized)) return -1;
    return (int) std::lround (std::clamp (normalized, 0.0f, 1.0f) * 127.0f);
}

// Pickup re-arms if the real target changes due to a mouse, another
// controller, a snapshot or automation. No crossing from an old reference.
struct Pickup
{
    int previous = -1, reference = -1, applied = -1;
    bool latched = false;
    void reset() noexcept { *this = {}; }
    bool input (int raw, int target) noexcept
    {
        if (raw < 0 || raw > 127 || target < 0 || target > 127) { reset(); return false; }
        if ((latched && std::abs (target - applied) > 1) || (! latched && target != reference))
        {
            latched = false; previous = -1; applied = -1; reference = target;
        }
        if (! latched)
            latched = std::abs (raw - target) <= 1
                || (previous >= 0 && ((previous < target && raw >= target) || (previous > target && raw <= target)));
        previous = raw; reference = target;
        return latched;
    }
    void didApply (int target) noexcept
    {
        if (target < 0 || target > 127) reset();
        else { applied = target; reference = target; }
    }
};
struct ButtonEdge
{
    bool released = false;
    bool input (int raw) noexcept
    {
        if (raw == 0) { released = true; return false; }
        if (raw > 0 && released) { released = false; return true; }
        return false;
    }
};
struct EchoGuard
{
    int last = -1;
    std::uint64_t time = 0;
    bool echo (int raw, std::uint64_t now) const noexcept
    { return raw == last && now >= time && now - time <= 250; }
    void sent (int raw, std::uint64_t now) noexcept { last = raw; time = now; }
};
} // namespace lynx::dashboard
