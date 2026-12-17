#pragma once

#include <initializer_list>
#include <memory>
#include <juce_gui_basics/juce_gui_basics.h>
#include "engine/AudioEngine.h"

namespace lynx::performanceoutput
{
// A device-control popover, not a mixer insert or a project effect.
class Panel final : public juce::Component, private juce::Timer
{
public:
    Panel (AudioEngine& e, juce::Component& parent) : controls (e.performanceOutputControls()), owner (&parent)
    {
        setTitle ("Performance output");
        setSize (420, 334);
        for (auto* c : std::initializer_list<juce::Component*> {
                 &title, &modeLabel, &mode, &trimLabel, &trim, &bassLabel, &bass,
                 &peak, &correlation, &status, &clip, &reset, &clear, &close })
            addAndMakeVisible (*c);
        title.setText ("Performance output", juce::dontSendNotification);
        title.setFont (juce::Font (juce::FontOptions (19.0f)));
        modeLabel.setText ("PA mode", juce::dontSendNotification);
        trimLabel.setText ("Output trim", juce::dontSendNotification);
        bassLabel.setText ("Bass mono frequency", juce::dontSendNotification);
        mode.setTitle ("PA mode");
        mode.addItem ("Stereo", 1);
        mode.addItem ("Dual mono (L + R)", 2);
        mode.addItem ("Mono bass", 3);
        mode.setSelectedId ((int) controls.getMode() + 1, juce::dontSendNotification);
        mode.onChange = [this] {
            if (owner != nullptr && mode.getSelectedId() > 0)
                controls.setMode ((Mode) (mode.getSelectedId() - 1));
            bass.setEnabled (mode.getSelectedId() == 3);
        };
        trim.setTitle ("Output trim in dB");
        trim.setRange (-24.0, 0.0, 0.5);
        trim.setTextValueSuffix (" dB");
        trim.setValue (controls.getTrimDb(), juce::dontSendNotification);
        trim.setDoubleClickReturnValue (true, 0.0);
        trim.onValueChange = [this] { if (owner != nullptr) controls.setTrimDb ((float) trim.getValue()); };
        bass.setTitle ("Bass mono frequency in Hz");
        bass.setRange (40.0, 250.0, 1.0);
        bass.setTextValueSuffix (" Hz");
        bass.setValue (controls.getBassHz(), juce::dontSendNotification);
        bass.setDoubleClickReturnValue (true, 120.0);
        bass.setEnabled (mode.getSelectedId() == 3);
        bass.onValueChange = [this] { if (owner != nullptr) controls.setBassHz ((float) bass.getValue()); };
        for (auto* s : { &trim, &bass })
        {
            s->setSliderStyle (juce::Slider::LinearHorizontal);
            s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 78, 24);
        }
        status.setFont (juce::Font (juce::FontOptions (12.0f)));
        clear.setButtonText ("Clear overload");
        clear.onClick = [this] { if (owner != nullptr) controls.resetClip(); };
        reset.setButtonText ("Reset to stereo");
        reset.onClick = [this] {
            if (owner == nullptr) return;
            controls.setMode (Mode::stereo);
            controls.setTrimDb (0.0f);
            controls.setBassHz (120.0f);
            mode.setSelectedId (1, juce::dontSendNotification);
            trim.setValue (0.0, juce::dontSendNotification);
            bass.setValue (120.0, juce::dontSendNotification);
            bass.setEnabled (false);
        };
        close.setButtonText ("Close");
        close.onClick = [this] { dismiss(); };
        // Drop historical peak readings on opening; keep the overload latch until explicitly cleared.
        controls.takePeakA();
        controls.takePeakB();
        timerCallback();
        startTimerHz (15);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        title.setBounds (r.removeFromTop (30));
        r.removeFromTop (6);
        auto line = [&] (juce::Component& label, juce::Component& control) {
            auto row = r.removeFromTop (30);
            label.setBounds (row.removeFromLeft (153));
            control.setBounds (row.reduced (0, 2));
            r.removeFromTop (4);
        };
        line (modeLabel, mode);
        line (trimLabel, trim);
        line (bassLabel, bass);
        r.removeFromTop (6);
        peak.setBounds (r.removeFromTop (26));
        correlation.setBounds (r.removeFromTop (26));
        clip.setBounds (r.removeFromTop (24));
        status.setBounds (r.removeFromTop (34));
        r.removeFromTop (4);
        auto buttons = r.removeFromTop (28);
        reset.setBounds (buttons.removeFromLeft (131));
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
    static juce::String dbText (float p)
    {
        if (p <= 0.00001f) return "-inf";
        return juce::String (20.0f * std::log10 (p), 1) + " dBFS";
    }
    void timerCallback() override
    {
        if (owner == nullptr)
        {
            stopTimer();
            dismiss();
            return;
        }
        const auto count = controls.getActiveOutputs();
        const auto a = controls.takePeakA(), b = controls.takePeakB();
        juce::String reading = "PA peak (sample): ";
        if (count == 0) reading += "No output";
        else if (count == 1) reading += dbText (std::max (a, b));
        else reading += dbText (a) + "  /  " + dbText (b);
        peak.setText (reading, juce::dontSendNotification);
        const auto co = controls.getCorrelation();
        correlation.setText ("Source correlation: " + (co > 1.0f ? juce::String ("--") : juce::String (co, 2))
                              + (co < -0.25f ? "  (check mono compatibility)" : ""),
                             juce::dontSendNotification);
        const auto over = controls.hasClipped();
        clip.setText (over ? "OVERLOAD: PA sample reached 0 dBFS" : "No PA overload detected",
                      juce::dontSendNotification);
        clip.setColour (juce::Label::textColourId, over ? juce::Colours::orange
                                                       : findColour (juce::Label::textColourId));
        status.setText (count == 0 ? "Start the audio device to monitor the PA output."
                        : ! controls.hasStereoSource() ? "Only one source channel. Enable a stereo pair for fold-down."
                        : count == 1 ? "One PA channel selected. Set its route before the show."
                        : "Device only. Separate cue/direct outputs and exports are unchanged.",
                        juce::dontSendNotification);
    }

    Processor& controls;
    juce::Component::SafePointer<juce::Component> owner;
    juce::Label title, modeLabel, trimLabel, bassLabel, peak, correlation, clip, status;
    juce::ComboBox mode;
    juce::Slider trim, bass;
    juce::TextButton reset, clear, close;
};

inline void showPanel (AudioEngine& engine, juce::Component& parent)
{
    const auto pos = juce::Desktop::getMousePosition();
    const auto anchor = juce::Rectangle<int> (pos.x, pos.y, 1, 1);
    juce::CallOutBox::launchAsynchronously (std::make_unique<Panel> (engine, parent), anchor, nullptr);
}
} // namespace lynx::performanceoutput
