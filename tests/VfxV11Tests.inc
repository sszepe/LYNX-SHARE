#include "core/Patcher.h"
#include "core/NoteFxChain.h"
#include "core/NoteFxPerformance.h"
#include "core/PerformanceDashboardState.h"

namespace vfxv11
{
using namespace lynx;
using namespace lynx::vfx;
MatrixSettings four()
{
    auto s = defaultMatrix(); auto& r = s.routes[0];
    r.base = 20; r.depth = 40; r.secondEnabled = true; r.secondDepth = -20;
    r.extra[0].enabled = r.extra[1].enabled = true; r.extra[0].depth = 30; r.extra[1].depth = -10;
    r.extra[0].channel = 3; r.extra[1].channel = 4;
    return s;
}
}

TEST (V11MatrixLegacyBytesAndStrictV3State)
{
    using namespace vfxv11;
    auto old = defaultMatrix(); const auto v1 = writeMatrix (old);
    CHECK (v1.size() == 336 && v1[4] == 1 && writeMatrix (*parseMatrix (v1)) == v1);
    auto old2 = vfxv10::dual();
    CHECK (captureMatrixScene (old2,0)); old2.routes[0].base = 75;
    CHECK (captureMatrixScene (old2,1) && setMatrixMorphEnabled (old2,true));
    old2.morphPosition = 392;
    auto v2 = writeMatrix (old2);
    CHECK (v2.size() == 1024 && v2[4] == 2 && writeMatrix (*parseMatrix(v2)) == v2);
    auto s = four(); s.routes[0].combine = MatrixCombine::average; s.routes[0].primaryEnabled = false;
    CHECK (captureMatrixScene (s,6)); s.routes[0].extra[1].depth = 65;
    CHECK (captureMatrixScene (s,7) && setMatrixMorphPair (s,6,7) && setMatrixMorphEnabled(s,true));
    s.morphPosition = 777;
    auto bytes = writeMatrix (s);
    CHECK (bytes[4] == 3 && parseMatrix(bytes) == s);
    CHECK (writeMatrix (*parseMatrix (bytes)) == bytes);
    CHECK (notefxchain::valid (notefxchain::Device { Kind::modulationMatrix, bytes }));
    for (std::size_t n = 0; n < bytes.size(); ++n)
        CHECK (! parseMatrix ({ bytes.begin(), bytes.begin() + (std::ptrdiff_t) n }));
    auto bad = bytes; bad.push_back(0); CHECK (! parseMatrix(bad));
    auto invalid = s; invalid.routes[0].combine = (MatrixCombine) 3; CHECK (! parseMatrix(writeMatrix(invalid)));
    invalid = s; invalid.routes[0].extra[1].cc = 120; CHECK (!parseMatrix(writeMatrix(invalid)));
    invalid = s; invalid.routes[0].extra[0].curve[2] = -1; CHECK (!parseMatrix(writeMatrix(invalid)));
    invalid = s; invalid.scenes[7].levels[7].extraDepth[0] = -101; CHECK (!parseMatrix(writeMatrix(invalid)));
    invalid = s; invalid.morphA = 7; CHECK (!parseMatrix(writeMatrix(invalid)));
    invalid = s; invalid.scenes[6].captured = false; CHECK (!parseMatrix(writeMatrix(invalid)));
    invalid = s; invalid.morphB = 8; CHECK (!parseMatrix(writeMatrix(invalid)));
    for (const auto& preset : builtInPresets(Kind::modulationMatrix)) CHECK(parseMatrix(preset.fl).has_value());
}

TEST (V11MatrixFourSourcesAndCombineModes)
{
    using namespace vfxv11; using vfxv10::close;
    auto s = four(); auto& r = s.routes[0];
    const std::array<float,4> levels { .5f, .5f, 1, 1 };
    CHECK (close (matrixCombinedValue(s,0,levels),.5f));
    r.combine = MatrixCombine::average;
    CHECK (close (matrixCombinedValue(s,0,levels),.275f));
    r.combine = MatrixCombine::strongest;
    CHECK (close (matrixCombinedValue(s,0,levels),.5f));
    r.extra[0].depth = 20; r.depth = 40; r.secondDepth = -40;
    CHECK (close (matrixCombinedValue(s,0,levels),.4f)); // tie: first source wins
    r.combine = MatrixCombine::average;
    r.primaryEnabled = false;
    CHECK (close (matrixCombinedValue(s,0,{1,-1,1,-1}),.4f)); // only valid C contributes
    CHECK (matrixCombinedValue(s,0,{1,-1,-1,-1}) == -1);
    auto a = matrixSource(r,3); a.curve = {100,75,50,25,0}; a.bipolar = true; a.depth = 20;
    CHECK (setMatrixSource(r,3,a) && matrixSource(r,3) == a);
    CHECK (close (matrixCombinedValue(s,0,{-1,-1,-1,1}),0));
    a.channel = 17;
    CHECK (!setMatrixSource(r,3,a) && matrixSource(r,3).channel == 4);
    CHECK (!setMatrixSource(r,4,a));
}

