#pragma once
#include <algorithm>
#include <cmath>

namespace lynx::dashboard
{
// Message-thread interpolation of normalized continuous macro destinations.
inline float macroSlewValue (float from, float to, double elapsedMs, double durationMs) noexcept
{
    if (! std::isfinite (durationMs) || durationMs <= 0.0) return to;
    const auto t = std::clamp (elapsedMs / durationMs, 0.0, 1.0);
    const auto eased = t * t * (3.0 - 2.0 * t);
    return (float) (from + (to - from) * eased);
}
}
