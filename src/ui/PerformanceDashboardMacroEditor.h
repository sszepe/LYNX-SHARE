#pragma once

// Setup only. Editing this form never writes a sound parameter.
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <cmath>
#include <functional>
#include "core/PerformanceDashboardState.h"

namespace lynx::dashboard
{
class MacroEditor final : public juce::Component
{
    struct TargetRow final : juce::Component
    {
        juce::ComboBox pin;
        juce::Slider atZero, atOne;
        TargetRow()
        {
            addAndMakeVisible (pin);
            for (auto* s : { &atZero, &atOne })
            {
                addAndMakeVisible (*s);
                s->setSliderStyle (juce::Slider::LinearHorizontal);
                s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 58, 24);
                s->setRange (0.0, 100.0, 0.1);
                s->setTextValueSuffix ("%");
            }
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (2);
            pin.setBounds (r.removeFromLeft (r.getWidth() * 48 / 100)); r.removeFromLeft (8);
            atZero.setBounds (r.removeFromLeft (r.getWidth() / 2)); r.removeFromLeft (8);
            atOne.setBounds (r);
        }
    };
    static juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
public:
    MacroEditor()
    {
        for (auto* c : std::initializer_list<juce::Component*> {
                &title, &slot, &name, &pinHeading, &zeroHeading, &oneHeading, &hint, &message, &save, &clear, &cancel })
            addAndMakeVisible (*c);
        title.setFont (juce::Font (juce::FontOptions (19.0f)));
        pinHeading.setText ("Pinned target", juce::dontSendNotification);
        zeroHeading.setText ("At macro 0%", juce::dontSendNotification);
        oneHeading.setText ("At macro 100%", juce::dontSendNotification);
        hint.setText ("Select up to four continuous pins. A reversed range moves in the opposite direction. Save before switching slots.",
                      juce::dontSendNotification);
        name.setInputRestrictions (64); name.setTextToShowWhenEmpty ("Macro name", juce::Colours::grey);
        save.setButtonText ("Save macro"); clear.setButtonText ("Clear slot"); cancel.setButtonText ("Cancel");
        slot.onChange = [this] { loadSlot(); };
        for (auto& row : rows)
        {
            addAndMakeVisible (row);
            auto* r = &row;
            row.pin.onChange = [this, r] {
                const int index = r->pin.getSelectedId() - 2;
                if (index >= 0 && index < (int) original.pins (bank).size())
                {
                    r->atZero.setValue (0.0, juce::dontSendNotification);
                    // Default mixer range ends at unity, never at the fader's
                    // positive-gain end. Other normalized endpoints are explicit.
                    r->atOne.setValue (original.pins (bank)[(std::size_t) index].kind == Kind::mixerVolume ? 80.0 : 100.0,
                                       juce::dontSendNotification);
                }
                syncEnabled();
            };
        }
        clear.onClick = [this] {
            for (auto& row : rows) row.pin.setSelectedId (1, juce::dontSendNotification);
            setMessage ("Save macro to remove the assignments from this slot.");
            syncEnabled();
        };
        cancel.onClick = [this] { if (onCancel) onCancel(); };
        save.onClick = [this] {
            if (! editable) return;
            Macro m;
            m.name = name.getText().trim().toStdString();
            const auto& pins = original.pins (bank);
            for (const auto& row : rows)
            {
                const auto index = row.pin.getSelectedId() - 2;
                if (index < 0 || index >= (int) pins.size()) continue;
                m.targets.push_back ({ pins[(std::size_t) index], (int) std::lround (row.atZero.getValue() * 10.0),
                                       (int) std::lround (row.atOne.getValue() * 10.0) });
            }
            const auto selected = slot.getSelectedId() - 1;
            auto next = original;
            if (! next.setMacro (bank, selected, std::move (m)))
            {
                setMessage ("Check name, distinct non-zero ranges, and targets. Each pin may belong to one macro in this bank.");
                return;
            }
            if (onSave) onSave (original, std::move (next));
        };
    }

