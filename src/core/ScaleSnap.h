#pragma once

// Snap to scale (round 190an; LYNX's own option, off by default: FL's Piano roll only highlights the scale and its
// free drawing stays the default). One place for what the option means, for every note editor front-end (the FL-style
// Piano roll and the Clip View's note editor share it):
//  - a drawn note lands on the in-scale key nearest to the mouse (a tie goes down);
//  - moved notes (a drag, a clone dropped by a drag, a freshly stamped chord still held) move by scale steps: the
//    grabbed note follows the mouse onto the scale, and every other note moves the same number of scale steps, so a
//    triad stays a triad of the scale (Bitwig 6's Snap to Key and Live 12's scale-degree transpose);
//  - the arrow keys' "one up / one down" is one scale step;
//  - notes that are already off the scale are left alone until they are moved in pitch: a drag along the time axis,
//    a resize, a paste or switching the option on never changes them (Bitwig keeps "Quantize to Key" a separate
//    command; LYNX's is Piano roll menu › Move the notes onto the scale). An off-scale note that is moved in pitch
//    reaches the scale with its first step.
// LYNX extra (Bitwig 6's key changes along the arrangement): the scale can change along the pattern. The Piano roll's key
// markers (core/KeyRegions.h), and with the option on the Playlist's, give each note the scale at its own start
// (scaleAt below): a note is drawn onto the key of the place it is drawn at, and moved notes step along their own key.
// Header only, no JUCE. Tests: tests/ScaleSnap190anTests.inc, tests/ScaleSnapKeys190zzTests.inc.

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <vector>

#include "core/KeyRegions.h"
#include "core/NoteTools.h"
#include "core/Song.h"

