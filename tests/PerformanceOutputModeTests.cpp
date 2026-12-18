// Standalone DSP regression tests, no JUCE/device needed.
// c++ -std=c++20 -O2 -Wall -Wextra -pedantic -Isrc tests/PerformanceOutputModeTests.cpp -o /tmp/lynx-performance-output-tests
#include "core/PerformanceOutput.h"
#include "core/PerformanceOutputProfiles.h"
#include "core/PerformanceOutputMidi.h"
#include "core/PerformanceOutputMidiPresets.h"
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

void midiAssignments()
{
    using namespace lynx::performanceoutput;
    const MidiAddress knob { "BCF 2000", false, 0, 7 };
    const MidiAddress pad { "Launchpad X", true, 0, 81 };
    MidiBindingStore store;
    assert (! store.enabled);
    assert (store.add ({ knob, MidiAction::trim, true, 127 }));
    assert (store.add ({ pad, MidiAction::mute, true, 5 }));
    assert (! store.add ({ knob, MidiAction::bassHz, true, 127 }));
    assert (! store.add ({ { "Bad", true, 0, 30 }, MidiAction::bassHz, false, 127 }));
    assert (! store.add ({ { "Bad", false, 0, 30 }, MidiAction::unmute, true, 127 }));
    assert (! store.add ({ { "Bad", false, 0, 30 }, MidiAction::overloadLight, false, 127 }));
    assert (! store.add ({ { "Bad", false, 16, 30 }, MidiAction::mute, true, 127 }));
    assert (! store.add ({ { "Bad", false, 0, 128 }, MidiAction::mute, true, 127 }));
    assert (! store.add ({ { "Bad", false, 0, 30 }, MidiAction::mute, true, 0 }));
    assert (store.add ({ { "BCR \"2000\" \\ venue", false, 1, 21 }, MidiAction::bassHz, false, 127 }));
    store.enabled = true;
    MidiBindingStore restored;
    const auto text = store.toText();
    assert (restored.fromText (text) && restored.toText() == text);
    assert (restored.bindings == store.bindings);
    assert (! restored.fromText ("LYNX-PA-MIDI 1\n1\n\"Bad\" 0 0 5 99 0 127\n"));
    assert (! restored.fromText (text + "\"BCF 2000\" 0 0 7 3 1 127\n"));
    assert (! restored.fromText ("LYNX-PA-MIDI 2\n0\n"));
    assert (restored.toText() == text);
    assert (restored.erase (0) && ! restored.erase (99));
    assert (knob.matches ("BCF 2000", false, 0, 7));
    assert (! knob.matches ("Another BCF 2000", false, 0, 7));
    assert (! knob.matches ("BCF 2000", false, 1, 7));
    assert (! knob.matches ("BCF 2000", true, 0, 7));

    Processor p;
    p.prepare (rate);
    p.setTrimDb (-12.0f);
    MidiRuntime fader ({ knob, MidiAction::trim, true, 127 });
    fader.input (p, 0, 1000);
    fader.input (p, 40, 1001);
    assert (p.getTrimDb() == -12.0f);
    fader.input (p, 65, 1002);
    assert (near (p.getTrimDb(), -24.0f + 24.0f * 65 / 127));
    fader.input (p, 100, 1003);
    assert (midiPosition (p, MidiAction::trim) == 100);
    p.setTrimDb (-18.0f); // a profile or mouse edit invalidates pickup
    fader.input (p, 95, 1004);
    assert (p.getTrimDb() == -18.0f);
    fader.input (p, 30, 1005);
    assert (midiPosition (p, MidiAction::trim) == 30);
    assert (feedbackValue (fader.binding, p) == 30);
    fader.markFeedback (100, 2000);
    fader.input (p, 100, 2050); // don't treat an echoed motor message as an edit
    assert (midiPosition (p, MidiAction::trim) == 30);

    MidiRuntime mode ({ pad, MidiAction::dualMono, true, 21 });
    mode.input (p, 127, 3000);
    assert (p.getMode() == Mode::dualMono && feedbackValue (mode.binding, p) == 21);
    p.setMode (Mode::stereo);
    mode.input (p, 127, 3001); // repeat is not a new press
    assert (p.getMode() == Mode::stereo && feedbackValue (mode.binding, p) == 0);
    mode.input (p, 0, 3002);
    mode.input (p, 127, 3003);
    assert (p.getMode() == Mode::dualMono);

    MidiRuntime mute ({ pad, MidiAction::mute, true, 5 });
    MidiRuntime unmute ({ { "Launchpad X", false, 0, 97 }, MidiAction::unmute, false, 127 });
    assert (! feedbackValue (unmute.binding, p));
    mute.input (p, 127, 4000);
    assert (p.isMuted() && feedbackValue (mute.binding, p) == 5);
    // Initial press, short click, and a hold without a release cannot unmute.
    float l = 0.1f, r = 0.1f;
    p.observe (&l, &r, 1);
    unmute.input (p, 127, 4000);
    unmute.input (p, 0, 4600);
    assert (p.isMuted());
    unmute.input (p, 127, 4700);
    unmute.input (p, 0, 4800);
    assert (p.isMuted());
    unmute.input (p, 127, 4900);
    assert (p.isMuted());
    mute.input (p, 127, 5000); // intervening mute cancels a stale held release
    unmute.input (p, 0, 5600);
    assert (p.isMuted());
    unmute.input (p, 127, 5700);
    unmute.input (p, 0, 6300);
    assert (! p.isMuted());

    p.setMuted (true);
    p.setLimiterRequested (true);
    unmute.input (p, 127, 6400);
    unmute.input (p, 0, 7000);
    assert (p.isMuted() && p.needsRestart());
    p.prepare (rate);
    p.observe (&l, &r, 1);
    unmute.input (p, 127, 7100);
    p.stopped();
    p.prepare (rate);
    p.observe (&l, &r, 1);
    unmute.input (p, 0, 7700); // device restart invalidates held unmute
    assert (p.isMuted());
    unmute.input (p, 127, 7800);
    unmute.input (p, 0, 14000); // stuck button
    assert (p.isMuted());
    unmute.input (p, 127, 14100);
    unmute.input (p, 0, 14700);
    assert (! p.isMuted());

    MidiRuntime status ({ pad, MidiAction::limiterLight, true, 21 });
    status.input (p, 127, 15000);
    assert (! p.isMuted() && p.getMode() == Mode::dualMono && feedbackValue (status.binding, p) == 21);
    p.setMuted (true);
    const auto stale = p.getMuteEpoch();
    p.setMuted (true);
    assert (! p.tryUnmute (stale) && p.isMuted());
}

