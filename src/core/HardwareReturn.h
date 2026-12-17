#pragma once

// Hardware instrument (a LYNX extra; the role of Bitwig Studio's "HW Instrument" and Ableton Live's "External
// Instrument"): a MIDI Out channel whose notes play a hardware synth on a MIDI output device and whose audio comes back
// from the synth through device inputs, so the synth plays, mixes, records and is compensated like any instrument.
//
// The MIDI Out channel keeps FL's own settings (its 0xD5 blob: port, MIDI channel, patch, knobs); this is the channel's
// "Audio return" on top (ChannelDef::hwReturn, saved in .lynx as "hwReturn"; an .flp keeps the plain MIDI Out):
//
//   input / stereo   the device input channel(s) the synth comes back on (−1 = none)
//   latencyMs        from a note leaving on the MIDI output to its sound reaching LYNX through the input: MIDI
//                    transmission, the synth's own response, the converter and the input buffer. The channel reports it
//                    to the delay compensation (every other part of the mix waits as long), and with the return on the
//                    channel's notes leave as soon as they are rendered instead of when the audio is heard, so the synth
//                    lands in time with the rest of the song. "Measure" finds it: a test note goes out and the first
//                    sound on the input is timed (onsetSample below).
//   gainDb           the return's level, ±24 dB, before the channel's own volume and pan
//
// Offline (an export, no device playing): the synth can't play faster than real time, so the return is silent; the
// Export dialog offers the real-time export, as for the hardware insert. No JUCE here.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace lynx
{
struct HardwareReturn
{
    bool on = false;
    int input = -1;        // first device input channel (0-based), −1 = none
    bool stereo = true;    // a pair (input, input + 1), else one channel on both sides
    float latencyMs = 0.0f;
    float gainDb = 0.0f;
    bool operator== (const HardwareReturn&) const = default;

    bool returns() const noexcept { return on && input >= 0; }
};

namespace hwreturn
{
constexpr float maxLatencyMs = 1000.0f;
constexpr float minGainDb = -24.0f, maxGainDb = 24.0f;

inline float clampLatency (float ms) noexcept { return std::isfinite (ms) ? std::clamp (ms, 0.0f, maxLatencyMs) : 0.0f; }
inline float clampGain (float db) noexcept { return std::isfinite (db) ? std::clamp (db, minGainDb, maxGainDb) : 0.0f; }
inline int latencySamples (const HardwareReturn& r, double sampleRate) noexcept
{
    if (! r.returns() || ! (sampleRate > 0.0))
        return 0;
    return (int) std::lround ((double) clampLatency (r.latencyMs) * 0.001 * sampleRate);
}
inline float gainOf (const HardwareReturn& r) noexcept { return std::pow (10.0f, clampGain (r.gainDb) / 20.0f); }
inline float msOfSamples (int samples, double sampleRate) noexcept
{
    return sampleRate > 0.0 ? (float) (1000.0 * (double) samples / sampleRate) : 0.0f;
}

// --- measuring the latency -----------------------------------------------------------------------------------------
// The test note: middle C at velocity 100, held for `noteSeconds` (long enough for a slow attack to pass the threshold),
// listened for up to `timeoutSeconds`. The onset is the first sample whose level passes `threshold` (−40 dBFS) after
// the input was quiet; a return that is already loud when the note leaves fails (the synth or something else plays).
constexpr int testKey = 60, testVelocity = 100;
constexpr double noteSeconds = 0.3, timeoutSeconds = 2.0;
constexpr float threshold = 0.01f;     // −40 dBFS
constexpr float quietThreshold = 0.005f; // −46 dBFS: the input before the note

enum class Measure : std::uint8_t
{
    idle,
    running,
    done,
    noSignal,   // nothing came back within the timeout
    noisy,      // the input was not quiet before the note
    noOutput,   // no MIDI output device on the channel's port, or no audio input open
};

// The first sample of `in` (n samples) at or above the threshold; −1 when none
inline int onsetSample (const float* in, int n, float level = threshold) noexcept
{
    if (in == nullptr)
        return -1;
    for (int i = 0; i < n; ++i)
        if (std::abs (in[i]) >= level)
            return i;
    return -1;
}

inline const char* measureText (Measure m) noexcept
{
    switch (m)
    {
        case Measure::idle: return "";
        case Measure::running: return "Measuring...";
        case Measure::done: return "Measured";
        case Measure::noSignal: return "No sound came back on the input";
        case Measure::noisy: return "The input is not quiet: stop the synth and try again";
        case Measure::noOutput: return "No MIDI output device on this port, or no audio input open";
    }
    return "";
}
} // namespace hwreturn

// What the UI asks of a running MIDI Out channel with a return (the instrument implements it; dynamic_cast from
// Instrument). Thread-safe: the UI thread calls it, the audio thread runs the measurement.
class HardwareReturnMeasure
{
public:
    virtual ~HardwareReturnMeasure() = default;
    virtual void startMeasure() noexcept = 0;
    // the state of the last measurement and its result in samples (from the note leaving to the onset on the input)
    virtual hwreturn::Measure measureState() const noexcept = 0;
    virtual int measuredSamples() const noexcept = 0;
    virtual int measureSerial() const noexcept = 0; // +1 when a measurement ends
    virtual double measureRate() const noexcept = 0;
};
} // namespace lynx
