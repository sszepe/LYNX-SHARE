#include "core/PerformanceDashboardState.h"
#include "core/PerformanceDashboardMidi.h"
#include <cassert>
#include <iostream>

using namespace lynx::dashboard;
int main()
{
    const Pin vol { Kind::mixerVolume, "Drums", "Mixer", 0, "Volume" };
    const Pin enabled { Kind::effectEnabled, "Drums", "1:0::Delay", 0, "Enabled" };
    const Pin cutoff { Kind::effectParam, "Bass", "2:0::Filter", 1, "Cutoff" };
    Layout l;
    assert (l.add (vol, 3) && l.add (enabled, 3));
    assert (l.toText().starts_with ("LYNX-DASHBOARD 3\n"));
    const Snapshot snap { "Breakdown", { { vol, 720 }, { enabled, 0 } } };
    assert (l.setSnapshot (3, 0, snap) && l.needsV4() && ! l.empty());
    assert (! l.setSnapshot (3, 1, { "Bad switch", { { enabled, 500 } } }));
    assert (! l.setSnapshot (3, 1, { "Bad value", { { vol, 1001 } } }));
    assert (! l.setSnapshot (3, 1, { "Bad value", { { vol, -1 } } }));
    assert (! l.setSnapshot (3, 1, { "Missing", { { cutoff, 500 } } }));
    assert (! l.setSnapshot (3, 1, { "Duplicate", { { vol, 300 }, { vol, 400 } } }));
    assert (! l.setSnapshot (3, 4, snap));
    assert (! l.remove (vol, 3) && ! l.remove (enabled, 3));
    assert (l.move (vol, 1, 3) && l.snapshot (3, 0) == snap);
    const auto text = l.toText();
    assert (text.starts_with ("LYNX-DASHBOARD 4\n"));
    Layout restored;
    assert (restored.fromText (text) && restored == l);
    assert (! restored.fromText (text + "S 3 0 \"Duplicate\" 1 0 0\n") && restored == l);
    assert (! restored.fromText (text + "S 3 1 \"Overflow\" 1 999 0\n") && restored == l);
    assert (! restored.fromText ("LYNX-DASHBOARD 3\n" + text.substr (std::string ("LYNX-DASHBOARD 4\n").size())) && restored == l);
    assert (restored.withoutSnapshots().toText().starts_with ("LYNX-DASHBOARD 3\n"));
    assert (restored.setSnapshot (3, 0, {}) && restored.remove (vol, 3) && ! restored.needsV4());
    // Saved snapshots are scoped to one bank, and never write live parameters.
    assert (l.snapshot (0, 0).values.empty() && l.snapshot (3, 0).values.size() == 2);

    MidiMap map;
    MidiBinding fader { { "BCF2000", false, 0, 14 }, MidiAction::macro1, true };
    MidiBinding bank { { "Launchpad", true, 1, 50 }, MidiAction::bank4, true };
    MidiBinding toggle { { "Launchpad", true, 1, 51 }, MidiAction::switch1, true };
    assert (map.upsert (fader) && map.upsert (bank) && map.upsert (toggle));
    assert (! map.upsert ({ { "BCF2000", false, 0, 14 }, MidiAction::pin1, true }));
    assert (! map.upsert ({ { "BCF2000", true, 0, 14 }, MidiAction::macro1, true }));
    assert (! map.upsert ({ { "BCF2000", false, 0, 64 }, MidiAction::macro1, false }));
    assert (! map.upsert ({ { "BCF2000", false, 0, 123 }, MidiAction::bank1, false }));
    assert (! map.upsert ({ { "BCF2000", false, 16, 14 }, MidiAction::macro1, false }));
    assert (! map.upsert ({ { "BCF2000", false, 0, 15 }, MidiAction::nextTrack, true }));
    auto updated = fader; updated.address.number = 15;
    assert (map.upsert (updated) && map.bindings().size() == 3);
    const auto encoded = map.toText();
    MidiMap decoded;
    assert (decoded.fromText (encoded) && decoded == map);
    assert (! decoded.fromText (encoded + "\"BCF2000\" 0 0 15 4 1\n") && decoded == map);
    assert (! decoded.fromText (encoded + "\"BCF2000\" 0 0 16 4 1\n") && decoded == map);
    assert (! decoded.fromText ("LYNX-DASHBOARD-MIDI 9\n") && decoded == map);
    assert (! decoded.replaceDevice ("Deluge", map)); // source must be exactly one input
    assert (decoded.replaceDevice ("Maschine Jam", map.onlyDevice ("Launchpad")));
    assert (decoded.onlyDevice ("Maschine Jam").bindings().size() == 2);
    assert (decoded.onlyDevice ("Launchpad").bindings().size() == 2);
    assert (decoded.remove ("Maschine Jam", MidiAction::bank4));
    assert (decoded.onlyDevice ("Maschine Jam").bindings().size() == 1);

    Pickup pickup;
    assert (! pickup.input (10, 64));
    assert (! pickup.input (40, 64));
    assert (pickup.input (70, 64)); pickup.didApply (70);
    assert (pickup.input (75, 70)); pickup.didApply (75);
    // A snapshot/mouse change forces a new pickup. Old hardware history
    // must not cross the new target on the first input after the change.
    assert (! pickup.input (85, 30));
    assert (! pickup.input (60, 30));
    assert (pickup.input (25, 30)); pickup.didApply (25);
    pickup.reset();
    assert (! pickup.input (100, 15));
    assert (pickup.input (15, 15)); pickup.didApply (15);
    assert (! pickup.input (15, -1));
    ButtonEdge button;
    assert (! button.input (127)); // no fresh release
    assert (! button.input (0)); assert (button.input (127));
    assert (! button.input (127)); assert (! button.input (0)); assert (button.input (50));
    EchoGuard echo;
    echo.sent (64, 1000);
    assert (echo.echo (64, 1100) && ! echo.echo (65, 1100) && ! echo.echo (64, 1251) && ! echo.echo (64, 999));
    std::cout << "Dashboard V4 snapshots, MIDI settings, pickup and feedback tests passed.\n";
}
