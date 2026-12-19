#pragma once

// The performance mixer is a message-thread surface over the existing Song,
// automation and Session meter bank. No new audio path or routing edits.
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include "core/PerformanceMixerState.h"
#include "core/SessionMixer.h"
#include "engine/AudioEngine.h"
#include "ui/Theme.h"

namespace lynx::dashboard
{
class PerformanceMixerPanel final : public juce::Component
{
    static juce::String string (const std::string& value) { return juce::String::fromUTF8 (value.c_str()); }
    static juce::String gainText (float gain)
    {
        if (! std::isfinite (gain) || gain < 0.0f) return "Unavailable";
        if (gain == 0.0f) return "-inf";
        return juce::String (20.0f * std::log10 (gain), 1) + " dB";
    }
    static juce::String panText (double position)
    {
        const auto pan = (int) std::lround (200.0 * position - 100.0);
        return pan == 0 ? juce::String ("C") : juce::String (std::abs (pan)) + (pan < 0 ? " L" : " R");
    }
    static constexpr int topHeight = 32, rowHeight = 29;
    struct PeakView final : juce::Component
    {
        std::array<mixerview::Meter, 2> levels;
        void tick (AudioEngine& e, int insert, double elapsed)
        {
            for (int ch = 0; ch < 2; ++ch)
                levels[(std::size_t) ch].tick (e.getMeters().takeSessionPeak (insert, ch), elapsed);
            repaint();
        }
        void reset (bool all)
        {
            for (auto& level : levels)
                if (all) level = {}; else level.resetOver();
            repaint();
        }
        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds();
            auto readout = r.removeFromBottom (18);
            const bool over = levels[0].over || levels[1].over;
            g.setColour (over ? juce::Colours::orange : juce::Colours::lightgrey);
            g.setFont (juce::Font (juce::FontOptions (11.0f)));
            const auto peak = std::max (levels[0].held, levels[1].held);
            g.drawFittedText (over ? juce::String ("OVER") : peak <= mixerview::floorDb ? juce::String ("-inf") : juce::String (peak, 1),
                              readout, juce::Justification::centred, 1);
            for (int ch = 0; ch < 2; ++ch)
            {
                auto bar = r.removeFromLeft (r.getWidth() / (2 - ch)).reduced (2, 2);
                const auto& meter = levels[(std::size_t) ch];
                g.setColour (juce::Colours::black.withAlpha (0.65f)); g.fillRect (bar);
                const int height = juce::roundToInt ((float) bar.getHeight() * mixerview::meterFraction (meter.level));
                g.setColour (meter.level >= 0.0f ? juce::Colours::orangered : meter.level >= -6.0f ? juce::Colours::gold : juce::Colours::mediumseagreen);
                g.fillRect (bar.withTrimmedTop (bar.getHeight() - height));
                if (meter.held > mixerview::floorDb)
                {
                    const auto y = juce::jlimit (bar.getY(), std::max (bar.getY(), bar.getBottom() - 1),
                        bar.getBottom() - juce::roundToInt ((float) bar.getHeight() * mixerview::meterFraction (meter.held)));
                    g.setColour (juce::Colours::whitesmoke);
                    g.fillRect (bar.getX(), y, bar.getWidth(), 1);
                }
            }
        }
    };
    struct Strip final : juce::Component
    {
        int index = -1, destination = -1;
        int deviceTrack = -1;
        juce::Label name, state, volumeLabel, panLabel, sendLabel;
        juce::Slider volume, pan, send;
        juce::TextButton mute, solo, devices;
        PeakView meter;

