#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "engine/AudioEngine.h"
#include "ui/PerformanceOutputMidiPresetPanel.h"
#include <functional>

namespace lynx::performanceoutput
{
inline juce::String addressText (const MidiAddress& a)
{
    return juce::String::fromUTF8 (a.device.c_str()) + " | ch " + juce::String (a.channel + 1)
        + (a.note ? " note " : " CC ") + juce::String (a.number);
}

// A dedicated device-global mapping page. The only persisted edits are explicit
// Save binding / Remove / Enable operations. Learn alone cannot change sound.
class MidiPanel final : public juce::Component, private juce::Timer
{
public:
    MidiPanel (AudioEngine& e, juce::Component& parent) : engine (e), owner (&parent)
    {
        for (auto* c : std::initializer_list<juce::Component*> {
                 &title, &back, &presets, &enable, &deviceLabel, &device, &actionLabel, &action,
                 &learn, &cancel, &capture, &feedback, &ledLabel, &ledValue, &save,
                 &mappingLabel, &mappings, &remove, &mappingInfo, &message })
            addAndMakeVisible (*c);
        title.setText ("PA MIDI assignments", juce::dontSendNotification);
        title.setFont (juce::Font (juce::FontOptions (19.0f)));
        back.setButtonText ("Back");
        back.onClick = [this] { if (owner == nullptr) return; stopLearn(); if (onBack) onBack(); };
        presets.setButtonText ("Presets...");
        presets.onClick = [this] {
            if (owner == nullptr || device.getSelectedId() <= 0) return;
            stopLearn();
            presetView = std::make_unique<MidiPresetPanel> (engine, *owner, device.getText().toStdString());
            presetView->onBack = [this] {
                if (owner == nullptr) return;
                presetView->setVisible (false);
                refreshDevices();
                refreshMappings();
                for (int i = 0; i < getNumChildComponents(); ++i)
                    if (auto* c = getChildComponent (i); c != presetView.get()) c->setVisible (true);
            };
            for (int i = 0; i < getNumChildComponents(); ++i) getChildComponent (i)->setVisible (false);
            addAndMakeVisible (*presetView);
            presetView->setBounds (getLocalBounds());
        };
        enable.setButtonText ("Enable PA MIDI globally");
        enable.onClick = [this] {
            if (owner == nullptr) return;
            stopLearn();
            const auto error = engine.setPerformanceMidiEnabled (enable.getToggleState());
            showResult (error, "PA MIDI setting saved.");
            refreshMappings();
        };
        deviceLabel.setText ("MIDI input", juce::dontSendNotification);
        device.setTextWhenNothingSelected ("Choose controller");
        device.onChange = [this] { stopLearn(); updateButtons(); };
        actionLabel.setText ("PA action", juce::dontSendNotification);
        for (int i = 0; i < (int) MidiAction::count; ++i)
            action.addItem (midiActionName ((MidiAction) i), i + 1);
        action.setSelectedId ((int) MidiAction::mute + 1);
        action.onChange = [this] { stopLearn(); updateButtons(); };
        learn.setButtonText ("Learn control");
        learn.onClick = [this] {
            if (owner == nullptr) return;
            stopLearn();
            const auto error = engine.beginPerformanceMidiLearn (device.getText().toStdString(), selectedAction());
            learning = error.isEmpty();
            showResult (error, "Move the selected controller once. No assignment has been made.");
            updateButtons();
        };
        cancel.setButtonText ("Cancel learn");
        cancel.onClick = [this] { stopLearn(); updateButtons(); };
        feedback.setButtonText ("Send position / LED feedback");
        feedback.setToggleState (true, juce::dontSendNotification);
        ledLabel.setText ("LED on value", juce::dontSendNotification);
        ledValue.setSliderStyle (juce::Slider::LinearHorizontal);
        ledValue.setTextBoxStyle (juce::Slider::TextBoxRight, false, 52, 24);
        ledValue.setRange (1.0, 127.0, 1.0);
        ledValue.setValue (127.0, juce::dontSendNotification);
        ledValue.setTooltip ("For Launchpad palette feedback, choose a palette value (for example 5 red or 21 green).");
        feedback.onClick = [this] { updateButtons(); };
        save.setButtonText ("Save binding");
        save.onClick = [this] {
            if (owner == nullptr || ! captured) return;
            const auto a = selectedAction();
            const bool sendFeedback = feedbackOnly (a) || (canFeedback (a) && feedback.getToggleState());
            const MidiBinding b { *captured, a, sendFeedback, (int) ledValue.getValue() };
            const auto error = engine.addPerformanceMidiBinding (b);
            showResult (error, "Binding saved. This address is reserved exclusively for PA.");
            if (error.isEmpty()) { stopLearn(); refreshMappings(); }
            updateButtons();
        };
        mappingLabel.setText ("Saved assignments", juce::dontSendNotification);
        mappings.setTextWhenNothingSelected ("No selection");
        mappings.onChange = [this] { updateButtons(); };
        remove.setButtonText ("Remove");
        remove.onClick = [this] {
            if (owner == nullptr) return;
            stopLearn();
            const auto id = mappings.getSelectedId();
            if (id <= 0) return;
            const auto error = engine.removePerformanceMidiBinding ((std::size_t) (id - 1));
            showResult (error, "Binding removed.");
            if (error.isEmpty()) refreshMappings();
        };
        for (auto* l : { &capture, &mappingInfo, &message })
            l->setFont (juce::Font (juce::FontOptions (12.0f)));
        refreshDevices();
        refreshMappings();
        if (engine.performanceMidiError().isNotEmpty())
            showResult (engine.performanceMidiError(), {});
        startTimerHz (10);
    }

