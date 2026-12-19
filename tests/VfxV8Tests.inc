// V8: MIDI modulation, source-aware scale and continuous macro easing.
#include "core/NoteFxKeyContext.h"
#include "core/PerformanceMacroSlew.h"

namespace vfxv8
{
using namespace lynx::vfx;
int ccValue (const Event& e) { return (int) std::lround (e.value * 127.0f); }
int lastCc (const EventList& out, int initial = -1)
{
    for (int i = 0; i < out.size(); ++i)
        if (out[i].type == Event::Type::control) initial = ccValue (out[i]);
    return initial;
}
}

TEST (V8ModulationStateAndParameters)
{
    using namespace lynx::vfx;
    namespace pf = lynx::vfx::performance;
    for (auto k : { Kind::midiLfo, Kind::midiEnvelope, Kind::midiRandom, Kind::midiSteps, Kind::midiCcMap })
    {
        const auto defaults = defaultState (k);
        CHECK (parseModulation (k, defaults) == defaultModulation (k));
        CHECK (kindOfFlName (flName (k)) == k);
        CHECK (isNativeNoteEffect (k));
        for (std::size_t n = 0; n < defaults.size(); ++n)
            CHECK (! parseModulation (k, { defaults.begin(), defaults.begin() + (std::ptrdiff_t) n }));
        auto bad = defaults; bad.push_back (0);
        CHECK (! parseModulation (k, bad));
        auto s = defaultModulation (k); s.minimum = 127; s.maximum = 0; s.cc = 11;
        CHECK (parseModulation (k, writeModulation (k, s)) == s);
        s.cc = 120; CHECK (! parseModulation (k, writeModulation (k, s)));
        State state { k, 0, defaults, 321 };
        CHECK (pf::set (state, pf::modMin, 0.5f));
        CHECK (parseModulation (k, state.fl)->minimum == 64 && state.tag == 321);
    }
}
TEST (V8LfoSongPositionAndFreeClock)
{
    using namespace vfxv8;
    auto s = defaultModulation (Kind::midiLfo);
    s.wave = ModulationSettings::triangle; s.channel = 5; s.cc = 11;
    auto p = makeProcessor (Kind::midiLfo, writeModulation (Kind::midiLfo, s));
    Transport t; t.sampleRate = 48000; t.bpm = 120; t.playing = true;
    const auto period = arpRateBeats (s.division) * 960.0;
    for (auto [phase, expected] : std::initializer_list<std::pair<double,int>> { {0,0}, {.25,64}, {.5,127}, {.75,64}, {1,0} })
    {
        p->requestReleaseAll(); t.ticks = phase * period;
        EventList out; p->process (nullptr,0,1,t,out);
        CHECK (out.size() == 1 && out[0].voice.key == 11 && out[0].voice.colour == 5);
        CHECK (std::abs (ccValue (out[0]) - expected) <= 1);
    }
    s.sync = false; s.rateMilliHz = 1000;
    p = makeProcessor (Kind::midiLfo, writeModulation (Kind::midiLfo, s));
    t.playing = false; t.sampleRate = 1000;
    EventList out; p->process (nullptr, 0, 501, t, out);
    CHECK (lastCc (out) >= 125);
    CHECK (out.size() <= 85); // bounded update rate, not CC for every sample
}
TEST (V8StepAndRandomClock)
{
    using namespace vfxv8;
    Transport t; t.playing = true;
    auto s = defaultModulation (Kind::midiSteps); s.steps[0] = 4; s.steps[1] = 103; s.stepCount = 2;
    auto p = makeProcessor (Kind::midiSteps, writeModulation (Kind::midiSteps, s));
    const auto period = arpRateBeats (s.division) * 960.0;
    for (int i : { 0,1,2,7,-1 })
    {
        p->requestReleaseAll(); t.ticks = (i + .1) * period;
        EventList out; p->process (nullptr, 0, 1, t, out);
        CHECK (lastCc (out) == ((i % 2 == 0) ? 4 : 103));
    }
    s = defaultModulation (Kind::midiRandom);
    auto a = makeProcessor (Kind::midiRandom, writeModulation (Kind::midiRandom,s));
    auto b = makeProcessor (Kind::midiRandom, writeModulation (Kind::midiRandom,s));
    int first = -1; bool changed = false;
    for (int i = 0; i < 12; ++i)
    {
        a->requestReleaseAll(); b->requestReleaseAll(); t.ticks = (i+.2)*arpRateBeats(s.division)*960;
        EventList x,y; a->process(nullptr,0,1,t,x); b->process(nullptr,0,1,t,y);
        CHECK (lastCc(x) == lastCc(y) && x.size() == 1);
        if (i == 0) first = lastCc(x); else changed |= first != lastCc(x);
    }
    CHECK (changed);
}
TEST (V8EnvelopeOverlapAndRelease)
{
    using namespace vfxv8;
    using namespace vfxpitch;
    auto s = defaultModulation (Kind::midiEnvelope);
    s.attackMs = 10; s.decayMs = 0; s.sustain = 100; s.releaseMs = 20;
    auto p = makeProcessor (Kind::midiEnvelope, writeModulation (Kind::midiEnvelope,s));
    Transport t; t.sampleRate = 1000;
    auto a = on(60), b = on(62);
    EventList out; Event attacks[] {a,b};
    p->process(attacks,2,40,t,out);
    CHECK (lastCc(out) == 100 && p->busy());
    auto ao = off(60); out.clear(); p->process(&ao,1,40,t,out);
    CHECK (lastCc(out,100) == 100 && p->busy());
    auto bo = off(62); out.clear(); p->process(&bo,1,60,t,out);
    CHECK (lastCc(out) == 0 && !p->busy());
    out.clear(); p->process(&a,1,40,t,out);
    p->requestReleaseAll(); out.clear(); p->process(nullptr,0,40,t,out);
    CHECK (lastCc(out) == 0 && !p->busy());
}
TEST (V8CCMapAndNativePassthrough)
{
    using namespace vfxv8;
    using namespace vfxpitch;
    auto s = defaultModulation (Kind::midiCcMap);
    s.sourceCc = 0; s.cc = 11; s.channel = 2; s.minimum = 127; s.maximum = 0; s.passSource = true;
    auto p = makeProcessor (Kind::midiCcMap, writeModulation (Kind::midiCcMap,s));
    Event events[] { controlEvent(0,6,0.25f,3), controlEvent(7,6,0.9f,4), on(60,5) };
    Transport t; EventList out;
    p->process(events,3,16,t,out);
    CHECK (out.size() == 4 && out[0].voice.key == 0 && out[0].voice.colour == 6);
    CHECK (out[1].voice.key == 11 && out[1].voice.colour == 2 && ccValue(out[1]) == 95 && out[1].offset == 3);
    CHECK (out[2].voice.key == 7 && out[3].type == Event::Type::on);
    for (auto k : insertableKinds)
    {
        if (!isNativeNoteEffect(k) || isNativeModulationEffect(k)) continue;
        auto fx = makeProcessor(k,defaultState(k)); CHECK (fx != nullptr);
        auto cc=controlEvent(10,4,.5f,7);
        out.clear(); fx->process(&cc,1,16,t,out);
        bool found=false;
        for(int i=0;i<out.size();++i)
            found |= out[i].type==Event::Type::control && out[i].voice.key==10 && out[i].voice.colour==4 && out[i].offset==7;
        CHECK(found);
    }
}
TEST (V8PerSourceScaleAndMacroSlew)
{
    using namespace vfxv8;
    using namespace vfxpitch;
    ScaleQuantizerSettings s; s.followProjectKey = true;
    auto p = makeProcessor (Kind::scaleQuantizer, writeScaleQuantizer(s));
    Transport t; t.projectScale = {7,1};
    auto a=on(61), b=on(61); b.id += 100000;
    a.voice.sourceScaleRoot=0; a.voice.sourceScaleMask=1;
    b.voice.sourceScaleRoot=2; b.voice.sourceScaleMask=1;
    Event events[]{a,b}; EventList out; p->process(events,2,16,t,out);
    CHECK(out.size()==2 && out[0].voice.key==60 && out[1].voice.key==62);
    a.type=Event::Type::off; b.type=Event::Type::off; Event offs[]{a,b};
    out.clear(); p->process(offs,2,16,t,out); CHECK(out.size()==2 && !p->busy());
    using lynx::dashboard::macroSlewValue;
    CHECK(macroSlewValue(0,1,0,250)==0);
    CHECK(macroSlewValue(0,1,125,250)==.5f);
    CHECK(macroSlewValue(1,0,500,250)==0);
    CHECK(macroSlewValue(.2f,.8f,10,0)==.8f);
    CHECK(macroSlewValue(0,1,62.5,250)<.25f);
}
TEST (V8TimelineAndClipScalePrecedence)
{
    using namespace lynx;
    Song song;
    song.scaleHighlight.root = 0; song.scaleHighlight.scale = 0;
    const auto project = projectkey::noteFxScale (song);
    CHECK (project.valid() && project.root == 0);
    Marker timeline; timeline.action = Marker::keyScale; timeline.tick = 960; timeline.keyRoot = 5; timeline.keyFlScale = 0;
    song.markers().push_back (timeline);
    CHECK (notefxkey::timeline (song,959) == project);
    CHECK (notefxkey::timeline (song,960).root == 5);
    Pattern pattern; Clip clip;
    CHECK (notefxkey::clip (song,clip,pattern,0,960).root == 5);
    song.clipGrid.emplace();
    song.clipGrid->slots.emplace_back();
    auto& slot = song.clipGrid->slots.back(); clip.gridSlot = 0;
    slot.ownScale = true; slot.scaleOn = true; slot.scaleRoot = 9; slot.scaleIndex = 0;
    CHECK (notefxkey::clip (song,clip,pattern,0,960).root == 9);
    slot.scaleOn = false;
    CHECK (! notefxkey::clip (song,clip,pattern,0,960).valid());
    Marker local = timeline; local.tick = 480; local.keyRoot = 2;
    pattern.markers.push_back (local);
    CHECK (notefxkey::pattern (pattern,479).root == -1);
    CHECK (notefxkey::clip (song,clip,pattern,480,1000).root == 2);
    local.tick = 960; local.keyFlScale = keyregions::defaultScale; pattern.markers.push_back (local);
    CHECK (! notefxkey::clip (song,clip,pattern,960,1920).valid());
    slot.scaleOn = true;
    CHECK (notefxkey::clip (song,clip,pattern,960,1920).root == 9);
}
