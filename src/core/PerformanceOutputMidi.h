#pragma once

// Device-global PA MIDI mappings. No Song/automation changes. The engine
// serialises access to Runtime/Learn between its MIDI and message threads.
#include "core/PerformanceOutput.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace lynx::performanceoutput
{
enum class MidiAction : int
{
    stereo, dualMono, monoBass, trim, bassHz, mute, unmute, clearOverload,
    overloadLight, limiterLight, restartLight, count
};

inline const char* midiActionName (MidiAction a) noexcept
{
    switch (a)
    {
        case MidiAction::stereo: return "PA stereo";
        case MidiAction::dualMono: return "PA dual mono";
        case MidiAction::monoBass: return "PA mono bass";
        case MidiAction::trim: return "PA output trim";
        case MidiAction::bassHz: return "PA bass frequency";
        case MidiAction::mute: return "PA mute";
        case MidiAction::unmute: return "PA unmute (hold + release)";
        case MidiAction::clearOverload: return "Clear PA overload";
        case MidiAction::overloadLight: return "PA overload LED only";
        case MidiAction::limiterLight: return "PA limiter active LED only";
        case MidiAction::restartLight: return "PA restart pending LED only";
        default: return "Unknown";
    }
}
inline bool continuous (MidiAction a) noexcept { return a == MidiAction::trim || a == MidiAction::bassHz; }
inline bool feedbackOnly (MidiAction a) noexcept { return a >= MidiAction::overloadLight && a < MidiAction::count; }
inline bool canFeedback (MidiAction a) noexcept { return a != MidiAction::unmute && a != MidiAction::clearOverload; }

struct MidiAddress
{
    std::string device;
    bool note = false;
    int channel = 0, number = 0; // zero-based MIDI channel, native data number
    bool operator== (const MidiAddress& other) const noexcept
    {
        return device == other.device && note == other.note && channel == other.channel && number == other.number;
    }
    bool valid() const noexcept
    {
        return ! device.empty() && device.size() <= 256
            && std::none_of (device.begin(), device.end(), [] (unsigned char c) { return c < 32 || c == 127; })
            && channel >= 0 && channel < 16 && number >= 0 && number < 128;
    }
    bool matches (const std::string& name, bool isNote, int ch, int num) const noexcept
    {
        return device == name && note == isNote && channel == ch && number == num;
    }
};

struct MidiBinding
{
    MidiAddress address;
    MidiAction action = MidiAction::stereo;
    bool feedback = true;
    int ledOn = 127; // custom palette colours or ordinary MIDI LEDs
    bool operator== (const MidiBinding& other) const noexcept
    {
        return address == other.address && action == other.action && feedback == other.feedback && ledOn == other.ledOn;
    }
    bool valid() const noexcept
    {
        return address.valid() && action >= MidiAction::stereo && action < MidiAction::count
            && (! continuous (action) || ! address.note) && (! feedback || canFeedback (action))
            && (! feedbackOnly (action) || feedback)
            && ledOn >= 1 && ledOn <= 127;
    }
};

class MidiBindingStore
{
public:
    bool enabled = false; // explicit global switch, saved with bindings
    static constexpr std::size_t maxBindings = 32;
    std::vector<MidiBinding> bindings;

    bool add (MidiBinding b)
    {
        if (! b.valid() || bindings.size() >= maxBindings
            || std::any_of (bindings.begin(), bindings.end(), [&] (const MidiBinding& a) { return a.address == b.address; }))
            return false;
        bindings.push_back (std::move (b));
        return true;
    }
    bool erase (std::size_t i)
    {
        if (i >= bindings.size()) return false;
        bindings.erase (bindings.begin() + (std::ptrdiff_t) i);
        return true;
    }
    std::string toText() const
    {
        std::ostringstream o;
        o.imbue (std::locale::classic());
        o << "LYNX-PA-MIDI 1\n" << (enabled ? 1 : 0) << '\n';
        for (const auto& b : bindings)
            o << std::quoted (b.address.device) << ' ' << (b.address.note ? 1 : 0) << ' ' << b.address.channel
              << ' ' << b.address.number << ' ' << (int) b.action << ' ' << (b.feedback ? 1 : 0) << ' ' << b.ledOn << '\n';
        return o.str();
    }
    bool fromText (const std::string& text)
    {
        if (text.size() > 32768) return false;
        MidiBindingStore next;
        std::istringstream input (text);
        input.imbue (std::locale::classic());
        std::string line;
        if (! std::getline (input, line) || strip (line) != "LYNX-PA-MIDI 1") return false;
        if (! std::getline (input, line)) return false;
        line = strip (line);
        if (line != "0" && line != "1") return false;
        next.enabled = line == "1";
        while (std::getline (input, line))
        {
            std::istringstream row (strip (line));
            row.imbue (std::locale::classic());
            int note = -1, action = -1, feedback = -1;
            MidiBinding b;
            row >> std::ws;
            if (row.peek() != '"' || ! (row >> std::quoted (b.address.device) >> note >> b.address.channel >> b.address.number
                                             >> action >> feedback >> b.ledOn)
                || (note != 0 && note != 1) || (feedback != 0 && feedback != 1)
                || action < 0 || action >= (int) MidiAction::count)
                return false;
            row >> std::ws;
            if (! row.eof()) return false;
            b.address.note = note != 0;
            b.action = (MidiAction) action;
            b.feedback = feedback != 0;
            if (! next.add (std::move (b))) return false;
        }
        *this = std::move (next);
        return true;
    }
private:
    static std::string strip (std::string s) { if (! s.empty() && s.back() == '\r') s.pop_back(); return s; }
};

inline int midiPosition (const Processor& c, MidiAction action) noexcept
{
    const auto v = action == MidiAction::trim ? (c.getTrimDb() + 24.0f) / 24.0f
                                              : (c.getBassHz() - 40.0f) / 210.0f;
    return std::clamp ((int) std::lround (v * 127.0f), 0, 127);
}
inline std::optional<int> feedbackValue (const MidiBinding& b, const Processor& c) noexcept
{
    if (! b.feedback || ! canFeedback (b.action)) return {};
    bool on = false;
    switch (b.action)
    {
        case MidiAction::stereo: on = c.getMode() == Mode::stereo; break;
        case MidiAction::dualMono: on = c.getMode() == Mode::dualMono; break;
        case MidiAction::monoBass: on = c.getMode() == Mode::monoBass; break;
        case MidiAction::trim: case MidiAction::bassHz: return midiPosition (c, b.action);
        case MidiAction::mute: on = c.isMuted(); break;
        case MidiAction::overloadLight: on = c.hasClipped(); break;
        case MidiAction::limiterLight: on = c.getLimiterActive(); break;
        case MidiAction::restartLight: on = c.needsRestart(); break;
        default: return {};
    }
    return on ? b.ledOn : 0;
}

// Per-address state; reconstructed when a mapping is enabled or a controller
// reconnects. Buttons are explicit, not toggles. Unmute never sends MIDI
// feedback on its own input address and needs a fresh low, then a hold/release.
struct MidiRuntime
{
    MidiBinding binding;
    int previous = -1, lastApplied = -1, lastSent = -1;
    bool pickedUp = false, releaseSeen = false, pressed = false;
    std::uint64_t pressedAt = 0, lastSentAt = 0;
    std::uint64_t muteEpochAtPress = 0;

    explicit MidiRuntime (MidiBinding b) : binding (std::move (b)) {}
    void cancelPress() noexcept { pressed = false; releaseSeen = false; previous = -1; }
    void markFeedback (int value, std::uint64_t now) noexcept { lastSent = value; lastSentAt = now; }

    void input (Processor& c, int value, std::uint64_t now) noexcept
    {
        value = std::clamp (value, 0, 127);
        // Safety mute always wins, even if a controller echoed its LED state.
        if (binding.action == MidiAction::mute)
        {
            if (value > 0) c.setMuted (true);
            return;
        }
        if (lastSent >= 0 && value == lastSent && now >= lastSentAt && now - lastSentAt <= 250)
            return; // common motor-fader/LED echo (never drives unmute)
        const auto action = binding.action;
        if (feedbackOnly (action)) return;
        if (continuous (action))
        {
            const auto target = midiPosition (c, action);
            // After a mouse edit, a profile change or another controller move,
            // take over again only when the hardware crosses the new value.
            if (pickedUp && lastApplied != target)
                pickedUp = false;
            if (! pickedUp)
                pickedUp = std::abs (value - target) <= 1
                    || (previous >= 0 && ((previous < target && value >= target) || (previous > target && value <= target)));
            previous = value;
            if (! pickedUp) return;
            if (action == MidiAction::trim) c.setTrimDb (-24.0f + 24.0f * value / 127.0f);
            else c.setBassHz (40.0f + 210.0f * value / 127.0f);
            lastApplied = midiPosition (c, action);
            return;
        }

        const bool high = value > 0;
        if (action == MidiAction::unmute)
        {
            if (! high)
            {
                if (pressed && releaseSeen && now >= pressedAt && now - pressedAt >= 500 && now - pressedAt <= 5000
                    && muteEpochAtPress == c.getMuteEpoch() && c.isMuted() && ! c.needsRestart()
                    && c.isDeviceRunning() && c.getActiveOutputs() > 0)
                    c.tryUnmute (muteEpochAtPress);
                pressed = false;
                releaseSeen = true;
            }
            else if (releaseSeen && ! pressed)
            {
                pressed = true;
                pressedAt = now;
                muteEpochAtPress = c.getMuteEpoch();
            }
            return;
        }
        const auto rising = high && previous <= 0;
        previous = value;
        if (! rising) return;
        switch (action)
        {
            case MidiAction::stereo: c.setMode (Mode::stereo); break;
            case MidiAction::dualMono: c.setMode (Mode::dualMono); break;
            case MidiAction::monoBass: c.setMode (Mode::monoBass); break;
            case MidiAction::clearOverload: c.resetClip(); break;
            default: break;
        }
    }
};
} // namespace lynx::performanceoutput
