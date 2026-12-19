#include "core/Vfx.h"
#include <cassert>
#include <thread>
#include <random>
using namespace lynx::vfx;
int main()
{
    auto s=defaultMatrix();
    for (int i=0;i<matrixRouteCount;++i)
    {
        auto& r=s.routes[(std::size_t)i];r.enabled=r.sendCc=r.secondEnabled=true;
        r.outputCc=70+i;r.extra[0].enabled=r.extra[1].enabled=true;r.slewMs=i*15;
        r.base=25;r.depth=50;
    }
    assert(captureMatrixScene(s,0));
    for(auto& r:s.routes){r.base=50;r.depth=-50;r.extra[0].depth=80;}
    assert(captureMatrixScene(s,7)); assert(recallMatrixScene(s,0));
    s.performance.enabled=true;s.performance.sceneCc=20;s.performance.fadeTicks=240;
    s.performance.quantizeTicks=120;s.performance.cues[0]={100,7};s.performance.clips[0]={0x12345678abcdef01ULL,0};
    auto p=makeMatrixProcessor(writeMatrix(s));Transport t;t.sampleRate=48000;t.bpm=120;t.playing=true;
    std::atomic<bool> done=false;
    std::thread ui([&]{
        for(int j=0;j<8000;++j)
        {
            s.performance.fadeTicks=j%1000;s.performance.quantizeTicks=j%960;
            for(auto& r:s.routes){r.combine=(MatrixCombine)(j%3);r.primaryEnabled=j%7!=0;r.extra[0].curve[2]=j%101;}
            auto bytes=writeMatrix(s);assert(parseMatrix(bytes)==s);assert(p->configure(bytes));
        }
        done=true;
    });
    std::mt19937 rng(12345);std::array<Event,64> e;EventList out;
    for(int k=0;k<2000||!done.load();++k)
    {
        for(int i=0;i<64;++i)e[(std::size_t)i]=controlEvent(1+i%4,i%16,(rng()%128)/127.f,i*4);
        e[0]=controlEvent(20,0,(k%2?7.f:0.f)/127.f,0);
        e[1].type=Event::Type::on;e[1].voice.sourceClipUid=0x12345678abcdef01ULL;
        t.ticks=k%100==0?0:t.ticks+10.24;
        out.clear();p->process(e.data(),64,256,t,out);assert(out.size()<=EventList::capacity);
        for(int i=0;i<matrixRouteCount;++i)
        {
            auto v=p->controlOutput(i);assert(v==-1||matrixOutputValid(v));
            for(int j=0;j<matrixSourceCount;++j){auto a=p->matrixSourceInput(i,j);assert(a==-1||matrixOutputValid(a));}
        }
        assert(p->matrixActiveScene()>=-1 && p->matrixActiveScene()<matrixSceneCount);
        if(k%5==0)p->requestReleaseAll();
    }
    ui.join();p->requestReleaseAll();out.clear();t.playing=false;p->process(nullptr,0,256,t,out);
    assert(p->matrixActiveScene()==-1 && p->matrixQueuedScene()==-1 && p->controlOutput(0)==-1);
}
