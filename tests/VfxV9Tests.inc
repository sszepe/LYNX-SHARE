#include "core/NoteFxChain.h"
#include "core/NoteFxPerformance.h"
#include "core/PerformanceDashboardState.h"
#include <limits>

// V9: fixed multi-destination modulation matrix.
namespace vfxv9
{
using namespace lynx::vfx;
MatrixSettings fanout()
{
    auto s = defaultMatrix();
    auto& a = s.routes[0]; a.sendCc = true; a.outputCc = 74; a.outputChannel = 2;
    auto& b = s.routes[1]; b = a; b.outputCc = 71; b.outputChannel = 4;
    b.base = 100; b.depth = -100;
    return s;
}
int cc (const Event& e) { return (int) std::lround (e.value * 127.0f); }
}

TEST (V9MatrixStrictStateAndStablePerformanceIds)
{
    using namespace vfxv9;
    using namespace lynx;
    namespace pf = lynx::vfx::performance;
    CHECK ((int) Kind::midiCcMap == 29 && (int) Kind::modulationMatrix == 30);
    CHECK (kindOfFlName ("Modulation Matrix") == Kind::modulationMatrix);
    auto s = fanout();
    s.routes[7].enabled = true; s.routes[7].bipolar = true; s.routes[7].sourceChannel = 16;
    s.routes[7].sourceCc = 119; s.routes[7].slewMs = 2000;
    const auto bytes = writeMatrix (s);
    CHECK (parseMatrix (bytes) == s);
    for (std::size_t n = 0; n < bytes.size(); ++n)
        CHECK (! parseMatrix ({ bytes.begin(), bytes.begin() + (std::ptrdiff_t) n }));
    auto bad = bytes; bad.push_back (0); CHECK (! parseMatrix (bad));
    bad = bytes; bad[4] = 2; CHECK (! parseMatrix (bad));
    bad = bytes; bad[16] = 2; CHECK (! parseMatrix (bad));
    s.routes[7].depth = -101; CHECK (! parseMatrix (writeMatrix (s)));
    s.routes[7].depth = 50; s.routes[7].outputChannel = 0; CHECK (! parseMatrix (writeMatrix (s)));
    CHECK (parseMatrix (defaultState (Kind::modulationMatrix)) == defaultMatrix());
    for (const auto& preset : builtInPresets (Kind::modulationMatrix))
        CHECK (parseMatrix (preset.fl).has_value());
    vfx::State state { Kind::modulationMatrix, 7, bytes, 321 };
    CHECK (pf::set (state, pf::matrixDepth8, 0.125f));
    auto restored = parseMatrix (state.fl);
    CHECK (restored && restored->routes[7].depth == -75 && restored->routes[0] == fanout().routes[0]);
    CHECK (state.port == 7 && state.tag == 321);
    CHECK (pf::macroAllowed (pf::matrixBase1) && pf::macroAllowed (pf::matrixDepth8)
           && pf::macroAllowed (pf::matrixSlew1) && ! pf::macroAllowed (pf::matrixEnable1));
    CHECK (pf::toggleParameter (pf::matrixEnable8) && ! pf::toggleParameter (pf::matrixDepth8));
    CHECK (pf::format (*pf::parameter (Kind::modulationMatrix, pf::matrixDepth8),0.125f) == "-75%");
    CHECK (notefxchain::valid (notefxchain::Device { Kind::modulationMatrix, bytes }));
    CHECK (! notefxchain::valid (notefxchain::Device { Kind::modulationMatrix, bad }));
    dashboard::Pin pin { dashboard::Kind::noteFxParam, "M", "NoteFX:30", pf::matrixDepth8, "Mod 8 depth" };
    CHECK (dashboard::valid (pin));
    dashboard::Layout layout; CHECK (layout.add (pin));
    dashboard::Layout loaded; CHECK (loaded.fromText (layout.toText()) && loaded == layout);
}

TEST (V9MatrixFanoutFilterAndPassThrough)
{
    using namespace vfxv9;
    using namespace vfxpitch;
    auto s = fanout();
    s.routes[0].sourceChannel = s.routes[1].sourceChannel = 3;
    auto p = makeProcessor (Kind::modulationMatrix, writeMatrix (s));
    CHECK (! matrixOutputValid (p->controlOutput (0)) && ! matrixOutputValid (p->matrixInput (0)));
    Transport t; EventList out;
    auto a = on (60, 0); auto prop = a; prop.type = Event::Type::prop; prop.offset = 2; prop.value = .3f;
    Event events[] { a, controlEvent (1, 0, .6f,1), prop, programEvent (8,3), controlEvent (1,2,.25f,4), off(60,7) };
    p->process (events, 6, 8, t, out);
    CHECK (out.size() == 8);
    CHECK (out[0].type == Event::Type::on && out[1].type == Event::Type::control && out[1].voice.colour == 0);
    CHECK (out[2].type == Event::Type::prop && out[2].value == prop.value && out[3].type == Event::Type::program);
    CHECK (out[4].type == Event::Type::control && out[4].voice.key == 1);
    CHECK (out[5].voice.key == 74 && out[5].voice.colour == 1 && out[5].offset == 4 && cc(out[5]) == 32);
    CHECK (out[6].voice.key == 71 && out[6].voice.colour == 3 && out[6].offset == 4 && cc(out[6]) == 95);
    CHECK (out[7].type == Event::Type::off && p->controlOutput (0) == .25f && p->controlOutput (1) == .75f);
    CHECK (p->matrixInput (0) == .25f && ! matrixOutputValid (p->controlOutput (2)));
    s.passSource = false; CHECK (p->configure (writeMatrix (s)));
    out.clear(); auto matched = controlEvent (1,2,.5f,5);
    p->process (&matched,1,8,t,out);
    CHECK (out.size() == 2 && out[0].voice.key == 74 && out[1].voice.key == 71);
    out.clear(); p->process (&matched,1,8,t,out);
    CHECK (out.size() == 0); // unchanged MIDI values are not resent
    out.clear(); auto other = controlEvent (2,2,.8f,0); p->process (&other,1,8,t,out);
    CHECK (out.size() == 1 && out[0].voice.key == 2);
}

