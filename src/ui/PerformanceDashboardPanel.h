#pragma once
#include "core/PerformanceMacroSlew.h"

// A performance surface of existing LYNX controls. No extra playback engine,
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
#include "core/NoteFxDashboard.h"
#include "core/NoteFxPerformanceTemplate.h"
#include "core/Effects.h"
#include "core/SessionMixer.h"
#include "core/PerformanceDashboardNavigation.h"
#include "ui/PerformanceDashboardMacroEditor.h"
#include "ui/PerformanceDashboardMidiPanel.h"
#include "ui/PerformanceMixerPanel.h"
#include "engine/AudioEngine.h"
#include "ui/Theme.h"
#include "ui/MapMode.h"
#include "ui/MainComponent.h"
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
    std::optional<noteFx::Address> note; // synthetic target is UI-local, never automation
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
inline std::optional<Control> mixerControl (AudioEngine& e, int insert, Kind kind)
{
    if (! validInsert (e.getSong(), insert) || (kind != Kind::mixerVolume && kind != Kind::mixerPan)) return {};
    const auto& m = e.getSong().mixer[(std::size_t) insert];
    const bool volume = kind == Kind::mixerVolume;
    Control c { { volume ? AutomationTargetKind::mixerVolume : AutomationTargetKind::mixerPan, insert },
                0, volume ? "Volume" : "Pan", m.name, {} };
    Pin p { kind, m.name, "Mixer", 0, c.name };
    if (valid (p)) c.pin = std::move (p);
    return c;
}
inline std::optional<Control> effectSwitch (AudioEngine& e, int insert, int slot)
{
    auto c = effectControl (e, insert, slot, -1);
    if (! c) return {};
    c->target.kind = AutomationTargetKind::none; c->name = "Enabled";
    if (c->pin) { c->pin->kind = Kind::effectEnabled; c->pin->parameterName = c->name; }
    return c;
}
inline std::optional<Control> arpSwitch (AudioEngine& e, int channel)
{
    const auto& s = e.getSong();
    if (! validChannel (s, channel)) return {};
    const auto& ch = s.channels[(std::size_t) channel];
    if (ch.instrument == InstrumentKind::audioClip) return {};
    Control c { { AutomationTargetKind::none, channel }, ch.instance.id, "Arp", ch.name, {} };
    Pin p { Kind::arpEnabled, ch.name, instrumentKey (ch), 0, c.name };
    if (valid (p)) c.pin = std::move (p);
    return c;
}
inline Control noteControl (const noteFx::Address& a)
{
    return { { AutomationTargetKind::none, a.channel, a.node, a.pin.parameter },
             a.instance, a.pin.parameterName, a.pin.owner, a.pin, a };
}
inline bool switchControl (const Control& c)
{
    // Native note controls have their own semantic identity and state path.
    return c.note ? isSwitch (c.note->pin.kind) : c.target.kind == AutomationTargetKind::none;
}
inline int noteSelection (int node) { return -3 - node; } // standalone = -2; first node = -3
inline int selectedNoteNode (int selected) { return -3 - selected; }
inline bool macroControl (const Control& c)
{
    return ! switchControl (c) && (! c.note || noteFx::param::macroAllowed (c.note->pin.parameter));
}
inline bool setModelControl (Song& s, const Control& c, float value)
{
    return c.note ? noteFx::set (s, *c.note, value) : s.setTargetValue (c.target, value);
}
inline std::optional<Control> resolve (AudioEngine& e, const Pin& pin)
{
    const auto& s = e.getSong();
    if (! valid (pin)) return {};
    if (isNoteFx (pin.kind))
    {
        if (const auto a = noteFx::resolve (s, pin)) return noteControl (*a);
        return {};
    }
    if (pin.kind == Kind::instrumentParam || pin.kind == Kind::arpEnabled)
    {
        const auto channel = uniqueIndex (s.channels, [&] (const auto& ch) { return ch.name == pin.owner; });
        if (channel < 0 || instrumentKey (s.channels[(std::size_t) channel]) != pin.device) return {};
        auto c = pin.kind == Kind::arpEnabled ? arpSwitch (e, channel) : instrumentControl (e, channel, pin.parameter);
        return c && c->pin == pin ? c : std::nullopt;
    }
    const auto insert = uniqueIndex (s.mixer, [&] (const auto& m) { return m.name == pin.owner; });
    if (! validInsert (s, insert)) return {};
    if (pin.kind == Kind::mixerVolume || pin.kind == Kind::mixerPan)
    {
        auto c = mixerControl (e, insert, pin.kind);
        return c && c->pin == pin ? c : std::nullopt;
    }
    const auto slot = uniqueIndex (s.mixer[(std::size_t) insert].effects, [&] (const auto& fx) { return effectKey (fx) == pin.device; });
    if (slot < 0) return {};
    auto c = pin.kind == Kind::effectEnabled ? effectSwitch (e, insert, slot)
           : effectControl (e, insert, slot, pin.kind == Kind::effectMix ? -1 : pin.parameter);
    return c && c->pin == pin ? c : std::nullopt;
}
inline bool stillValid (AudioEngine& e, const Control& c)
{
    const auto& t = c.target;
    if (c.note) return noteFx::stillValid (e.getSong(), *c.note);
    if (switchControl (c))
    {
        const auto now = c.name == "Arp" ? arpSwitch (e, t.index) : effectSwitch (e, t.index, t.slot);
        return now && *now == c;
    }
    if (t.kind == AutomationTargetKind::mixerVolume || t.kind == AutomationTargetKind::mixerPan)
    {
        const auto now = mixerControl (e, t.index, t.kind == AutomationTargetKind::mixerVolume ? Kind::mixerVolume : Kind::mixerPan);
        return now && *now == c;
    }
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
        juce::TextButton action, toggle, up, down;
        std::optional<Pin> orderedPin;
        std::optional<Control> control;
        bool pinned = false;
        int macroSlot = -1;
        bool ownsGesture = false;
        Macro macroDefinition;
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
            addChildComponent (toggle); addChildComponent (up); addChildComponent (down);
            action.setVisible (false);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (3);
            label.setBounds (r.removeFromTop (20));
            if (action.isVisible()) { action.setBounds (r.removeFromRight (58)); r.removeFromRight (5); }
            if (up.isVisible()) { down.setBounds (r.removeFromRight (25)); up.setBounds (r.removeFromRight (25)); r.removeFromRight (4); }
            value.setBounds (r); toggle.setBounds (r);
        }
    };
    struct DeviceRow final : juce::Component
    {
        juce::TextButton select;
        std::unique_ptr<Row> mix, enabled;
        int noteDevice = -1; // <= -2: native Note FX selection
        DeviceRow() { addAndMakeVisible (select); }
        void resized() override
        {
            auto r = getLocalBounds().reduced (3);
            auto top = r.removeFromTop (28);
            select.setBounds (top);
            if (enabled != nullptr) enabled->setBounds (r.removeFromTop (54));
            if (mix != nullptr) mix->setBounds (r);
        }
    };

