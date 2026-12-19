// LYNX extra: the Piano roll's ruler numbers beats and sixteenths when zoomed in, as Live's ruler (1.2, 1.2.3)

TEST (ruler_positions_labels_4_4)
{
    const lynx::Meter m; // 4/4: a bar of 3840 ticks, a beat of 960, a sixteenth of 240
    CHECK (lynx::polish::rulerSubTicks (m) == 240);
    CHECK (lynx::polish::rulerLabel (0, m) == "1");
    CHECK (lynx::polish::rulerLabel (960, m) == "1.2");
    CHECK (lynx::polish::rulerLabel (240, m) == "1.1.2");
    CHECK (lynx::polish::rulerLabel (3840 + 2 * 960 + 3 * 240, m) == "2.3.4");
    CHECK (lynx::polish::rulerLabel (2 * 3840, m) == "3");
    CHECK (lynx::polish::rulerPosition (-960, m).bar == 0); // before the first bar
}

TEST (ruler_positions_labels_other_meters)
{
    const lynx::Meter sixEight (6, 8); // beats of an eighth (480): two sixteenths each
    CHECK (lynx::polish::rulerSubTicks (sixEight) == 240);
    CHECK (lynx::polish::rulerLabel (5 * 480, sixEight) == "1.6");
    CHECK (lynx::polish::rulerLabel (5 * 480 + 240, sixEight) == "1.6.2");
    CHECK (lynx::polish::rulerLabel (6 * 480, sixEight) == "2");
    const lynx::Meter sixteenths (7, 16); // a beat is a sixteenth: no finer level
    CHECK (lynx::polish::rulerSubTicks (sixteenths) == 240);
    CHECK (lynx::polish::rulerLabel (3 * 240, sixteenths) == "1.4");
}

TEST (ruler_positions_step_follows_zoom)
{
    const lynx::Meter m;
    CHECK (lynx::polish::rulerLabelStep (0.02, m) == 3840); // 19 px a beat: bars only
    CHECK (lynx::polish::rulerLabelStep (0.05, m) == 960);  // 48 px a beat, 12 px a sixteenth: beats
    CHECK (lynx::polish::rulerLabelStep (0.2, m) == 240);   // 48 px a sixteenth: sixteenths
    const lynx::Meter twoTwo (2, 2);                         // a beat of a half note
    CHECK (lynx::polish::rulerLabelStep (0.02, twoTwo) == 1920);
}
