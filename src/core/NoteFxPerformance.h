#pragma once
#include <tuple>

// Message-thread adapter for native Note FX settings. Stable parameter IDs,
// not FL/VST automation indices. Only uses existing parsers/writers.
#include "core/Vfx.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace lynx::vfx::performance
{
enum Id : int
{
    enabled = 0, rate, latch, direction, octaves, swing, arpMode, standardGate,
    lowNote, highNote, fold, transpose, root, block, preferHigher,
    unit, timeMs, division, lengthMode, repeatGate, repeats, probability,
    jitterMs, velocityJitter,
    chordType, inversion, chordSpread, scaleChoice, degrees, echoDry, echoTaps, echoDecay,
    echoGate, echoPitchStep, velocityGain, velocityOffset, velocityMin, velocityMax, compression,
    accentEvery, accentAmount, voiceCount, voicePriority, alternateMode, cycleLength, pitchStep, channelStep, followProjectKey, diatonicChord, chordVoices,
    modCc, modChannel, modSourceCc, modPassSource, modRate, modWave, modMin, modMax, modSeed, modStepCount,
    modAttack, modDecay, modSustain, modRelease,
    modStep1, modStep2, modStep3, modStep4, modStep5, modStep6, modStep7, modStep8,
    modStep9, modStep10, modStep11, modStep12, modStep13, modStep14, modStep15, modStep16,
    matrixPassSource,
    matrixEnable1, matrixEnable2, matrixEnable3, matrixEnable4, matrixEnable5, matrixEnable6, matrixEnable7, matrixEnable8,
    matrixBase1, matrixBase2, matrixBase3, matrixBase4, matrixBase5, matrixBase6, matrixBase7, matrixBase8,
    matrixDepth1, matrixDepth2, matrixDepth3, matrixDepth4, matrixDepth5, matrixDepth6, matrixDepth7, matrixDepth8,
    matrixSlew1, matrixSlew2, matrixSlew3, matrixSlew4, matrixSlew5, matrixSlew6, matrixSlew7, matrixSlew8,
    matrixSecondDepth1, matrixSecondDepth2, matrixSecondDepth3, matrixSecondDepth4, matrixSecondDepth5, matrixSecondDepth6, matrixSecondDepth7, matrixSecondDepth8, matrixMorph,
    matrixThirdDepth1, matrixThirdDepth2, matrixThirdDepth3, matrixThirdDepth4, matrixThirdDepth5, matrixThirdDepth6, matrixThirdDepth7, matrixThirdDepth8,
    matrixFourthDepth1, matrixFourthDepth2, matrixFourthDepth3, matrixFourthDepth4, matrixFourthDepth5, matrixFourthDepth6, matrixFourthDepth7, matrixFourthDepth8
};

struct Parameter
{
    Id id;
    const char* name;
    int lo, hi;
    bool toggle = false;
};

inline std::vector<Parameter> parameters (Kind kind)
{
    using K = Kind;
    std::vector<Parameter> p;
    if (kind == K::stepArp || kind == K::euclidArp) return p; // legacy standalone arps are not changed
    if (! isNativeNoteEffect (kind)) return p;
    p.push_back ({ enabled, "Enabled", 0, 1, true });
    auto add = [&] (Id id, const char* name, int lo, int hi, bool toggle = false) { p.push_back ({ id, name, lo, hi, toggle }); };
    if (kind == K::modulationMatrix)
    {
        add (matrixPassSource, "Pass matched CC", 0, 1, true);
        constexpr const char* rowOn[] = { "Mod 1 enabled", "Mod 2 enabled", "Mod 3 enabled", "Mod 4 enabled",
                                         "Mod 5 enabled", "Mod 6 enabled", "Mod 7 enabled", "Mod 8 enabled" };
        constexpr const char* base[] = { "Mod 1 base", "Mod 2 base", "Mod 3 base", "Mod 4 base",
                                         "Mod 5 base", "Mod 6 base", "Mod 7 base", "Mod 8 base" };
        constexpr const char* depth[] = { "Mod 1 depth", "Mod 2 depth", "Mod 3 depth", "Mod 4 depth",
                                          "Mod 5 depth", "Mod 6 depth", "Mod 7 depth", "Mod 8 depth" };
        constexpr const char* slew[] = { "Mod 1 slew", "Mod 2 slew", "Mod 3 slew", "Mod 4 slew",
                                         "Mod 5 slew", "Mod 6 slew", "Mod 7 slew", "Mod 8 slew" };
        constexpr const char* second[] = { "Mod 1 second depth", "Mod 2 second depth", "Mod 3 second depth", "Mod 4 second depth",
                                          "Mod 5 second depth", "Mod 6 second depth", "Mod 7 second depth", "Mod 8 second depth" };
        constexpr const char* third[] = { "Mod 1 third depth", "Mod 2 third depth", "Mod 3 third depth", "Mod 4 third depth",
                                          "Mod 5 third depth", "Mod 6 third depth", "Mod 7 third depth", "Mod 8 third depth" };
        constexpr const char* fourth[] = { "Mod 1 fourth depth", "Mod 2 fourth depth", "Mod 3 fourth depth", "Mod 4 fourth depth",
                                           "Mod 5 fourth depth", "Mod 6 fourth depth", "Mod 7 fourth depth", "Mod 8 fourth depth" };
        add (matrixMorph, "Matrix morph", 0, 1000);
        for (int i = 0; i < matrixRouteCount; ++i)
        {
            add ((Id) (matrixEnable1 + i), rowOn[i], 0, 1, true);
            add ((Id) (matrixBase1 + i), base[i], 0, 100);
            add ((Id) (matrixDepth1 + i), depth[i], -100, 100);
            add ((Id) (matrixSlew1 + i), slew[i], 0, 2000);
            add ((Id) (matrixSecondDepth1 + i), second[i], -100, 100);
            add ((Id) (matrixThirdDepth1 + i), third[i], -100, 100);
            add ((Id) (matrixFourthDepth1 + i), fourth[i], -100, 100);
        }
        return p;
    }
    if (isNativeModulationEffect (kind))
    {
        add (modCc, "Output CC", 0, 119); add (modChannel, "MIDI channel", 0, 15);
        add (modMin, "Minimum CC", 0, 127); add (modMax, "Maximum CC", 0, 127);
        if (kind == K::midiCcMap)
        {
            add (modSourceCc, "Source CC", 0, 119); add (modPassSource, "Pass source CC", 0, 1, true);
        }
        else if (kind == K::midiEnvelope)
        {
            add (modAttack, "Attack (ms)", 0, 10000); add (modDecay, "Decay (ms)", 0, 10000);
            add (modSustain, "Sustain", 0, 127); add (modRelease, "Release (ms)", 0, 10000);
        }
        else
        {
            add (unit, "Tempo sync", 0, 1, true); add (division, "Sync division", 0, arpRateCount - 1);
            add (modRate, "Free rate (mHz)", 20, 20000);
            if (kind == K::midiLfo) add (modWave, "Waveform", 0, 3);
            if (kind == K::midiRandom) add (modSeed, "Random seed", 1, 65535);
            if (kind == K::midiSteps)
            {
                add (modStepCount, "Modulation steps", 1, 16);
                constexpr const char* names[] = { "Step 1", "Step 2", "Step 3", "Step 4", "Step 5", "Step 6", "Step 7", "Step 8",
                                                  "Step 9", "Step 10", "Step 11", "Step 12", "Step 13", "Step 14", "Step 15", "Step 16" };
                for (int i = 0; i < 16; ++i) add ((Id) (modStep1 + i), names[i], 0, 127);
            }
        }
        return p;
    }
    switch (kind)
    {
        case K::arpeggiator:
            add (arpMode, "Arp mode", 0, ArpeggiatorSettings::modeCount - 1);
            add (rate, "Rate", 0, arpRateCount - 1);
            add (direction, "Direction", 0, ArpCommon::directionCount - 1);
            add (octaves, "Octaves", 1, 4);
            add (swing, "Swing", 0, 100);
            add (latch, "Latch", 0, 1, true);
            // Stable in all modes; only affects the Standard bank.
            add (standardGate, "Standard gate", 5, 200);
            break;
        case K::noteRange:
            add (lowNote, "Lowest note", 0, 127);
            add (highNote, "Highest note", 0, 127);
            add (fold, "Fold notes", 0, 1, true);
            break;
        case K::noteTranspose: add (transpose, "Transpose", -127, 127); break;
        case K::scaleQuantizer:
            add (root, "Root", 0, 11); add (block, "Block notes", 0, 1, true);
            add (preferHigher, "Prefer higher", 0, 1, true);
            add (followProjectKey, "Follow project key", 0, 1, true);
            break;
        case K::pitchMap: add (root, "Root", 0, 11); break;
        case K::noteLength: case K::noteDelay:
            add (unit, "Tempo sync", 0, 1, true); add (timeMs, "Time (ms)", 0, 4000);
            add (division, "Sync division", 0, arpRateCount - 1);
            if (kind == K::noteLength) add (lengthMode, "Length mode", 0, 2);
            break;
        case K::noteRepeat:
            add (division, "Rate", 0, arpRateCount - 1); add (repeatGate, "Gate", 1, 100);
            add (repeats, "Attacks", 0, 32); break;
        case K::noteChance: add (probability, "Probability", 0, 100); break;
        case K::humanize:
            add (jitterMs, "Timing jitter", 0, 100);
            add (velocityJitter, "Velocity jitter", 0, 100); break;
        case K::chordGenerator:
            add (chordType, "Chord type", 0, NoteGenerativeSettings::chordCount - 1);
            add (inversion, "Inversion", 0, 3); add (chordSpread, "Chord spread", 0, 2);
            add (diatonicChord, "Diatonic chord", 0, 1, true); add (chordVoices, "Chord voices", 2, 4);
            add (followProjectKey, "Follow project key", 0, 1, true);
            add (root, "Root", 0, 11); add (scaleChoice, "Scale", 0, (int) scaleChoices().size() - 1);
            add (block, "Block notes", 0, 1, true); break;
        case K::diatonicTranspose:
            add (root, "Root", 0, 11); add (scaleChoice, "Scale", 0, (int) scaleChoices().size() - 1);
            add (degrees, "Scale degrees", -14, 14); add (block, "Block notes", 0, 1, true);
            add (followProjectKey, "Follow project key", 0, 1, true); break;
        case K::noteEcho:
            add (echoDry, "Dry note", 0, 1, true); add (unit, "Tempo sync", 0, 1, true);
            add (timeMs, "Time (ms)", 1, 2000); add (division, "Sync division", 0, arpRateCount - 1);
            add (echoTaps, "Echo taps", 1, 8); add (echoDecay, "Echo decay", 0, 100);
            add (echoGate, "Echo gate", 1, 100); add (echoPitchStep, "Echo pitch step", -12, 12); break;
        case K::velocityProcessor:
            add (velocityGain, "Velocity gain", 0, 200); add (velocityOffset, "Velocity offset", -127, 127);
            add (velocityMin, "Minimum velocity", 1, 127); add (velocityMax, "Maximum velocity", 1, 127);
            add (compression, "Compression", 0, 100); add (accentEvery, "Accent interval", 0, 16);
            add (accentAmount, "Accent amount", 0, 63); break;
        case K::voiceLimiter:
            add (voiceCount, "Voice limit", 1, 16); add (voicePriority, "Priority", 0, NoteGenerativeSettings::priorityCount - 1); break;
        case K::noteAlternator:
            add (alternateMode, "Alternator mode", 0, NoteGenerativeSettings::alternateModeCount - 1);
            add (cycleLength, "Cycle length", 2, 8); add (pitchStep, "Pitch step", -24, 24);
            add (channelStep, "MIDI channel step", 1, 15); break;
        default: break;
    }
    return p;
}

inline std::optional<Parameter> parameter (Kind k, int id)
{
    for (auto p : parameters (k)) if (p.id == id) return p;
    return {};
}
inline bool toggleParameter (int id) noexcept
{
    return id == enabled || id == latch || id == fold || id == block || id == preferHigher || id == unit || id == echoDry || id == followProjectKey || id == diatonicChord || id == modPassSource || id == matrixPassSource || (id >= matrixEnable1 && id <= matrixEnable8);
}
inline bool matrixContinuous (int id) noexcept
{
    return id >= matrixBase1 && id <= matrixFourthDepth8;
}
inline bool macroAllowed (int id) noexcept
{
    return id == swing || id == standardGate || id == repeatGate || id == probability
        || id == jitterMs || id == velocityJitter || id == timeMs
        || id == echoDecay || id == echoGate || id == velocityGain || id == velocityOffset
        || id == compression || id == accentAmount || id == modMin || id == modMax || id == modRate
        || id == modAttack || id == modDecay || id == modSustain || id == modRelease || matrixContinuous (id);
}
inline float normalized (Parameter p, int value) noexcept
{
    return (float) (std::clamp (value, p.lo, p.hi) - p.lo) / (float) (p.hi - p.lo);
}
inline int actual (Parameter p, float value) noexcept
{
    return p.lo + (int) std::lround (std::clamp (std::isfinite (value) ? value : 0.0f, 0.0f, 1.0f) * (float) (p.hi - p.lo));
}
inline std::string format (Parameter p, float value)
{
    const int v = actual (p, value);
    if (p.id == matrixMorph) return std::to_string (v / 10) + "." + std::to_string (v % 10) + "%";
    if ((p.id >= matrixBase1 && p.id <= matrixDepth8) || (p.id >= matrixSecondDepth1 && p.id <= matrixSecondDepth8) || (p.id >= matrixThirdDepth1 && p.id <= matrixFourthDepth8))
        return std::to_string (v) + "%";
    if (p.id >= matrixSlew1 && p.id <= matrixSlew8) return std::to_string (v) + " ms";
    switch (p.id)
    {
        case enabled: return v ? "On" : "Off";
        case rate: case division: return arpRateName (v);
        case direction: return arpDirectionName (v);
        case arpMode: return std::array { "Standard", "Step", "Euclidean" }[(std::size_t) v];
        case lengthMode: return std::array { "Fixed", "Maximum", "Minimum" }[(std::size_t) v];
        case root: return std::array { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }[(std::size_t) v];
        case timeMs: case jitterMs: return std::to_string (v) + " ms";
        case standardGate: case repeatGate: case probability: case swing: case velocityJitter: return std::to_string (v) + "%";
        case repeats: return v == 0 ? "Held" : std::to_string (v);
        case transpose: case echoPitchStep: case pitchStep: return (v > 0 ? "+" : "") + std::to_string (v) + " st";
        case chordType: return generativeChordName (v);
        case inversion: return v == 0 ? "Root position" : std::to_string (v);
        case chordSpread: return v == 0 ? "Close voicing" : std::to_string (v) + " oct";
        case scaleChoice: return scaleChoices()[(std::size_t) v].name;
        case degrees: return (v > 0 ? "+" : "") + std::to_string (v);
        case echoDecay: case echoGate: case velocityGain: case compression: return std::to_string (v) + "%";
        case accentEvery: return v == 0 ? "Off" : std::to_string (v);
        case voicePriority: return generativePriorityName (v);
        case alternateMode: return generativeAlternateModeName (v);
        case modChannel: return std::to_string (v + 1);
        case modWave: return std::array { "Sine", "Triangle", "Saw", "Square" }[(std::size_t) v];
        case modAttack: case modDecay: case modRelease: return std::to_string (v) + " ms";
        default: return p.toggle ? (v ? "On" : "Off") : std::to_string (v);
    }
}

// Read and edit exactly one field of a parsed state. Unrelated mode banks,
// pattern data, seeds, mappings and the LVFX wrapper are preserved.
template <class Settings, class Parse, class Write, class Access>
inline std::optional<int> field (State& state, std::optional<int> desired, Parse parse, Write write, Access access)
{
    auto s = parse (state.fl);
    if (! s) return {};
    std::optional<int> result = access (*s, desired);
    if (result && desired) state.fl = write (*s);
    return result;
}
template <class T>
inline int member (T& target, std::optional<int> desired)
{
    if (desired) target = (T) *desired;
    return (int) target;
}
inline std::optional<int> access (State& state, Id id, std::optional<int> v)
{
    using K = Kind;
    const auto kind = state.kind;
    if (! parameter (kind, id)) return {};
    if (kind == K::modulationMatrix)
        return field<MatrixSettings> (state, v, parseMatrix, writeMatrix,
            [id] (auto& s, auto value) -> std::optional<int> {
                if (id == enabled) return member (s.enabled, value);
                if (id == matrixPassSource) return member (s.passSource, value);
                if (id >= matrixEnable1 && id <= matrixEnable8)
                    return member (s.routes[(std::size_t) (id - matrixEnable1)].enabled, value);
                if (id == matrixMorph) return member (s.morphPosition, value);
                for (const auto& [first, last, field] : std::array {
                    std::tuple { matrixBase1, matrixBase8, &MatrixRoute::base },
                    std::tuple { matrixDepth1, matrixDepth8, &MatrixRoute::depth },
                    std::tuple { matrixSecondDepth1, matrixSecondDepth8, &MatrixRoute::secondDepth } })
                    if (id >= first && id <= last)
                    {
                        const int i = id - first;
                        if (s.morphEnabled)
                        {
                            if (value) return {};
                            const auto l = matrixLevels (s, i);
                            return first == matrixBase1 ? l.base : first == matrixDepth1 ? l.depth : l.secondDepth;
                        }
                        return member (s.routes[(std::size_t) i].*field, value);
                    }
                if (id >= matrixThirdDepth1 && id <= matrixFourthDepth8)
                {
                    const int slot = id >= matrixFourthDepth1 ? 1 : 0;
                    const int row = id - (slot == 1 ? matrixFourthDepth1 : matrixThirdDepth1);
                    if (s.morphEnabled)
                    {
                        if (value) return {};
                        return matrixLevels (s, row).extraDepth[(std::size_t) slot];
                    }
                    return member (s.routes[(std::size_t) row].extra[(std::size_t) slot].depth, value);
                }
                if (id >= matrixSlew1 && id <= matrixSlew8)
                    return member (s.routes[(std::size_t) (id - matrixSlew1)].slewMs, value);
                return {};
            });
    if (isNativeModulationEffect (kind))
        return field<ModulationSettings> (state, v,
            [kind] (const auto& bytes) { return parseModulation (kind, bytes); },
            [kind] (const auto& s) { return writeModulation (kind, s); },
            [id] (auto& s, auto value) -> std::optional<int> {
                switch (id)
                {
                    case enabled: return member (s.enabled, value);
                    case unit: return member (s.sync, value);
                    case division: return member (s.division, value);
                    case modCc: return member (s.cc, value);
                    case modChannel: return member (s.channel, value);
                    case modSourceCc: return member (s.sourceCc, value);
                    case modPassSource: return member (s.passSource, value);
                    case modRate: return member (s.rateMilliHz, value);
                    case modWave: return member (s.wave, value);
                    case modMin: return member (s.minimum, value);
                    case modMax: return member (s.maximum, value);
                    case modSeed: return member (s.seed, value);
                    case modStepCount: return member (s.stepCount, value);
                    case modAttack: return member (s.attackMs, value);
                    case modDecay: return member (s.decayMs, value);
                    case modSustain: return member (s.sustain, value);
                    case modRelease: return member (s.releaseMs, value);
                    default:
                        if (id >= modStep1 && id <= modStep16) return member (s.steps[(std::size_t) (id - modStep1)], value);
                        return {};
                }
            });
    if (isNativeGenerativeEffect (kind))
        return field<NoteGenerativeSettings> (state, v,
            [kind] (const auto& bytes) { return parseNoteGenerative (kind, bytes); },
            [kind] (const auto& s) { return writeNoteGenerative (kind, s); },
            [id] (auto& s, auto value) -> std::optional<int> {
                switch (id)
                {
                    case enabled: return member (s.enabled, value);
                    case chordType: return member (s.chord, value);
                    case inversion: return member (s.inversion, value);
                    case chordSpread: return member (s.spread, value);
                    case root: return member (s.root, value);
                    case scaleChoice: return member (s.scale, value);
                    case degrees: return member (s.degrees, value);
                    case block: return member (s.blockOutside, value);
                    case unit: return member (s.echoSync, value);
                    case echoDry: return member (s.echoDry, value);
                    case timeMs: return member (s.echoTimeMs, value);
                    case division: return member (s.echoDivision, value);
                    case echoTaps: return member (s.echoTaps, value);
                    case echoDecay: return member (s.echoDecay, value);
                    case echoGate: return member (s.echoGate, value);
                    case echoPitchStep: return member (s.echoPitchStep, value);
                    case velocityGain: return member (s.velocityGain, value);
                    case velocityOffset: return member (s.velocityOffset, value);
                    case velocityMin:
                        if (value) { s.velocityMin = *value; s.velocityMax = std::max (s.velocityMax, s.velocityMin); }
                        return s.velocityMin;
                    case velocityMax:
                        if (value) { s.velocityMax = *value; s.velocityMin = std::min (s.velocityMin, s.velocityMax); }
                        return s.velocityMax;
                    case compression: return member (s.compression, value);
                    case accentEvery: return member (s.accentEvery, value);
                    case accentAmount: return member (s.accentAmount, value);
                    case voiceCount: return member (s.voiceCount, value);
                    case voicePriority: return member (s.priority, value);
                    case alternateMode: return member (s.alternateMode, value);
                    case cycleLength: return member (s.cycleLength, value);
                    case pitchStep: return member (s.pitchStep, value);
                    case channelStep: return member (s.channelStep, value);
                    case followProjectKey: return member (s.followProjectKey, value);
                    case diatonicChord: return member (s.diatonicChord, value);
                    case chordVoices: return member (s.chordVoices, value);
                    default: return {};
                }
            });
    switch (kind)
    {
        case K::arpeggiator:
            return field<ArpeggiatorSettings> (state, v, parseArpeggiator, writeArpeggiator,
                [id] (auto& s, auto value) -> std::optional<int> {
                    auto& c = s.mode == ArpeggiatorSettings::standard ? s.basic.common
                            : s.mode == ArpeggiatorSettings::step ? s.pattern.common : s.rhythm.common;
                    switch (id)
                    {
                        case enabled: return member (s.enabled, value);
                        case arpMode:
                            if (value) switchArpeggiatorMode (s, (ArpeggiatorSettings::Mode) *value);
                            return (int) s.mode;
                        case rate: return member (c.rate, value);
                        case direction: return member (c.direction, value);
                        case octaves: return member (c.octaves, value);
                        case swing: return member (c.swing, value);
                        case latch: return member (c.latch, value);
                        case standardGate: return member (s.basic.step[0].gate, value);
                        default: return {};
                    }
                });
        case K::noteRange:
            return field<NoteRangeSettings> (state, v, parseNoteRange, writeNoteRange,
                [id] (auto& s, auto value) -> std::optional<int> {
                    switch (id)
                    {
                        case enabled: return member (s.enabled, value);
                        case lowNote:
                            if (value) { s.low = std::min (*value, s.fold ? 116 : 127); s.high = std::max (s.high, s.low + (s.fold ? 11 : 0)); }
                            return s.low;
                        case highNote:
                            if (value) { s.high = std::max (*value, s.fold ? 11 : 0); s.low = std::min (s.low, s.high - (s.fold ? 11 : 0)); }
                            return s.high;
                        case fold:
                            if (value) { s.fold = *value != 0; if (s.fold) { s.low = std::min (s.low, 116); s.high = std::max (s.high, s.low + 11); } }
                            return s.fold ? 1 : 0;
                        default: return {};
                    }
                });
        case K::noteTranspose:
            return field<NoteTransposeSettings> (state, v, parseNoteTranspose, writeNoteTranspose,
                [id] (auto& s, auto value) { return id == enabled ? member (s.enabled, value) : member (s.semitones, value); });
        case K::scaleQuantizer:
            return field<ScaleQuantizerSettings> (state, v, parseScaleQuantizer, writeScaleQuantizer,
                [id] (auto& s, auto value) -> std::optional<int> {
                    switch (id) { case enabled: return member (s.enabled, value); case root: return member (s.root, value);
                                  case block: return member (s.block, value); case preferHigher: return member (s.preferHigher, value);
                                  case followProjectKey: return member (s.followProjectKey, value); default: return std::optional<int> {}; }
                });
        case K::pitchMap:
            return field<PitchMapSettings> (state, v, parsePitchMap, writePitchMap,
                [id] (auto& s, auto value) { return id == enabled ? member (s.enabled, value) : member (s.root, value); });
        default:
            if (! isNativeTimingEffect (kind)) return {};
            return field<NoteTimingSettings> (state, v,
                [kind] (const auto& bytes) { return parseNoteTiming (kind, bytes); },
                [kind] (const auto& s) { return writeNoteTiming (kind, s); },
                [id] (auto& s, auto value) -> std::optional<int> {
                    switch (id)
                    {
                        case enabled: return member (s.enabled, value);
                        case unit: return member (s.unit, value);
                        case timeMs: return member (s.timeMs, value);
                        case division: return member (s.division, value);
                        case lengthMode: return member (s.lengthMode, value);
                        case repeatGate: return member (s.gate, value);
                        case repeats: return member (s.repeats, value);
                        case probability: return member (s.probability, value);
                        case jitterMs: return member (s.jitterMs, value);
                        case velocityJitter: return member (s.velocityJitter, value);
                        default: return {};
                    }
                });
    }
}
inline std::optional<float> value (State state, int id)
{
    const auto p = parameter (state.kind, id);
    if (! p) return {};
    const auto v = access (state, p->id, {});
    return v ? std::optional<float> (normalized (*p, *v)) : std::nullopt;
}
inline bool set (State& state, int id, float value)
{
    const auto p = parameter (state.kind, id);
    return p && std::isfinite (value) && access (state, p->id, actual (*p, value)).has_value();
}
} // namespace lynx::vfx::performance