        explicit Strip (int i, int to) : index (i), destination (to)
        {
            for (auto* c : std::initializer_list<juce::Component*> {
                &name, &state, &volumeLabel, &panLabel, &sendLabel, &volume, &pan, &send, &mute, &solo, &devices, &meter })
                addAndMakeVisible (*c);
            for (auto* label : { &name, &state, &volumeLabel, &panLabel, &sendLabel })
            {
                label->setJustificationType (juce::Justification::centred);
                label->setFont (juce::Font (juce::FontOptions (12.0f)));
                label->setMinimumHorizontalScale (0.8f);
            }
            name.setFont (juce::Font (juce::FontOptions (14.0f)));
            volume.setSliderStyle (juce::Slider::LinearVertical);
            pan.setSliderStyle (juce::Slider::LinearHorizontal);
            send.setSliderStyle (juce::Slider::LinearHorizontal);
            for (auto* slider : { &volume, &pan, &send })
            {
                slider->setRange (0.0, 1.0, 0.0001);
                slider->setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
                slider->setScrollWheelEnabled (false); // avoid a stray scroll changing gain
                slider->setSliderSnapsToMousePosition (false);
            }
            volume.setDoubleClickReturnValue (true, unityFader);
            pan.setDoubleClickReturnValue (true, 0.5);
            mute.setButtonText ("Mute");
            solo.setButtonText ("Solo");
            solo.setTooltip ("Exclusive mixer solo; click the active solo again to release");
            devices.setButtonText ("Devices");
            if (index == 0)
                for (auto* c : std::initializer_list<juce::Component*> { &volume, &pan, &send, &mute, &solo, &devices, &panLabel, &sendLabel })
                    c->setVisible (false);
        }
        void paint (juce::Graphics& g) override
        {
            g.setColour (juce::Colours::white.withAlpha (0.035f)); g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 5.0f);
            g.setColour (juce::Colours::white.withAlpha (0.10f)); g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 5.0f, 1.0f);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (5);
            name.setBounds (r.removeFromTop (23)); state.setBounds (r.removeFromTop (20));
            if (index == 0)
            {
                volumeLabel.setBounds (r.removeFromBottom (24));
                meter.setBounds (r.reduced (std::max (1, r.getWidth() / 4), 4));
                return;
            }
            devices.setBounds (r.removeFromBottom (27)); r.removeFromBottom (3);
            send.setBounds (r.removeFromBottom (24)); sendLabel.setBounds (r.removeFromBottom (20));
            pan.setBounds (r.removeFromBottom (24)); panLabel.setBounds (r.removeFromBottom (20));
            auto buttons = r.removeFromBottom (28);
            mute.setBounds (buttons.removeFromLeft (buttons.getWidth() / 2).reduced (1, 0));
            solo.setBounds (buttons.reduced (1, 0));
            volumeLabel.setBounds (r.removeFromBottom (20));
            auto meters = r.removeFromRight (std::max (32, r.getWidth() / 2));
            meter.setBounds (meters.reduced (2, 0)); volume.setBounds (r.reduced (5, 0));
        }
    };

