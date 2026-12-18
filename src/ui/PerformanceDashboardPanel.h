#pragma once

// A single-song surface of existing LYNX controls. No extra playback engine,
// audio routing, project transitions or device-specific MIDI processing.
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <map>
#include <utility>
#include "core/ClipLauncher.h"
#include "core/DetailChain.h"
#include "core/Effects.h"
#include "core/SessionMixer.h"
#include "engine/AudioEngine.h"
#include "ui/Theme.h"
#include "ui/MapMode.h"
#if __has_include("ui/PerformanceOutputPanel.h")
 #include "ui/PerformanceOutputPanel.h"
 #define LYNX_DASHBOARD_HAS_PA 1
#endif

namespace lynx::dashboard
{
inline juce::String text (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
inline std::string effectKey (const EffectSlot& fx)
{
    // Length prefixes avoid ambiguous concatenation; a duplicate signature
    // on one insert is deliberately not assignable as a persistent pin.
    return std::to_string ((int) fx.kind) + ":" + std::to_string (fx.plugin.id.size()) + ":" + fx.plugin.id
         + ":" + fx.title;
}
inline std::string instrumentKey (const ChannelDef& ch)
{
    return std::to_string ((int) ch.instrument) + ":" + ch.plugin.id;
}
inline std::string effectName (const EffectSlot& fx)
{
    if (! fx.title.empty()) return fx.title;
    if (fx.kind == EffectKind::plugin && ! fx.plugin.name.empty()) return fx.plugin.name;
    return effectInfo (fx.kind).name;
}
inline std::string trackName (const Song& song, int track)
{
    if (track >= 0 && track < (int) song.playlistTracks.size() && ! song.playlistTracks[(std::size_t) track].name.empty())
        return song.playlistTracks[(std::size_t) track].name;
    return "Track " + std::to_string (track + 1);
}
inline bool validChannel (const Song& s, int ch) { return ch >= 0 && ch < (int) s.channels.size(); }
inline bool validInsert (const Song& s, int i) { return i > 0 && i < (int) s.mixer.size(); }
inline bool validSlot (const Song& s, int i, int slot)
{
    return validInsert (s, i) && slot >= 0 && slot < (int) s.mixer[(std::size_t) i].effects.size();
}

struct Control
{
    AutomationTarget target;
    std::uint64_t instance = 0;
    std::string name, owner;
    std::optional<Pin> pin;
    bool operator== (const Control&) const = default;
};

// Enumerate the live host's actual automatable parameters (including CLAP
// when hosted through this interface), never assume a vendor's cutoff index.
inline juce::AudioProcessorParameter* pluginParameter (AudioEngine& e, const AutomationTarget& t)
{
    juce::AudioPluginInstance* instance = nullptr;
    if (t.kind == AutomationTargetKind::channelParam)
        if (auto* p = dynamic_cast<PluginInstrument*> (e.getChannelInstrument (t.index).get()); p != nullptr && ! p->hasCrashed())
            instance = &p->getInstance();
    if (t.kind == AutomationTargetKind::effectParam)
        if (auto* p = dynamic_cast<PluginEffect*> (e.getEffect (t.index, t.slot).get()); p != nullptr && ! p->hasCrashed())
            instance = &p->getInstance();
    if (instance == nullptr || t.param < 0 || t.param >= instance->getParameters().size()) return nullptr;
    auto* param = instance->getParameters()[t.param];
    return param != nullptr && param->isAutomatable() ? param : nullptr;
}

inline std::optional<Control> effectControl (AudioEngine& e, int insert, int slot, int param)
{
    const auto& song = e.getSong();
    if (! validSlot (song, insert, slot)) return {};
    const auto& m = song.mixer[(std::size_t) insert];
    const auto& fx = m.effects[(std::size_t) slot];
    Control c { { param < 0 ? AutomationTargetKind::effectMix : AutomationTargetKind::effectParam, insert, slot, std::max (0, param) },
                fx.instance.id, "Mix", m.name, {} };
    if (param >= 0)
    {
        if (fx.kind == EffectKind::plugin)
        {
            if (auto* p = pluginParameter (e, c.target)) c.name = p->getName (128).toStdString();
            else return {};
        }
        else
        {
            const auto& info = effectInfo (fx.kind);
            if (param >= (int) info.params.size() || param >= (int) fx.params.size()) return {};
            c.name = info.params[(std::size_t) param].name;
        }
    }
    Pin pin { param < 0 ? Kind::effectMix : Kind::effectParam, m.name, effectKey (fx), std::max (0, param), c.name };
    if (valid (pin)) c.pin = std::move (pin);
    return c;
}
inline std::optional<Control> instrumentControl (AudioEngine& e, int channel, int param)
{
    const auto& song = e.getSong();
    if (! validChannel (song, channel)) return {};
    const auto& ch = song.channels[(std::size_t) channel];
    if (ch.instrument != InstrumentKind::plugin) return {};
    Control c { { AutomationTargetKind::channelParam, channel, 0, param }, ch.instance.id, {}, ch.name, {} };
    if (auto* p = pluginParameter (e, c.target)) c.name = p->getName (128).toStdString();
    else return {};
    Pin pin { Kind::instrumentParam, ch.name, instrumentKey (ch), param, c.name };
    if (valid (pin)) c.pin = std::move (pin);
    return c;
}
inline std::optional<Control> resolve (AudioEngine& e, const Pin& pin)
{
    const auto& s = e.getSong();
    if (! valid (pin)) return {};
    if (pin.kind == Kind::instrumentParam)
    {
        const auto channel = uniqueIndex (s.channels, [&] (const auto& ch) { return ch.name == pin.owner; });
        if (channel < 0 || instrumentKey (s.channels[(std::size_t) channel]) != pin.device) return {};
        auto c = instrumentControl (e, channel, pin.parameter);
        return c && c->pin == pin ? c : std::nullopt;
    }
    const auto insert = uniqueIndex (s.mixer, [&] (const auto& m) { return m.name == pin.owner; });
    if (! validInsert (s, insert)) return {};
    const auto slot = uniqueIndex (s.mixer[(std::size_t) insert].effects, [&] (const auto& fx) { return effectKey (fx) == pin.device; });
    if (slot < 0) return {};
    auto c = effectControl (e, insert, slot, pin.kind == Kind::effectMix ? -1 : pin.parameter);
    return c && c->pin == pin ? c : std::nullopt;
}
inline bool stillValid (AudioEngine& e, const Control& c)
{
    const auto& t = c.target;
    const auto& s = e.getSong();
    if (t.kind == AutomationTargetKind::mixerVolume || t.kind == AutomationTargetKind::mixerPan)
        return validInsert (s, t.index) && s.mixer[(std::size_t) t.index].name == c.owner;
    const auto now = t.kind == AutomationTargetKind::channelParam ? instrumentControl (e, t.index, t.param)
                   : effectControl (e, t.index, t.slot, t.kind == AutomationTargetKind::effectMix ? -1 : t.param);
    return now && *now == c;
}

class Dashboard final : public juce::Component, private juce::Timer
{
    struct Row final : juce::Component
    {
        juce::Label label;
        juce::Slider value;
        juce::TextButton action;
        std::optional<Control> control;
        bool pinned = false;
        explicit Row (juce::String title)
        {
            addAndMakeVisible (label); addAndMakeVisible (value); addAndMakeVisible (action);
            label.setText (title, juce::dontSendNotification);
            label.setFont (juce::Font (juce::FontOptions (13.0f)));
            value.setSliderStyle (juce::Slider::LinearHorizontal);
            value.setTextBoxStyle (juce::Slider::TextBoxRight, true, 76, 23);
            value.setRange (0.0, 1.0, 0.001);
            value.textFromValueFunction = [] (double x) { return juce::String (x * 100.0, 1) + "%"; };
            value.valueFromTextFunction = [] (const juce::String& s) { return juce::jlimit (0.0, 1.0, s.getDoubleValue() / 100.0); };
            action.setVisible (false);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (3);
            label.setBounds (r.removeFromTop (20));
            if (action.isVisible()) { action.setBounds (r.removeFromRight (58)); r.removeFromRight (5); }
            value.setBounds (r);
        }
    };
    struct DeviceRow final : juce::Component
    {
        juce::TextButton select, bypass;
        std::unique_ptr<Row> mix;
        DeviceRow() { addAndMakeVisible (select); addAndMakeVisible (bypass); }
        void resized() override
        {
            auto r = getLocalBounds().reduced (3);
            auto top = r.removeFromTop (28);
            if (bypass.isVisible()) { bypass.setBounds (top.removeFromRight (62)); top.removeFromRight (4); }
            select.setBounds (top);
            if (mix != nullptr) mix->setBounds (r);
        }
    };

public:
    using TrackList = std::function<std::vector<int>()>;
    Dashboard (AudioEngine& e, int firstTrack, TrackList trackList)
        : engine (e), listTracks (std::move (trackList)), opened (e.getOpenCount()), selected (firstTrack)
    {
        setOpaque (true);
        addAndMakeVisible (title); title.setText ("Performance dashboard", juce::dontSendNotification);
        title.setFont (juce::Font (juce::FontOptions (20.0f)));
        for (auto* b : { &back, &goTrack, &play, &stop, &stopClips, &scene })
            addAndMakeVisible (*b);
        back.setButtonText ("Grid"); back.onClick = [this] { close (-1); };
        goTrack.setButtonText ("Go to track"); goTrack.onClick = [this] { if (projectValid()) close (selected); };
        play.setButtonText ("Play"); play.onClick = [this] { if (projectValid()) engine.play(); };
        stop.setButtonText ("Stop"); stop.onClick = [this] { if (projectValid()) engine.stop(); };
        scene.setButtonText ("Launch scene");
        scene.onClick = [this] { if (projectValid() && onLaunchScene) onLaunchScene(); };
        stopClips.setButtonText ("Stop clips"); stopClips.onClick = [this] {
            if (projectValid()) engine.launcherCommand ({ launcher::Command::Type::stopAll });
        };
#ifdef LYNX_DASHBOARD_HAS_PA
        pa = std::make_unique<performanceoutput::StatusStrip> (engine);
        addAndMakeVisible (*pa);
#endif
        addAndMakeVisible (status);
        status.setFont (juce::Font (juce::FontOptions (12.0f)));
        addAndMakeVisible (outer);
        outer.setViewedComponent (&surface, false);
        outer.setScrollBarsShown (true, true);
        for (auto* c : std::initializer_list<juce::Component*> {
                &tracksTitle, &trackView, &devicesTitle, &deviceView, &trackTitle, &mute, &solo, &stopTrack,
                &arp, &arpDirection, &arpRate, &parametersTitle, &search, &prevPage, &nextPage, &paramView,
                &pinTitle, &pinView, &chainInfo })
            surface.addAndMakeVisible (*c);
        auto setup = [] (juce::Viewport& view, juce::Component& content) {
            view.setViewedComponent (&content, false);
            view.setScrollBarsShown (true, false);
        };
        setup (trackView, trackContent);
        setup (deviceView, deviceContent);
        setup (paramView, paramContent);
        setup (pinView, pinContent);
        tracksTitle.setText ("Tracks", juce::dontSendNotification);
        devicesTitle.setText ("Devices / FX", juce::dontSendNotification);
        parametersTitle.setText ("Parameters", juce::dontSendNotification);
        pinTitle.setText ("Pinned controls  (saved with project)", juce::dontSendNotification);
        for (auto* label : { &tracksTitle, &devicesTitle, &parametersTitle, &pinTitle, &trackTitle })
            label->setFont (juce::Font (juce::FontOptions (15.0f)));
        mute.setButtonText ("Mute"); solo.setButtonText ("Solo"); stopTrack.setButtonText ("Stop clip");
        mute.onClick = [this] { changeMixer (false); };
        solo.onClick = [this] { changeMixer (true); };
        stopTrack.onClick = [this] {
            if (trackValid()) engine.launcherCommand ({ launcher::Command::Type::stopTrack, selected });
        };
        arp.setButtonText ("Arp on/off");
        arp.onClick = [this] {
            if (! channelValid()) return;
            const auto& a = engine.getSong().channels[(std::size_t) channel].arp;
            const auto direction = a.enabled() ? 0 : std::max (1, arpDirection.getSelectedId());
            if (a.enabled()) lastDirection[channelInstance] = a.direction;
            engine.editSong ([=, ch = channel] (Song& s) { s.channels[(std::size_t) ch].arp.direction = direction; });
        };
        for (auto [id, label] : std::initializer_list<std::pair<int, const char*>> {
                {1, "Up"}, {2, "Down"}, {3, "Up/down"}, {4, "Random"}, {5, "Up/down repeat"} })
            arpDirection.addItem (label, id);
        arpDirection.setSelectedId (1, juce::dontSendNotification);
        arpDirection.onChange = [this] {
            if (! channelValid()) return;
            lastDirection[channelInstance] = std::max (1, arpDirection.getSelectedId());
            if (engine.getSong().channels[(std::size_t) channel].arp.enabled())
            {
                const auto direction = arpDirection.getSelectedId();
                engine.editSong ([=, ch = channel] (Song& s) { s.channels[(std::size_t) ch].arp.direction = direction; });
            }
        };
        for (auto [id, label] : std::initializer_list<std::pair<int, const char*>> {
                {1, "1/4"}, {2, "1/8"}, {3, "1/16"}, {4, "1/32"} })
            arpRate.addItem (label, id);
        arpRate.setTextWhenNothingSelected ("Custom rate");
        arpRate.onChange = [this] {
            if (! channelValid() || arpRate.getSelectedId() <= 0) return;
            const float beat = 1.0f / (float) (1 << (arpRate.getSelectedId() - 1));
            engine.editSong ([=, ch = channel] (Song& s) { s.channels[(std::size_t) ch].arp.stepBeats = beat; });
        };
        search.setTextToShowWhenEmpty ("Find cutoff, resonance, mix...", juce::Colours::grey);
        search.onTextChange = [this] { if (! dragging) { page = 0; rebuildParameters(); layoutSurface(); } };
        prevPage.setButtonText ("<"); nextPage.setButtonText (">");
        prevPage.onClick = [this] { if (! dragging && page > 0) { --page; rebuildParameters(); layoutSurface(); } };
        nextPage.onClick = [this] { if (! dragging && page + 1 < pages) { ++page; rebuildParameters(); layoutSurface(); } };
        rebuild();
        startTimerHz (12);
    }
    ~Dashboard() override
    {
        stopTimer();
        if (dragging) engine.endUndoGesture();
        outer.setViewedComponent (nullptr, false);
        for (auto* view : { &trackView, &deviceView, &paramView, &pinView }) view->setViewedComponent (nullptr, false);
    }
    std::function<void(int)> onClose;
    std::function<void()> onLaunchScene;
    std::function<int()> sceneNumber;
    void close (int toTrack)
    {
        if (dragging) { dragging = false; engine.endUndoGesture(); }
        setVisible (false);
        if (onClose) onClose (toTrack);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::colour::bg1);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (8);
        auto top = r.removeFromTop (32);
        back.setBounds (top.removeFromLeft (68));
        top.removeFromLeft (6);
        goTrack.setBounds (top.removeFromLeft (99)); top.removeFromLeft (6);
        auto transport = top;
        if (getWidth() < 850) { title.setBounds (top); transport = r.removeFromTop (31); }
        stopClips.setBounds (transport.removeFromRight (80)); transport.removeFromRight (4);
        scene.setBounds (transport.removeFromRight (102)); transport.removeFromRight (4);
        stop.setBounds (transport.removeFromRight (58)); transport.removeFromRight (4);
        play.setBounds (transport.removeFromRight (58)); transport.removeFromRight (5);
        if (getWidth() >= 850) title.setBounds (transport);
        r.removeFromTop (4);
#ifdef LYNX_DASHBOARD_HAS_PA
        pa->setBounds (r.removeFromBottom (performanceoutput::StatusStrip::height));
#endif
        status.setBounds (r.removeFromBottom (24));
        outer.setBounds (r);
        layoutSurface();
    }
private:
    bool projectValid() const { return engine.getOpenCount() == opened; }
    bool trackValid() const
    {
        if (! projectValid() || selected < 0) return false;
        const auto tracks = listTracks();
        return std::find (tracks.begin(), tracks.end(), selected) != tracks.end()
            && currentTrackKey() == trackKey;
    }
    std::string currentTrackKey() const
    {
        const auto& song = engine.getSong();
        if (selected < 0) return {};
        const auto chain = detailchain::forTrack (song, selected);
        return trackName (song, selected) + ":" + std::to_string (chain.insert) + ":"
             + (validChannel (song, chain.channel) ? std::to_string (song.channels[(std::size_t) chain.channel].instance.id) : "-")
             + ":" + (validInsert (song, chain.insert) ? song.mixer[(std::size_t) chain.insert].name : "-");
    }
    bool channelValid() const
    {
        return trackValid() && validChannel (engine.getSong(), channel)
            && engine.getSong().channels[(std::size_t) channel].instance.id == channelInstance
            && engine.getSong().channels[(std::size_t) channel].instrument != InstrumentKind::audioClip;
    }
    bool insertValid() const
    {
        return trackValid() && validInsert (engine.getSong(), insert)
            && engine.getSong().mixer[(std::size_t) insert].name == insertName;
    }
    void changeMixer (bool isSolo)
    {
        if (! insertValid()) return;
        const auto i = insert;
        engine.editSong ([=] (Song& s) {
            if (isSolo) sessionmixer::solo (s, i, true);
            else sessionmixer::setActive (s, i, ! sessionmixer::isActive (s, i));
        });
    }

    bool writable (const Control& c, bool pinned) const
    {
        if (! projectValid() || ! stillValid (engine, c)) return false;
        if (pinned)
        {
            if (! c.pin) return false;
            const auto now = resolve (engine, *c.pin);
            return now && *now == c;
        }
        return trackValid();
    }
    void write (const Control& c, bool pinned, float value)
    {
        if (! writable (c, pinned) || ! std::isfinite (value)) return;
        const auto& t = c.target;
        value = juce::jlimit (0.0f, 1.0f, value);
        // Hosted parameter controls reuse the existing UI-to-host method;
        // never rebuild the rack on every movement of a CLAP/VST knob.
        if (t.kind == AutomationTargetKind::channelParam)
        {
            if (auto* p = dynamic_cast<PluginInstrument*> (engine.getChannelInstrument (t.index).get()))
                p->setParameterFromUi (t.param, value);
            if (! engine.isModified()) engine.markModified();
        }
        else if (t.kind == AutomationTargetKind::effectParam
                 && engine.getSong().mixer[(std::size_t) t.index].effects[(std::size_t) t.slot].kind == EffectKind::plugin)
        {
            if (auto* p = dynamic_cast<PluginEffect*> (engine.getEffect (t.index, t.slot).get()))
                p->setParameterFromUi (t.param, value);
            if (! engine.isModified()) engine.markModified();
        }
        else if (t.kind == AutomationTargetKind::mixerVolume || t.kind == AutomationTargetKind::mixerPan)
            engine.editLevels ([=] (Song& s) { s.setTargetValue (t, value); });
        else
            engine.editSong ([=] (Song& s) { s.setTargetValue (t, value); });
        engine.noteTweaked (t);
    }
    std::unique_ptr<Row> makeRow (const Control& c, bool pinned = false)
    {
        auto label = c.name;
        if (pinned)
        {
            const auto& song = engine.getSong();
            const auto deviceName = c.target.kind == AutomationTargetKind::channelParam ? std::string ("Instrument")
                                  : validSlot (song, c.target.index, c.target.slot)
                                    ? effectName (song.mixer[(std::size_t) c.target.index].effects[(std::size_t) c.target.slot])
                                    : std::string ("Device");
            label = c.owner + " / " + deviceName + " / " + c.name;
        }
        auto row = std::make_unique<Row> (text (label));
        row->label.setTooltip (text (label));
        row->control = c; row->pinned = pinned;
        mapmode::tag (row->value, remotemap::Target::parameter (c.target));
        row->value.textFromValueFunction = [this, c, pinned] (double v) {
            if (writable (c, pinned))
            {
                if (c.target.kind == AutomationTargetKind::mixerVolume)
                    return text (sessionmixer::volumeText ((float) v)) + " dB";
                if (c.target.kind == AutomationTargetKind::mixerPan)
                {
                    const auto pan = (int) std::lround (200.0 * v - 100.0);
                    return pan == 0 ? juce::String ("C") : juce::String (std::abs (pan)) + (pan < 0 ? " L" : " R");
                }
                if (auto* p = pluginParameter (engine, c.target)) return p->getText ((float) v, 18);
                if (c.target.kind == AutomationTargetKind::effectParam)
                {
                    const auto& song = engine.getSong();
                    const auto& fx = song.mixer[(std::size_t) c.target.index].effects[(std::size_t) c.target.slot];
                    return text (formatEffectParam (fx.kind, c.target.param, (float) v, song.bpm, fx.params));
                }
            }
            return juce::String (v * 100.0, 1) + "%";
        };
        auto* raw = row.get();
        row->value.onDragStart = [this] { if (projectValid()) { dragging = true; engine.beginUndoGesture(); } };
        row->value.onDragEnd = [this, c, pinned] {
            if (dragging) { dragging = false; engine.endUndoGesture(); }
            if (writable (c, pinned)) engine.tweakReleased (c.target);
        };
        row->value.onValueChange = [this, c, pinned, raw] { write (c, pinned, (float) raw->value.getValue()); };
        if (c.target.kind == AutomationTargetKind::mixerVolume)
            row->value.setDoubleClickReturnValue (true, unityFader);
        if (c.target.kind == AutomationTargetKind::mixerPan)
            row->value.setDoubleClickReturnValue (true, 0.5);
        if (c.pin)
        {
            row->action.setVisible (true);
            row->action.setButtonText (pinned ? "Remove" : "Pin");
            row->action.setTooltip ("Pins require a uniquely named insert/channel and device. Edit pins while stopped.");
            row->action.onClick = [this, c, pinned] {
                if (! projectValid() || dragging || engine.getTransport().playing.load() || engine.isCountingIn()) return;
                if (! pinned && (! writable (c, false) || ! resolve (engine, *c.pin))) return;
                auto layout = engine.getSong().performanceDashboard;
                if (pinned ? layout.remove (*c.pin) : layout.add (*c.pin))
                    engine.editSong ([layout = std::move (layout)] (Song& s) { s.performanceDashboard = layout; });
                // Rebuild on the timer, not while a row's button is executing.
            };
        }
        updateRow (*row);
        return row;
    }
    void updateRow (Row& row)
    {
        if (! row.control) return;
        const auto& c = *row.control;
        const bool ok = writable (c, row.pinned);
        const float base = ok ? engine.currentTargetValue (c.target) : -1.0f;
        row.value.setEnabled (base >= 0.0f && std::isfinite (base));
        if (row.value.isEnabled() && ! row.value.isMouseButtonDown())
            row.value.setValue (juce::jlimit (0.0f, 1.0f, (float) engine.getAutomationDisplay().shown (c.target, base)), juce::dontSendNotification);
        if (row.action.isVisible() && c.pin)
        {
            const auto& layout = engine.getSong().performanceDashboard;
            row.action.setEnabled (! engine.getTransport().playing.load() && ! engine.isCountingIn()
                && (row.pinned || (ok && resolve (engine, *c.pin).has_value() && ! layout.contains (*c.pin) && layout.pins().size() < Layout::maxPins)));
            if (! row.pinned) row.action.setButtonText (layout.contains (*c.pin) ? "Pinned" : "Pin");
        }
    }
    std::string structure() const
    {
        auto result = engine.getSong().performanceDashboard.toText() + currentTrackKey();
        const auto& s = engine.getSong();
        for (const int t : listTracks()) result += std::to_string (t) + ":" + trackName (s, t) + "\n";
        if (selected >= 0)
        {
            const auto chain = detailchain::forTrack (s, selected);
            if (validInsert (s, chain.insert))
                for (const auto& fx : s.mixer[(std::size_t) chain.insert].effects)
                    result += effectKey (fx) + ":" + std::to_string (fx.instance.id) + "\n";
            if (validChannel (s, chain.channel))
                result += instrumentKey (s.channels[(std::size_t) chain.channel]);
        }
        // Pins may become missing or reorder on another track.
        for (const auto& pin : s.performanceDashboard.pins())
            if (const auto c = resolve (engine, pin))
                result += ":" + std::to_string (c->target.index) + ":" + std::to_string (c->target.slot) + ":" + std::to_string (c->instance);
            else result += ":missing";
        return result;
    }

    void rebuild()
    {
        if (! projectValid()) return;
        const auto tracks = listTracks();
        if (std::find (tracks.begin(), tracks.end(), selected) == tracks.end())
            selected = tracks.empty() ? -1 : tracks.front();
        trackKey = currentTrackKey();
        const auto& song = engine.getSong();
        const auto chain = selected >= 0 ? detailchain::forTrack (song, selected) : detailchain::forTrack (song, 0);
        insert = selected >= 0 && validInsert (song, chain.insert) ? chain.insert : -1;
        channel = selected >= 0 && validChannel (song, chain.channel) ? chain.channel : -1;
        channelInstance = channel >= 0 ? song.channels[(std::size_t) channel].instance.id : 0;
        insertName = insert >= 0 ? song.mixer[(std::size_t) insert].name : "";
        trackTitle.setText (selected >= 0 ? text (trackName (song, selected)) : "No visible track", juce::dontSendNotification);
        trackButtons.clear();
        displayedTracks = tracks;
        for (const int t : tracks)
        {
            auto b = std::make_unique<juce::TextButton> (text (trackName (song, t)));
            b->setToggleState (t == selected, juce::dontSendNotification);
            b->onClick = [this, t] { if (projectValid() && ! dragging) { pendingTrack = t; } };
            trackContent.addAndMakeVisible (*b);
            trackButtons.push_back (std::move (b));
        }
        levelRows.clear(); deviceRows.clear();
        if (insert >= 0)
        {
            for (auto [kind, label] : std::initializer_list<std::pair<AutomationTargetKind, const char*>> {
                    {AutomationTargetKind::mixerVolume, "Volume"}, {AutomationTargetKind::mixerPan, "Pan"} })
            {
                auto row = makeRow ({ { kind, insert }, 0, label, insertName, {} });
                deviceContent.addAndMakeVisible (*row); levelRows.push_back (std::move (row));
            }
        }
        if (channel >= 0 && song.channels[(std::size_t) channel].instrument == InstrumentKind::plugin)
        {
            auto d = std::make_unique<DeviceRow>();
            d->select.setButtonText ("Instrument: " + text (song.channels[(std::size_t) channel].name));
            d->select.onClick = [this] { if (channelValid() && ! dragging) { selectedDevice = -1; page = 0; rebuildParameters(); layoutSurface(); } };
            d->bypass.setVisible (false);
            deviceContent.addAndMakeVisible (*d); deviceRows.push_back (std::move (d));
        }
        if (insert >= 0)
        {
            const auto& effects = song.mixer[(std::size_t) insert].effects;
            for (int slot = 0; slot < (int) effects.size(); ++slot)
            {
                const auto& fx = effects[(std::size_t) slot];
                auto d = std::make_unique<DeviceRow>();
                d->select.setButtonText (text (effectName (fx)));
                const auto id = fx.instance.id;
                d->select.onClick = [this, slot, id] {
                    if (! dragging && insertValid() && validSlot (engine.getSong(), insert, slot)
                        && engine.getSong().mixer[(std::size_t) insert].effects[(std::size_t) slot].instance.id == id)
                    { selectedDevice = slot; page = 0; rebuildParameters(); layoutSurface(); }
                };
                d->bypass.setButtonText (fx.enabled ? "On" : "Off");
                d->bypass.onClick = [this, slot, id] {
                    if (! insertValid() || ! validSlot (engine.getSong(), insert, slot)
                        || engine.getSong().mixer[(std::size_t) insert].effects[(std::size_t) slot].instance.id != id) return;
                    engine.editSong ([i = insert, slot] (Song& s) {
                        auto& f = s.mixer[(std::size_t) i].effects[(std::size_t) slot]; f.enabled = ! f.enabled;
                    });
                };
                if (auto c = effectControl (engine, insert, slot, -1))
                {
                    d->mix = makeRow (*c);
                    d->addAndMakeVisible (*d->mix);
                }
                deviceContent.addAndMakeVisible (*d); deviceRows.push_back (std::move (d));
            }
        }
        if (selectedDevice >= 0 && ! validSlot (song, insert, selectedDevice)) selectedDevice = -1;
        if (selectedDevice < 0 && !(channel >= 0 && song.channels[(std::size_t) channel].instrument == InstrumentKind::plugin)
            && validSlot (song, insert, 0)) selectedDevice = 0;
        rebuildParameters();
        rebuildPins();
        signature = structure();
        lastStamp = engine.getSongStamp();
        refreshControls();
        layoutSurface();
    }
    void rebuildParameters()
    {
        if (! projectValid() || dragging) return;
        paramRows.clear();
        const auto& s = engine.getSong();
        std::vector<Control> controls;
        const auto query = search.getText().trim().toLowerCase();
        auto add = [&] (std::optional<Control> c) {
            if (c && (query.isEmpty() || text (c->name).toLowerCase().contains (query))) controls.push_back (*c);
        };
        if (selectedDevice >= 0 && validSlot (s, insert, selectedDevice))
        {
            const auto& fx = s.mixer[(std::size_t) insert].effects[(std::size_t) selectedDevice];
            parametersTitle.setText (text (effectName (fx)), juce::dontSendNotification);
            int count = 0;
            if (fx.kind == EffectKind::plugin)
            {
                if (auto* p = dynamic_cast<PluginEffect*> (engine.getEffect (insert, selectedDevice).get()); p != nullptr && ! p->hasCrashed())
                    count = std::min (4096, p->getInstance().getParameters().size());
            }
            else count = (int) effectInfo (fx.kind).params.size();
            for (int i = 0; i < count; ++i) add (effectControl (engine, insert, selectedDevice, i));
        }
        else if (validChannel (s, channel))
        {
            parametersTitle.setText ("Instrument parameters", juce::dontSendNotification);
            if (auto* p = dynamic_cast<PluginInstrument*> (engine.getChannelInstrument (channel).get()); p != nullptr && ! p->hasCrashed())
                for (int i = 0; i < std::min (4096, p->getInstance().getParameters().size()); ++i) add (instrumentControl (engine, channel, i));
        }
        else parametersTitle.setText ("No device selected", juce::dontSendNotification);
        constexpr int perPage = 16;
        pages = std::max (1, ((int) controls.size() + perPage - 1) / perPage);
        page = juce::jlimit (0, pages - 1, page);
        prevPage.setEnabled (page > 0); nextPage.setEnabled (page + 1 < pages);
        for (int i = page * perPage; i < std::min ((int) controls.size(), (page + 1) * perPage); ++i)
        {
            auto row = makeRow (controls[(std::size_t) i]);
            paramContent.addAndMakeVisible (*row); paramRows.push_back (std::move (row));
        }
        paramView.setViewPosition (0, 0);
    }
    void rebuildPins()
    {
        pinRows.clear();
        for (const auto& pin : engine.getSong().performanceDashboard.pins())
        {
            std::unique_ptr<Row> row;
            if (const auto c = resolve (engine, pin)) row = makeRow (*c, true);
            else
            {
                row = std::make_unique<Row> (text (pin.owner + " / " + pin.parameterName + " (unavailable)"));
                row->value.setEnabled (false);
                row->action.setVisible (true); row->action.setButtonText ("Remove");
                row->action.onClick = [this, pin] {
                    if (! projectValid() || dragging || engine.getTransport().playing.load() || engine.isCountingIn()) return;
                    auto layout = engine.getSong().performanceDashboard;
                    if (layout.remove (pin)) engine.editSong ([layout = std::move (layout)] (Song& s) { s.performanceDashboard = layout; });
                };
            }
            pinContent.addAndMakeVisible (*row); pinRows.push_back (std::move (row));
        }
    }
    void refreshControls()
    {
        if (! projectValid()) return;
        mute.setEnabled (insertValid()); solo.setEnabled (insertValid());
        stopTrack.setEnabled (trackValid()); goTrack.setEnabled (trackValid());
        if (insertValid())
        {
            const auto& s = engine.getSong();
            const auto& m = s.mixer[(std::size_t) insert];
            mute.setToggleState (! sessionmixer::isActive (s, insert), juce::dontSendNotification);
            solo.setToggleState (m.solo, juce::dontSendNotification);
        }
        arp.setEnabled (channelValid()); arpDirection.setEnabled (channelValid()); arpRate.setEnabled (channelValid());
        if (channelValid())
        {
            const auto& a = engine.getSong().channels[(std::size_t) channel].arp;
            arp.setToggleState (a.enabled(), juce::dontSendNotification);
            if (a.enabled()) lastDirection[channelInstance] = juce::jlimit (1, 5, a.direction);
            const auto found = lastDirection.find (channelInstance);
            arpDirection.setSelectedId (found == lastDirection.end() ? 1 : found->second, juce::dontSendNotification);
            int rate = 0;
            for (int j = 1; j <= 4; ++j) if (std::abs (a.stepBeats - 1.0f / (float) (1 << (j - 1))) < 0.00001f) rate = j;
            arpRate.setSelectedId (rate, juce::dontSendNotification);
        }
        const auto* state = engine.launcherState();
        for (std::size_t k = 0; k < trackButtons.size() && k < displayedTracks.size(); ++k)
        {
            const int track = displayedTracks[k];
            auto label = text (trackName (engine.getSong(), track));
            if (state != nullptr && track >= 0 && track < launcher::maxTracks)
            {
                const auto& v = state->tracks[(std::size_t) track];
                if (v.recording.load (std::memory_order_relaxed) >= 0) label = "REC  " + label;
                else if (v.playing.load (std::memory_order_relaxed) >= 0) label = "PLAY  " + label;
                else if (v.pending.load (std::memory_order_relaxed) >= 0) label = "WAIT  " + label;
            }
            trackButtons[k]->setButtonText (label);
        }
        int slot = 0;
        for (auto& d : deviceRows)
        {
            if (d->mix)
            {
                auto& row = *d->mix;
                updateRow (row);
                if (row.control && writable (*row.control, false))
                {
                    const auto& fx = engine.getSong().mixer[(std::size_t) row.control->target.index].effects[(std::size_t) row.control->target.slot];
                    d->bypass.setButtonText (fx.enabled ? "On" : "Off");
                    d->bypass.setToggleState (fx.enabled, juce::dontSendNotification);
                }
                d->select.setToggleState (selectedDevice == slot++, juce::dontSendNotification);
            }
            else d->select.setToggleState (selectedDevice == -1, juce::dontSendNotification);
        }
        for (auto& row : levelRows) updateRow (*row);
        for (auto& row : paramRows) updateRow (*row);
        for (auto& row : pinRows)
        {
            if (row->control) updateRow (*row);
            else row->action.setEnabled (! engine.getTransport().playing.load() && ! engine.isCountingIn());
        }
        chainInfo.setText (insertValid() ? "Insert: " + text (insertName) : "No single non-master insert", juce::dontSendNotification);
        const auto playing = engine.getTransport().playing.load();
        play.setEnabled (! playing);
        scene.setEnabled ((bool) onLaunchScene);
        if (sceneNumber) scene.setButtonText ("Scene " + juce::String (sceneNumber()) + " >");
        status.setText ((playing ? juce::String ("PLAYING") : juce::String ("STOPPED")) + "  |  "
            + (playing ? "Pin editing locked during playback." : "Pin any uniquely named device parameter; save the project/template.")
            + "  |  " + juce::String ((int) pinRows.size()) + "/12 pins", juce::dontSendNotification);
    }
    void layoutSurface()
    {
        const int w = std::max (920, outer.getWidth() - 16), h = std::max (470, outer.getHeight() - 16);
        surface.setSize (w, h);
        auto r = surface.getLocalBounds().reduced (4);
        auto left = r.removeFromLeft (170); r.removeFromLeft (8);
        tracksTitle.setBounds (left.removeFromTop (26)); trackView.setBounds (left);
        auto middle = r.removeFromLeft (std::max (270, r.getWidth() * 40 / 100)); r.removeFromLeft (8);
        trackTitle.setBounds (middle.removeFromTop (26));
        auto tops = middle.removeFromTop (27);
        mute.setBounds (tops.removeFromLeft (68)); tops.removeFromLeft (4);
        solo.setBounds (tops.removeFromLeft (68)); tops.removeFromLeft (4); stopTrack.setBounds (tops);
        middle.removeFromTop (4);
        auto arps = middle.removeFromTop (27);
        arp.setBounds (arps.removeFromLeft (93)); arps.removeFromLeft (4);
        arpRate.setBounds (arps.removeFromRight (65)); arps.removeFromRight (4); arpDirection.setBounds (arps);
        chainInfo.setBounds (middle.removeFromTop (23));
        devicesTitle.setBounds (middle.removeFromTop (23)); deviceView.setBounds (middle);
        auto params = r.removeFromTop (std::max (214, r.getHeight() * 55 / 100));
        parametersTitle.setBounds (params.removeFromTop (26));
        auto tools = params.removeFromTop (28);
        nextPage.setBounds (tools.removeFromRight (29)); prevPage.setBounds (tools.removeFromRight (29)); tools.removeFromRight (4);
        search.setBounds (tools); paramView.setBounds (params);
        r.removeFromTop (8); pinTitle.setBounds (r.removeFromTop (27)); pinView.setBounds (r);

        const int tw = std::max (1, trackView.getWidth() - 15);
        int y = 0;
        for (auto& b : trackButtons) { b->setBounds (2, y, tw - 4, 33); y += 37; }
        trackContent.setSize (tw, std::max (1, y));
        const int dw = std::max (1, deviceView.getWidth() - 15); y = 0;
        for (auto& row : levelRows) { row->setBounds (0, y, dw, 54); y += 56; }
        for (auto& d : deviceRows) { const int height = d->mix ? 87 : 34; d->setBounds (0, y, dw, height); y += height + 4; }
        deviceContent.setSize (dw, std::max (1, y));
        auto place = [] (juce::Viewport& view, juce::Component& content, auto& rows) {
            const int width = std::max (1, view.getWidth() - 15);
            int y = 0;
            for (auto& row : rows) { row->setBounds (0, y, width, 54); y += 56; }
            content.setSize (width, std::max (1, y));
        };
        place (paramView, paramContent, paramRows); place (pinView, pinContent, pinRows);
    }
    void timerCallback() override
    {
        if (! isShowing()) return;
        if (! projectValid()) { close (-1); return; }
        if (! dragging && pendingTrack >= 0) { selected = std::exchange (pendingTrack, -1); selectedDevice = -1; page = 0; rebuild(); }
        else if (! dragging && lastStamp != engine.getSongStamp())
        {
            lastStamp = engine.getSongStamp();
            if (signature != structure()) rebuild();
            else refreshControls();
        }
        else refreshControls();
    }

    AudioEngine& engine;
    TrackList listTracks;
    const std::uint64_t opened;
    int selected = -1, pendingTrack = -1, insert = -1, channel = -1, selectedDevice = -1, page = 0, pages = 1;
    std::uint64_t channelInstance = 0;
    std::string trackKey, insertName, signature;
    std::vector<int> displayedTracks;
    std::map<std::uint64_t, int> lastDirection;
    std::uint64_t lastStamp = 0;
    bool dragging = false;
    juce::Label title, status, tracksTitle, trackTitle, devicesTitle, parametersTitle, pinTitle, chainInfo;
    juce::TextButton back, goTrack, play, stop, stopClips, scene, mute, solo, stopTrack, arp, prevPage, nextPage;
    juce::ComboBox arpDirection, arpRate;
    juce::TextEditor search;
    juce::Component surface, trackContent, deviceContent, paramContent, pinContent;
    juce::Viewport outer, trackView, deviceView, paramView, pinView;
    std::vector<std::unique_ptr<juce::TextButton>> trackButtons;
    std::vector<std::unique_ptr<Row>> levelRows, paramRows, pinRows;
    std::vector<std::unique_ptr<DeviceRow>> deviceRows;
#ifdef LYNX_DASHBOARD_HAS_PA
    std::unique_ptr<performanceoutput::StatusStrip> pa;
#endif
};
} // namespace lynx::dashboard
#ifdef LYNX_DASHBOARD_HAS_PA
 #undef LYNX_DASHBOARD_HAS_PA
#endif
