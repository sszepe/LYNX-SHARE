// Standalone DSP regression tests, no JUCE/device needed.
// c++ -std=c++20 -O2 -Wall -Wextra -pedantic -Isrc tests/PerformanceOutputModeTests.cpp -o /tmp/lynx-performance-output-tests
#include "core/PerformanceOutput.h"
#include <cassert>
#include <array>
#include <iostream>
#include <vector>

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
    std::cout << "Performance output DSP tests passed.\n";
}
