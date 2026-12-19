// V7: dynamic project key quantization and non-destructive chain recall.
#include "core/NoteFxChain.h"
#include "core/NoteFxDashboard.h"

TEST (NativeV7ScaleFollowStateAndDashboard)
{
    using namespace lynx::vfx;
    auto s = ScaleQuantizerSettings { 3, 0x05ad, true, true, false };
    const auto legacy = writeScaleQuantizer (s);
    CHECK (legacy[4] == 1 && parseScaleQuantizer (legacy) == s);
    s.followProjectKey = true;
    const auto extended = writeScaleQuantizer (s);
    CHECK (extended[4] == 2 && extended.size() == legacy.size() + 4);
    CHECK (parseScaleQuantizer (extended) == s);
    for (std::size_t n = 0; n < extended.size(); ++n)
        CHECK (! parseScaleQuantizer ({ extended.begin(), extended.begin() + (std::ptrdiff_t) n }));
    auto bad = extended; bad[legacy.size()] = 2;
    CHECK (! parseScaleQuantizer (bad));
    bad = extended; bad.push_back (0);
    CHECK (! parseScaleQuantizer (bad));
    bad = extended; bad[4] = 3;
    CHECK (! parseScaleQuantizer (bad));

    State state { Kind::scaleQuantizer, 6, legacy, 123 };
    namespace pf = lynx::vfx::performance;
    CHECK (pf::parameter (state.kind, pf::followProjectKey)->toggle);
    CHECK (pf::value (state, pf::followProjectKey) == 0.0f);
    CHECK (pf::set (state, pf::followProjectKey, 1));
    CHECK (state.fl == extended && state.port == 6 && state.tag == 123);
    CHECK (pf::set (state, pf::followProjectKey, 0));
    CHECK (state.fl == legacy);
    CHECK (! pf::macroAllowed (pf::followProjectKey));
}

TEST (NativeV7ScaleFollowExhaustiveFallbackAndTie)
{
    using namespace lynx::vfx;
    using namespace vfxpitch;
    for (bool higher : { false, true })
        for (bool block : { false, true })
            for (bool enabled : { false, true })
                for (ProjectScale project : { ProjectScale { 0, 0x0ab5 }, { 9, 0x05ad }, { 11, 0x0080 },
                                               { 3, 0x0bb5 }, { 0, 0 }, { 12, 0x0ab5 }, { 0, 0x1000 } })
                {
                    ScaleQuantizerSettings s { 5, 0x04a9, block, higher, enabled, true };
                    auto p = makeProcessor (Kind::scaleQuantizer, writeScaleQuantizer (s));
                    auto expected = s;
                    if (project.valid()) { expected.root = project.root; expected.mask = project.mask; }
                    Transport t; t.projectScale = project;
                    for (int key = 0; key < 128; ++key)
                    {
                        Event events[] { on (key), off (key, 7) };
                        EventList out;
                        p->process (events, 2, 16, t, out);
                        const int mapped = referenceScale (key, expected);
                        CHECK (out.size() == (mapped < 0 ? 0 : 2));
                        if (mapped >= 0)
                            CHECK (out[0].voice.key == mapped && out[1].voice.key == mapped && out[0].id == out[1].id);
                        CHECK (! p->busy());
                    }
                }
}

TEST (NativeV7QuantizerKeepsHeldNotesAndExpressionAcrossKeyChanges)
{
    using namespace lynx::vfx;
    using namespace vfxpitch;
    ScaleQuantizerSettings s; s.followProjectKey = true;
    auto p = makeProcessor (Kind::scaleQuantizer, writeScaleQuantizer (s));
    Transport t; t.projectScale = { 0, 1 }; // C only
    auto a = on (61); auto b = on (62);
    EventList out;
    p->process (&a, 1, 16, t, out);
    CHECK (out.size() == 1 && out[0].voice.key == 60);
    const int oldId = out[0].id;
    t.projectScale = { 2, 1 }; // D only
    out.clear();
    auto prop = a; prop.type = Event::Type::prop; prop.prop = Prop::pitch; prop.value = 25.0f;
    Event events[] { prop, b };
    p->process (events, 2, 16, t, out);
    CHECK (out.size() == 2 && out[0].type == Event::Type::prop && out[0].id == oldId && out[0].voice.key == 60);
    CHECK (out[1].type == Event::Type::on && out[1].voice.key == 62);
    // Fallback changes future attacks, not previous releases.
    t.projectScale = {};
    out.clear();
    Event offs[] { off (61), off (62, 1) };
    p->process (offs, 2, 16, t, out);
    CHECK (out.size() == 2 && out[0].voice.key == 60 && out[0].id == oldId && out[1].voice.key == 62 && ! p->busy());
}

TEST (NativeV7QuantizerCollisionAndFollowSwitch)
{
    using namespace lynx::vfx;
    using namespace vfxpitch;
    ScaleQuantizerSettings s; s.followProjectKey = true;
    auto p = makeProcessor (Kind::scaleQuantizer, writeScaleQuantizer (s));
    Transport t; t.projectScale = { 0, 1 };
    EventList out;
    auto a = on (61), b = on (60);
    p->process (&a, 1, 16, t, out);
    t.projectScale = { 0, 0x0ab5 };
    out.clear(); p->process (&b, 1, 16, t, out);
    CHECK (out.size() == 0); // both held inputs map to C
    auto ao = off (61);
    out.clear(); p->process (&ao, 1, 16, t, out);
    CHECK (out.size() == 0);
    s.followProjectKey = false;
    CHECK (p->configure (writeScaleQuantizer (s)));
    out.clear(); p->process (nullptr, 0, 16, t, out);
    CHECK (out.size() == 1 && out[0].type == Event::Type::off && out[0].voice.key == 60);
    auto bo = off (60);
    out.clear(); p->process (&bo, 1, 16, t, out);
    CHECK (out.size() == 0 && ! p->busy());
    out.clear(); p->process (&a, 1, 16, t, out);
    CHECK (out.size() == 1 && out[0].voice.key == 61);
    p->requestReleaseAll();
    out.clear(); p->process (nullptr, 0, 16, t, out);
    CHECK (out.size() == 1 && out[0].type == Event::Type::off && ! p->busy());
}

