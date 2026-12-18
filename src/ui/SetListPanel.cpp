#include "ui/SetListPanel.h"

#include "core/SetListFile.h"
#include "engine/SetListRunner.h"
#include "ui/FileChoosers.h"
#include "ui/I18n.h"
#include "ui/MainComponent.h"
#include "ui/Theme.h"

namespace lynx
{
using namespace theme;

namespace
{
juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
} // namespace

struct SetListPanel::Impl final : private juce::ListBoxModel, private juce::Timer
{
    SetListPanel& owner;
    MainComponent& main;
    SetListRunner& runner;

    juce::TextEditor name, notes;
    juce::TextButton add { tr ("Add projects...") }, addOpen { tr ("Add this project") }, remove { tr ("Remove") },
        up { tr ("Up") }, down { tr ("Down") };
    juce::ListBox list;
    juce::TextButton previous { tr ("Previous song") }, openSelected { tr ("Open") }, next { tr ("Next song") };
    juce::ToggleButton endNext { tr ("At its end, open the next project and play it") };
    juce::ToggleButton preload { tr ("Make the next project ready while this one plays") }, plugins { tr ("... its plugins too") },
        program { tr ("MIDI Program Change opens a project") };
    juce::ComboBox navigation, changes;
    juce::Label navigationLabel { {}, tr ("Song navigation") };
    juce::Label changesLabel { {}, tr ("Unsaved changes") }, status;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String shownStatus;
    int shownCurrent = -2, shownCount = -1;

    Impl (SetListPanel& o, MainComponent& m) : owner (o), main (m), runner (m.setListRunner())
    {
        for (auto* c : std::initializer_list<juce::Component*> { &name, &add, &addOpen, &remove, &up, &down, &list, &previous, &openSelected, &next,
                                                                 &endNext, &notes, &preload, &plugins, &program, &navigation, &navigationLabel, &changes, &changesLabel, &status })
            owner.addAndMakeVisible (c);
        name.setTextToShowWhenEmpty (tr ("Set list name"), colour::textDisabled);
        name.onTextChange = [this] { runner.edit ([t = name.getText().toStdString()] (projectset::SetList& l) { l.name = t; }); };
        notes.setTextToShowWhenEmpty (tr ("Notes for this song"), colour::textDisabled);
        notes.onTextChange = [this] {
            const auto row = list.getSelectedRow();
            runner.edit ([row, t = notes.getText().toStdString()] (projectset::SetList& l) {
                if (row >= 0 && row < (int) l.entries.size())
                    l.entries[(std::size_t) row].notes = t;
            });
        };
        list.setModel (this);
        list.setRowHeight (30);
        list.setColour (juce::ListBox::backgroundColourId, colour::bg0);
        list.setColour (juce::ListBox::outlineColourId, colour::border);
        list.setOutlineThickness (1);

        add.onClick = [this] { chooseProjects(); };
        addOpen.onClick = [this] {
            const auto file = main.openProjectFile();
            if (file == juce::File())
                return;
            if (runner.entryOf (file) < 0)
                runner.edit ([path = file.getFullPathName().toStdString()] (projectset::SetList& l) { l.entries.push_back ({ path }); });
            refresh (true);
        };
        remove.onClick = [this] {
            const auto row = list.getSelectedRow();
            runner.edit ([row] (projectset::SetList& l) {
                if (row >= 0 && row < (int) l.entries.size())
                    l.entries.erase (l.entries.begin() + row);
            });
            refresh (true);
        };
        up.onClick = [this] { move (-1); };
        down.onClick = [this] { move (1); };
        previous.onClick = [this] { main.stepSetSong (-1); };
        next.onClick = [this] { main.stepSetSong (1); };
        openSelected.onClick = [this] { main.openSetListEntry (list.getSelectedRow(), main.isPlaying()); };
        endNext.onClick = [this] {
            const auto row = list.getSelectedRow();
            runner.edit ([row, on = endNext.getToggleState()] (projectset::SetList& l) {
                if (row >= 0 && row < (int) l.entries.size())
                    l.entries[(std::size_t) row].end = on ? projectset::EntryEnd::next : projectset::EntryEnd::stop;
            });
            list.repaint();
        };
        preload.onClick = [this] { runner.edit ([on = preload.getToggleState()] (projectset::SetList& l) { l.preload = on; }); };
        plugins.onClick = [this] { runner.edit ([on = plugins.getToggleState()] (projectset::SetList& l) { l.preloadPlugins = on; }); };
        program.onClick = [this] { runner.edit ([on = program.getToggleState()] (projectset::SetList& l) { l.programChange = on; }); };
        navigation.addItem (tr ("Projects only"), 1);
        navigation.addItem (tr ("Scenes only"), 2);
        navigation.addItem (tr ("Scenes then projects"), 3);
        navigation.onChange = [this] {
            const auto id = navigation.getSelectedId();
            runner.edit ([id] (projectset::SetList& l) {
                l.navigation = id == 2 ? projectset::Navigation::scenes
                              : id == 3 ? projectset::Navigation::nested : projectset::Navigation::projects;
            });
            refresh (true);
        };
        changes.addItem (tr ("Ask"), 1);
        changes.addItem (tr ("Save them"), 2);
        changes.addItem (tr ("Discard them"), 3);
        changes.onChange = [this] {
            const auto id = changes.getSelectedId();
            runner.edit ([id] (projectset::SetList& l) {
                l.changes = id == 2 ? projectset::Changes::save : id == 3 ? projectset::Changes::discard : projectset::Changes::ask;
            });
        };
        status.setColour (juce::Label::textColourId, colour::textSecondary);
        status.setFont (font (type::small));

        const auto& l = runner.list();
        name.setText (utf8 (l.name), false);
        preload.setToggleState (l.preload, juce::dontSendNotification);
        plugins.setToggleState (l.preloadPlugins, juce::dontSendNotification);
        program.setToggleState (l.programChange, juce::dontSendNotification);
        changes.setSelectedId (l.changes == projectset::Changes::save ? 2 : l.changes == projectset::Changes::discard ? 3 : 1, juce::dontSendNotification);
        if (runner.current() >= 0)
            list.selectRow (runner.current());
        selectionChanged();
        refresh (true);
        startTimer (250);
    }

