// Modulation chains (LYNX's own): a modulator's Speed, Wave, Phase and Amount knobs as targets of other modulators (and
// of automation clips) — an LFO that speeds up another, morphs its wave or fades it in; the order the chain runs in; a
// modulator's own values unchanged when nothing chains; the .flp export's lines; deleting a modulator in a chain.
// (Uses mod190oxSong / mod190oxLevels from Mod190oxTests.inc: the master's level of a constant input, block by block.)
namespace
{
lynx::AutomationTarget modChainKnob (int modulator, int param)
{
    return { lynx::AutomationTargetKind::modulatorParam, modulator, 0, param };
}

// how many times the level moves the other way (a square LFO flips once a half cycle)
int modChainFlips (const std::vector<float>& levels)
{
    int flips = 0, last = 0;
    for (std::size_t i = 1; i < levels.size(); ++i)
    {
        const auto d = levels[i] - levels[i - 1];
        const auto dir = d > 1.0e-6f ? 1 : (d < -1.0e-6f ? -1 : 0);
        if (dir != 0 && last != 0 && dir != last)
            ++flips;
        if (dir != 0)
            last = dir;
    }
    return flips;
}
} // namespace

TEST (modchain_knobs_and_wave_reference)
{
    lynx::Modulator m;
    // the defaults change nothing: Speed ×1, no morph, full Amount
    CHECK (m.speed == 0.5f && m.morph == 0.0f && m.amount == 1.0f && lynx::Modulator::speedFactor (0.5f) == 1.0);
    CHECK (std::abs (lynx::Modulator::speedFactor (1.0f) - 16.0) < 1.0e-9 && std::abs (lynx::Modulator::speedFactor (0.0f) - 1.0 / 16.0) < 1.0e-9);
    for (const auto c : { 0.0, 0.13, 0.5, 0.77, 3.3 })
        CHECK (m.outputWith (c, m.phase, m.wavePosition()) == m.output (c));

    // the Wave knob: a position over the seven shapes, blending neighbours
    m.setParamValue (lynx::modparam::wave, 0.5f / 6.0f); // half way from sine to triangle
    CHECK (m.shape == lynx::ModShape::sine && std::abs (m.morph - 0.5f) < 1.0e-6f && std::abs (m.paramValue (lynx::modparam::wave) - 0.5f / 6.0f) < 1.0e-6f);
    lynx::Modulator sine, tri;
    tri.shape = lynx::ModShape::triangle;
    for (const auto c : { 0.1, 0.3, 0.6, 0.9 })
        CHECK (std::abs (m.output (c) - 0.5f * (sine.output (c) + tri.output (c))) < 1.0e-5f);
    m.setParamValue (lynx::modparam::wave, 1.0f);
    CHECK (m.shape == lynx::ModShape::smoothRandom && m.morph == 0.0f);

    // which kinds have which knobs; the song reads and writes them as 0..1 targets
    auto env = lynx::Modulator::make (lynx::ModKind::envelope);
    auto steps = lynx::Modulator::make (lynx::ModKind::steps);
    CHECK (env.hasParam (lynx::modparam::amount) && ! env.hasParam (lynx::modparam::speed) && ! env.hasParam (lynx::modparam::wave));
    CHECK (steps.hasParam (lynx::modparam::speed) && ! steps.hasParam (lynx::modparam::wave) && env.paramValue (lynx::modparam::speed) < 0.0f);
    auto song = mod190oxSong();
    song.modulators = { lynx::Modulator {}, env };
    CHECK (song.targetValue (modChainKnob (0, lynx::modparam::speed)) == 0.5f && song.setTargetValue (modChainKnob (0, lynx::modparam::amount), 0.25f)
           && song.modulators[0].amount == 0.25f);
    CHECK (lynx::Modulator::canModulate (song, modChainKnob (0, lynx::modparam::phase)) && lynx::Modulator::canModulate (song, modChainKnob (1, lynx::modparam::amount)));
    CHECK (! lynx::Modulator::canModulate (song, modChainKnob (1, lynx::modparam::speed)) && ! lynx::Modulator::canModulate (song, modChainKnob (2, lynx::modparam::amount)));
    CHECK (! song.setTargetValue (modChainKnob (1, lynx::modparam::wave), 0.5f));
}

TEST (modchain_order_runs_a_chain_source_first)
{
    auto song = mod190oxSong();
    song.modulators.resize (4);
    // 3 moves 0, 0 moves 2, 1 stands alone: 1, 3, 0, 2 (the lowest ready index first)
    song.modulators[3].routes = { { modChainKnob (0, lynx::modparam::speed), 0.5f } };
    song.modulators[0].routes = { { modChainKnob (2, lynx::modparam::amount), 0.5f } };
    CHECK ((lynx::modulatorOrder (song) == std::vector<int> { 1, 3, 0, 2 }));
    // a loop (2 moves 3 too): its lowest member first, then what it moves
    song.modulators[2].routes = { { modChainKnob (3, lynx::modparam::phase), 0.5f } };
    CHECK ((lynx::modulatorOrder (song) == std::vector<int> { 1, 0, 2, 3 }));
    // nothing chained: the list order
    for (auto& m : song.modulators)
        m.routes.clear();
    CHECK ((lynx::modulatorOrder (song) == std::vector<int> { 0, 1, 2, 3 }));
}