    ~MidiPanel() override { if (owner != nullptr) engine.cancelPerformanceMidiLearn(); }
    std::function<void()> onBack;

    void stopLearn()
    {
        if (owner != nullptr) engine.cancelPerformanceMidiLearn();
        learning = false;
        captured.reset();
        capture.setText ("No control captured", juce::dontSendNotification);
    }

    void visibilityChanged() override
    {
        if (owner == nullptr) return;
        if (isVisible()) { refreshDevices(); refreshMappings(); updateButtons(); }
        else stopLearn();
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        auto top = r.removeFromTop (30);
        back.setBounds (top.removeFromRight (70));
        top.removeFromRight (5);
        presets.setBounds (top.removeFromRight (85));
        title.setBounds (top);
        if (presetView != nullptr) presetView->setBounds (getLocalBounds());
        r.removeFromTop (4);
        enable.setBounds (r.removeFromTop (30));
        r.removeFromTop (8);
        auto row = [&] (juce::Component& label, juce::Component& value) {
            auto line = r.removeFromTop (30);
            label.setBounds (line.removeFromLeft (108));
            value.setBounds (line.reduced (0, 2));
            r.removeFromTop (4);
        };
        row (deviceLabel, device);
        row (actionLabel, action);
        auto buttons = r.removeFromTop (30);
        learn.setBounds (buttons.removeFromLeft (135));
        buttons.removeFromLeft (6);
        cancel.setBounds (buttons.removeFromLeft (120));
        capture.setBounds (r.removeFromTop (44));
        feedback.setBounds (r.removeFromTop (28));
        row (ledLabel, ledValue);
        save.setBounds (r.removeFromTop (32));
        r.removeFromTop (16);
        mappingLabel.setBounds (r.removeFromTop (23));
        auto list = r.removeFromTop (30);
        remove.setBounds (list.removeFromRight (80)); list.removeFromRight (6);
        mappings.setBounds (list);
        mappingInfo.setBounds (r.removeFromTop (58));
        message.setBounds (r.removeFromTop (64));
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (findColour (juce::ResizableWindow::backgroundColourId));
    }

private:
    MidiAction selectedAction() const noexcept { return (MidiAction) std::max (0, action.getSelectedId() - 1); }
    void refreshDevices()
    {
        if (owner == nullptr) return;
        const auto old = device.getText();
        device.clear (juce::dontSendNotification);
        int id = 0, selected = 0;
        juce::StringArray seen;
        for (const auto& d : juce::MidiInput::getAvailableDevices())
            if (engine.getDeviceManager().isMidiInputDeviceEnabled (d.identifier) && ! seen.contains (d.name))
            {
                seen.add (d.name);
                device.addItem (d.name, ++id);
                if (d.name == old) selected = id;
            }
        device.setSelectedId (selected != 0 ? selected : (id == 1 ? 1 : 0), juce::dontSendNotification);
        deviceVersion = engine.getMidiDeviceListVersion();
    }
    void refreshMappings()
    {
        if (owner == nullptr) return;
        const auto old = mappings.getSelectedId();
        const auto& store = engine.performanceMidiBindings();
        enable.setToggleState (store.enabled, juce::dontSendNotification);
        mappings.clear (juce::dontSendNotification);
        int id = 0;
        for (const auto& b : store.bindings)
            mappings.addItem (juce::String (midiActionName (b.action)) + " — " + addressText (b.address), ++id);
        mappings.setSelectedId (old > 0 && old <= id ? old : (id > 0 ? 1 : 0), juce::dontSendNotification);
        updateButtons();
    }
    void updateButtons()
    {
        if (owner == nullptr) return;
        const auto stopped = ! engine.getTransport().playing.load() && ! engine.isCountingIn();
        const auto editable = stopped && engine.canEditPerformanceMidi();
        const auto a = selectedAction();
        enable.setEnabled (editable);
        presets.setEnabled (editable && device.getSelectedId() > 0);
        device.setEnabled (editable);
        action.setEnabled (editable);
        learn.setEnabled (editable && device.getSelectedId() > 0 && ! learning);
        cancel.setEnabled (learning || captured.has_value());
        save.setEnabled (editable && captured.has_value());
        remove.setEnabled (editable && mappings.getSelectedId() > 0);
        if (feedbackOnly (a)) feedback.setToggleState (true, juce::dontSendNotification);
        else if (! canFeedback (a)) feedback.setToggleState (false, juce::dontSendNotification);
        feedback.setEnabled (editable && canFeedback (a) && ! feedbackOnly (a));
        ledValue.setEnabled (editable && ! continuous (a) && canFeedback (a)
                             && (feedbackOnly (a) || feedback.getToggleState()));
        const auto& store = engine.performanceMidiBindings();
        const auto index = mappings.getSelectedId() - 1;
        if (index >= 0 && index < (int) store.bindings.size())
        {
            const auto& b = store.bindings[(std::size_t) index];
            mappingInfo.setText (addressText (b.address) + " | " + engine.performanceMidiBindingStatus (b),
                                 juce::dontSendNotification);
        }
        else
            mappingInfo.setText ("PA bindings take priority over project MIDI links. Controller-profile addresses are protected.",
                                 juce::dontSendNotification);
    }
    void showResult (const juce::String& error, const juce::String& success)
    {
        message.setText (error.isEmpty() ? success : error, juce::dontSendNotification);
        message.setColour (juce::Label::textColourId, error.isEmpty() ? findColour (juce::Label::textColourId) : juce::Colours::orange);
    }
    void timerCallback() override
    {
        if (owner == nullptr) { stopTimer(); return; }
        if (! isShowing()) return;
        if (deviceVersion != engine.getMidiDeviceListVersion()) { stopLearn(); refreshDevices(); }
        if (! engine.canEditPerformanceMidi() || engine.getTransport().playing.load() || engine.isCountingIn())
        {
            if (learning || captured) stopLearn();
        }
        if (learning && ! captured)
            if (auto c = engine.capturedPerformanceMidi())
            {
                captured = std::move (c);
                capture.setText (addressText (*captured), juce::dontSendNotification);
                showResult ({}, "Check the address and press Save binding. Existing profile addresses cannot be taken.");
            }
        updateButtons();
    }

    AudioEngine& engine;
    juce::Component::SafePointer<juce::Component> owner;
    juce::Label title, deviceLabel, actionLabel, capture, ledLabel, mappingLabel, mappingInfo, message;
    juce::ComboBox device, action, mappings;
    juce::ToggleButton enable, feedback;
    juce::Slider ledValue;
    juce::TextButton back, presets, learn, cancel, save, remove;
    std::unique_ptr<MidiPresetPanel> presetView;
    std::optional<MidiAddress> captured;
    bool learning = false;
    int deviceVersion = -1;
};
} // namespace lynx::performanceoutput