TEST (V11MatrixRuntimeFourWayResetAndMute)
{
    using namespace vfxv11; using vfxv10::close;
    auto s = four(); s.passSource = false; s.routes[0].sendCc = true; s.routes[0].slewMs = 100;
    auto p = makeMatrixProcessor(writeMatrix(s)); Transport t; t.sampleRate = 1000; EventList out;
    Event e[] { controlEvent(1,0,.5f,1), controlEvent(2,0,.5f,1), controlEvent(3,2,1,1), controlEvent(4,3,1,1) };
    p->process(e,4,8,t,out);
    CHECK(out.size() == 1 && out[0].offset == 1 && close(p->controlOutput(0),.5f));
    for (int k = 0; k < 4; ++k) CHECK(p->matrixSourceInput(0,k) == (k < 2 ? .5f : 1.f));
    CHECK(p->matrixInput(0) == .5f && p->matrixSecondaryInput(0) == .5f && p->matrixSourceInput(0,4) == -1);
    // Disabled or retargeted sources are independently invalidated, with the slew retained.
    s.routes[0].primaryEnabled = false; s.routes[0].extra[0].cc = 12;
    CHECK(p->configure(writeMatrix(s))); out.clear(); p->process(nullptr,0,3000,t,out);
    CHECK(close(p->controlOutput(0),0) && p->matrixSourceInput(0,0) == -1 && p->matrixSourceInput(0,2) == -1);
    CHECK(p->matrixSourceInput(0,1) == .5f && p->matrixSourceInput(0,3) == 1.f);
    auto ignored = controlEvent(3,2,1); out.clear(); p->process(&ignored,1,8,t,out); CHECK(out.size() == 1 && out[0].voice.key == 3);
    auto learned = controlEvent(12,2,1); out.clear(); p->process(&learned,1,3000,t,out);
    CHECK(close(p->controlOutput(0),.3f) && (p->matrixLearnEvent() & 127) == 12);
    p->requestReleaseAll(); CHECK(p->matrixSourceInput(0,3) == -1 && p->controlOutput(0) == -1);
    out.clear(); p->process(nullptr,0,16,t,out);
    CHECK(p->controlOutput(0) == -1 && p->matrixSourceInput(0,2) == -1);
}

TEST (V11SceneBankRecallAndSelectableMorph)
{
    using namespace vfxv11; using vfxv10::close;
    auto s = four(); auto& r = s.routes[0]; r.slewMs = 50;
    CHECK(captureMatrixScene(s,4));
    r.base = 60; r.depth = 10; r.secondDepth = 0; r.extra[0].depth = -20; r.extra[1].depth = 80;
    CHECK(captureMatrixScene(s,7));
    CHECK(setMatrixMorphPair(s,4,7) && matrixMorphReady(s));
    CHECK(!setMatrixMorphPair(s,4,4) && !setMatrixMorphPair(s,-1,7));
    CHECK(recallMatrixScene(s,4) && r.base == 20 && r.extra[0].depth == 30);
    CHECK(!recallMatrixScene(s,1));
    CHECK(setMatrixMorphEnabled(s,true));
    CHECK(!recallMatrixScene(s,7) && !clearMatrixScene(s,7) && !captureMatrixScene(s,1) && !setMatrixMorphPair(s,0,7));
    s.morphPosition = 500;
    const auto l = matrixLevels(s,0);
    CHECK(l.base == 40 && l.depth == 25 && l.secondDepth == -10 && l.extraDepth[0] == 5 && l.extraDepth[1] == 35);
    CHECK(close(matrixCombinedValue(s,0,{1,1,1,1}),.95f));
    CHECK(setMatrixMorphEnabled(s,false));
    CHECK(r.extra[0].depth == 5 && r.extra[1].depth == 35 && r.slewMs == 50 && r.extra[1].channel == 4);
    CHECK(clearMatrixScene(s,4) && !matrixMorphReady(s) && !setMatrixMorphEnabled(s,true));
    CHECK(recallMatrixScene(s,7) && r.base == 60 && r.extra[1].depth == 80);
}

