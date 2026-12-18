#pragma once

#include <initializer_list>
#include <memory>
#include <juce_gui_basics/juce_gui_basics.h>
#include "engine/AudioEngine.h"
#include "ui/PerformanceOutputMidiPanel.h"

namespace lynx::performanceoutput
{
inline juce::String modeName (Mode mode)
{
    switch (mode)
    {
        case Mode::dualMono: return "MONO";
        case Mode::monoBass: return "MONO BASS";
        default: return "STEREO";
    }
}

inline juce::String safetyStatus (const Processor& c)
{
    juce::String text;
    if (c.isMuted()) text += "MUTED | ";
    if (! c.isDeviceRunning()) return text + "Device offline";
    if (c.getActiveOutputs() == 0) text += "No PA route | ";
    if (c.hasClipped()) text += "OVERLOAD | ";
    if (c.needsRestart()) text += "Restart audio (limiter) | ";
    if (c.getLimiterActive())
        text += "Limiter " + juce::String (c.getActiveCeilingDb(), 1) + " dBTP";
    else
        text += "Limiter off";
    return text;
}

inline void styleMute (juce::TextButton& button, const Processor& controls)
{
    const auto on = controls.isMuted();
    const auto text = on ? "UNMUTE PA" : "MUTE PA";
    if (button.getButtonText() != text)
        button.setButtonText (text);
    const auto colour = on ? juce::Colour (0xffa32e32)
                           : button.getLookAndFeel().findColour (juce::TextButton::buttonColourId);
    if (button.findColour (juce::TextButton::buttonColourId) != colour)
        button.setColour (juce::TextButton::buttonColourId, colour);
}

// A device-control popover, not a mixer insert or a project effect.
class Panel final : public juce::Component, private juce::Timer
{
public:
    Panel (AudioEngine& e, juce::Component& parent)
        : engine (e), controls (e.performanceOutputControls()), owner (&parent)
    {
        setTitle ("Performance output");
        setSize (480, 552);
        for (auto* c : std::initializer_list<juce::Component*> {
                 &title, &profiles, &load, &remove, &profileName, &save, &profileInfo,
                 &modeLabel, &mode, &trimLabel, &trim, &bassLabel, &bass,
                 &limiter, &ceilingLabel, &ceiling, &limiterInfo,
                 &peak, &correlation, &status, &clip, &reset, &clear, &mute, &close })
            addAndMakeVisible (*c);
        title.setText ("Performance output", juce::dontSendNotification);
        addAndMakeVisible (midiPage);
        midiPage.setButtonText ("MIDI...");
        midiPage.onClick = [this] {
            if (owner == nullptr) return;
            engine.cancelPerformanceMidiLearn();
            midiView = std::make_unique<MidiPanel> (engine, *owner);
            midiView->onBack = [this] {
                if (owner == nullptr) return;
                midiView->setVisible (false);
                readControls();
                for (int i = 0; i < getNumChildComponents(); ++i)
                    if (auto* child = getChildComponent (i); child != midiView.get()) child->setVisible (true);
            };
            for (int i = 0; i < getNumChildComponents(); ++i) getChildComponent (i)->setVisible (false);
            addAndMakeVisible (*midiView);
            midiView->setBounds (getLocalBounds());
        };
        title.setFont (juce::Font (juce::FontOptions (19.0f)));
        profiles.setTextWhenNothingSelected ("Choose venue profile");
        profiles.setTitle ("Saved venue profiles");
        profiles.onChange = [this] {
            if (owner == nullptr) return;
            profileName.setText (profiles.getText(), false);
            updateProfileButtons();
        };
        profileName.setTextToShowWhenEmpty ("Venue name", juce::Colours::grey);
        profileName.setTitle ("Venue name for Save / update");
        profileName.setInputRestrictions (96);
        load.setButtonText ("Load");
        remove.setButtonText ("Delete");
        save.setButtonText ("Save / update");
        save.onClick = [this] {
            if (owner == nullptr) return;
            const auto name = profileName.getText().trim().toStdString();
            const auto error = engine.savePerformanceOutputProfile (name);
            showProfileResult (error, "Saved. Restored muted at the next launch.");
            if (error.isEmpty()) reloadProfiles (name);
        };
        load.onClick = [this] {
            if (owner == nullptr || profiles.getSelectedId() == 0) return;
            const auto name = profiles.getText().toStdString();
            const auto error = engine.loadPerformanceOutputProfile (name);
            showProfileResult (error, "Loaded. Check the limiter status before unmuting.");
            if (error.isEmpty()) { readControls(); reloadProfiles (name); }
        };
        remove.onClick = [this] {
            if (owner == nullptr || profiles.getSelectedId() == 0) return;
            const auto error = engine.deletePerformanceOutputProfile (profiles.getText().toStdString());
            showProfileResult (error, "Deleted. Current audible settings are unchanged.");
            if (error.isEmpty()) reloadProfiles();
        };
        modeLabel.setText ("PA mode", juce::dontSendNotification);
        trimLabel.setText ("Output trim", juce::dontSendNotification);
        bassLabel.setText ("Bass mono frequency", juce::dontSendNotification);
        ceilingLabel.setText ("Limiter ceiling", juce::dontSendNotification);
        mode.setTitle ("PA mode");
        mode.addItem ("Stereo", 1);
        mode.addItem ("Dual mono (L + R)", 2);
        mode.addItem ("Mono bass", 3);
        mode.onChange = [this] {
            if (owner != nullptr && mode.getSelectedId() > 0)
                controls.setMode ((Mode) (mode.getSelectedId() - 1));
            bass.setEnabled (mode.getSelectedId() == 3);
        };
        trim.setTitle ("Output trim in dB");
        trim.setRange (-24.0, 0.0, 0.5);
        trim.setTextValueSuffix (" dB");
        trim.setDoubleClickReturnValue (true, 0.0);
        trim.onValueChange = [this] { if (owner != nullptr) controls.setTrimDb ((float) trim.getValue()); };
        bass.setTitle ("Bass mono frequency in Hz");
        bass.setRange (40.0, 250.0, 1.0);
        bass.setTextValueSuffix (" Hz");
        bass.setDoubleClickReturnValue (true, 120.0);
        bass.onValueChange = [this] { if (owner != nullptr) controls.setBassHz ((float) bass.getValue()); };
        limiter.setButtonText ("Enable PA inter-sample limiter (next device start)");
        limiter.onClick = [this] {
            if (owner != nullptr) controls.setLimiterRequested (limiter.getToggleState());
            ceiling.setEnabled (limiter.getToggleState());
        };
        ceiling.setTitle ("Limiter ceiling, estimated dBTP");
        ceiling.setRange (-6.0, -0.5, 0.1);
        ceiling.setTextValueSuffix (" dBTP");
        ceiling.setDoubleClickReturnValue (true, -1.0);
        ceiling.onValueChange = [this] { if (owner != nullptr) controls.setCeilingDb ((float) ceiling.getValue()); };
        for (auto* s : { &trim, &bass, &ceiling })
        {
            s->setSliderStyle (juce::Slider::LinearHorizontal);
            s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 85, 24);
        }
        for (auto* label : { &profileInfo, &limiterInfo, &status })
            label->setFont (juce::Font (juce::FontOptions (12.0f)));
        clear.setButtonText ("Clear overload");
        clear.onClick = [this] { if (owner != nullptr) controls.resetClip(); };
        reset.setButtonText ("Neutral stereo");
        reset.onClick = [this] {
            if (owner == nullptr) return;
            const auto error = engine.resetPerformanceOutputProfile();
            showProfileResult (error, "Neutral settings. Mute is unchanged.");
            readControls();
            reloadProfiles();
        };
        mute.onClick = [this] {
            if (owner != nullptr)
            {
                controls.setMuted (! controls.isMuted());
                styleMute (mute, controls);
            }
        };
        mute.setTooltip ("Silence the physical PA outputs only. Separate Cue and direct outputs remain live.");
        close.setButtonText ("Close");
        close.onClick = [this] { dismiss(); };
        readControls();
        reloadProfiles();
        if (engine.performanceOutputProfileError().isNotEmpty())
            showProfileResult (engine.performanceOutputProfileError(), {});
        // Drop historical readings; leave the overload latch until explicitly cleared.
        controls.takePeakA(); controls.takePeakB();
        controls.takeTruePeakA(); controls.takeTruePeakB();
        timerCallback();
        startTimerHz (15);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        auto top = r.removeFromTop (30);
        midiPage.setBounds (top.removeFromRight (75));
        title.setBounds (top);
        if (midiView != nullptr) midiView->setBounds (getLocalBounds());
        r.removeFromTop (4);
        auto pick = r.removeFromTop (29);
        remove.setBounds (pick.removeFromRight (62)); pick.removeFromRight (4);
        load.setBounds (pick.removeFromRight (62)); pick.removeFromRight (4);
        profiles.setBounds (pick);
        r.removeFromTop (4);
        auto names = r.removeFromTop (28);
        save.setBounds (names.removeFromRight (115)); names.removeFromRight (6);
        profileName.setBounds (names);
        profileInfo.setBounds (r.removeFromTop (42));
        r.removeFromTop (5);
        auto line = [&] (juce::Component& label, juce::Component& control) {
            auto row = r.removeFromTop (30);
            label.setBounds (row.removeFromLeft (153));
            control.setBounds (row.reduced (0, 2));
            r.removeFromTop (3);
        };
        line (modeLabel, mode);
        line (trimLabel, trim);
        line (bassLabel, bass);
        r.removeFromTop (4);
        limiter.setBounds (r.removeFromTop (26));
        line (ceilingLabel, ceiling);
        limiterInfo.setBounds (r.removeFromTop (38));
        peak.setBounds (r.removeFromTop (25));
        correlation.setBounds (r.removeFromTop (25));
        clip.setBounds (r.removeFromTop (24));
        status.setBounds (r.removeFromTop (25));
        r.removeFromTop (4);
        mute.setBounds (r.removeFromTop (33));
        r.removeFromTop (5);
        auto buttons = r.removeFromTop (28);
        reset.setBounds (buttons.removeFromLeft (128));
        buttons.removeFromLeft (6);
        clear.setBounds (buttons.removeFromLeft (126));
        close.setBounds (buttons.removeFromRight (80));
    }

private:
    void dismiss()
    {
        if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
            box->dismiss();
    }
    void readControls()
    {
        mode.setSelectedId ((int) controls.getMode() + 1, juce::dontSendNotification);
        trim.setValue (controls.getTrimDb(), juce::dontSendNotification);
        bass.setValue (controls.getBassHz(), juce::dontSendNotification);
        bass.setEnabled (controls.getMode() == Mode::monoBass);
        limiter.setToggleState (controls.getLimiterRequested(), juce::dontSendNotification);
        ceiling.setValue (controls.getCeilingDb(), juce::dontSendNotification);
        ceiling.setEnabled (controls.getLimiterRequested());
    }
    void reloadProfiles (const std::string& preferred = {})
    {
        const auto& store = engine.performanceOutputProfiles();
        const auto selected = preferred.empty() ? store.activeName() : preferred;
        profiles.clear (juce::dontSendNotification);
        int id = 0, selectedId = 0;
        for (const auto& p : store.all())
        {
            profiles.addItem (juce::String::fromUTF8 (p.name.c_str()), ++id);
            if (p.name == selected) selectedId = id;
        }
        profiles.setSelectedId (selectedId, juce::dontSendNotification);
        profileName.setText (selectedId != 0 ? profiles.getText() : juce::String(), false);
        updateProfileButtons();
        if (profileInfo.getText().isEmpty())
            profileInfo.setText (store.activeName().empty() ? "No startup venue selected. Save to restore a profile."
                                : "Startup venue: " + juce::String::fromUTF8 (store.activeName().c_str()) + " (starts muted).",
                                juce::dontSendNotification);
    }
    void updateProfileButtons()
    {
        const auto enabled = engine.canSavePerformanceOutputProfiles();
        profiles.setEnabled (enabled);
        profileName.setEnabled (enabled);
        save.setEnabled (enabled);
        load.setEnabled (enabled && profiles.getSelectedId() != 0);
        remove.setEnabled (enabled && profiles.getSelectedId() != 0);
    }
    void showProfileResult (const juce::String& error, const juce::String& success)
    {
        profileInfo.setText (error.isEmpty() ? success : error, juce::dontSendNotification);
        profileInfo.setColour (juce::Label::textColourId, error.isEmpty() ? findColour (juce::Label::textColourId)
                                                                        : juce::Colours::orange);
    }
    static juce::String dbText (float p)
    {
        return p <= 0.00001f ? juce::String ("-inf") : juce::String (20.0f * std::log10 (p), 1);
    }
    void timerCallback() override
    {
        if (owner == nullptr)
        {
            stopTimer();
            dismiss();
            return;
        }
        // An external PA MIDI move must be reflected in the same controls,
        // without fighting the user's mouse drag or typed slider value.
        if (! juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown())
        {
            mode.setSelectedId ((int) controls.getMode() + 1, juce::dontSendNotification);
            if (! trim.hasKeyboardFocus (true)) trim.setValue (controls.getTrimDb(), juce::dontSendNotification);
            if (! bass.hasKeyboardFocus (true)) bass.setValue (controls.getBassHz(), juce::dontSendNotification);
            bass.setEnabled (controls.getMode() == Mode::monoBass);
        }
        const auto count = controls.getActiveOutputs();
        const auto a = controls.takeTruePeakA(), b = controls.takeTruePeakB();
        controls.takePeakA(); controls.takePeakB();
        juce::String reading = "PA peak (4x est. dBTP): ";
        if (count == 0) reading += "No output";
        else if (count == 1) reading += dbText (std::max (a, b));
        else reading += dbText (a) + " / " + dbText (b);
        peak.setText (reading, juce::dontSendNotification);
        const auto co = controls.getCorrelation();
        correlation.setText ("Source correlation: " + (co > 1.0f ? juce::String ("--") : juce::String (co, 2))
                              + (co < -0.25f ? "  (check mono compatibility)" : ""),
                             juce::dontSendNotification);
        const auto over = controls.hasClipped();
        clip.setText (over ? "OVERLOAD: estimated PA peak reached 0 dBTP (or invalid sample)"
                           : "No PA overload detected", juce::dontSendNotification);
        clip.setColour (juce::Label::textColourId, over ? juce::Colours::orange : findColour (juce::Label::textColourId));
        status.setText (count > 0 && ! controls.hasStereoSource() ? "One source channel: enable a stereo pair for fold-down."
                        : "Separate cue/direct outputs bypass PA protection.", juce::dontSendNotification);
        juce::String info = safetyStatus (controls);
        if (controls.getLimiterActive())
            info += " | GR " + juce::String (-controls.getReductionDb(), 1) + " dB";
        if (! controls.isDeviceRunning() && controls.getLimiterRequested())
            info += " | Limiter will start with device";
        limiterInfo.setText (info, juce::dontSendNotification);
        limiterInfo.setColour (juce::Label::textColourId, controls.needsRestart() ? juce::Colours::orange
                                                                                 : findColour (juce::Label::textColourId));
        styleMute (mute, controls);
    }

