#pragma once
#include "core/KeyRegions.h"

namespace lynx::notefxkey
{
// root < 0: no source override (use transport). An explicit zero mask
// prevents inheriting another clip's key; the device uses its local fallback.
inline vfx::ProjectScale mask (const projectkey::Key& key)
{
    std::uint16_t result = 0;
    for (int interval : projectkey::intervals (key))
        if (interval >= 0 && interval < 12) result |= (std::uint16_t) (1u << interval);
    return { key.root, result };
}
inline vfx::ProjectScale apply (const keyregions::State& state, vfx::ProjectScale fallback)
{
    if (state.kind == keyregions::State::key) return mask (state.value);
    if (state.kind == keyregions::State::none) return {};
    return fallback;
}
inline vfx::ProjectScale timeline (const Song& song, std::int64_t tick)
{
    return apply (keyregions::stateAt (song.markers(), tick), projectkey::noteFxScale (song));
}
inline vfx::ProjectScale pattern (const Pattern& p, std::int64_t tick)
{
    return apply (keyregions::stateAt (p, tick), { -1, 0 });
}
inline vfx::ProjectScale clip (const Song& song, const Clip& c, const Pattern& p,
                              std::int64_t patternTick, std::int64_t songTick)
{
    auto base = timeline (song, songTick);
    if (song.clipGrid && c.gridSlot >= 0 && (std::size_t) c.gridSlot < song.clipGrid->slots.size())
    {
        const auto& slot = song.clipGrid->slots[(std::size_t) c.gridSlot];
        // Clip-launch clock isn't the arrangement timeline.
        base = projectkey::noteFxScale (song);
        if (! slot.scaleOn) base = {};
        else if (slot.ownScale)
        {
            if (const auto key = projectkey::clipKey (slot, song)) base = mask (*key);
            else base = {};
        }
    }
    return apply (keyregions::stateAt (p, patternTick), base);
}
}
