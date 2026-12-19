#pragma once

// Project-side Note FX locators. Top-level VFX channels and first-level VFX
// nodes in a channel Patcher (including instrument/MIDI racks). Never uses a
// saved slot index or a raw running-plugin pointer as a persistent identity.
#include "core/Song.h"
#include "core/NoteFxPerformance.h"

namespace lynx::dashboard::noteFx
{
namespace param = vfx::performance;

struct Address
{
    int channel = -1, node = -1; // -1 = standalone channel
    std::uint64_t root = 0, instance = 0;
    Pin pin;
    bool operator== (const Address&) const = default;
};

inline const ChannelDef* locate (const Song& song, int channel, int node)
{
    if (channel < 0 || channel >= (int) song.channels.size()) return nullptr;
    const auto& c = song.channels[(std::size_t) channel];
    if (node == -1) return c.instrument == InstrumentKind::vfx ? &c : nullptr;
    if (node < 0 || c.instrument != InstrumentKind::patcher || node >= (int) c.patcher.nodes.size()) return nullptr;
    const auto& n = c.patcher.nodes[(std::size_t) node];
    return n.generator && n.channel.instrument == InstrumentKind::vfx ? &n.channel : nullptr;
}
inline std::string key (const Song& song, int channel, int node, vfx::Kind kind)
{
    const auto* c = locate (song, channel, node);
    if (! c) return {};
    const auto prefix = std::string (node < 0 ? "NoteFX:channel:" : "NoteFX:node:") + std::to_string ((int) kind);
    if (node < 0) return prefix;
    const auto& n = song.channels[(std::size_t) channel].patcher.nodes[(std::size_t) node];
    return prefix + ":" + std::to_string (n.label.size()) + ":" + n.label + ":" + c->name;
}
inline std::string name (const Song& song, int channel, int node)
{
    const auto* c = locate (song, channel, node);
    if (! c) return {};
    auto s = vfx::readState (c->pluginState);
    if (! s) return {};
    const auto kind = std::string (vfx::flName (s->kind));
    if (node < 0) return kind;
    const auto& n = song.channels[(std::size_t) channel].patcher.nodes[(std::size_t) node];
    const auto label = n.label.empty() ? c->name : n.label;
    return label.empty() || label == kind ? kind : label + " (" + kind + ")";
}
inline std::vector<int> nodes (const Song& song, int channel)
{
    std::vector<int> result;
    if (channel < 0 || channel >= (int) song.channels.size()) return result;
    const auto& c = song.channels[(std::size_t) channel];
    const auto add = [&] (int n) {
        if (const auto* device = locate (song, channel, n))
            if (const auto state = vfx::readState (device->pluginState); state && ! param::parameters (state->kind).empty())
                result.push_back (n);
    };
    add (-1);
    if (c.instrument == InstrumentKind::patcher)
        for (int n = 0; n < (int) c.patcher.nodes.size(); ++n) add (n);
    return result;
}
inline std::optional<Address> address (const Song& song, int channel, int node, int id)
{
    const auto* c = locate (song, channel, node);
    if (! c) return {};
    const auto s = vfx::readState (c->pluginState);
    if (! s) return {};
    const auto p = param::parameter (s->kind, id);
    if (! p || ! param::value (*s, id)) return {};
    const auto& top = song.channels[(std::size_t) channel];
    Pin pin { p->toggle ? Kind::noteFxSwitch : Kind::noteFxParam, top.name, key (song, channel, node, s->kind), id, p->name };
    if (! valid (pin)) return {};
    return Address { channel, node, top.instance.id, c->instance.id, std::move (pin) };
}
inline std::optional<Address> resolve (const Song& song, const Pin& pin)
{
    if (! valid (pin) || ! isNoteFx (pin.kind)) return {};
    const int channel = uniqueIndex (song.channels, [&] (const auto& c) { return c.name == pin.owner; });
    if (channel < 0) return {};
    std::optional<Address> result;
    for (const int node : nodes (song, channel))
        if (auto a = address (song, channel, node, pin.parameter); a && a->pin == pin)
        {
            if (result) return {}; // duplicated selector: fail closed
            result = std::move (a);
        }
    return result;
}
inline bool stillValid (const Song& song, const Address& a)
{
    const auto now = address (song, a.channel, a.node, a.pin.parameter);
    return now && *now == a;
}
inline std::optional<param::Parameter> descriptor (const Song& song, const Address& a)
{
    if (! stillValid (song, a)) return {};
    const auto* c = locate (song, a.channel, a.node);
    if (const auto s = vfx::readState (c->pluginState)) return param::parameter (s->kind, a.pin.parameter);
    return {};
}
inline float value (const Song& song, const Address& a)
{
    if (! stillValid (song, a)) return -1.0f;
    const auto* c = locate (song, a.channel, a.node);
    if (const auto s = vfx::readState (c->pluginState)) return param::value (*s, a.pin.parameter).value_or (-1.0f);
    return -1.0f;
}
inline bool set (Song& song, const Address& a, float v)
{
    if (! stillValid (song, a)) return false;
    const auto* c = locate (std::as_const (song), a.channel, a.node);
    auto s = vfx::readState (c->pluginState);
    if (! s || ! param::set (*s, a.pin.parameter, v)) return false;
    auto bytes = vfx::writeState (*s);
    if (static_cast<const std::vector<std::uint8_t>&> (c->pluginState) == bytes) return true;
    auto& top = song.channels[(std::size_t) a.channel];
    auto& device = a.node < 0 ? top : top.patcher.nodes[(std::size_t) a.node].channel;
    device.pluginState = std::move (bytes);
    return true;
}
} // namespace lynx::dashboard::noteFx
