#include "core/Patcher.h"
#include "core/Rack.h"
#include "core/NoteFxChain.h"
#include "core/NoteFxPerformance.h"
#include "core/PerformanceDashboardState.h"
#include <limits>

namespace vfxv10
{
using namespace lynx;
using namespace lynx::vfx;
bool close (float a, float b) { return std::abs (a-b) < .00002f; }
MatrixSettings dual()
{
    auto s = defaultMatrix();
    auto& r = s.routes[0];
    r.secondEnabled = true; r.secondCc = 11; r.secondChannel = 3;
    r.base = 25; r.depth = 50; r.secondDepth = -25; r.secondBipolar = true;
    r.curve = { 0, 0, 25, 75, 100 };
    r.secondCurve = { 100, 75, 50, 25, 0 };
    return s;
}
PatchNode matrixNode()
{
    PatchNode n; n.generator = true;
    vfx::makeChannel (n.channel, Kind::modulationMatrix);
    auto st = readState (n.channel.pluginState).value(); st.fl = writeMatrix (dual());
    n.channel.pluginState = writeState (st);
    return n;
}
PatchNode pluginNode()
{
    PatchNode n; n.generator = true; n.channel.instrument = InstrumentKind::plugin;
    return n;
}
std::vector<PatchWire> links (const PatcherDoc& d)
{
    std::vector<PatchWire> w;
    for (const auto& c : d.wires) if (rack::validMatrixLink (d, c)) w.push_back (c);
    return w;
}
PatchWire link (int from, int to, int param = 3)
{
    PatchWire w; w.kind = PatchWire::Kind::control; w.from = from; w.to = to; w.toPort = param;
    return w;
}
}

TEST (V10MatrixV1CompatibilityAndStrictV2State)
{
    using namespace vfxv10;
    auto old = defaultMatrix();
    auto v1 = writeMatrix (old);
    CHECK (v1.size() == 336 && v1[4] == 1 && parseMatrix (v1) == old);
    CHECK (writeMatrix (*parseMatrix (v1)) == v1);
    auto s = dual();
    CHECK (captureMatrixScene (s, 0));
    s.routes[7].depth = -100; s.routes[7].secondDepth = 100;
    CHECK (captureMatrixScene (s, 1) && setMatrixMorphEnabled (s, true));
    s.morphPosition = 999;
    auto v2 = writeMatrix (s);
    CHECK (v2[4] == 2 && parseMatrix (v2) == s);
    for (std::size_t n = 0; n < v2.size(); ++n)
        CHECK (! parseMatrix ({ v2.begin(), v2.begin() + (std::ptrdiff_t) n }));
    auto bad = v2; bad.push_back (0); CHECK (! parseMatrix (bad));
    bad = v2; bad[336] = 2; CHECK (! parseMatrix (bad));
    auto invalid = s; invalid.routes[0].curve[4] = 101; CHECK (! parseMatrix (writeMatrix (invalid)));
    invalid = s; invalid.routes[0].secondChannel = 17; CHECK (! parseMatrix (writeMatrix (invalid)));
    invalid = s; invalid.scenes[1].captured = false; CHECK (! parseMatrix (writeMatrix (invalid)));
    invalid = s; invalid.scenes[0].levels[7].depth = 101; CHECK (! parseMatrix (writeMatrix (invalid)));
    invalid = s; invalid.morphPosition = 1001; CHECK (! parseMatrix (writeMatrix (invalid)));
    CHECK (notefxchain::valid (notefxchain::Device { Kind::modulationMatrix, v2 }));
}

TEST (V10MatrixTwoSourcesAndIndependentCurves)
{
    using namespace vfxv10;
    auto s = dual();
    const auto& r = s.routes[0];
    CHECK (close (matrixShape (r.curve, .375f), .125f));
    CHECK (close (matrixShape (r.secondCurve, .125f), .875f));
    CHECK (! matrixOutputValid (matrixShape (r.curve, std::numeric_limits<float>::quiet_NaN())));
    CHECK (! matrixOutputValid (matrixCombinedValue (s,0,-1,-1)));
    CHECK (close (matrixCombinedValue (s,0,.5f,-1), .375f));
    CHECK (close (matrixCombinedValue (s,0,-1,0), 0));
    CHECK (close (matrixCombinedValue (s,0,.5f,1), .625f));
    s.routes[0].secondEnabled = false;
    CHECK (close (matrixCombinedValue (s,0,.5f,1), .375f));
    s.routes[0].secondEnabled = true;
    s.routes[0].base = 75; s.routes[0].depth = 100; s.routes[0].secondDepth = -100;
    CHECK (matrixCombinedValue (s,0,1,1) == 1);
    // Clamp only after summing: a contribution that exceeds 1 is counteracted by the other.
    s.routes[0].secondDepth = 100;
    CHECK (close (matrixCombinedValue (s,0,1,1), .75f));
}