TEST (NativeV7RecallPreservesStructureAndDashboardAddresses)
{
    using namespace lynx;
    namespace nf = dashboard::noteFx;
    using namespace notefxchain;
    Song song;
    ChannelDef channel; channel.name = "Bass"; channel.instrument = InstrumentKind::patcher;
    channel.patcher = rack::makeRack (RackDoc::Kind::instrument);
    PatchNode inst; inst.generator = true; inst.channel.instrument = InstrumentKind::synth;
    CHECK (rack::addDevice (channel.patcher, 0, inst) >= 0);
    PatchNode audio; audio.effect.kind = EffectKind::delay; audio.effect.mix = 0.35f;
    CHECK (rack::addDevice (channel.patcher, 0, audio) >= 0);
    const auto presets = builtIns();
    const auto& first = presets[5].devices;
    const auto& second = presets[6].devices;
    CHECK (append (channel.patcher, 0, first));
    // A second rack chain must not be changed by recall.
    const auto other = rack::addChain (channel.patcher, "Other");
    CHECK (other >= 0 && append (channel.patcher, other, presets[0].devices));
    song.channels.push_back (std::move (channel));
    auto& doc = song.channels[0].patcher;
    const auto order = rack::devices (*rack::rackOf (doc), 0);
    CHECK (order.size() == first.size() + 2);
    auto& device = doc.nodes[(std::size_t) order[0]].channel;
    auto state = vfx::readState (device.pluginState);
    state->port = 5; state->tag = 22;
    device.pluginState = vfx::writeState (*state);
    const auto address = nf::address (song, 0, order[0], vfx::performance::enabled);
    const auto keyPin = nf::address (song, 0, order[1], vfx::performance::followProjectKey);
    CHECK (address && keyPin);
    CHECK (song.performanceDashboard.add (address->pin, 0));
    CHECK (song.performanceDashboard.add (keyPin->pin, 0));
    const auto layout = song.performanceDashboard;
    const auto before = doc;
    CHECK (compatible (doc, 0, second));
    CHECK (recall (doc, 0, second) && capture (doc, 0) == second);
    CHECK (nf::resolve (song, address->pin) == address && nf::resolve (song, keyPin->pin) == keyPin);
    CHECK (song.performanceDashboard == layout);
    CHECK (doc.nodes.size() == before.nodes.size());
    CHECK (rack::devices (*rack::rackOf (doc), 0) == order);
    const auto restoredState = vfx::readState (doc.nodes[(std::size_t) order[0]].channel.pluginState);
    CHECK (restoredState && restoredState->port == 5 && restoredState->tag == 22);
    auto stripped = doc;
    for (std::size_t i = 0; i < doc.nodes.size(); ++i)
    {
        CHECK (doc.nodes[i].channel.instance.id == before.nodes[i].channel.instance.id);
        CHECK (doc.nodes[i].effect.instance.id == before.nodes[i].effect.instance.id);
        if (std::find (order.begin(), order.end(), (int) i) != order.end()
            && doc.nodes[i].generator && doc.nodes[i].channel.instrument == InstrumentKind::vfx)
            stripped.nodes[i].channel.pluginState = before.nodes[i].channel.pluginState;
    }
    CHECK (stripped == before);
    CHECK (recall (doc, 0, second)); // idempotent
    auto disabled = second;
    auto q = vfx::parseScaleQuantizer (disabled[1].bytes);
    CHECK (q && q->followProjectKey);
    q->enabled = false;
    disabled[1].bytes = vfx::writeScaleQuantizer (*q);
    CHECK (recall (doc, 0, disabled) && capture (doc, 0) == disabled);
    CHECK (nf::resolve (song, keyPin->pin) == keyPin);
    CHECK (recall (doc, 0, first) && doc == before);
}

TEST (NativeV7RecallRejectsMismatchAndMalformedWithoutMutation)
{
    using namespace lynx;
    using namespace notefxchain;
    auto doc = rack::makeRack (RackDoc::Kind::midiEffect);
    const auto presets = builtIns();
    auto intended = presets[5].devices;
    CHECK (append (doc, 0, intended));
    const auto before = doc;
    auto changed = intended;
    std::swap (changed[0], changed[1]);
    CHECK (! compatible (doc, 0, changed) && ! recall (doc, 0, changed) && doc == before);
    changed = intended; changed.pop_back();
    CHECK (! recall (doc, 0, changed) && doc == before);
    changed = intended; changed.back().bytes.pop_back();
    CHECK (! recall (doc, 0, changed) && doc == before);
    CHECK (! recall (doc, 42, intended) && doc == before);
    CHECK (read (write (intended)) == intended);
    auto& nodes = rack::rackOf (doc)->chains[0].nodes;
    nodes.push_back (nodes.front());
    const auto malformed = doc;
    CHECK (! capture (doc, 0) && ! recall (doc, 0, intended) && doc == malformed);
}