TEST (modchain_render_amount_and_speed)
{
    // LFO "B" (a 1-beat square) on the master volume; a Macro "A" later in the list moves B's knobs
    auto song = mod190oxSong();
    lynx::Modulator b;
    b.name = "B";
    b.shape = lynx::ModShape::square;
    b.beats = 1.0;
    b.routes = { { { lynx::AutomationTargetKind::mixerVolume, 0, 0, 0 }, 0.25f } };
    song.modulators.push_back (b);
    const auto plain = mod190oxLevels (song, 200);
    const auto plainFlips = modChainFlips (plain);
    CHECK (plainFlips >= 2 && plainFlips <= 6); // (≈ 2 beats in 200 blocks of 256 at 120 BPM: a flip every half beat)

    // Amount: the macro (bipolar, at 0 = −1) takes B's Amount from 1 down to 0: B moves nothing
    auto a = lynx::Modulator::make (lynx::ModKind::macro);
    a.name = "A";
    a.macro = 0.0f;
    a.unipolar = false; // (a new Macro is unipolar: 0..1)
    a.routes = { { modChainKnob (0, lynx::modparam::amount), 1.0f } };
    song.modulators.push_back (a);
    const auto state = lynx::RackState::build (song, nullptr, 48000.0);
    CHECK (state->modRoutes.size() == 2 && state->modRoutes[0].modulator == 1 && state->modRoutes[1].modulator == 0); // (A runs first)
    CHECK (state->modFeeds[0].chained && state->modFeeds[0].paramSlot[(std::size_t) lynx::modparam::amount] == state->modRoutes[0].slot);
    CHECK (state->modFeeds[1].chainTargets.size() == 1
           && state->modFeeds[1].chainTargets.front().kind == lynx::AutomationTargetKind::mixerVolume);
    const auto silenced = mod190oxLevels (song, 200);
    CHECK (modChainFlips (silenced) == 0);
    // the macro at the middle (0): B's Amount at 1 again, the same swing as without the chain
    song.modulators[1].macro = 0.5f;
    const auto restored = mod190oxLevels (song, 200);
    CHECK (std::abs (restored[50] - plain[50]) < 1.0e-4f && modChainFlips (restored) == plainFlips);

    // Speed: the macro at its top (+1) moves B's Speed from 0.5 to 1 (×16): many more flips, the wave continuous
    song.modulators[1].routes = { { modChainKnob (0, lynx::modparam::speed), 0.5f } };
    song.modulators[1].macro = 1.0f;
    const auto fast = mod190oxLevels (song, 200);
    CHECK (modChainFlips (fast) > plainFlips * 10);
    // a set Speed (no chain) is the same ×16 on the song's clock
    song.modulators[1].routes.clear();
    song.modulators[0].speed = 1.0f;
    CHECK (std::abs (modChainFlips (mod190oxLevels (song, 200)) - modChainFlips (fast)) <= 2);
}

TEST (modchain_lfo_moves_an_lfo)
{
    // the chain the request names: a slow LFO sweeps the speed of a fast one that moves the sound
    auto song = mod190oxSong();
    lynx::Modulator fast;
    fast.name = "Fast";
    fast.shape = lynx::ModShape::sine;
    fast.beats = 0.5;
    fast.routes = { { { lynx::AutomationTargetKind::mixerVolume, 0, 0, 0 }, 0.25f } };
    lynx::Modulator slow;
    slow.name = "Slow";
    slow.shape = lynx::ModShape::sawUp;
    slow.beats = 4.0;
    slow.unipolar = true;
    slow.routes = { { modChainKnob (0, lynx::modparam::speed), 0.5f } }; // Speed 0.5 .. 1: ×1 .. ×16 over 4 beats
    song.modulators = { fast, slow };
    const auto levels = mod190oxLevels (song, 360);
    auto lo = levels[0], hi = levels[0];
    for (const auto v : levels)
        lo = std::min (lo, v), hi = std::max (hi, v);
    CHECK (hi > lo);
    // the second half (faster) flips more than the first
    const std::vector<float> first (levels.begin(), levels.begin() + 180), second (levels.begin() + 180, levels.end());
    CHECK (modChainFlips (second) > modChainFlips (first));
}

TEST (modchain_remove_and_flp_export)
{
    auto song = mod190oxSong();
    song.modulators.resize (3);
    song.modulators[0].name = "LFO 1";
    song.modulators[1].name = "LFO 2";
    song.modulators[2].name = "LFO 3";
    song.modulators[0].routes = { { modChainKnob (2, lynx::modparam::speed), 0.5f }, { modChainKnob (1, lynx::modparam::wave), 0.5f } };
    song.removeModulator (1); // a route to the deleted one goes nowhere; one to a later one follows it down
    CHECK (song.modulators[0].routes[0].target == modChainKnob (1, lynx::modparam::speed));
    CHECK (song.modulators[0].routes[1].target.kind == lynx::AutomationTargetKind::none);

    // the .flp export: the chain's link is a lost line, a set Speed / Amount is folded into the rate / depth
    song.mixer = lynx::Song::defaultMixer (2);
    lynx::Clip pc;
    pc.pattern = 0;
    pc.length = 16 * lynx::ppq;
    song.patterns.resize (1);
    song.playlist = { pc };
    song.modulators[1].shape = lynx::ModShape::triangle;
    song.modulators[1].beats = 2.0;
    song.modulators[1].speed = 0.625f; // ×2: a 1-beat cycle
    song.modulators[1].amount = 0.5f;
    song.modulators[1].routes = { { { lynx::AutomationTargetKind::mixerPan, 1, 0, 0 }, 0.4f } };
    auto baked = song;
    const auto result = lynx::modexport::bakeForFl (baked);
    CHECK (baked.modulators.empty() && result.lost.size() == 1 && result.lost[0].find ("modulation chains") != std::string::npos);
    CHECK (baked.automations.size() == 1);
    const auto& lfo = baked.automations[0].lfo;
    CHECK (lfo.on && std::abs (1.0 / lynx::AutomationLfo::cyclesPerBeat (lfo.speed) - 1.0) < 0.05);
    CHECK (lfo.level == (int) std::lround (256.0f * 0.4f * 0.5f));
}
