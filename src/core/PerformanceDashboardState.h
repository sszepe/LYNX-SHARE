#pragma once

// Project-owned, device-independent dashboard pins. Names are deliberate
// semantic selectors (not slot indices); ambiguity fails closed. No JUCE.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
#include "core/NoteFxPerformance.h"

namespace lynx::dashboard
{
// Keep the V1 numeric identities stable; append new kinds only.
enum class Kind { effectMix, effectParam, instrumentParam, mixerVolume, mixerPan, effectEnabled, arpEnabled, noteFxParam, noteFxSwitch };
inline bool isSwitch (Kind kind) { return kind == Kind::effectEnabled || kind == Kind::arpEnabled || kind == Kind::noteFxSwitch; }
inline bool isNoteFx (Kind kind) { return kind == Kind::noteFxParam || kind == Kind::noteFxSwitch; }
struct Pin
{
    Kind kind = Kind::effectMix;
    std::string owner;       // unique mixer insert name or channel name
    std::string device;      // signature: effect/instrument type + plug-in ID + slot title
    int parameter = 0;
    std::string parameterName;
    bool operator== (const Pin&) const = default;
};

inline bool validText (const std::string& s, std::size_t maximum)
{
    return ! s.empty() && s.size() <= maximum
        && std::none_of (s.begin(), s.end(), [] (unsigned char c) { return c < 32 || c == 127; });
}
inline bool valid (const Pin& p)
{
    if (p.kind < Kind::effectMix || p.kind > Kind::noteFxSwitch
        || ! validText (p.owner, 256) || ! validText (p.device, 1024)
        || p.parameter < 0 || p.parameter > 65535 || ! validText (p.parameterName, 256)) return false;
    switch (p.kind)
    {
        case Kind::effectMix: return p.parameter == 0 && p.parameterName == "Mix";
        case Kind::mixerVolume: return p.parameter == 0 && p.device == "Mixer" && p.parameterName == "Volume";
        case Kind::mixerPan: return p.parameter == 0 && p.device == "Mixer" && p.parameterName == "Pan";
        case Kind::effectEnabled: return p.parameter == 0 && p.parameterName == "Enabled";
        case Kind::arpEnabled: return p.parameter == 0 && p.parameterName == "Arp";
        case Kind::noteFxParam: case Kind::noteFxSwitch:
            return p.device.starts_with ("NoteFX:") && p.parameter <= (int) vfx::performance::matrixFourthDepth8
                && isSwitch (p.kind) == vfx::performance::toggleParameter (p.parameter);
        case Kind::effectParam: case Kind::instrumentParam: return true;
    }
    return false;
}

// Resolve exactly one matching entry. Never bind to an arbitrary duplicate.
template <typename Range, typename Predicate>
int uniqueIndex (const Range& range, Predicate matches)
{
    int result = -1;
    for (std::size_t i = 0; i < range.size(); ++i)
        if (matches (range[i]))
        {
            if (result >= 0) return -1;
            result = (int) i;
        }
    return result;
}

// Macro endpoints are normalized, in thousandths (0..1000). Reversed
// endpoints are intentional. The macro has no independent sound state.
struct Binding
{
    Pin pin;
    int atZero = 0, atOne = 1000;
    bool operator== (const Binding&) const = default;
};
struct Macro
{
    std::string name;
    std::vector<Binding> targets;
    bool operator== (const Macro&) const = default;
};
inline bool valid (const Binding& b)
{
    return valid (b.pin) && ! isSwitch (b.pin.kind)
        && (! isNoteFx (b.pin.kind) || vfx::performance::macroAllowed (b.pin.parameter))
        && b.atZero >= 0 && b.atZero <= 1000 && b.atOne >= 0 && b.atOne <= 1000 && b.atZero != b.atOne;
}
inline float mappedValue (const Binding& b, float position) noexcept
{
    if (! std::isfinite (position)) return 0.0f;
    return ((float) b.atZero + std::clamp (position, 0.0f, 1.0f) * (float) (b.atOne - b.atZero)) / 1000.0f;
}
struct MacroDisplay { float position = 0.0f; bool mixed = false, available = false; };
inline MacroDisplay macroDisplay (const Macro& m, const std::vector<float>& values) noexcept
{
    MacroDisplay out;
    if (m.targets.empty() || m.targets.size() != values.size()) return out;
    float low = 1.0f, high = 0.0f, sum = 0.0f;
    for (std::size_t i = 0; i < values.size(); ++i)
    {
        const auto& b = m.targets[i];
        if (! valid (b) || ! std::isfinite (values[i]) || values[i] < 0.0f || values[i] > 1.0f) return {};
        const auto position = (values[i] * 1000.0f - (float) b.atZero) / (float) (b.atOne - b.atZero);
        if (position < -0.02f || position > 1.02f) out.mixed = true;
        const auto p = std::clamp (position, 0.0f, 1.0f);
        low = std::min (low, p); high = std::max (high, p); sum += p;
    }
    out.position = sum / (float) values.size();
    out.mixed = out.mixed || high - low > 0.02f;
    out.available = true;
    return out;
}

struct SnapshotValue
{
    Pin pin;
    int value = 0; // normalized thousandths; switches are exactly 0 or 1000
    bool operator== (const SnapshotValue&) const = default;
};
struct Snapshot
{
    std::string name;
    std::vector<SnapshotValue> values;
    bool operator== (const Snapshot&) const = default;
};
inline bool valid (const SnapshotValue& v)
{
    return valid (v.pin) && v.value >= 0 && v.value <= 1000
        && (! isSwitch (v.pin.kind) || v.value == 0 || v.value == 1000);
}
class Layout
{
public:
    static constexpr int bankCount = 4, macroCount = 4, snapshotCount = 4;
    static constexpr std::size_t maxPins = 12, maxTargets = 4, maxTextSize = 262144;