void midiControllerPresets()
{
    using namespace lynx::performanceoutput;
    const auto& factory = builtInMidiControllerPresets();
    assert (factory.size() == 7);
    for (const auto& p : factory) assert (validControllerPreset (p));
    assert (factory[5].bindings.empty()); // don't consume K-Board expressive data
    assert (factory[6].bindings.size() == 2);
    for (const auto& b : factory[6].bindings)
        assert (! b.address.note && continuous (b.action) && ! b.feedback);

    MidiBindingStore rig;
    assert (rig.add ({ { "BCF", false, 0, 7 }, MidiAction::trim, true, 127 }));
    assert (rig.add ({ { "Launchpad", false, 0, 96 }, MidiAction::mute, true, 5 }));
    assert (rig.add ({ { "K-Board-C", true, 1, 60 }, MidiAction::mute, false, 127 }));
    const auto original = rig.toText();
    auto next = replaceControllerPreset (rig, "BCF", factory[0]);
    assert (next && ! next->enabled && next->bindings.size() == 10);
    assert (next->bindings[0] == rig.bindings[1] && next->bindings[1] == rig.bindings[2]);
    for (std::size_t i = 0; i < factory[0].bindings.size(); ++i)
    {
        auto expected = factory[0].bindings[i];
        expected.address.device = "BCF";
        assert (next->bindings[i + 2] == expected);
    }
    assert (rig.toText() == original);
    rig.enabled = true;
    assert (! replaceControllerPreset (rig, "BCF", factory[0])); // cannot arm/reconfigure a live mapping
    rig.enabled = false;
    assert (! replaceControllerPreset (rig, "", factory[0]));
    auto protectedKeyboard = replaceControllerPreset (rig, "K-Board-C", factory[5]);
    assert (protectedKeyboard && protectedKeyboard->bindings.size() == 2);
    assert (protectedKeyboard->bindings[0] == rig.bindings[0] && protectedKeyboard->bindings[1] == rig.bindings[1]);

    MidiControllerPresetStore presets;
    assert (presets.save ("My \"BCF\" / live", rig, "BCF"));
    assert (presets.save ("Keys only", *protectedKeyboard, "K-Board-C"));
    assert (! presets.save ("bad\nname", rig, "BCF"));
    assert (presets.find ("My \"BCF\" / live")->bindings.size() == 1);
    assert (presets.find ("My \"BCF\" / live")->bindings[0].address.device == presetInput);
    const auto saved = presets.toText();
    MidiControllerPresetStore roundTrip;
    assert (roundTrip.fromText (saved) && roundTrip.toText() == saved);
    assert (! roundTrip.fromText ("LYNX-PA-CONTROLLER-PRESETS 2\n"));
    assert (! roundTrip.fromText ("LYNX-PA-CONTROLLER-PRESETS 1\n\"truncated\" 1\n"));
    assert (! roundTrip.fromText (saved + "\"Keys only\" 0\n"));
    assert (! roundTrip.fromText ("LYNX-PA-CONTROLLER-PRESETS 1\n\"wrong input\" 1\n\"BCF\" 0 0 7 3 1 127\n"));
    assert (! roundTrip.fromText ("LYNX-PA-CONTROLLER-PRESETS 1\n\"bad count\" 33\n"));
    assert (roundTrip.toText() == saved); // malformed file is transactional
    auto restored = replaceControllerPreset (rig, "New BCF port", *roundTrip.find ("My \"BCF\" / live"));
    assert (restored && restored->bindings.size() == 4 && ! restored->enabled);
    assert (restored->bindings.back().address.device == "New BCF port");
    assert (restored->bindings.back().address.number == 7 && restored->bindings.back().feedback);
    assert (roundTrip.erase ("Keys only") && ! roundTrip.erase ("Keys only"));
    assert (roundTrip.save ("My \"BCF\" / live", *next, "BCF"));
    assert (roundTrip.find ("My \"BCF\" / live")->bindings.size() == 8);

    MidiBindingStore full;
    for (int i = 0; i < 32; ++i)
        assert (full.add ({ { "Other", false, 0, i }, MidiAction::mute, false, 127 }));
    assert (! replaceControllerPreset (full, "BCF", factory[0])); // no partial replacement
    assert (full.bindings.size() == 32);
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
    midiAssignments();
    midiControllerPresets();
    for (int sr : { 44100, 48000, 96000 }) intersampleLimiter (sr);
    std::cout << "Performance output DSP, profile, MIDI and controller-preset tests passed.\n";
}
