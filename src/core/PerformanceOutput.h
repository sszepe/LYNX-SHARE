#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include "core/PerformanceOutputLimiter.h"

namespace lynx::performanceoutput
{
// Device-only master processing. Settings are written by the message thread;
// filter, ramps and correlation accumulators belong to the audio thread.
enum class Mode { stereo = 0, dualMono, monoBass };

struct Settings
{
    Mode mode = Mode::stereo;
    float trimDb = 0.0f;
    float bassHz = 120.0f;
    bool limiter = false;
    float ceilingDb = -1.0f;

    bool valid() const noexcept
    {
        return (mode == Mode::stereo || mode == Mode::dualMono || mode == Mode::monoBass)
            && std::isfinite (trimDb) && trimDb >= -24.0f && trimDb <= 0.0f
            && std::isfinite (bassHz) && bassHz >= 40.0f && bassHz <= 250.0f
            && std::isfinite (ceilingDb) && ceilingDb >= -6.0f && ceilingDb <= -0.5f;
    }
};

class Processor
{
public:
    void setMode (Mode m) noexcept
    {
        if (m == Mode::stereo || m == Mode::dualMono || m == Mode::monoBass)
            mode.store (m, std::memory_order_relaxed);
    }
    Mode getMode() const noexcept { return mode.load (std::memory_order_relaxed); }
    void setTrimDb (float db) noexcept
    {
        if (std::isfinite (db))
            trimDb.store (std::clamp (db, -24.0f, 0.0f), std::memory_order_relaxed);
    }
    float getTrimDb() const noexcept { return trimDb.load (std::memory_order_relaxed); }
    void setBassHz (float hz) noexcept
    {
        if (std::isfinite (hz))
            bassHz.store (std::clamp (hz, 40.0f, 250.0f), std::memory_order_relaxed);
    }
    float getBassHz() const noexcept { return bassHz.load (std::memory_order_relaxed); }

    void setLimiterRequested (bool on) noexcept { limiterRequested.store (on, std::memory_order_relaxed); }
    bool getLimiterRequested() const noexcept { return limiterRequested.load (std::memory_order_relaxed); }
    bool getLimiterActive() const noexcept { return limiterActive.load (std::memory_order_relaxed); }
    void setCeilingDb (float db) noexcept
    {
        if (std::isfinite (db))
            ceilingDb.store (std::clamp (db, -6.0f, -0.5f), std::memory_order_relaxed);
    }
    float getCeilingDb() const noexcept { return ceilingDb.load (std::memory_order_relaxed); }
    float getActiveCeilingDb() const noexcept { return activeCeilingDb.load (std::memory_order_relaxed); }
    int getLatencySamples() const noexcept { return limiterLatency.load (std::memory_order_relaxed); }
    bool needsRestart() const noexcept
    {
        return deviceRunning.load (std::memory_order_relaxed)
            && (getLimiterActive() != getLimiterRequested()
                || (getLimiterActive() && getCeilingDb() != getActiveCeilingDb()));
    }
    bool isDeviceRunning() const noexcept { return deviceRunning.load (std::memory_order_relaxed); }
    void setMuted (bool on) noexcept
    {
        auto old = muteState.load (std::memory_order_relaxed);
        while (! muteState.compare_exchange_weak (old, on ? ((old + 2u) | 1u) : (old & ~std::uint64_t (1)),
                                                  std::memory_order_relaxed)) {}
    }
    std::uint64_t getMuteEpoch() const noexcept { return muteState.load (std::memory_order_relaxed) & ~std::uint64_t (1); }
    bool isMuted() const noexcept { return (muteState.load (std::memory_order_relaxed) & 1u) != 0; }
    // A held remote unmute cannot undo a later mute (including from another thread).
    bool tryUnmute (std::uint64_t epoch) noexcept
    {
        auto expected = epoch | 1u;
        return muteState.compare_exchange_strong (expected, epoch, std::memory_order_relaxed);
    }
    float getReductionDb() const noexcept { return reductionDb.load (std::memory_order_relaxed); }
    Settings getSettings() const noexcept
    {
        return { getMode(), getTrimDb(), getBassHz(), getLimiterRequested(), getCeilingDb() };
    }
    void applySettings (const Settings& settings) noexcept
    {
        if (! settings.valid()) return;
        setMode (settings.mode);
        setTrimDb (settings.trimDb);
        setBassHz (settings.bassHz);
        setLimiterRequested (settings.limiter);
        setCeilingDb (settings.ceilingDb);
        // Never unmute as a side effect of a preset load/reset.
    }