    struct Bank
    {
        std::string name;
        std::vector<Pin> entries;
        std::array<Macro, macroCount> macros {};
        std::array<Snapshot, snapshotCount> snapshots {};
        bool operator== (const Bank&) const = default;
    };
    static std::string defaultName (int bank) { return "Bank " + std::to_string (bank + 1); }
    Layout()
    {
        for (int i = 0; i < bankCount; ++i) banks[(std::size_t) i].name = defaultName (i);
    }
    static bool validBank (int bank) noexcept { return bank >= 0 && bank < bankCount; }
    static bool validMacro (int slot) noexcept { return slot >= 0 && slot < macroCount; }
    static bool validSnapshot (int slot) noexcept { return slot >= 0 && slot < snapshotCount; }
    const Snapshot& snapshot (int i, int slot) const { return bank (i).snapshots.at ((std::size_t) slot); }
    const Bank& bank (int i) const { return banks.at ((std::size_t) i); }
    // Existing V1/V2 callers continue to refer to bank 1 by default.
    const std::vector<Pin>& pins (int i = 0) const { return bank (i).entries; }
    const Macro& macro (int i, int slot) const { return bank (i).macros.at ((std::size_t) slot); }
    bool rename (int i, std::string name)
    {
        if (! validBank (i) || ! validText (name, 64)) return false;
        banks[(std::size_t) i].name = std::move (name);
        return true;
    }
    bool contains (const Pin& p, int i = 0) const
    {
        if (! validBank (i)) return false;
        const auto& entries = pins (i);
        return std::find (entries.begin(), entries.end(), p) != entries.end();
    }
    bool add (Pin p, int i = 0)
    {
        if (! validBank (i) || ! valid (p) || contains (p, i) || pins (i).size() >= maxPins) return false;
        banks[(std::size_t) i].entries.push_back (std::move (p));
        return true;
    }
    bool used (const Pin& p, int i) const
    {
        if (! validBank (i)) return false;
        for (const auto& m : bank (i).macros)
            for (const auto& b : m.targets)
                if (b.pin == p) return true;
        for (const auto& snap : bank (i).snapshots)
            for (const auto& v : snap.values)
                if (v.pin == p) return true;
        return false;
    }
    bool remove (const Pin& p, int i = 0)
    {
        // Never silently remove a macro or snapshot reference along with a pin.
        if (! validBank (i) || used (p, i)) return false;
        auto& entries = banks[(std::size_t) i].entries;
        const auto it = std::find (entries.begin(), entries.end(), p);
        if (it == entries.end()) return false;
        entries.erase (it);
        return true;
    }
    bool move (const Pin& p, int delta, int i = 0)
    {
        if (! validBank (i) || (delta != -1 && delta != 1)) return false;
        auto& entries = banks[(std::size_t) i].entries;
        const auto it = std::find (entries.begin(), entries.end(), p);
        if (it == entries.end() || (delta < 0 && it == entries.begin())
            || (delta > 0 && it + 1 == entries.end())) return false;
        std::iter_swap (it, it + delta);
        return true;
    }
    bool setMacro (int i, int slot, Macro m)
    {
        if (! validBank (i) || ! validMacro (slot) || m.targets.size() > maxTargets) return false;
        if (m.targets.empty()) m = {}; // canonical empty slot
        else
        {
            if (! validText (m.name, 64)) return false;
            for (std::size_t j = 0; j < m.targets.size(); ++j)
            {
                const auto& b = m.targets[j];
                if (! valid (b) || ! contains (b.pin, i)) return false;
                for (std::size_t k = 0; k < j; ++k)
                    if (m.targets[k].pin == b.pin) return false;
                // One macro per target in each bank; different banks are
                // independent, with no background macro taking control.
                for (int other = 0; other < macroCount; ++other)
                    if (other != slot)
                        for (const auto& existing : macro (i, other).targets)
                            if (existing.pin == b.pin) return false;
            }
        }
        banks[(std::size_t) i].macros[(std::size_t) slot] = std::move (m);
        return true;
    }
    bool setSnapshot (int i, int slot, Snapshot snap)
    {
        if (! validBank (i) || ! validSnapshot (slot) || snap.values.size() > maxPins) return false;
        if (snap.values.empty()) snap = {};
        else
        {
            if (! validText (snap.name, 64)) return false;
            for (std::size_t j = 0; j < snap.values.size(); ++j)
            {
                const auto& v = snap.values[j];
                if (! valid (v) || ! contains (v.pin, i)) return false;
                for (std::size_t k = 0; k < j; ++k)
                    if (snap.values[k].pin == v.pin) return false;
            }
        }
        banks[(std::size_t) i].snapshots[(std::size_t) slot] = std::move (snap);
        return true;
    }
    bool needsV5() const
    {
        for (const auto& b : banks)
            for (const auto& p : b.entries) if (isNoteFx (p.kind)) return true;
        return false;
    }
    bool needsV4() const
    {
        for (const auto& b : banks)
            for (const auto& snap : b.snapshots)
                if (! snap.values.empty()) return true;
        return false;
    }
    Layout withoutSnapshots() const
    {
        auto copy = *this;
        for (auto& b : copy.banks) b.snapshots = {};
        return copy;
    }
    bool needsV3() const
    {
        for (int i = 0; i < bankCount; ++i)
        {
            const auto& b = bank (i);
            if (b.name != defaultName (i) || (i != 0 && ! b.entries.empty())) return true;
            for (const auto& m : b.macros) if (! m.targets.empty()) return true;
        }
        return false;
    }
    bool empty() const { return pins().empty() && ! needsV3() && ! needsV4(); }

