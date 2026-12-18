// Standalone DSP regression tests, no JUCE/device needed.
// c++ -std=c++20 -O2 -Wall -Wextra -pedantic -Isrc tests/PerformanceOutputModeTests.cpp -o /tmp/lynx-performance-output-tests
#include "core/PerformanceOutput.h"
#include "core/PerformanceOutputProfiles.h"
#include <cassert>
#include <array>
#include <iostream>
#include <vector>
#include <random>
#include <limits>

using lynx::performanceoutput::Mode;
using lynx::performanceoutput::Processor;
namespace
{
bool near (float a, float b, float tolerance = 0.0001f) { return std::abs (a - b) <= tolerance; }
constexpr int rate = 48000;
constexpr int block = 64;
constexpr double tau = 6.283185307179586;

void neutralAndFold()
{
    Processor p;
    p.prepare (rate);
    std::array<float, 4> l { 0.4f, -0.5f, 0.25f, 0.0f }, r { -0.7f, 0.5f, 0.25f, 0.8f };
    const auto oldL = l, oldR = r;
    p.process (l.data(), r.data(), (int) l.size());
    assert (l == oldL && r == oldR);
    p.setMode (Mode::dualMono);
    p.prepare (rate);
    p.process (l.data(), r.data(), (int) l.size());
    for (int i = 0; i < (int) l.size(); ++i)
    {
        assert (l[i] == r[i]);
        assert (near (l[i], 0.5f * (oldL[i] + oldR[i])));
    }
    assert (l[1] == 0.0f);
    assert (near (l[2], 0.25f));
    assert (near (l[3], 0.4f));
}

void rampAndTrim()
{
    Processor p;
    p.prepare (rate);
    p.setMode (Mode::dualMono);
    p.setTrimDb (-6.0f);
    std::vector<float> l (1200, 0.8f), r (1200, 0.0f);
    p.process (l.data(), r.data(), (int) l.size());
    assert (l.front() > 0.79f && r.front() < 0.002f);
    for (size_t i = 1; i < l.size(); ++i)
    {
        assert (std::abs (l[i] - l[i-1]) < 0.002f);
        assert (std::abs (r[i] - r[i-1]) < 0.002f);
    }
    const auto target = 0.4f * std::pow (10.0f, -6.0f / 20.0f);
    assert (near (l.back(), target) && l.back() == r.back());
    p.setMode (Mode::stereo);
    p.setTrimDb (0);
    std::fill (l.begin(), l.end(), 0.8f);
    std::fill (r.begin(), r.end(), 0.0f);
    p.process (l.data(), r.data(), (int) l.size());
    assert (near (l.front(), target, 0.002f) && near (r.front(), target, 0.002f));
    assert (l.back() == 0.8f && r.back() == 0.0f);
    p.setTrimDb (10);
    assert (p.getTrimDb() == 0);
    p.setTrimDb (-100);
    assert (p.getTrimDb() == -24);
}

double sideRatio (float hz, int sampleRate)
{
    Processor p;
    p.setMode (Mode::monoBass);
    p.setBassHz (120);
    p.prepare (sampleRate);
    std::array<float, block> l {}, r {};
    double before = 0.0, after = 0.0;
    for (int start = 0; start < sampleRate; start += block)
    {
        for (int i = 0; i < block; ++i)
        {
            const auto v = (float) (0.5 * std::sin (tau * hz * (start + i) / sampleRate));
            l[i] = 0.2f + v;
            r[i] = 0.2f - v;
            if (start > sampleRate / 4) before += (double) v * v;
        }
        p.process (l.data(), r.data(), block);
        for (int i = 0; i < block; ++i)
        {
            assert (near (0.5f * (l[i] + r[i]), 0.2f));
            assert (std::isfinite (l[i]) && std::isfinite (r[i]));
            const auto side = 0.5 * (l[i] - r[i]);
            if (start > sampleRate / 4) after += side * side;
        }
    }
    return std::sqrt (after / before);
}

void meterAndSingleChannel()
{
    Processor p;
    p.setMode (Mode::dualMono);
    p.setTrimDb (-6);
    p.prepare (rate);
    std::array<float, 4> l { 1, -1, 0.5f, 0 }, r { -1, 1, -0.5f, 0 };
    p.process (l.data(), r.data(), 4);
    assert (p.hasStereoSource());
    assert (near (p.getCorrelation(), -1));
    for (auto v : l) assert (v == 0);
    l = { 1.25f, -0.5f, 0, 0 };
    r = { 0.2f, -0.7f, 0, 0 };
    p.observe (l.data(), r.data(), 4);
    assert (p.getActiveOutputs() == 2);
    assert (p.hasClipped());
    assert (near (p.takePeakA(), 1.25f));
    assert (near (p.takePeakB(), 0.7f));
    assert (p.takePeakA() == 0);
    p.resetClip();
    assert (!p.hasClipped());
    p.observe (l.data(), nullptr, 4);
    assert (p.getActiveOutputs() == 1 && p.hasClipped());
    l = { 1, 0.5f, -0.5f, 0 };
    p.process (l.data(), nullptr, 4);
    assert (!p.hasStereoSource());
    assert (p.getCorrelation() > 1);
    assert (near (l[0], std::pow (10.0f, -6.0f / 20.0f)));
    p.prepare (44100);
    assert (p.getMode() == Mode::dualMono && p.getTrimDb() == -6);
    assert (p.getActiveOutputs() == 0 && !p.hasClipped());
    p.process (nullptr, nullptr, 4);
    p.observe (nullptr, nullptr, 4);
    assert (p.getActiveOutputs() == 0);
}

// Independent, longer 8x reconstruction used only as a regression check on
// representative signals. The production meter itself uses a 32-tap 4x FIR.
double referencePeak (const std::vector<float>& samples)
{
    double peak = 0.0;
    for (auto v : samples) peak = std::max (peak, (double) std::abs (v));
    constexpr int half = 32;
    std::array<std::array<double, 2 * half>, 7> kernels {};
    for (int phase = 1; phase < 8; ++phase)
    {
        auto& weights = kernels[(std::size_t) phase - 1];
        double sum = 0.0;
        for (int k = 0; k < 2 * half; ++k)
        {
            const auto x = k - (half - 1) - phase / 8.0;
            const auto w = 0.42 + 0.5 * std::cos (0.5 * tau * x / half)
                                   + 0.08 * std::cos (tau * x / half);
            weights[(std::size_t) k] = std::sin (0.5 * tau * x) / (0.5 * tau * x) * w;
            sum += weights[(std::size_t) k];
        }
        for (auto& w : weights) w /= sum;
    }
    for (int i = 0; i < (int) samples.size(); ++i)
        for (const auto& weights : kernels)
        {
            double value = 0.0;
            for (int k = 0; k < 2 * half; ++k)
            {
                const auto j = i + k - (half - 1);
                if (j >= 0 && j < (int) samples.size()) value += weights[(std::size_t) k] * samples[(std::size_t) j];
            }
            peak = std::max (peak, std::abs (value));
        }
    return peak;
}

void profiles()
{
    using namespace lynx::performanceoutput;
    ProfileStore p;
    Settings s { Mode::monoBass, -7.5f, 93.0f, true, -1.5f };
    assert (p.upsert ("Club \"A\" \\ venue", s));
    assert (p.upsert ("Mono room", { Mode::dualMono, -3.0f, 120.0f, false, -1.0f }));
    assert (p.select ("Club \"A\" \\ venue"));
    ProfileStore q;
    const auto text = p.toText();
    assert (q.fromText (text) && q.toText() == text);
    const auto* venue = q.find (q.activeName());
    assert (venue && venue->settings.mode == Mode::monoBass && venue->settings.limiter);
    assert (venue->settings.trimDb == -7.5f && venue->settings.ceilingDb == -1.5f);
    assert (! q.fromText ("LYNX-PA-PROFILES 2\n\"\"\n"));
    assert (! q.fromText ("LYNX-PA-PROFILES 1\n\"missing\"\n"));
    assert (! q.fromText ("LYNX-PA-PROFILES 1\n\"\"\n\"broken\" 9 0 120 0 -1\n"));
    assert (! q.fromText ("LYNX-PA-PROFILES 1\n\"\"\n\"broken\" 0 3 120 0 -1\n"));
    assert (q.toText() == text); // corrupt text is transactional
    assert (! q.upsert ("bad\nname", s));
    assert (q.erase (q.activeName()) && q.activeName().empty());
    assert (q.all().size() == 1);

    Processor pAudio;
    pAudio.setMuted (true);
    pAudio.applySettings (s);
    assert (pAudio.isMuted() && pAudio.getMode() == Mode::monoBass && pAudio.getLimiterRequested());
    pAudio.prepare (rate);
    assert (pAudio.getLimiterActive() && pAudio.getLatencySamples() == 240);
    pAudio.applySettings ({});
    assert (pAudio.isMuted() && pAudio.needsRestart() && pAudio.getLimiterActive());
    pAudio.stopped();
    assert (! pAudio.isDeviceRunning() && ! pAudio.getLimiterActive() && ! pAudio.needsRestart());
    pAudio.prepare (rate);
    assert (! pAudio.getLimiterActive() && pAudio.getLatencySamples() == 0 && pAudio.isMuted());
}

void safetyMuteAndDelay()
{
    Processor p;
    p.prepare (rate);
    std::vector<float> a (1600, 0.5f), b (1600, -0.5f), cue (1600, 0.25f);
    p.protect (a.data(), b.data(), (int) a.size(), 2, 3);
    assert (a[0] == 0.5f && b[0] == -0.5f && cue[0] == 0.25f);
    p.setMuted (true);
    p.protect (a.data(), b.data(), (int) a.size(), 2, 3);
    assert (a[0] > 0.49f && a[239] == 0.0f && b.back() == 0.0f);
    assert (cue.back() == 0.25f);
    p.setMuted (false);
    std::fill (a.begin(), a.end(), 0.5f);
    std::fill (b.begin(), b.end(), -0.5f);
    p.protect (a.data(), b.data(), (int) a.size(), 2, 3);
    assert (a[0] > 0 && a[0] < 0.001f);
    assert (a[1439] == 0.5f && b.back() == -0.5f);
    p.setLimiterRequested (true);
    assert (p.needsRestart() && ! p.getLimiterActive());
    p.prepare (rate);
    assert (! p.needsRestart() && p.getLatencySamples() == 240);
    p.setCeilingDb (-2.0f);
    assert (p.needsRestart() && p.getActiveCeilingDb() == -1);
    // Quiet signal passes unchanged except for constant 5ms delay.
    std::fill (a.begin(), a.end(), 0.0f); std::fill (b.begin(), b.end(), 0.0f);
    a[0] = 0.1f; b[0] = -0.05f;
    p.protect (a.data(), b.data(), (int) a.size(), 2, 3);
    assert (a[239] == 0.0f && a[240] == 0.1f && b[240] == -0.05f);
    // A changed hardware route cannot receive the old delayed signal.
    std::fill (a.begin(), a.end(), 0.1f);
    p.protect (a.data(), nullptr, (int) a.size(), 2, -1);
    std::fill (a.begin(), a.end(), 0.0f);
    p.protect (a.data(), nullptr, (int) a.size(), 4, -1);
    assert (std::all_of (a.begin(), a.end(), [] (float v) { return v == 0; }));
    // A non-finite graph/physical sample is silenced and latches a warning.
    a[0] = std::numeric_limits<float>::quiet_NaN();
    p.protect (a.data(), nullptr, (int) a.size(), 4, -1);
    assert (p.hasClipped() && std::all_of (a.begin(), a.end(), [] (float v) { return std::isfinite (v); }));
}

void intersampleLimiter (int sampleRate)
{
    using lynx::performanceoutput::Peak4x;
    const float ceiling = (float) std::pow (10.0, -1.0 / 20.0);
    // Fs/4 at a 45-degree phase has sample peaks ~0.85 but >1.0 inter-sample.
    const auto n = sampleRate / 5;
    std::vector<float> l ((std::size_t) n), r ((std::size_t) n);
    for (int i = 0; i < n; ++i)
    {
        l[(std::size_t) i] = 1.18f * (float) std::sin (tau * 0.25 * i + tau / 8);
        r[(std::size_t) i] = 0.25f * l[(std::size_t) i];
    }
    assert (referencePeak (l) > 1.1);
    assert (*std::max_element (l.begin(), l.end()) < 0.9f);
    Processor p;
    p.setLimiterRequested (true);
    p.prepare (sampleRate);
    for (int pos = 0; pos < n; pos += 113)
    {
        const auto count = std::min (113, n - pos);
        p.protect (l.data() + pos, r.data() + pos, count, 0, 1);
        p.observe (l.data() + pos, r.data() + pos, count);
    }
    assert (p.takeTruePeakA() <= ceiling && ! p.hasClipped());
    for (int i = p.getLatencySamples(); i < n; ++i)
        assert (near (r[(std::size_t) i], 0.25f * l[(std::size_t) i], 0.000002f));
    const auto ref = referencePeak (l);
    // This non-certified estimator has guard margin, not a standards claim.
    assert (ref < ceiling);
    std::cout << sampleRate << " Hz: protected Fs/4 reference peak "
              << 20.0 * std::log10 (ref) << " dBTP\n";

    // Adversarial mixed bursts, variable block lengths, left-only spikes,
    // stereo linked GR, and a live mute change. The 4x estimator must remain
    // below ceiling even during attack, release and mute transitions.
    std::mt19937 gen (12345);
    std::uniform_real_distribution<float> noise (-3.0f, 3.0f);
    p.prepare (sampleRate);
    for (int i = 0; i < n; ++i)
    {
        const auto burst = (i / 317) % 3 == 0;
        l[(std::size_t) i] = burst ? noise (gen) : 0.07f * noise (gen);
        r[(std::size_t) i] = burst ? noise (gen) : 0.07f * noise (gen);
    }
    Peak4x independent;
    float worst = 0.0f;
    for (int pos = 0; pos < n;)
    {
        const auto count = std::min (1 + (int) (gen() % 231), n - pos);
        if (pos > n / 3 && pos < n / 2) p.setMuted (true);
        else p.setMuted (false);
        p.protect (l.data() + pos, r.data() + pos, count, 0, 1);
        for (int i = pos; i < pos + count; ++i)
        {
            const auto v = independent.push (l[(std::size_t) i], r[(std::size_t) i]);
            worst = std::max ({ worst, v.a, v.b });
        }
        pos += count;
    }
    assert (worst <= ceiling);
    std::cout << "Adversarial reference peaks: " << referencePeak (l) << " / " << referencePeak (r) << ", 4x: " << worst << std::endl;
    assert (referencePeak (l) <= ceiling && referencePeak (r) <= ceiling);
}
}

int main()
{
    neutralAndFold();
    rampAndTrim();
    for (int sr : { 44100, 48000, 96000 })
    {
        const auto low = sideRatio (40, sr), high = sideRatio (2000, sr);
        assert (low < 0.34 && high > 0.97);
        std::cout << sr << " Hz: Side gain at 40 Hz = " << low << ", at 2 kHz = " << high << '\n';
    }
    meterAndSingleChannel();
    profiles();
    safetyMuteAndDelay();
    for (int sr : { 44100, 48000, 96000 }) intersampleLimiter (sr);
    std::cout << "Performance output DSP tests passed.\n";
}