namespace lynx::scalesnap
{
struct Scale
{
    int root = 0;    // 0 = C … 11 = B
    int scale = 0;   // index into notetools::scales(); 0 = none
    bool on = false; // the Snap to scale option
    // A key marker's scale (FL's reference scales, not all of them in LYNX's own list): its degrees above the root.
    // When not empty these win over `scale`.
    std::vector<int> degrees {};
    bool hasScale() const noexcept { return ! degrees.empty() || (scale > 0 && scale < (int) notetools::scales().size()); }
    bool active() const noexcept { return on && hasScale(); }
};

// Whether `key` is in the scale (every key without one).
inline bool inScale (const Scale& s, int key) noexcept
{
    if (s.degrees.empty())
        return notetools::inScale (key, s.root, s.scale);
    const auto d = ((key - s.root) % 12 + 12) % 12;
    return std::find (s.degrees.begin(), s.degrees.end(), d) != s.degrees.end();
}

// The in-scale key nearest to `key` (a tie goes down), as notetools::snapToScale; any scale, snap on or off.
inline int nearestInScale (const Scale& s, int key) noexcept
{
    key = std::clamp (key, 0, 127);
    if (! s.hasScale())
        return key;
    for (int d = 0; d < 12; ++d)
    {
        if (key - d >= 0 && inScale (s, key - d))
            return key - d;
        if (key + d <= 127 && inScale (s, key + d))
            return key + d;
    }
    return key;
}

// The next in-scale key up (direction > 0) or down; `key` itself when the keyboard ends first.
inline int nextInScale (const Scale& s, int key, int direction) noexcept
{
    if (direction == 0)
        return key;
    const auto step = direction > 0 ? 1 : -1;
    for (auto k = key + step; k >= 0 && k <= 127; k += step)
        if (! s.active() || inScale (s, k))
            return k;
    return key;
}

// The key of a note drawn at `key`.
inline int drawKey (const Scale& s, int key) noexcept
{
    return s.active() ? nearestInScale (s, key) : key;
}

// The scale steps from `from` up (+) or down (−) to `to`: the in-scale keys passed or reached on the way. `from`
// itself never counts, so an off-scale key is one step away from each of its in-scale neighbours.
inline int stepsBetween (const Scale& s, int from, int to) noexcept
{
    if (! s.active())
        return to - from;
    int steps = 0;
    for (int k = std::min (from, to) + 1; k <= std::max (from, to); ++k)
    {
        const auto passed = to > from ? k : k - 1; // going down: the keys from − 1 … to
        if (passed >= 0 && passed <= 127 && inScale (s, passed))
            ++steps;
    }
    return to > from ? steps : -steps;
}

// `key` moved by `steps` scale steps; stops at the last in-scale key of the keyboard. `done` (if given) gets the
// steps really made.
inline int stepKey (const Scale& s, int key, int steps, int* done = nullptr) noexcept
{
    int made = 0;
    const auto direction = steps > 0 ? 1 : -1;
    for (int i = 0; i < std::abs (steps); ++i)
    {
        const auto next = nextInScale (s, key, direction);
        if (next == key)
            break;
        key = next;
        made += direction;
    }
    if (done != nullptr)
        *done = made;
    return key;
}

// A drag: the scale steps for the whole group when the note grabbed at `grabbedKey` is dragged to the row `mouseKey`.
// 0 while the mouse is on the note's own row (a move along the time axis leaves the pitch alone, also off the scale)
// and while the nearest in-scale key is the grabbed note's own.
inline int dragSteps (const Scale& s, int grabbedKey, int mouseKey) noexcept
{
    if (mouseKey == grabbedKey)
        return 0;
    if (! s.active())
        return mouseKey - grabbedKey;
    const auto target = nearestInScale (s, mouseKey);
    return target == grabbedKey ? 0 : stepsBetween (s, grabbedKey, target);
}

// Moves the notes `indices` by `steps` scale steps (semitones without an active scale). When a note would leave the
// keyboard the whole group stops one step earlier, so it keeps its shape. Returns the steps made.
inline int moveBySteps (Pattern& pattern, const std::vector<int>& indices, int steps, const Scale& s)
{
    if (steps == 0)
        return 0;
    auto possible = steps;
    for (const auto i : indices)
        if (i >= 0 && i < (int) pattern.notes.size())
        {
            int done = 0;
            stepKey (s, pattern.notes[(std::size_t) i].key, steps, &done);
            if (std::abs (done) < std::abs (possible))
                possible = done;
        }
    if (possible != 0)
        for (const auto i : indices)
            if (i >= 0 && i < (int) pattern.notes.size())
                pattern.notes[(std::size_t) i].key = stepKey (s, pattern.notes[(std::size_t) i].key, possible);
    return possible;
}

// --- the scale along the pattern (key markers; LYNX extra, Bitwig's key changes) -------------------------------------
// The scale a note editor uses at a place: `editor` (the toolbar's scale and the Snap to scale switch) where no key marker
// applies or a Default one does, no scale after a Black notes one, else the marker's key (with the editor's switch).
inline Scale scaleFor (const keyregions::State& state, const Scale& editor)
{
    switch (state.kind)
    {
        case keyregions::State::key:
        {
            Scale s;
            s.root = state.value.root;
            s.scale = projectkey::lynxScale (state.value);
            s.on = editor.on;
            s.degrees = projectkey::intervals (state.value);
            return s;
        }
        case keyregions::State::none: return Scale { 0, 0, editor.on, {} };
        case keyregions::State::editor: break;
    }
    return editor;
}

// The scale at each tick of a pattern.
using ScaleAt = std::function<Scale (std::int64_t tick)>;

// `markers` (key markers in pattern ticks; others are ignored) over the editor's own scale.
inline ScaleAt scaleAlong (std::vector<Marker> markers, Scale editor)
{
    if (! keyregions::hasKeyMarkers (markers))
        return [editor] (std::int64_t) { return editor; };
    return [markers = std::move (markers), editor] (std::int64_t tick) { return scaleFor (keyregions::stateAt (markers, tick), editor); };
}

// moveBySteps with each note in the scale at its own start: every note moves `steps` steps of its own key (a chord
// stays a chord of the key it sits in). The group stops together at the keyboard's ends. Returns the steps made.
inline int moveBySteps (Pattern& pattern, const std::vector<int>& indices, int steps, const ScaleAt& scaleAt)
{
    if (steps == 0)
        return 0;
    auto possible = steps;
    for (const auto i : indices)
        if (i >= 0 && i < (int) pattern.notes.size())
        {
            const auto& n = pattern.notes[(std::size_t) i];
            int done = 0;
            stepKey (scaleAt (n.start), n.key, steps, &done);
            if (std::abs (done) < std::abs (possible))
                possible = done;
        }
    if (possible != 0)
        for (const auto i : indices)
            if (i >= 0 && i < (int) pattern.notes.size())
            {
                auto& n = pattern.notes[(std::size_t) i];
                n.key = stepKey (scaleAt (n.start), n.key, possible);
            }
    return possible;
}

// Piano roll menu › Move the notes onto the scale, each note onto the key at its own start (the Snap to scale switch
// does not matter: it is a command).
inline void snapNotes (Pattern& pattern, const std::vector<int>& indices, const ScaleAt& scaleAt)
{
    for (const auto i : indices)
        if (i >= 0 && i < (int) pattern.notes.size())
        {
            auto& n = pattern.notes[(std::size_t) i];
            n.key = nearestInScale (scaleAt (n.start), n.key);
        }
}
} // namespace lynx::scalesnap