TEST (V11AdditionalDepthDashboardPins)
{
    using namespace vfxv11; namespace pf = lynx::vfx::performance;
    auto s = four(); State state {Kind::modulationMatrix, 7, writeMatrix(s), 123};
    CHECK(pf::set(state,pf::matrixThirdDepth1,.25f) && pf::set(state,pf::matrixFourthDepth1,.75f));
    s = *parseMatrix(state.fl);
    CHECK(s.routes[0].extra[0].depth == -50 && s.routes[0].extra[1].depth == 50 && state.port == 7 && state.tag == 123);
    CHECK(captureMatrixScene(s,4)); s.routes[0].extra[0].depth = 50;
    CHECK(captureMatrixScene(s,7) && setMatrixMorphPair(s,4,7) && setMatrixMorphEnabled(s,true));
    state.fl = writeMatrix(s);
    CHECK(!pf::set(state,pf::matrixThirdDepth1,.2f) && state.fl == writeMatrix(s));
    CHECK(pf::set(state,pf::matrixMorph,.5f));
    CHECK(parseMatrix(state.fl)->morphPosition == 500);
    CHECK(pf::macroAllowed(pf::matrixFourthDepth8) && pf::format(*pf::parameter(Kind::modulationMatrix,pf::matrixThirdDepth1),.25f) == "-50%");
    dashboard::Pin pin {dashboard::Kind::noteFxParam,"Bank","NoteFX:30",pf::matrixFourthDepth8,"D depth"};
    dashboard::Layout layout; CHECK(layout.add(pin)); dashboard::Layout restored; CHECK(restored.fromText(layout.toText()) && restored == layout);
}

TEST (V11GraphPerDestinationMappedMeter)
{
    using namespace vfxv11; using vfxv10::close;
    auto matrix = vfxv10::matrixNode();
    auto st = readState(matrix.channel.pluginState).value(); st.fl = writeMatrix(four()); matrix.channel.pluginState = writeState(st);
    PatcherDoc d; d.nodes = {matrix,vfxv10::pluginNode()};
    PatchWire from; from.kind = PatchWire::Kind::midi; from.from = patchFromHost; from.to = 0; CHECK(patcher::connect(d,from));
    auto a = vfxv10::link(0,1,3); a.curve = {.2f,.8f}; CHECK(patcher::connect(d,a));
    auto b = vfxv10::link(0,1,4); b.curve = {1,0}; CHECK(patcher::connect(d,b));
    auto source = std::make_shared<vfxv9patch::Probe>(); source->processor = makeMatrixProcessor(st.fl);
    auto target = std::make_shared<vfxv9patch::Probe>(); target->values.fill(.9f);
    patcher::Factories f; f.instrument = [source,target](const ChannelDef& c) -> std::shared_ptr<Instrument> {return c.instrument == InstrumentKind::vfx ? source : target;};
    patcher::Graph graph(d,48000.0,f);
    CHECK(graph.matrixLinkMeter(1,a) == -1 && graph.matrixLinkMeter(2,b) == -1);
    graph.controlChangePort(-1,1,0,.5f);
    vfxv9patch::block(graph); vfxv9patch::block(graph);
    CHECK(close(graph.matrixLinkMeter(1,a),.44f) && close(graph.matrixLinkMeter(2,b),.6f));
    CHECK(close(target->values[3],.44f) && close(target->values[4],.6f));
    auto stale = a; stale.curve = {0,1};
    CHECK(graph.matrixLinkMeter(1,stale) == -1 && graph.matrixLinkMeter(2,a) == -1);
    graph.allNotesOff();
    CHECK(graph.matrixLinkMeter(1,a) == -1 && graph.matrixLinkMeter(2,b) == -1);
    vfxv9patch::block(graph); CHECK(graph.matrixLinkMeter(1,a) == -1);
}

TEST (V11SceneRecallAndMorphSlewForExtraSources)
{
    using namespace vfxv11; using vfxv10::close;
    auto s = four(); auto& r = s.routes[0];
    r.primaryEnabled = false; r.secondEnabled = false; r.extra[1].enabled = false;
    r.base = 20; r.extra[0].depth = 10; r.slewMs = 50;
    CHECK(captureMatrixScene(s,4)); r.base = 60; r.extra[0].depth = 30;
    CHECK(captureMatrixScene(s,7) && recallMatrixScene(s,4));
    auto p = makeMatrixProcessor(writeMatrix(s)); auto q = makeMatrixProcessor(writeMatrix(s));
    Transport t; t.sampleRate=1000; EventList out; auto e=controlEvent(3,2,1);
    p->process(&e,1,1,t,out); out.clear(); q->process(&e,1,1,t,out);
    CHECK(close(p->controlOutput(0),.3f) && close(q->controlOutput(0),.3f));
    CHECK(recallMatrixScene(s,7) && p->configure(writeMatrix(s)) && q->configure(writeMatrix(s)));
    out.clear(); p->process(nullptr,0,50,t,out);
    out.clear(); q->process(nullptr,0,10,t,out); out.clear(); q->process(nullptr,0,40,t,out);
    CHECK(close(p->controlOutput(0),.9f-.6f*(float)std::exp(-1.0)) && p->controlOutput(0)==q->controlOutput(0));
    CHECK(setMatrixMorphPair(s,7,4) && setMatrixMorphEnabled(s,true)); s.morphPosition=500;
    CHECK(p->configure(writeMatrix(s))); out.clear(); p->process(nullptr,0,3000,t,out);
    CHECK(close(p->controlOutput(0),.6f));
}
