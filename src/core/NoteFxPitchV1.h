#pragma once

// Real-time pitch-only note effects. This is the independent processing core,
// not the LYNX VFX/Rack adapter. It does not own transport, scheduling, MIDI
// channels, note expression payloads, project storage or UI.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

namespace lynx::notefxv1
{
constexpr int keyCount = 128;
constexpr int midiChannels = 16;
constexpr int pitchClasses = 12;
constexpr int dropped = -1;
constexpr std::uint16_t chromatic = 0x0fff;
constexpr bool validKey (int k) noexcept { return k >= 0 && k < keyCount; }
constexpr int mod12 (int k) noexcept
{
    const int r = k % pitchClasses;
    return r < 0 ? r + pitchClasses : r;
}

enum class RangeMode : std::uint8_t { block, fold };
struct Range
{
    int low = 0, high = 127; // inclusive
    RangeMode mode = RangeMode::block;
    constexpr bool valid() const noexcept
    {
        return validKey (low) && validKey (high) && low <= high
            && (mode == RangeMode::block || (mode == RangeMode::fold && high - low + 1 >= pitchClasses));
    }
    static constexpr std::optional<Range> octaves (int lowest, int count, RangeMode mode) noexcept
    {
        if (! validKey (lowest) || count < 1 || count > 10 || lowest + count * pitchClasses - 1 >= keyCount)
            return {};
        const Range r { lowest, lowest + count * pitchClasses - 1, mode };
        return r.valid() ? std::optional<Range> (r) : std::nullopt;
    }
    constexpr bool operator== (const Range&) const = default;
};

constexpr int applyRange (int key, const Range& r) noexcept
{
    if (! validKey (key) || ! r.valid()) return dropped;
    if (key >= r.low && key <= r.high) return key;
    if (r.mode == RangeMode::block) return dropped;
    // The nearest octave-equivalent note on the appropriate side of the
    // window. In-range notes, including both octaves in a 24-key range,
    // pass unchanged. No clamping to a different pitch class.
    const int mapped = key < r.low ? key + pitchClasses * ((r.low - key + 11) / 12)
                                   : key - pitchClasses * ((key - r.high + 11) / 12);
    return mapped >= r.low && mapped <= r.high ? mapped : dropped;
}

enum class ScaleMode : std::uint8_t { block, nearest };
struct Scale
{
    int root = 0; // 0..11; mask bit 0 is the root
    std::uint16_t mask = chromatic;
    ScaleMode mode = ScaleMode::nearest;
    bool preferHigher = false; // equal distance: choose lower by default
    constexpr bool valid() const noexcept
    {
        return root >= 0 && root < pitchClasses && mask != 0 && (mask & ~chromatic) == 0
            && (mode == ScaleMode::block || mode == ScaleMode::nearest);
    }
    constexpr bool allows (int key) const noexcept
    {
        return validKey (key) && root >= 0 && root < pitchClasses && (mask & (std::uint16_t (1) << mod12 (key - root))) != 0;
    }
    constexpr bool operator== (const Scale&) const = default;
};
constexpr int applyScale (int key, const Scale& s) noexcept
{
    if (! validKey (key) || ! s.valid()) return dropped;
    if (s.allows (key)) return key;
    if (s.mode == ScaleMode::block) return dropped;
    for (int d = 1; d <= 11; ++d)
    {
        const int first = key + (s.preferHigher ? d : -d);
        const int second = key + (s.preferHigher ? -d : d);
        if (s.allows (first)) return first;
        if (s.allows (second)) return second;
    }
    return dropped;
}

struct Transpose
{
    int semitones = 0; // out-of-MIDI-range output is discarded, not clamped
    constexpr bool valid() const noexcept { return semitones >= -127 && semitones <= 127; }
    constexpr bool operator== (const Transpose&) const = default;
};
constexpr int applyTranspose (int key, const Transpose& t) noexcept
{
    if (! validKey (key) || ! t.valid()) return dropped;
    const int result = key + t.semitones;
    return validKey (result) ? result : dropped;
}

struct PitchMap
{
    // Per pitch class relative to root, in semitones. Explicit destination
    // offsets preserve the requested octave direction (e.g. +2 or -10).
    // Disabled classes are discarded. Identity map is the safe default.
    int root = 0;
    std::array<int, pitchClasses> offsets {};
    std::uint16_t enabled = chromatic;
    constexpr bool valid() const noexcept
    {
        if (root < 0 || root >= pitchClasses || (enabled & ~chromatic) != 0) return false;
        for (const int offset : offsets) if (offset < -24 || offset > 24) return false;
        return true;
    }
    constexpr bool operator== (const PitchMap&) const = default;
};
constexpr int applyPitchMap (int key, const PitchMap& m) noexcept
{
    if (! validKey (key) || ! m.valid()) return dropped;
    const auto index = (std::size_t) mod12 (key - m.root);
    if ((m.enabled & (std::uint16_t (1) << index)) == 0) return dropped;
    const int result = key + m.offsets[index];
    return validKey (result) ? result : dropped;
}

enum class Kind : std::uint8_t { range, scale, transpose, pitchMap };
struct Stage
{
    Kind kind = Kind::range;
    bool bypass = false;
    Range range;
    Scale scale;
    Transpose transpose;
    PitchMap pitchMap;
    constexpr bool valid() const noexcept
    {
        switch (kind)
        {
            case Kind::range: return range.valid();
            case Kind::scale: return scale.valid();
            case Kind::transpose: return transpose.valid();
            case Kind::pitchMap: return pitchMap.valid();
            default: return false;
        }
    }
    constexpr int map (int key) const noexcept
    {
        if (! validKey (key) || ! valid()) return dropped;
        if (bypass) return key;
        switch (kind)
        {
            case Kind::range: return applyRange (key, range);
            case Kind::scale: return applyScale (key, scale);
            case Kind::transpose: return applyTranspose (key, transpose);
            case Kind::pitchMap: return applyPitchMap (key, pitchMap);
            default: return dropped;
        }
    }
    constexpr bool operator== (const Stage&) const = default;
};

// Ordered pitch stages are compiled to an allocation-free 128-entry table.
// Applying a final Range after transpose/scale/map is deliberate: later
// stages are not prevented from creating a pitch outside an earlier range.
constexpr std::size_t maxStages = 16;
struct Chain
{
    std::array<Stage, maxStages> stages {};
    std::size_t size = 0;
    constexpr bool valid() const noexcept
    {
        if (size > maxStages) return false;
        for (std::size_t i = 0; i < size; ++i) if (! stages[i].valid()) return false;
        return true;
    }
    constexpr int map (int key) const noexcept
    {
        if (! validKey (key) || ! valid()) return dropped;
        for (std::size_t i = 0; i < size && key != dropped; ++i) key = stages[i].map (key);
        return key;
    }
    constexpr bool operator== (const Chain&) const = default;
};
using KeyTable = std::array<int, keyCount>;
constexpr std::optional<KeyTable> compile (const Chain& c) noexcept
{
    if (! c.valid()) return {};
    KeyTable table {};
    for (int key = 0; key < keyCount; ++key) table[(std::size_t) key] = c.map (key);
    return table;
}

// The adapter supplies a stable source/voice identity and a midi channel
// within this processing stream. Do NOT substitute the song's track index
// for the MIDI channel. noteId==0 means ordinary MIDI key identity.
struct Input
{
    std::uint32_t source = 0;
    int channel = 0, key = 0;
    std::uint64_t noteId = 0;
    constexpr bool valid() const noexcept { return channel >= 0 && channel < midiChannels && validKey (key); }
    constexpr bool operator== (const Input&) const = default;
};
struct Output
{
    int channel = 0, key = 0;
    // 0 = legacy (channel,key) addressing. Nonzero is an owned, unique
    // token for an identity-aware adapter; not necessarily a native CLAP ID.
    std::uint64_t token = 0;
    constexpr bool operator== (const Output&) const = default;
};

enum class Voices : std::uint8_t
{
    mergeMidi,       // same channel+key => one sounding note, first attack wins
    distinct         // downstream MUST support per-voice identity
};
enum class Status : std::uint8_t
{
    emitted, suppressed, duplicate, unknown, invalid, overflow
};
enum class Action : std::uint8_t { none, on, off };
struct Result
{
    Status status = Status::unknown;
    Action action = Action::none;
    Output output {};
    constexpr bool emits() const noexcept { return action != Action::none; }
};

// Each instance belongs to a single serial MIDI/event stream. All mutating
// methods run on that stream's processing thread; do not share with UI.
// No allocation, locks, scheduler or I/O. Configuration changes must be
// delivered by the adapter at a safe block/event boundary.
template<std::size_t Capacity = 512>
class Processor
{
    static_assert (Capacity > 0 && Capacity <= (std::numeric_limits<std::uint16_t>::max)());
    static constexpr std::size_t noSlot = Capacity;
    struct Slot
    {
        bool held = false;
        Input input {};
        int mapped = dropped; // blocked, or retired after configuration edit
        std::uint64_t token = 0;
    };
    struct Group
    {
        std::uint16_t refs = 0;
        std::size_t owner = noSlot; // per-key expression authority (selected surviving input)
    };
public:
    explicit Processor (Voices mode = Voices::mergeMidi) noexcept
        : voices (mode == Voices::distinct ? Voices::distinct : Voices::mergeMidi)
    {
        // Identity table until an explicit, successful configuration.
        for (int key = 0; key < keyCount; ++key) keys[(std::size_t) key] = key;
    }
    Processor (const Processor&) = delete;
    Processor& operator= (const Processor&) = delete;

