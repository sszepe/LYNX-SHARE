#pragma once

// FL Studio's VFX plugins (round 164b, docs/analise/REA_rodada164b.md): note-level processors that sit between the
// notes of a Patcher ("From LYNX" events) or of a channel and the instruments they play. Each one takes voices
// (note on / off with FL's voice properties: velocity, pan, fine pitch, Mod X / Y, release, note colour) and sends
// voices out on one or more outputs, possibly changing them over time (VFX Envelope) or making new ones on the
// beat (VFX Sequencer).
//
// LYNX keeps each plugin's settings in FL's own state format (the .fst / .flp 0xD5 record), so FL's presets and
// projects load as they are; ChannelDef::pluginState holds a small LYNX header (kind, channel output port) and then
// that state. Behaviour rebuilt from FL's plugins (REA, clean-room: our own code).

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lynx
{
struct ChannelDef;

namespace vfx
{
enum class Kind : std::uint8_t
{
    keyMapper,
    colorMapper,
    envelope,
    keyboardSplitter,
    levelScaler,
    sequencer,
    script,
    // LYNX's own note effects (not FL's; their state is LYNX's own format, core/VfxArp.cpp)
    stepArp,
    euclidArp,
    arpeggiator,
    noteRange,
    noteTranspose,
    scaleQuantizer,
    pitchMap,
    noteLength,
    noteRepeat,
    noteDelay,
    humanize,
    noteChance,
    chordGenerator,
    diatonicTranspose,
    noteEcho,
    velocityProcessor,
    voiceLimiter,
    noteAlternator,
    midiLfo, midiEnvelope, midiRandom, midiSteps, midiCcMap, modulationMatrix
};
constexpr int kindCount = 31;
constexpr std::array<Kind, kindCount> allKinds { Kind::colorMapper, Kind::envelope,    Kind::keyMapper, Kind::keyboardSplitter,
                                                 Kind::levelScaler, Kind::script, Kind::sequencer, Kind::stepArp, Kind::euclidArp, Kind::arpeggiator, Kind::noteRange,
                                                 Kind::noteTranspose, Kind::scaleQuantizer, Kind::pitchMap,
                                                 Kind::noteLength, Kind::noteRepeat, Kind::noteDelay, Kind::humanize, Kind::noteChance,
                                                 Kind::chordGenerator, Kind::diatonicTranspose, Kind::noteEcho,
                                                 Kind::velocityProcessor, Kind::voiceLimiter, Kind::noteAlternator,
                                                 Kind::midiLfo, Kind::midiEnvelope, Kind::midiRandom, Kind::midiSteps, Kind::midiCcMap, Kind::modulationMatrix };
// Legacy standalone devices remain loadable, but new inserts use the unified device.
constexpr std::array<Kind, 29> insertableKinds { Kind::colorMapper, Kind::envelope, Kind::keyMapper, Kind::keyboardSplitter,
                                                Kind::levelScaler, Kind::script, Kind::sequencer, Kind::arpeggiator, Kind::noteRange,
                                                Kind::noteTranspose, Kind::scaleQuantizer, Kind::pitchMap,
                                                Kind::noteLength, Kind::noteRepeat, Kind::noteDelay, Kind::humanize, Kind::noteChance,
                                                 Kind::chordGenerator, Kind::diatonicTranspose, Kind::noteEcho,
                                                 Kind::velocityProcessor, Kind::voiceLimiter, Kind::noteAlternator,
                                                 Kind::midiLfo, Kind::midiEnvelope, Kind::midiRandom, Kind::midiSteps, Kind::midiCcMap, Kind::modulationMatrix };

constexpr bool isNativePitchEffect (Kind k) noexcept
{
    return k == Kind::noteRange || k == Kind::noteTranspose || k == Kind::scaleQuantizer || k == Kind::pitchMap;
}
constexpr bool isNativeTimingEffect (Kind k) noexcept
{
    return k == Kind::noteLength || k == Kind::noteRepeat || k == Kind::noteDelay || k == Kind::humanize || k == Kind::noteChance;
}
constexpr bool isNativeGenerativeEffect (Kind k) noexcept
{
    return k == Kind::chordGenerator || k == Kind::diatonicTranspose || k == Kind::noteEcho
        || k == Kind::velocityProcessor || k == Kind::voiceLimiter || k == Kind::noteAlternator;
}
constexpr bool isNativeModulationEffect (Kind k) noexcept
{
    return k == Kind::midiLfo || k == Kind::midiEnvelope || k == Kind::midiRandom || k == Kind::midiSteps || k == Kind::midiCcMap;
}
constexpr bool isNativeNoteEffect (Kind k) noexcept
{
    return k == Kind::modulationMatrix || isNativeModulationEffect (k) || isNativeGenerativeEffect (k) || isNativeTimingEffect (k) || isNativePitchEffect (k) || k == Kind::arpeggiator || k == Kind::stepArp || k == Kind::euclidArp;
}

// FL's plugin name ("VFX Key Mapper"), which LYNX shows too
const char* flName (Kind kind) noexcept;
std::optional<Kind> kindOfFlName (std::string_view name) noexcept;

// ---------------------------------------------------------------------------------------------------------------
// Voices and events

// FL's voice properties (the note's own, as the Piano roll / the channel give them)
struct Voice
{
    int key = 60;            // 0…127 (MIDI; 60 = C4, FL's C5)
    float velocity = 100.0f / 128.0f; // 0..1
    float pan = 0.0f;        // −1..1
    float cents = 0.0f;      // fine pitch, cents
    float modX = 0.5f, modY = 0.5f; // 0..1, 0.5 = none
    float release = 0.5f;    // release velocity 0..1
    int colour = 0;          // note colour group 0…15 (= MIDI channel)
    bool porta = false;
    int sourceScaleRoot = -1; // -1: inherit transport; otherwise use this source's scale mask
    std::uint16_t sourceScaleMask = 0;
    std::uint64_t sourceClipUid = 0; // stable Playlist clip identity; 0 = live/pattern input
};

// A voice property a processor changes while the voice sounds (VFX Envelope)
enum class Prop : std::uint8_t
{
    velocity, // 0..1 (the voice's volume)
    pitch,    // cents from the voice's own key
    pan,      // −1..1
    modX,     // 0..1
    modY      // 0..1
};

struct Event
{
    // program (round 165c): an incoming MIDI program change, `value` = the program number 0…127 (FL's engines take
    // it as the plugin's preset / program selection)
    enum class Type : std::uint8_t { on, off, prop, program, control }; // control: voice.key = CC, voice.colour = MIDI channel, value = 0..1
    Type type = Type::on;
    int offset = 0; // sample within the block
    int output = 0; // output port 0… (inputs: 0)
    int id = 0;     // voice id: an off / prop names the on it belongs to (inputs: the host's key + colour)
    Voice voice;    // on: the whole voice; off / prop: key and colour
    Prop prop = Prop::velocity;
    float value = 0.0f;
};

// The id of a host voice (an input event's id): its key and colour
int inputId (int key, int colour) noexcept;
// A program change event (round 165c)
Event programEvent (int program, int offset = 0) noexcept;
inline Event controlEvent (int cc, int channel, float value, int offset = 0) noexcept
{
    Event e;
    e.type = Event::Type::control; e.voice.key = cc; e.voice.colour = channel;
    e.value = value; e.offset = offset;
    return e;
}

// Fixed-capacity event list (never allocates on the audio thread; extra events are dropped)
class EventList
{
public:
    static constexpr int capacity = 1024;
    void clear() noexcept { count = 0; }
    void add (const Event& e) noexcept
    {
        if (count < capacity)
            events[(std::size_t) count++] = e;
    }
    int size() const noexcept { return count; }
    Event& operator[] (int i) noexcept { return events[(std::size_t) i]; }
    const Event& operator[] (int i) const noexcept { return events[(std::size_t) i]; }
    void sortByOffset() noexcept; // stable
    void removeFirst (int n) noexcept;
    void truncate (int n) noexcept { if (n >= 0 && n < count) count = n; }

private:
    std::array<Event, capacity> events {};
    int count = 0;
};

// Absolute project key root and relative 12-bit scale mask; zero mask means no key.
struct ProjectScale
{
    int root = 0;
    std::uint16_t mask = 0;
    constexpr bool valid() const noexcept { return root >= 0 && root < 12 && mask != 0 && mask <= 0x0fff; }
    bool operator== (const ProjectScale&) const = default;
};

inline ProjectScale scaleForVoice (const Voice& voice, ProjectScale transport) noexcept
{
    return voice.sourceScaleRoot >= 0 ? ProjectScale { voice.sourceScaleRoot, voice.sourceScaleMask } : transport;
}

struct Transport
{
    double sampleRate = 44100.0;
    double bpm = 140.0;
    double ticks = 0.0; // song position (LYNX ticks, 960 per quarter) at the block's start
    bool playing = false;
    ProjectScale projectScale;
};

// ---------------------------------------------------------------------------------------------------------------
// Settings (FL's state, parsed)

struct KeyMapperSettings
{
    int version = 2;
    bool enabled = true;
    int baseKey = 0;     // labels only (0 = C)
    int offset = 0;      // transposition of the input, −12…12
    int multimode = 0;   // 0 all, 1 all (gain-compensated), 2 random, 3 cycle up, 4 cycle down
    int slide = 0;       // pitch slide steps (0 = none)
    // [input pitch class] output notes, relative to the input octave's C (row i → i = no change)
    std::array<std::vector<int>, 12> rows;
    std::vector<std::uint8_t> extra; // fields of newer versions LYNX keeps as they are
    bool operator== (const KeyMapperSettings&) const = default;
};
KeyMapperSettings defaultKeyMapper();
std::optional<KeyMapperSettings> parseKeyMapper (const std::vector<std::uint8_t>& fl);
std::vector<std::uint8_t> writeKeyMapper (const KeyMapperSettings& s);

struct ColorMapperSettings
{
    std::uint32_t header = 0;
    std::array<int, 16> port {};   // [note colour] the voice output 0…15 it goes to
    std::array<int, 16> colour {}; // [note colour] the colour it leaves with
    bool operator== (const ColorMapperSettings&) const = default;
};
ColorMapperSettings defaultColorMapper();
std::optional<ColorMapperSettings> parseColorMapper (const std::vector<std::uint8_t>& fl);
std::vector<std::uint8_t> writeColorMapper (const ColorMapperSettings& s);

// VFX Level Scaler: per voice property (tab) a transfer curve: Center, Multiply, Offset, Tension, Humanize (+ mode)
struct LevelScalerSettings
{
    enum Tab { velocity, release, finePitch, pan, modX, modY, tabCount };
    enum Field { center, multiply, offset, tension, humanize, humanizeMode, fieldCount };
    std::uint32_t version = 1;
    int selectedTab = 0;                 // (the editor's)
    std::array<std::int32_t, 36> p {};   // p[6 · tab + field], FL's units (Center 0…8192, Multiply ±16384 = ×±2, …)
    int& at (int tab, int field) noexcept { return p[(std::size_t) (tab * 6 + field)]; }
    int at (int tab, int field) const noexcept { return p[(std::size_t) (tab * 6 + field)]; }
    bool identity (int tab) const noexcept; // (passes the value untouched)
    bool operator== (const LevelScalerSettings&) const = default;
};
LevelScalerSettings defaultLevelScaler();
void resetLevelScalerTab (LevelScalerSettings& s, int tab);
std::optional<LevelScalerSettings> parseLevelScaler (const std::vector<std::uint8_t>& fl);
std::vector<std::uint8_t> writeLevelScaler (const LevelScalerSettings& s);
// The curve: x in lo…hi → out in lo…hi; `random` 0…1 places it in the humanize range (FL's T(tab, x, lo, hi, rnd))
double levelScale (const LevelScalerSettings& s, int tab, double x, double lo, double hi, double random) noexcept;

// FL's mapping curve (TMMap): points at x 0…1 with a level 0…1; a point's tension bends the segment that ends at it,
// curve type 2 holds the previous level up to it (a step). Kept as FL stores them, so the file writes back as read.
struct MapCurve
{
    struct Point
    {
        double x = 0.0, y = 0.0; // x absolute (FL stores the distance from the previous point)
        float tension = 0.0f;
        std::uint8_t curve = 0, b13 = 0, b14 = 0, b15 = 2;
        bool operator== (const Point&) const = default;
    };
    std::vector<Point> points;
    std::array<std::int32_t, 5> footer { 0, -1, -1, -1, -1 };
    bool operator== (const MapCurve&) const = default;
    static MapCurve flat (double level);
    double at (double x) const noexcept;       // the level at x (the ends hold outside)
    bool isFlat (double level) const noexcept; // every point at that level
};

// VFX Keyboard Splitter: 16 zones, each a keyboard map (x = key / 132) and a velocity map; a note plays on every
// zone whose level is above zero, on that zone's output
struct KeyboardSplitterSettings
{
    struct Zone
    {
        MapCurve keyboard = MapCurve::flat (0.0), velocity = MapCurve::flat (1.0);
        int transpose = 0; // semitones −48…48
        bool absolute = false, random = false;
        std::string name;  // empty: "Zone N"
        bool operator== (const Zone&) const = default;
        bool active() const noexcept { return ! (keyboard.isFlat (0.0) && velocity.isFlat (1.0)); }
    };
    std::uint32_t header = 0x100003;
    int page = 0; // (the editor's: 0 keyboard, 1 velocity)
    std::array<Zone, 16> zones;
    bool operator== (const KeyboardSplitterSettings&) const = default;
};
KeyboardSplitterSettings defaultKeyboardSplitter();
std::optional<KeyboardSplitterSettings> parseKeyboardSplitter (const std::vector<std::uint8_t>& fl);
std::vector<std::uint8_t> writeKeyboardSplitter (const KeyboardSplitterSettings& s);
// FL's map level → volume gain: (11^m − 1) / 10; volume ↔ velocity: vol = (11^(1.28 v) − 1) / 10
double splitterGain (double mapLevel) noexcept;
// FL's "Manual mapping" (round 165c): while the button is down the played notes are taken (not played) and each one
// ends the current zone and starts the next: zone 1 = keys 0 … first − 1, zone 2 = first … second − 1, … The last
// zone mapped runs to the top of the keyboard when the mapping ends. Keys must rise (a lower or equal one is ignored).
struct SplitterMapping
{
    int zone = 0;       // the zone the next key ends
    double last = -1.0; // where the current zone starts (x = key / 132; < 0: the bottom)
    bool on = false;
};
void beginManualMapping (SplitterMapping& m) noexcept;
// a key played while mapping; false if ignored. `m.on` turns off when the 16th zone starts (it then runs to the top)
bool manualMapKey (KeyboardSplitterSettings& s, SplitterMapping& m, int key);
void endManualMapping (KeyboardSplitterSettings& s, SplitterMapping& m);

// VFX Envelope: 16 articulators, each for one note colour and key range, with five targets (velocity, pitch, pan,
// Mod X, Mod Y), each an envelope and an LFO as in FL's Envelope Controller
struct EnvelopeSettings
{
    enum Target { velocity, pitch, pan, modX, modY, targetCount };
    struct Part
    {
        int version = 3;
        float base = 0.5f, env = 1.0f, lfo = 1.0f;   // base 0…1, amounts −1…1
        MapCurve envelope;                          // footer: flags (bit 0 tempo), enabled, decay, loop, sustain
        std::array<std::int32_t, 4> adsr { 128, 128, 0, 128 };
        MapCurve lfoAmp;                            // the LFO's amplitude over time (footer as above)
        std::int32_t speed = 40898, tension = 0, skew = 0, pulseWidth = 0, phase = 0;
        bool envOn() const noexcept { return envelope.footer[1] != 0; }
        bool lfoOn() const noexcept { return lfoAmp.footer[1] != 0; }
        bool operator== (const Part&) const = default;
    };
    struct Articulator
    {
        int colour = 0, low = 0, high = 132; // key range: note + 1 (FL)
        std::array<Part, targetCount> parts;
        bool operator== (const Articulator&) const = default;
    };
    std::uint32_t header = 0x10003;
    bool enabled = true;
    int shownArticulator = 0, shownTarget = 0, shownPart = 0; // (the editor's)
    std::array<std::int32_t, 4> toggles {};
    std::array<Articulator, 16> articulators;
    bool operator== (const EnvelopeSettings&) const = default;
};
EnvelopeSettings defaultEnvelope();
std::optional<EnvelopeSettings> parseEnvelope (const std::vector<std::uint8_t>& fl);
std::vector<std::uint8_t> writeEnvelope (const EnvelopeSettings& s);

// VFX Sequencer (FL's port of BlueARP): a bank of 128 step programs (six lanes of 64 steps each) and the
// parameters that turn held notes into arpeggios / sequences. Kept as FL stores it, so a bank writes back as read.
struct SequencerSettings
{
    enum Lane { scaleStep, octave, stepType, keySelect, velocity, gateStep, laneCount };
    enum StepType { off, normal, rest, tie, chord, random };
    struct Program
    {
        std::vector<std::int8_t> params;                         // FL param 39 + i (prgp), 42 or 43 bytes
        std::array<std::uint8_t, 48> name {};                    // NUL-padded Latin-1
        std::array<std::array<std::int8_t, 64>, laneCount> lanes {};
        std::vector<std::vector<std::uint8_t>> extra;            // unknown chunks (tag, size, data) kept as they are
        std::string nameText() const;
        void setName (const std::string& n);
        bool operator== (const Program&) const = default;
    };
    struct Chain
    {
        std::vector<std::uint8_t> head { 0, 0xff, 0xff, 0xff, 0xff }; // chnp (meaning unknown)
        std::array<std::int8_t, 8> slots { -1, -1, -1, -1, -1, -1, -1, -1 };
        std::array<std::uint8_t, 48> name {};
        bool operator== (const Chain&) const = default;
    };
    std::uint32_t version = 2, engineVersion = 1;
    std::vector<std::int8_t> fixp;   // FL params 0…19
    std::vector<std::int8_t> fpgp;   // the program-level params that are global (FL param 39 + i)
    std::vector<Chain> chains;
    std::vector<Program> programs;
    std::vector<std::vector<std::uint8_t>> extra;                // unknown bank chunks
    std::vector<std::uint8_t> gui { 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0 }; // record 2 (the editor's combos)
    std::vector<std::uint8_t> options;                           // record 3 (absent in FL's default state)
    bool operator== (const SequencerSettings&) const = default;

    // FL's parameter numbers
    enum Param
    {
        midiIn = 1, arpMode = 5, numPrograms = 7, currentProgram = 8, chainCount = 10, currentChain = 11, chainQuantize = 12,
        programChange = 15, chainRestart = 19, steps = 40, gate = 41, sync = 42, latch = 43, missingKeys = 44,
        inputLow = 45, inputHigh = 46, outputLow = 47, outputHigh = 48, order = 49, fixedKey = 50, transposeOctaves = 51,
        inputQuantize = 52, transposeSemitones = 53, swing = 55, restartOn = 56, forceKey = 57, forceScale = 58,
        forceMode = 59, pageLock = 60, page = 61, patternShift = 62, inputWrapLow = 63, inputWrapHigh = 64, polyOctave = 65,
        polyKeys = 66, missingOctave = 67, gateLaneMode = 69, randomVelocity = 70, randomGate = 71, randomStart = 72,
        smartBend = 80, programMode = 81, inputRangeMode = 16, velocityMode = 17, selectedLayer = 68
    };
    // A parameter's value as the plugin uses it (FL's lookup: per program or global); 0 when it does not exist
    int get (int param) const noexcept;
    int getFor (int param, int program) const noexcept; // (as get, with `program` as the current one)
    void set (int param, int value);
    static bool perProgram (int param) noexcept;
    static int minimum (int param) noexcept;
    static int maximum (int param) noexcept;
    int program() const noexcept; // the current program 0…
    Program& current();
    const Program& current() const;
};
SequencerSettings defaultSequencer();
std::optional<SequencerSettings> parseSequencer (const std::vector<std::uint8_t>& fl);
std::vector<std::uint8_t> writeSequencer (const SequencerSettings& s);
// Rotates all six lanes of the current program by `delta` steps (FL's Pattern shift)
void shiftPattern (SequencerSettings& s, int delta);

// VFX Script: FL's Python note scripts. The state is an INI text (UTF-8 with a BOM, CRLF): [Script] Source= (the
// source on one line, line breaks as "<linebreak>"), [Parameters] (the script's controls by name), [Surface].
// LYNX keeps it as it is and runs the script with its built-in Python (core/VfxScript.h, round 165d).
struct ScriptSettings
{
    std::string text;
    std::string source() const;                 // line breaks restored ("\n")
    void setSource (const std::string& source); // (keeps every other line)
    std::vector<std::pair<std::string, std::string>> parameters() const;
    // Replaces the [Parameters] section (written after [Script], before [Surface], as FL orders them)
    void setParameters (const std::vector<std::pair<std::string, std::string>>& lines);
    bool hasSurface() const;
    bool operator== (const ScriptSettings&) const = default;
};
ScriptSettings defaultScript();
std::optional<ScriptSettings> parseScript (const std::vector<std::uint8_t>& fl);
std::vector<std::uint8_t> writeScript (const ScriptSettings& s);

// ---------------------------------------------------------------------------------------------------------------
// LYNX's arpeggiators (core/VfxArp.cpp): the held notes play one after the other on the song's grid (free-running
// from the first note while the song is stopped). The Step Arpeggiator shapes them with a step grid (each step on /
// off, transposed, its own velocity and gate); the Euclidean Arpeggiator with up to three Euclidean rhythms (steps,
// pulses, rotation), each walking the notes on its own, so their lengths make polyrhythms. Their state is LYNX's
// own (a version, then the fields), not FL's.

struct ArpCommon
{
    enum Direction { up, down, upDown, downUp, random, asPlayed, chord, directionCount };
    enum VelocityMode { fromSteps, fromPlayed, velocityModeCount };
    int rate = 7;          // arpRates index (7 = 1/16)
    int direction = up;
    int octaves = 1;       // 1…4
    int swing = 0;         // 0…100 %: the odd steps start up to half a step late
    bool latch = false;    // the notes keep playing after the keys are released, until a new chord
    int velocityMode = fromSteps;
    bool operator== (const ArpCommon&) const = default;
};
constexpr int arpRateCount = 13;
// A step's length in beats (quarter notes) and its name, for each rate index
double arpRateBeats (int rate) noexcept;
const char* arpRateName (int rate) noexcept;
const char* arpDirectionName (int direction) noexcept;

struct StepArpSettings
{
    static constexpr int maxSteps = 32;
    struct Step
    {
        bool on = true;
        int transpose = 0;  // semitones −24…24
        int velocity = 100; // MIDI 1…127
        int gate = 50;      // % of the step 5…200 (above 100 the note overlaps the next one: legato)
        bool operator== (const Step&) const = default;
    };
    ArpCommon common;
    int steps = 16; // 1…32
    std::array<Step, maxSteps> step {};
    bool operator== (const StepArpSettings&) const = default;
};
StepArpSettings defaultStepArp();
std::optional<StepArpSettings> parseStepArp (const std::vector<std::uint8_t>& state);
std::vector<std::uint8_t> writeStepArp (const StepArpSettings& s);

struct EuclidArpSettings
{
    static constexpr int layerCount = 3, maxSteps = 32;
    struct Layer
    {
        bool on = true;
        int steps = 8;      // 1…32
        int pulses = 3;     // 0…steps: the hits, spread as evenly as they can be
        int rotation = 0;   // 0…steps − 1: the pattern starts this many steps later
        int transpose = 0;  // semitones −24…24
        int velocity = 100; // MIDI 1…127
        int accent = 0;     // MIDI 0…127: the velocity of a hit on the cycle's first step (0 = no accent)
        int gate = 50;      // % of the step 5…200
        bool operator== (const Layer&) const = default;
    };
    ArpCommon common;
    std::array<Layer, layerCount> layer {};
    bool operator== (const EuclidArpSettings&) const = default;
};
EuclidArpSettings defaultEuclidArp();
std::optional<EuclidArpSettings> parseEuclidArp (const std::vector<std::uint8_t>& state);
std::vector<std::uint8_t> writeEuclidArp (const EuclidArpSettings& s);
// A single native arp, with three mode-specific settings banks. The standard bank is a one-step,
// always-on, untransposed pattern. The common performance controls carry over on mode switches.
struct ArpeggiatorSettings
{
    enum Mode { standard, step, euclidean, modeCount };
    Mode mode = standard;
    StepArpSettings basic;
    StepArpSettings pattern;
    EuclidArpSettings rhythm;
    bool enabled = true; // unified device bypass; legacy states default to enabled
    bool operator== (const ArpeggiatorSettings&) const = default;
};
ArpeggiatorSettings defaultArpeggiator();
std::optional<ArpeggiatorSettings> parseArpeggiator (const std::vector<std::uint8_t>& state);
std::vector<std::uint8_t> writeArpeggiator (const ArpeggiatorSettings& s);
void switchArpeggiatorMode (ArpeggiatorSettings& s, ArpeggiatorSettings::Mode mode) noexcept;

// A native pitch range limiter; fold preserves octave-equivalent pitches.
struct NoteRangeSettings
{
    int low = 48, high = 71; // inclusive, C3–B4
    bool fold = true;
    bool enabled = true;
    bool operator== (const NoteRangeSettings&) const = default;
};
std::optional<NoteRangeSettings> parseNoteRange (const std::vector<std::uint8_t>& state);
std::vector<std::uint8_t> writeNoteRange (const NoteRangeSettings& s);

// V2 pitch effects: chromatic note transposition, scale filtering/quantization,
// and a 12-pitch-class mapping. Each device owns its independent native state.
struct NoteTransposeSettings
{
    int semitones = 0; // -127...127, out-of-MIDI-range notes are blocked
    bool enabled = true;
    bool operator== (const NoteTransposeSettings&) const = default;
};
struct ScaleQuantizerSettings
{
    int root = 0;
    std::uint16_t mask = 0x0fff; // bit 0 is the root; at least one enabled pitch
    bool block = false;
    bool preferHigher = false;
    bool enabled = true;
    bool followProjectKey = false; // V7: use the transport key; retain local fallback
    bool operator== (const ScaleQuantizerSettings&) const = default;
};
struct PitchMapSettings
{
    int root = 0;
    std::array<int, 12> offsets {}; // relative semitone change for each input pitch class
    std::uint16_t mask = 0x0fff; // disabled input pitch classes are blocked
    bool enabled = true;
    bool operator== (const PitchMapSettings&) const = default;
};

std::optional<NoteTransposeSettings> parseNoteTranspose (const std::vector<std::uint8_t>& state);
std::vector<std::uint8_t> writeNoteTranspose (const NoteTransposeSettings& s);
std::optional<ScaleQuantizerSettings> parseScaleQuantizer (const std::vector<std::uint8_t>& state);
std::vector<std::uint8_t> writeScaleQuantizer (const ScaleQuantizerSettings& s);
std::optional<PitchMapSettings> parsePitchMap (const std::vector<std::uint8_t>& state);
std::vector<std::uint8_t> writePitchMap (const PitchMapSettings& s);

// One shared set of scale masks for the preset menu and the direct editor buttons.
struct ScaleChoice
{
    const char* name;
    std::uint16_t mask;
};
const std::array<ScaleChoice, 16>& scaleChoices() noexcept;

// V3 timing and articulation devices. One versioned state format, with the
// device kind encoded, and a shared scheduler. Only relevant fields are used.
struct NoteTimingSettings
{
    enum Unit { milliseconds, tempoSync };
    enum LengthMode { fixed, maximum, minimum };
    bool enabled = true;
    int unit = milliseconds;
    int timeMs = 125; // duration or delay
    int division = 7; // same rate table as Arpeggiator (1/16)
    int lengthMode = maximum;
    int gate = 50; // repeat gate, percent
    int repeats = 0; // 0: while held; otherwise total number of attacks
    int probability = 50; // chance per input attack
    int jitterMs = 10; // humanize: positive time displacement
    int velocityJitter = 10; // +/- percent of played velocity
    int seed = 1;
    bool operator== (const NoteTimingSettings&) const = default;
};
NoteTimingSettings defaultNoteTiming (Kind kind) noexcept;
std::optional<NoteTimingSettings> parseNoteTiming (Kind kind, const std::vector<std::uint8_t>& state);
std::vector<std::uint8_t> writeNoteTiming (Kind kind, const NoteTimingSettings& s);

// V5 harmonization, dynamics and generative effects. Values are independently
// stored per device; note effect kind and exact state version are serialized.
struct NoteGenerativeSettings
{
    enum Chord { major, minor, sus2, sus4, diminished, augmented, major7, minor7,
                 dominant7, diminished7, power, octave, chordCount };
    enum Priority { newest, oldest, highest, lowest, priorityCount };
    enum AlternateMode { pitchCycle, channelCycle, alternateModeCount };
    bool enabled = true;
    int chord = major, inversion = 0, spread = 0;
    int root = 0, scale = 1, degrees = 2;
    bool blockOutside = false;
    // V6: manual root/scale are retained as fallback if the project has no key.
    bool followProjectKey = false, diatonicChord = false;
    int chordVoices = 3; // stack thirds: 2, 3 or 4 voices
    bool echoSync = true, echoDry = true;
    int echoTimeMs = 250, echoDivision = 7, echoTaps = 3, echoDecay = 60, echoGate = 50, echoPitchStep = 0;
    int velocityGain = 100, velocityOffset = 0, velocityMin = 1, velocityMax = 127, compression = 0;
    int accentEvery = 4, accentAmount = 0;
    int voiceCount = 1, priority = newest;
    int alternateMode = pitchCycle, cycleLength = 2, pitchStep = 12, channelStep = 1;
    bool operator== (const NoteGenerativeSettings&) const = default;
};
const char* generativeChordName (int chord) noexcept;
const char* generativePriorityName (int priority) noexcept;
const char* generativeAlternateModeName (int mode) noexcept;
NoteGenerativeSettings defaultNoteGenerative (Kind kind) noexcept;
std::optional<NoteGenerativeSettings> parseNoteGenerative (Kind kind, const std::vector<std::uint8_t>& state);
std::vector<std::uint8_t> writeNoteGenerative (Kind kind, const NoteGenerativeSettings& s);
// Clamp/map a note within an explicit scale and shift by degrees; -1 = blocked.
int diatonicKey (int key, const NoteGenerativeSettings& s, ProjectScale project = {}) noexcept;
ProjectScale effectiveScale (const NoteGenerativeSettings& s, ProjectScale project = {}) noexcept;

// V8: shared bounded settings for channel-wide MIDI modulation.
struct ModulationSettings
{
    enum Wave { sine, triangle, saw, square };
    bool enabled = true, sync = true, passSource = false;
    int cc = 74, channel = 0, sourceCc = 1;
    int division = 3, rateMilliHz = 1000, wave = sine;
    int minimum = 0, maximum = 127, seed = 1, stepCount = 8;
    int attackMs = 30, decayMs = 150, sustain = 80, releaseMs = 250;
    std::array<int, 16> steps { 0, 100, 25, 80, 10, 110, 40, 65, 0, 100, 25, 80, 10, 110, 40, 65 };
    bool operator== (const ModulationSettings&) const = default;
};
ModulationSettings defaultModulation (Kind kind) noexcept;
std::optional<ModulationSettings> parseModulation (Kind kind, const std::vector<std::uint8_t>& state);
std::vector<std::uint8_t> writeModulation (Kind kind, const ModulationSettings& s);

// V9: fixed matrix routes. Every enabled row has a normalized Patcher
// control output; optionally it also emits a MIDI CC on the note output.
inline constexpr int matrixRouteCount = 8, matrixSourceCount = 4, matrixSceneCount = 8;
enum class MatrixCombine : int { sum, average, strongest };
struct MatrixSource
{
    bool enabled = false, bipolar = false;
    int cc = 3, channel = 0, depth = 25;
    std::array<int, 5> curve { 0, 25, 50, 75, 100 };
    bool operator== (const MatrixSource&) const = default;
};
struct MatrixRoute
{
    bool enabled = false, bipolar = false, sendCc = false;
    int sourceCc = 1, sourceChannel = 0; // 0 = any, 1..16 = selected input channel
    int outputCc = 74, outputChannel = 1; // 1..16
    int base = 0, depth = 100, slewMs = 0; // %, signed %, one-pole time constant in ms
    bool secondEnabled = false, secondBipolar = false;
    int secondCc = 2, secondChannel = 0, secondDepth = 50;
    std::array<int, 5> curve { 0, 25, 50, 75, 100 }, secondCurve { 0, 25, 50, 75, 100 };
    std::array<MatrixSource, 2> extra { MatrixSource {}, MatrixSource { false, false, 4 } };
    MatrixCombine combine = MatrixCombine::sum;
    bool primaryEnabled = true; // v1/v2 implicitly enabled
    bool operator== (const MatrixRoute&) const = default;
};
struct MatrixLevels
{
    int base = 0, depth = 100, secondDepth = 50;
    std::array<int, 2> extraDepth { 25, 25 };
    bool operator== (const MatrixLevels&) const = default;
};
struct MatrixScene
{
    bool captured = false;
    std::array<MatrixLevels, matrixRouteCount> levels {};
    bool operator== (const MatrixScene&) const = default;
};
// V12: opt-in real-time scene recalls. MIDI CC values 0..7 select the eight
// scenes. Clip bindings use the project's stable 64-bit Playlist clip UID.
// Timeline cues are absolute song ticks, independent of the quantization grid.
inline constexpr int matrixCueCount = 8, matrixClipBindingCount = 8;
struct MatrixClipBinding
{
    std::uint64_t uid = 0;
    int scene = -1; // -1 = disabled
    bool operator== (const MatrixClipBinding&) const = default;
};
struct MatrixTimelineCue
{
    int tick = 0, scene = -1; // -1 = disabled
    bool operator== (const MatrixTimelineCue&) const = default;
};
struct MatrixPerformance
{
    bool enabled = false, passTrigger = false;
    int sceneCc = -1, channel = 0; // -1 = no MIDI scene CC, 0 channel = any
    int quantizeTicks = 0, fadeTicks = 960; // 960 ticks per quarter note
    std::array<MatrixClipBinding, matrixClipBindingCount> clips {};
    std::array<MatrixTimelineCue, matrixCueCount> cues {};
    bool operator== (const MatrixPerformance&) const = default;
};
struct MatrixSettings
{
    bool enabled = true, passSource = true;
    std::array<MatrixRoute, matrixRouteCount> routes {};
    std::array<MatrixScene, matrixSceneCount> scenes {};
    bool morphEnabled = false;
    int morphPosition = 0; // 0..1000
    int morphA = 0, morphB = 1;
    MatrixPerformance performance;
    bool operator== (const MatrixSettings&) const = default;
};
MatrixSettings defaultMatrix() noexcept;
std::optional<MatrixSettings> parseMatrix (const std::vector<std::uint8_t>& state);
std::vector<std::uint8_t> writeMatrix (const MatrixSettings& s);
// Returns a normalized, bounded destination; -1 is "no valid source".
float matrixValue (const MatrixRoute& route, float source) noexcept;
float matrixShape (const std::array<int, 5>& curve, float source) noexcept;
MatrixLevels matrixLevels (const MatrixSettings& s, int row) noexcept;
MatrixSource matrixSource (const MatrixRoute& route, int slot) noexcept;
bool setMatrixSource (MatrixRoute& route, int slot, const MatrixSource& source) noexcept;
int matrixDepth (const MatrixLevels& levels, int slot) noexcept;
float matrixCombinedValue (const MatrixSettings& s, int row, const std::array<float, matrixSourceCount>& inputs) noexcept;
float matrixCombinedValue (const MatrixSettings& s, int row, float primary, float secondary) noexcept;
bool recallMatrixScene (MatrixSettings& s, int scene) noexcept;
bool clearMatrixScene (MatrixSettings& s, int scene) noexcept;
bool setMatrixMorphPair (MatrixSettings& s, int a, int b) noexcept;
bool matrixMorphReady (const MatrixSettings& s) noexcept;
bool captureMatrixScene (MatrixSettings& s, int scene) noexcept;
bool setMatrixMorphEnabled (MatrixSettings& s, bool enable) noexcept;
inline bool matrixOutputValid (float v) noexcept { return v >= 0.0f && v <= 1.0f; }

// Whether step `index` of a Euclidean rhythm is a hit (Bjorklund's spreading; step 0 is a hit without rotation)
bool euclidHit (int steps, int pulses, int rotation, int index) noexcept;

// ---------------------------------------------------------------------------------------------------------------
// Presets

// LYNX's own presets of a kind (scales, chords… built from music theory, so they exist without FL Studio)
struct Preset
{
    std::string folder, name;
    std::vector<std::uint8_t> fl;
};
std::vector<Preset> builtInPresets (Kind kind);
// The state in an FL preset file (.fst: the plugin's name and its 0xD5 record) when it is one of `kind`
std::optional<std::vector<std::uint8_t>> stateFromFlPreset (const std::vector<std::uint8_t>& fileBytes, Kind kind);

// ---------------------------------------------------------------------------------------------------------------
// A VFX node / channel

// The default state of a new plugin of that kind (FL's "Default" preset)
std::vector<std::uint8_t> defaultState (Kind kind);
// How many voice outputs it has (FL's Patcher pins 1…N) and how many FL shows by default
int outputCount (Kind kind) noexcept;
int outputsShown (Kind kind) noexcept;
std::string outputName (Kind kind, int output);

// LYNX's channel / node state: "LVFX", the kind, the channel's output MIDI port (a VFX channel in the Channel Rack
// sends output k on MIDI port `port + k`), then FL's state.
struct State
{
    Kind kind = Kind::keyMapper;
    int port = 0;
    std::vector<std::uint8_t> fl;
    std::uint32_t tag = 0; // (round 165d) an id the editor gives a VFX Script, to find its running instance (0 = none)
};
std::optional<State> readState (const std::vector<std::uint8_t>& pluginState);
std::vector<std::uint8_t> writeState (const State& state);
// A channel / node of that kind with its default settings
void makeChannel (ChannelDef& channel, Kind kind);
std::optional<Kind> kindOf (const ChannelDef& channel);

// What a running processor shows its editor (round 165c), lock-free: the audio thread pushes, the editor's timer
// reads (one reader). Nothing is pushed until an editor watches.
class Monitor
{
public:
    struct Item
    {
        std::uint8_t kind = 0; // Level Scaler: the tab (0 velocity … 5 Mod Y); Keyboard Splitter mapping: 0
        float in = 0.0f, out = 0.0f;
    };
    static constexpr std::uint32_t size = 256;
    std::atomic<bool> watching { false }; // an editor shows the events (Level Scaler's "event persistence")
    std::atomic<bool> mapping { false };  // Keyboard Splitter's "Manual mapping": the notes are taken, not played
    void push (const Item& item) noexcept
    {
        const auto h = head.load (std::memory_order_relaxed);
        if (h - tail.load (std::memory_order_acquire) >= size)
            return; // (full: the editor has not read for a while)
        ring[h % size] = item;
        head.store (h + 1, std::memory_order_release);
    }
    // (editor) the items pushed since the last call, oldest first
    int pop (Item* into, int max) noexcept
    {
        auto t = tail.load (std::memory_order_relaxed);
        const auto h = head.load (std::memory_order_acquire);
        int n = 0;
        for (; t != h && n < max; ++t)
            into[n++] = ring[t % size];
        tail.store (t, std::memory_order_release);
        return n;
    }

private:
    std::array<Item, size> ring {};
    std::atomic<std::uint32_t> head { 0 }, tail { 0 };
};

// The processor. Audio thread: process() never allocates. UI thread: configure() hands new settings over.
class Processor
{
public:
    virtual ~Processor() = default;
    virtual Kind kind() const noexcept = 0;
    virtual void prepare (double sampleRate) noexcept { rate = sampleRate; }
    // the held voices end (each sent out as an "off")
    virtual void releaseAll (EventList& out) noexcept = 0;
    // Instrument panic/individual channel flush: let a scheduling processor
    // release its voices into the next routed block, even if the host remains
    // playing. Other VFX keep their existing lifecycle contract.
    virtual void requestReleaseAll() noexcept {}
    // One block of n samples: the input events (sorted by offset) in, the output events out (any order).
    virtual void process (const Event* in, int count, int n, const Transport& transport, EventList& out) noexcept = 0;
    // It holds voices or plays on its own (a sequencer): the host keeps running it while no note arrives
    virtual bool busy() const noexcept { return false; }
    // New FL state (UI thread); taken at the next block. False if it does not parse.
    virtual bool configure (const std::vector<std::uint8_t>& flState) = 0;
    // FL's automatable parameter `index` (an automation / a Patcher control cable, VFX Script's controls), value 0..1
    // (audio thread; the value holds until the next configure). Round 165c: the Level Scaler's 36 parameters; 165d: VFX Script.
    virtual void setParameter (int /*index*/, float /*value01*/) noexcept {}
    // An incoming MIDI program change (round 165c; audio thread, between blocks): the VFX Sequencer selects that
    // sequence when its "Program change" option says so. The others ignore it.
    virtual void programChange (int /*program*/) noexcept {}
    Monitor& monitor() noexcept { return live; }
    // Control outputs (VFX Script's output controllers, round 165d). Audio thread.
    virtual float controlOutput (int /*output*/) const noexcept { return 0.0f; }
    // A read-only live matrix source meter; -1 means no source received.
    virtual float matrixInput (int /*row*/) const noexcept { return -1.0f; }
    virtual float matrixSecondaryInput (int /*row*/) const noexcept { return -1.0f; }
    virtual float matrixSourceInput (int row, int slot) const noexcept
    { return slot == 0 ? matrixInput (row) : slot == 1 ? matrixSecondaryInput (row) : -1.0f; }
    // Monotonic event token: upper bits sequence, low 11 bits channel/CC.
    virtual std::uint64_t matrixLearnEvent() const noexcept { return 0; }
    // Read-only performance monitoring. Scene numbers are zero-based, -1 none.
    virtual std::uint64_t matrixClipUid() const noexcept { return 0; }
    virtual int matrixActiveScene() const noexcept { return -1; }
    virtual int matrixQueuedScene() const noexcept { return -1; }
    // Message thread -> audio thread: transient scene launch, no song edit or MIDI injection.
    // True means the request was posted, not that the scene has already started.
    virtual bool requestMatrixScene (int /*scene*/) noexcept { return false; }
    virtual float matrixSceneProgress() const noexcept { return -1.0f; }
    // The state's tag (State::tag; UI thread)
    virtual void setTag (std::uint32_t /*tag*/) {}

protected:
    double rate = 44100.0;
    Monitor live;
};
std::unique_ptr<Processor> makeProcessor (Kind kind, const std::vector<std::uint8_t>& flState);
std::unique_ptr<Processor> makeSequencer (const std::vector<std::uint8_t>& flState); // (VfxSequencer.cpp)
std::unique_ptr<Processor> makeArpeggiator (Kind kind, const std::vector<std::uint8_t>& state); // (VfxArp.cpp)
std::vector<Preset> arpPresets (Kind kind); // (VfxArp.cpp)
std::unique_ptr<Processor> makeNoteRange (const std::vector<std::uint8_t>& state); // (VfxNoteRange.cpp)
std::vector<Preset> noteRangePresets();
std::unique_ptr<Processor> makePitchProcessor (Kind kind, const std::vector<std::uint8_t>& state);
std::vector<Preset> nativePitchPresets (Kind kind);
std::unique_ptr<Processor> makeTimingProcessor (Kind kind, const std::vector<std::uint8_t>& state); // VfxTiming.cpp
std::vector<Preset> nativeTimingPresets (Kind kind);
std::unique_ptr<Processor> makeGenerativeProcessor (Kind kind, const std::vector<std::uint8_t>& state); // VfxGenerative.cpp
std::vector<Preset> nativeGenerativePresets (Kind kind);
std::unique_ptr<Processor> makeModulationProcessor (Kind kind, const std::vector<std::uint8_t>& state);
std::vector<Preset> nativeModulationPresets (Kind kind);
std::unique_ptr<Processor> makeMatrixProcessor (const std::vector<std::uint8_t>& state);
std::vector<Preset> nativeMatrixPresets();
} // namespace vfx
} // namespace lynx
