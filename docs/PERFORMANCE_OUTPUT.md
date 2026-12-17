# Performance output (PA)

Open the clip grid's **Mixer > Performance output...** menu, or the Session
Mixer **Main Out > Performance output...** chooser. The panel controls the
live device master, not the contents of the song.

- **Stereo**: unchanged stereo at 0 dB trim (the initial setting).
- **Dual mono**: both sides carry 0.5 × (left + right). Identical centred
  signals retain their sample amplitude; panned signals are attenuated
  and opposite-polarity signals cancel.
- **Mono bass**: a complementary one-pole high-pass filter on the Side
  signal narrows bass while preserving Mid and most treble width. Adjust
  the frequency between 40 and 250 Hz (default 120 Hz). This is a gradual
  stereo-width transition, not a brickwall crossover.
- **Output trim**: -24 to 0 dB. All live DSP changes ramp over about 20 ms.
- **PA peak**: sample peaks of the selected physical Main Out channel(s)
  after the output gains and routing, before the existing clipping stage.
  Overload latches when a sample reaches 0 dBFS. This is not a true-peak
  meter or a limiter.
- **Source correlation**: short-term correlation BEFORE any fold-down.
  Negative readings indicate mono compatibility risks; silence or one
  silent channel can make correlation undefined.
- **Reset to stereo**: stereo, 0 dB trim, 120 Hz bass setting. **Clear
  overload** clears the overload latch (a new overload can set it again).

## Before a live show

1. Set the interface to have at least its first stereo pair active, and
   select the actual Main Out hardware target in advance. If the PA
   needs one physical cable, use its existing single-channel Main Out
   routing and choose Dual mono. Do not change hardware routes mid-set.
2. Start with headroom, check the PA peak and listen in dual mono. Fix
   cancellation in the mix; this feature cannot recover cancelled audio.
3. For separate headphones, route Cue Out to its own physical pair.
   Cue and direct hardware insert routes are deliberately not processed.
   If a cue/direct route shares the PA channels, that contribution is
   still heard and counted in the PA peak. Check all routes with the
   actual interface and venue before relying on them.
4. Keep in mind that with fewer than two graph output channels the
   processor cannot reconstruct stereo. The panel displays a warning.

Settings are runtime-only (not saved to the project, no venue profiles
yet). They survive a device restart within the same engine, but a new
application/engine instance starts in neutral stereo. Offline audio
exports and DAWproject exports do not use this device-only processor.
The panel can be opened from the clip grid; its meters update while
open. The runtime setting remains active after closing the panel.

## Standalone DSP tests

From the repository root:

```bash
c++ -std=c++20 -O2 -Wall -Wextra -pedantic -Isrc tests/PerformanceOutputModeTests.cpp -o /tmp/lynx-performance-output-tests
/tmp/lynx-performance-output-tests
```

These tests do not require JUCE. They exercise neutral bypass, mono
fold-down, smoothing, trim, mono bass at multiple sample rates,
correlation, peak/overload and one-channel behavior. They do not replace
a full application build or real multi-channel interface tests.
