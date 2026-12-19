#pragma once

// Set list of projects (core/SetListFile.h): the window that edits the open .lynxset and steps through it. A row per
// project (the open one marked, the next one with how far its background preload got); double-click opens a project
// (and plays it, if something plays). Previous / Next step through the clip grid's songs, then the projects.

#include <memory>

#include <juce_gui_basics/juce_gui_basics.h>

namespace lynx
{
class MainComponent;

class SetListPanel final : public juce::Component
{
public:
    explicit SetListPanel (MainComponent& main);
    ~SetListPanel() override;

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace lynx
