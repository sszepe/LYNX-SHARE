#pragma once

#include <algorithm>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>
#include <vector>
#include <utility>
#include "core/PerformanceOutput.h"

namespace lynx::performanceoutput
{
struct Profile
{
    std::string name;
    Settings settings;
};

// Message-thread-only store. File format is versioned, compact, and parsed
// transactionally: a corrupt/unsupported file cannot partially apply a profile.
class ProfileStore
{
public:
    static constexpr std::size_t maxProfiles = 64;
    static constexpr std::size_t maxNameBytes = 96;

    static bool validName (const std::string& n)
    {
        return ! n.empty() && n.size() <= maxNameBytes
            && std::none_of (n.begin(), n.end(), [] (unsigned char c) { return c < 32 || c == 127; });
    }

    const std::vector<Profile>& all() const noexcept { return profiles; }
    const std::string& activeName() const noexcept { return active; }
    const Profile* find (const std::string& name) const noexcept
    {
        const auto i = std::find_if (profiles.begin(), profiles.end(), [&] (const Profile& p) { return p.name == name; });
        return i == profiles.end() ? nullptr : &*i;
    }

    bool upsert (const std::string& name, const Settings& settings)
    {
        if (! validName (name) || ! settings.valid()) return false;
        for (auto& profile : profiles)
            if (profile.name == name)
            {
                profile.settings = settings;
                return true;
            }
        if (profiles.size() >= maxProfiles) return false;
        profiles.push_back ({ name, settings });
        return true;
    }

    bool select (const std::string& name)
    {
        if (! name.empty() && find (name) == nullptr) return false;
        active = name;
        return true;
    }

    bool erase (const std::string& name)
    {
        const auto i = std::find_if (profiles.begin(), profiles.end(), [&] (const Profile& p) { return p.name == name; });
        if (i == profiles.end()) return false;
        profiles.erase (i);
        if (active == name) active.clear();
        return true;
    }

    std::string toText() const
    {
        std::ostringstream out;
        out.imbue (std::locale::classic());
        out << "LYNX-PA-PROFILES 1\n" << std::quoted (active) << '\n' << std::setprecision (9);
        for (const auto& p : profiles)
        {
            const auto& s = p.settings;
            out << std::quoted (p.name) << ' ' << (int) s.mode << ' ' << s.trimDb << ' ' << s.bassHz
                << ' ' << (s.limiter ? 1 : 0) << ' ' << s.ceilingDb << '\n';
        }
        return out.str();
    }

    bool fromText (const std::string& text)
    {
        if (text.size() > 32768) return false;
        ProfileStore candidate;
        std::istringstream input (text);
        input.imbue (std::locale::classic());
        std::string line, selected;
        if (! std::getline (input, line) || stripCR (line) != "LYNX-PA-PROFILES 1") return false;
        if (! std::getline (input, line)) return false;
        {
            std::istringstream row (stripCR (line));
            row.imbue (std::locale::classic());
            if (! readName (row, selected) || ! atEnd (row)) return false;
        }
        while (std::getline (input, line))
        {
            std::istringstream row (stripCR (line));
            row.imbue (std::locale::classic());
            Settings s;
            std::string name;
            int mode = -1, limiter = -1;
            if (! readName (row, name) || ! (row >> mode >> s.trimDb >> s.bassHz >> limiter >> s.ceilingDb)
                || ! atEnd (row) || mode < 0 || mode > 2 || (limiter != 0 && limiter != 1))
                return false;
            s.mode = (Mode) mode;
            s.limiter = limiter != 0;
            if (candidate.find (name) != nullptr || ! candidate.upsert (name, s)) return false;
        }
        if (! candidate.select (selected)) return false;
        *this = std::move (candidate);
        return true;
    }

private:
    static std::string stripCR (std::string line)
    {
        if (! line.empty() && line.back() == '\r') line.pop_back();
        return line;
    }
    static bool readName (std::istream& row, std::string& name)
    {
        row >> std::ws;
        return row.peek() == '"' && (bool) (row >> std::quoted (name));
    }
    static bool atEnd (std::istream& row) { row >> std::ws; return row.eof(); }
    std::vector<Profile> profiles;
    std::string active;
};
} // namespace lynx::performanceoutput
