#pragma once

// Set list of projects (core/SetListFile.h): the open .lynxset, which of its projects is open, and the next one made
// ready in the background while the current one plays:
//   1. a worker thread reads the project (ProjectFile::load) and decodes its samples (AudioEngine::decodeSamplesAhead);
//   2. the message thread gives missing plugins their LYNX substitutes and creates the hosted plugins one per timer
//      tick (PluginHost::preload: the rack build that follows takes the ready instances instead of creating them).
// Opening that project then sets a song whose samples and plugins are there: a moment instead of a full load. A
// project not ready yet (or preloading off) is loaded the usual way. Message thread, except the worker.

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

#include <juce_events/juce_events.h>

#include "core/SetListFile.h"
#include "engine/ProjectFile.h"

namespace lynx
{
class AudioEngine;
struct SampleData;

class SetListRunner final : private juce::Timer
{
public:
    explicit SetListRunner (AudioEngine& engine);
    ~SetListRunner() override;

    // --- the set list -----------------------------------------------------------------------------------------------
    bool isOpen() const noexcept { return open; }
    void openNew();                                                   // an empty set list, not saved yet
    bool load (const juce::File& file, juce::String& error);          // errors of single lines are kept in `warnings`
    bool save (const juce::File& file, juce::String& error);          // (and the set list's file becomes `file`)
    void close();
    const juce::File& file() const noexcept { return setFile; }
    juce::StringArray warnings;

    const projectset::SetList& list() const noexcept { return setList; }
    // Edits (the window): `fn` changes the list; the preload follows what is next now. Marks the set list changed.
    void edit (const std::function<void (projectset::SetList&)>& fn);
    bool changed() const noexcept { return dirty; }

    // An entry's project file (a relative path from the set list's folder; an unsaved set list: as written).
    juce::File projectFile (int entry) const;
    // The entry that is open (−1: the open project is none of them).
    int current() const noexcept { return currentEntry; }
    // The open project changed to `file` (an entry's, or another: −1).
    void projectOpened (const juce::File& file);
    // The entry whose project is `file`, −1 when none.
    int entryOf (const juce::File& file) const;

    // --- the next project -------------------------------------------------------------------------------------------
    // Makes entry `entry` ready in the background (nothing when the set list's preload is off). Another preload stops.
    void preload (int entry);
    // What preload() made for `entry`, if it has at least read the project; nullopt: load it yourself.
    struct Ready
    {
        Song song;
        juce::String savedBy;
        ProjectFile::WindowLayout layout;
        std::vector<std::shared_ptr<const SampleData>> decoded; // keep until the song is set
        bool pluginsDone = false;
    };
    std::optional<Ready> take (int entry);
    // What the window shows about the preload: "", "Reading Ballad...", "Ballad: plugins 3 / 7", "Ballad is ready",
    // "Ballad could not be read: ..."
    juce::String preloadStatus() const;
    int preloadEntry() const noexcept { return job != nullptr ? job->entry : -1; }
    bool preloadReady() const noexcept;

    std::function<void()> onChanged; // the list, the open entry or the preload changed (the window repaints)

private:
    struct Job
    {
        int entry = -1;
        juce::File file;
        juce::Time modified;
        bool preloadPlugins = false;
        std::atomic<bool> readDone { false }, cancelled { false };
        // written by the worker before readDone
        std::optional<Song> song;
        juce::String error, savedBy;
        ProjectFile::WindowLayout layout;
        std::vector<std::shared_ptr<const SampleData>> decoded;
        // message thread, after readDone
        bool adopted = false;
        std::vector<PluginRef> queue;
        std::size_t done = 0;
        std::thread worker;
    };

    void timerCallback() override;
    void cancelJob();
    void joinFinished (bool all);
    void changedNow();

    AudioEngine& engine;
    bool open = false, dirty = false;
    juce::File setFile;
    projectset::SetList setList;
    int currentEntry = -1;
    juce::File currentFile;
    std::unique_ptr<Job> job;
    std::vector<std::unique_ptr<Job>> stopping; // cancelled jobs whose worker has not ended yet
};
} // namespace lynx
