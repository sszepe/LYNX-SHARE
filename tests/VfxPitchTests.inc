// Native Note FX V2: the note transpose, scale quantizer, and pitch map share
// the range limiter's real-time adapter, project state and note-lifetime rules.
// Included after VfxArpTests.inc, which supplies the small VFX event helpers.
#include "core/Vfx.h"

namespace vfxpitch
{
using namespace lynx::vfx;
using vfxarp::on;
using vfxarp::off;

void checkOne (Processor& p, int key, int expected)
{
    auto attack = on (key, 0, 0.63f);
    attack.voice.pan = 0.3f;
    attack.voice.cents = 12.5f;
    attack.voice.modX = 0.2f;
    attack.voice.modY = 0.75f;
    attack.voice.colour = 3;
    attack.id = inputId (key, 3);
    auto release = attack;
    release.type = Event::Type::off;
    release.offset = 9;
    release.voice.release = 0.81f;
    const Event events[] { attack, release };
    EventList out;
    Transport t;
    p.process (events, 2, 16, t, out);
    CHECK (out.size() == (expected < 0 ? 0 : 2));
    if (expected >= 0 && out.size() == 2)
    {
        CHECK (out[0].type == Event::Type::on && out[1].type == Event::Type::off);
        CHECK (out[0].voice.key == expected && out[1].voice.key == expected);
        CHECK (out[0].voice.colour == 3 && out[1].voice.colour == 3);
        CHECK (out[0].id == out[1].id && out[0].offset == 0 && out[1].offset == 9);
        CHECK (out[0].voice.velocity == attack.voice.velocity && out[0].voice.pan == attack.voice.pan);
        CHECK (out[0].voice.cents == attack.voice.cents && out[0].voice.modX == attack.voice.modX && out[0].voice.modY == attack.voice.modY);
        CHECK (out[1].voice.release == release.voice.release);
    }
    CHECK (! p.busy());
}

int referenceScale (int key, const ScaleQuantizerSettings& s)
{
    if (! s.enabled) return key;
    auto allowed = [&] (int k) { return k >= 0 && k <= 127 && ((s.mask >> ((k - s.root + 12) % 12)) & 1u) != 0; };
    if (allowed (key)) return key;
    if (s.block) return -1;
    // Search all legal output notes, independently of the production nearest-neighbour algorithm.
    int result = -1;
    int distance = 128;
    for (int k = 0; k < 128; ++k)
        if (allowed (k))
        {
            const auto d = std::abs (key - k);
            if (d < distance || (d == distance && s.preferHigher))
            {
                result = k;
                distance = d;
            }
        }
    return result;
}
} // namespace vfxpitch