TEST (V9MatrixBipolarDepthAndClipping)
{
    using namespace vfxv9;
    MatrixRoute r; r.bipolar = true; r.base = 50; r.depth = 50;
    CHECK (matrixValue(r,0) == 0 && matrixValue(r,.5f) == .5f && matrixValue(r,1) == 1);
    r.depth = -50;
    CHECK (matrixValue(r,0) == 1 && matrixValue(r,.5f) == .5f && matrixValue(r,1) == 0);
    r.depth = 100; r.base = 25;
    CHECK (matrixValue(r,0) == 0 && matrixValue(r,1) == 1);
    r.bipolar = false; r.depth = -50; r.base = 100;
    CHECK (matrixValue(r,0) == 1 && matrixValue(r,1) == .5f);
    CHECK (! matrixOutputValid (matrixValue(r,-.1f)) && ! matrixOutputValid (matrixValue(r,1.1f)));
    CHECK (! matrixOutputValid (matrixValue(r,std::numeric_limits<float>::quiet_NaN())));
}

TEST (V9MatrixSlewChunkInvarianceAndRetarget)
{
    using namespace vfxv9;
    auto s = defaultMatrix(); s.routes[0].slewMs = 50;
    auto p = makeMatrixProcessor (writeMatrix(s)); auto q = makeMatrixProcessor (writeMatrix(s));
    Transport t; t.sampleRate = 1000;
    EventList out;
    auto low = controlEvent (1,0,0.0f); auto high = controlEvent (1,0,1.0f);
    p->process (&low,1,1,t,out); out.clear(); q->process (&low,1,1,t,out);
    out.clear(); p->process (&high,1,50,t,out);
    out.clear(); q->process (&high,1,10,t,out); out.clear(); q->process (nullptr,0,40,t,out);
    CHECK (std::abs (p->controlOutput (0) - (1-std::exp(-1.0))) < .0001);
    CHECK (p->controlOutput (0) == q->controlOutput (0) && p->busy());
    s.routes[0].depth = 50; CHECK (p->configure (writeMatrix(s)));
    out.clear(); p->process (nullptr,0,50,t,out);
    CHECK (p->controlOutput (0) > .5f && p->controlOutput (0) < .6322f);
    out.clear(); p->process (nullptr,0,2000,t,out);
    CHECK (p->controlOutput (0) == .5f);
    out.clear(); p->process (nullptr,0,1,t,out); CHECK (! p->busy());
}

TEST (V9MatrixSourceInvalidationBypassAndReset)
{
    using namespace vfxv9;
    auto s = fanout();
    auto p = makeMatrixProcessor (writeMatrix(s));
    Transport t; EventList out;
    auto source = controlEvent (1,0,.4f);
    p->process (&source,1,16,t,out);
    CHECK (matrixOutputValid (p->controlOutput (0)) && matrixOutputValid (p->controlOutput (1)));
    s.routes[0].sourceCc=2; CHECK (p->configure (writeMatrix(s)));
    out.clear(); p->process(nullptr,0,16,t,out);
    CHECK (! matrixOutputValid (p->controlOutput(0)) && p->controlOutput(1)==.6f && out.size()==0);
    s.enabled = false; CHECK (p->configure (writeMatrix(s)));
    out.clear(); p->process(&source,1,16,t,out);
    CHECK (out.size()==1 && out[0].voice.key==1 && ! matrixOutputValid(p->controlOutput(1)));
    s.enabled=true; CHECK(p->configure(writeMatrix(s)));
    out.clear(); p->process(nullptr,0,16,t,out);
    CHECK (! matrixOutputValid(p->controlOutput(1)) && out.size()==0);
    out.clear(); p->process(&source,1,16,t,out);
    CHECK (p->controlOutput(1)==.6f);
    p->requestReleaseAll(); out.clear(); p->process(nullptr,0,16,t,out);
    CHECK (! matrixOutputValid(p->controlOutput(1)) && out.size()==0 && !p->busy());
    // Malformed state is transparent, not an active destination with defaults.
    auto invalid=makeMatrixProcessor({4,5});
    out.clear(); invalid->process(&source,1,16,t,out);
    CHECK(out.size()==1 && !matrixOutputValid(invalid->controlOutput(0)));
}