TEST (V10MatrixLearnAndPerSourceInvalidation)
{
    using namespace vfxv10;
    auto s = dual(); s.passSource = false; s.routes[0].sendCc = true;
    auto p = makeMatrixProcessor (writeMatrix (s));
    Transport t; EventList out;
    CHECK (p->matrixLearnEvent() == 0);
    auto ignored = controlEvent (11,1,.6f);
    p->process (&ignored,1,16,t,out);
    CHECK (out.size() == 1 && ! matrixOutputValid (p->controlOutput (0)));
    CHECK ((p->matrixLearnEvent() & 127) == 11 && ((p->matrixLearnEvent() >> 7) & 15) == 1);
    auto token = p->matrixLearnEvent(); out.clear();
    auto b = controlEvent (11,2,1.0f,4); auto a = controlEvent (1,0,.5f,4);
    Event events[] { a,b };
    p->process (events,2,16,t,out);
    CHECK (out.size() == 1 && out[0].offset == 4 && out[0].voice.key == 74);
    CHECK (close (p->controlOutput (0),.625f) && p->matrixInput (0) == .5f && p->matrixSecondaryInput (0) == 1);
    CHECK (p->matrixLearnEvent() > token && ((p->matrixLearnEvent() >> 7) & 15) == 2);
    s.routes[0].sourceCc = 3; CHECK (p->configure (writeMatrix (s)));
    out.clear(); p->process (nullptr,0,16,t,out);
    CHECK (close (p->controlOutput (0),.5f) && p->matrixInput (0) == -1 && p->matrixSecondaryInput (0) == 1);
    s.routes[0].secondEnabled = false; CHECK (p->configure (writeMatrix (s)));
    out.clear(); p->process (nullptr,0,16,t,out);
    CHECK (p->controlOutput (0) == -1 && p->matrixSecondaryInput (0) == -1 && out.size() == 0);
    s.enabled = false; CHECK (p->configure (writeMatrix (s)));
    out.clear(); p->process (&a,1,16,t,out);
    CHECK (out.size() == 1 && p->controlOutput (0) == -1 && (p->matrixLearnEvent() & 127) == 1);
    token = p->matrixLearnEvent(); auto mode = controlEvent (123,0,0);
    out.clear(); p->process (&mode,1,16,t,out);
    CHECK (p->matrixLearnEvent() == token); // don't learn MIDI channel-mode messages
}

TEST (V10MatrixSceneMorphAndSlew)
{
    using namespace vfxv10;
    auto s = defaultMatrix(); auto& r = s.routes[0];
    r.depth = 0; r.slewMs = 50;
    CHECK (! setMatrixMorphEnabled (s,true));
    CHECK (captureMatrixScene (s,0));
    r.base = 80; r.depth = 20; r.secondDepth = -80;
    CHECK (captureMatrixScene (s,1) && setMatrixMorphEnabled (s,true));
    CHECK (! captureMatrixScene (s,0));
    auto p = makeMatrixProcessor (writeMatrix (s));
    Transport t; t.sampleRate = 1000; EventList out;
    auto e = controlEvent (1,0,1);
    p->process (&e,1,1,t,out); CHECK (p->controlOutput (0) == 0);
    s.morphPosition = 1000; CHECK (p->configure (writeMatrix (s)));
    out.clear(); p->process (nullptr,0,50,t,out);
    CHECK (close (p->controlOutput (0), (float) (1-std::exp(-1.0))));
    s.morphPosition = 250; CHECK (p->configure (writeMatrix (s)));
    out.clear(); p->process (nullptr,0,2000,t,out); CHECK (close (p->controlOutput (0),.25f));
    CHECK (matrixLevels (s,0).base == 20 && matrixLevels (s,0).depth == 5);
    CHECK (setMatrixMorphEnabled (s,false) && r.base == 20 && r.depth == 5 && r.secondDepth == 18);
    CHECK (r.slewMs == 50 && r.sourceCc == 1 && s.scenes[0].captured && s.scenes[1].captured);
}