TEST (vfx_pitch_v2_states_names_presets_and_legacy_range)
{
    using namespace lynx::vfx;
    CHECK (kindOfFlName ("Note Transpose") == Kind::noteTranspose);
    CHECK (kindOfFlName ("Scale Quantizer") == Kind::scaleQuantizer);
    CHECK (kindOfFlName ("Pitch Map") == Kind::pitchMap);
    CHECK ((int) Kind::noteRange == 10 && (int) Kind::noteTranspose == 11);
    CHECK (parseNoteTranspose (defaultState (Kind::noteTranspose)) == NoteTransposeSettings {});
    CHECK (parseScaleQuantizer (defaultState (Kind::scaleQuantizer)) == ScaleQuantizerSettings {});
    CHECK (parsePitchMap (defaultState (Kind::pitchMap)) == PitchMapSettings {});
    const NoteTransposeSettings tr { -25, false };
    const ScaleQuantizerSettings sq { 11, 0x05ad, true, true, false };
    PitchMapSettings pm;
    pm.root = 9;
    pm.enabled = false;
    pm.mask = 0x0b45;
    pm.offsets[0] = -24;
    pm.offsets[11] = 24;
    CHECK (parseNoteTranspose (writeNoteTranspose (tr)) == tr);
    CHECK (parseScaleQuantizer (writeScaleQuantizer (sq)) == sq);
    CHECK (parsePitchMap (writePitchMap (pm)) == pm);
    CHECK ((! parseNoteTranspose (writeNoteTranspose ({ 128, true }))));
    CHECK ((! parseScaleQuantizer (writeScaleQuantizer ({ 12, 0x0fff, false, false, true }))));
    CHECK ((! parseScaleQuantizer (writeScaleQuantizer ({ 0, 0, false, false, true }))));
    CHECK ((! parseScaleQuantizer (writeScaleQuantizer ({ 0, 0x1000, false, false, true }))));
    pm.offsets[3] = 25;
    CHECK (! parsePitchMap (writePitchMap (pm)));
    pm.offsets[3] = 0;
    for (const auto kind : { Kind::noteTranspose, Kind::scaleQuantizer, Kind::pitchMap, Kind::noteRange })
    {
        auto checkState = [kind] (const std::vector<std::uint8_t>& data) {
            switch (kind)
            {
                case Kind::noteTranspose: return parseNoteTranspose (data).has_value();
                case Kind::scaleQuantizer: return parseScaleQuantizer (data).has_value();
                case Kind::pitchMap: return parsePitchMap (data).has_value();
                case Kind::noteRange: return parseNoteRange (data).has_value();
                default: return false;
            }
        };
        auto bytes = defaultState (kind);
        CHECK (checkState (bytes));
        for (std::size_t n = 0; n < bytes.size(); ++n)
            CHECK (! checkState ({ bytes.begin(), bytes.begin() + (std::ptrdiff_t) n }));
        bytes.push_back (0);
        CHECK (! checkState (bytes));
        auto p = makeProcessor (kind, {});
        CHECK (p && p->kind() == kind);
        if (p) CHECK (! p->configure (bytes));
        const auto presets = builtInPresets (kind);
        CHECK (presets.size() >= 7);
        std::vector<std::string> names;
        for (const auto& preset : presets)
        {
            CHECK (checkState (preset.fl));
            CHECK (std::find (names.begin(), names.end(), preset.name) == names.end());
            names.push_back (preset.name);
        }
        State s { kind, 5, defaultState (kind), 0 };
        const auto back = readState (writeState (s));
        CHECK (back && back->kind == kind && back->port == 5 && back->fl == s.fl);
    }
}

TEST (vfx_pitch_v2_transpose_exhaustive_and_bypass)
{
    using namespace lynx::vfx;
    using namespace vfxpitch;
    for (int shift = -127; shift <= 127; ++shift)
    {
        auto p = makeProcessor (Kind::noteTranspose, writeNoteTranspose ({ shift, true }));
        for (int key = 0; key < 128; ++key)
        {
            const int shifted = key + shift;
            checkOne (*p, key, shifted >= 0 && shifted <= 127 ? shifted : -1);
        }
    }
    auto dry = makeProcessor (Kind::noteTranspose, writeNoteTranspose ({ 127, false }));
    for (int key = 0; key < 128; ++key) checkOne (*dry, key, key);
}

TEST (vfx_pitch_v2_scale_choices_roots_modes_and_ties)
{
    using namespace lynx::vfx;
    using namespace vfxpitch;
    const std::array<std::vector<int>, 16> expected {{
        {0,1,2,3,4,5,6,7,8,9,10,11}, {0,2,4,5,7,9,11}, {0,2,3,5,7,8,10},
        {0,2,3,5,7,8,11}, {0,2,3,5,7,9,11}, {0,2,3,5,7,9,10},
        {0,1,3,5,7,8,10}, {0,2,4,6,7,9,11}, {0,2,4,5,7,9,10},
        {0,1,3,5,6,8,10}, {0,2,4,7,9}, {0,3,5,7,10}, {0,3,5,6,7,10},
        {0,2,4,6,8,10}, {0,2,3,5,6,8,9,11}, {0,1,3,4,6,7,9,10}
    }};
    const auto& choices = scaleChoices();
    for (std::size_t i = 0; i < choices.size(); ++i)
    {
        int mask = 0;
        for (const auto semi : expected[i]) mask |= 1 << semi;
        CHECK ((int) choices[i].mask == mask);
        for (int root = 0; root < 12; ++root)
            for (const bool block : { false, true })
                for (const bool higher : { false, true })
                {
                    const ScaleQuantizerSettings s { root, choices[i].mask, block, higher, true };
                    auto p = makeProcessor (Kind::scaleQuantizer, writeScaleQuantizer (s));
                    for (int key = 0; key < 128; ++key)
                        checkOne (*p, key, referenceScale (key, s));
                }
    }
    auto single = makeProcessor (Kind::scaleQuantizer, writeScaleQuantizer ({ 11, 1, false, false, true }));
    checkOne (*single, 0, 11);
    checkOne (*single, 127, 119);
    auto dry = makeProcessor (Kind::scaleQuantizer, writeScaleQuantizer ({ 0, 1, true, false, false }));
    for (int key = 0; key < 128; ++key) checkOne (*dry, key, key);
}