TEST (V9MatrixInputPriorityAtCapacity)
{
    using namespace vfxv9;
    using namespace vfxpitch;
    MatrixSettings s;
    for (int i=0;i<matrixRouteCount;++i)
    {
        s.routes[(std::size_t)i].enabled=true; s.routes[(std::size_t)i].sendCc=true;
        s.routes[(std::size_t)i].outputCc=70+i;
    }
    auto p=makeMatrixProcessor(writeMatrix(s));
    std::array<Event,EventList::capacity> inputs;
    inputs[0]=controlEvent(1,0,.5f);
    for (std::size_t i=1;i<inputs.size();++i) inputs[i]=on((int)(i%128),1);
    Transport t; EventList out;
    p->process(inputs.data(),(int)inputs.size(),2,t,out);
    CHECK (out.size()==EventList::capacity);
    for(int i=1;i<out.size();++i) CHECK(out[i].type==Event::Type::on);
    CHECK(p->busy());
    out.clear(); p->process(nullptr,0,2,t,out);
    CHECK(out.size()==matrixRouteCount);
    for(int i=0;i<out.size();++i) CHECK(out[i].voice.key==70+i && cc(out[i])==64);
}

TEST (V9MatrixLongSlewConvergesAndLatestSettingsWin)
{
    using namespace vfxv9;
    auto s = defaultMatrix(); s.routes[0].slewMs = 2000;
    auto p = makeMatrixProcessor(writeMatrix(s));
    EventList out; Transport t; t.sampleRate=48000;
    auto low=controlEvent(1,0,0), high=controlEvent(1,0,1);
    p->process(&low,1,1,t,out); out.clear();
    // A long slew cannot stall a float accumulator short of its target.
    p->process(&high,1,1200000,t,out);
    CHECK(p->controlOutput(0)==1.0f);
    out.clear(); p->process(nullptr,0,64,t,out); CHECK(!p->busy());
    s.routes[0].depth=10; CHECK(p->configure(writeMatrix(s)) && p->busy());
    s.routes[0].depth=20; CHECK(p->configure(writeMatrix(s)));
    s.routes[0].depth=30; s.routes[0].slewMs=0; CHECK(p->configure(writeMatrix(s)));
    out.clear(); p->process(nullptr,0,64,t,out);
    CHECK(p->controlOutput(0)==.3f);
}

#include <thread>
TEST (V9MatrixConcurrentSettingsNeverTear)
{
    using namespace vfxv9;
    auto s = defaultMatrix(); s.routes[0].base = 50; s.routes[0].depth = -50;
    auto p = makeMatrixProcessor(writeMatrix(s));
    EventList out; Transport t; auto high=controlEvent(1,0,1.0f);
    p->process(&high,1,1,t,out);
    std::atomic<bool> done { false }, published { true };
    std::thread ui ([&] {
        for(int i=0;i<12000;++i)
        {
            s.routes[0].base=i%101; s.routes[0].depth=-(i%101);
            if(!p->configure(writeMatrix(s))) published.store(false);
        }
        done.store(true,std::memory_order_release);
    });
    bool coherent=true;
    do
    {
        out.clear(); p->process(nullptr,0,8,t,out);
        coherent=coherent && p->controlOutput(0)==0.0f;
    } while(!done.load(std::memory_order_acquire));
    ui.join();
    out.clear(); p->process(nullptr,0,8,t,out);
    CHECK(coherent && published.load() && p->controlOutput(0)==0.0f);
}

#include "core/NoteFxPerformanceTemplate.h"
TEST (V9MatrixDashboardTemplateAndSourceStatePreservation)
{
    using namespace lynx;
    namespace pf=vfx::performance;
    namespace nf=dashboard::noteFx;
    Song song;
    ChannelDef c; vfx::makeChannel(c, vfx::Kind::modulationMatrix); c.name="Live Matrix";
    song.channels.push_back(std::move(c));
    const auto layout=nf::performanceTemplate(song,0,1);
    CHECK(layout && layout->macro(1,2).targets.size()==1 && layout->macro(1,3).targets.size()==1);
    const auto depth=nf::resolve(song,layout->macro(1,2).targets[0].pin);
    const auto base=nf::resolve(song,layout->macro(1,3).targets[0].pin);
    CHECK(depth && base && depth->pin.parameter==pf::matrixDepth1 && base->pin.parameter==pf::matrixBase1);
    CHECK(nf::set(song,*depth,.75f) && nf::set(song,*base,.25f));
    const auto state=vfx::readState(song.channels[0].pluginState);
    const auto matrix=vfx::parseMatrix(state->fl);
    CHECK(matrix && matrix->routes[0].depth==50 && matrix->routes[0].base==25);
    CHECK(matrix->routes[0].sourceCc==1 && !matrix->routes[0].sendCc && matrix->routes[1]==vfx::MatrixRoute{});
}
