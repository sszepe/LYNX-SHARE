#pragma once

// MIDI callback -> message-thread dashboard. The callback never calls a UI,
// edits the Song, allocates a message, or touches a plugin.
#include <juce_core/juce_core.h>
#include "core/PerformanceDashboardMidi.h"
#include <atomic>

namespace lynx::dashboard
{
class MidiInbox
{
public:
    struct Event { std::size_t binding = 0; int value = 0; };
    static constexpr std::size_t capacity = 256;
    struct Batch
    {
        std::array<Event, capacity> events {};
        std::size_t count = 0;
        bool overflow = false;
    };

    // Message thread. A replacement discards all queued old-bank events.
    bool configure (const void* client, std::vector<MidiAddress> next)
    {
        const juce::SpinLock::ScopedLockType guard (lock);
        if (owner != nullptr && owner != client) return false;
        if (! learning && next == addresses && owner == client) return true;
        owner = client;
        addresses.swap (next);
        held.fill (false); batch = {};
        learning = false; learned = false; ready = false;
        enabled.store (! addresses.empty(), std::memory_order_release);
        return true;
    }
    void clear (const void* client = nullptr)
    {
        const juce::SpinLock::ScopedLockType guard (lock);
        if (client != nullptr && owner != client) return;
        owner = nullptr;
        addresses.clear(); held.fill (false); batch = {};
        learning = learned = ready = false;
        enabled.store (false, std::memory_order_release);
    }
    bool active() const noexcept { return enabled.load (std::memory_order_acquire); }
    bool activeFor (const void* client)
    {
        const juce::SpinLock::ScopedLockType guard (lock);
        return owner == client && active();
    }
    bool beginLearn (const void* client, std::string device, bool ccOnly)
    {
        const juce::SpinLock::ScopedLockType guard (lock);
        if (owner != nullptr && owner != client) return false;
        owner = client;
        addresses.clear(); held.fill (false); batch = {};
        learnDevice = std::move (device); learnCcOnly = ccOnly;
        learning = true; learned = ready = false;
        enabled.store (true, std::memory_order_release);
        return true;
    }
    std::optional<MidiAddress> learnedAddress (const void* client)
    {
        const juce::SpinLock::ScopedLockType guard (lock);
        if (owner != client || ! learning || ! ready) return {};
        return MidiAddress { learnDevice, learnNote, learnChannel, learnNumber };
    }
    Batch drain (const void* client)
    {
        const juce::SpinLock::ScopedLockType guard (lock);
        if (owner != client) return {};
        auto result = batch; batch = {}; return result;
    }

    // MIDI thread: pre-filtered by the engine (PA/profile/links/MPE win).
    bool take (const std::string& device, bool note, int channel, int number, int value) noexcept
    {
        if (! active() || channel < 0 || channel >= 16 || number < 0 || number >= 128 || value < 0 || value > 127
            || (! note && (number >= 120 || number == 64 || number == 66 || number == 67))) return false;
        const juce::SpinLock::ScopedLockType guard (lock);
        if (learning && device == learnDevice)
        {
            if (learned)
            {
                if (learnNote != note || learnChannel != channel || learnNumber != number) return false;
                if (note && value == 0) ready = true;
                return true;
            }
            if ((note && (learnCcOnly || value == 0)) || (! note && ! learnCcOnly && value == 0)) return false;
            learnNote = note; learnChannel = channel; learnNumber = number;
            learned = true; ready = ! note; // do not offer a held note as a completed learn
            return true;
        }
        for (std::size_t i = 0; i < addresses.size() && i < held.size(); ++i)
            if (addresses[i].matches (device, note, channel, number))
            {
                // A release of a note that went to an instrument before arming
                // must still reach that instrument.
                if (note && value == 0 && ! held[i])
                {
                    if (batch.count < capacity) batch.events[batch.count++] = { i, 0 };
                    else batch.overflow = true;
                    return false;
                }
                if (note) held[i] = value > 0;
                if (batch.count < capacity) batch.events[batch.count++] = { i, value };
                else batch.overflow = true;
                return true;
            }
        return false;
    }
private:
    juce::SpinLock lock;
    const void* owner = nullptr; // identity only, never dereferenced
    std::atomic<bool> enabled { false };
    std::vector<MidiAddress> addresses;
    std::array<bool, MidiMap::maxBindings> held {};
    Batch batch;
    std::string learnDevice;
    bool learning = false, learned = false, ready = false, learnCcOnly = false, learnNote = false;
    int learnChannel = 0, learnNumber = 0;
};
} // namespace lynx::dashboard