TEST (vfx_pitch_v2_pitch_mapping_roots_offsets_and_disabled_notes)
{
    using namespace lynx::vfx;
    using namespace vfxpitch;
    for (int root = 0; root < 12; ++root)
    {
        PitchMapSettings s;
        s.root = root;
        s.mask = 0x0abd;
        for (int i = 0; i < 12; ++i)
            s.offsets[(std::size_t) i] = 4 * i - 24;
        auto p = makeProcessor (Kind::pitchMap, writePitchMap (s));
        for (int key = 0; key < 128; ++key)
        {
            const auto i = (key - root + 12) % 12;
            const auto mapped = key + s.offsets[(std::size_t) i];
            checkOne (*p, key, (s.mask & (1u << i)) != 0 && mapped >= 0 && mapped <= 127 ? mapped : -1);
        }
    }
    PitchMapSettings s;
    s.mask = 0;
    auto muted = makeProcessor (Kind::pitchMap, writePitchMap (s));
    checkOne (*muted, 60, -1);
    s.enabled = false;
    auto dry = makeProcessor (Kind::pitchMap, writePitchMap (s));
    checkOne (*dry, 60, 60);
}

TEST (vfx_pitch_v2_collisions_expressions_bypass_and_reconfiguration)
{
    using namespace lynx::vfx;
    using namespace vfxarp;
    auto p = makeProcessor (Kind::scaleQuantizer, writeScaleQuantizer ({ 0, 0x0ab5, false, false, true }));
    Transport t;
    EventList out;
    auto send = [&] (const Event& e) { p->process (&e, 1, 16, t, out); };
    auto a = on (60), b = on (61);
    send (a);
    send (b);
    CHECK (out.size() == 1 && out[0].voice.key == 60);
    const auto id = out[0].id;
    auto expression = b;
    expression.type = Event::Type::prop;
    expression.prop = Prop::modX;
    expression.value = 0.9f;
    send (expression);
    CHECK (out.size() == 1); // non-owner does not change the merged key
    send (off (60));
    CHECK (out.size() == 1);
    send (expression);
    CHECK (out.size() == 2 && out[1].type == Event::Type::prop && out[1].id == id && out[1].value == 0.9f);
    // Equivalent state edit (same effective mapping) does not release the voice.
    CHECK (p->configure (writeScaleQuantizer ({ 0, 0x0ab5, false, false, true })));
    p->process (nullptr, 0, 16, t, out);
    CHECK (out.size() == 2);
    // A real map change releases the old group, then swallows its later input release.
    CHECK (p->configure (writeScaleQuantizer ({ 0, 0x0ab5, false, false, false })));
    p->process (nullptr, 0, 16, t, out);
    CHECK (out.size() == 3 && out[2].type == Event::Type::off && out[2].id == id);
    send (off (61));
    CHECK (out.size() == 3 && ! p->busy());
    send (on (61));
    CHECK (out.size() == 4 && out[3].voice.key == 61);
    p->releaseAll (out);
    CHECK (out.size() == 5 && out[4].type == Event::Type::off && ! p->busy());
    out.clear();
    send (programEvent (15));
    CHECK (out.size() == 1 && out[0].type == Event::Type::program && out[0].value == 15);
}