    [[nodiscard]] bool overflowed() const noexcept { return overflow; }
    [[nodiscard]] std::size_t activeInputs() const noexcept { return heldCount; }
    [[nodiscard]] const KeyTable& mapping() const noexcept { return keys; }
    [[nodiscard]] Voices voiceMode() const noexcept { return voices; }

    // Distinct held inputs folding onto the same legacy MIDI output note
    // share its lifetime. A duplicate on without a new identity is
    // idempotent, not a second unmatched note-on.
    [[nodiscard]] Result noteOn (const Input& input) noexcept
    {
        if (! input.valid()) return { Status::invalid };
        return noteOnMapped (input, keys[(std::size_t) input.key]);
    }

    // Dynamic attack mapping (e.g. a changed project key). Existing slots
    // retain their original mapping, expression ownership and release identity.
    [[nodiscard]] Result noteOnMapped (const Input& input, int mappedKey) noexcept
    {
        if (! input.valid() || (mappedKey != dropped && ! validKey (mappedKey))) return { Status::invalid };
        if (find (input) != noSlot) return { Status::duplicate };
        if (overflow) return { Status::overflow };
        std::size_t free = noSlot;
        for (std::size_t i = 0; i < Capacity; ++i)
            if (! slots[i].held) { free = i; break; }
        if (free == noSlot || (voices == Voices::distinct && nextToken == (std::numeric_limits<std::uint64_t>::max)()))
        {
            // Latch overflow: no unknown, dropped on may later be mistaken
            // for a newly accepted legacy note. Existing releases still work.
            overflow = true;
            return { Status::overflow };
        }
        auto& slot = slots[free];
        slot = { true, input, mappedKey, 0 };
        ++heldCount;
        if (slot.mapped == dropped) return { Status::suppressed };
        if (voices == Voices::distinct)
        {
            slot.token = ++nextToken;
            return { Status::emitted, Action::on, outputOf (slot) };
        }
        auto& g = groupOf (slot);
        if (g.refs++ == 0)
        {
            g.owner = free;
            return { Status::emitted, Action::on, outputOf (slot) };
        }
        return { Status::suppressed };
    }

