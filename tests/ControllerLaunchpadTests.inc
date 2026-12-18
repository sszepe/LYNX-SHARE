// Round 190xl: clip launching from a grid controller (the clip.* / scene.* / track.stop / ring.* lines, the rgb message)
// and the Launchpad X / Mini MK3 profiles (resources/controllers/novation-launchpad-*.lynxctl). No hardware: the tests
// feed the notes and controllers the pads send in Programmer mode and check LYNX's side and the bytes sent back.
// (FakeSurface, Wire and feed are in Controller190awTests.inc.)

namespace c190xl
{
using namespace lynx::controller;

// FakeSurface with a clip grid of `columns` x `scenes`
struct GridSurface : c190aw::FakeSurface
{
    int columns = 12, scenes = 20;
    std::map<std::pair<int, int>, Slot> slots;
    std::map<int, std::uint32_t> sceneColours;
    double beat = 0.1;
    std::vector<std::string> calls;

    int gridColumns() const override { return columns; }
    int gridScenes() const override { return scenes; }
    Slot gridSlot (int c, int s) const override
    {
        const auto it = slots.find ({ c, s });
        return it != slots.end() ? it->second : Slot {};
    }
    std::uint32_t sceneColour (int s) const override
    {
        const auto it = sceneColours.find (s);
        return it != sceneColours.end() ? it->second : 0u;
    }
    void launchSlot (int c, int s, bool press) override
    {
        calls.push_back ((press ? "launch " : "release ") + std::to_string (c) + " " + std::to_string (s));
    }
    void launchScene (int s) override { calls.push_back ("scene " + std::to_string (s)); }
    void stopColumn (int c) override { calls.push_back ("stop " + std::to_string (c)); }
    void stopAllClips() override { calls.push_back ("stop all"); }
    double beats() const override { return beat; }
    bool called (const std::string& c) const { return std::find (calls.begin(), calls.end(), c) != calls.end(); }
};
} // namespace c190xl

TEST (controller_grid_lines_parse_and_reject_mistakes)
{
    using namespace c190xl;
    const auto ok = parseProfile (R"([device]
name = Grid test
grid = 4x2
rgb = F0 01 {num} {r} {g} {b} F7
rgb.scale = 63
[input]
note 0-3 ch 1 = clip.launch 1 row=2
cc 10 = scene.launch 2
note 8-11 ch 2 = track.stop 1
cc 20 = clips.stop
cc 21 = ring.page.down
[feedback]
clip.state 1 = note 0-3 ch 1 row=2 rgb=on
scene.state 1 = cc 10 ch 1 empty=0 stopped=1 playing=21 queued=23 recording=5
ring.up = cc 30 ch 1
clips.stop = cc 20 ch 1 on=5
)", "grid");
    CHECK (ok.ok());
    const auto& p = ok.profile;
    CHECK (p.gridColumns == 4 && p.gridRows == 2 && p.rgb.scale == 63 && p.rgb.write.size() == 7);
    CHECK (p.bindings.size() == 5 && p.bindings[0].action == Action::clipLaunch && p.bindings[0].row == 1 && p.bindings[1].strip == 1
           && p.bindings[4].action == Action::ringMove && p.bindings[4].arg == (int) RingMove::pageDown);
    CHECK (p.feedback.size() == 4 && p.feedback[0].rgb && p.feedback[0].row == 1 && p.feedback[1].playing == 21 && p.feedback[1].queued == 23);

    auto bad = [] (const char* lines) { return ! parseProfile (std::string ("[device]\nname = Bad\n") + lines, "bad").ok(); };
    CHECK (bad ("grid = 8\n"));
    CHECK (bad ("grid = 0x8\n"));
    CHECK (bad ("rgb = F0 {x} F7\n"));
    CHECK (bad ("[feedback]\nclip.state 1 = note 0 ch 1 rgb=on\n"));  // (no [device] rgb message)
    CHECK (bad ("[input]\nnote 0 = mixer.mute 1 row=2\n"));          // (row= is for clip.launch)
    CHECK (bad ("[feedback]\nmixer.mute 1 = note 0 ch 1 playing=3\n")); // (state values are for clip / scene lights)
    CHECK (bad ("[input]\ncc 1 = clips.stop 3\n"));                   // (takes no strip)
}

