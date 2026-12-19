// Standalone dashboard layout serialization and fail-closed selector tests.
#include "core/PerformanceDashboardState.h"
#include <cassert>
#include <iostream>

using namespace lynx::dashboard;
int main()
{
    Layout layout;
    const Pin a { Kind::effectMix, "Bass", "1:0::Filter", 0, "Mix" };
    const Pin b { Kind::effectParam, "Drums \"live\"", "2:4:CLAP:Delay", 7, "Cutoff" };
    const Pin c { Kind::instrumentParam, "Keys \\ Synth", "3:plugin-id", 2, "Resonance" };
    assert (layout.add (a) && layout.add (b) && layout.add (c));
    assert (! layout.add (a));
    assert (! layout.add ({ Kind::effectMix, "Bass", "1", 1, "Mix" }));
    assert (! layout.add ({ Kind::effectParam, "", "1", 2, "Freq" }));
    assert (! layout.add ({ Kind::effectParam, "Bass", "1", -1, "Freq" }));
    assert (! layout.add ({ Kind::effectParam, "Bad\nname", "1", 2, "Freq" }));
    auto encoded = layout.toText();
    Layout restored;
    assert (restored.fromText (encoded) && restored == layout);
    assert (! restored.fromText ("LYNX-DASHBOARD 3\n"));
    assert (! restored.fromText ("LYNX-DASHBOARD 1\n1 Bass \"Device\" 2 \"Cutoff\"\n"));
    assert (! restored.fromText ("LYNX-DASHBOARD 1\n1 \"Bass\" \"Device\" 65536 \"Cutoff\"\n"));
    assert (! restored.fromText (encoded + "0 \"Bass\" \"1:0::Filter\" 0 \"Mix\"\n"));
    assert (restored == layout); // malformed input is transactional
    assert (restored.remove (b) && ! restored.remove (b));
    assert (! restored.contains (b) && restored.contains (a));
    for (int n = 0; n < 10; ++n)
        assert (restored.add ({ Kind::effectParam, "Bass", "3", n, "Filter" }));
    assert (restored.pins().size() == Layout::maxPins);
    assert (! restored.add ({ Kind::effectParam, "Bass", "3", 99, "Freq" }));
    // V2 pins are appended, not renumbered. Old-only layouts keep V1 encoding.
    assert (encoded.starts_with ("LYNX-DASHBOARD 1\n"));
    Layout mixed;
    const Pin vol { Kind::mixerVolume, "Bass", "Mixer", 0, "Volume" };
    const Pin pan { Kind::mixerPan, "Bass", "Mixer", 0, "Pan" };
    const Pin fx { Kind::effectEnabled, "Bass", "1:0::Filter", 0, "Enabled" };
    const Pin arp { Kind::arpEnabled, "Keys", "3:synth", 0, "Arp" };
    assert (mixed.add (a) && mixed.add (vol) && mixed.add (pan) && mixed.add (fx) && mixed.add (arp));
    assert (! mixed.add ({ Kind::mixerPan, "Bass", "wrong", 0, "Pan" }));
    assert (! mixed.add ({ Kind::mixerVolume, "Bass", "Mixer", 1, "Volume" }));
    assert (! mixed.add ({ Kind::effectEnabled, "Bass", "1", 0, "Mix" }));
    assert (! mixed.add ({ Kind::arpEnabled, "Keys", "3", 1, "Arp" }));
    assert (isSwitch (Kind::effectEnabled) && isSwitch (Kind::arpEnabled) && ! isSwitch (Kind::mixerPan));
    assert (! mixed.move (a, -1) && ! mixed.move (arp, 1) && ! mixed.move (b, 1) && ! mixed.move (a, 2));
    assert (mixed.move (arp, -1) && mixed.pins()[3] == arp);
    assert (mixed.move (vol, -1) && mixed.pins()[0] == vol);
    Layout v2;
    const auto mixedText = mixed.toText();
    assert (mixedText.starts_with ("LYNX-DASHBOARD 2\n"));
    assert (v2.fromText (mixedText) && v2 == mixed);
    assert (! v2.fromText ("LYNX-DASHBOARD 1\n" + mixedText.substr (std::string ("LYNX-DASHBOARD 2\n").size())));
    assert (! v2.fromText ("LYNX-DASHBOARD 2\n7 \"Bass\" \"Mixer\" 0 \"Pan\"\n"));
    assert (v2 == mixed);
    assert (v2.remove (vol) && v2.remove (pan) && v2.remove (fx) && v2.remove (arp));
    assert (v2.toText().starts_with ("LYNX-DASHBOARD 1\n"));
    // Named selectors follow a reorder, disable on deletion or ambiguity,
    // and never choose the first of multiple equal names.
    std::vector<std::string> names { "Drums", "Bass", "Keys" };
    auto bass = [] (const std::string& n) { return n == "Bass"; };
    assert (uniqueIndex (names, bass) == 1);
    std::swap (names[1], names[2]);
    assert (uniqueIndex (names, bass) == 2);
    names.push_back ("Bass");
    assert (uniqueIndex (names, bass) == -1);
    names = { "Drums", "Keys" };
    assert (uniqueIndex (names, bass) == -1);
    std::cout << "Dashboard layout and selector tests passed.\n";
}
