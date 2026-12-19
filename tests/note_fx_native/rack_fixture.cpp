#include "core/Effects.h"
#include <cassert>
namespace lynx {
EffectSlot makeEffectSlot (EffectKind kind) {
    assert (kind == EffectKind::rackMixer);
    EffectSlot slot;
    slot.kind = kind;
    return slot;
}
}
