#pragma once

// Device-local controller map editor and visible-dashboard message-thread
// dispatcher. The AudioEngine MIDI callback only fills a bounded inbox.
#include <juce_gui_basics/juce_gui_basics.h>
#include "engine/AudioEngine.h"
#include "core/PerformanceDashboardMidi.h"

namespace lynx::dashboard
{
class MidiPanel final : public juce::Component
{
    struct Runtime
    {
        MidiBinding binding;
        Pickup pickup;
        ButtonEdge edge;
        EchoGuard echo;
        int feedback = -1;
    };
    static juce::String string (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
    static juce::File settingsFile() { return PluginHost::settingsFolder().getChildFile ("performance-dashboard-midi.txt"); }
    static std::uint64_t now() noexcept { return (std::uint64_t) juce::Time::getMillisecondCounterHiRes(); }
public:
    explicit MidiPanel (AudioEngine& e) : engine (e)
    {
        for (auto* c : std::initializer_list<juce::Component*> {
                &title, &input, &action, &feedback, &learn, &assign, &remove, &copy, &paste, &cancel, &close, &message, &list })
            addAndMakeVisible (*c);
        title.setText ("Dashboard controller assignments", juce::dontSendNotification);
        title.setFont (juce::Font (juce::FontOptions (19.0f)));
        input.setTextWhenNothingSelected ("Choose MIDI input");
        action.setTextWhenNothingSelected ("Choose action");
        for (int i = 0; i < (int) MidiAction::count; ++i) action.addItem (string (actionName ((MidiAction) i)), i + 1);
        action.setSelectedId (1, juce::dontSendNotification);
        feedback.setButtonText ("Feedback");
        learn.setButtonText ("Learn"); assign.setButtonText ("Assign"); remove.setButtonText ("Remove");
        copy.setButtonText ("Copy device preset"); paste.setButtonText ("Paste device preset");
        cancel.setButtonText ("Cancel learn/paste"); close.setButtonText ("Close");
        list.setReadOnly (true); list.setMultiLine (true); list.setScrollbarsShown (true);
        input.onChange = [this] { clearPending(); refreshSelection(); };
        action.onChange = [this] { clearPending(); refreshSelection(); };
        feedback.onClick = [this] {
            if (! canEdit() || learning || pending || ! feedbackAction (selectedAction())) return;
            auto next = map;
            for (auto b : map.bindings())
                if (b.address.device == device() && b.action == selectedAction())
                {
                    b.feedback = feedback.getToggleState();
                    if (next.upsert (std::move (b)) && save (std::move (next))) show ("Feedback setting saved.");
                    refreshSelection(); return;
                }
        };
        learn.onClick = [this] { beginLearn(); };
        assign.onClick = [this] { assignLearned(); };
        remove.onClick = [this] {
            if (! canEdit()) return;
            clearPending();
            auto next = map;
            if (next.remove (device(), selectedAction()) && save (std::move (next))) show ("Assignment removed.");
            refreshSelection();
        };
        copy.onClick = [this] {
            const auto one = map.onlyDevice (device());
            if (one.bindings().empty()) { show ("No assignments for this input."); return; }
            juce::SystemClipboard::copyTextToClipboard (string (one.toText()));
            show ("Device preset copied. Paste on another selected input to retarget.");
        };
        paste.onClick = [this] { pastePreset(); };
        cancel.onClick = [this] { clearPending(); show ("Cancelled."); refreshSelection(); };
        close.onClick = [this] { clearPending(); if (onClose) onClose(); };
        reloadMap();
    }
    ~MidiPanel() override { disarm(); }

    // Dashboard callbacks, all on the message thread. Returning true from
    // input means the bank/context changed; discard remaining old events.
    std::function<std::optional<int>(MidiAction)> targetValue;
    std::function<bool(MidiAction, int)> onInput;
    std::function<void()> onClose;
    bool armed() const noexcept { return running; }
    juce::String status() const { return lastStatus; }

    bool arm()
    {
        if (running) return true;
        reloadMap();
        if (storageError.isNotEmpty() || engine.dashboardMidiBlocked())
        {
            lastStatus = storageError.isNotEmpty() ? storageError : juce::String ("Exit normal MIDI learn/map mode first.");
            return false;
        }
        clearPending();
        std::vector<MidiAddress> addresses;
        std::vector<std::string> outputs;
        runtime.clear();
        for (const auto& b : map.bindings())
            if (engine.dashboardMidiConflict (b.address).isEmpty())
            {
                runtime.push_back ({ b, {}, {}, {}, -1 });
                addresses.push_back (b.address);
                if (b.feedback) outputs.push_back (b.address.device);
            }
        if (runtime.empty()) { lastStatus = "No free, online dashboard assignments. Open MIDI setup."; return false; }
        if (! engine.dashboardMidiInbox().configure (this, std::move (addresses)))
        { runtime.clear(); lastStatus = "Another dashboard owns MIDI input."; return false; }
        engine.setDashboardFeedbackInputs (std::move (outputs));
        running = true; deviceVersion = engine.getMidiDeviceListVersion();
        lastStatus = juce::String ((int) runtime.size()) + " MIDI assignments armed; move controls to pickup.";
        return true;
    }
    void disarm()
    {
        const bool wasRunning = running;
        const bool owned = engine.dashboardMidiInbox().activeFor (this);
        running = false; clearPending();
        engine.dashboardMidiInbox().clear (this);
        if (wasRunning && (owned || ! engine.dashboardMidiInbox().active())) engine.setDashboardFeedbackInputs ({});
        runtime.clear();
        if (wasRunning) lastStatus = "Dashboard MIDI disarmed.";
    }
    void resetPickup()
    {
        if (! running) return;
        engine.dashboardMidiInbox().drain (this);
        for (auto& r : runtime) { r.pickup.reset(); r.edge = {}; r.feedback = -1; }
    }
    void open()
    {
        disarm(); reloadMap(); refreshInputs(); refreshSelection();
        show (storageError.isNotEmpty() ? storageError :
               juce::String ("Learn only unused controls. Bank-relative macro and pin slots follow the active bank."));
    }
    void tick (bool editable, bool dispatchAllowed, bool editing)
    {
        editingAllowed = editable && editing;
        if (editing)
        {
            if (deviceVersion != engine.getMidiDeviceListVersion()) { clearPending(); refreshInputs(); refreshSelection(); }
            if (! canEdit() && (learning || pending || pendingPreset)) clearPending();
            if (learning)
            {
                if (! engine.dashboardMidiInbox().activeFor (this) || now() - learnStarted > 15000)
                { clearPending(); show ("Learn cancelled or timed out."); }
                else if (const auto address = engine.dashboardMidiInbox().learnedAddress (this))
                {
                    engine.dashboardMidiInbox().clear (this); learning = false;
                    const auto conflict = engine.dashboardMidiConflict (*address);
                    if (conflict.isNotEmpty()) show (conflict);
                    else
                    {
                        pending = *address;
                        show ("Captured " + describe (*address) + ". Click Assign to save; no value was applied.");
                    }
                }
            }
            refreshButtons();
        }
        if (! running) return;
        if (engine.dashboardMidiBlocked() || ! engine.dashboardMidiInbox().activeFor (this) || deviceVersion != engine.getMidiDeviceListVersion())
        { disarm(); lastStatus = "MIDI configuration changed. Re-arm dashboard controls."; return; }
        for (const auto& r : runtime)
            if (engine.dashboardMidiConflict (r.binding.address).isNotEmpty())
            { disarm(); lastStatus = "A MIDI address became unavailable or reserved. Re-arm after checking the map."; return; }
        const auto batch = engine.dashboardMidiInbox().drain (this);
        if (batch.overflow)
        { disarm(); lastStatus = "MIDI queue overflow. Dashboard disarmed; re-arm when ready."; return; }
        if (! dispatchAllowed)
        { resetPickup(); return; }
        for (std::size_t i = 0; i < batch.count; ++i)
        {
            const auto ev = batch.events[i];
            if (ev.binding >= runtime.size()) continue;
            auto& r = runtime[ev.binding];
            if (r.echo.echo (ev.value, now())) continue;
            const auto a = r.binding.action;
            if (continuous (a))
            {
                const auto actual = targetValue ? targetValue (a) : std::nullopt;
                if (! actual) { r.pickup.reset(); continue; }
                if (! r.pickup.input (ev.value, *actual)) continue;
                if (onInput) onInput (a, ev.value);
                const auto after = targetValue ? targetValue (a) : std::nullopt;
                r.pickup.didApply (after.value_or (-1));
            }
            else if (r.edge.input (ev.value) && onInput && onInput (a, ev.value))
            {
                resetPickup();
                // Releases can re-arm button edges, but no queued movement
                // or press from the previous bank operates the new bank.
                for (std::size_t j = i + 1; j < batch.count; ++j)
                    if (batch.events[j].value == 0 && batch.events[j].binding < runtime.size()
                        && ! continuous (runtime[batch.events[j].binding].binding.action))
                        runtime[batch.events[j].binding].edge.input (0);
                break;
            }
        }
        int continuousCount = 0, picked = 0;
        for (const auto& r : runtime)
            if (continuous (r.binding.action)) { ++continuousCount; if (r.pickup.latched) ++picked; }
        lastStatus = "MIDI armed: " + juce::String (picked) + "/" + juce::String (continuousCount) + " absolute controls picked up";
        for (auto& r : runtime)
        {
            if (! r.binding.feedback || ! targetValue) continue;
            const auto actual = targetValue (r.binding.action);
            if (! actual) { r.feedback = -1; continue; } // never drive a motor to zero for a missing target
            if (r.feedback != *actual)
            {
                // Mark before sending: some controllers echo the message.
                r.echo.sent (*actual, now());
                if (engine.sendDashboardFeedback (r.binding.address, *actual)) r.feedback = *actual;
                else r.echo = {};
            }
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8);
        title.setBounds (r.removeFromTop (32));
        auto first = r.removeFromTop (30);
        input.setBounds (first.removeFromLeft (300)); first.removeFromLeft (8);
        action.setBounds (first.removeFromLeft (230)); first.removeFromLeft (8);
        feedback.setBounds (first.removeFromLeft (110));
        r.removeFromTop (5);
        auto buttons = r.removeFromTop (30);
        for (auto [b, w] : std::initializer_list<std::pair<juce::TextButton*, int>> {
                { &learn, 80 }, { &assign, 80 }, { &remove, 80 }, { &copy, 135 }, { &paste, 140 }, { &cancel, 135 }, { &close, 80 } })
        { b->setBounds (buttons.removeFromLeft (w)); buttons.removeFromLeft (4); }
        message.setBounds (r.removeFromTop (38));
        list.setBounds (r);
    }
private:
    void reloadMap()
    {
        const auto file = settingsFile();
        MidiMap next;
        if (file.exists() && (! file.existsAsFile() || file.getSize() > (juce::int64) MidiMap::maxTextSize
                             || ! next.fromText (file.loadFileAsString().toStdString())))
        {
            storageError = "Invalid controller settings; file preserved. Repair or move it before learning.";
            return;
        }
        storageError = juce::String(); map = std::move (next);
    }
    bool canEdit() const
    {
        return editingAllowed && storageError.isEmpty() && ! engine.dashboardMidiBlocked()
            && ! engine.getTransport().playing.load() && ! engine.getTransport().recording.load()
            && ! engine.isSessionRecording() && ! engine.isCountingIn() && ! engine.isBouncing();
    }
    std::string device() const { return input.getText().toStdString(); }
    MidiAction selectedAction() const { return (MidiAction) (action.getSelectedId() - 1); }
    static juce::String describe (const MidiAddress& a)
    {
        return juce::String (a.note ? "Note " : "CC ") + juce::String (a.number) + " / Ch " + juce::String (a.channel + 1);
    }
    void show (juce::String m) { message.setText (m, juce::dontSendNotification); }
    void clearPending()
    {
        if (learning) engine.dashboardMidiInbox().clear (this);
        learning = false; pending.reset(); pendingPreset.reset(); presetOriginal.reset(); presetDevice.clear();
        paste.setButtonText ("Paste device preset");
    }
    void refreshInputs()
    {
        const auto old = input.getText();
        const auto names = engine.getActiveMidiInputs();
        input.clear (juce::dontSendNotification);
        for (const auto& name : names)
        {
            int count = 0;
            for (const auto& other : names) if (name == other) ++count;
            if (count == 1) input.addItem (name, input.getNumItems() + 1);
        }
        if (old.isNotEmpty())
            for (int i = 0; i < input.getNumItems(); ++i)
                if (input.getItemText (i) == old) input.setSelectedItemIndex (i, juce::dontSendNotification);
        if (input.getSelectedId() == 0 && input.getNumItems() > 0) input.setSelectedItemIndex (0, juce::dontSendNotification);
        deviceVersion = engine.getMidiDeviceListVersion();
    }
    void refreshSelection()
    {
        const auto one = map.onlyDevice (device());
        juce::String contents;
        bool fb = false;
        for (const auto& b : one.bindings())
        {
            const auto conflict = engine.dashboardMidiConflict (b.address);
            contents += string (actionName (b.action)) + "   " + describe (b.address)
                        + (b.feedback ? "   Feedback" : "") + (conflict.isNotEmpty() ? "   " + conflict : juce::String()) + "\n";
            if (b.action == selectedAction()) fb = b.feedback;
        }
        list.setText (contents.isEmpty() ? juce::String ("No assignments for this input.") : contents, false);
        feedback.setToggleState (fb, juce::dontSendNotification);
        refreshButtons();
    }
    void refreshButtons()
    {
        const bool edit = canEdit() && input.getSelectedId() > 0 && valid (selectedAction());
        input.setEnabled (! learning); action.setEnabled (! learning);
        learn.setEnabled (edit && ! learning);
        assign.setEnabled (edit && pending.has_value());
        remove.setEnabled (edit && ! learning);
        feedback.setEnabled (edit && feedbackAction (selectedAction()) && ! learning);
        copy.setEnabled (input.getSelectedId() > 0 && ! learning);
        paste.setEnabled (edit && ! learning);
        cancel.setEnabled (learning || pending.has_value() || pendingPreset.has_value());
    }
    void beginLearn()
    {
        if (! canEdit() || input.getSelectedId() <= 0 || ! valid (selectedAction())) return;
        clearPending();
        if (! engine.dashboardMidiInbox().beginLearn (this, device(), continuous (selectedAction())))
        { show ("Another dashboard owns MIDI input."); return; }
        learning = true; learnStarted = now();
        show (continuous (selectedAction()) ? "Move an unused absolute CC control." : "Press and release an unused note or CC button.");
        refreshButtons();
    }
    void assignLearned()
    {
        if (! canEdit() || ! pending) return;
        MidiBinding b { *pending, selectedAction(), feedback.getToggleState() && feedbackAction (selectedAction()) };
        if (b.address.device != device()) { clearPending(); return; }
        auto conflict = engine.dashboardMidiConflict (b.address);
        if (conflict.isNotEmpty()) { show (conflict); return; }
        auto next = map;
        if (! next.upsert (std::move (b))) { show ("Address already assigned to another action, or mapping limit reached."); return; }
        if (save (std::move (next))) { clearPending(); show ("Assignment saved."); }
        refreshSelection();
    }
    void pastePreset()
    {
        if (! canEdit() || input.getSelectedId() <= 0) return;
        if (pendingPreset)
        {
            if (presetDevice != device() || ! presetOriginal || map != *presetOriginal)
            { clearPending(); show ("Settings changed; paste again."); return; }
            for (const auto& b : pendingPreset->bindings())
                if (b.address.device == device() && engine.dashboardMidiConflict (b.address).isNotEmpty())
                { clearPending(); show ("A preset address is no longer free."); return; }
            auto next = std::move (*pendingPreset); clearPending();
            if (save (std::move (next))) show ("Device preset replaced.");
            refreshSelection(); return;
        }
        clearPending();
        MidiMap preset; auto next = map;
        if (! preset.fromText (juce::SystemClipboard::getTextFromClipboard().toStdString()) || ! next.replaceDevice (device(), preset))
        { show ("Clipboard must contain one valid device preset."); return; }
        for (const auto& b : next.bindings())
            if (b.address.device == device() && engine.dashboardMidiConflict (b.address).isNotEmpty())
            { show ("Preset conflicts with a reserved/offline address: " + describe (b.address)); return; }
        pendingPreset = std::move (next); presetOriginal = map; presetDevice = device();
        paste.setButtonText ("Replace device"); show ("Click Replace device to replace all assignments for this input.");
        refreshButtons();
    }
    bool save (MidiMap next)
    {
        if (! canEdit()) return false;
        const auto file = settingsFile();
        // Another dashboard/app instance may have changed the local map.
        // Never overwrite a newer or invalid file with this panel's stale copy.
        MidiMap disk;
        if (file.exists() && (! file.existsAsFile() || file.getSize() > (juce::int64) MidiMap::maxTextSize
                             || ! disk.fromText (file.loadFileAsString().toStdString())))
        { show ("Controller settings changed or became invalid; reopen the dashboard."); return false; }
        if (disk != map) { show ("Controller settings changed elsewhere; reopen the dashboard."); return false; }
        if (file.getParentDirectory().createDirectory().failed()) { show ("Cannot create settings folder."); return false; }
        juce::TemporaryFile temporary (file);
        if (! temporary.getFile().replaceWithText (string (next.toText())) || ! temporary.overwriteTargetFileWithTemporary())
        { show ("Could not save dashboard MIDI settings; previous file kept."); return false; }
        map = std::move (next); return true;
    }
    AudioEngine& engine;
    MidiMap map;
    std::vector<Runtime> runtime;
    bool running = false, learning = false, editingAllowed = false;
    int deviceVersion = 0;
    std::uint64_t learnStarted = 0;
    std::optional<MidiAddress> pending;
    std::optional<MidiMap> pendingPreset, presetOriginal;
    std::string presetDevice;
    juce::String storageError, lastStatus;
    juce::Label title, message;
    juce::ComboBox input, action;
    juce::ToggleButton feedback;
    juce::TextButton learn, assign, remove, copy, paste, cancel, close;
    juce::TextEditor list;
};
} // namespace lynx::dashboard