TEST (controller_launchpad_profiles_detect_on_the_midi_port_only)
{
    using namespace c190xl;
    const auto lib = Library::builtIn();
    auto id = [&] (const char* port) {
        const auto p = lib.detect (port);
        return p != nullptr ? p->id : std::string ("-");
    };
    CHECK (id ("Launchpad X LPX MIDI") == "novation-launchpad-x");
    CHECK (id ("Launchpad X:Launchpad X LPX MIDI 28:1") == "novation-launchpad-x");
    CHECK (id ("MIDIIN2 (LPX MIDI)") == "novation-launchpad-x");
    CHECK (id ("Launchpad X LPX DAW") == "-" && id ("LPX MIDI") == "-"); // (the DAW interface; on Windows its name is "LPX MIDI")
    CHECK (id ("Launchpad Mini MK3 LPMiniMK3 MIDI") == "novation-launchpad-mini-mk3");
    CHECK (id ("MIDIIN2 (LPMiniMK3 MIDI)") == "novation-launchpad-mini-mk3");
    CHECK (id ("Launchpad Mini MK3 LPMiniMK3 DAW") == "-" && id ("LPMiniMK3 MIDI") == "-");
    for (const auto* name : { "novation-launchpad-x", "novation-launchpad-mini-mk3" })
    {
        const auto p = lib.find (name);
        CHECK (p != nullptr && p->gridColumns == 8 && p->gridRows == 8 && ! p->rgb.write.empty());
    }
}

TEST (controller_launchpad_launches_clips_and_lights_pads)
{
    using namespace c190xl;
    using c190aw::Wire;
    using c190aw::feed;
    const auto lib = Library::builtIn();
    const auto profile = lib.find ("novation-launchpad-x");
    CHECK (profile != nullptr);
    if (profile == nullptr)
        return;

    GridSurface lynx;
    lynx.slots[{ 0, 0 }] = { SlotState::stopped, 0xFF0000 };  // red, stopped
    lynx.slots[{ 1, 0 }] = { SlotState::playing, 0x00FF00 };  // green, playing
    lynx.slots[{ 2, 0 }] = { SlotState::queued, 0x0000FF };   // blue, waiting to start
    lynx.slots[{ 3, 7 }] = { SlotState::recording, 0x00FF00 }; // records: red whatever its colour
    lynx.slots[{ 0, 8 }] = { SlotState::stopped, 0 };         // below the ring at first; no colour: light grey
    lynx.sceneColours[0] = 0xFFFF00;

    // the hub gives the group a ring of the profile's size
    Hub hub;
    Wire wire;
    hub.configure ({ { "Launchpad X LPX MIDI", profile } }, lynx, [&] (const std::string&, const std::uint8_t* b, std::size_t n) { wire.send() (b, n); });
    const auto rings = hub.rings();
    CHECK (rings.size() == 1 && rings[0].width == 8 && rings[0].height == 8 && rings[0].track == 0 && rings[0].scene == 0);
    CHECK (wire.messages.size() > 0 && wire.messages[0] == "F0 00 20 29 02 0C 0E 01 F7"); // Programmer mode first
    // the pads: stopped = a quarter of the colour, playing = full on the first half of the beat, waiting = blinking
    CHECK (wire.has ("F0 00 20 29 02 0C 03 03 51 20 00 00 F7"));
    CHECK (wire.has ("F0 00 20 29 02 0C 03 03 52 00 7F 00 F7"));
    CHECK (wire.has ("F0 00 20 29 02 0C 03 03 53 00 00 7F F7"));
    CHECK (wire.has ("F0 00 20 29 02 0C 03 03 0E 7F 00 00 F7")); // column 4, bottom row: recording
    CHECK (wire.has ("F0 00 20 29 02 0C 03 03 54 00 00 00 F7")); // an empty slot is dark
    // scene 1 holds a clip waiting to start: its button blinks in the scene's colour (lit now); scene 2 holds nothing: dark
    CHECK (wire.has ("F0 00 20 29 02 0C 03 03 59 7F 7F 00 F7") && wire.has ("F0 00 20 29 02 0C 03 03 4F 00 00 00 F7"));
    // the arrows: down and right can move, up and left cannot
    CHECK (wire.has ("B0 5B 00") && wire.has ("B0 5C 03") && wire.has ("B0 5D 00") && wire.has ("B0 5E 03"));
    CHECK (wire.has ("B0 5F 15") && wire.has ("B0 62 01")); // Clips layer lit green, Stop dark

    // later in the beat: playing dims, waiting goes dark; only what changed is sent
    lynx.beat = 0.8;
    wire.clear();
    hub.refresh (lynx, [&] (const std::string&, const std::uint8_t* b, std::size_t n) { wire.send() (b, n); });
    CHECK (wire.has ("F0 00 20 29 02 0C 03 03 52 00 39 00 F7") && wire.has ("F0 00 20 29 02 0C 03 03 53 00 00 00 F7"));
    CHECK (wire.count ("F0 00 20 29 02 0C 03 03 51 ") == 0);

    // pads launch the slot under them, and release it
    Session s (profile, 0);
    Shared shared;
    shared.ring.width = shared.ring.height = 8;
    CHECK (feed (s, lynx, shared, { 0x90, 81, 100 }) && lynx.called ("launch 0 0"));
    CHECK (feed (s, lynx, shared, { 0x80, 81, 0 }) && lynx.called ("release 0 0"));
    CHECK (feed (s, lynx, shared, { 0x90, 18, 100 }) && lynx.called ("launch 7 7"));
    CHECK (feed (s, lynx, shared, { 0xB0, 89, 127 }) && lynx.called ("scene 0") && feed (s, lynx, shared, { 0xB0, 19, 127 }) && lynx.called ("scene 7"));
    // the ring: down one scene, right as far as the grid goes (12 columns: 4)
    CHECK (feed (s, lynx, shared, { 0xB0, 92, 127 }) && shared.ring.scene == 1);
    for (int i = 0; i < 6; ++i)
        feed (s, lynx, shared, { 0xB0, 94, 127 });
    CHECK (shared.ring.track == 4);
    CHECK (feed (s, lynx, shared, { 0x90, 81, 100 }) && lynx.called ("launch 4 1"));
    CHECK (feed (s, lynx, shared, { 0xB0, 89, 127 }) && lynx.called ("scene 1"));
    // a grid smaller than the ring: it stays at the top left, and a pad past the grid does nothing
    lynx.columns = 3;
    lynx.calls.clear();
    CHECK (feed (s, lynx, shared, { 0x90, 85, 100 }) && lynx.calls.empty());
    CHECK (feed (s, lynx, shared, { 0x90, 82, 100 }) && lynx.called ("launch 1 1"));
    lynx.columns = 12;
    // Stop mode: any pad stops its column; Session brings the pads back
    CHECK (feed (s, lynx, shared, { 0xB0, 98, 127 }) && shared.layer == 1);
    CHECK (feed (s, lynx, shared, { 0x90, 33, 100 }) && lynx.called ("stop 6"));
    CHECK (feed (s, lynx, shared, { 0xB0, 95, 127 }) && shared.layer == 0);
    CHECK (feed (s, lynx, shared, { 0xB0, 97, 127 }) && lynx.called ("stop all"));
    // the logo LED's controller is taken and does nothing
    CHECK (feed (s, lynx, shared, { 0xB0, 99, 127 }));

    // closing: Live mode again
    wire.clear();
    hub.closeAll ([&] (const std::string&, const std::uint8_t* b, std::size_t n) { wire.send() (b, n); });
    CHECK (! wire.messages.empty() && wire.messages.back() == "F0 00 20 29 02 0C 0E 00 F7");
}

