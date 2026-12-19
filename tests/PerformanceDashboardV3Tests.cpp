// Standalone tests for V3 banks, layout interchange and macro range mapping.
#include "core/PerformanceDashboardState.h"
#include <cassert>
#include <cmath>
#include <iostream>
#include <limits>

using namespace lynx::dashboard;
static bool near (float a, float b) { return std::abs (a - b) < 0.0001f; }

int main()
{
    const Pin filter { Kind::effectParam, "Bass", "1:0::Filter", 0, "Cutoff" };
    const Pin delay { Kind::effectMix, "Lead", "2:0::Delay", 0, "Mix" };
    const Pin volume { Kind::mixerVolume, "Drums", "Mixer", 0, "Volume" };
    const Pin arp { Kind::arpEnabled, "Keys", "3:synth", 0, "Arp" };
    Layout l;
    assert (l.empty() && ! l.needsV3());
    // Bank 1 only: byte-for-byte V1/V2 text remains possible.
    assert (l.add (filter) && l.toText().starts_with ("LYNX-DASHBOARD 1\n"));
    assert (l.add (arp) && l.toText().starts_with ("LYNX-DASHBOARD 2\n"));
    Layout old;
    assert (old.fromText (l.toText()) && old == l);
    assert (old.pins (1).empty() && old.bank (1).name == Layout::defaultName (1));

    assert (l.rename (0, "Mix & FX") && l.rename (2, "Live \"synth\" \\ keys"));
    assert (! l.rename (-1, "Invalid") && ! l.rename (4, "Invalid") && ! l.rename (1, ""));
    assert (! l.rename (1, "Bad\nname") && ! l.rename (1, std::string (65, 'x')));
    assert (l.add (filter, 1) && l.add (delay, 1) && l.add (volume, 1) && l.add (arp, 1));
    assert (! l.add (filter, 1) && ! l.add (filter, 4));
    assert (l.pins (0).size() == 2 && l.pins (1).size() == 4);
    assert (l.needsV3() && ! l.empty());

    const Macro sweep { "Build", { { filter, 200, 700 }, { delay, 650, 100 }, { volume, 500, 800 } } };
    assert (l.setMacro (1, 0, sweep));
    assert (l.used (filter, 1) && ! l.used (filter, 0));
    assert (! l.remove (filter, 1) && l.move (volume, -1, 1));
    // Macro assignment follows the identity after a pin reorder.
    assert (l.macro (1, 0) == sweep);
    assert (! l.setMacro (1, 1, { "Overlap", { { filter, 0, 1000 } } }));
    assert (! l.setMacro (1, 1, { "Switch", { { arp, 0, 1000 } } }));
    assert (! l.setMacro (1, 1, { "Duplicate", { { filter, 0, 1000 }, { filter, 0, 500 } } }));
    assert (! l.setMacro (1, 1, { "Invalid", { { filter, 0, 0 } } }));
    assert (! l.setMacro (1, 1, { "Invalid", { { filter, -1, 1000 } } }));
    assert (! l.setMacro (1, 1, { "Invalid", { { filter, 0, 1001 } } }));
    assert (! l.setMacro (0, 0, { "Missing", { { delay, 0, 1000 } } }));
    assert (! l.setMacro (1, 4, sweep));
    // The same target may have a different role in a different bank.
    assert (l.setMacro (0, 0, { "Other bank", { { filter, 800, 200 } } }));
    assert (near (mappedValue (sweep.targets[0], 0.0f), 0.2f));
    assert (near (mappedValue (sweep.targets[0], 0.5f), 0.45f));
    assert (near (mappedValue (sweep.targets[1], 0.0f), 0.65f));
    assert (near (mappedValue (sweep.targets[1], 1.0f), 0.1f));
    assert (near (mappedValue (sweep.targets[2], 2.0f), 0.8f));
    assert (near (mappedValue (sweep.targets[1], -1.0f), 0.65f));
    auto d = macroDisplay (sweep, { 0.45f, 0.375f, 0.65f });
    assert (d.available && ! d.mixed && near (d.position, 0.5f));
    d = macroDisplay (sweep, { 0.2f, 0.1f, 0.8f });
    assert (d.available && d.mixed);
    d = macroDisplay (sweep, { 0.0f, 0.65f, 0.5f });
    assert (d.available && d.mixed);
    assert (! macroDisplay (sweep, { 0.2f }).available);
    assert (! macroDisplay (sweep, { 0.2f, std::numeric_limits<float>::quiet_NaN(), 0.5f }).available);
    assert (! macroDisplay (sweep, { 0.2f, -0.5f, 0.5f }).available);
    assert (! macroDisplay ({}, {}).available);

    const auto encoded = l.toText();
    assert (encoded.starts_with ("LYNX-DASHBOARD 3\n"));
    Layout restored;
    assert (restored.fromText (encoded) && restored == l);
    assert (restored.toText() == encoded);
    const auto reject = [&] (const std::string& data) {
        assert (! restored.fromText (data)); assert (restored == l);
    };
    reject (encoded + "B 0 \"duplicate\"\n");
    reject (encoded + "P 4 0 \"Bass\" \"Filter\" 0 \"Mix\"\n");
    reject (encoded + "M 1 0 \"duplicate\" 1 0 0 1000\n");
    reject (encoded + "M 1 2 \"missing\" 1 99 0 1000\n");
    reject (encoded + "M 1 2 \"bad range\" 1 0 -1 1000\n");
    reject (encoded + "M 1 2 \"huge\" 99999\n");
    reject (encoded + "X 0\n");
    reject (encoded + "B 2 \"bad\" garbage\n");
    reject ("LYNX-DASHBOARD 3\nB 0 \"Only one bank\"\n");
    reject (std::string (Layout::maxTextSize + 1, 'x'));
    assert (restored.setMacro (1, 0, {}) && restored.remove (filter, 1));
    assert (! restored.used (filter, 1) && restored.used (filter, 0));
    // ProjectFile must save a layout even when bank 1 has no pins.
    Layout bankOnly;
    assert (bankOnly.add (filter, 3) && bankOnly.pins().empty() && ! bankOnly.empty());
    assert (restored.fromText (bankOnly.toText()) && restored == bankOnly);
    Layout namedOnly;
    assert (namedOnly.rename (3, "Breakdown") && ! namedOnly.empty());
    assert (restored.fromText (namedOnly.toText()) && restored == namedOnly);
    // Capacity and serialization at all banks' maximums.
    Layout full;
    for (int b = 0; b < Layout::bankCount; ++b)
    {
        for (int n = 0; n < (int) Layout::maxPins; ++n)
            assert (full.add ({ Kind::effectParam, std::string (256, '\\'), std::string (1024, '"'), n, std::string (256, '\\') }, b));
        assert (! full.add (volume, b));
        for (int m = 0; m < 4; ++m)
            assert (full.setMacro (b, m, { "M" + std::to_string (m), { { full.pins (b)[(std::size_t) m], 0, 1000 } } }));
    }
    assert (full.toText().size() <= Layout::maxTextSize);
    assert (restored.fromText (full.toText()) && restored == full);
    std::cout << "Dashboard V3 bank, macro and interchange tests passed.\n";
}