    std::string toText() const
    {
        std::ostringstream stream;
        stream.imbue (std::locale::classic());
        // Unchanged V1/V2 projects keep their original text representation.
        if (! needsV3() && ! needsV4() && ! needsV5())
        {
            const bool newer = std::any_of (pins().begin(), pins().end(), [] (const Pin& p) {
                return p.kind > Kind::instrumentParam;
            });
            stream << (newer ? "LYNX-DASHBOARD 2\n" : "LYNX-DASHBOARD 1\n");
            for (const auto& p : pins()) { writePin (stream, p); stream << '\n'; }
            return stream.str();
        }
        stream << (needsV5() ? "LYNX-DASHBOARD 5\n" : needsV4() ? "LYNX-DASHBOARD 4\n" : "LYNX-DASHBOARD 3\n");
        for (int i = 0; i < bankCount; ++i)
        {
            const auto& b = bank (i);
            stream << "B " << i << ' ' << std::quoted (b.name) << '\n';
            for (const auto& p : b.entries)
            {
                stream << "P " << i << ' '; writePin (stream, p); stream << '\n';
            }
            for (int slot = 0; slot < macroCount; ++slot)
            {
                const auto& m = macro (i, slot);
                if (m.targets.empty()) continue;
                stream << "M " << i << ' ' << slot << ' ' << std::quoted (m.name) << ' ' << m.targets.size();
                for (const auto& target : m.targets)
                    stream << ' ' << (std::find (b.entries.begin(), b.entries.end(), target.pin) - b.entries.begin())
                           << ' ' << target.atZero << ' ' << target.atOne;
                stream << '\n';
            }
            for (int slot = 0; slot < snapshotCount; ++slot)
            {
                const auto& snap = snapshot (i, slot);
                if (snap.values.empty()) continue;
                stream << "S " << i << ' ' << slot << ' ' << std::quoted (snap.name) << ' ' << snap.values.size();
                for (const auto& v : snap.values)
                    stream << ' ' << (std::find (b.entries.begin(), b.entries.end(), v.pin) - b.entries.begin()) << ' ' << v.value;
                stream << '\n';
            }
        }
        return stream.str();
    }
    bool fromText (const std::string& text)
    {
        if (text.size() > maxTextSize) return false;
        std::istringstream input (text);
        input.imbue (std::locale::classic());
        std::string line;
        if (! std::getline (input, line)) return false;
        const auto header = strip (line);
        const bool v5 = header == "LYNX-DASHBOARD 5";
        const bool v4 = v5 || header == "LYNX-DASHBOARD 4";
        const bool v3 = v4 || header == "LYNX-DASHBOARD 3";
        if (! v3 && header != "LYNX-DASHBOARD 1" && header != "LYNX-DASHBOARD 2") return false;
        if (! v3 && text.size() > 65536) return false;
        const int maxKind = (int) (v5 ? Kind::noteFxSwitch : header == "LYNX-DASHBOARD 1" ? Kind::instrumentParam : Kind::arpEnabled);
        Layout next;
        std::array<bool, bankCount> seenBank {};
        std::array<std::array<bool, macroCount>, bankCount> seenMacro {};
        std::array<std::array<bool, snapshotCount>, bankCount> seenSnapshot {};
        while (std::getline (input, line))
        {
            std::istringstream row (strip (line));
            row.imbue (std::locale::classic());
            if (! v3)
            {
                Pin p;
                if (! readPin (row, p, maxKind) || ! next.add (std::move (p))) return false;
            }
            else
            {
                char type = 0;
                int i = -1;
                if (! (row >> type >> i) || ! validBank (i)) return false;
                const auto n = (std::size_t) i;
                if (type == 'B')
                {
                    std::string name;
                    if (seenBank[n] || ! readQuoted (row, name) || ! next.rename (i, std::move (name))) return false;
                    seenBank[n] = true;
                }
                else if (type == 'P')
                {
                    Pin p;
                    if (! seenBank[n] || ! readPin (row, p, maxKind) || ! next.add (std::move (p), i)) return false;
                }
                else if (type == 'M')
                {
                    int slot = -1, count = 0;
                    Macro m;
                    if (! seenBank[n] || ! (row >> slot) || ! validMacro (slot) || seenMacro[n][(std::size_t) slot]
                        || ! readQuoted (row, m.name) || ! (row >> count) || count < 1 || count > (int) maxTargets) return false;
                    for (int j = 0; j < count; ++j)
                    {
                        int index = -1;
                        Binding b;
                        if (! (row >> index >> b.atZero >> b.atOne) || index < 0 || index >= (int) next.pins (i).size()) return false;
                        b.pin = next.pins (i)[(std::size_t) index];
                        m.targets.push_back (std::move (b));
                    }
                    if (! next.setMacro (i, slot, std::move (m))) return false;
                    seenMacro[n][(std::size_t) slot] = true;
                }
                else if (type == 'S' && v4)
                {
                    int slot = -1, count = 0;
                    Snapshot snap;
                    if (! seenBank[n] || ! (row >> slot) || ! validSnapshot (slot) || seenSnapshot[n][(std::size_t) slot]
                        || ! readQuoted (row, snap.name) || ! (row >> count) || count < 1 || count > (int) maxPins) return false;
                    for (int j = 0; j < count; ++j)
                    {
                        int index = -1;
                        SnapshotValue v;
                        if (! (row >> index >> v.value) || index < 0 || index >= (int) next.pins (i).size()) return false;
                        v.pin = next.pins (i)[(std::size_t) index];
                        snap.values.push_back (std::move (v));
                    }
                    if (! next.setSnapshot (i, slot, std::move (snap))) return false;
                    seenSnapshot[n][(std::size_t) slot] = true;
                }
                else return false;
            }
            row >> std::ws;
            if (! row.eof()) return false;
        }
        if (v3 && ! std::all_of (seenBank.begin(), seenBank.end(), [] (bool b) { return b; })) return false;
        *this = std::move (next);
        return true;
    }
    bool operator== (const Layout&) const = default;
private:
    std::array<Bank, bankCount> banks;
    static std::string strip (std::string s) { if (! s.empty() && s.back() == '\r') s.pop_back(); return s; }
    static bool readQuoted (std::istream& i, std::string& s)
    {
        i >> std::ws;
        return i.peek() == '"' && (bool) (i >> std::quoted (s));
    }
    static void writePin (std::ostream& out, const Pin& p)
    {
        out << (int) p.kind << ' ' << std::quoted (p.owner) << ' ' << std::quoted (p.device)
            << ' ' << p.parameter << ' ' << std::quoted (p.parameterName);
    }
    static bool readPin (std::istream& in, Pin& p, int maxKind)
    {
        int kind = -1;
        if (! (in >> kind) || kind < (int) Kind::effectMix || kind > maxKind
            || ! readQuoted (in, p.owner) || ! readQuoted (in, p.device)
            || ! (in >> p.parameter) || ! readQuoted (in, p.parameterName)) return false;
        p.kind = (Kind) kind;
        return valid (p);
    }
};
} // namespace lynx::dashboard
