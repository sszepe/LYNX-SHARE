#include "engine/SetListRunner.h"

#include "engine/AudioEngine.h"
#include "engine/PluginHost.h"

#include <algorithm>

namespace lynx
{
namespace
{
juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
} // namespace

SetListRunner::SetListRunner (AudioEngine& e) : engine (e) {}

SetListRunner::~SetListRunner()
{
    stopTimer();
    cancelJob();
    stopTimer();
    joinFinished (true);
}

void SetListRunner::changedNow()
{
    if (onChanged != nullptr)
        onChanged();
}

void SetListRunner::openNew()
{
    close();
    open = true;
    dirty = false;
    setFile = juce::File();
    setList = {};
    projectOpened (currentFile);
}

bool SetListRunner::load (const juce::File& file, juce::String& error)
{
    juce::String text;
    if (! file.existsAsFile() || (text = file.loadFileAsString()).isEmpty())
    {
        error = file.existsAsFile() ? juce::String ("the file is empty") : juce::String ("the file is not there");
        return false;
    }
    auto parsed = projectset::parse (text.toStdString());
    // File identity is used for following the current entry. Do not silently choose the first of duplicate paths.
    std::vector<juce::File> seen;
    for (const auto& entry : parsed.list.entries)
    {
        const auto path = utf8 (entry.file);
        const auto resolved = juce::File::isAbsolutePath (path) ? juce::File (path) : file.getParentDirectory().getChildFile (path);
        if (std::find (seen.begin(), seen.end(), resolved) != seen.end())
        {
            error = "Duplicate project in set list: " + resolved.getFullPathName();
            return false;
        }
        seen.push_back (resolved);
    }
    close();
    open = true;
    dirty = false;
    setFile = file;
    setList = std::move (parsed.list);
    warnings.clear();
    for (const auto& w : parsed.errors)
        warnings.add (utf8 (w));
    projectOpened (currentFile);
    return true;
}

bool SetListRunner::save (const juce::File& file, juce::String& error)
{
    // relative paths stay relative to the new place where they can (a set list beside its projects moves with them)
    auto list = setList;
    for (int i = 0; i < (int) list.entries.size(); ++i)
    {
        const auto project = projectFile (i);
        list.entries[(std::size_t) i].file = project.isAChildOf (file.getParentDirectory())
                                                 ? project.getRelativePathFrom (file.getParentDirectory()).replaceCharacter ('\\', '/').toStdString()
                                                 : project.getFullPathName().toStdString();
    }
    const auto text = utf8 (projectset::write (list));
    if (! file.replaceWithText (text, false, false, "\n"))
    {
        error = "the file could not be written";
        return false;
    }
    setList = std::move (list);
    setFile = file;
    dirty = false;
    changedNow();
    return true;
}

void SetListRunner::close()
{
    stopTimer();
    cancelJob();
    open = false;
    dirty = false;
    setFile = juce::File();
    setList = {};
    currentEntry = -1;
    warnings.clear();
    engine.setStopAtSongEnd (false);
    changedNow();
}

void SetListRunner::edit (const std::function<void (projectset::SetList&)>& fn)
{
    if (! open)
        return;
    fn (setList);
    dirty = true;
    projectOpened (currentFile); // (the open entry's index may have moved; the next one may be another)
}

juce::File SetListRunner::projectFile (int entry) const
{
    if (entry < 0 || entry >= (int) setList.entries.size())
        return {};
    const auto path = utf8 (setList.entries[(std::size_t) entry].file);
    if (juce::File::isAbsolutePath (path))
        return juce::File (path);
    const auto base = setFile != juce::File() ? setFile.getParentDirectory() : juce::File::getCurrentWorkingDirectory();
    return base.getChildFile (path);
}

int SetListRunner::entryOf (const juce::File& file) const
{
    if (file == juce::File())
        return -1;
    for (int i = 0; i < (int) setList.entries.size(); ++i)
        if (projectFile (i) == file)
            return i;
    return -1;
}

void SetListRunner::projectOpened (const juce::File& file)
{
    if (currentFile != file)
        engine.setStopAtSongEnd (false); // invalidate any pending end event from the previous project
    currentFile = file;
    currentEntry = open ? entryOf (file) : -1;
    const auto projects = open && projectset::usesProjects (setList.navigation);
    const auto& song = engine.getSong();
    // A clip-grid song has its own end policy; an arrangement timeline must not interrupt a live scene set.
    const auto gridSongs = song.clipGrid && ! song.clipGrid->songs.empty();
    engine.setStopAtSongEnd (projects && currentEntry >= 0 && ! gridSongs);
    if (projects && setList.preload && currentEntry >= 0 && currentEntry + 1 < (int) setList.entries.size())
    {
        const auto next = projectFile (currentEntry + 1);
        if (job == nullptr || job->entry != currentEntry + 1 || job->file != next
            || job->preloadPlugins != setList.preloadPlugins || job->modified != next.getLastModificationTime())
            preload (currentEntry + 1);
    }
    else
        cancelJob();
    changedNow();
}

// --- the next project ---------------------------------------------------------------------------------------------

void SetListRunner::preload (int entry)
{
    cancelJob();
    if (! open || ! projectset::usesProjects (setList.navigation) || ! setList.preload || entry < 0 || entry >= (int) setList.entries.size())
        return;
    const auto file = projectFile (entry);
    if (! file.existsAsFile() || ! file.hasFileExtension ("lynx")) // (other formats go through their importers when opened)
        return;
    job = std::make_unique<Job>();
    job->entry = entry;
    job->file = file;
    job->modified = file.getLastModificationTime();
    job->preloadPlugins = setList.preloadPlugins;
    auto* j = job.get();
    auto* e = &engine;
    j->worker = std::thread ([j, e] {
        juce::String error, savedBy;
        ProjectFile::WindowLayout layout;
        auto song = ProjectFile::load (j->file, error, &savedBy, &layout);
        if (song && ! j->cancelled.load())
            j->decoded = e->decodeSamplesAhead (*song);
        j->song = std::move (song);
        j->error = error;
        j->savedBy = savedBy;
        j->layout = std::move (layout);
        j->readDone.store (true);
    });
    startTimer (40);
    changedNow();
}

bool SetListRunner::preloadReady() const noexcept
{
    return job != nullptr && job->readDone.load() && job->adopted && job->done >= job->queue.size() && job->song.has_value();
}

void SetListRunner::timerCallback()
{
    joinFinished (false);
    if (job == nullptr || ! job->readDone.load())
    {
        if (job == nullptr && stopping.empty())
            stopTimer();
        return;
    }
    if (job->worker.joinable())
        job->worker.join();
    if (! job->song)
    {
        if (! job->adopted)
        {
            job->adopted = true;
            changedNow();
        }
        return;
    }
    auto& plugins = engine.getPluginHost();
    if (! job->adopted)
    {
        job->adopted = true;
        if (! engine.pluginsOff())
            plugins.applySubstitutes (*job->song); // (as opening it does: missing plugins get their LYNX substitute)
        if (job->preloadPlugins && ! engine.pluginsOff())
        {
            for (const auto& c : job->song->channels)
                if (c.instrument == InstrumentKind::plugin && ! c.plugin.id.empty())
                    job->queue.push_back (c.plugin);
            for (const auto& track : job->song->mixer)
                for (std::size_t i = 0; i < track.effects.size() && i < (std::size_t) maxEffectSlots; ++i)
                    if (track.effects[i].kind == EffectKind::plugin && ! track.effects[i].plugin.id.empty())
                        job->queue.push_back (track.effects[i].plugin);
        }
        plugins.setPreloadRate (engine.getTransport().sampleRate.load());
        changedNow();
        return;
    }
    if (job->done < job->queue.size())
    {
        // one plugin a tick: the window and the audio go on between them
        const auto& ref = job->queue[job->done];
        auto wanted = 0;
        for (std::size_t i = 0; i <= job->done; ++i)
            wanted += job->queue[i].id == ref.id && job->queue[i].state == ref.state ? 1 : 0;
        plugins.preload (ref, wanted);
        ++job->done;
        changedNow();
        return;
    }
    stopTimer(); // (ready: nothing left to do until it is taken)
    if (! stopping.empty())
        startTimer (500);
}

std::optional<SetListRunner::Ready> SetListRunner::take (int entry)
{
    if (job == nullptr || job->entry != entry || job->file != projectFile (entry) || ! job->readDone.load())
        return std::nullopt;
    if (job->modified != job->file.getLastModificationTime())
    {
        cancelJob(); // The file changed on disk; use the normal loader.
        return std::nullopt;
    }
    if (job->worker.joinable())
        job->worker.join();
    if (! job->song)
        return std::nullopt;
    if (! job->adopted && ! engine.pluginsOff())
        engine.getPluginHost().applySubstitutes (*job->song);
    Ready r;
    r.song = std::move (*job->song);
    r.savedBy = job->savedBy;
    r.layout = std::move (job->layout);
    r.decoded = std::move (job->decoded);
    r.pluginsDone = job->adopted && job->done >= job->queue.size();
    job.reset(); // (its preloaded plugins stay for the rack build that comes next)
    return r;
}

juce::String SetListRunner::preloadStatus() const
{
    if (job == nullptr || job->entry < 0 || job->entry >= (int) setList.entries.size())
        return {};
    const auto name = utf8 (projectset::displayName (setList.entries[(std::size_t) job->entry]));
    if (! job->readDone.load())
        return "Reading " + name + "...";
    if (! job->song)
        return name + " could not be read: " + job->error;
    if (job->adopted && job->done < job->queue.size())
        return name + ": plugins " + juce::String ((int) job->done) + " / " + juce::String ((int) job->queue.size());
    return job->adopted ? name + " is ready" : "Reading " + name + "...";
}

void SetListRunner::cancelJob()
{
    if (job == nullptr)
        return;
    job->cancelled.store (true);
    // the plugins it created wait for no rack: they go
    if (job->done > 0)
    {
        auto& plugins = engine.getPluginHost();
        const auto rate = engine.getTransport().sampleRate.load();
        for (std::size_t i = 0; i < job->done; ++i)
            plugins.discardPreloaded (job->queue[i], rate);
    }
    stopping.push_back (std::move (job));
    startTimer (100);
}

void SetListRunner::joinFinished (bool all)
{
    for (auto it = stopping.begin(); it != stopping.end();)
    {
        auto& j = **it;
        if (all || j.readDone.load())
        {
            if (j.worker.joinable())
                j.worker.join();
            it = stopping.erase (it);
        }
        else
            ++it;
    }
}
} // namespace lynx