    AudioEngine& engine;
    Processor& controls;
    juce::Component::SafePointer<juce::Component> owner;
    juce::Label title, profileInfo, modeLabel, trimLabel, bassLabel, ceilingLabel, limiterInfo, peak, correlation, clip, status;
    juce::ComboBox profiles, mode;
    juce::TextEditor profileName;
    juce::Slider trim, bass, ceiling;
    juce::ToggleButton limiter;
    juce::TextButton load, remove, save, reset, clear, mute, close, midiPage;
    std::unique_ptr<MidiPanel> midiView;
};

inline void showPanel (AudioEngine& engine, juce::Component& parent)
{
    const auto pos = juce::Desktop::getMousePosition();
    const auto anchor = juce::Rectangle<int> (pos.x, pos.y, 1, 1);
    juce::CallOutBox::launchAsynchronously (std::make_unique<Panel> (engine, parent), anchor, nullptr);
}

// Always visible in the clip grid, even when its ordinary footer is hidden.
// Does not consume meter peaks, and never modifies a Song.
class StatusStrip final : public juce::Component, private juce::Timer
{
public:
    static constexpr int height = 28;
    explicit StatusStrip (AudioEngine& e) : engine (e)
    {
        for (auto* c : std::initializer_list<juce::Component*> { &open, &status, &mute })
            addAndMakeVisible (*c);
        setTitle ("PA status");
        open.onClick = [this] { showPanel (engine, *this); };
        mute.onClick = [this] {
            auto& c = engine.performanceOutputControls();
            c.setMuted (! c.isMuted());
            refresh();
        };
        mute.setTooltip ("Safety mute for the physical PA channels; separate cue/direct channels stay live.");
        status.setFont (juce::Font (juce::FontOptions (12.0f)));
        refresh();
        startTimerHz (10);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (4, 2);
        mute.setBounds (r.removeFromRight (std::min (104, r.getWidth() / 2)));
        r.removeFromRight (4);
        open.setBounds (r.removeFromLeft (std::min (122, r.getWidth())));
        status.setBounds (r.reduced (4, 0));
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (findColour (juce::ResizableWindow::backgroundColourId));
    }

private:
    void timerCallback() override { if (isShowing()) refresh(); }
    void refresh()
    {
        const auto& c = engine.performanceOutputControls();
        const auto label = "PA: " + modeName (c.getMode());
        if (open.getButtonText() != label) open.setButtonText (label);
        const auto summary = safetyStatus (c);
        open.setTooltip (summary + " | Open Performance output");
        status.setText (summary, juce::dontSendNotification);
        status.setColour (juce::Label::textColourId, c.isMuted() || c.hasClipped() || c.needsRestart()
                          ? juce::Colours::orange : findColour (juce::Label::textColourId));
        styleMute (mute, c);
    }
    AudioEngine& engine;
    juce::TextButton open, mute;
    juce::Label status;
};
} // namespace lynx::performanceoutput