public:
    using TrackList = std::function<std::vector<int>()>;
    Dashboard (AudioEngine& e, int firstTrack, TrackList trackList)
        : engine (e), listTracks (std::move (trackList)), opened (e.getOpenCount()), selected (firstTrack), midiPanel (e), performanceMixer (e)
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
        scene.onClick = [this] { if (projectValid() && ! macroEditing && ! midiEditing && onLaunchScene) onLaunchScene(); };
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
                &pinTitle, &pinView, &chainInfo, &nowLabel, &nextLabel, &sceneLabel,
                &previousSong, &restartSong, &nextSong, &setListButton, &previousScene, &nextScene, &pinFocusButton,
                &bankName, &renameBank, &editMacros, &copyLayout, &pasteLayout, &cancelPaste, &macroEditor,
                &snapshotName, &captureSnapshot, &recallSnapshot, &cancelRecall, &clearSnapshot, &copySetup, &noteFxTemplate,
                &midiArm, &midiSetup, &midiPanel, &mixerButton, &performanceMixer, &macroSlew })
            surface.addAndMakeVisible (*c);
        previousSong.setButtonText ("Previous song"); restartSong.setButtonText ("Restart"); nextSong.setButtonText ("Next song");
        previousSong.onClick = [this] { requestStep (-1); };
        restartSong.onClick = [this] { requestStep (0); };
        nextSong.onClick = [this] { requestStep (1); };
        setListButton.setButtonText ("Set list");
        setListButton.onClick = [this] { if (auto* main = host()) main->showSetListWindow(); };
        previousScene.setButtonText ("<"); nextScene.setButtonText (">");
        previousScene.onClick = [this] { if (projectValid() && ! macroEditing && ! midiEditing && onSelectScene) onSelectScene (-1); };
        nextScene.onClick = [this] { if (projectValid() && ! macroEditing && ! midiEditing && onSelectScene) onSelectScene (1); };
        pinFocusButton.setButtonText ("Pins only");
        pinFocusButton.onClick = [this] {
            if (dragging || macroEditing || midiEditing) return;
            clearPaste(); clearRecall();
            if (mixerMode) { setMixerMode (false); pinFocus = true; }
            else pinFocus = ! pinFocus;
            pinFocusButton.setButtonText (pinFocus ? "All controls" : "Pins only");
            layoutSurface();
        };
        mixerButton.setButtonText ("Mixer");
        mixerButton.setTooltip ("Show the performance mixer alongside pinned controls");
        mixerButton.onClick = [this] {
            if (! projectValid() || dragging || macroEditing || midiEditing) return;
            setMixerMode (! mixerMode);
        };
        performanceMixer.setVisible (false);
        performanceMixer.canChange = [this] {
            return projectValid() && mixerMode && ! macroEditing && ! midiEditing
                && (! dragging || performanceMixer.dragging())
                && ! engine.isBouncing() && ! engine.isCountingIn();
        };
        performanceMixer.beginGesture = [this] {
            if (! projectValid() || dragging || ! mixerMode || macroEditing || midiEditing
                || engine.isBouncing() || engine.isCountingIn()) return false;
            clearPaste(); clearRecall(); midiPanel.resetPickup();
            dragging = true; engine.beginUndoGesture(); return true;
        };
        performanceMixer.endGesture = [this] {
            if (dragging) { dragging = false; engine.endUndoGesture(); }
            midiPanel.resetPickup();
        };
        performanceMixer.gridTrackForInsert = [this] (int mixerInsert) {
            if (! projectValid()) return -1;
            int match = -1;
            for (const int track : listTracks())
                if (detailchain::forTrack (engine.getSong(), track).insert == mixerInsert)
                {
                    if (match >= 0) return -1; // shared insert: don't pick an arbitrary track
                    match = track;
                }
            return match;
        };
        performanceMixer.onDevices = [this] (int track) {
            if (projectValid() && ! dragging)
            { pendingTrack = track; leaveMixerPending = true; }
        };
        for (int i = 0; i < Layout::bankCount; ++i)
        {
            auto& b = bankButtons[(std::size_t) i];
            surface.addAndMakeVisible (b);
            b.onClick = [this, i] { selectBank (i); };
        }
        for (int i = 0; i < Layout::snapshotCount; ++i)
        {
            auto& b = snapshotButtons[(std::size_t) i];
            surface.addAndMakeVisible (b);
            b.onClick = [this, i] { selectSnapshot (i); };
        }
        snapshotName.setInputRestrictions (64);
        snapshotName.setTextToShowWhenEmpty ("Snapshot name", juce::Colours::grey);
        captureSnapshot.setButtonText ("Capture");
        captureSnapshot.onClick = [this] { capture(); };
        recallSnapshot.setButtonText ("Recall");
        recallSnapshot.onClick = [this] { requestRecall(); };
        cancelRecall.setButtonText ("Cancel");
        cancelRecall.onClick = [this] { clearRecall(); layoutNotice = "Snapshot recall cancelled."; };
        clearSnapshot.setButtonText ("Clear snapshot");
        clearSnapshot.onClick = [this] { clearSavedSnapshot(); };
        copySetup.setButtonText ("Copy with snapshots");
        copySetup.onClick = [this] {
            if (! projectValid()) return;
            juce::SystemClipboard::copyTextToClipboard (text (engine.getSong().performanceDashboard.toText()));
            layoutNotice = "Full setup copied, including saved snapshots. Paste never recalls them.";
        };
        midiArm.setButtonText ("Arm MIDI");
        midiArm.onClick = [this] {
            if (! projectValid() || dragging || macroEditing || midiEditing) return;
            clearRecall();
            if (midiPanel.armed()) midiPanel.disarm();
            else midiPanel.arm();
            layoutNotice = midiPanel.armed() ? juce::String() : midiPanel.status(); syncMidiRate();
        };
        midiSetup.setButtonText ("MIDI setup");
        midiSetup.onClick = [this] {
            if (! projectValid() || dragging || macroEditing || midiEditing
                || engine.getTransport().playing.load() || engine.getTransport().recording.load()
                || engine.isSessionRecording() || engine.isCountingIn() || engine.isBouncing()) return;
            clearPaste(); clearRecall();
            midiEditing = true; midiPanel.open(); syncMidiRate(); layoutSurface();
        };
        midiPanel.onClose = [this] { midiEditing = false; midiPanel.disarm(); layoutSurface(); };
        midiPanel.targetValue = [this] (MidiAction a) { return midiValue (a); };
        midiPanel.onInput = [this] (MidiAction a, int v) { return handleDashboardMidi (a, v); };
        loadSnapshotName();
        bankName.setInputRestrictions (64);
        bankName.setTextToShowWhenEmpty ("Bank name", juce::Colours::grey);
        renameBank.setButtonText ("Rename");
        renameBank.onClick = [this] { renameActiveBank(); };
        bankName.onReturnKey = [this] { renameActiveBank(); };
        noteFxTemplate.setButtonText ("Note FX setup");
        noteFxTemplate.onClick = [this] {
            if (! canEditPins() || ! channelValid() || macroEditing || ! engine.getSong().performanceDashboard.pins (activeBank).empty())
                return;
            clearPaste(); clearRecall();
            if (auto layout = noteFx::performanceTemplate (engine.getSong(), channel, activeBank))
            {
                engine.editSong ([layout = std::move (*layout)] (Song& song) { song.performanceDashboard = layout; });
                layoutNotice = "Note FX bank created. Review pins and map your controller.";
                rebuild();
            }
            else layoutNotice = "No uniquely identified native Note FX on this track.";
        };
        macroSlew.setButtonText ("Slew: 250 ms");
        macroSlew.onClick = [this] {
            cancelMacroRamps();
            slewMs = slewMs == 250 ? 500 : slewMs == 500 ? 0 : 250;
            macroSlew.setButtonText (slewMs == 0 ? juce::String ("Slew: off") : "Slew: " + juce::String (slewMs) + " ms");
            syncMidiRate();
        };
        editMacros.setButtonText ("Edit macros");
        editMacros.onClick = [this] { openMacroEditor (0); };
        copyLayout.setButtonText ("Copy layout");
        copyLayout.onClick = [this] {
            if (! projectValid()) return;
            juce::SystemClipboard::copyTextToClipboard (text (engine.getSong().performanceDashboard.withoutSnapshots().toText()));
            layoutNotice = "Layout copied (without saved snapshot values).";
        };
        pasteLayout.setButtonText ("Paste layout");
        pasteLayout.onClick = [this] { requestPaste(); };
        cancelPaste.setButtonText ("Cancel paste");
        cancelPaste.onClick = [this] { clearPaste(); layoutNotice = "Paste cancelled."; };
        macroEditor.onCancel = [this] { closeMacroEditor(); };
        macroEditor.onSave = [this] (const Layout& original, Layout next) {
            if (! canEditPins() || ! macroEditing || engine.getSong().performanceDashboard != original)
            {
                macroEditor.setMessage ("Project layout has changed or playback is active. Cancel and reopen the editor.");
                return;
            }
            for (int slot = 0; slot < Layout::macroCount; ++slot)
                if (next.macro (activeBank, slot) != original.macro (activeBank, slot))
                    for (const auto& target : next.macro (activeBank, slot).targets)
                        if (const auto c = resolve (engine, target.pin))
                            if (auto* p = pluginParameter (engine, c->target); p != nullptr && p->isDiscrete())
                            {
                                macroEditor.setMessage ("Discrete hosted parameters cannot be assigned to continuous macros.");
                                return;
                            }
            if (next != original)
                engine.editSong ([next = std::move (next)] (Song& song) { song.performanceDashboard = next; });
            layoutNotice = "Macro layout saved. No parameters changed.";
            closeMacroEditor();
        };
        bankName.setText (text (engine.getSong().performanceDashboard.bank (activeBank).name), false);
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
        startTimerHz (midiFast ? 30 : 12);
    }
    ~Dashboard() override
    {
        stopTimer();
        performanceMixer.close();
        midiPanel.disarm();
        if (dragging) engine.endUndoGesture();
        outer.setViewedComponent (nullptr, false);
        for (auto* view : { &trackView, &deviceView, &paramView, &pinView }) view->setViewedComponent (nullptr, false);
    }
    std::function<void(int)> onClose;
    std::function<void()> onLaunchScene;
    std::function<int()> sceneNumber;
    std::function<void(int)> onSelectScene;
    std::function<void()> onProjectRebound;
    void close (int toTrack)
    {
        performanceMixer.close();
        midiPanel.disarm(); clearRecall();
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
    void setMixerMode (bool visible)
    {
        if (mixerMode == visible) return;
        clearPaste(); clearRecall();
        if (! visible) performanceMixer.close();
        mixerMode = visible; mixerNeedsReopen = false;
        if (visible) pinFocus = false;
        mixerButton.setButtonText (visible ? "All controls" : "Mixer");
        pinFocusButton.setButtonText (pinFocus ? "All controls" : "Pins only");
        syncMidiRate(); layoutSurface();
        if (visible) performanceMixer.open();
    }
    bool canEditPins() const
    {
        return projectValid() && ! dragging && ! midiPanel.armed() && ! midiEditing && ! engine.getTransport().playing.load()
            && ! engine.getTransport().recording.load() && ! engine.isSessionRecording()
            && ! engine.isCountingIn() && ! engine.isBouncing();
    }
    void clearPaste()
    {
        pendingPaste.reset(); pasteOriginal.reset();
        pasteLayout.setButtonText ("Paste layout");
        cancelPaste.setVisible (false);
        layoutNotice = juce::String();
    }
    void requestPaste()
    {
        if (! canEditPins() || macroEditing) return;
        const auto& current = engine.getSong().performanceDashboard;
        if (! pendingPaste)
        {
            Layout candidate;
            if (! candidate.fromText (juce::SystemClipboard::getTextFromClipboard().toStdString()))
            {
                layoutNotice = "Clipboard is not a valid LYNX dashboard layout.";
                return;
            }
            if (candidate == current)
            {
                layoutNotice = "Clipboard layout already matches.";
                return;
            }
            pendingPaste = std::move (candidate); pasteOriginal = current;
            pasteLayout.setButtonText ("Replace layout");
            cancelPaste.setVisible (true);
            layoutNotice = "Replace all banks, macros and saved snapshots? Click Replace layout or Cancel paste.";
            return;
        }
        if (! pasteOriginal || current != *pasteOriginal)
        {
            clearPaste(); layoutNotice = "Layout changed. Paste again to confirm.";
            return;
        }
        auto next = std::move (*pendingPaste);
        clearPaste(); clearRecall();
        engine.editSong ([next = std::move (next)] (Song& song) { song.performanceDashboard = next; });
        loadSnapshotName();
        bankName.setText (text (engine.getSong().performanceDashboard.bank (activeBank).name), false);
        layoutNotice = "Layout replaced. Missing or ambiguous targets stay unavailable.";
    }
    void selectBank (int bank)
    {
        if (! projectValid() || dragging || macroEditing || midiEditing || ! Layout::validBank (bank) || bank == activeBank) return;
        clearPaste(); clearRecall(); midiPanel.resetPickup();
        activeBank = bank; snapshotSlot = 0; loadSnapshotName();
        bankName.setText (text (engine.getSong().performanceDashboard.bank (activeBank).name), false);
        rebuildPins(); signature = structure();
        refreshControls(); layoutSurface();
        pinView.setViewPosition (0, 0);
    }
    void renameActiveBank()
    {
        if (! canEditPins() || macroEditing) return;
        clearPaste();
        auto layout = engine.getSong().performanceDashboard;
        if (! layout.rename (activeBank, bankName.getText().trim().toStdString()))
        {
            layoutNotice = "Enter a non-empty bank name (up to 64 UTF-8 bytes).";
            return;
        }
        if (layout != engine.getSong().performanceDashboard)
            engine.editSong ([layout = std::move (layout)] (Song& song) { song.performanceDashboard = layout; });
        bankName.setText (text (engine.getSong().performanceDashboard.bank (activeBank).name), false);
        layoutNotice = "Bank name saved with project.";
    }
    void openMacroEditor (int slot)
    {
        if (! canEditPins() || macroEditing || midiEditing) return;
        if (mixerMode) setMixerMode (false);
        clearPaste(); clearRecall(); macroEditing = true;
        macroEditor.open (engine.getSong().performanceDashboard, activeBank, slot, [this] (const Pin& pin) -> juce::String {
            if (const auto c = resolve (engine, pin))
            {
                if (auto* p = pluginParameter (engine, c->target); p != nullptr && p->isDiscrete()) return " (discrete)";
                return {};
            }
            return " (unavailable)";
        });
        macroEditor.setEditable (true);
        layoutSurface();
    }
    void closeMacroEditor()
    {
        macroEditing = false; macroEditor.setVisible (false);
        layoutSurface();
    }
    MainComponent* host() { return findParentComponentOfClass<MainComponent>(); }

    struct Navigation : SongNavigation
    {
        juce::String mode, now, nextName;
        std::string previousIdentity, nextIdentity, restartIdentity;
    };
    Navigation navigation()
    {
        Navigation n;
        auto* main = host();
        const auto& song = engine.getSong();
        const auto* grid = song.clipGrid ? &*song.clipGrid : nullptr;
        const auto* runtime = engine.launcherState();
        const int last = runtime != nullptr ? runtime->lastScene.load() : -1;
        auto* runner = main != nullptr ? &main->setListRunner() : nullptr;
        const auto* list = runner != nullptr && runner->isOpen() ? &runner->list() : nullptr;
        // The currently loaded file is authoritative; when the runner hasn't
        // caught up, don't offer a navigation action against its old entry.
        const int entry = list != nullptr ? runner->entryOf (main->openProjectFile()) : -1;
        const auto mode = list != nullptr ? list->navigation : projectset::Navigation::scenes;
        n.mode = mode == projectset::Navigation::projects ? "Projects" :
                 mode == projectset::Navigation::nested ? "Projects + scenes" : "Scenes";
        auto describe = [&] (projectset::Step step) -> juce::String {
            if (step.kind == projectset::Step::Kind::gridSong && grid != nullptr && step.index >= 0 && step.index < (int) grid->songs.size())
            {
                const auto& name = grid->songs[(std::size_t) step.index].name;
                return name.empty() ? "Song " + juce::String (step.index + 1) : text (name);
            }
            if (step.kind == projectset::Step::Kind::project && list != nullptr && step.index >= 0 && step.index < (int) list->entries.size())
                return text (projectset::displayName (list->entries[(std::size_t) step.index]));
            return {};
        };
        static_cast<SongNavigation&> (n) = songNavigation (grid, last, list, entry, runner != nullptr ? runner->current() : -1);
        auto projectName = main != nullptr ? main->openProjectFile().getFileNameWithoutExtension() : juce::String();
        if (projectName.isEmpty()) projectName = "Untitled project";
        const auto now = describe (n.current);
        n.now = projectName + (now.isNotEmpty() && now != projectName ? " / " + now : juce::String());
        if (n.current.kind == projectset::Step::Kind::none && mode == projectset::Navigation::scenes)
            n.now += " / No scene song launched";
        // Confirm the semantic destination as well as the index when a
        // deferred navigation callback runs. A reordered list is not the same target.
        auto identity = [&] (projectset::Step step) -> std::string {
            if (step.kind == projectset::Step::Kind::project && runner != nullptr)
                return "project:" + runner->projectFile (step.index).getFullPathName().toStdString();
            if (step.kind == projectset::Step::Kind::gridSong && grid != nullptr && step.index >= 0 && step.index < (int) grid->songs.size())
            {
                const auto& g = grid->songs[(std::size_t) step.index];
                return "scene:" + std::to_string (g.firstScene) + ":" + std::to_string (g.sceneCount) + ":" + g.name;
            }
            return {};
        };
        n.previousIdentity = identity (n.previous); n.nextIdentity = identity (n.next); n.restartIdentity = identity (n.restart);
        n.nextName = describe (n.next);
        if (n.next.kind == projectset::Step::Kind::project && runner != nullptr && runner->preloadEntry() == n.next.index)
            n.nextName += runner->preloadReady() ? " (preloaded)" : " (preparing)";
        return n;
    }
    bool canNavigate() const
    {
        return projectValid() && ! dragging && ! macroEditing && ! midiEditing && ! engine.getTransport().recording.load()
            && ! engine.isSessionRecording() && ! engine.isCountingIn() && ! engine.isBouncing();
    }
    void requestStep (int delta)
    {
        if (! canNavigate()) return;
        const auto n = navigation();
        const auto step = delta < 0 ? n.previous : delta > 0 ? n.next : n.restart;
        if (step.kind == projectset::Step::Kind::none) return;
        // Project navigation can replace the grid. Leave the button callback
        // before asking the existing runner to open/restart a project.
        const juce::Component::SafePointer<Dashboard> safe (this);
        const auto generation = opened;
        const auto identity = delta < 0 ? n.previousIdentity : delta > 0 ? n.nextIdentity : n.restartIdentity;
        juce::MessageManager::callAsync ([safe, generation, delta, step, identity, mode = n.mode] {
            if (safe == nullptr || ! safe->isShowing() || safe->opened != generation || ! safe->canNavigate()) return;
            const auto fresh = safe->navigation();
            const auto target = delta < 0 ? fresh.previous : delta > 0 ? fresh.next : fresh.restart;
            const auto freshIdentity = delta < 0 ? fresh.previousIdentity : delta > 0 ? fresh.nextIdentity : fresh.restartIdentity;
            if (! sameStep (target, step) || freshIdentity != identity || fresh.mode != mode) return;
            if (auto* main = safe->host()) main->stepSetSong (delta);
            else if (target.kind == projectset::Step::Kind::gridSong) safe->engine.launchSong (target.index);
        });
    }
    void refreshNavigation()
    {
        const auto n = navigation();
        nowLabel.setText (n.mode + "  |  Now: " + n.now, juce::dontSendNotification);
        nowLabel.setTooltip (n.now);
        nextLabel.setText ("Next: " + (n.nextName.isEmpty() ? juce::String ("—") : n.nextName), juce::dontSendNotification);
        nextLabel.setTooltip (n.nextName);
        previousSong.setEnabled (canNavigate() && n.previous.kind != projectset::Step::Kind::none);
        restartSong.setEnabled (canNavigate() && n.restart.kind != projectset::Step::Kind::none);
        nextSong.setEnabled (canNavigate() && n.next.kind != projectset::Step::Kind::none);
        setListButton.setEnabled (host() != nullptr);
        const auto& grid = engine.getSong().clipGrid;
        const int count = grid ? (int) grid->scenes.size() : 0;
        const int index = sceneNumber && count > 0 ? juce::jlimit (0, count - 1, sceneNumber() - 1) : -1;
        auto name = index >= 0 ? "Scene " + juce::String (index + 1) + "/" + juce::String (count) : juce::String ("No scenes");
        if (index >= 0 && ! grid->scenes[(std::size_t) index].name.empty())
            name += ": " + text (grid->scenes[(std::size_t) index].name);
        sceneLabel.setText (name, juce::dontSendNotification); sceneLabel.setTooltip (name);
        previousScene.setEnabled (! macroEditing && ! midiEditing && index > 0 && (bool) onSelectScene);
        nextScene.setEnabled (! macroEditing && ! midiEditing && index >= 0 && index + 1 < count && (bool) onSelectScene);
        scene.setEnabled (! macroEditing && ! midiEditing && index >= 0 && (bool) onLaunchScene);
        scene.setButtonText ("Launch scene");
    }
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
            if (! c.pin || ! engine.getSong().performanceDashboard.contains (*c.pin, activeBank)) return false;
            const auto now = resolve (engine, *c.pin);
            return now && *now == c;
        }
        return trackValid();
    }
    float baseValue (const Control& c) const
    {
        return c.note ? noteFx::value (engine.getSong(), *c.note) : engine.currentTargetValue (c.target);
    }
    float shownValue (const Control& c, float base) const
    {
        return c.note ? base : (float) engine.getAutomationDisplay().shown (c.target, base);
    }
    bool writeNote (const Control& c, float value)
    {
        if (! c.note || ! std::isfinite (value) || engine.isBouncing() || engine.isCountingIn()) return false;
        const auto p = noteFx::descriptor (engine.getSong(), *c.note);
        const auto old = baseValue (c);
        if (! p || old < 0.0f || noteFx::param::actual (*p, old) == noteFx::param::actual (*p, value)) return false;
        engine.editSong ([a = *c.note, value] (Song& s) { noteFx::set (s, a, value); });
        return true;
    }
    void write (const Control& c, bool pinned, float value)
    {
        if (switchControl (c) || ! writable (c, pinned) || ! std::isfinite (value)) return;
        const auto& t = c.target;
        value = juce::jlimit (0.0f, 1.0f, value);
        if (c.note) { writeNote (c, value); return; }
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
    bool switchValue (const Control& c) const
    {
        const auto& s = engine.getSong();
        if (c.note) return baseValue (c) > 0.5f;
        return c.name == "Arp" ? s.channels[(std::size_t) c.target.index].arp.enabled()
             : s.mixer[(std::size_t) c.target.index].effects[(std::size_t) c.target.slot].enabled;
    }
    void toggleControl (const Control& c, bool pinned)
    {
        if (dragging || macroEditing || midiEditing || engine.isBouncing() || ! switchControl (c) || ! writable (c, pinned)) return;
        const auto t = c.target;
        if (c.note) { writeNote (c, switchValue (c) ? 0.0f : 1.0f); return; }
        if (c.name == "Arp")
        {
            const auto a = engine.getSong().channels[(std::size_t) t.index].arp;
            if (a.enabled()) lastDirection[c.instance] = juce::jlimit (1, 5, a.direction);
            const auto it = lastDirection.find (c.instance);
            const int direction = a.enabled() ? 0 : it != lastDirection.end() ? it->second : 1;
            engine.editSong ([=] (Song& s) { s.channels[(std::size_t) t.index].arp.direction = direction; });
        }
        else
            engine.editSong ([=] (Song& s) {
                auto& fx = s.mixer[(std::size_t) t.index].effects[(std::size_t) t.slot]; fx.enabled = ! fx.enabled;
            });
    }
    std::unique_ptr<Row> makeRow (const Control& c, bool pinned = false)
    {
        auto label = c.name;
        if (pinned)
        {
            const auto& song = engine.getSong();
            const auto deviceName = c.note ? noteFx::name (song, c.note->channel, c.note->node)
                                  : c.target.kind == AutomationTargetKind::channelParam || (switchControl (c) && c.name == "Arp") ? std::string ("Instrument")
                                  : c.target.kind == AutomationTargetKind::mixerVolume || c.target.kind == AutomationTargetKind::mixerPan ? std::string ("Mixer")
                                  : validSlot (song, c.target.index, c.target.slot)
                                    ? effectName (song.mixer[(std::size_t) c.target.index].effects[(std::size_t) c.target.slot])
                                    : std::string ("Device");
            label = c.owner + " / " + deviceName + " / " + c.name;
        }
        auto row = std::make_unique<Row> (text (label));
        row->label.setTooltip (text (label));
        row->control = c; row->pinned = pinned;
        if (switchControl (c))
        {
            row->value.setVisible (false); row->toggle.setVisible (true);
            row->toggle.onClick = [this, c, pinned] { toggleControl (c, pinned); };
        }
        else if (! c.note) mapmode::tag (row->value, remotemap::Target::parameter (c.target));
        else if (const auto p = noteFx::descriptor (engine.getSong(), *c.note))
        {
            row->value.setRange (0.0, 1.0, 1.0 / (p->hi - p->lo));
            row->value.setTextBoxStyle (juce::Slider::TextBoxRight, true, 96, 23);
            row->value.setTooltip ("Native Note FX settings. Assign a controller in Dashboard MIDI setup.");
        }
        row->value.textFromValueFunction = [this, c, pinned] (double v) {
            if (writable (c, pinned))
            {
                if (c.note)
                    if (const auto p = noteFx::descriptor (engine.getSong(), *c.note))
                        return text (noteFx::param::format (*p, (float) v));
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
        row->value.onDragStart = [this, raw] {
            cancelMacroRamps();
            if (projectValid() && ! dragging && ! macroEditing)
            { raw->ownsGesture = true; dragging = true; engine.beginUndoGesture(); }
        };
        row->value.onDragEnd = [this, raw, c, pinned] {
            if (! raw->ownsGesture) return;
            raw->ownsGesture = false;
            if (dragging) { dragging = false; engine.endUndoGesture(); }
            if (! c.note && writable (c, pinned)) engine.tweakReleased (c.target);
        };
        row->value.onValueChange = [this, c, pinned, raw] {
            if (macroEditing || midiEditing || (dragging && ! raw->ownsGesture)) return;
            write (c, pinned, (float) raw->value.getValue());
        };
        if (c.target.kind == AutomationTargetKind::mixerVolume)
            row->value.setDoubleClickReturnValue (true, unityFader);
        if (c.target.kind == AutomationTargetKind::mixerPan)
            row->value.setDoubleClickReturnValue (true, 0.5);
        if (c.pin)
        {
            row->action.setVisible (true);
            row->action.setButtonText (pinned ? "Remove" : "Pin");
            row->action.setTooltip ("Pins require a uniquely named insert/channel and device. Edit pins while stopped.");
            row->action.onClick = [this, c, pinned, bankIndex = activeBank] {
                if (! canEditPins() || macroEditing || (pinned && bankIndex != activeBank)) return;
                if (! pinned && (! writable (c, false) || ! resolve (engine, *c.pin))) return;
                clearPaste();
                auto layout = engine.getSong().performanceDashboard;
                if (pinned ? layout.remove (*c.pin, activeBank) : layout.add (*c.pin, activeBank))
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
        if (switchControl (c))
        {
            const bool enabled = ok && switchValue (c);
            if (ok && enabled && c.name == "Arp")
                lastDirection[c.instance] = juce::jlimit (1, 5, engine.getSong().channels[(std::size_t) c.target.index].arp.direction);
            row.toggle.setEnabled (ok && ! dragging && ! macroEditing && ! midiEditing && ! engine.isBouncing()
                && (! c.note || ! engine.isCountingIn()));
            row.toggle.setButtonText (ok ? (enabled ? "On" : "Off") : "Unavailable");
            row.toggle.setToggleState (enabled, juce::dontSendNotification);
        }
        else
        {
            const float base = ok ? baseValue (c) : -1.0f;
            row.value.setEnabled (base >= 0.0f && std::isfinite (base) && (! c.note || (! engine.isBouncing() && ! engine.isCountingIn())));
            if (row.value.isEnabled() && ! row.value.isMouseButtonDown())
                row.value.setValue (juce::jlimit (0.0f, 1.0f, shownValue (c, base)), juce::dontSendNotification);
        }
        if (row.action.isVisible() && c.pin)
        {
            const auto& layout = engine.getSong().performanceDashboard;
            const bool assigned = row.pinned && layout.used (*c.pin, activeBank);
            row.action.setEnabled (canEditPins() && ! macroEditing
                && (row.pinned ? ! assigned : (ok && resolve (engine, *c.pin).has_value() && ! layout.contains (*c.pin, activeBank)
                                             && layout.pins (activeBank).size() < Layout::maxPins)));
            if (row.pinned)
            {
                row.action.setButtonText (assigned ? "Used" : "Remove");
                row.action.setTooltip (assigned ? "Clear the macro/snapshot reference before removing this pin." : "Remove from this bank while stopped.");
            }
            else row.action.setButtonText (layout.contains (*c.pin, activeBank) ? "Pinned" : "Pin");
        }
    }
    void configureOrder (Row& row, const Pin& pin)
    {
        row.orderedPin = pin;
        row.up.setButtonText ("^"); row.down.setButtonText ("v");
        row.up.setTooltip ("Move pin earlier"); row.down.setTooltip ("Move pin later");
        row.up.setVisible (true); row.down.setVisible (true);
        auto move = [this, pin, bankIndex = activeBank] (int delta) {
            if (! canEditPins() || macroEditing || bankIndex != activeBank) return;
            clearPaste();
            auto layout = engine.getSong().performanceDashboard;
            if (layout.move (pin, delta, bankIndex))
                engine.editSong ([layout = std::move (layout)] (Song& song) { song.performanceDashboard = layout; });
        };
        row.up.onClick = [move] { move (-1); };
        row.down.onClick = [move] { move (1); };
    }
    void refreshOrder (Row& row)
    {
        if (! row.orderedPin) return;
        const auto& pins = engine.getSong().performanceDashboard.pins (activeBank);
        const auto i = std::find (pins.begin(), pins.end(), *row.orderedPin);
        row.up.setEnabled (canEditPins() && ! macroEditing && i != pins.end() && i != pins.begin());
        row.down.setEnabled (canEditPins() && ! macroEditing && i != pins.end() && i + 1 != pins.end());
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
            {
                const auto& ch = s.channels[(std::size_t) chain.channel];
                result += instrumentKey (ch) + ":" + std::to_string (ch.instance.id);
                for (const int node : noteFx::nodes (s, chain.channel))
                    if (const auto a = noteFx::address (s, chain.channel, node, noteFx::param::enabled))
                        result += ":" + std::to_string (a->pin.device.size()) + ":" + a->pin.device
                                + ":" + std::to_string (a->instance) + ":" + std::to_string (node);
            }
        }
        // Pins may become missing or reorder on another track.
        for (const auto& pin : s.performanceDashboard.pins (activeBank))
            if (const auto c = resolve (engine, pin))
                result += ":" + std::to_string (c->target.index) + ":" + std::to_string (c->target.slot) + ":" + std::to_string (c->instance)
                    + (c->note ? ":" + std::to_string (c->note->root) : std::string());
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
            for (const auto kind : { Kind::mixerVolume, Kind::mixerPan })
                if (auto c = mixerControl (engine, insert, kind))
                {
                    auto row = makeRow (*c);
                    deviceContent.addAndMakeVisible (*row); levelRows.push_back (std::move (row));
                }
        }
        if (auto c = arpSwitch (engine, channel))
        {
            auto row = makeRow (*c);
            deviceContent.addAndMakeVisible (*row); levelRows.push_back (std::move (row));
        }
        const auto notes = noteFx::nodes (song, channel);
        bool hasNoteSelection = false;
        int firstNote = -1;
        for (const int node : notes)
        {
            const auto a = noteFx::address (song, channel, node, noteFx::param::enabled);
            if (! a) continue;
            auto d = std::make_unique<DeviceRow>();
            d->noteDevice = noteSelection (node);
            if (firstNote == -1) firstNote = d->noteDevice;
            hasNoteSelection = hasNoteSelection || selectedDevice == d->noteDevice;
            d->select.setButtonText ("Note FX: " + text (noteFx::name (song, channel, node)));
            d->select.onClick = [this, a = *a] {
                if (channelValid() && a.channel == channel && ! dragging && noteFx::stillValid (engine.getSong(), a))
                { selectedDevice = noteSelection (a.node); page = 0; rebuildParameters(); layoutSurface(); }
            };
            d->enabled = makeRow (noteControl (*a));
            d->addAndMakeVisible (*d->enabled);
            deviceContent.addAndMakeVisible (*d); deviceRows.push_back (std::move (d));
        }
        if (selectedDevice <= -2 && ! hasNoteSelection) selectedDevice = -1;
        if (channel >= 0 && song.channels[(std::size_t) channel].instrument == InstrumentKind::plugin)
        {
            auto d = std::make_unique<DeviceRow>();
            d->select.setButtonText ("Instrument: " + text (song.channels[(std::size_t) channel].name));
            d->select.onClick = [this] { if (channelValid() && ! dragging) { selectedDevice = -1; page = 0; rebuildParameters(); layoutSurface(); } };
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
                if (auto c = effectSwitch (engine, insert, slot))
                {
                    d->enabled = makeRow (*c);
                    d->addAndMakeVisible (*d->enabled);
                }
                if (auto c = effectControl (engine, insert, slot, -1))
                {
                    d->mix = makeRow (*c);
                    d->addAndMakeVisible (*d->mix);
                }
                deviceContent.addAndMakeVisible (*d); deviceRows.push_back (std::move (d));
            }
        }
        if (selectedDevice >= 0 && ! validSlot (song, insert, selectedDevice)) selectedDevice = -1;
        if (selectedDevice == -1 && firstNote != -1) selectedDevice = firstNote;
        if (selectedDevice == -1 && !(channel >= 0 && song.channels[(std::size_t) channel].instrument == InstrumentKind::plugin)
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
        if (selectedDevice <= -2)
        {
            const int node = selectedNoteNode (selectedDevice);
            parametersTitle.setText (text (noteFx::name (s, channel, node)), juce::dontSendNotification);
            if (const auto* c = noteFx::locate (s, channel, node))
                if (const auto state = vfx::readState (c->pluginState))
                    for (const auto& p : noteFx::param::parameters (state->kind))
                        if (const auto a = noteFx::address (s, channel, node, p.id)) add (noteControl (*a));
        }
        else if (selectedDevice >= 0 && validSlot (s, insert, selectedDevice))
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
    std::optional<std::vector<Control>> macroTargets (int bankIndex, int slot, const Macro& definition) const
    {
        if (! projectValid() || bankIndex != activeBank || ! Layout::validBank (bankIndex) || ! Layout::validMacro (slot) || definition.targets.empty()
            || engine.getSong().performanceDashboard.macro (bankIndex, slot) != definition) return {};
        std::vector<Control> controls;
        controls.reserve (definition.targets.size());
        for (const auto& target : definition.targets)
        {
            auto c = resolve (engine, target.pin);
            if (! c || ! macroControl (*c) || ! writable (*c, true)) return {};
            if (auto* p = pluginParameter (engine, c->target); p != nullptr && p->isDiscrete()) return {};
            const auto value = baseValue (*c);
            if (! std::isfinite (value) || value < 0.0f || value > 1.0f) return {};
            for (const auto& prior : controls)
                if (prior.target == c->target) return {};
            controls.push_back (*c);
        }
        return controls;
    }
    bool hosted (const Control& c) const
    {
        const auto& t = c.target;
        return t.kind == AutomationTargetKind::channelParam
            || (t.kind == AutomationTargetKind::effectParam
                && engine.getSong().mixer[(std::size_t) t.index].effects[(std::size_t) t.slot].kind == EffectKind::plugin);
    }
    struct MacroRamp
    {
        int bank = 0, slot = 0;
        Macro definition;
        std::vector<Control> controls;
        std::vector<float> from, to;
        double start = 0, duration = 0;
        bool first = true;
    };
    void cancelMacroRamps() { for (auto& ramp : macroRamps) ramp.reset(); }
    bool slewEligible (const Control& c) const
    {
        if (c.note)
        {
            const auto param = c.note->pin.parameter;
            return param == noteFx::param::modMin || param == noteFx::param::modMax
                || param == noteFx::param::modRate || param == noteFx::param::modAttack
                || param == noteFx::param::modDecay || param == noteFx::param::modSustain || param == noteFx::param::modRelease
                || noteFx::param::matrixContinuous (param);
        }
        return hosted (c) || c.target.kind == AutomationTargetKind::mixerVolume
            || c.target.kind == AutomationTargetKind::mixerPan;
    }
    void writeMacro (int bankIndex, int slot, const Macro& definition, float position)
    {
        if (macroEditing || midiEditing || engine.isBouncing() || engine.isCountingIn() || ! std::isfinite (position)) return;
        const auto controls = macroTargets (bankIndex, slot, definition);
        if (! controls) return;
        std::vector<float> values;
        for (const auto& target : definition.targets) values.push_back (mappedValue (target, position));
        // Last writer wins when independent macros share a destination.
        for (auto& ramp : macroRamps)
            if (ramp && std::any_of (ramp->controls.begin(), ramp->controls.end(), [&] (const Control& a) {
                return std::any_of (controls->begin(), controls->end(), [&] (const Control& b) { return a.target == b.target; });
            })) ramp.reset();
        if (slewMs != 0 && std::all_of (controls->begin(), controls->end(), [&] (const Control& c) { return slewEligible (c); }))
        {
            MacroRamp ramp;
            ramp.bank = bankIndex; ramp.slot = slot; ramp.definition = definition; ramp.controls = *controls;
            for (const auto& c : *controls) ramp.from.push_back (baseValue (c));
            ramp.to = std::move (values); ramp.start = juce::Time::getMillisecondCounterHiRes(); ramp.duration = slewMs;
            macroRamps[(std::size_t) slot] = std::move (ramp);
            return;
        }
        applyMacroValues (bankIndex, *controls, values, true);
    }
    void tickMacroRamps()
    {
        if (macroEditing || midiEditing || engine.isBouncing() || engine.isCountingIn() || mixerMode)
        { cancelMacroRamps(); return; }
        const auto now = juce::Time::getMillisecondCounterHiRes();
        for (auto& ramp : macroRamps)
        {
            if (! ramp) continue;
            const auto controls = macroTargets (ramp->bank, ramp->slot, ramp->definition);
            if (! controls || *controls != ramp->controls) { ramp.reset(); continue; }
            std::vector<float> values;
            const auto elapsed = now - ramp->start;
            for (std::size_t i = 0; i < ramp->from.size(); ++i)
                values.push_back (macroSlewValue (ramp->from[i], ramp->to[i], elapsed, ramp->duration));
            applyMacroValues (ramp->bank, *controls, values, ramp->first);
            ramp->first = false;
            if (elapsed >= ramp->duration) ramp.reset();
        }
    }
    void applyMacroValues (int bankIndex, const std::vector<Control>& controls, const std::vector<float>& values, bool undoable)
    {
        std::vector<std::pair<Control, float>> model;
        std::vector<std::pair<Control, float>> plugins;
        bool onlyLevels = true;
        for (std::size_t i = 0; i < controls.size(); ++i)
        {
            const auto& c = controls[i];
            const auto value = values[i];
            if (hosted (c)) plugins.emplace_back (c, value);
            else
            {
                onlyLevels = onlyLevels && (c.target.kind == AutomationTargetKind::mixerVolume || c.target.kind == AutomationTargetKind::mixerPan);
                model.emplace_back (c, value);
            }
        }
        // A gesture involving native controls uses one model edit per move,
        // not one rack/snapshot publication per individual parameter.
        if (! model.empty())
        {
            const auto edit = [model] (Song& song) {
                for (const auto& [control, value] : model) setModelControl (song, control, value);
            };
            if (onlyLevels) engine.editLevels (edit, undoable);
            else engine.editSong (edit, undoable);
        }
        // Hosted controls keep the V2 UI-to-host path, with no stored host pointer.
        // Revalidate after a model publication before touching any plugin.
        if (! projectValid() || bankIndex != activeBank) return;
        for (const auto& entry : plugins)
            if (! writable (entry.first, true) || ! pluginParameter (engine, entry.first.target)) return;
        for (const auto& [c, value] : plugins) write (c, true, value);
        for (const auto& c : controls)
            if (! c.note && writable (c, true) && std::any_of (model.begin(), model.end(), [&] (const auto& entry) { return entry.first == c; }))
                engine.noteTweaked (c.target);
    }
    std::optional<int> midiValue (MidiAction a) const
    {
        if (! projectValid()) return {};
        if (bankAction (a)) return (int) a == activeBank ? 127 : 0;
        const auto& layout = engine.getSong().performanceDashboard;
        if (macroAction (a))
        {
            const int slot = (int) a - (int) MidiAction::macro1;
            const auto& definition = layout.macro (activeBank, slot);
            const auto controls = macroTargets (activeBank, slot, definition);
            if (! controls) return {};
            std::vector<float> values;
            for (const auto& c : *controls)
                values.push_back (shownValue (c, baseValue (c)));
            const auto display = macroDisplay (definition, values);
            if (! display.available || display.mixed) return {}; // explicit UI move to align a mixed macro first
            return midiPosition (display.position);
        }
        if (pinAction (a) || switchAction (a))
        {
            const int index = (int) a - (int) (pinAction (a) ? MidiAction::pin1 : MidiAction::switch1);
            const auto& pins = layout.pins (activeBank);
            if (index < 0 || index >= (int) pins.size()) return {};
            const auto c = resolve (engine, pins[(std::size_t) index]);
            if (! c || ! writable (*c, true)) return {};
            if (switchAction (a)) return switchControl (*c) ? std::optional<int> (switchValue (*c) ? 127 : 0) : std::nullopt;
            if (switchControl (*c)) return {};
            const float base = baseValue (*c);
            if (! std::isfinite (base) || base < 0.0f || base > 1.0f) return {};
            const int value = midiPosition (shownValue (*c, base));
            return value >= 0 ? std::optional<int> (value) : std::nullopt;
        }
        return {};
    }
    bool handleDashboardMidi (MidiAction a, int value)
    {
        if (! isShowing() || ! projectValid() || ! midiPanel.armed() || dragging || macroEditing || midiEditing || engine.isBouncing()) return false;
        if (bankAction (a))
        {
            const int before = activeBank; selectBank ((int) a); return before != activeBank;
        }
        const auto& layout = engine.getSong().performanceDashboard;
        if (macroAction (a))
        {
            const int slot = (int) a - (int) MidiAction::macro1;
            if (midiValue (a)) writeMacro (activeBank, slot, layout.macro (activeBank, slot), (float) value / 127.0f);
        }
        else if (pinAction (a) || switchAction (a))
        {
            const int i = (int) a - (int) (pinAction (a) ? MidiAction::pin1 : MidiAction::switch1);
            const auto& pins = layout.pins (activeBank);
            if (i >= 0 && i < (int) pins.size())
                if (const auto c = resolve (engine, pins[(std::size_t) i]); c && writable (*c, true))
                {
                    if (switchAction (a) && switchControl (*c)) toggleControl (*c, true);
                    else if (pinAction (a) && ! switchControl (*c)) write (*c, true, (float) value / 127.0f);
                }
        }
        else if (a == MidiAction::previousTrack || a == MidiAction::nextTrack)
        {
            const auto tracks = listTracks();
            const auto it = std::find (tracks.begin(), tracks.end(), pendingTrack >= 0 ? pendingTrack : selected);
            if (it != tracks.end())
            {
                if (a == MidiAction::previousTrack && it != tracks.begin()) pendingTrack = *(it - 1);
                if (a == MidiAction::nextTrack && it + 1 != tracks.end()) pendingTrack = *(it + 1);
            }
        }
        return false;
    }
    void syncMidiRate()
    {
        const auto high = midiPanel.armed() || mixerMode || slewMs != 0;
        if (high != midiFast) { midiFast = high; startTimerHz (high ? 30 : 12); }
        midiArm.setButtonText (midiPanel.armed() ? "Disarm MIDI" : "Arm MIDI");
    }

    void clearRecall()
    {
        cancelMacroRamps();
        if (pendingRecall || pendingCapture) layoutNotice = juce::String();
        pendingRecall.reset(); pendingCapture.reset();
        recallSnapshot.setButtonText ("Recall"); captureSnapshot.setButtonText ("Capture");
        cancelRecall.setVisible (false);
    }
    void loadSnapshotName()
    {
        const auto& snap = engine.getSong().performanceDashboard.snapshot (activeBank, snapshotSlot);
        snapshotShown = snap.name;
        snapshotName.setText (snap.values.empty() ? "Snapshot " + juce::String (snapshotSlot + 1) : text (snap.name), false);
    }
    void selectSnapshot (int slot)
    {
        if (! projectValid() || dragging || macroEditing || midiEditing || ! Layout::validSnapshot (slot)) return;
        clearRecall(); snapshotSlot = slot; loadSnapshotName();
    }
    bool canRecall() const
    {
        return projectValid() && ! dragging && ! macroEditing && ! midiEditing && ! engine.getTransport().recording.load()
            && ! engine.isSessionRecording() && ! engine.isCountingIn() && ! engine.isBouncing();
    }
    std::optional<std::vector<Control>> snapshotTargets (const Snapshot& snap) const
    {
        if (! projectValid() || snap.values.empty()) return {};
        std::vector<Control> controls;
        for (const auto& v : snap.values)
        {
            auto c = resolve (engine, v.pin);
            if (! c || ! writable (*c, true) || ! valid (v)) return {};
            if (! switchControl (*c))
            {
                const float value = baseValue (*c);
                if (! std::isfinite (value) || value < 0.0f || value > 1.0f) return {};
            }
            controls.push_back (*c);
        }
        return controls;
    }
    void capture()
    {
        if (! canEditPins() || macroEditing || midiEditing) return;
        clearPaste();
        const auto& current = engine.getSong().performanceDashboard;
        const auto& old = current.snapshot (activeBank, snapshotSlot);
        if (! old.values.empty() && (! pendingCapture || *pendingCapture != old))
        {
            clearRecall(); pendingCapture = old;
            captureSnapshot.setButtonText ("Overwrite?");
            cancelRecall.setVisible (true);
            layoutNotice = "Capture again to overwrite the selected snapshot.";
            return;
        }
        Snapshot snap;
        snap.name = snapshotName.getText().trim().toStdString();
        for (const auto& pin : current.pins (activeBank))
        {
            auto c = resolve (engine, pin);
            if (! c || ! writable (*c, true))
            { clearRecall(); layoutNotice = "Cannot capture: a pin is missing or ambiguous."; return; }
            const float value = switchControl (*c) ? (switchValue (*c) ? 1.0f : 0.0f) : baseValue (*c);
            if (! std::isfinite (value) || value < 0.0f || value > 1.0f)
            { clearRecall(); layoutNotice = "Cannot capture: a pin is unavailable."; return; }
            snap.values.push_back ({ pin, (int) std::lround (value * 1000.0f) });
        }
        auto next = current;
        if (snap.values.empty() || ! next.setSnapshot (activeBank, snapshotSlot, std::move (snap)))
        { clearRecall(); layoutNotice = "Select a nonempty bank and a valid snapshot name."; return; }
        clearRecall();
        engine.editSong ([next = std::move (next)] (Song& song) { song.performanceDashboard = next; });
        loadSnapshotName(); layoutNotice = "Snapshot captured; no sound parameters changed.";
    }
    void clearSavedSnapshot()
    {
        if (! canEditPins() || macroEditing || midiEditing) return;
        clearPaste(); clearRecall();
        auto next = engine.getSong().performanceDashboard;
        if (next.setSnapshot (activeBank, snapshotSlot, {}) && next != engine.getSong().performanceDashboard)
            engine.editSong ([next = std::move (next)] (Song& song) { song.performanceDashboard = next; });
        loadSnapshotName(); layoutNotice = "Snapshot cleared.";
    }
    void requestRecall()
    {
        if (! canRecall()) return;
        const auto snap = engine.getSong().performanceDashboard.snapshot (activeBank, snapshotSlot);
        const auto controls = snapshotTargets (snap);
        if (! controls) { clearRecall(); layoutNotice = "Snapshot unavailable: one or more targets cannot be resolved."; return; }
        if (! pendingRecall || *pendingRecall != snap)
        {
            clearRecall(); pendingRecall = snap; recallSnapshot.setButtonText ("Confirm recall"); cancelRecall.setVisible (true);
            layoutNotice = "Confirm recall: the saved values will be applied immediately.";
            return;
        }
        clearRecall(); midiPanel.resetPickup();
        // Preflight succeeded. Batch native levels/FX/arp; hosted parameters
        // use the ordinary host UI path after revalidation. Recall is not
        // a sample-accurate multi-plugin scene transition.
        struct Change { Control c; float value; int direction = 0; };
        std::vector<Change> model, plugins;
        bool onlyLevels = true;
        for (std::size_t i = 0; i < controls->size(); ++i)
        {
            const auto& c = (*controls)[i];
            Change change { c, (float) snap.values[i].value / 1000.0f, 0 };
            if (switchControl (c) && c.name == "Arp")
            {
                const auto& arp = engine.getSong().channels[(std::size_t) c.target.index].arp;
                if (arp.enabled()) lastDirection[c.instance] = juce::jlimit (1, 5, arp.direction);
                const auto it = lastDirection.find (c.instance);
                change.direction = change.value > 0.5f ? (it == lastDirection.end() ? 1 : it->second) : 0;
            }
            if (! switchControl (c) && hosted (c)) plugins.push_back (change);
            else
            {
                onlyLevels = onlyLevels && (c.target.kind == AutomationTargetKind::mixerVolume || c.target.kind == AutomationTargetKind::mixerPan);
                model.push_back (change);
            }
        }
        engine.beginUndoGesture();
        if (! model.empty())
        {
            const auto edit = [model] (Song& song) {
                for (const auto& m : model)
                    if (m.c.note && m.c.note->pin.parameter == noteFx::param::fold)
                        setModelControl (song, m.c, m.value);
                for (const auto& m : model)
                {
                    const auto& t = m.c.target;
                    if (m.c.note)
                    {
                        if (m.c.note->pin.parameter != noteFx::param::fold) setModelControl (song, m.c, m.value);
                    }
                    else if (! switchControl (m.c)) song.setTargetValue (t, m.value);
                    else if (m.c.name == "Arp") song.channels[(std::size_t) t.index].arp.direction = m.direction;
                    else song.mixer[(std::size_t) t.index].effects[(std::size_t) t.slot].enabled = m.value > 0.5f;
                }
            };
            if (onlyLevels) engine.editLevels (edit);
            else engine.editSong (edit);
        }
        bool complete = projectValid();
        for (const auto& c : plugins)
            if (! writable (c.c, true) || ! pluginParameter (engine, c.c.target)) complete = false;
        if (complete)
            for (const auto& c : plugins) write (c.c, true, c.value);
        for (const auto& c : model)
            if (! c.c.note && ! switchControl (c.c) && writable (c.c, true)) engine.noteTweaked (c.c.target);
        engine.endUndoGesture();
        layoutNotice = complete ? "Snapshot recalled. MIDI pickup reset." : "Snapshot recall interrupted by a target change.";
    }

    void updateMacroRow (Row& row)
    {
        const auto controls = macroTargets (activeBank, row.macroSlot, row.macroDefinition);
        MacroDisplay display;
        if (controls)
        {
            std::vector<float> values;
            for (const auto& c : *controls)
            {
                const auto shown = shownValue (c, baseValue (c));
                values.push_back (shown);
            }
            display = macroDisplay (row.macroDefinition, values);
        }
        row.value.setEnabled (display.available && ! macroEditing);
        if (display.available && ! row.value.isMouseButtonDown())
            row.value.setValue (display.position, juce::dontSendNotification);
        row.label.setText ("Macro / " + text (row.macroDefinition.name)
                           + (! display.available ? juce::String (" (unavailable)") : display.mixed ? juce::String (" (mixed)") : juce::String()),
                           juce::dontSendNotification);
        row.action.setEnabled (canEditPins() && ! macroEditing);
    }
    std::unique_ptr<Row> makeMacroRow (int slot, const Macro& definition)
    {
        auto row = std::make_unique<Row> ("Macro / " + text (definition.name));
        row->macroSlot = slot; row->macroDefinition = definition;
        juce::String tip = "Mixed means the current values do not match one macro position.";
        for (const auto& target : definition.targets)
            tip += "\n" + text (target.pin.owner + " / " + target.pin.parameterName)
                   + ": " + juce::String (target.atZero / 10.0, 1) + "% to " + juce::String (target.atOne / 10.0, 1) + "%";
        row->label.setTooltip (tip);
        row->action.setVisible (true); row->action.setButtonText ("Edit");
        row->action.onClick = [this, slot, bankIndex = activeBank] {
            if (bankIndex == activeBank) openMacroEditor (slot);
        };
        auto* raw = row.get();
        row->value.onDragStart = [this, raw, slot, definition, bankIndex = activeBank] {
            if (! dragging && ! macroEditing && macroTargets (bankIndex, slot, definition))
            { raw->ownsGesture = true; dragging = true; engine.beginUndoGesture(); }
        };
        row->value.onDragEnd = [this, raw, slot, definition, bankIndex = activeBank] {
            if (! raw->ownsGesture) return;
            raw->ownsGesture = false;
            if (dragging) { dragging = false; engine.endUndoGesture(); }
            if (const auto controls = macroTargets (bankIndex, slot, definition))
                for (const auto& c : *controls) if (! c.note) engine.tweakReleased (c.target);
        };
        row->value.onValueChange = [this, raw, slot, definition, bankIndex = activeBank] {
            if (dragging && ! raw->ownsGesture) return;
            writeMacro (bankIndex, slot, definition, (float) raw->value.getValue());
        };
        updateMacroRow (*row);
        return row;
    }
    void rebuildPins()
    {
        pinRows.clear();
        const auto& layout = engine.getSong().performanceDashboard;
        for (int slot = 0; slot < Layout::macroCount; ++slot)
        {
            const auto& definition = layout.macro (activeBank, slot);
            if (definition.targets.empty()) continue;
            auto row = makeMacroRow (slot, definition);
            pinContent.addAndMakeVisible (*row); pinRows.push_back (std::move (row));
        }
        for (const auto& pin : layout.pins (activeBank))
        {
            std::unique_ptr<Row> row;
            if (const auto c = resolve (engine, pin)) row = makeRow (*c, true);
            else
            {
                row = std::make_unique<Row> (text (pin.owner + " / " + pin.parameterName + " (unavailable)"));
                row->value.setEnabled (false);
                row->action.setVisible (true); row->action.setButtonText ("Remove");
                row->action.onClick = [this, pin, bankIndex = activeBank] {
                    if (! canEditPins() || macroEditing || bankIndex != activeBank) return;
                    clearPaste();
                    auto layout = engine.getSong().performanceDashboard;
                    if (layout.remove (pin, bankIndex)) engine.editSong ([layout = std::move (layout)] (Song& s) { s.performanceDashboard = layout; });
                };
            }
            configureOrder (*row, pin);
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
            if (d->noteDevice <= -2)
            {
                if (d->enabled) updateRow (*d->enabled);
                d->select.setToggleState (selectedDevice == d->noteDevice, juce::dontSendNotification);
            }
            else if (d->mix)
            {
                updateRow (*d->mix);
                if (d->enabled) updateRow (*d->enabled);
                d->select.setToggleState (selectedDevice == slot++, juce::dontSendNotification);
            }
            else d->select.setToggleState (selectedDevice == -1, juce::dontSendNotification);
        }
        for (auto& row : levelRows) updateRow (*row);
        for (auto& row : paramRows) updateRow (*row);
        for (auto& row : pinRows)
        {
            if (row->macroSlot >= 0) updateMacroRow (*row);
            else if (row->control) updateRow (*row);
            else
            {
                const bool assigned = row->orderedPin && engine.getSong().performanceDashboard.used (*row->orderedPin, activeBank);
                row->action.setButtonText (assigned ? "Used" : "Remove");
                row->action.setEnabled (canEditPins() && ! macroEditing && ! assigned);
            }
            refreshOrder (*row);
        }
        chainInfo.setText (insertValid() ? "Insert: " + text (insertName) : "No single non-master insert", juce::dontSendNotification);
        const auto playing = engine.getTransport().playing.load();
        play.setEnabled (! playing);
        refreshNavigation();
        const auto& layout = engine.getSong().performanceDashboard;
        const auto name = layout.bank (activeBank).name;
        if (bankNameShown != name)
        {
            bankNameShown = name; bankName.setText (text (name), false);
        }
        for (int i = 0; i < Layout::bankCount; ++i)
        {
            auto& b = bankButtons[(std::size_t) i];
            b.setButtonText (text (layout.bank (i).name));
            b.setTooltip (text (layout.bank (i).name));
            b.setToggleState (i == activeBank, juce::dontSendNotification);
            b.setEnabled (! dragging && ! macroEditing && ! midiEditing);
        }
        const bool editable = canEditPins() && ! macroEditing;
        if (pendingPaste && (! editable || ! pasteOriginal || layout != *pasteOriginal)) clearPaste();
        bankName.setEnabled (editable); renameBank.setEnabled (editable);
        editMacros.setEnabled (editable); pasteLayout.setEnabled (editable);
        noteFxTemplate.setEnabled (editable && channelValid() && layout.pins (activeBank).empty());
        cancelPaste.setEnabled (editable); pinFocusButton.setEnabled (! macroEditing && ! midiEditing && ! dragging);
        mixerButton.setEnabled (! macroEditing && ! midiEditing && ! dragging);
        macroEditor.setEditable (canEditPins());
        const auto& snap = layout.snapshot (activeBank, snapshotSlot);
        if (snapshotShown != snap.name)
        {
            snapshotShown = snap.name; loadSnapshotName();
        }
        if ((pendingRecall && (*pendingRecall != snap || ! canRecall()))
            || (pendingCapture && (*pendingCapture != snap || ! editable))) clearRecall();
        for (int i = 0; i < Layout::snapshotCount; ++i)
        {
            auto& button = snapshotButtons[(std::size_t) i];
            const auto& item = layout.snapshot (activeBank, i);
            button.setButtonText (juce::String (i + 1) + (item.values.empty() ? juce::String (": Empty") : ": " + text (item.name)));
            button.setTooltip (item.values.empty() ? juce::String ("Select an empty snapshot slot") : text (item.name));
            button.setToggleState (i == snapshotSlot, juce::dontSendNotification);
            button.setEnabled (! dragging && ! macroEditing && ! midiEditing);
        }
        snapshotName.setEnabled (editable);
        captureSnapshot.setEnabled (editable && ! layout.pins (activeBank).empty());
        clearSnapshot.setEnabled (editable && ! snap.values.empty());
        recallSnapshot.setEnabled (canRecall() && ! snap.values.empty());
        cancelRecall.setEnabled (pendingRecall.has_value() || pendingCapture.has_value());
        midiArm.setEnabled (! dragging && ! macroEditing && ! midiEditing);
        midiSetup.setEnabled (! dragging && ! macroEditing && ! midiEditing && ! playing
                              && ! engine.getTransport().recording.load() && ! engine.isSessionRecording() && ! engine.isCountingIn() && ! engine.isBouncing());
        syncMidiRate();
        pinTitle.setText (text (layout.bank (activeBank).name) + " / Pinned controls", juce::dontSendNotification);
        const auto detail = layoutNotice.isNotEmpty() ? layoutNotice : midiPanel.armed() ? midiPanel.status() :
            playing ? juce::String ("Layout editing locked during playback.") : juce::String ("Edit banks/macros/snapshots while stopped; save the project/template.");
        status.setText ((playing ? juce::String ("PLAYING") : juce::String ("STOPPED")) + "  |  "
            + detail + "  |  " + juce::String ((int) layout.pins (activeBank).size()) + "/12 pins",
            juce::dontSendNotification);
    }
    void layoutSurface()
    {
        const int minimumHeight = macroEditing || midiEditing ? 580 : mixerMode ? 850 : pinFocus ? 520 : 690;
        const int w = std::max (920, outer.getWidth() - 16), h = std::max (minimumHeight, outer.getHeight() - 16);
        surface.setSize (w, h);
        auto r = surface.getLocalBounds().reduced (4);
        auto summary = r.removeFromTop (26);
        nowLabel.setBounds (summary.removeFromLeft (summary.getWidth() * 55 / 100));
        nextLabel.setBounds (summary);
        auto nav = r.removeFromTop (30);
        previousSong.setBounds (nav.removeFromLeft (110)); nav.removeFromLeft (4);
        restartSong.setBounds (nav.removeFromLeft (70)); nav.removeFromLeft (4);
        nextSong.setBounds (nav.removeFromLeft (95)); nav.removeFromLeft (4);
        setListButton.setBounds (nav.removeFromLeft (82)); nav.removeFromLeft (12);
        pinFocusButton.setBounds (nav.removeFromRight (100)); nav.removeFromRight (4);
        mixerButton.setBounds (nav.removeFromRight (105)); nav.removeFromRight (8);
        nextScene.setBounds (nav.removeFromRight (30));
        previousScene.setBounds (nav.removeFromLeft (30));
        sceneLabel.setBounds (nav);
        r.removeFromTop (6);
        auto banks = r.removeFromTop (32);
        midiArm.setBounds (banks.removeFromRight (110)); banks.removeFromRight (6);
        for (int i = 0; i < Layout::bankCount; ++i)
        {
            auto b = banks.removeFromLeft (banks.getWidth() / (Layout::bankCount - i));
            bankButtons[(std::size_t) i].setBounds (b.reduced (2, 0));
        }
        r.removeFromTop (5);
        const bool toolsVisible = ! pinFocus && ! mixerMode && ! macroEditing && ! midiEditing;
        const bool snapshotVisible = ! macroEditing && ! midiEditing;
        auto snapshots = r.removeFromTop (snapshotVisible ? 30 : 0);
        for (auto* c : { &recallSnapshot, &cancelRecall }) c->setVisible (snapshotVisible);
        cancelRecall.setVisible (snapshotVisible && (pendingRecall.has_value() || pendingCapture.has_value()));
        if (snapshotVisible)
        {
            cancelRecall.setBounds (snapshots.removeFromRight (68)); snapshots.removeFromRight (4);
            recallSnapshot.setBounds (snapshots.removeFromRight (110)); snapshots.removeFromRight (6);
        }
        for (int i = 0; i < Layout::snapshotCount; ++i)
        {
            auto& b = snapshotButtons[(std::size_t) i];
            b.setVisible (snapshotVisible);
            if (snapshotVisible) b.setBounds (snapshots.removeFromLeft (snapshots.getWidth() / (Layout::snapshotCount - i)).reduced (2, 0));
        }
        r.removeFromTop (4);
        for (auto* comp : std::initializer_list<juce::Component*> { &bankName, &renameBank, &editMacros, &copyLayout, &pasteLayout,
                 &snapshotName, &captureSnapshot, &clearSnapshot, &copySetup, &midiSetup, &noteFxTemplate, &macroSlew })
            comp->setVisible (toolsVisible);
        cancelPaste.setVisible (toolsVisible && pendingPaste.has_value());
        if (toolsVisible)
        {
            auto tools = r.removeFromTop (29);
            bankName.setBounds (tools.removeFromLeft (190)); tools.removeFromLeft (4);
            renameBank.setBounds (tools.removeFromLeft (80)); tools.removeFromLeft (12);
            editMacros.setBounds (tools.removeFromLeft (110)); tools.removeFromLeft (12);
            copyLayout.setBounds (tools.removeFromLeft (105)); tools.removeFromLeft (4);
            pasteLayout.setBounds (tools.removeFromLeft (115)); tools.removeFromLeft (4);
            cancelPaste.setBounds (tools.removeFromLeft (105)); tools.removeFromLeft (8);
            macroSlew.setBounds (tools.removeFromLeft (124));
            r.removeFromTop (4);
            auto settings = r.removeFromTop (29);
            snapshotName.setBounds (settings.removeFromLeft (190)); settings.removeFromLeft (4);
            captureSnapshot.setBounds (settings.removeFromLeft (100)); settings.removeFromLeft (4);
            clearSnapshot.setBounds (settings.removeFromLeft (110)); settings.removeFromLeft (12);
            copySetup.setBounds (settings.removeFromLeft (150)); settings.removeFromLeft (12);
            midiSetup.setBounds (settings.removeFromLeft (110)); settings.removeFromLeft (8);
            noteFxTemplate.setBounds (settings.removeFromLeft (130));
            r.removeFromTop (5);
        }
        for (auto* comp : std::initializer_list<juce::Component*> {
                 &tracksTitle, &trackView, &devicesTitle, &deviceView, &trackTitle, &mute, &solo, &stopTrack,
                 &arp, &arpDirection, &arpRate, &parametersTitle, &search, &prevPage, &nextPage, &paramView, &chainInfo })
            comp->setVisible (! pinFocus && ! mixerMode && ! macroEditing && ! midiEditing);
        macroEditor.setVisible (macroEditing);
        midiPanel.setVisible (midiEditing);
        performanceMixer.setVisible (mixerMode && ! macroEditing && ! midiEditing);
        pinTitle.setVisible (! macroEditing && ! midiEditing); pinView.setVisible (! macroEditing && ! midiEditing);
        if (midiEditing)
        {
            midiPanel.setBounds (r);
            return;
        }
        if (macroEditing)
        {
            macroEditor.setBounds (r);
            return;
        }
        if (mixerMode)
        {
            // Fixed mixer area, with the current bank's macros and pins
            // immediately below. The outer viewport handles small windows.
            performanceMixer.setBounds (r.removeFromTop (435));
            r.removeFromTop (8);
        }
        if (pinFocus || mixerMode)
        {
            pinTitle.setBounds (r.removeFromTop (27));
            pinView.setBounds (r);
            const int width = std::max (1, pinView.getWidth() - 15);
            const int columns = width >= 740 ? 2 : 1;
            const int columnWidth = width / columns;
            for (int i = 0; i < (int) pinRows.size(); ++i)
                pinRows[(std::size_t) i]->setBounds ((i % columns) * columnWidth + 3, (i / columns) * 70,
                                                     columnWidth - 8, 66);
            pinContent.setSize (width, std::max (1, ((int) pinRows.size() + columns - 1) / columns * 70));
            return;
        }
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
        for (auto& d : deviceRows) { const int height = 34 + (d->enabled ? 54 : 0) + (d->mix ? 53 : 0); d->setBounds (0, y, dw, height); y += height + 4; }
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
        if (! isShowing())
        {
            cancelMacroRamps();
            if (performanceMixer.dragging()) performanceMixer.finishGesture();
            if (mixerMode && ! mixerNeedsReopen) { performanceMixer.close(); mixerNeedsReopen = true; }
            if (midiPanel.armed() || midiEditing)
            { midiPanel.disarm(); midiEditing = false; syncMidiRate(); layoutSurface(); }
            return;
        }
        if (! projectValid())
        {
            cancelMacroRamps();
            // A project may rebuild the grid entirely. If this panel survives,
            // discard every old-project callback before taking its new generation.
            if (dragging) { close (-1); return; }
            midiPanel.disarm(); midiEditing = false; clearRecall();
            if (mixerMode) setMixerMode (false);
            mixerNeedsReopen = leaveMixerPending = false;
            trackButtons.clear(); levelRows.clear(); deviceRows.clear(); paramRows.clear(); pinRows.clear();
            macroEditing = false; activeBank = 0; clearPaste();
            pendingTrack = selected = insert = channel = selectedDevice = -1;
            channelInstance = 0; page = 0; lastDirection.clear();
            search.setText ("", false);
            opened = engine.getOpenCount();
            snapshotSlot = 0; loadSnapshotName();
            bankName.setText (text (engine.getSong().performanceDashboard.bank (activeBank).name), false);
            if (onProjectRebound) onProjectRebound();
            rebuild();
            return;
        }
        if (mixerMode && mixerNeedsReopen)
        { mixerNeedsReopen = false; performanceMixer.open(); }
        if (leaveMixerPending && ! dragging)
        {
            leaveMixerPending = false;
            setMixerMode (false);
        }
        if (mixerMode) performanceMixer.tick();
        // An external pin/slot/device edit must be noticed before draining
        // bank-relative MIDI events. Never dispatch against a changed layout.
        if (! dragging && lastStamp != engine.getSongStamp() && signature != structure())
        {
            if (midiPanel.armed()) { midiPanel.disarm(); layoutNotice = "Dashboard targets changed; re-arm MIDI."; }
            clearRecall(); rebuild(); return;
        }
        tickMacroRamps();
        const bool allowMidi = ! dragging && ! macroEditing && ! midiEditing && ! engine.isBouncing();
        const bool wasArmed = midiPanel.armed();
        midiPanel.tick (! dragging && ! engine.getTransport().playing.load(), allowMidi, midiEditing);
        if (wasArmed && ! midiPanel.armed()) layoutNotice = midiPanel.status();
        if (! dragging && pendingTrack >= 0) { selected = std::exchange (pendingTrack, -1); selectedDevice = -1; page = 0; rebuild(); }
        else if (! dragging && lastStamp != engine.getSongStamp())
        {
            lastStamp = engine.getSongStamp();
            if (signature != structure())
            {
                if (midiPanel.armed()) { midiPanel.disarm(); layoutNotice = "Dashboard targets changed; re-arm MIDI."; }
                rebuild();
            }
            else refreshControls();
        }
        else refreshControls();
    }

    AudioEngine& engine;
    TrackList listTracks;
    std::uint64_t opened;
    int selected = -1, pendingTrack = -1, insert = -1, channel = -1, selectedDevice = -1, page = 0, pages = 1;
    std::uint64_t channelInstance = 0;
    std::string trackKey, insertName, signature;
    std::vector<int> displayedTracks;
    std::map<std::uint64_t, int> lastDirection;
    std::uint64_t lastStamp = 0;
    bool dragging = false, pinFocus = false, macroEditing = false, midiEditing = false, midiFast = false;
    bool mixerMode = false, mixerNeedsReopen = false, leaveMixerPending = false;
    int snapshotSlot = 0;
    std::string snapshotShown;
    std::optional<Snapshot> pendingRecall, pendingCapture;
    std::array<juce::TextButton, Layout::snapshotCount> snapshotButtons;
    juce::TextEditor snapshotName;
    juce::TextButton captureSnapshot, recallSnapshot, cancelRecall, clearSnapshot, copySetup, midiArm, midiSetup, noteFxTemplate;
    MidiPanel midiPanel;
    PerformanceMixerPanel performanceMixer;
    juce::TextButton mixerButton;
    int slewMs = 250;
    juce::TextButton macroSlew;
    std::array<std::optional<MacroRamp>, Layout::macroCount> macroRamps;
    int activeBank = 0;
    std::optional<Layout> pendingPaste, pasteOriginal;
    juce::String layoutNotice;
    std::string bankNameShown;
    std::array<juce::TextButton, Layout::bankCount> bankButtons;
    juce::TextEditor bankName;
    juce::TextButton renameBank, editMacros, copyLayout, pasteLayout, cancelPaste;
    MacroEditor macroEditor;
    juce::Label title, status, tracksTitle, trackTitle, devicesTitle, parametersTitle, pinTitle, chainInfo;
    juce::Label nowLabel, nextLabel, sceneLabel;
    juce::TextButton previousSong, restartSong, nextSong, setListButton, previousScene, nextScene, pinFocusButton;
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