public:
    explicit PerformanceMixerPanel (AudioEngine& e) : engine (e)
    {
        for (auto* c : std::initializer_list<juce::Component*> {
            &used, &all, &returns, &previous, &next, &pageLabel, &refreshButton, &resetPeaks, &previousSend, &nextSend, &sendBus, &notice })
            addAndMakeVisible (*c);
        used.setButtonText ("Used"); all.setButtonText ("All inserts"); returns.setButtonText ("Returns");
        previous.setButtonText ("<"); next.setButtonText (">"); refreshButton.setButtonText ("Refresh");
        resetPeaks.setButtonText ("Reset OVER"); previousSend.setButtonText ("<"); nextSend.setButtonText (">");
        refreshButton.setTooltip ("Refresh the used inserts and existing send destinations; never changes the mix");
        resetPeaks.setTooltip ("Clear the local 0 dBFS peak warning");
        sendBus.setMinimumHorizontalScale (0.75f);
        used.onClick = [this] { changeFilter (mixerview::Filter::used); };
        all.onClick = [this] { changeFilter (mixerview::Filter::all); };
        returns.onClick = [this] { changeFilter (mixerview::Filter::returns); };
        previous.onClick = [this] { stepPage (-1); }; next.onClick = [this] { stepPage (1); };
        previousSend.onClick = [this] { stepSend (-1); }; nextSend.onClick = [this] { stepSend (1); };
        refreshButton.onClick = [this] { if (canNavigate()) rebuild (false); };
        resetPeaks.onClick = [this] {
            for (auto& strip : strips) strip->meter.reset (false);
            if (master) master->meter.reset (false);
        };
        notice.setFont (juce::Font (juce::FontOptions (12.0f)));
        notice.setMinimumHorizontalScale (0.75f);
    }

    // Dashboard owns the global mouse gesture and guards all other controls.
    std::function<bool()> canChange;
    std::function<bool()> beginGesture;
    std::function<void()> endGesture;
    std::function<int(int)> gridTrackForInsert;
    std::function<void(int)> onDevices;

    void open()
    {
        if (gesture) finishGesture();
        if (opened != engine.getOpenCount())
        {
            opened = engine.getOpenCount(); filter = mixerview::Filter::used;
            pageIndex = 0; sendDestination = -1;
        }
        rebuild (false);
    }
    void close()
    {
        finishGesture();
        // Drain peaks on next open; no callbacks from hidden strips.
        strips.clear(); master.reset(); keys.clear(); tracks.clear(); buses.clear();
        guard.clear();
    }
    bool dragging() const { return gesture.has_value(); }

    void finishGesture()
    {
        if (! gesture) return;
        const auto target = *gesture;
        gesture.reset();
        if (opened == engine.getOpenCount() && topologyCurrent() && validTarget (target))
            engine.tweakReleased (target);
        if (endGesture) endGesture();
    }

    void tick()
    {
        if (! isShowing() || opened != engine.getOpenCount() || ! guard.initialized()) return;
        if (! topologyCurrent() && ! gesture) { rebuild (false); return; }
        if (! topologyCurrent())
        {
            notice.setText ("Mixer layout changed; release the control to refresh.", juce::dontSendNotification);
            return;
        }
        const auto now = juce::Time::getMillisecondCounterHiRes();
        const auto elapsed = std::clamp ((now - lastTick) / 1000.0, 0.0, 1.0);
        lastTick = now;
        const auto& song = engine.getSong();
        const bool anySolo = std::any_of (song.mixer.begin(), song.mixer.end(), [] (const auto& track) { return track.solo; });
        const auto audible = anySolo ? song.soloAudible() : std::vector<bool> {};
        for (auto& strip : strips)
        {
            updateStrip (*strip, audible, elapsed);
        }
        if (master) updateStrip (*master, audible, elapsed);
        updateToolbar();
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (3);
        auto top = r.removeFromTop (topHeight);
        used.setBounds (top.removeFromLeft (65).reduced (2, 2));
        all.setBounds (top.removeFromLeft (90).reduced (2, 2));
        returns.setBounds (top.removeFromLeft (80).reduced (2, 2));
        refreshButton.setBounds (top.removeFromLeft (78).reduced (2, 2));
        resetPeaks.setBounds (top.removeFromRight (110).reduced (2, 2));
        next.setBounds (top.removeFromRight (34).reduced (2, 2));
        pageLabel.setBounds (top.removeFromRight (87).reduced (3, 0));
        previous.setBounds (top.removeFromRight (34).reduced (2, 2));
        auto sendRow = r.removeFromTop (rowHeight);
        previousSend.setBounds (sendRow.removeFromLeft (33).reduced (1, 1));
        nextSend.setBounds (sendRow.removeFromRight (33).reduced (1, 1));
        sendBus.setBounds (sendRow.reduced (4, 0));
        notice.setBounds (r.removeFromBottom (24));
        r.removeFromTop (3);
        const int width = r.getWidth() / (mixerview::stripsPerPage + 1);
        if (master) master->setBounds (r.removeFromRight (width).reduced (2, 1));
        for (auto& strip : strips) strip->setBounds (r.removeFromLeft (width).reduced (2, 1));
    }

