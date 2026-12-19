#include "core/Song.h"
#include <cmath>
#include <iostream>
#include <vector>
#define CHECK(c) do { if(!(c)) {std::cerr << __LINE__ << ": " #c << "\n"; return 1;} } while(false)
int main()
{
    using namespace lynx;
    Modulator m;
    CHECK(m.speed==0.5f && m.amount==1.f && Modulator::speedFactor(.5f)==1.);
    CHECK(std::abs(Modulator::speedFactor(1.f)-16.)<1e-9);
    CHECK(std::abs(Modulator::speedFactor(0.f)-1./16.)<1e-9);
    for(double c:{0.,.13,.5,.77,3.3}) CHECK(m.outputWith(c,m.phase,m.wavePosition())==m.output(c));
    m.setParamValue(modparam::wave,.5f/6.f);
    Modulator sine, tri; tri.shape=ModShape::triangle;
    for(double c:{.1,.3,.6,.9}) CHECK(std::abs(m.output(c)-.5f*(sine.output(c)+tri.output(c)))<1e-5f);
    m.setParamValue(modparam::wave,1.f);
    CHECK(m.shape==ModShape::smoothRandom && m.morph==0.f);
    auto env=Modulator::make(ModKind::envelope);
    auto steps=Modulator::make(ModKind::steps);
    CHECK(env.hasParam(modparam::amount) && !env.hasParam(modparam::speed) && steps.hasParam(modparam::speed));
    std::cout << "PASS knob defaults, speed and waveform morph, supported parameter sets\n";
    Song song;
    song.modulators.resize(4);
    auto knob=[](int index,int p) { return AutomationTarget{AutomationTargetKind::modulatorParam,index,0,p}; };
    song.modulators[3].routes={{knob(0,modparam::speed),.5f}};
    song.modulators[0].routes={{knob(2,modparam::amount),.5f}};
    CHECK((modulatorOrder(song)==std::vector<int>{1,3,0,2}));
    song.modulators[2].routes={{knob(3,modparam::phase),.5f}};
    CHECK((modulatorOrder(song)==std::vector<int>{1,0,2,3}));
    for(auto& mod:song.modulators) mod.routes.clear();
    CHECK((modulatorOrder(song)==std::vector<int>{0,1,2,3}));
    std::cout << "PASS deterministic chain and cyclic routing order\n";
}
