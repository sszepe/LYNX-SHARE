# Note FX V3 — timing and articulation

V3 adds five independent native note effects to the V1/V2 collection.
They are available in the existing built-in Note effect picker, instrument
or MIDI rack's MIDI-effects menu, and Patcher note graph. The original
channel arpeggiator and existing native/FL-compatible device state IDs
are unchanged. Each V3 device has a direct Enabled/Bypassed control,
native presets, and versioned project state.

## Note Length

Select one of three modes:

- **Fixed length:** every accepted note ends after the chosen duration,
  even if the input key is released early.
- **Maximum length:** ends on input note-off or at the selected duration,
  whichever is earlier. Useful for staccato playing.
- **Minimum length:** keeps a short attack sounding for at least the
  selected duration, but lets longer held notes continue until release.

Duration is 0–4000 ms (minimum actual gate: one sample) or a tempo-synced
note division, including triplets and dotted divisions. Maximum/minimum
are deliberately defined in terms of limits instead of claiming real-time
percentage scaling of an unknown future input note length.

## Note Repeat

- Thirteen tempo-synchronized rate buttons, from whole notes to 1/32
  with triplets and dotted divisions.
- Gate length 1–100% of the repeat interval.
- Repeat count 0 (while held), or 1–32 total attacks including the first.
- Input release cancels remaining repeats and ends the current gate.

The first attack is immediate; subsequent pulses advance by musical
division from the first attack. The rate follows tempo changes even
mid-interval. This V3 does not quantize the first attack to the global
song grid or continue a finite burst after release.

## Note Delay

- 0–4000 ms delay or one of the tempo-synced divisions.
- Delays the note-on and its matching note-off by the same clock interval.
  Voice-property events are delayed too when the host supplies them.
- Free-time delay preserves real duration; synced delay preserves the
  musical beat distance when tempo changes. Same-key sequential gestures
  remain individually tracked even if an earlier note is still queued.

This is a wet note delay, not audio delay, negative track delay, or a
feedback/echo generator. Program changes pass through at their input time.

## Humanize

- Positive timing variation from 0 to 100 ms.
- Relative velocity variation of +/-0–100%, safely limited to the velocity
  range; note durations are preserved by applying the same random time
  shift to the matching release and supported voice properties.
- Saved random seed (1–65535). Identical input sequence, settings and
  transport resets yield repeatable results independent of audio block size.

There is intentionally no negative timing displacement: moving a live
note into the past would require look-ahead.

## Note Chance

- Per-input-note probability of 0–100%, with direct 0/25/50/75/100 buttons.
- 0% blocks all attacks; 100% passes all attacks.
- Saved random seed; a note-off and voice properties follow the attack
  decision rather than being randomized separately.
- Random sequences reset on a transport discontinuity, panic, or a
  settings change. Chance is independent per individual input voice,
  not one probability decision shared by an entire chord.

## Live-use and note safety

The five devices use one event-driven scheduler with fixed-capacity
storage (256 tracked input voices and 1024 pending property events).
It advances second and beat clocks across blocks and scans scheduled
deadlines instead of polling every sample. When the host supplies an empty
1024-event output buffer, the scheduler reserves room for sounding
note releases. With overloaded input, new attacks or expression events
can be suppressed rather than leaving unmatched output notes.

Overlapping output notes with the same MIDI key and colour/channel share
a sounding group, releasing only when its final member ends. This means
that coincident same-key attacks merge rather than always retriggering
independent voices. Supported VFX properties follow the group's owner.
Distinct colours remain separate; this is not a guarantee of native
CLAP note-ID or MPE preservation through every instrument endpoint.

Starting/stopping playback or seeking/looping while playing releases
active notes and cancels pending events, then resets the random sequence.
A stopped transport free-runs for live controllers. Changing enabled
device settings or bypass releases the old mapping/schedule; held inputs
are retired until release, not automatically retriggered. Editing inactive
controls while bypassed does not interrupt dry notes.

Patcher's existing releaseAll path clears the scheduler. VFX instruments
also request a routed flush when allNotesOff/panic is invoked: the new
timing devices cancel pending attacks and emit releases at the next
processing block even if transport continues. Older VFX use their
pre-existing lifecycle behavior.

## Suggested signal chains

1. Bass stabs / club set:
   Controller -> Arpeggiator -> Note Chance -> Note Length -> Scale Quantizer
   -> Note Range -> Instrument. Choose an appropriate key and octave range.
2. Live rhythmic hardware: Controller -> Note Repeat (1/16, gate 40%)
   -> Note Delay (1/16T) -> Pitch Map -> Instrument.
3. Humanized accompaniment: Controller -> Scale Quantizer -> Humanize
   -> Note Range -> Instrument.

Use the limiter last when the final MIDI note numbers must stay within
a range. Choose effect order deliberately: repeat before chance makes an
independent chance decision per generated attack; chance before repeat
filters the input gesture instead. Length after repeat can independently
reshape the generated attacks and may merge overlapping unisons.

## Apply and verify

- Incremental patch: apply to the Note FX V2 feature branch.
- Cumulative patch: apply to the original supplied develop snapshot
  e101812a23fdb5287dc17a889688f157f78f7a4e, before V1/V2.
- These alternatives are mutually exclusive. If earlier patches have
  been partially applied or changed, inspect patch conflicts first.
- The CMake source list now includes VfxTiming.cpp. With tests enabled:

      cmake --build <build-dir> --target lynx_tests
      ctest --test-dir <build-dir> -R '^lynx_tests$' --output-on-failure

V3 regression tests exercise state/presets, fixed/min/max note lengths,
tempo changes, repeat gates and counts, delayed expression and reused
input IDs, merged notes/channel separation, deterministic humanize and
chance, transport seek/stop, loop reset, bypass/configuration changes,
panic, buffer pressure, and a multi-device timing/pitch chain.

The provided source archive is incomplete (no JUCE, FL parser or all
vendor sources); focused native processor testing does not replace a
Windows application build or actual hardware/controller rehearsal.
Full Performance Dashboard integration and live post-attack MPE
processing in the Arpeggiator remain future work.

No remote operations are needed.