private:
    bool topologyCurrent()
    {
        return guard.matches (engine.getOpenCount(), engine.getSongStamp(), [this] {
            return mixerview::topologyOf (engine.getSong()) == keys;
        });
    }
    bool viewWritable() const { return isShowing() && opened == engine.getOpenCount() && canChange && canChange(); }
    bool canNavigate() { return viewWritable() && ! gesture && topologyCurrent(); }
    bool validInsert (int i) const
    {
        return mixerview::unambiguous (keys, i) && i < (int) engine.getSong().mixer.size()
            && ! engine.getSong().mixer[(std::size_t) i].deactivated;
    }
    bool validTarget (const AutomationTarget& target) const
    {
        if (! validInsert (target.index)) return false;
        switch (target.kind)
        {
            case AutomationTargetKind::mixerVolume:
            case AutomationTargetKind::mixerPan: return true;
            case AutomationTargetKind::mixerSend:
                return mixerview::hasAudioSend (keys, target.index, target.slot)
                    && engine.getSong().routes (target.index, target.slot)
                    && std::isfinite (engine.getSong().routeLevel (target.index, target.slot))
                    && engine.getSong().routeLevel (target.index, target.slot) > 0.0f
                    && validInsert (target.slot);
            default: return false;
        }
    }
    void changeFilter (mixerview::Filter value)
    {
        if (! canNavigate() || value == filter) return;
        filter = value; pageIndex = 0; rebuild (false);
    }
    void stepPage (int delta)
    {
        if (! canNavigate()) return;
        pageIndex = std::clamp (pageIndex + delta, 0, mixerview::pageCount (tracks.size()) - 1);
        rebuild (true);
    }
    void stepSend (int delta)
    {
        if (! canNavigate()) return;
        const auto it = std::find (buses.begin(), buses.end(), sendDestination);
        if (it == buses.end()) return;
        const auto index = std::distance (buses.begin(), it) + delta;
        if (index < 0 || index >= (std::ptrdiff_t) buses.size()) return;
        sendDestination = buses[(std::size_t) index]; rebuild (true);
    }
    void rebuild (bool preserveLists)
    {
        if (gesture || opened != engine.getOpenCount()) return;
        const auto& song = engine.getSong();
        const auto newKeys = mixerview::topologyOf (song);
        if (! preserveLists || newKeys != keys)
        {
            keys = newKeys;
            tracks = mixerview::inserts (song, keys, filter);
            buses = mixerview::destinations (keys);
        }
        guard.reset (opened, engine.getSongStamp());
        pageIndex = std::clamp (pageIndex, 0, mixerview::pageCount (tracks.size()) - 1);
        if (std::find (buses.begin(), buses.end(), sendDestination) == buses.end())
            sendDestination = buses.empty() ? -1 : buses.front();

        // Keep the fixed master and its over indication across page changes.
        // On a topology/project change, reset readouts rather than attribute
        // a peak from a removed insert to another one.
        if (! preserveLists || keys.empty()) master.reset();
        strips.clear();
        if (! keys.empty() && ! master)
        {
            master = std::make_unique<Strip> (0, -1);
            master->name.setText ("Master", juce::dontSendNotification);
            master->state.setText ("Pre PA / read only", juce::dontSendNotification);
            addAndMakeVisible (*master);
            drain (0);
        }
        for (const int index : mixerview::page (tracks, pageIndex))
        {
            auto strip = std::make_unique<Strip> (index, sendDestination);
            auto& m = *strip;
            auto title = keys[(std::size_t) index].name;
            if (title.empty()) title = "Insert " + std::to_string (index);
            m.name.setText (string (title), juce::dontSendNotification);
            m.name.setTooltip ("Insert " + juce::String (index) + ": " + string (title));
            setupSlider (m.volume, { AutomationTargetKind::mixerVolume, index });
            setupSlider (m.pan, { AutomationTargetKind::mixerPan, index });
            setupSlider (m.send, { AutomationTargetKind::mixerSend, index, sendDestination });
            m.mute.onClick = [this, index] { changeSwitch (index, false); };
            m.solo.onClick = [this, index] { changeSwitch (index, true); };
            m.deviceTrack = gridTrackForInsert ? gridTrackForInsert (index) : -1;
            m.devices.onClick = [this, index, originalTrack = m.deviceTrack] {
                if (! canNavigate() || ! validInsert (index) || ! gridTrackForInsert || ! onDevices) return;
                const auto track = gridTrackForInsert (index);
                if (track >= 0 && track == originalTrack) onDevices (track);
            };
            addAndMakeVisible (m); strips.push_back (std::move (strip)); drain (index);
        }
        lastTick = juce::Time::getMillisecondCounterHiRes();
        resized();
        updateToolbar();
        tick();
    }
    void drain (int index)
    {
        // Old unread peaks from hidden pages are not peaks of this view.
        if (index >= 0 && index < maxMixerTracks)
            for (int ch = 0; ch < 2; ++ch) engine.getMeters().takeSessionPeak (index, ch);
    }
    void setupSlider (juce::Slider& slider, AutomationTarget target)
    {
        if (target.kind == AutomationTargetKind::mixerVolume || target.kind == AutomationTargetKind::mixerSend)
            slider.textFromValueFunction = [] (double position) { return gainText (faderGain ((float) position)); };
        else slider.textFromValueFunction = [] (double position) { return panText (position); };
        slider.onDragStart = [this, target] {
            if (! canNavigate() || ! validTarget (target) || ! beginGesture || ! beginGesture()) return;
            gesture = target;
        };
        slider.onDragEnd = [this, target] {
            if (gesture && *gesture == target) finishGesture();
        };
        slider.onValueChange = [this, &slider, target] {
            if (! viewWritable() || ! topologyCurrent() || ! validTarget (target)) return;
            if (gesture && ! (*gesture == target)) return;
            if (! gesture && slider.isMouseButtonDown()) return;
            // A non-drag reset must also acquire the dashboard's gesture,
            // so it cannot collide with a macro, snapshot or another fader.
            bool temporary = false;
            if (! gesture)
            {
                if (! beginGesture || ! beginGesture()) return;
                gesture = target; temporary = true;
            }
            const auto value = (float) slider.getValue();
            if (std::isfinite (value)) write (target, std::clamp (value, 0.0f, 1.0f));
            if (temporary) finishGesture();
        };
    }
    void write (AutomationTarget target, float value)
    {
        if (! topologyCurrent() || ! validTarget (target)) return;
        if (target.kind == AutomationTargetKind::mixerSend)
        {
            const auto level = mixerview::safeSendGain (faderGain (value), engine.getSong().routeLevel (target.index, target.slot));
            // Use the ordinary Session mixer send edit path, without ever
            // creating a route or changing its pre/post flag.
            engine.editSong ([=] (Song& s) {
                if (s.routes (target.index, target.slot) && s.routeLevel (target.index, target.slot) > 0.0f)
                    s.setRouteLevel (target.index, target.slot, level);
            });
        }
        else engine.editLevels ([=] (Song& s) { s.setTargetValue (target, value); });
        engine.noteTweaked (target);
    }
    void changeSwitch (int index, bool solo)
    {
        if (! canNavigate() || ! validInsert (index) || engine.getSong().mixer[(std::size_t) index].lockState) return;
        engine.editSong ([=] (Song& s) {
            if (solo) sessionmixer::solo (s, index, true);
            else sessionmixer::setActive (s, index, ! sessionmixer::isActive (s, index));
        });
    }
    float shown (AutomationTarget target)
    {
        const auto base = engine.currentTargetValue (target);
        if (! std::isfinite (base) || base < 0.0f) return -1.0f;
        const auto value = (float) engine.getAutomationDisplay().shown (target, base);
        return std::isfinite (value) ? std::clamp (value, 0.0f, 1.0f) : -1.0f;
    }
    void updateStrip (Strip& strip, const std::vector<bool>& audible, double elapsed)
    {
        const int index = strip.index;
        const auto& song = engine.getSong();
        if (index < 0 || index >= (int) song.mixer.size()) return;
        const auto& m = song.mixer[(std::size_t) index];
        if (index < maxMixerTracks) strip.meter.tick (engine, index, elapsed);
        const AutomationTarget volume { AutomationTargetKind::mixerVolume, index };
        const auto v = shown (volume);
        strip.volumeLabel.setText ((index == 0 ? juce::String ("Fader ") : juce::String())
            + (v >= 0.0f ? gainText (faderGain (v)) : juce::String ("Unavailable")), juce::dontSendNotification);
        if (index == 0) return; // indication only, Master and PA stay separate

        const bool valid = validInsert (index);
        const bool buttons = valid && viewWritable() && ! gesture;
        const bool canSlide = valid && viewWritable();
        const bool muted = ! sessionmixer::isActive (song, index);
        const bool soloSuppressed = index < (int) audible.size() && ! audible[(std::size_t) index];
        strip.state.setText (m.deactivated ? "Deactivated" : ! mixerview::unambiguous (keys, index) ? "Name ambiguous"
            : m.lockState ? (muted ? "Mute locked" : m.solo ? "Solo locked" : "Locked")
            : muted ? "Muted" : m.solo ? "Solo" : soloSuppressed ? "Solo excluded" : m.liveReturn ? "Return" : "Insert",
            juce::dontSendNotification);
        strip.mute.setToggleState (muted, juce::dontSendNotification);
        strip.solo.setToggleState (m.solo, juce::dontSendNotification);
        strip.mute.setEnabled (buttons && ! m.lockState);
        strip.solo.setEnabled (buttons && ! m.lockState);
        strip.devices.setEnabled (buttons && strip.deviceTrack >= 0);
        strip.devices.setTooltip ("Show devices for this insert when linked to exactly one visible grid track");
        const auto updateSlider = [this, canSlide] (juce::Slider& slider, AutomationTarget target, float value) {
            const bool own = gesture && *gesture == target;
            // Keep the held component enabled until mouse-up, even if the
            // target is invalidated. Writes are checked independently.
            slider.setEnabled (own || (canSlide && ! gesture && validTarget (target) && value >= 0.0f));
            if (! own && ! slider.isMouseButtonDown() && value >= 0.0f)
                slider.setValue (value, juce::dontSendNotification);
        };
        updateSlider (strip.volume, volume, v);
        const AutomationTarget pan { AutomationTargetKind::mixerPan, index };
        const auto p = shown (pan);
        strip.panLabel.setText (p >= 0.0f ? "Pan " + panText (p) : juce::String ("Pan unavailable"), juce::dontSendNotification);
        updateSlider (strip.pan, pan, p);
        const AutomationTarget send { AutomationTargetKind::mixerSend, index, strip.destination };
        const auto sv = validTarget (send) ? shown (send) : -1.0f;
        updateSlider (strip.send, send, sv);
        const auto sendText = sv >= 0.0f ? juce::String (song.sendPre (index, strip.destination) ? "Pre " : "Post ") + gainText (faderGain (sv))
                                         : juce::String ("No audio send");
        strip.sendLabel.setText (sendText, juce::dontSendNotification);
        strip.send.setTooltip (sendText + " — existing audio routes only; bottom = at most -120 dB, not route removal");
    }
    void updateToolbar()
    {
        const bool enabled = canNavigate();
        used.setToggleState (filter == mixerview::Filter::used, juce::dontSendNotification);
        all.setToggleState (filter == mixerview::Filter::all, juce::dontSendNotification);
        returns.setToggleState (filter == mixerview::Filter::returns, juce::dontSendNotification);
        for (auto* b : { &used, &all, &returns, &refreshButton }) b->setEnabled (enabled);
        previous.setEnabled (enabled && pageIndex > 0);
        next.setEnabled (enabled && pageIndex + 1 < mixerview::pageCount (tracks.size()));
        pageLabel.setText (juce::String (pageIndex + 1) + " / " + juce::String (mixerview::pageCount (tracks.size())), juce::dontSendNotification);
        const auto it = std::find (buses.begin(), buses.end(), sendDestination);
        previousSend.setEnabled (enabled && it != buses.end() && it != buses.begin());
        nextSend.setEnabled (enabled && it != buses.end() && std::next (it) != buses.end());
        sendBus.setText (it != buses.end() ? "Send to: " + string (keys[(std::size_t) sendDestination].name)
                    : juce::String ("No existing non-master audio sends"), juce::dontSendNotification);
        notice.setText (tracks.empty() ? "No inserts in this view. Try All inserts or Refresh."
                        : "Mixer inserts (shared by routed tracks)  |  OVER = peak >= 0 dBFS  |  Master meter is before PA",
                        juce::dontSendNotification);
    }

    AudioEngine& engine;
    std::uint64_t opened = 0;
    mixerview::TopologyGuard guard;
    double lastTick = 0.0;
    mixerview::Filter filter = mixerview::Filter::used;
    mixerview::Topology keys;
    int pageIndex = 0, sendDestination = -1;
    std::vector<int> tracks, buses;
    std::optional<AutomationTarget> gesture;
    juce::TextButton used, all, returns, previous, next, refreshButton, resetPeaks, previousSend, nextSend;
    juce::Label pageLabel, sendBus, notice;
    std::vector<std::unique_ptr<Strip>> strips;
    std::unique_ptr<Strip> master;
};
} // namespace lynx::dashboard