    ~Impl() override { stopTimer(); }

    void chooseProjects()
    {
        const auto folder = runner.file() != juce::File() ? runner.file().getParentDirectory() : main.openProjectFile().getParentDirectory();
        chooser = ui::makeFileChooser (tr ("Add projects to the set list"), folder,
                                                       "*.lynx;*.flp;*.als;*.dawproject;*.flm;*.mmp;*.mmpz");
        const juce::Component::SafePointer<SetListPanel> safe (&owner);
        ui::launchChooser (chooser, juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::canSelectMultipleItems,
                              [this, safe] (const juce::FileChooser& fc) {
                                  if (safe == nullptr)
                                      return;
                                  const auto files = fc.getResults();
                                  for (const auto& f : files)
                                      if (runner.entryOf (f) < 0)
                                          runner.edit ([path = f.getFullPathName().toStdString()] (projectset::SetList& l) {
                                              l.entries.push_back ({ path });
                                          });
                                  refresh (true);
                              });
    }

    void move (int delta)
    {
        const auto row = list.getSelectedRow();
        auto moved = false;
        runner.edit ([&] (projectset::SetList& l) { moved = projectset::moveEntry (l, row, row + delta); });
        if (moved)
            list.selectRow (row + delta);
        refresh (true);
    }

    void refresh (bool force)
    {
        const auto s = runner.preloadStatus();
        const auto& config = runner.list();
        const auto mode = config.navigation;
        const auto projectMode = runner.isOpen() && projectset::usesProjects (mode);
        navigation.setSelectedId (mode == projectset::Navigation::scenes ? 2 : mode == projectset::Navigation::nested ? 3 : 1,
                                  juce::dontSendNotification);
        navigation.setEnabled (runner.isOpen());
        preload.setEnabled (projectMode);
        plugins.setEnabled (projectMode && config.preload);
        program.setEnabled (projectMode);
        const auto selected = list.getSelectedRow();
        endNext.setEnabled (projectMode && selected >= 0 && selected < (int) config.entries.size());
        const auto open = runner.current();
        const auto count = (int) config.entries.size();
        if (! force && s == shownStatus && open == shownCurrent && count == shownCount)
            return;
        shownStatus = s;
        shownCurrent = open;
        shownCount = count;
        juce::String text = runner.file() != juce::File() ? runner.file().getFileName() : tr ("Not saved yet (File › Set list › Save set list)");
        text << "   " << (open >= 0 ? tr ("Song {0} of {1}", { juce::String (open + 1), juce::String (count) })
                                    : tr ("The open project is not in the set list"));
        if (s.isNotEmpty())
            text << "   " << tr ("Next:") << " " << s;
        if (! runner.warnings.isEmpty())
            text << "   " << runner.warnings[0];
        status.setText (text, juce::dontSendNotification);
        list.updateContent();
        list.repaint();
    }

    void timerCallback() override { refresh (false); }