TEST (vfx_pitch_v2_four_device_chain_and_voice_properties)
{
    using namespace lynx::vfx;
    using namespace vfxarp;
    std::array<std::unique_ptr<Processor>, 4> chain;
    chain[0] = makeProcessor (Kind::noteTranspose, writeNoteTranspose ({ 12, true }));
    chain[1] = makeProcessor (Kind::scaleQuantizer, writeScaleQuantizer ({ 0, 0x0ab5, false, false, true }));
    PitchMapSettings map;
    map.offsets[0] = 7;
    chain[2] = makeProcessor (Kind::pitchMap, writePitchMap (map));
    chain[3] = makeProcessor (Kind::noteRange, writeNoteRange ({ 60, 71, true }));
    auto note = on (61, 2, 0.71f);
    note.voice.colour = 5;
    note.id = inputId (61, 5);
    note.voice.cents = 23.0f;
    note.voice.modY = 0.83f;
    auto prop = note;
    prop.type = Event::Type::prop;
    prop.prop = Prop::pitch;
    prop.value = 41.0f;
    prop.offset = 4;
    auto release = note;
    release.type = Event::Type::off;
    release.offset = 8;
    const std::array<Event, 3> input { note, prop, release };
    Transport t;
    EventList a, b;
    for (const auto& e : input) a.add (e);
    for (auto& p : chain)
    {
        b.clear();
        p->process (&a[0], a.size(), 16, t, b);
        a = b;
        CHECK (! p->busy());
    }
    CHECK (a.size() == 3);
    if (a.size() == 3)
    {
        // C#4 -> C#5 -> C5 -> G5 -> G4: pitch range is last, so it constrains the result.
        for (int i = 0; i < 3; ++i)
            CHECK (a[i].voice.key == 67 && a[i].voice.colour == 5 && a[i].id == a[0].id);
        CHECK (a[0].type == Event::Type::on && a[0].voice.cents == note.voice.cents && a[0].voice.modY == note.voice.modY);
        CHECK (a[1].type == Event::Type::prop && a[1].prop == Prop::pitch && a[1].value == 41.0f);
        CHECK (a[2].type == Event::Type::off);
    }
}

TEST (vfx_pitch_v2_event_capacity_reserves_note_offs_after_map_change)
{
    using namespace lynx::vfx;
    using namespace vfxarp;
    auto p = makeProcessor (Kind::noteTranspose, writeNoteTranspose ({ 0, true }));
    Transport t;
    std::array<Event, 512> held;
    for (int i = 0; i < 512; ++i)
    {
        auto& e = held[(std::size_t) i];
        e = on (24 + i % 64);
        e.voice.colour = i / 64;
        e.id = inputId (e.voice.key, e.voice.colour);
    }
    EventList out;
    p->process (held.data(), (int) held.size(), 16, t, out);
    CHECK (out.size() == 512);
    CHECK (p->configure (writeNoteTranspose ({ 1, true })));
    std::array<Event, 1024> events;
    for (int i = 0; i < 512; ++i)
    {
        auto release = held[(std::size_t) i];
        release.type = Event::Type::off;
        events[(std::size_t) i] = release;
        events[(std::size_t) (i + 512)] = held[(std::size_t) i];
    }
    out.clear();
    p->process (events.data(), (int) events.size(), 16, t, out);
    CHECK (out.size() >= 512 && out.size() < EventList::capacity);
    std::array<int, 2049> sounding {};
    int attacks = 0;
    for (int i = 0; i < out.size(); ++i)
    {
        const auto& e = out[i];
        if (i < 512)
            CHECK (e.type == Event::Type::off);
        else
        {
            CHECK (e.type == Event::Type::on && e.id > 0 && e.id <= 2048);
            if (e.id > 0 && e.id <= 2048) ++sounding[(std::size_t) e.id];
            ++attacks;
        }
    }
    out.clear();
    p->process (events.data(), 512, 16, t, out);
    CHECK (out.size() == attacks && ! p->busy());
    for (int i = 0; i < out.size(); ++i)
    {
        const auto& e = out[i];
        CHECK (e.type == Event::Type::off && e.id > 0 && e.id <= 2048);
        if (e.id > 0 && e.id <= 2048) --sounding[(std::size_t) e.id];
    }
    CHECK (std::all_of (sounding.begin(), sounding.end(), [] (int n) { return n == 0; }));
}
