#pragma once

// View-only mixer helpers. No JUCE, audio processing or persisted project state.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <string>
#include <vector>

namespace lynx::dashboard::mixerview
{
constexpr int stripsPerPage = 6;
enum class Filter { used, all, returns };

// Mixer inserts have names and indices, not stable instance IDs. Retain the
// ordered topology and refuse edits after a structural change until rebuilt.
struct RouteKey
{
    int destination = -1;
    bool pre = false, audio = false;
    bool operator== (const RouteKey&) const = default;
};
struct TrackKey
{
    std::string name;
    bool utility = false, returns = false;
    std::vector<RouteKey> sends;
    bool operator== (const TrackKey&) const = default;
};
using Topology = std::vector<TrackKey>;
// Once a visible layout becomes stale it must be explicitly rebuilt; an
// undo restoring the same names doesn't reactivate an old mouse gesture.
class TopologyGuard
{
public:
    void reset (std::uint64_t project, std::uint64_t stamp)
    { generation = project; lastStamp = stamp; current = true; ready = true; }
    void clear() { ready = current = false; }
    bool initialized() const { return ready; }
    template<class Check>
    bool matches (std::uint64_t project, std::uint64_t stamp, Check&& check)
    {
        if (! ready || generation != project) return false;
        if (stamp != lastStamp)
        {
            lastStamp = stamp;
            current = current && check();
        }
        return current;
    }
private:
    std::uint64_t generation = 0, lastStamp = 0;
    bool ready = false, current = false;
};


template<class Song>
Topology topologyOf (const Song& song)
{
    Topology keys;
    keys.reserve (song.mixer.size());
    for (const auto& m : song.mixer)
    {
        TrackKey key { m.name, m.current, m.liveReturn, {} };
        for (const auto& send : m.sends)
            key.sends.push_back ({ send.target, send.pre, std::isfinite (send.level) && send.level > 0.0f });
        keys.push_back (std::move (key));
    }
    return keys;
}
inline bool isInsert (const Topology& keys, int index)
{
    return index > 0 && index < (int) keys.size() && ! keys[(std::size_t) index].utility;
}
inline bool unambiguous (const Topology& keys, int index)
{
    if (! isInsert (keys, index)) return false;
    const auto& name = keys[(std::size_t) index].name;
    return ! name.empty() && std::count_if (keys.begin(), keys.end(), [&] (const auto& key) { return key.name == name; }) == 1;
}
template<class Song>
std::vector<int> inserts (const Song& song, const Topology& keys, Filter filter)
{
    std::vector<int> out;
    for (int i = 1; i < (int) keys.size(); ++i)
        if (isInsert (keys, i))
        {
            const bool returns = keys[(std::size_t) i].returns;
            if (filter == Filter::all || (filter == Filter::returns && returns)
                || (filter == Filter::used && (returns || song.insertInUse (i))))
                out.push_back (i);
        }
    return out;
}
inline int pageCount (std::size_t count)
{
    return std::max (1, ((int) count + stripsPerPage - 1) / stripsPerPage);
}
inline std::vector<int> page (const std::vector<int>& tracks, int number)
{
    number = std::clamp (number, 0, pageCount (tracks.size()) - 1);
    const auto first = std::min (tracks.size(), (std::size_t) (number * stripsPerPage));
    const auto last = std::min (tracks.size(), first + stripsPerPage);
    return { tracks.begin() + (std::ptrdiff_t) first, tracks.begin() + (std::ptrdiff_t) last };
}
// Only established non-master audio sends. A zero-gain route can be a
// sidechain: never turn it into an audible route from this view.
inline bool hasAudioSend (const Topology& keys, int from, int to)
{
    if (from == to || ! unambiguous (keys, from) || ! unambiguous (keys, to)) return false;
    const auto& routes = keys[(std::size_t) from].sends;
    return std::count_if (routes.begin(), routes.end(), [to] (const auto& route) { return route.destination == to; }) == 1
        && std::any_of (routes.begin(), routes.end(), [to] (const auto& route) { return route.destination == to && route.audio; });
}
inline std::vector<int> destinations (const Topology& keys)
{
    std::vector<int> out;
    for (int source = 1; source < (int) keys.size(); ++source)
        if (isInsert (keys, source))
            for (const auto& route : keys[(std::size_t) source].sends)
                if (hasAudioSend (keys, source, route.destination))
                    out.push_back (route.destination);
    std::sort (out.begin(), out.end(), [&] (int a, int b) {
        const auto ar = keys[(std::size_t) a].returns, br = keys[(std::size_t) b].returns;
        return ar != br ? ar > br : a < b; // return buses first
    });
    out.erase (std::unique (out.begin(), out.end()), out.end());
    return out;
}
inline float safeSendGain (float requested, float existing)
{
    // At the bottom leave a practically silent -120 dB route, not a
    // sidechain. Never raise an already quieter route to the floor.
    if (! std::isfinite (requested) || ! std::isfinite (existing) || existing <= 0.0f)
        return existing;
    return std::max (std::min (existing, 0.000001f), requested);
}

constexpr float floorDb = -60.0f;
inline float peakDb (float gain)
{
    return ! std::isfinite (gain) || gain <= 0.0f ? floorDb : std::clamp (20.0f * std::log10 (gain), floorDb, 24.0f);
}
inline float meterFraction (float db)
{
    return std::clamp ((db - floorDb) / (0.0f - floorDb), 0.0f, 1.0f);
}

struct Meter
{
    float level = floorDb, held = floorDb;
    double holdSeconds = 0.0;
    bool over = false;
    void tick (float gain, double elapsed)
    {
        elapsed = std::isfinite (elapsed) ? std::clamp (elapsed, 0.0, 1.0) : 0.0;
        if (! std::isfinite (gain) || gain < 0.0f) gain = 0.0f;
        const auto db = peakDb (gain);
        level = std::max (db, level - (float) elapsed * 26.0f);
        if (db >= held) { held = db; holdSeconds = 1.0; }
        else
        {
            holdSeconds = std::max (0.0, holdSeconds - elapsed);
            if (holdSeconds == 0.0) held = std::max (db, held - (float) elapsed * 20.0f);
        }
        over = over || gain >= 1.0f;
    }
    void resetOver() { over = false; }
};
} // namespace lynx::dashboard::mixerview