    int getNumRows() override { return (int) runner.list().entries.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        const auto& entries = runner.list().entries;
        if (row < 0 || row >= (int) entries.size())
            return;
        const auto& e = entries[(std::size_t) row];
        if (selected)
            g.fillAll (colour::bg3);
        auto r = juce::Rectangle<int> (0, 0, width, height).reduced (space::md, 0);
        const auto isOpen = row == runner.current();
        const auto isNext = row == runner.preloadEntry();
        g.setColour (isOpen ? colour::accent : colour::textSecondary);
        g.setFont (font (type::body, isOpen));
        g.drawText (juce::String (row + 1) + ".", r.removeFromLeft (28), juce::Justification::centredLeft, false);
        auto right = r.removeFromRight (190);
        g.setColour (isOpen ? colour::textPrimary : colour::textPrimary.withAlpha (0.85f));
        g.drawText (utf8 (projectset::displayName (e)), r, juce::Justification::centredLeft, true);
        g.setFont (font (type::small));
        g.setColour (colour::textSecondary);
        const auto exists = runner.projectFile (row).existsAsFile();
        juce::String mark = ! exists                                         ? tr ("file not found")
                            : isOpen                                         ? tr ("open")
                            : isNext && runner.preloadReady()                ? tr ("ready")
                            : isNext                                         ? tr ("getting ready")
                                                                             : juce::String();
        mark << (mark.isEmpty() ? "" : "   ") << (e.end == projectset::EntryEnd::next ? tr ("then next") : tr ("then stop"));
        g.drawText (mark, right, juce::Justification::centredRight, true);
    }

    void selectedRowsChanged (int) override { selectionChanged(); }
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override { main.openSetListEntry (row, main.isPlaying()); }

    void selectionChanged()
    {
        const auto row = list.getSelectedRow();
        const auto& entries = runner.list().entries;
        const auto valid = row >= 0 && row < (int) entries.size();
        for (auto* b : { &remove, &up, &down, &openSelected })
            b->setEnabled (valid);
        endNext.setEnabled (valid && projectset::usesProjects (runner.list().navigation));
        notes.setEnabled (valid);
        endNext.setToggleState (valid && entries[(std::size_t) row].end == projectset::EntryEnd::next, juce::dontSendNotification);
        notes.setText (valid ? utf8 (entries[(std::size_t) row].notes) : juce::String(), false);
    }

    void layout (juce::Rectangle<int> r)
    {
        r = r.reduced (space::lg);
        name.setBounds (r.removeFromTop (26));
        r.removeFromTop (space::md);
        auto row = r.removeFromTop (26);
        for (auto* b : { &add, &addOpen, &remove, &up, &down })
        {
            b->setBounds (row.removeFromLeft (b == &add || b == &addOpen ? 120 : 70));
            row.removeFromLeft (space::sm);
        }
        r.removeFromTop (space::md);
        status.setBounds (r.removeFromBottom (20));
        auto options = r.removeFromBottom (5 * 24 + space::md);
        auto n = options.removeFromTop (24);
        navigationLabel.setBounds (n.removeFromLeft (130));
        navigation.setBounds (n.removeFromLeft (220));
        preload.setBounds (options.removeFromTop (24));
        plugins.setBounds (options.removeFromTop (24).withTrimmedLeft (24));
        program.setBounds (options.removeFromTop (24));
        auto c = options.removeFromTop (24);
        changesLabel.setBounds (c.removeFromLeft (130));
        changes.setBounds (c.removeFromLeft (150));
        r.removeFromBottom (space::md);
        notes.setBounds (r.removeFromBottom (26));
        r.removeFromBottom (space::sm);
        endNext.setBounds (r.removeFromBottom (24));
        r.removeFromBottom (space::sm);
        auto transport = r.removeFromBottom (30);
        previous.setBounds (transport.removeFromLeft (130));
        transport.removeFromLeft (space::sm);
        next.setBounds (transport.removeFromRight (130));
        transport.removeFromRight (space::sm);
        openSelected.setBounds (transport.withSizeKeepingCentre (100, transport.getHeight()));
        r.removeFromBottom (space::md);
        list.setBounds (r);
    }
};

SetListPanel::SetListPanel (MainComponent& main)
{
    impl = std::make_unique<Impl> (*this, main);
    setSize (660, 630);
}

SetListPanel::~SetListPanel() = default;

void SetListPanel::paint (juce::Graphics& g) { g.fillAll (colour::bg2); }

void SetListPanel::resized()
{
    if (impl != nullptr)
        impl->layout (getLocalBounds());
}
} // namespace lynx