    [[nodiscard]] Result noteOff (const Input& input) noexcept
    {
        if (! input.valid()) return { Status::invalid };
        const auto i = find (input);
        if (i == noSlot) return { Status::unknown };
        return release (i);
    }

    // For key-addressed poly pressure/voice expressions only. With merged
    // legacy pitches, only the group's current owner drives expression; a
    // blocked or retired input cannot perturb another sounding note. For
    // distinct output mode the adapter uses the nonzero voice token.
    [[nodiscard]] std::optional<Output> expression (const Input& input) const noexcept
    {
        if (! input.valid()) return {};
        const auto i = find (input);
        if (i == noSlot || slots[i].mapped == dropped) return {};
        if (voices == Voices::mergeMidi && groupOf (slots[i]).owner != i) return {};
        return outputOf (slots[i]);
    }

    // Replace the mapping only after releasing the output notes owned by
    // this instance. A later off for an already released note is swallowed;
    // held inputs are retained as tombstones until their matching release.
    // Same effective table => no interruption. Caller supplies a synchronous
    // non-throwing sink for generated note-offs at the current event time.
    template<class Off>
    bool configure (const Chain& chain, Off&& emitOff)
    {
        const auto table = compile (chain);
        return table && configureTable (*table, emitOff);
    }

    // The UI/publication side may compile a Chain ahead of time; the audio
    // side then validates and applies just the prepared table. Pass by
    // value to prevent a callback or caller's alias from changing it.
    template<class Off>
    bool configureTable (KeyTable table, Off&& emitOff)
    {
        for (const int key : table)
            if (key != dropped && ! validKey (key)) return false;
        if (table == keys) return true;
        retire (emitOff);
        keys = table;
        return true;
    }