TEST (controller_grid_palette_lights_follow_the_state)
{
    using namespace c190xl;
    using c190aw::Wire;
    const auto parsed = parseProfile (R"([device]
name = Palette grid
grid = 2x1
[input]
note 0-1 ch 1 = clip.launch 1
[feedback]
clip.state 1 = note 0-1 ch 1 empty=0 stopped=1 playing=21 queued=23 recording=5
track.stop 1 = note 10-11 ch 1 on=5 off=0
clips.stop = note 12 ch 1 on=5 off=0
)", "palette");
    CHECK (parsed.ok());
    GridSurface lynx;
    lynx.columns = 2;
    lynx.slots[{ 0, 0 }] = { SlotState::playing, 0 };
    lynx.slots[{ 1, 0 }] = { SlotState::stopped, 0 };
    Shared shared;
    shared.ring.width = 2;
    shared.ring.height = 1;
    Wire wire;
    Session s (std::make_shared<const Profile> (parsed.profile), 0);
    s.open (lynx, shared, wire.send());
    CHECK (wire.has ("90 00 15") && wire.has ("90 01 01") && wire.has ("90 0A 05") && wire.has ("90 0B 00") && wire.has ("90 0C 05"));
    lynx.slots[{ 1, 0 }] = { SlotState::queued, 0 };
    lynx.beat = 0.1; // (the first half of an eighth: lit)
    wire.clear();
    s.refresh (lynx, shared, wire.send());
    CHECK (wire.has ("90 01 17") && wire.has ("90 0B 05"));
    lynx.beat = 0.3;
    wire.clear();
    s.refresh (lynx, shared, wire.send());
    CHECK (wire.has ("90 01 00"));
}
