#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "engine/AudioEngine.h"
#include <functional>

namespace lynx::performanceoutput
{
class MidiPresetPanel final : public juce::Component, private juce::Timer
{
public:
    MidiPresetPanel (AudioEngine& e, juce::Component& parent, std::string chosenInput)
        : engine (e), owner (&parent), input (std::move (chosenInput))
    {
        for (auto* c : std::initializer_list<juce::Component*> {
                 &title, &back, &target, &preset, &preview, &confirm, &apply,
                 &nameLabel, &name, &save, &remove, &message })
            addAndMakeVisible (*c);
        title.setText ("PA controller presets", juce::dontSendNotification);
        title.setFont (juce::Font (juce::FontOptions (19.0f)));
        back.setButtonText ("Back");
        back.onClick = [this] { if (owner != nullptr && onBack) onBack(); };
        target.setText ("Target MIDI input: " + juce::String::fromUTF8 (input.c_str()), juce::dontSendNotification);
        preset.setTextWhenNothingSelected ("Choose controller preset");
        preset.onChange = [this] { confirm.setToggleState (false, juce::dontSendNotification); refreshPreview(); };
        preview.setMultiLine (true);
        preview.setReadOnly (true);
        preview.setScrollbarsShown (true);
        preview.setFont (juce::Font (juce::FontOptions (13.0f)));
        confirm.setButtonText ("Replace PA mappings for this input");
        confirm.onClick = [this] { updateButtons(); };
        apply.setButtonText ("Apply selected preset");
        apply.onClick = [this] {
            if (owner == nullptr || ! confirm.getToggleState()) return;
            if (const auto* p = selectedPreset())
            {
                const auto error = engine.applyPerformanceMidiPreset (input, *p);
                showResult (error, "Preset applied. Test the controls before enabling PA MIDI.");
                confirm.setToggleState (false, juce::dontSendNotification);
                updateButtons();
            }
        };
        nameLabel.setText ("Save this input's PA mappings as a reusable preset", juce::dontSendNotification);
        name.setTextToShowWhenEmpty ("Preset name", juce::Colours::grey);
        name.setInputRestrictions (96);
        name.onTextChange = [this] { updateButtons(); };
        save.setButtonText ("Save / update");
        save.onClick = [this] {
            if (owner == nullptr) return;
            const auto savedName = name.getText().trim().toStdString();
            const auto error = engine.savePerformanceMidiPreset (savedName, input);
            showResult (error, "Current input mappings saved. No active assignments changed.");
            if (error.isEmpty()) refreshList (savedName);
        };
        remove.setButtonText ("Delete saved preset");
        remove.onClick = [this] {
            if (owner == nullptr || ! selectedUserPreset()) return;
            if (const auto* p = selectedPreset())
            {
                const auto error = engine.deletePerformanceMidiPreset (p->name);
                showResult (error, "Saved preset deleted. Active assignments unchanged.");
                if (error.isEmpty()) refreshList();
            }
        };
        message.setFont (juce::Font (juce::FontOptions (12.0f)));
        refreshList();
        if (engine.performanceMidiPresetError().isNotEmpty())
            showResult (engine.performanceMidiPresetError(), {});
        startTimerHz (5);
    }
    std::function<void()> onBack;