    void open (const Layout& layout, int bankIndex, int initialSlot,
               const std::function<juce::String (const Pin&)>& targetStatus)
    {
        original = layout;
        bank = bankIndex;
        title.setText ("Configure macros / " + utf8 (layout.bank (bank).name), juce::dontSendNotification);
        slot.clear (juce::dontSendNotification);
        for (int i = 0; i < Layout::macroCount; ++i)
        {
            const auto& m = original.macro (bank, i);
            slot.addItem ("Slot " + juce::String (i + 1) + (m.targets.empty() ? juce::String (" (empty)") : " / " + utf8 (m.name)), i + 1);
        }
        for (auto& row : rows)
        {
            row.pin.clear (juce::dontSendNotification);
            row.pin.addItem ("Unused", 1);
            const auto& pins = original.pins (bank);
            for (int i = 0; i < (int) pins.size(); ++i)
                if (valid (Binding { pins[(std::size_t) i], 0, 1000 }))
                {
                    const auto& p = pins[(std::size_t) i];
                    row.pin.addItem (juce::String (i + 1) + ". " + utf8 (p.owner + " / " + p.parameterName)
                                     + (targetStatus ? targetStatus (p) : juce::String()), i + 2);
                }
        }
        slot.setSelectedId (juce::jlimit (0, Layout::macroCount - 1, initialSlot) + 1, juce::dontSendNotification);
        loadSlot();
    }
    void setEditable (bool canEdit)
    {
        editable = canEdit;
        syncEnabled();
    }
    void setMessage (juce::String s) { message.setText (s, juce::dontSendNotification); }
    std::function<void(const Layout&, Layout)> onSave;
    std::function<void()> onCancel;
    void resized() override
    {
        auto r = getLocalBounds().reduced (8);
        title.setBounds (r.removeFromTop (32));
        auto top = r.removeFromTop (30);
        slot.setBounds (top.removeFromLeft (250)); top.removeFromLeft (8); name.setBounds (top.removeFromLeft (300));
        hint.setBounds (r.removeFromTop (35));
        auto headers = r.removeFromTop (24).reduced (2, 0);
        pinHeading.setBounds (headers.removeFromLeft (headers.getWidth() * 48 / 100)); headers.removeFromLeft (8);
        zeroHeading.setBounds (headers.removeFromLeft (headers.getWidth() / 2)); headers.removeFromLeft (8);
        oneHeading.setBounds (headers);
        for (auto& row : rows) row.setBounds (r.removeFromTop (42));
        r.removeFromTop (8);
        auto buttons = r.removeFromTop (32);
        save.setBounds (buttons.removeFromLeft (120)); buttons.removeFromLeft (8);
        clear.setBounds (buttons.removeFromLeft (100)); buttons.removeFromLeft (8);
        cancel.setBounds (buttons.removeFromLeft (100));
        message.setBounds (r.removeFromTop (36));
    }
private:
    void loadSlot()
    {
        const auto i = slot.getSelectedId() - 1;
        if (! Layout::validMacro (i)) return;
        const auto& m = original.macro (bank, i);
        name.setText (m.targets.empty() ? "Macro " + juce::String (i + 1) : utf8 (m.name), false);
        const auto& pins = original.pins (bank);
        for (std::size_t j = 0; j < rows.size(); ++j)
        {
            auto& row = rows[j];
            row.pin.setSelectedId (1, juce::dontSendNotification);
            row.atZero.setValue (0.0, juce::dontSendNotification);
            row.atOne.setValue (100.0, juce::dontSendNotification);
            if (j < m.targets.size())
            {
                const auto& target = m.targets[j];
                const auto it = std::find (pins.begin(), pins.end(), target.pin);
                if (it != pins.end())
                {
                    row.pin.setSelectedId ((int) (it - pins.begin()) + 2, juce::dontSendNotification);
                    row.atZero.setValue (target.atZero / 10.0, juce::dontSendNotification);
                    row.atOne.setValue (target.atOne / 10.0, juce::dontSendNotification);
                }
            }
        }
        setMessage (""); syncEnabled();
    }
    void syncEnabled()
    {
        slot.setEnabled (editable); name.setEnabled (editable);
        save.setEnabled (editable); clear.setEnabled (editable);
        for (auto& row : rows)
        {
            row.pin.setEnabled (editable);
            row.atZero.setEnabled (editable && row.pin.getSelectedId() > 1);
            row.atOne.setEnabled (editable && row.pin.getSelectedId() > 1);
        }
    }
    Layout original;
    int bank = 0;
    bool editable = true;
    juce::Label title, pinHeading, zeroHeading, oneHeading, hint, message;
    juce::ComboBox slot;
    juce::TextEditor name;
    juce::TextButton save, clear, cancel;
    std::array<TargetRow, Layout::maxTargets> rows;
};
} // namespace lynx::dashboard
