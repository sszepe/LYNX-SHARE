// The Behringer B-Control profiles (resources/controllers/behringer-*.lynxctl) and the "button=latch" option they use.
// No hardware: the tests feed the control changes factory preset 1 sends and check LYNX's side and the bytes sent back.
// (FakeSurface, Wire and feed are in Controller190awTests.inc.)

TEST (controller_behringer_latch_buttons_take_every_message_as_a_press)
{
    using namespace c190aw;
    const auto parsed = parseProfile (R"([device]
name = Latch test
[input]
cc 65 ch 1 = mixer.mute button=latch
cc 66 ch 1 = mixer.mute 2
cc 67 ch 1 = mixer.solo 3 button=momentary
)", "latch");
    CHECK (parsed.ok());
    CHECK (parsed.profile.bindings.size() == 3 && parsed.profile.bindings[0].latch && ! parsed.profile.bindings[1].latch
           && ! parsed.profile.bindings[2].latch);
    CHECK (! parseProfile ("[device]\nname = Bad\n[input]\ncc 1 = mixer.mute button=sticky\n", "bad").ok());

    FakeSurface lynx;
    Shared shared;
    Session s (std::make_shared<const Profile> (parsed.profile), 0);
    // latching: 127 then 0 on alternate presses, each one toggles
    CHECK (feed (s, lynx, shared, { 0xB0, 65, 127 }) && lynx.tracks[1].mute);
    CHECK (feed (s, lynx, shared, { 0xB0, 65, 0 }) && ! lynx.tracks[1].mute);
    CHECK (feed (s, lynx, shared, { 0xB0, 65, 127 }) && lynx.tracks[1].mute);
    // momentary (the default): the release does nothing
    CHECK (feed (s, lynx, shared, { 0xB0, 66, 127 }) && lynx.tracks[2].mute && feed (s, lynx, shared, { 0xB0, 66, 0 }) && lynx.tracks[2].mute);
    CHECK (feed (s, lynx, shared, { 0xB0, 67, 127 }) && lynx.tracks[3].solo && feed (s, lynx, shared, { 0xB0, 67, 0 }) && lynx.tracks[3].solo);
}