    void paint (juce::Graphics& g) override
    {
        g.fillAll (findColour (juce::ResizableWindow::backgroundColourId));
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        auto top = r.removeFromTop (30);
        back.setBounds (top.removeFromRight (70));
        title.setBounds (top);
        r.removeFromTop (4);
        target.setBounds (r.removeFromTop (28));
        preset.setBounds (r.removeFromTop (32));
        r.removeFromTop (8);
        preview.setBounds (r.removeFromTop (170));
        r.removeFromTop (4);
        confirm.setBounds (r.removeFromTop (30));
        apply.setBounds (r.removeFromTop (32));
        r.removeFromTop (18);
        nameLabel.setBounds (r.removeFromTop (24));
        name.setBounds (r.removeFromTop (30));
        r.removeFromTop (4);
        auto row = r.removeFromTop (32);
        save.setBounds (row.removeFromLeft (row.getWidth() / 2).reduced (0, 1));
        row.removeFromLeft (6);
        remove.setBounds (row.reduced (0, 1));
        message.setBounds (r);
    }
private:
    bool selectedUserPreset() const noexcept
    {
        return preset.getSelectedId() > (int) builtInMidiControllerPresets().size();
    }
    const MidiControllerPreset* selectedPreset() const
    {
        if (owner == nullptr) return nullptr;
        const auto id = preset.getSelectedId();
        if (id <= 0) return nullptr;
        const auto& builtIn = builtInMidiControllerPresets();
        if (id <= (int) builtIn.size()) return &builtIn[(std::size_t) (id - 1)];
        const auto& user = engine.performanceMidiPresets().all();
        const auto index = (std::size_t) (id - 1 - (int) builtIn.size());
        return index < user.size() ? &user[index] : nullptr;
    }
    void refreshList (const std::string& selectUser = {})
    {
        if (owner == nullptr) return;
        preset.clear (juce::dontSendNotification);
        int id = 0, selection = 0;
        preset.addSectionHeading ("Built-in layouts (configure hardware first)");
        for (const auto& p : builtInMidiControllerPresets())
            preset.addItem (juce::String::fromUTF8 (p.name.c_str()), ++id);
        preset.addSectionHeading ("My learned layouts");
        for (const auto& p : engine.performanceMidiPresets().all())
        {
            preset.addItem (juce::String::fromUTF8 (p.name.c_str()), ++id);
            if (p.name == selectUser) selection = id;
        }
        // Never auto-select or auto-apply a hardware model.
        preset.setSelectedId (selection, juce::dontSendNotification);
        confirm.setToggleState (false, juce::dontSendNotification);
        refreshPreview();
    }
    void refreshPreview()
    {
        juce::String words = "Choose a layout. Built-ins use a documented CUSTOM hardware map, except the Launchpad reserved buttons. Learn your own controls if they differ. Loading never enables PA MIDI or changes the venue's sound.";
        if (const auto* p = selectedPreset())
        {
            words = juce::String::fromUTF8 (p->name.c_str()) + "\n";
            if (! p->instructions.empty())
                words += juce::String::fromUTF8 (p->instructions.c_str()) + "\n\n";
            else
                words += "Saved learned layout. Verify that this input runs the same hardware mapping.\n\n";
            if (p->bindings.empty()) words += "No PA assignments: clear this input's PA mappings.\n";
            for (const auto& b : p->bindings)
                words += "Ch " + juce::String (b.address.channel + 1)
                       + (b.address.note ? " Note " : " CC ") + juce::String (b.address.number)
                       + "  -  " + midiActionName (b.action) + (b.feedback ? " (feedback)" : "") + "\n";
            if (selectedUserPreset()) name.setText (juce::String::fromUTF8 (p->name.c_str()), false);
        }
        preview.setText (words, false);
        updateButtons();
    }
    void showResult (const juce::String& error, const juce::String& success)
    {
        message.setText (error.isEmpty() ? success : error, juce::dontSendNotification);
        message.setColour (juce::Label::textColourId, error.isEmpty() ? findColour (juce::Label::textColourId) : juce::Colours::orange);
    }
    void updateButtons()
    {
        if (owner == nullptr) return;
        const bool editable = engine.canEditPerformanceMidi() && ! engine.getTransport().playing.load() && ! engine.isCountingIn();
        const bool storage = editable && engine.performanceMidiPresetError().isEmpty();
        const bool disabled = ! engine.performanceMidiBindings().enabled;
        confirm.setButtonText (disabled ? "Replace PA mappings for this input"
                                         : "Go back and disable PA MIDI first");
        confirm.setEnabled (editable && disabled && selectedPreset() != nullptr);
        if (! confirm.isEnabled()) confirm.setToggleState (false, juce::dontSendNotification);
        apply.setEnabled (confirm.isEnabled() && confirm.getToggleState());
        apply.setTooltip (disabled ? "Replace only the selected input's PA bindings." : "Disable PA MIDI globally on the assignments page first.");
        name.setEnabled (storage);
        save.setEnabled (storage && name.getText().trim().isNotEmpty());
        remove.setEnabled (storage && selectedUserPreset());
    }
    void timerCallback() override
    {
        if (owner == nullptr) { stopTimer(); return; }
        if (isShowing()) updateButtons();
    }
    AudioEngine& engine;
    juce::Component::SafePointer<juce::Component> owner;
    std::string input;
    juce::Label title, target, nameLabel, message;
    juce::ComboBox preset;
    juce::TextEditor preview, name;
    juce::ToggleButton confirm;
    juce::TextButton back, apply, save, remove;
};
} // namespace lynx::performanceoutput
