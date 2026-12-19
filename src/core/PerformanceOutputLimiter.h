#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace lynx::performanceoutput
{
// Four-times, 32-tap, DC-normalised Blackman-windowed sinc interpolation.
// This is an inter-sample peak estimator, not a certified BS.1770 meter.
class Peak4x
{
public:
    static constexpr int taps = 32;

    struct Reading
    {
        float a = 0.0f, b = 0.0f, bound = 0.0f;
    };

    Peak4x() noexcept
    {
        constexpr double pi = 3.14159265358979323846;
        for (int phase = 1; phase < 4; ++phase)
        {
            double total = 0.0;
            auto& weights = coefficients[(std::size_t) (phase - 1)];
            for (int k = 0; k < taps; ++k)
            {
                const auto x = k - (taps / 2 - 1.0) - phase / 4.0;
                const auto sinc = std::sin (pi * x) / (pi * x);
                const auto w = 0.42 + 0.5 * std::cos (pi * x / (taps / 2.0)) + 0.08 * std::cos (2.0 * pi * x / (taps / 2.0));
                weights[(std::size_t) k] = (float) (sinc * w);
                total += sinc * w;
            }
            for (auto& weight : weights)
                weight = (float) (weight / total);
        }
    }

    void reset() noexcept { historyA = {}; historyB = {}; cursor = 0; }

    // Always include the native sample peak. Interpolated phases refer to
    // the interval whose full 32-sample support just arrived.
    Reading push (float a, float b, bool conservative = false) noexcept
    {
        // Mirrored ring: the entire chronological window is contiguous.
        historyA[cursor] = historyA[cursor + taps] = a;
        historyB[cursor] = historyB[cursor + taps] = b;
        cursor = (cursor + 1) % taps;
        const auto* ha = historyA.data() + cursor;
        const auto* hb = historyB.data() + cursor;
        Reading reading { std::abs (a), std::abs (b), std::max (std::abs (a), std::abs (b)) };
        for (const auto& weights : coefficients)
        {
            float sumA = 0.0f, sumB = 0.0f;
            float absA = 0.0f, absB = 0.0f;
            for (int k = 0; k < taps; ++k)
            {
                const auto c = weights[(std::size_t) k] * ha[k];
                const auto d = weights[(std::size_t) k] * hb[k];
                sumA += c;
                sumB += d;
                if (conservative)
                {
                    absA += std::abs (c);
                    absB += std::abs (d);
                }
            }
            reading.a = std::max (reading.a, std::abs (sumA));
            reading.b = std::max (reading.b, std::abs (sumB));
            if (conservative)
            {
                // For independently varying gains in [0,g], the reconstructed
                // phase is bounded by g*max(sum positive terms, -sum negative
                // terms). This is tighter than a sum-of-absolute-values bound
                // and stays safe even across attack/release or safety mute.
                reading.bound = std::max ({ reading.bound,
                    0.5f * (absA + std::abs (sumA)), 0.5f * (absB + std::abs (sumB)) });
            }
        }
        return reading;
    }

private:
    std::array<std::array<float, taps>, 3> coefficients {};
    std::array<float, 2 * taps> historyA {}, historyB {};
    std::size_t cursor = 0;
};

// Fixed-capacity monotonic maximum queue. Allocated only in prepare().
class PeakWindow
{
public:
    void prepare (int length) { entries.resize ((std::size_t) length + 1); clear(); }
    void clear() noexcept { head = count = 0; }
    float push (std::int64_t index, float value, int length) noexcept
    {
        const auto size = entries.size();
        while (count != 0 && entries[head].index <= index - length)
        {
            head = (head + 1) % size;
            --count;
        }
        while (count != 0 && entries[(head + count - 1) % size].value <= value)
            --count;
        entries[(head + count) % size] = { index, value };
        ++count;
        return entries[head].value;
    }

private:
    struct Entry { std::int64_t index = 0; float value = 0.0f; };
    std::vector<Entry> entries;
    std::size_t head = 0, count = 0;
};

// Linked, lookahead inter-sample peak safety limiter. Only used on the
// physical PA channels, after all routed contributions have been mixed.
// No allocation, locks, or coefficient generation in its sample loop.
class Limiter
{
public:
    void prepare (double sampleRate)
    {
        rate = std::clamp (sampleRate, 1000.0, 384000.0);
        // Keep enough future context for every contributing interpolation
        // window. Normal device rates use approximately 5 ms lookahead.
        delay = std::max (Peak4x::taps - 1, (int) std::ceil (0.005 * rate));
        ringA.resize ((std::size_t) delay + 1);
        ringB.resize ((std::size_t) delay + 1);
        bounds.resize ((std::size_t) delay + 1);
        future.prepare (delay + 1);
        nearWindow.prepare (Peak4x::taps);
        attack = (float) (1.0 - std::exp (-1.0 / (0.001 * rate)));
        release = (float) (1.0 - std::exp (-1.0 / (0.100 * rate)));
        reset();
    }

    void reset() noexcept
    {
        std::fill (ringA.begin(), ringA.end(), 0.0f);
        std::fill (ringB.begin(), ringB.end(), 0.0f);
        std::fill (bounds.begin(), bounds.end(), 0.0f);
        detector.reset();
        future.clear();
        nearWindow.clear();
        index = 0;
        gain = 1.0f;
    }

    int latencySamples() const noexcept { return delay; }
    float currentGain() const noexcept { return gain; }

    void push (float& a, float& b, float ceiling) noexcept
    {
        const auto size = ringA.size();
        if (size == 0) return;
        const auto position = (std::size_t) index % size;
        ringA[position] = a;
        ringB[position] = b;
        const auto reading = detector.push (a, b, true);
        bounds[position] = reading.bound;

        // A lookahead envelope anticipates peaks; the near window provides
        // a hard gain constraint that covers ALL 32 taps influencing the
        // output estimate. A small numerical/interpolation margin is used.
        const auto targetLevel = ceiling * 0.95f;
        const auto maxFuture = future.push (index, reading.bound, delay + 1);
        const auto target = cap (targetLevel, maxFuture);
        gain += (target - gain) * (target < gain ? attack : release);

        const auto outputIndex = index - delay;
        const auto latestRelevant = outputIndex + Peak4x::taps - 1;
        const auto relevantBound = latestRelevant >= 0 ? bounds[(std::size_t) latestRelevant % size] : 0.0f;
        const auto maxNear = nearWindow.push (latestRelevant, relevantBound, Peak4x::taps);
        gain = std::min (gain, cap (targetLevel, maxNear));
        if (outputIndex >= 0)
        {
            const auto read = (std::size_t) outputIndex % size;
            a = ringA[read] * gain;
            b = ringB[read] * gain;
        }
        else
            a = b = 0.0f;
        ++index;
    }

private:
    static float cap (float ceiling, float peak) noexcept { return peak > ceiling ? ceiling / peak : 1.0f; }
    Peak4x detector;
    PeakWindow future, nearWindow; // not "near": <windows.h> defines it (and "far") as an empty macro
    std::vector<float> ringA, ringB, bounds;
    std::int64_t index = 0;
    double rate = 48000.0;
    int delay = 0;
    float gain = 1.0f, attack = 1.0f, release = 1.0f;
};
} // namespace lynx::performanceoutput
