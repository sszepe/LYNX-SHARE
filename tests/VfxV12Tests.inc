#include "core/Vfx.h"
#include "core/Patcher.h"
#include "core/Scheduler.h"

namespace vfxv12
{
using namespace lynx;
using namespace lynx::vfx;
MatrixSettings performanceSettings()
{
    auto s = defaultMatrix();
    auto& r = s.routes[0];
    r.base = 10; r.depth = 0; captureMatrixScene(s,0);
    r.base = 90; captureMatrixScene(s,7);
    r.base = 50; captureMatrixScene(s,3);
    recallMatrixScene(s,0);
    s.performance.enabled = true; s.performance.sceneCc = 20; s.performance.channel = 2;
    s.performance.fadeTicks = 100;
    return s;
}
Transport transport(double tick = 0, bool playing = true)
{
    Transport t; t.sampleRate = 1000; t.bpm = 62.5; t.ticks = tick; t.playing = playing;
    return t;
}
Event scene(int num, int offset = 0, int channel = 1)
{ return controlEvent(20,channel,(float)num/127.f,offset); }
Event clip(std::uint64_t uid, int offset = 0)
{
    Event e; e.type = Event::Type::on; e.offset = offset; e.voice.sourceClipUid = uid; e.voice.key=60; e.voice.velocity=1;
    return e;
}
void step(Processor& p, int n, double tick, std::initializer_list<Event> es = {}, bool playing = true)
{
    EventList out; p.process(es.begin(),(int)es.size(),n,transport(tick,playing),out);
}
}
TEST (V12MatrixStrictStateAndLegacy)
{
    using namespace vfxv12;
    auto s = performanceSettings();
    s.performance.clips[3] = {0xfedcba9876543210ULL,7};
    s.performance.cues[4] = {1920,3};
    auto bytes=writeMatrix(s);
    CHECK(bytes[4]==4 && parseMatrix(bytes)==s);
    CHECK(writeMatrix(*parseMatrix(bytes))==bytes);
    for(std::size_t n=0;n<bytes.size();++n) CHECK(!parseMatrix({bytes.begin(),bytes.begin()+(std::ptrdiff_t)n}));
    auto bad=bytes;bad.push_back(0);CHECK(!parseMatrix(bad));
    auto x=s;x.performance.clips[0]=x.performance.clips[3];CHECK(!parseMatrix(writeMatrix(x)));
    x=s;x.performance.cues[0]=x.performance.cues[4];CHECK(!parseMatrix(writeMatrix(x)));
    x=s;x.performance.clips[3].uid=0;CHECK(!parseMatrix(writeMatrix(x)));
    x=s;x.performance.fadeTicks=15361;CHECK(!parseMatrix(writeMatrix(x)));
    x=s;x.performance.sceneCc=120;CHECK(!parseMatrix(writeMatrix(x)));
    x=s;x.performance.cues[4].tick=-1;CHECK(!parseMatrix(writeMatrix(x)));
    x=s;x.performance.cues[4].scene=8;CHECK(!parseMatrix(writeMatrix(x)));
    x=s;x.performance.channel=17;CHECK(!parseMatrix(writeMatrix(x)));
    x=s;x.performance={};CHECK(writeMatrix(x)[4]==3 && parseMatrix(writeMatrix(x))==x);
    CHECK(writeMatrix(defaultMatrix())[4]==1);
    CHECK(setMatrixMorphPair(s,0,7) && setMatrixMorphEnabled(s,true) && !s.performance.enabled);
    CHECK(parseMatrix(writeMatrix(s))==s);
}
TEST (V12MidiSceneTransitionAndPartition)
{
    using namespace vfxv12;using vfxv10::close;
    auto s=performanceSettings();auto p=makeMatrixProcessor(writeMatrix(s));auto q=makeMatrixProcessor(writeMatrix(s));
    auto cc=controlEvent(1,0,0);
    step(*p,1,0,{cc,scene(7)});step(*q,1,0,{cc,scene(7)});
    CHECK(p->matrixActiveScene()==7 && close(p->controlOutput(0),.1f));
    step(*p,50,1);step(*q,20,1);step(*q,30,21);
    CHECK(close(p->controlOutput(0),.5f) && p->controlOutput(0)==q->controlOutput(0));
    // Interrupted ramp begins from its instantaneous continuous value.
    step(*p,1,51,{scene(0)});CHECK(close(p->controlOutput(0),.508f));
    step(*p,100,52);CHECK(close(p->controlOutput(0),.1f));
    step(*q,50,51);CHECK(close(q->controlOutput(0),.9f));
}
TEST (V12QuantizedTriggerAndStop)
{
    using namespace vfxv12;using vfxv10::close;
    auto s=performanceSettings();s.performance.quantizeTicks=100;s.performance.fadeTicks=0;
    auto p=makeMatrixProcessor(writeMatrix(s));
    step(*p,20,0,{controlEvent(1,0,0),scene(7,10)});
    CHECK(p->matrixQueuedScene()==7 && p->matrixActiveScene()==-1 && close(p->controlOutput(0),.1f));
    step(*p,80,20);CHECK(p->matrixQueuedScene()==7);
    step(*p,1,100);CHECK(p->matrixQueuedScene()==-1 && p->matrixActiveScene()==7 && close(p->controlOutput(0),.9f));
    step(*p,1,101,{scene(0)});CHECK(p->matrixQueuedScene()==0);
    step(*p,1,102,{scene(3)},false);CHECK(p->matrixQueuedScene()==-1 && p->matrixActiveScene()==3 && close(p->controlOutput(0),.5f));
}
TEST (V12TimelineCuesSeekAndLoop)
{
    using namespace vfxv12;using vfxv10::close;
    auto s=performanceSettings();s.performance.fadeTicks=20;
    s.performance.cues[0]={10,0};s.performance.cues[3]={100,7};s.performance.cues[1]={200,3};
    s.performance.quantizeTicks=960;
    auto p=makeMatrixProcessor(writeMatrix(s));
    step(*p,1,0,{controlEvent(1,0,0)});step(*p,99,1);
    CHECK(p->matrixActiveScene()==0 && close(p->controlOutput(0),.1f));
    step(*p,11,100);CHECK(p->matrixActiveScene()==7 && close(p->controlOutput(0),.5f));
    step(*p,1,250);CHECK(p->matrixActiveScene()==3 && close(p->controlOutput(0),.5f)); // seek chases
    step(*p,1,0);CHECK(p->matrixActiveScene()==-1 && close(p->controlOutput(0),.1f)); // loop before first cue
    step(*p,201,1);CHECK(p->matrixActiveScene()==3 && close(p->controlOutput(0),.88f));
}
TEST (V12ClipBindingIdentityAndPassThrough)
{
    using namespace vfxv12;using vfxv10::close;
    auto s=performanceSettings();s.performance.fadeTicks=0;
    constexpr std::uint64_t first=0xfedcba9876543210ULL,other=0x1234567887654321ULL;
    s.performance.clips[0]={first,7};s.performance.clips[1]={other,0};
    auto p=makeMatrixProcessor(writeMatrix(s));
    EventList out; Event a[]={controlEvent(1,0,0),clip(first,2),clip(first,3)};
    p->process(a,3,4,transport(),out);
    CHECK(p->matrixClipUid()==first && p->matrixActiveScene()==7 && close(p->controlOutput(0),.9f));
    CHECK(out.size()==3 && out[1].voice.sourceClipUid==first && out[1].offset==2);
    step(*p,1,4,{scene(3)});
    step(*p,1,5,{clip(first)});CHECK(p->matrixActiveScene()==3);
    step(*p,1,6,{clip(other)});CHECK(p->matrixActiveScene()==0 && p->matrixClipUid()==other);
    step(*p,1,7,{clip(first)});CHECK(p->matrixActiveScene()==7);
    p->requestReleaseAll();step(*p,1,8);
    CHECK(p->matrixClipUid()==0 && p->matrixActiveScene()==-1 && p->controlOutput(0)==-1);
}
TEST (V12ReservedSceneCcAndSafety)
{
    using namespace vfxv12;
    auto s=performanceSettings();s.routes[0].sourceCc=20;auto p=makeMatrixProcessor(writeMatrix(s));
    EventList out; auto trig=scene(7);
    p->process(&trig,1,1,transport(),out);
    CHECK(out.size()==0 && p->controlOutput(0)==-1 && p->matrixActiveScene()==7);
    auto wrong=scene(3,0,2);out.clear();p->process(&wrong,1,1,transport(1),out);
    CHECK(out.size()==1 && p->matrixActiveScene()==7 && matrixOutputValid(p->controlOutput(0)));
    s.performance.passTrigger=true;CHECK(p->configure(writeMatrix(s)));out.clear();
    p->process(&trig,1,1,transport(2),out);CHECK(out.size()==1);
    auto invalid=scene(6);out.clear();p->process(&invalid,1,1,transport(3),out);CHECK(out.size()==1 && p->matrixActiveScene()==7);
    s.enabled=false;CHECK(p->configure(writeMatrix(s)));out.clear();p->process(&trig,1,1,transport(4),out);
    CHECK(out.size()==1 && p->controlOutput(0)==-1 && p->matrixActiveScene()==-1);
}
TEST (V12GraphClipUidAndRealDestination)
{
    using namespace vfxv12;using vfxv10::close;
    auto s=performanceSettings();s.performance.fadeTicks=0;
    constexpr std::uint64_t uid=0x12345678fedcba98ULL;s.performance.clips[0]={uid,7};
    auto node=vfxv10::matrixNode();auto st=readState(node.channel.pluginState).value();st.fl=writeMatrix(s);node.channel.pluginState=writeState(st);
    PatcherDoc d;d.nodes={node,vfxv10::pluginNode()};
    PatchWire from;from.kind=PatchWire::Kind::midi;from.from=patchFromHost;from.to=0;CHECK(patcher::connect(d,from));
    // An ordinary note port into the matrix, with stable clip identity.
    auto wire=vfxv10::link(0,1,3);CHECK(patcher::connect(d,wire));
    auto source=std::make_shared<vfxv9patch::Probe>();source->processor=makeMatrixProcessor(st.fl);
    auto target=std::make_shared<vfxv9patch::Probe>();
    patcher::Factories f;f.instrument=[source,target](const ChannelDef& c)->std::shared_ptr<Instrument>{return c.instrument==InstrumentKind::vfx?source:target;};
    patcher::Graph graph(d,48000.,f);
    graph.controlChangePort(-1,1,0,0);graph.setNextNoteFxClip(uid);graph.noteOn(60,1);
    vfxv9patch::block(graph);vfxv9patch::block(graph);
    CHECK(source->processor->matrixClipUid()==uid && source->processor->matrixActiveScene()==7);
    CHECK(close(target->values[3],.9f));
}
TEST (V12SchedulerClipIdentityWithHarmony)
{
    using namespace vfxv12;
    Song song; song.channels.resize(1); song.patterns.resize(1);
    auto& p=song.patterns[0]; p.lengthTicks=960;
    Note note; note.start=0;note.length=100;note.channel=0;note.key=60;note.velocity=.8f;
    p.notes={note};
    Clip clip;clip.pattern=0;clip.start=200;clip.length=960;clip.uid=0xabcdef0187654321ULL;
    EventBuffer events; scheduleSingleClip(song,clip,0,200,101,1,events);
    int attacks=0;
    for(const auto& e:events)
        if(e.type==NoteEvent::Type::on)
        {
            ++attacks;CHECK(e.sourceClipUid==clip.uid && e.key==60);
        }
    CHECK(attacks==1);
}
TEST (V12TempoChangeAndMidiCcOffsets)
{
    using namespace vfxv12;using vfxv10::close;
    auto s=performanceSettings();s.routes[0].sendCc=true;s.passSource=false;
    auto p=makeMatrixProcessor(writeMatrix(s));EventList out;
    Event in[]={controlEvent(1,0,0),scene(7,10)};
    p->process(in,2,11,transport(),out);
    CHECK(out.size()==1 && out[0].offset==0);
    auto t=transport(11);t.bpm=125;out.clear();p->process(nullptr,0,25,t,out);
    CHECK(close(p->controlOutput(0),.492f));
    out.clear();t.ticks=61;p->process(nullptr,0,26,t,out);
    CHECK(close(p->controlOutput(0),.9f) && out.size()>0);
    for(int i=1;i<out.size();++i)CHECK(out[i].offset>=out[i-1].offset);
}