    // Only while the device callback is stopped. Keep the requested settings.
    void prepare (double sampleRate)
    {
        rate = std::isfinite (sampleRate) && sampleRate >= 1000.0 ? std::min (sampleRate, 384000.0) : 44100.0;
        rampSamples = std::max (1, (int) (0.020 * rate));
        mono.reset (getMode() == Mode::dualMono ? 1.0f : 0.0f);
        bass.reset (getMode() == Mode::monoBass ? 1.0f : 0.0f);
        gain.reset (dbToGain (getTrimDb()));
        pole.reset (bassPole (getBassHz()));
        lowSide = 0.0f;
        eL = eR = eLR = 0.0;
        const auto enabled = getLimiterRequested();
        if (enabled)
            limiter.prepare (rate);
        else
            limiter.reset();
        limiterActive.store (enabled, std::memory_order_relaxed);
        activeCeilingDb.store (getCeilingDb(), std::memory_order_relaxed);
        limiterLatency.store (enabled ? limiter.latencySamples() : 0, std::memory_order_relaxed);
        if (isMuted()) setMuted (true); // invalidate a held MIDI unmute over a restart
        muteGain.reset (isMuted() ? 0.0f : 1.0f);
        routeA = routeB = -2;
        outputDetector.reset();
        clearMeters();
        deviceRunning.store (true, std::memory_order_relaxed);
    }

    void stopped() noexcept
    {
        deviceRunning.store (false, std::memory_order_relaxed);
        limiterActive.store (false, std::memory_order_relaxed);
        limiterLatency.store (0, std::memory_order_relaxed);
        clearMeters();
    }

    // L/R are the graph's master pair, BEFORE physical output routing and cue/direct sums.
    // No allocation, locks, device reopening or edits to the project.
    void process (float* left, float* right, int frames) noexcept
    {
        if (frames <= 0)
            return;
        const auto m = getMode();
        mono.target (m == Mode::dualMono ? 1.0f : 0.0f, rampSamples);
        bass.target (m == Mode::monoBass ? 1.0f : 0.0f, rampSamples);
        gain.target (dbToGain (getTrimDb()), rampSamples);
        pole.target (bassPole (getBassHz()), rampSamples);
        const bool pair = left != nullptr && right != nullptr && left != right;
        sourceStereo.store (pair, std::memory_order_relaxed);
        double ll = 0.0, rr = 0.0, lr = 0.0;
        for (int i = 0; i < frames; ++i)
        {
            const auto fold = mono.next(), narrow = bass.next(), a = pole.next(), g = gain.next();
            if (! pair)
            {
                if (auto* single = left != nullptr ? left : right; single != nullptr)
                    single[i] = sane (single[i]) * g;
                continue;
            }

            const auto l = sane (left[i]), r = sane (right[i]);
            ll += (double) l * l;
            rr += (double) r * r;
            lr += (double) l * r;
            const auto mid = 0.5f * l + 0.5f * r;
            const auto side = 0.5f * l - 0.5f * r;
            // Keep the side low-pass warm, even in stereo, so switching has no filter reset.
            lowSide += a * (side - lowSide);
            if (std::abs (lowSide) < 1.0e-20f)
                lowSide = 0.0f;
            if (fold == 1.0f)
            {
                left[i] = right[i] = mid * g;
            }
            else if (fold != 0.0f || narrow != 0.0f)
            {
                // A complementary one-pole high-pass on Side only. Mid stays unchanged.
                const auto s = (side - narrow * lowSide) * (1.0f - fold);
                left[i] = (mid + s) * g;
                right[i] = (mid - s) * g;
            }
            else if (g != 1.0f)
            {
                left[i] = l * g;
                right[i] = r * g;
            }
            else
            {
                left[i] = l;
                right[i] = r;
            }
            // Neutral stereo + 0 dB leaves all normal finite samples unchanged.
        }
        if (pair)
        {
            // Roughly 200 ms power-weighted correlation of the original stereo master.
            const auto w = 1.0 - std::exp (-frames / (0.2 * rate));
            eL += w * (ll / frames - eL);
            eR += w * (rr / frames - eR);
            eLR += w * (lr / frames - eLR);
        }
        else
        {
            lowSide = 0.0f;
            eL = eR = eLR = 0.0;
        }
        const auto valid = pair && eL > 1.0e-10 && eR > 1.0e-10;
        correlation.store (valid ? (float) std::clamp (eLR / std::sqrt (eL * eR), -1.0, 1.0) : 2.0f,
                           std::memory_order_relaxed);
    }

