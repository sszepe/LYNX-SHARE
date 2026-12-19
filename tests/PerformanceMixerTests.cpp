#include "core/PerformanceMixerState.h"
#include <cassert>
#include <iostream>
#include <limits>

using namespace lynx::dashboard::mixerview;

// The fields match the existing MixerTrack/MixerSend shape. No engine/audio
// thread is involved in this suite; the real UI uses Song::insertInUse.
struct Send { int target; float level; bool pre = false; };
struct Track
{
    std::string name;
    bool current = false, liveReturn = false, used = true;
    std::vector<Send> sends;
};
struct Song
{
    std::vector<Track> mixer;
    bool insertInUse (int i) const { return mixer[(std::size_t) i].used; }
};

int main()
{
    Song song { {
        {"Master", false, false, true, {}},
        {"Kick", false, false, true, {{3, 0.6f}, {4, 0.0f}, {5, 0.25f, true}}},
        {"Bass", false, false, true, {{3, 0.25f}}},
        {"Reverb", false, true, true, {}},
        {"Sidechain", false, false, true, {}},
        {"Group bus", false, false, true, {}},
        {"Delay", false, true, false, {}},
        {"Unused", false, false, false, {}},
        {"Current", true, false, true, {}}
    } };
    const auto keys = topologyOf (song);
    assert (! isInsert (keys, 0) && ! isInsert (keys, 8) && ! isInsert (keys, -1) && ! isInsert (keys, 9));
    assert (inserts (song, keys, Filter::used) == (std::vector<int> {1, 2, 3, 4, 5, 6}));
    assert (inserts (song, keys, Filter::all) == (std::vector<int> {1, 2, 3, 4, 5, 6, 7}));
    assert (inserts (song, keys, Filter::returns) == (std::vector<int> {3, 6}));
    assert (pageCount (0) == 1 && pageCount (6) == 1 && pageCount (7) == 2);
    const auto all = inserts (song, keys, Filter::all);
    assert (page (all, -1) == (std::vector<int> {1,2,3,4,5,6}));
    assert (page (all, 1) == (std::vector<int> {7}) && page (all, 200) == page (all, 1));
    assert (page ({}, 0).empty());

    assert (destinations (keys) == (std::vector<int> {3,5}));
    assert (hasAudioSend (keys, 1, 3) && hasAudioSend (keys, 1, 5));
    assert (! hasAudioSend (keys, 1, 4)); // a zero gain sidechain
    assert (! hasAudioSend (keys, 3, 1) && ! hasAudioSend (keys, 1, 0) && ! hasAudioSend (keys, 1, 1));
    assert (! hasAudioSend (keys, 1, 500) && ! hasAudioSend (keys, 8, 3));
    song.mixer[1].sends[0].level = 0.17f;
    assert (topologyOf (song) == keys); // fader drag stays on same target
    song.mixer[1].sends[0].pre = true;
    assert (topologyOf (song) != keys); // pre/post changed
    song.mixer[1].sends[0].pre = false;
    song.mixer[1].sends[0].level = 0.0f;
    assert (topologyOf (song) != keys && ! hasAudioSend (topologyOf (song), 1, 3));
    song.mixer[1].sends[0].level = 0.17f;
    song.mixer[1].sends.push_back ({3, 0.2f});
    assert (! hasAudioSend (topologyOf (song), 1, 3)); // duplicate routes fail closed
    song.mixer[1].sends.pop_back();
    song.mixer[3].name = "Kick";
    const auto ambiguous = topologyOf (song);
    assert (! unambiguous (ambiguous, 1) && ! unambiguous (ambiguous, 3));
    assert (! hasAudioSend (ambiguous, 1, 3) && ! hasAudioSend (ambiguous, 2, 3));
    song.mixer[3].name = "Reverb";
    std::swap (song.mixer[1], song.mixer[2]);
    assert (topologyOf (song) != keys);

    // Song generation gates edits; topology failure stays latched through undo.
    TopologyGuard guard;
    assert (! guard.matches (1, 10, [] { return true; }));
    guard.reset (1, 10);
    int checks = 0;
    assert (guard.matches (1, 10, [&] { ++checks; return false; }) && checks == 0);
    assert (guard.matches (1, 11, [&] { ++checks; return true; }) && checks == 1);
    assert (! guard.matches (2, 11, [] { return true; }));
    assert (! guard.matches (1, 12, [&] { ++checks; return false; }) && checks == 2);
    assert (! guard.matches (1, 13, [&] { ++checks; return true; }) && checks == 2);
    guard.reset (1, 13);
    assert (guard.matches (1, 13, [] { return false; }));
    guard.clear();
    assert (! guard.initialized() && ! guard.matches (1, 13, [] { return true; }));

    assert (safeSendGain (0.0f, 0.5f) == 0.000001f);
    assert (safeSendGain (0.0f, 1.0e-8f) == 1.0e-8f);
    assert (safeSendGain (0.7f, 0.0f) == 0.0f);
    assert (safeSendGain (0.2f, 0.7f) == 0.2f);
    assert (safeSendGain (std::numeric_limits<float>::quiet_NaN(), 0.5f) == 0.5f);

    Meter meter;
    assert (meter.level == floorDb && ! meter.over);
    meter.tick (1.0f, 0.03); assert (meter.level == 0.0f && meter.held == 0.0f && meter.over);
    meter.tick (0.0f, 0.5); assert (meter.level < -12.0f && meter.held == 0.0f && meter.over);
    meter.tick (0.0f, 0.6); assert (meter.held < 0.0f && meter.over);
    meter.resetOver(); assert (! meter.over);
    meter.tick (0.5f, 0.1); assert (meter.level > -6.1f && meter.level < -6.0f && ! meter.over);
    for (int i = 0; i < 10; ++i) meter.tick (0.0f, 1.0);
    assert (meter.level == floorDb && meter.held == floorDb);
    meter.tick (std::numeric_limits<float>::infinity(), 0.1); assert (! meter.over && meter.level == floorDb);
    assert (meterFraction (floorDb) == 0.0f && meterFraction (0.0f) == 1.0f && meterFraction (24.0f) == 1.0f);
    assert (peakDb (0.0f) == floorDb);
    std::cout << "Dashboard V5 mixer topology, audio-send safeguards, paging and meter tests passed.\n";
}
