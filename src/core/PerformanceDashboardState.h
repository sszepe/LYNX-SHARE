#pragma once

// Project-owned, device-independent dashboard pins. Names are deliberate
// semantic selectors (not slot indices); ambiguity fails closed. No JUCE.
#include <algorithm>
#include <cstddef>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace lynx::dashboard
{
enum class Kind { effectMix, effectParam, instrumentParam };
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
    return p.kind >= Kind::effectMix && p.kind <= Kind::instrumentParam
        && validText (p.owner, 256) && validText (p.device, 1024)
        && p.parameter >= 0 && p.parameter <= 65535 && validText (p.parameterName, 256)
        && (p.kind != Kind::effectMix || (p.parameter == 0 && p.parameterName == "Mix"));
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

class Layout
{
public:
    static constexpr std::size_t maxPins = 12, maxTextSize = 65536;
    const std::vector<Pin>& pins() const noexcept { return entries; }
    bool contains (const Pin& p) const
    {
        return std::find (entries.begin(), entries.end(), p) != entries.end();
    }
    bool add (Pin p)
    {
        if (! valid (p) || contains (p) || entries.size() >= maxPins) return false;
        entries.push_back (std::move (p));
        return true;
    }
    bool remove (const Pin& p)
    {
        const auto i = std::find (entries.begin(), entries.end(), p);
        if (i == entries.end()) return false;
        entries.erase (i);
        return true;
    }
    std::string toText() const
    {
        std::ostringstream stream;
        stream.imbue (std::locale::classic());
        stream << "LYNX-DASHBOARD 1\n";
        for (const auto& p : entries)
            stream << (int) p.kind << ' ' << std::quoted (p.owner) << ' ' << std::quoted (p.device)
                   << ' ' << p.parameter << ' ' << std::quoted (p.parameterName) << '\n';
        return stream.str();
    }
    bool fromText (const std::string& text)
    {
        if (text.size() > maxTextSize) return false;
        std::istringstream input (text);
        input.imbue (std::locale::classic());
        std::string line;
        if (! std::getline (input, line) || strip (line) != "LYNX-DASHBOARD 1") return false;
        Layout next;
        while (std::getline (input, line))
        {
            std::istringstream row (strip (line));
            row.imbue (std::locale::classic());
            int kind = -1;
            Pin p;
            if (! (row >> kind) || kind < (int) Kind::effectMix || kind > (int) Kind::instrumentParam
                || ! readQuoted (row, p.owner) || ! readQuoted (row, p.device)
                || ! (row >> p.parameter) || ! readQuoted (row, p.parameterName)) return false;
            row >> std::ws;
            if (! row.eof()) return false;
            p.kind = (Kind) kind;
            if (! next.add (std::move (p))) return false;
        }
        *this = std::move (next);
        return true;
    }
    bool operator== (const Layout&) const = default;
private:
    std::vector<Pin> entries;
    static std::string strip (std::string s) { if (! s.empty() && s.back() == '\r') s.pop_back(); return s; }
    static bool readQuoted (std::istream& i, std::string& s)
    {
        i >> std::ws;
        return i.peek() == '"' && (bool) (i >> std::quoted (s));
    }
};
} // namespace lynx::dashboard
