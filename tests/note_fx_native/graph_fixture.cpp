#include "core/Instruments.h"
#include "core/Effects.h"
#include "core/FacetEq.h"
#include "core/LynxVerbs.h"
#include "core/ControlSurface.h"
#include "core/MidiControls.h"
#include "core/XyController.h"
#include "core/VfxScript.h"
#include <cstdlib>
namespace lynx {
HostTimeline& hostTimeline() noexcept { static HostTimeline t; return t; }
bool declaredTails() noexcept { return false; }
namespace facet { bool listensToTarget(const EffectParams&) noexcept { std::abort(); } }
namespace verbs { bool atriumDense(const EffectParams&) noexcept { std::abort(); } }
namespace surface { int firstOutput(const std::vector<SurfaceControl>&,int) noexcept { std::abort(); } }
namespace midictl { MidiOutSettings parseMidiOut(const std::vector<std::uint8_t>&) noexcept { std::abort(); } }
namespace xy { int axesOf(EffectKind) noexcept { std::abort(); } }
namespace vfx::script { std::shared_ptr<const Info> describe(const ScriptSettings&) { std::abort(); } }
}
namespace lynx { const EffectInfo& effectInfo (EffectKind) { std::abort(); } }