    // If a single source disappears, release its notes without interrupting
    // other sources that share the same folded output.
    template<class Off>
    void disconnect (std::uint32_t source, Off&& emitOff)
    {
        for (std::size_t i = 0; i < Capacity; ++i)
            if (slots[i].held && slots[i].input.source == source)
                if (const auto r = release (i); r.emits()) emitOff (r.output);
    }

    // Panic/bypass lifecycle helper: releases sound and keeps tombstones.
    // Use this when upstream old notes can still produce matching offs.
    template<class Off>
    void retire (Off&& emitOff)
    {
        for (auto& slot : slots)
            if (slot.held && slot.mapped != dropped)
            {
                if (voices == Voices::distinct)
                    emitOff (outputOf (slot));
                else
                {
                    auto& g = groupOf (slot);
                    if (g.refs > 0)
                    {
                        emitOff (outputOf (slot));
                        g = {};
                    }
                }
                slot.mapped = dropped;
                slot.token = 0;
            }
    }

    // Full stream boundary: emit offs and clear ledger including overflow.
    // Only call if the upstream source ledger has also been cleared, so
    // no stale note-offs can release new notes after the restart. Do not
    // reset nextToken: unique output tokens aren't reused during lifetime.
    template<class Off>
    void reset (Off&& emitOff)
    {
        retire (emitOff);
        for (auto& slot : slots) slot = {};
        for (auto& row : groups) for (auto& g : row) g = {};
        heldCount = 0;
        overflow = false;
    }

private:
    constexpr std::size_t find (const Input& input) const noexcept
    {
        for (std::size_t i = 0; i < Capacity; ++i)
            if (slots[i].held && slots[i].input == input) return i;
        return noSlot;
    }
    static constexpr Output outputOf (const Slot& s) noexcept { return { s.input.channel, s.mapped, s.token }; }
    Group& groupOf (const Slot& s) noexcept { return groups[(std::size_t) s.input.channel][(std::size_t) s.mapped]; }
    const Group& groupOf (const Slot& s) const noexcept { return groups[(std::size_t) s.input.channel][(std::size_t) s.mapped]; }

    Result release (std::size_t index) noexcept
    {
        const auto old = slots[index];
        slots[index] = {};
        --heldCount;
        if (old.mapped == dropped) return { Status::suppressed };
        const auto out = outputOf (old);
        if (voices == Voices::distinct)
            return { Status::emitted, Action::off, out };
        auto& g = groupOf (old);
        if (--g.refs == 0)
        {
            g = {};
            return { Status::emitted, Action::off, out };
        }
        if (g.owner == index)
        {
            // Another input still owns the pitch. Transfer expression
            // authority deterministically; never send an extra note-on.
            g.owner = noSlot;
            for (std::size_t i = 0; i < Capacity; ++i)
                if (slots[i].held && slots[i].input.channel == old.input.channel && slots[i].mapped == old.mapped)
                { g.owner = i; break; }
        }
        return { Status::suppressed };
    }

    const Voices voices;
    KeyTable keys {};
    std::array<Slot, Capacity> slots {};
    std::array<std::array<Group, keyCount>, midiChannels> groups {};
    std::size_t heldCount = 0;
    std::uint64_t nextToken = 0;
    bool overflow = false;
};
} // namespace lynx::notefxv1
