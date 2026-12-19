#include "core/Patcher.h"
#include "core/Instruments.h"
#include "core/Vfx.h"

// Real Patcher graph, fake hosted target. No external plugin or GUI is required.
namespace vfxv9patch
{
using namespace lynx;
struct Probe final : Instrument
{
    std::unique_ptr<vfx::Processor> processor;
    std::array<float, 8> values {};
    std::array<int, 8> calls {};
    void prepare (double sr) noexcept override { if (processor) processor->prepare(sr); }
    void noteOn (int, float) noexcept override {}
    void noteOff (int) noexcept override {}
    void allNotesOff() noexcept override { if (processor) processor->requestReleaseAll(); }
    void render (float*, float*, int, float, float) noexcept override {}
    vfx::Processor* noteProcessor() noexcept override { return processor.get(); }
    float controlOutput (int index) const noexcept override { return processor ? processor->controlOutput(index) : -1.0f; }
    void configure (const ChannelDef& channel, double) noexcept override
    {
        if (const auto st = vfx::readState(channel.pluginState); st && processor)
            processor->configure(st->fl);
    }
    void setParameter (int index, float value) noexcept override
    {
        if (index >= 0 && index < (int) values.size())
        { values[(std::size_t) index] = value; ++calls[(std::size_t) index]; }
    }
};
struct ProbeEffect final : Effect
{
    float value = .9f;
    int calls = 0;
    void prepare (double) noexcept override {}
    void reset() noexcept override {}
    void process (float*, float*, int, const EffectParams&, double) noexcept override {}
    void setParameter (int index, float v) noexcept override { if (index == 2) { value = v; ++calls; } }
};
void block (patcher::Graph& g)
{
    std::array<float,64> l{}, r{};
    g.process (l.data(),r.data(),nullptr,nullptr,l.data(),r.data(),(int)l.size(),120.0);
}
}

TEST (V9MatrixPatcherDirectParameterFanoutAndNoInitialWrite)
{
    using namespace vfxv9patch;
    using namespace lynx::vfx;
    auto s = defaultMatrix();
    s.routes[1].enabled = true; s.routes[1].base = 100; s.routes[1].depth = -100;
    PatchNode matrix; matrix.generator = true;
    vfx::makeChannel (matrix.channel, Kind::modulationMatrix);
    auto state = vfx::readState (matrix.channel.pluginState).value();
    state.fl = writeMatrix (s); matrix.channel.pluginState = vfx::writeState (state);
    PatchNode plug; plug.generator = true; plug.channel.instrument = InstrumentKind::plugin;
    PatchNode fx; fx.effect.kind = EffectKind::plugin;
    PatcherDoc doc; doc.nodes = { matrix, plug, fx };
    CHECK (patcher::nodePorts (doc.nodes[0]).controlOuts == matrixRouteCount);
    PatchWire from; from.kind = PatchWire::Kind::midi; from.from = patchFromHost; from.to = 0;
    CHECK (patcher::connect (doc,from));
    const auto cable = [&] (int output, int parameter) {
        PatchWire w; w.kind = PatchWire::Kind::control; w.from = 0; w.fromPort = output; w.to = 1; w.toPort = parameter;
        return patcher::connect (doc,w);
    };
    CHECK (cable(0,3) && cable(0,4) && cable(1,5));
    PatchWire curved; curved.kind = PatchWire::Kind::control; curved.from = 0; curved.fromPort = 1;
    curved.to = 2; curved.toPort = 2; curved.curve = { .1f, .9f };
    CHECK (patcher::connect (doc,curved));
    auto invalid = curved; invalid.fromPort = matrixRouteCount;
    CHECK (! patcher::connect (doc,invalid));
    auto generated = doc; generated.rack.emplace_back();
    auto unsupported = curved; unsupported.fromPort = 2;
    CHECK (! patcher::connect (generated,unsupported));
    auto target = std::make_shared<Probe>();
    target->values.fill (.9f);
    auto fxTarget = std::make_shared<ProbeEffect>();
    auto source = std::make_shared<Probe>();
    source->processor = vfx::makeProcessor (Kind::modulationMatrix,state.fl);
    patcher::Factories f;
    f.instrument = [source, target] (const ChannelDef& c) -> std::shared_ptr<Instrument> {
        return c.instrument == InstrumentKind::vfx ? source : target;
    };
    f.effect = [fxTarget] (const EffectSlot&) -> std::shared_ptr<Effect> { return fxTarget; };
    patcher::Graph graph (doc,48000.0,f);
    block(graph);
    CHECK (target->calls[3] == 0 && target->values[3] == .9f && fxTarget->calls == 0);
    graph.controlChangePort(-1,1,0,.25f);
    block(graph); CHECK (target->calls[3] == 0); // previous-piece control contract
    block(graph);
    CHECK (target->values[3] == .25f && target->values[4] == .25f && target->values[5] == .75f);
    CHECK (target->calls[3] == 1 && target->calls[4] == 1 && target->calls[5] == 1);
    CHECK (fxTarget->calls == 1 && std::abs (fxTarget->value - .7f) < .00001f);
    block(graph); CHECK (target->calls[3] == 1); // unchanged direct value does not overwrite manual edits
    graph.allNotesOff(); block(graph); block(graph);
    CHECK (target->calls[3] == 1 && target->values[3] == .25f && fxTarget->calls == 1);
    graph.controlChangePort(-1,1,0,.25f);
    block(graph); block(graph);
    CHECK (target->calls[3] == 2 && target->values[3] == .25f); // rearm even with same input
    s.enabled = false; state.fl = writeMatrix(s);
    doc.nodes[0].channel.pluginState = vfx::writeState(state); graph.takeValues(doc);
    block(graph); block(graph);
    CHECK (target->calls[3] == 2);
    graph.controlChangePort(-1,1,0,.9f);
    block(graph); block(graph);
    CHECK (target->calls[3] == 2 && target->values[3] == .25f && fxTarget->calls == 2);
}
