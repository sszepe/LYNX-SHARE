#include "core/SetListFile.h"
#include "core/SetList.h"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace lynx::projectset
{
namespace
{
std::string trim (const std::string& s)
{
    auto b = s.find_first_not_of (" \t\r\n");
    if (b == std::string::npos)
        return {};
    auto e = s.find_last_not_of (" \t\r\n");
    return s.substr (b, e - b + 1);
}

std::string lower (std::string s)
{
    for (auto& c : s)
        c = (char) std::tolower ((unsigned char) c);
    return s;
}

bool onOff (const std::string& v, bool& out)
{
    const auto l = lower (v);
    if (l == "on" || l == "yes" || l == "true" || l == "1")
        out = true;
    else if (l == "off" || l == "no" || l == "false" || l == "0")
        out = false;
    else
        return false;
    return true;
}

// one line of text: newlines in a value would start a new key
std::string oneLine (const std::string& s)
{
    std::string out = s;
    std::replace (out.begin(), out.end(), '\n', ' ');
    std::replace (out.begin(), out.end(), '\r', ' ');
    return trim (out);
}
} // namespace

ParseResult parse (const std::string& text)
{
    ParseResult r;
    enum class Section { none, set, song, unknown } section = Section::none;
    std::istringstream in (text);
    std::string raw;
    int lineNo = 0;
    const auto error = [&] (const std::string& what) { r.errors.push_back ("line " + std::to_string (lineNo) + ": " + what); };
    while (std::getline (in, raw))
    {
        ++lineNo;
        if (lineNo == 1 && raw.size() >= 3 && (unsigned char) raw[0] == 0xEF && (unsigned char) raw[1] == 0xBB && (unsigned char) raw[2] == 0xBF)
            raw = raw.substr (3); // (a UTF-8 byte order mark from a text editor)
        const auto line = trim (raw);
        if (line.empty() || line[0] == '#' || line[0] == ';')
            continue;
        if (line.front() == '[' && line.back() == ']')
        {
            const auto name = lower (trim (line.substr (1, line.size() - 2)));
            if (name == "set")
                section = Section::set;
            else if (name == "song")
            {
                section = Section::song;
                r.list.entries.emplace_back();
            }
            else
            {
                section = Section::unknown;
                error ("unknown section '" + name + "'");
            }
            continue;
        }
        const auto eq = line.find ('=');
        if (eq == std::string::npos)
        {
            error ("expected key = value");
            continue;
        }
        const auto key = lower (trim (line.substr (0, eq)));
        const auto value = trim (line.substr (eq + 1));
        if (section == Section::set)
        {
            auto& l = r.list;
            if (key == "name")
                l.name = value;
            else if (key == "preload" || key == "plugins" || key == "program")
            {
                auto& flag = key == "preload" ? l.preload : key == "plugins" ? l.preloadPlugins : l.programChange;
                if (! onOff (value, flag))
                    error ("'" + key + "' is on or off");
            }
            else if (key == "navigation")
            {
                const auto v = lower (value);
                if (v == "projects")
                    l.navigation = Navigation::projects;
                else if (v == "scenes")
                    l.navigation = Navigation::scenes;
                else if (v == "nested")
                    l.navigation = Navigation::nested;
                else
                    error ("'navigation' is projects, scenes or nested");
            }
            else if (key == "changes")
            {
                const auto v = lower (value);
                if (v == "ask")
                    l.changes = Changes::ask;
                else if (v == "save")
                    l.changes = Changes::save;
                else if (v == "discard")
                    l.changes = Changes::discard;
                else
                    error ("'changes' is ask, save or discard");
            }
            else
                error ("unknown key '" + key + "'");
        }
        else if (section == Section::song)
        {
            auto& e = r.list.entries.back();
            if (key == "file")
                e.file = value;
            else if (key == "name")
                e.name = value;
            else if (key == "notes")
                e.notes = value;
            else if (key == "end")
            {
                const auto v = lower (value);
                if (v == "stop")
                    e.end = EntryEnd::stop;
                else if (v == "next")
                    e.end = EntryEnd::next;
                else
                    error ("'end' is stop or next");
            }
            else
                error ("unknown key '" + key + "'");
        }
        else if (section == Section::none)
            error ("a key before [set] or [song]");
    }
    // a song without a file is no song
    const auto before = r.list.entries.size();
    r.list.entries.erase (std::remove_if (r.list.entries.begin(), r.list.entries.end(), [] (const Entry& e) { return e.file.empty(); }),
                          r.list.entries.end());
    if (r.list.entries.size() != before)
        r.errors.push_back (std::to_string (before - r.list.entries.size()) + " [song] without a file left out");
    return r;
}

std::string write (const SetList& list)
{
    std::ostringstream o;
    o << "# LYNX SHARE set list\n[set]\n";
    if (! list.name.empty())
        o << "name = " << oneLine (list.name) << "\n";
    o << "preload = " << (list.preload ? "on" : "off") << "\n";
    o << "plugins = " << (list.preloadPlugins ? "on" : "off") << "\n";
    o << "program = " << (list.programChange ? "on" : "off") << "\n";
    o << "navigation = " << (list.navigation == Navigation::scenes ? "scenes"
                                  : list.navigation == Navigation::nested ? "nested" : "projects") << "\n";
    // The existing unsaved-project policy is independent of navigation.
    o << "changes = " << (list.changes == Changes::ask ? "ask" : list.changes == Changes::save ? "save" : "discard") << "\n";
    for (const auto& e : list.entries)
    {
        o << "\n[song]\nfile = " << oneLine (e.file) << "\n";
        if (! e.name.empty())
            o << "name = " << oneLine (e.name) << "\n";
        o << "end = " << (e.end == EntryEnd::next ? "next" : "stop") << "\n";
        if (! e.notes.empty())
            o << "notes = " << oneLine (e.notes) << "\n";
    }
    return o.str();
}

std::string displayName (const Entry& e)
{
    if (! e.name.empty())
        return e.name;
    auto name = e.file;
    if (const auto slash = name.find_last_of ("/\\"); slash != std::string::npos)
        name = name.substr (slash + 1);
    if (const auto dot = name.find_last_of ('.'); dot != std::string::npos && dot > 0)
        name = name.substr (0, dot);
    return name;
}

Step step (const ClipGrid* grid, int lastScene, const SetList* set, int entry, int delta) noexcept
{
    Step s;
    if (delta < -1 || delta > 1)
        return s;
    if (set == nullptr || set->navigation == Navigation::scenes)
    {
        const auto i = grid != nullptr ? setlist::stepSong (*grid, lastScene, delta) : -1;
        return i >= 0 ? Step { Step::Kind::gridSong, i } : s;
    }
    const auto gridSongs = set->navigation == Navigation::nested && grid != nullptr ? (int) grid->songs.size() : 0;
    const auto current = gridSongs > 0 ? setlist::songOf (*grid, lastScene) : -1;
    const auto entries = set != nullptr ? (int) set->entries.size() : 0;
    if (delta == 0)
    {
        if (current >= 0)
            s = { Step::Kind::gridSong, current };
        else if (entry >= 0 && entry < entries)
            s = { Step::Kind::project, entry };
        return s;
    }
    if (gridSongs > 0)
    {
        if (current >= 0 && current + delta >= 0 && current + delta < gridSongs)
            return { Step::Kind::gridSong, current + delta };
        if (current < 0 && delta > 0) // (nothing launched yet: the project's first grid song)
            return { Step::Kind::gridSong, setlist::stepSong (*grid, lastScene, 1) };
    }
    if (entries > 0)
    {
        const auto next = entry < 0 ? (delta > 0 ? 0 : -1) : entry + delta;
        if (next >= 0 && next < entries)
            s = { Step::Kind::project, next };
    }
    return s;
}

bool moveEntry (SetList& list, int from, int to)
{
    const auto n = (int) list.entries.size();
    if (from < 0 || from >= n || to < 0 || to >= n)
        return false;
    auto e = std::move (list.entries[(std::size_t) from]);
    list.entries.erase (list.entries.begin() + from);
    list.entries.insert (list.entries.begin() + to, std::move (e));
    return true;
}
} // namespace lynx::projectset