TEST (V10MatrixPerformancePinsAndSceneOwnership)
{
    using namespace vfxv10;
    namespace pf = lynx::vfx::performance;
    auto s = dual();
    vfx::State state { Kind::modulationMatrix, 7, writeMatrix (s), 321 };
    CHECK (pf::set (state, pf::matrixSecondDepth1, .75f));
    CHECK (pf::set (state, pf::matrixMorph, .125f));
    s = *parseMatrix (state.fl);
    CHECK (s.routes[0].secondDepth == 50 && s.morphPosition == 125 && state.port == 7 && state.tag == 321);
    CHECK (pf::macroAllowed (pf::matrixMorph) && pf::macroAllowed (pf::matrixSecondDepth8));
    CHECK (pf::format (*pf::parameter (Kind::modulationMatrix, pf::matrixMorph), .125f) == "12.5%");
    CHECK (captureMatrixScene (s,0)); s.routes[0].base = 100;
    CHECK (captureMatrixScene (s,1) && setMatrixMorphEnabled (s,true));
    state.fl = writeMatrix (s);
    CHECK (! pf::set (state, pf::matrixBase1, .5f) && state.fl == writeMatrix (s));
    CHECK (pf::set (state, pf::matrixMorph, 1.f));
    CHECK (parseMatrix (state.fl)->morphPosition == 1000);
    dashboard::Pin pin { dashboard::Kind::noteFxParam, "M", "NoteFX:30", pf::matrixMorph, "Morph" };
    dashboard::Layout layout; CHECK (layout.add (pin));
    dashboard::Layout loaded; CHECK (loaded.fromText (layout.toText()) && loaded == layout);
}

TEST (V10RackMatrixPersistenceAndLifecycle)
{
    using namespace vfxv10;
    auto d = rack::makeRack (RackDoc::Kind::instrument);
    int src = rack::addDevice (d,0,matrixNode());
    int dst = rack::addDevice (d,0,pluginNode());
    CHECK (src >= 0 && dst >= 0);
    auto w = link (src,dst); w.curve = { .25f, .8f }; w.enabled = false;
    CHECK (rack::toggleMatrixLink (d,w));
    CHECK (links (d).size() == 1 && links (d)[0] == w);
    auto saved = d;
    rack::compile (d); rack::compile (d);
    CHECK (d.wires == saved.wires);
    CHECK (rack::toggleMatrixLink (d,w) && links (d).empty());
    w.enabled = true; CHECK (patcher::connect (d,w)); CHECK (! patcher::connect (d,w));
    int other = rack::addChain (d); int cross = rack::addDevice (d,other,pluginNode());
    auto across = link (src,cross,4);
    CHECK (rack::toggleMatrixLink (d,across));
    CHECK (links (d).size() == 2);
    int duplicate = rack::duplicateChain (d,0);
    CHECK (duplicate == 1 && links (d).size() == 3);
    const auto& copy = rack::devices (*rack::rackOf (d),duplicate);
    CHECK (copy.size() == 2);
    CHECK (std::any_of (d.wires.begin(),d.wires.end(),[&] (const auto& a) { return a.from == copy[0] && a.to == copy[1] && a.curve == w.curve; }));
    CHECK (rack::moveChain (d,duplicate,0));
    CHECK (links (d).size() == 3);
    CHECK (rack::removeDevice (d,1,0)); // remove original source, not duplicate
    CHECK (links (d).size() == 1 && links(d)[0].curve == w.curve);
    auto bad = links(d)[0]; bad.curve = {.5f}; CHECK (! rack::validMatrixLink (d,bad));
    bad = links(d)[0]; bad.fromPort = 8; CHECK (! rack::validMatrixLink (d,bad));
    bad = links(d)[0]; bad.to = bad.from; CHECK (! rack::validMatrixLink (d,bad));
    d.wires.push_back (bad); d.wires.push_back (links(d)[0]); rack::compile (d);
    CHECK (links(d).size() == 1);
    CHECK (rack::removeDevice (d,0,1) && links(d).empty());
}

TEST (V10RackGraphModulationAfterRecompile)
{
    using namespace vfxv10;
    auto d = rack::makeRack (RackDoc::Kind::instrument);
    int src = rack::addDevice (d,0,matrixNode());
    int dst = rack::addDevice (d,0,pluginNode());
    auto w = link (src,dst); w.curve = {.2f,.8f};
    CHECK (rack::toggleMatrixLink (d,w));
    rack::compile (d);
    auto matrix = std::make_shared<vfxv9patch::Probe>();
    matrix->processor = makeMatrixProcessor (writeMatrix (dual()));
    auto target = std::make_shared<vfxv9patch::Probe>(); target->values.fill (.9f);
    patcher::Factories f;
    f.instrument = [matrix,target] (const ChannelDef& c) -> std::shared_ptr<Instrument> {
        return c.instrument == InstrumentKind::vfx ? matrix : target;
    };
    f.effect = [] (const EffectSlot&) -> std::shared_ptr<Effect> {
        return std::make_shared<vfxv9patch::ProbeEffect>();
    };
    patcher::Graph graph (d,48000.0,f);
    vfxv9patch::block (graph);
    CHECK (target->calls[3] == 0 && target->values[3] == .9f);
    graph.controlChangePort (-1,1,0,.5f);
    graph.controlChangePort (-1,11,2,1.0f);
    vfxv9patch::block (graph); vfxv9patch::block (graph);
    CHECK (close (target->values[3], .575f));
    CHECK (target->calls[3] == 1);
    graph.allNotesOff(); vfxv9patch::block (graph); vfxv9patch::block (graph);
    CHECK (target->calls[3] == 1);
}
