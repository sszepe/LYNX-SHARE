#include "core/Vfx.h"
#include "core/VfxDetail.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace lynx::vfx
{
namespace
{
constexpr std::uint32_t magic = 0x58544d4c; // LMTX
bool validSource (const MatrixSource& a) noexcept
{
    return a.cc >= 0 && a.cc <= 119 && a.channel >= 0 && a.channel <= 16 && a.depth >= -100 && a.depth <= 100
        && std::all_of (a.curve.begin(), a.curve.end(), [] (int v) { return v >= 0 && v <= 100; });
}
bool valid (const MatrixRoute& r) noexcept
{
    const auto in = [] (int v, int lo, int hi) { return v >= lo && v <= hi; };
    if (! in (r.outputCc, 0, 119) || ! in (r.outputChannel, 1, 16)
        || ! in (r.base, 0, 100) || ! in (r.slewMs, 0, 2000)
        || ! in ((int) r.combine, 0, 2)) return false;
    for (int k = 0; k < matrixSourceCount; ++k)
        if (! validSource (matrixSource (r, k))) return false;
    return true;
}
bool validLevels (const MatrixLevels& l) noexcept
{
    return l.base >= 0 && l.base <= 100 && l.depth >= -100 && l.depth <= 100
        && l.secondDepth >= -100 && l.secondDepth <= 100
        && std::all_of (l.extraDepth.begin(), l.extraDepth.end(), [] (int v) { return v >= -100 && v <= 100; });
}
bool validPerformance (const MatrixPerformance& p) noexcept
{
    if (p.sceneCc < -1 || p.sceneCc > 119 || p.channel < 0 || p.channel > 16
        || p.quantizeTicks < 0 || p.quantizeTicks > 15360 || p.fadeTicks < 0 || p.fadeTicks > 15360) return false;
    for (std::size_t i = 0; i < p.clips.size(); ++i)
    {
        const auto& c = p.clips[i];
        if (c.scene < -1 || c.scene >= matrixSceneCount || (c.scene >= 0 && c.uid == 0)) return false;
        if (c.scene >= 0) for (std::size_t j = 0; j < i; ++j)
            if (p.clips[j].scene >= 0 && p.clips[j].uid == c.uid) return false;
    }
    for (std::size_t i = 0; i < p.cues.size(); ++i)
    {
        const auto& c = p.cues[i];
        if (c.tick < 0 || c.scene < -1 || c.scene >= matrixSceneCount) return false;
        if (c.scene >= 0) for (std::size_t j = 0; j < i; ++j)
            if (p.cues[j].scene >= 0 && p.cues[j].tick == c.tick) return false;
    }
    return true;
}
bool extendedV3 (const MatrixSettings& s) noexcept
{
    const MatrixSettings defaults;
    if (s.morphA != 0 || s.morphB != 1) return true;
    for (int i = 2; i < matrixSceneCount; ++i)
        if (s.scenes[(std::size_t) i] != defaults.scenes[(std::size_t) i]) return true;
    const MatrixRoute r;
    for (const auto& a : s.routes)
        if (a.extra != r.extra || a.combine != MatrixCombine::sum || ! a.primaryEnabled) return true;
    const MatrixLevels l;
    for (const auto& scene : s.scenes)
        for (const auto& a : scene.levels)
            if (a.extraDepth != l.extraDepth) return true;
    return false;
}
bool extendedV2 (const MatrixSettings& s) noexcept
{
    const MatrixSettings defaults;
    if (s.scenes != defaults.scenes || s.morphEnabled || s.morphPosition != 0) return true;
    const MatrixRoute r;
    for (const auto& a : s.routes)
        if (a.secondEnabled || a.secondBipolar || a.secondCc != r.secondCc || a.secondChannel != r.secondChannel
            || a.secondDepth != r.secondDepth || a.curve != r.curve || a.secondCurve != r.secondCurve) return true;
    return false;
}

struct ContinuousLevels { float base = 0; std::array<float, matrixSourceCount> depth {}; };
using SceneLevels = std::array<ContinuousLevels, matrixRouteCount>;
ContinuousLevels effective (const MatrixSettings& s, int row) noexcept;
float combined (const MatrixRoute& r, const ContinuousLevels& l, const std::array<float, matrixSourceCount>& inputs) noexcept;

SceneLevels currentLevels (const MatrixSettings& s) noexcept
{
    SceneLevels result {};
    for (int i = 0; i < matrixRouteCount; ++i) result[(std::size_t) i] = effective (s, i);
    return result;
}
SceneLevels sceneLevels (const MatrixScene& scene) noexcept
{
    SceneLevels result {};
    for (std::size_t i = 0; i < result.size(); ++i)
    {
        const auto& l = scene.levels[i];
        result[i] = { (float) l.base, { (float) l.depth, (float) l.secondDepth, (float) l.extraDepth[0], (float) l.extraDepth[1] } };
    }
    return result;
}

// Single message-thread producer, single audio-thread consumer. Fixed
// triple-buffered storage means publishing/taking state never allocates or
// destroys a settings object on the audio thread, even under rapid macro edits.
class MatrixMailbox
{
public:
    explicit MatrixMailbox (MatrixSettings initial) noexcept : slots { initial, initial, initial } {}
    void publish (const MatrixSettings& next) noexcept
    {
        slots[back] = next;
        back = middle.exchange (back | dirty, std::memory_order_acq_rel) & indexMask;
    }
    bool pending() const noexcept { return (middle.load (std::memory_order_acquire) & dirty) != 0; }
    bool take (MatrixSettings& next) noexcept
    {
        if ((middle.load (std::memory_order_acquire) & dirty) == 0) return false;
        front = middle.exchange (front, std::memory_order_acq_rel) & indexMask;
        next = slots[front];
        return true;
    }
private:
    static constexpr unsigned dirty = 4, indexMask = 3;
    std::array<MatrixSettings, 3> slots;
    unsigned back = 2, front = 0;
    std::atomic<unsigned> middle { 1 };
};

class Matrix final : public Processor
{
    struct RouteState
    {
        std::array<float, matrixSourceCount> input { -1.0f, -1.0f, -1.0f, -1.0f };
        double target = -1.0, current = -1.0;
        int lastCc = -1;
        bool firstCc = false;
    };
public:
    explicit Matrix (MatrixSettings initial) : settings (initial), cfg (initial), levels (currentLevels (initial))
    {
        for (auto& row : inputs) for (auto& m : row) m.store (-1.0f, std::memory_order_relaxed);
        for (auto& m : outputs) m.store (-1.0f, std::memory_order_relaxed);
    }
    Kind kind() const noexcept override { return Kind::modulationMatrix; }
    bool configure (const std::vector<std::uint8_t>& bytes) override
    {
        if (const auto next = parseMatrix (bytes)) { settings.publish (*next); return true; }
        return false;
    }
    void requestReleaseAll() noexcept override { reset.store (true, std::memory_order_release); }
    void releaseAll (EventList&) noexcept override
    {
        for (int i = 0; i < matrixRouteCount; ++i) clear (i);
        untilUpdate = 0;
        manualScene.store (-1, std::memory_order_release);
        resetPerformance();
        clipUid.store (0, std::memory_order_relaxed);
    }
    bool busy() const noexcept override
    {
        // A sleeping graph must also consume a pending UI edit/reset.
        if (settings.pending() || reset.load (std::memory_order_acquire) || manualScene.load (std::memory_order_acquire) >= 0) return true;
        // Keep processing if a ramp or a final, not-yet-delivered CC is pending.
        if (! cfg.enabled) return false;
        // A timeline cue can arrive with no input events or held notes.
        if (performanceOn()) return true;
        for (int i = 0; i < matrixRouteCount; ++i)
        {
            const auto& r = cfg.routes[(std::size_t) i];
            const auto& s = lanes[(std::size_t) i];
            if (r.enabled && matrixOutputValid (s.current)
                && (s.current != s.target || (r.sendCc && s.lastCc != midi (s.current))))
                return true;
        }
        // One additional piece delivers the final direct value on Patcher's control cable.
        return settling;
    }
    float controlOutput (int row) const noexcept override
    {
        return ! reset.load (std::memory_order_acquire) && row >= 0 && row < matrixRouteCount ? outputs[(std::size_t) row].load (std::memory_order_relaxed) : -1.0f;
    }
    float matrixInput (int row) const noexcept override { return matrixSourceInput (row, 0); }
    float matrixSecondaryInput (int row) const noexcept override { return matrixSourceInput (row, 1); }
    float matrixSourceInput (int row, int slot) const noexcept override
    {
        return ! reset.load (std::memory_order_acquire) && row >= 0 && row < matrixRouteCount
            && slot >= 0 && slot < matrixSourceCount
            ? inputs[(std::size_t) row][(std::size_t) slot].load (std::memory_order_relaxed) : -1.0f;
    }
    std::uint64_t matrixLearnEvent() const noexcept override { return learn.load (std::memory_order_relaxed); }
    std::uint64_t matrixClipUid() const noexcept override { return clipUid.load (std::memory_order_relaxed); }
    int matrixActiveScene() const noexcept override { return activeScene.load (std::memory_order_relaxed); }
    int matrixQueuedScene() const noexcept override { return queuedScene.load (std::memory_order_relaxed); }
    bool requestMatrixScene (int scene) noexcept override
    {
        if (scene < 0 || scene >= matrixSceneCount) return false;
        manualScene.store (scene, std::memory_order_release); // newest launch wins before the next audio block
        return true;
    }
    float matrixSceneProgress() const noexcept override { return sceneProgress.load (std::memory_order_relaxed); }
    void process (const Event* events, int count, int n, const Transport& t, EventList& out) noexcept override
    {
        if (reset.exchange (false, std::memory_order_acq_rel)) releaseAll (out);
        MatrixSettings next;
        if (settings.take (next))
        {
            for (int i = 0; i < matrixRouteCount; ++i)
            {
                const auto& a = cfg.routes[(std::size_t) i];
                const auto& b = next.routes[(std::size_t) i];
                auto& s = lanes[(std::size_t) i];
                if (! next.enabled || cfg.enabled != next.enabled || a.enabled != b.enabled)
                    clear (i);
                else
                {
                    for (int k = 0; k < matrixSourceCount; ++k)
                    {
                        const auto x = matrixSource (a, k), y = matrixSource (b, k);
                        if (x.enabled != y.enabled || x.cc != y.cc || x.channel != y.channel)
                            s.input[(std::size_t) k] = -1.0f;
                    }
                    s.target = matrixCombinedValue (next, i, s.input);
                    if (! matrixOutputValid (s.target)) clear (i);
                    else
                    {
                        if (a.sendCc != b.sendCc || a.outputCc != b.outputCc || a.outputChannel != b.outputChannel)
                        { s.lastCc = -1; s.firstCc = true; }
                        if (! matrixOutputValid (s.current)) { s.current = s.target; s.firstCc = true; }
                        // Publish invalidated source meters even if the remaining lane is settled.
                        for (std::size_t k = 0; k < s.input.size(); ++k)
                            inputs[(std::size_t) i][k].store (s.input[k], std::memory_order_relaxed);
                    }
                }
            }
            const bool changed = cfg != next;
            cfg = next;
            if (changed) resetPerformance();
            else if (performanceOn()) recomputeTargets();
        }
        // Observe incoming CCs even if bypassed or unmatched. Only the UI
        // arms learn and commits state; the audio thread never edits the song.
        for (int k = 0; k < count; ++k)
        {
            const auto& e = events[k];
            if (e.type == Event::Type::on && e.voice.sourceClipUid != 0) clipUid.store (e.voice.sourceClipUid, std::memory_order_relaxed);
            if (e.type == Event::Type::control && e.voice.key >= 0 && e.voice.key <= 119 && std::isfinite (e.value))
                learn.store ((++learnSerial << 11) | ((std::uint64_t) (e.voice.colour & 15) << 7)
                             | (std::uint64_t) e.voice.key, std::memory_order_relaxed);
        }
        // Consume on the audio thread, after pending config and panic. The actual
        // scene is validated by requestScene against the current audio settings.
        const int manualRequest = n > 0 || ! performanceOn() ? manualScene.exchange (-1, std::memory_order_acq_rel) : -1;
        if (! cfg.enabled)
        {
            for (int k = 0; k < count; ++k) out.add (events[k]);
            settling = false;
            return;
        }
        // Idle direct routes need not iterate over every sample. Pending
        // configuration above may have made a route busy again.
        if (count == 0 && ! busy()) return;
        const double sr = std::isfinite (t.sampleRate) ? std::clamp (t.sampleRate, 1000.0, 768000.0) : 48000.0;
        const int interval = std::max (1, (int) std::ceil (sr / 150.0));
        const double bpm = std::isfinite (t.bpm) ? std::clamp (t.bpm, 1.0, 1000.0) : 120.0;
        const double tps = bpm * 16.0 / sr;
        const bool sync = t.playing && std::isfinite (t.ticks) && t.ticks >= 0.0;
        const double startTick = sync ? t.ticks : 0.0;
        if (performanceOn())
        {
            // A seek/loop or playback start cancels pending requests and chases
            // the last absolute cue. A stop cancels only queued quantized recalls.
            if (sync && (! wasPlaying || std::abs (startTick - expectedTick) > std::max (1.0, 2.0 * tps)))
            {
                resetPerformance();
                const int chase = latestCue (startTick);
                if (chase >= 0) { lastCue = chase; beginScene (cfg.performance.cues[(std::size_t) chase].scene, true); }
            }
            else if (! sync && wasPlaying) cancelQueue();
            wasPlaying = sync; expectedTick = startTick + n * tps;
        }
        std::array<double, matrixRouteCount> alpha {};
        for (std::size_t i = 0; i < alpha.size(); ++i)
        {
            const int ms = cfg.routes[i].slewMs;
            alpha[i] = ms > 0 ? -std::expm1 (-1000.0 / (ms * sr)) : 1.0;
        }
        int pos = 0;
        int request = -1;
        auto consume = [&] (const Event& e) {
            if (performanceOn())
            {
                if (e.type == Event::Type::on && e.voice.sourceClipUid != lastAttackClip)
                {
                    lastAttackClip = e.voice.sourceClipUid;
                    if (lastAttackClip != 0)
                        for (const auto& binding : cfg.performance.clips)
                            if (binding.uid == lastAttackClip && sceneReady (binding.scene)) { request = binding.scene; break; }
                }
                if (e.type == Event::Type::control && cfg.performance.sceneCc >= 0 && e.voice.key == cfg.performance.sceneCc
                    && (cfg.performance.channel == 0 || cfg.performance.channel == (e.voice.colour & 15) + 1)
                    && matrixOutputValid (e.value))
                {
                    const int scene = midi (e.value);
                    if (sceneReady (scene))
                    {
                        request = scene;
                        if (cfg.performance.passTrigger) out.add (e);
                        return; // scene messages are reserved, not modulation sources
                    }
                }
            }
            bool matched = false;
            if (e.type == Event::Type::control && e.voice.key >= 0 && e.voice.key <= 119 && std::isfinite (e.value))
            {
                for (std::size_t i = 0; i < lanes.size(); ++i)
                {
                    const auto& r = cfg.routes[i];
                    auto& s = lanes[i];
                    if (! r.enabled) continue;
                    const int channel = (e.voice.colour & 15) + 1;
                    bool rowMatched = false;
                    for (int k = 0; k < matrixSourceCount; ++k)
                    {
                        const auto source = matrixSource (r, k);
                        if (! source.enabled || source.cc != e.voice.key || (source.channel != 0 && source.channel != channel)) continue;
                        rowMatched = true;
                        s.input[(std::size_t) k] = std::clamp (e.value, 0.0f, 1.0f);
                    }
                    if (! rowMatched) continue;
                    matched = true;
                    s.target = combined (r, levels[i], s.input);
                }
            }
            if (! matched || cfg.passSource) out.add (e);
        };
        auto update = [&] (int offset, bool periodic, bool advance) {
            for (std::size_t i = 0; i < lanes.size(); ++i)
            {
                const auto& r = cfg.routes[i];
                auto& s = lanes[i];
                if (! r.enabled || ! matrixOutputValid (s.target)) continue;
                if (! matrixOutputValid (s.current))
                {
                    s.current = s.target; // first valid sample: initialize after both sources
                    s.firstCc = true;
                }
                if (r.slewMs == 0) s.current = s.target;
                else if (advance)
                {
                    s.current += (s.target - s.current) * alpha[i];
                    if (std::abs (s.target - s.current) < 1.0e-5) s.current = s.target;
                }
                // First event / no-slew routes retain the input sample offset;
                // slewed modulation emits only changed 7-bit values on the grid.
                if (r.sendCc && (periodic || s.firstCc || r.slewMs == 0)
                    && out.size() + (count - pos) < EventList::capacity)
                {
                    const int value = midi (s.current);
                    if (value != s.lastCc)
                    {
                        out.add (controlEvent (r.outputCc, r.outputChannel - 1, (float) value / 127.0f, offset));
                        s.lastCc = value;
                    }
                    s.firstCc = false;
                }
            }
        };
        for (int i = 0; i < n; ++i)
        {
            // Coalesce multiple same-sample controller values; non-controller
            // events are still forwarded intact and keep their input ordering.
            if (performanceOn())
            {
                advanceScene (i > 0 ? tps : advanceFromPreviousBlock ? previousTps : 0.0);
                if (sync)
                {
                    const double tick = startTick + i * tps;
                    // The preceding sample is outside this piece at i==0.
                    // Chase already handled discontinuities; grid crossings are
                    // inclusive at the first sample on or after the boundary.
                    const int cue = latestCue (tick);
                    if (cue >= 0 && cue != lastCue)
                    {
                        lastCue = cue; cancelQueue(); beginScene (cfg.performance.cues[(std::size_t) cue].scene, false);
                    }
                    if (queued >= 0 && tick + 1.e-7 >= queuedTick)
                    {
                        const int scene = queued; cancelQueue(); beginScene (scene, false);
                    }
                }
            }
            // A same-sample MIDI/clip launch overrides a UI launch, just as
            // MIDI and clip launches share the existing single request path.
            request = i == 0 && performanceOn() ? manualRequest : -1;
            while (pos < count && events[pos].offset <= i) consume (events[pos++]);
            if (request >= 0) requestScene (request, sync, startTick + i * tps);
            const bool periodic = --untilUpdate <= 0;
            if (periodic) untilUpdate = interval;
            update (i, periodic, true);
        }
        // Defensive handling if a caller supplies events beyond its block.
        if (pos < count || n <= 0)
        {
            request = -1;
            while (pos < count) consume (events[pos++]);
            if (request >= 0) requestScene (request, sync, startTick + std::max (0, n - 1) * tps);
            update (std::max (0, n - 1), false, false);
        }

        if (n > 0) { advanceFromPreviousBlock = true; previousTps = tps; }
        sceneProgress.store (activeScene.load (std::memory_order_relaxed) < 0 ? -1.0f
                             : duration > 0 ? (float) std::clamp (progress / duration, 0.0, 1.0) : 1.0f,
                             std::memory_order_relaxed);
        settling = false;
        for (std::size_t i = 0; i < lanes.size(); ++i)
        {
            const auto& s = lanes[i];
            for (std::size_t k = 0; k < s.input.size(); ++k)
                inputs[i][k].store (s.input[k], std::memory_order_relaxed);
            const auto value = (float) s.current;
            const auto old = outputs[i].exchange (value, std::memory_order_relaxed);
            settling = settling || old != value;
        }
    }

private:
    bool performanceOn() const noexcept { return cfg.enabled && cfg.performance.enabled && ! cfg.morphEnabled; }
    bool sceneReady (int scene) const noexcept
    { return scene >= 0 && scene < matrixSceneCount && cfg.scenes[(std::size_t) scene].captured; }
    int latestCue (double tick) const noexcept
    {
        int found = -1, best = -1;
        for (std::size_t i = 0; i < cfg.performance.cues.size(); ++i)
        {
            const auto& c = cfg.performance.cues[i];
            if (sceneReady (c.scene) && c.tick <= tick + 1.e-7 && c.tick > best)
            { best = c.tick; found = (int) i; }
        }
        return found;
    }
    void recomputeTargets() noexcept
    {
        for (std::size_t i = 0; i < lanes.size(); ++i)
            if (cfg.routes[i].enabled) lanes[i].target = combined (cfg.routes[i], levels[i], lanes[i].input);
    }
    void cancelQueue() noexcept
    {
        queued = -1; queuedScene.store (-1, std::memory_order_relaxed);
    }
    void resetPerformance() noexcept
    {
        levels = currentLevels (cfg);
        progress = duration = 0; lastCue = -1; lastAttackClip = 0; wasPlaying = false; advanceFromPreviousBlock = false;
        activeScene.store (-1, std::memory_order_relaxed);
        sceneProgress.store (-1.0f, std::memory_order_relaxed);
        cancelQueue(); recomputeTargets();
    }
    void beginScene (int scene, bool immediate) noexcept
    {
        if (! sceneReady (scene) || (! immediate && activeScene.load (std::memory_order_relaxed) == scene)) return;
        origin = levels; destination = sceneLevels (cfg.scenes[(std::size_t) scene]);
        progress = 0; duration = immediate ? 0 : cfg.performance.fadeTicks;
        activeScene.store (scene, std::memory_order_relaxed);
        if (duration == 0) { levels = destination; recomputeTargets(); }
    }
    void requestScene (int scene, bool sync, double tick) noexcept
    {
        if (! sceneReady (scene) || queued == scene) return;
        if (scene == activeScene.load (std::memory_order_relaxed)) { cancelQueue(); return; }
        const int grid = cfg.performance.quantizeTicks;
        cancelQueue();
        if (! sync || grid == 0) { beginScene (scene, false); return; }
        const double boundary = std::ceil ((tick - 1.e-7) / grid) * grid;
        if (boundary <= tick + 1.e-7) { beginScene (scene, false); return; }
        queued = scene; queuedTick = boundary;
        queuedScene.store (scene, std::memory_order_relaxed);
    }
    void advanceScene (double delta) noexcept
    {
        if (duration <= 0 || progress >= duration || delta <= 0) return;
        progress = std::min (duration, progress + delta);
        const float f = (float) (progress / duration);
        auto mix = [f] (float a, float b) { return a + (b - a) * f; };
        for (std::size_t i = 0; i < levels.size(); ++i)
        {
            levels[i].base = mix (origin[i].base, destination[i].base);
            for (std::size_t k = 0; k < levels[i].depth.size(); ++k)
                levels[i].depth[k] = mix (origin[i].depth[k], destination[i].depth[k]);
        }
        recomputeTargets();
    }
    static int midi (float v) noexcept { return (int) std::lround (std::clamp (v, 0.0f, 1.0f) * 127.0f); }
    void clear (int row) noexcept
    {
        const auto i = (std::size_t) row;
        lanes[i] = {};
        for (auto& m : inputs[i]) m.store (-1.0f, std::memory_order_relaxed);
        outputs[i].store (-1.0f, std::memory_order_relaxed);
    }
    MatrixMailbox settings;
    MatrixSettings cfg;
    std::array<RouteState, matrixRouteCount> lanes {};
    std::array<std::array<std::atomic<float>, matrixSourceCount>, matrixRouteCount> inputs {};
    std::array<std::atomic<float>, matrixRouteCount> outputs {};
    SceneLevels levels {}, origin {}, destination {};
    double progress = 0, duration = 0, queuedTick = 0, expectedTick = 0, previousTps = 0;
    int lastCue = -1, queued = -1;
    std::uint64_t lastAttackClip = 0;
    bool wasPlaying = false, advanceFromPreviousBlock = false;
    std::atomic<int> activeScene { -1 }, queuedScene { -1 }, manualScene { -1 };
    std::atomic<float> sceneProgress { -1.0f };
    std::atomic<std::uint64_t> clipUid { 0 };
    std::atomic<std::uint64_t> learn { 0 };
    std::uint64_t learnSerial = 0;
    std::atomic<bool> reset { false };
    int untilUpdate = 0;
    bool settling = false;
};
}

float matrixShape (const std::array<int, 5>& curve, float source) noexcept
{
    if (! matrixOutputValid (source)) return -1.0f;
    constexpr std::array<int, 5> linear { 0, 25, 50, 75, 100 };
    if (curve == linear) return source;
    const float x = source * 4.0f;
    const int i = std::min (3, (int) x);
    const float f = x - i;
    return (curve[(std::size_t) i] * (1.0f - f) + curve[(std::size_t) i + 1] * f) / 100.0f;
}
namespace
{
float signal (const std::array<int, 5>& curve, float input, bool bipolar) noexcept
{
    const auto v = matrixShape (curve, input);
    return bipolar ? 2.0f * v - 1.0f : v;
}
ContinuousLevels effective (const MatrixSettings& s, int row) noexcept
{
    const auto i = (std::size_t) row;
    const auto& r = s.routes[i];
    if (! s.morphEnabled || ! matrixMorphReady (s))
        return { (float) r.base, { (float) r.depth, (float) r.secondDepth, (float) r.extra[0].depth, (float) r.extra[1].depth } };
    const auto& a = s.scenes[(std::size_t) s.morphA].levels[i];
    const auto& b = s.scenes[(std::size_t) s.morphB].levels[i];
    const float f = std::clamp (s.morphPosition, 0, 1000) / 1000.0f;
    auto mix = [f] (int x, int y) { return x + (y - x) * f; };
    ContinuousLevels result { mix (a.base, b.base), {} };
    for (int k = 0; k < matrixSourceCount; ++k)
        result.depth[(std::size_t) k] = mix (matrixDepth (a, k), matrixDepth (b, k));
    return result;
}
void applyLevels (MatrixRoute& r, const MatrixLevels& l) noexcept
{
    r.base = l.base; r.depth = l.depth; r.secondDepth = l.secondDepth;
    for (std::size_t k = 0; k < r.extra.size(); ++k) r.extra[k].depth = l.extraDepth[k];
}
bool validSceneIndex (int n) noexcept { return n >= 0 && n < matrixSceneCount; }
}
MatrixSource matrixSource (const MatrixRoute& r, int slot) noexcept
{
    if (slot == 0) return { r.primaryEnabled, r.bipolar, r.sourceCc, r.sourceChannel, r.depth, r.curve };
    if (slot == 1) return { r.secondEnabled, r.secondBipolar, r.secondCc, r.secondChannel, r.secondDepth, r.secondCurve };
    if (slot >= 2 && slot < matrixSourceCount) return r.extra[(std::size_t) slot - 2];
    return {};
}
bool setMatrixSource (MatrixRoute& r, int slot, const MatrixSource& a) noexcept
{
    if (slot < 0 || slot >= matrixSourceCount || ! validSource (a)) return false;
    if (slot == 0) { r.primaryEnabled = a.enabled; r.bipolar = a.bipolar; r.sourceCc = a.cc; r.sourceChannel = a.channel; r.depth = a.depth; r.curve = a.curve; }
    else if (slot == 1) { r.secondEnabled = a.enabled; r.secondBipolar = a.bipolar; r.secondCc = a.cc; r.secondChannel = a.channel; r.secondDepth = a.depth; r.secondCurve = a.curve; }
    else r.extra[(std::size_t) slot - 2] = a;
    return true;
}
int matrixDepth (const MatrixLevels& l, int slot) noexcept
{
    return slot == 0 ? l.depth : slot == 1 ? l.secondDepth : slot >= 2 && slot < matrixSourceCount ? l.extraDepth[(std::size_t) slot - 2] : 0;
}
float matrixValue (const MatrixRoute& r, float source) noexcept
{
    if (! matrixOutputValid (source)) return -1.0f;
    return std::clamp (r.base / 100.0f + r.depth / 100.0f * signal (r.curve, source, r.bipolar), 0.0f, 1.0f);
}
MatrixLevels matrixLevels (const MatrixSettings& s, int row) noexcept
{
    if (row < 0 || row >= matrixRouteCount) return {};
    const auto v = effective (s, row);
    return { (int) std::lround (v.base), (int) std::lround (v.depth[0]), (int) std::lround (v.depth[1]),
        { (int) std::lround (v.depth[2]), (int) std::lround (v.depth[3]) } };
}
namespace
{
float combined (const MatrixRoute& r, const ContinuousLevels& l, const std::array<float, matrixSourceCount>& inputs) noexcept
{
    int count = 0;
    float sum = 0.0f, strongest = 0.0f;
    // Preserve V9/V10's left-to-right float arithmetic for the default sum.
    float result = l.base / 100.0f;
    for (int k = 0; k < matrixSourceCount; ++k)
    {
        const auto a = matrixSource (r, k);
        const auto i = (std::size_t) k;
        if (! a.enabled || ! matrixOutputValid (inputs[i])) continue;
        const float contribution = l.depth[i] / 100.0f * signal (a.curve, inputs[i], a.bipolar);
        ++count; sum += contribution; result += contribution;
        if (std::abs (contribution) > std::abs (strongest)) strongest = contribution;
    }
    if (! count) return -1.0f;
    if (r.combine == MatrixCombine::average) result = l.base / 100.0f + sum / count;
    else if (r.combine == MatrixCombine::strongest) result = l.base / 100.0f + strongest;
    return std::clamp (result, 0.0f, 1.0f);
}
}
float matrixCombinedValue (const MatrixSettings& s, int row, const std::array<float, matrixSourceCount>& inputs) noexcept
{
    if (row < 0 || row >= matrixRouteCount) return -1.0f;
    return combined (s.routes[(std::size_t) row], effective (s, row), inputs);
}
float matrixCombinedValue (const MatrixSettings& s, int row, float primary, float secondary) noexcept
{ return matrixCombinedValue (s, row, { primary, secondary, -1.0f, -1.0f }); }
bool captureMatrixScene (MatrixSettings& s, int scene) noexcept
{
    if (! validSceneIndex (scene) || s.morphEnabled) return false;
    auto& dst = s.scenes[(std::size_t) scene];
    for (int i = 0; i < matrixRouteCount; ++i) dst.levels[(std::size_t) i] = matrixLevels (s, i);
    dst.captured = true;
    return true;
}
bool recallMatrixScene (MatrixSettings& s, int scene) noexcept
{
    if (! validSceneIndex (scene) || s.morphEnabled || ! s.scenes[(std::size_t) scene].captured) return false;
    for (int i = 0; i < matrixRouteCount; ++i)
        applyLevels (s.routes[(std::size_t) i], s.scenes[(std::size_t) scene].levels[(std::size_t) i]);
    return true;
}
bool clearMatrixScene (MatrixSettings& s, int scene) noexcept
{
    if (! validSceneIndex (scene) || s.morphEnabled || ! s.scenes[(std::size_t) scene].captured) return false;
    s.scenes[(std::size_t) scene] = {};
    return true;
}
bool setMatrixMorphPair (MatrixSettings& s, int a, int b) noexcept
{
    if (s.morphEnabled || ! validSceneIndex (a) || ! validSceneIndex (b) || a == b) return false;
    s.morphA = a; s.morphB = b;
    return true;
}
bool matrixMorphReady (const MatrixSettings& s) noexcept
{
    return validSceneIndex (s.morphA) && validSceneIndex (s.morphB) && s.morphA != s.morphB
        && s.scenes[(std::size_t) s.morphA].captured && s.scenes[(std::size_t) s.morphB].captured;
}
bool setMatrixMorphEnabled (MatrixSettings& s, bool enable) noexcept
{
    if (enable && ! matrixMorphReady (s)) return false;
    if (! enable && s.morphEnabled)
        for (int i = 0; i < matrixRouteCount; ++i)
            applyLevels (s.routes[(std::size_t) i], matrixLevels (s, i));
    s.morphEnabled = enable;
    if (enable) s.performance.enabled = false;
    return true;
}

MatrixSettings defaultMatrix() noexcept
{
    MatrixSettings s;
    s.routes[0].enabled = true; // CC 1 → control output 1, no CC emission until enabled
    return s;
}

std::vector<std::uint8_t> writeMatrix (const MatrixSettings& s)
{
    std::vector<std::uint8_t> bytes;
    detail::put<std::uint32_t> (bytes, magic);
    const bool v4 = s.performance != MatrixPerformance {}, v3 = v4 || extendedV3 (s), v2 = v3 || extendedV2 (s);
    detail::put<std::uint32_t> (bytes, v4 ? 4 : v3 ? 3 : v2 ? 2 : 1);
    detail::put<std::int32_t> (bytes, s.enabled);
    detail::put<std::int32_t> (bytes, s.passSource);
    for (const auto& r : s.routes)
        for (int v : { (int) r.enabled, (int) r.bipolar, (int) r.sendCc, r.sourceCc, r.sourceChannel,
                       r.outputCc, r.outputChannel, r.base, r.depth, r.slewMs })
            detail::put<std::int32_t> (bytes, v);
    if (v2)
    {
        for (const auto& row : s.routes)
        {
            for (int v : { (int) row.secondEnabled, (int) row.secondBipolar, row.secondCc, row.secondChannel, row.secondDepth })
                detail::put<std::int32_t> (bytes, v);
            for (const auto* c : { &row.curve, &row.secondCurve })
                for (int v : *c) detail::put<std::int32_t> (bytes, v);
        }
        for (int i = 0; i < 2; ++i)
        {
            const auto& scene = s.scenes[(std::size_t) i];
            detail::put<std::int32_t> (bytes, scene.captured);
            for (const auto& l : scene.levels)
                for (int v : { l.base, l.depth, l.secondDepth }) detail::put<std::int32_t> (bytes, v);
        }
        detail::put<std::int32_t> (bytes, s.morphEnabled);
        detail::put<std::int32_t> (bytes, s.morphPosition);
    }
    if (v3)
    {
        for (const auto& row : s.routes)
        {
            detail::put<std::int32_t> (bytes, (int) row.combine);
            detail::put<std::int32_t> (bytes, row.primaryEnabled);
            for (const auto& a : row.extra)
            {
                for (int v : { (int) a.enabled, (int) a.bipolar, a.cc, a.channel, a.depth })
                    detail::put<std::int32_t> (bytes, v);
                for (int v : a.curve) detail::put<std::int32_t> (bytes, v);
            }
        }
        // Keep the entire V2 prefix intact; only append extra levels for A/B.
        for (int i = 0; i < matrixSceneCount; ++i)
        {
            const auto& scene = s.scenes[(std::size_t) i];
            if (i >= 2) detail::put<std::int32_t> (bytes, scene.captured);
            for (const auto& l : scene.levels)
            {
                if (i >= 2) for (int v : { l.base, l.depth, l.secondDepth }) detail::put<std::int32_t> (bytes, v);
                for (int v : l.extraDepth) detail::put<std::int32_t> (bytes, v);
            }
        }
        detail::put<std::int32_t> (bytes, s.morphA);
        detail::put<std::int32_t> (bytes, s.morphB);
    }
    if (v4)
    {
        const auto& p = s.performance;
        for (int v : { (int) p.enabled, (int) p.passTrigger, p.sceneCc, p.channel, p.quantizeTicks, p.fadeTicks })
            detail::put<std::int32_t> (bytes, v);
        for (const auto& c : p.clips)
        {
            detail::put<std::uint64_t> (bytes, c.uid);
            detail::put<std::int32_t> (bytes, c.scene);
        }
        for (const auto& c : p.cues)
        {
            detail::put<std::int32_t> (bytes, c.tick);
            detail::put<std::int32_t> (bytes, c.scene);
        }
    }
    return bytes;
}

std::optional<MatrixSettings> parseMatrix (const std::vector<std::uint8_t>& bytes)
{
    detail::Reader r { bytes.data(), bytes.size() };
    if (r.u32() != magic) return {};
    const auto version = r.u32();
    if (version < 1 || version > 4) return {};
    auto boolean = [&] (bool& dst) { const auto v = r.i32(); dst = v != 0; return v == 0 || v == 1; };
    MatrixSettings s;
    if (! boolean (s.enabled) || ! boolean (s.passSource)) return {};
    for (auto& row : s.routes)
    {
        if (! boolean (row.enabled) || ! boolean (row.bipolar) || ! boolean (row.sendCc)) return {};
        for (int* v : { &row.sourceCc, &row.sourceChannel, &row.outputCc, &row.outputChannel, &row.base, &row.depth, &row.slewMs })
            *v = r.i32();
        if (! valid (row)) return {};
    }
    if (version >= 2)
    {
        for (auto& row : s.routes)
        {
            if (! boolean (row.secondEnabled) || ! boolean (row.secondBipolar)) return {};
            for (int* v : { &row.secondCc, &row.secondChannel, &row.secondDepth }) *v = r.i32();
            for (auto* c : { &row.curve, &row.secondCurve })
                for (int& v : *c) v = r.i32();
            if (! valid (row)) return {};
        }
        for (int i = 0; i < 2; ++i)
        {
            auto& scene = s.scenes[(std::size_t) i];
            if (! boolean (scene.captured)) return {};
            for (auto& l : scene.levels)
            {
                l.base = r.i32(); l.depth = r.i32(); l.secondDepth = r.i32();
                if (l.base < 0 || l.base > 100 || l.depth < -100 || l.depth > 100 || l.secondDepth < -100 || l.secondDepth > 100) return {};
            }
        }
        if (! boolean (s.morphEnabled)) return {};
        s.morphPosition = r.i32();
        if (s.morphPosition < 0 || s.morphPosition > 1000) return {};
    }
    if (version >= 3)
    {
        for (auto& row : s.routes)
        {
            row.combine = (MatrixCombine) r.i32();
            if (! boolean (row.primaryEnabled)) return {};
            for (auto& a : row.extra)
            {
                if (! boolean (a.enabled) || ! boolean (a.bipolar)) return {};
                a.cc = r.i32(); a.channel = r.i32(); a.depth = r.i32();
                for (int& v : a.curve) v = r.i32();
            }
            if (! valid (row)) return {};
        }
        for (int i = 0; i < matrixSceneCount; ++i)
        {
            auto& scene = s.scenes[(std::size_t) i];
            if (i >= 2 && ! boolean (scene.captured)) return {};
            for (auto& l : scene.levels)
            {
                if (i >= 2) { l.base = r.i32(); l.depth = r.i32(); l.secondDepth = r.i32(); }
                for (int& v : l.extraDepth) v = r.i32();
                if (! validLevels (l)) return {};
            }
        }
        s.morphA = r.i32(); s.morphB = r.i32();
        if (! validSceneIndex (s.morphA) || ! validSceneIndex (s.morphB) || s.morphA == s.morphB) return {};
    }
    if (version >= 4)
    {
        auto& p = s.performance;
        if (! boolean (p.enabled) || ! boolean (p.passTrigger)) return {};
        p.sceneCc = r.i32(); p.channel = r.i32(); p.quantizeTicks = r.i32(); p.fadeTicks = r.i32();
        for (auto& c : p.clips) { c.uid = r.get<std::uint64_t>(); c.scene = r.i32(); }
        for (auto& c : p.cues) { c.tick = r.i32(); c.scene = r.i32(); }
        if (! validPerformance (p)) return {};
    }
    if (s.morphEnabled && (! matrixMorphReady (s) || s.performance.enabled)) return {};
    return ! r.failed && r.left() == 0 ? std::optional<MatrixSettings> (s) : std::nullopt;
}

std::unique_ptr<Processor> makeMatrixProcessor (const std::vector<std::uint8_t>& bytes)
{
    // A corrupt route never starts sending controls to a valid patch cable.
    return std::make_unique<Matrix> (parseMatrix (bytes).value_or (MatrixSettings {}));
}

std::vector<Preset> nativeMatrixPresets()
{
    auto s = defaultMatrix();
    std::vector<Preset> p { { "Matrix", "Default", writeMatrix (s) } };
    s = {};
    p.push_back ({ "Matrix", "Empty", writeMatrix (s) });
    s.routes[0].enabled = s.routes[1].enabled = true;
    s.routes[0].sendCc = s.routes[1].sendCc = true;
    s.routes[1].outputCc = 71; s.routes[1].base = 100; s.routes[1].depth = -100;
    p.push_back ({ "Matrix", "CC fan-out", writeMatrix (s) });
    for (int i = 0; i < 2; ++i)
    {
        auto& row = s.routes[(std::size_t) i];
        row.sendCc = false; row.bipolar = true; row.base = 50; row.depth = i == 0 ? 50 : -50; row.slewMs = 30;
    }
    p.push_back ({ "Matrix", "Bipolar dual", writeMatrix (s) });
    s = defaultMatrix();
    auto& row = s.routes[0];
    row.base = 25; row.depth = 50; row.secondEnabled = true; row.secondDepth = 25; row.slewMs = 40;
    p.push_back ({ "Matrix", "Additive motion", writeMatrix (s) });
    row.curve = { 0, 8, 25, 56, 100 }; row.secondCurve = { 0, 50, 75, 92, 100 };
    captureMatrixScene (s, 0);
    row.base = 50; row.depth = -25; row.secondDepth = 50;
    captureMatrixScene (s, 1); setMatrixMorphEnabled (s, true);
    p.push_back ({ "Matrix", "Curved morph", writeMatrix (s) });
    s = defaultMatrix();
    auto& r = s.routes[0];
    r.base = 40; r.depth = 30; r.bipolar = true; r.secondEnabled = true; r.secondDepth = 25;
    r.extra[0].enabled = r.extra[1].enabled = true; r.extra[0].depth = 15; r.extra[1].depth = -10;
    r.slewMs = 35;
    p.push_back ({ "Matrix", "Four source motion", writeMatrix (s) });
    r.combine = MatrixCombine::strongest;
    captureMatrixScene (s, 2);
    r.base = 65; r.depth = -20; r.extra[0].depth = 40;
    captureMatrixScene (s, 3); setMatrixMorphPair (s, 2, 3); setMatrixMorphEnabled (s, true);
    p.push_back ({ "Matrix", "Strongest scene pair", writeMatrix (s) });
    s = defaultMatrix();
    auto& live = s.routes[0];
    live.base = 15; live.depth = 35; captureMatrixScene (s, 0);
    live.base = 55; live.depth = 40; captureMatrixScene (s, 1);
    recallMatrixScene (s, 0);
    s.performance.enabled = true; s.performance.sceneCc = 20;
    s.performance.quantizeTicks = 960; s.performance.fadeTicks = 960;
    p.push_back ({ "Matrix", "Quantized scene performance", writeMatrix (s) });
    return p;
}
} // namespace lynx::vfx