    // Final PA safety stage. Runs after routing and global device gain, on the
    // selected physical channels ONLY. Separate cue/direct channels bypass it.
    // The limiter delay is chosen when the device starts, never switched live.
    void protect (float* first, float* second, int frames, int firstSlot, int secondSlot) noexcept
    {
        if (first == second) second = nullptr;
        const auto aSlot = first != nullptr ? firstSlot : -1;
        const auto bSlot = second != nullptr ? secondSlot : -1;
        if (aSlot != routeA || bSlot != routeB)
        {
            limiter.reset(); // don't send buffered audio to a newly selected route
            outputDetector.reset();
            routeA = aSlot;
            routeB = bSlot;
            muteGain.reset (isMuted() ? 0.0f : 1.0f);
        }
        const auto mute = isMuted();
        muteGain.target (mute ? 0.0f : 1.0f, std::max (1, (int) (rate * (mute ? 0.005 : 0.030))));
        const auto enabled = getLimiterActive();
        const auto ceiling = dbToGain (getActiveCeilingDb());
        float minGain = 1.0f;
        for (int i = 0; i < frames; ++i)
        {
            auto a = first != nullptr ? first[i] : 0.0f;
            auto b = second != nullptr ? second[i] : 0.0f;
            // Do not feed NaN/Inf or pathological magnitudes into a history.
            a = sane (a);
            b = sane (b);
            if (enabled)
            {
                limiter.push (a, b, ceiling);
                minGain = std::min (minGain, limiter.currentGain());
            }
            const auto m = muteGain.next();
            if (first != nullptr) first[i] = m == 0.0f ? 0.0f : a * m;
            if (second != nullptr) second[i] = m == 0.0f ? 0.0f : b * m;
        }
        reductionDb.store (20.0f * std::log10 (std::max (minGain, 1.0e-12f)), std::memory_order_relaxed);
    }

    // Clear stale delayed audio when a callback is deliberately held silent.
    // Audio thread only; keep settings and the overload latch.
    void discardBufferedAudio() noexcept
    {
        limiter.reset();
        outputDetector.reset();
        routeA = routeB = -2;
        peakA.store (0.0f, std::memory_order_relaxed);
        peakB.store (0.0f, std::memory_order_relaxed);
        truePeakA.store (0.0f, std::memory_order_relaxed);
        truePeakB.store (0.0f, std::memory_order_relaxed);
        reductionDb.store (0.0f, std::memory_order_relaxed);
    }

    // The chosen physical master output(s), after all mixing / device gain and protection but before clipping.
    // If Cue shares these PA channels its contribution is intentionally included in the meter.
    void observe (const float* first, const float* second, int frames) noexcept
    {
        activeOutputs.store ((first != nullptr ? 1 : 0) + (second != nullptr ? 1 : 0),
                             std::memory_order_relaxed);
        float a = 0.0f, b = 0.0f, ta = 0.0f, tb = 0.0f;
        for (int i = 0; i < frames; ++i)
        {
            const auto l = first != nullptr ? first[i] : 0.0f, r = second != nullptr ? second[i] : 0.0f;
            a = std::max (a, std::abs (l));
            b = std::max (b, std::abs (r));
            const auto p = outputDetector.push (l, r);
            ta = std::max (ta, p.a);
            tb = std::max (tb, p.b);
        }
        raisePeak (truePeakA, ta);
        raisePeak (truePeakB, tb);
        raisePeak (peakA, a);
        raisePeak (peakB, b);
        if (ta >= 1.0f || tb >= 1.0f)
            clipped.store (true, std::memory_order_relaxed);
    }