TEST (controller_behringer_profiles_detect_and_drive_lynx)
{
    using namespace c190aw;
    const auto lib = Library::builtIn();
    auto id = [&] (const char* port) {
        const auto p = lib.detect (port);
        return p != nullptr ? p->id : std::string ("-");
    };
    CHECK (id ("BCR2000") == "behringer-bcr2000" && id ("BCR2000 Port 1") == "behringer-bcr2000" && id ("BCR2000 MIDI 1") == "behringer-bcr2000");
    CHECK (id ("BCF2000") == "behringer-bcf2000" && id ("BCF2000 Port 1") == "behringer-bcf2000");
    // the Mackie Control mode has the same port name: chosen by hand only
    CHECK (lib.find ("behringer-bcf2000-mcu") != nullptr && lib.find ("behringer-bcf2000-mcu")->match.empty()
           && lib.resolve ("behringer-bcf2000-mcu", "BCF2000") == lib.find ("behringer-bcf2000-mcu"));

    // BCR2000: encoder rows, push encoders, latching buttons, button box, LED rings
    {
        FakeSurface lynx (20, 4, 40);
        Shared shared;
        Wire wire;
        Session s (lib.find ("behringer-bcr2000"), 0);
        s.open (lynx, shared, wire.send());
        CHECK (wire.has ("B0 51 66") && wire.has ("B0 59 40") && wire.has ("B0 61 66") && wire.has ("B0 01 20") && wire.has ("B0 20 20")
               && wire.has ("B0 41 00") && wire.has ("B0 49 00"));
        // the rings showed LYNX's values, so an endless encoder starts where LYNX is: no soft takeover wait
        CHECK (feed (s, lynx, shared, { 0xB0, 81, 102 }) && feed (s, lynx, shared, { 0xB0, 81, 110 }) && std::abs (lynx.tracks[1].volume - 110.0f / 127.0f) < 1e-5f);
        CHECK (feed (s, lynx, shared, { 0xB0, 96, 64 }) && feed (s, lynx, shared, { 0xB0, 96, 80 }) && std::abs (lynx.tracks[8].pan - 80.0f / 127.0f) < 1e-5f);
        CHECK (feed (s, lynx, shared, { 0xB0, 97, 102 }) && feed (s, lynx, shared, { 0xB0, 97, 90 }) && lynx.did ("channel volume 0 0.709"));
        // push encoder group 4, last knob: parameter 32
        CHECK (feed (s, lynx, shared, { 0xB0, 32, 32 }) && feed (s, lynx, shared, { 0xB0, 32, 40 }) && std::abs (lynx.params[31] - 40.0f / 127.0f) < 1e-5f);
        // mute toggles on each message of the latching button; solo too
        CHECK (feed (s, lynx, shared, { 0xB0, 67, 127 }) && lynx.tracks[3].mute && feed (s, lynx, shared, { 0xB0, 67, 0 }) && ! lynx.tracks[3].mute);
        CHECK (feed (s, lynx, shared, { 0xB0, 80, 127 }) && lynx.tracks[8].solo);
        wire.clear();
        s.refresh (lynx, shared, wire.send());
        CHECK (wire.has ("B0 50 7F") && wire.count ("B0 43") == 0); // (mute 3 went on and off again: nothing changed for its LED)
        // button box: bank right / left, next / previous channel
        CHECK (feed (s, lynx, shared, { 0xB0, 106, 127 }) && shared.mixerBank == 8 && feed (s, lynx, shared, { 0xB0, 105, 0 }) && shared.mixerBank == 0);
        CHECK (feed (s, lynx, shared, { 0xB0, 108, 127 }) && lynx.selected == 1 && feed (s, lynx, shared, { 0xB0, 107, 0 }) && lynx.selected == 0);
        // the encoder push buttons are left for links made by hand
        CHECK (! feed (s, lynx, shared, { 0xB0, 33, 127 }) && ! feed (s, lynx, shared, { 0xB0, 64, 127 }));
    }

    // BCF2000: motor faders without soft takeover, the four encoder groups, transport in the button box
    {
        FakeSurface lynx (20, 4, 40);
        Shared shared;
        Wire wire;
        Session s (lib.find ("behringer-bcf2000"), 0);
        s.open (lynx, shared, wire.send());
        CHECK (wire.has ("B0 51 66") && wire.has ("B0 01 40") && wire.has ("B0 09 20") && wire.has ("B0 19 66") && wire.has ("B0 5B 00"));
        CHECK (feed (s, lynx, shared, { 0xB0, 88, 0 }) && lynx.tracks[8].volume == 0.0f); // far from LYNX's 0.8, taken at once
        CHECK (feed (s, lynx, shared, { 0xB0, 1, 64 }) && feed (s, lynx, shared, { 0xB0, 1, 0 }) && lynx.tracks[1].pan == 0.0f);
        CHECK (feed (s, lynx, shared, { 0xB0, 24, 32 }) && feed (s, lynx, shared, { 0xB0, 24, 127 }) && lynx.params[15] == 1.0f);
        CHECK (feed (s, lynx, shared, { 0xB0, 25, 102 }) && feed (s, lynx, shared, { 0xB0, 25, 50 }) && lynx.did ("channel volume 0 0.394"));
        CHECK (feed (s, lynx, shared, { 0xB0, 65, 127 }) && lynx.tracks[1].mute);
        CHECK (feed (s, lynx, shared, { 0xB0, 91, 127 }) && lynx.playing && feed (s, lynx, shared, { 0xB0, 91, 0 }) && ! lynx.playing);
        CHECK (feed (s, lynx, shared, { 0xB0, 91, 127 }) && lynx.playing && feed (s, lynx, shared, { 0xB0, 92, 0 }) && ! lynx.playing);
        CHECK (feed (s, lynx, shared, { 0xB0, 90, 0 }) && shared.mixerBank == 8 && feed (s, lynx, shared, { 0xB0, 89, 127 }) && shared.mixerBank == 0);
        // LYNX moves a fader: the motor follows
        lynx.tracks[2].volume = 0.5f;
        wire.clear();
        s.refresh (lynx, shared, wire.send());
        CHECK (wire.has ("B0 52 40") && wire.has ("B0 41 7F"));
    }
}