TEST (MatrixGuiSceneLaunchQuantizationAndFade)
{
    using namespace vfxv12; using vfxv10::close;
    auto s = performanceSettings();
    s.performance.quantizeTicks = 100;
    auto p = makeMatrixProcessor (writeMatrix (s));
    step (*p, 20, 0, { controlEvent (1, 0, 0) });
    CHECK (! p->requestMatrixScene (-1) && ! p->requestMatrixScene (8));
    CHECK (p->requestMatrixScene (7));
    step (*p, 80, 20);
    CHECK (p->matrixQueuedScene() == 7 && p->matrixActiveScene() == -1);
    step (*p, 1, 100);
    CHECK (p->matrixActiveScene() == 7 && p->matrixQueuedScene() == -1);
    CHECK (close (p->matrixSceneProgress(), 0.0f));
    step (*p, 50, 101);
    CHECK (close (p->matrixSceneProgress(), 0.5f) && close (p->controlOutput (0), 0.5f));
    step (*p, 50, 151);
    CHECK (close (p->matrixSceneProgress(), 1.0f) && close (p->controlOutput (0), 0.9f));
    CHECK (p->requestMatrixScene (3));
    step (*p, 1, 201, { scene (0) }, false); // same-sample MIDI request wins
    CHECK (p->matrixActiveScene() == 0);
    CHECK (p->requestMatrixScene (7));
    p->requestReleaseAll();
    step (*p, 1, 202, {}, false);
    CHECK (p->matrixActiveScene() == -1 && p->matrixSceneProgress() == -1.0f);
}

TEST (MatrixGuiSceneLaunchValidatesLatestState)
{
    using namespace vfxv12;
    auto s = performanceSettings();
    s.performance.fadeTicks = 0;
    auto p = makeMatrixProcessor (writeMatrix (s));
    CHECK (p->requestMatrixScene (2)); // uncaptured, ignored on audio thread
    step (*p, 1, 0);
    CHECK (p->matrixActiveScene() == -1);
    CHECK (p->requestMatrixScene (7) && p->requestMatrixScene (3));
    step (*p, 1, 1);
    CHECK (p->matrixActiveScene() == 3); // newest pending request wins
    s.performance.enabled = false;
    CHECK (p->configure (writeMatrix (s)) && p->requestMatrixScene (7));
    step (*p, 1, 2);
    CHECK (p->matrixActiveScene() == -1);
    s.performance.enabled = true;
    CHECK (p->configure (writeMatrix (s)));
    step (*p, 1, 3);
    CHECK (p->matrixActiveScene() == -1); // disabled launch not replayed
}