    float takePeakA() noexcept { return peakA.exchange (0.0f, std::memory_order_relaxed); }
    float takePeakB() noexcept { return peakB.exchange (0.0f, std::memory_order_relaxed); }
    float takeTruePeakA() noexcept { return truePeakA.exchange (0.0f, std::memory_order_relaxed); }
    float takeTruePeakB() noexcept { return truePeakB.exchange (0.0f, std::memory_order_relaxed); }
    int getActiveOutputs() const noexcept { return activeOutputs.load (std::memory_order_relaxed); }
    bool hasStereoSource() const noexcept { return sourceStereo.load (std::memory_order_relaxed); }
    // 2 = unavailable (silence or no stereo source); otherwise [-1, 1].
    float getCorrelation() const noexcept { return correlation.load (std::memory_order_relaxed); }
    bool hasClipped() const noexcept { return clipped.load (std::memory_order_relaxed); }
    void resetClip() noexcept { clipped.store (false, std::memory_order_relaxed); }
    void clearMeters() noexcept
    {
        peakA.store (0.0f, std::memory_order_relaxed);
        peakB.store (0.0f, std::memory_order_relaxed);
        truePeakA.store (0.0f, std::memory_order_relaxed);
        truePeakB.store (0.0f, std::memory_order_relaxed);
        reductionDb.store (0.0f, std::memory_order_relaxed);
        activeOutputs.store (0, std::memory_order_relaxed);
        sourceStereo.store (false, std::memory_order_relaxed);
        correlation.store (2.0f, std::memory_order_relaxed);
        resetClip();
    }

private:
    struct Ramp
    {
        float value = 0.0f, goal = 0.0f, step = 0.0f;
        int remaining = 0;
        void reset (float v) noexcept { value = goal = v; step = 0.0f; remaining = 0; }
        void target (float v, int samples) noexcept
        {
            if (v == goal) return;
            goal = v;
            remaining = samples;
            step = (goal - value) / (float) samples;
        }
        float next() noexcept
        {
            if (remaining > 0)
            {
                if (--remaining == 0) value = goal;
                else value += step;
            }
            return value;
        }
    };
    float sane (float value) noexcept
    {
        if (std::isfinite (value) && std::abs (value) <= 1.0e6f) return value;
        clipped.store (true, std::memory_order_relaxed);
        return 0.0f;
    }
    static float dbToGain (float db) noexcept { return std::pow (10.0f, db / 20.0f); }
    float bassPole (float hz) const noexcept
    {
        return (float) (1.0 - std::exp (-6.283185307179586 * hz / rate));
    }
    static void raisePeak (std::atomic<float>& peak, float value) noexcept
    {
        auto old = peak.load (std::memory_order_relaxed);
        while (value > old && ! peak.compare_exchange_weak (old, value, std::memory_order_relaxed)) {}
    }

    std::atomic<Mode> mode { Mode::stereo };
    std::atomic<float> trimDb { 0.0f }, bassHz { 120.0f };
    std::atomic<float> peakA { 0.0f }, peakB { 0.0f }, correlation { 2.0f };
    std::atomic<float> truePeakA { 0.0f }, truePeakB { 0.0f }, reductionDb { 0.0f };
    std::atomic<float> ceilingDb { -1.0f }, activeCeilingDb { -1.0f };
    std::atomic<bool> limiterRequested { false }, limiterActive { false }, deviceRunning { false };
    std::atomic<int> limiterLatency { 0 };
    std::atomic<std::uint64_t> muteState { 0 };
    Limiter limiter;
    Peak4x outputDetector;
    Ramp muteGain { 1.0f, 1.0f };
    int routeA = -2, routeB = -2;
    std::atomic<int> activeOutputs { 0 };
    std::atomic<bool> sourceStereo { false }, clipped { false };
    double rate = 44100.0;
    int rampSamples = 882;
    Ramp mono, bass, gain { 1.0f, 1.0f }, pole;
    float lowSide = 0.0f;
    double eL = 0.0, eR = 0.0, eLR = 0.0;
};
} // namespace lynx::performanceoutput
