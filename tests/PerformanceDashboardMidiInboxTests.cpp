// Requires JUCE core headers (or a SpinLock-only host fixture).
#include "engine/PerformanceDashboardMidiInbox.h"
#include <cassert>
#include <iostream>

using namespace lynx::dashboard;
int main()
{
    MidiInbox inbox;
    int a = 0, b = 0;
    assert (inbox.configure (&a, { { "Device", false, 0, 7 }, { "Pad", true, 0, 12 } }));
    assert (inbox.activeFor (&a) && ! inbox.activeFor (&b));
    assert (! inbox.configure (&b, { { "Other", false, 0, 8 } }));
    assert (! inbox.beginLearn (&b, "Other", true));
    assert (! inbox.take ("Other", false, 0, 7, 64));
    assert (! inbox.take ("Device", false, 0, 64, 127));
    assert (inbox.take ("Device", false, 0, 7, 64));
    // A held musical note from before arming passes its release through.
    assert (! inbox.take ("Pad", true, 0, 12, 0));
    assert (inbox.take ("Pad", true, 0, 12, 127));
    assert (inbox.take ("Pad", true, 0, 12, 0));
    assert (inbox.drain (&b).count == 0);
    const auto batch = inbox.drain (&a);
    assert (batch.count == 4 && batch.events[0].binding == 0 && batch.events[0].value == 64);
    assert (batch.events[1].binding == 1 && batch.events[1].value == 0);
    assert (inbox.drain (&a).count == 0);
    inbox.clear (&b);
    assert (inbox.activeFor (&a));
    for (std::size_t n = 0; n <= MidiInbox::capacity; ++n) assert (inbox.take ("Device", false, 0, 7, 3));
    assert (inbox.drain (&a).overflow);
    inbox.clear (&a);
    assert (! inbox.active() && ! inbox.take ("Device", false, 0, 7, 2));
    assert (inbox.beginLearn (&b, "Pad", false));
    assert (! inbox.take ("Pad", true, 0, 12, 0));
    assert (inbox.take ("Pad", true, 0, 12, 127));
    assert (! inbox.learnedAddress (&b)); // wait for the captured note release
    assert (inbox.take ("Pad", true, 0, 12, 0));
    assert (inbox.learnedAddress (&b)->matches ("Pad", true, 0, 12));
    inbox.clear();
    assert (! inbox.active());
    assert (inbox.beginLearn (&a, "Device", true));
    assert (! inbox.take ("Device", true, 1, 2, 127));
    assert (inbox.take ("Device", false, 1, 4, 0));
    assert (inbox.learnedAddress (&a)->matches ("Device", false, 1, 4));
    inbox.clear();
    std::cout << "Dashboard MIDI inbox ownership, capture and overflow tests passed.\n";
}
