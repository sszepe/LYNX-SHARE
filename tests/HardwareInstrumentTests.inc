// The hardware instrument (core/HardwareReturn.h; Bitwig's "HW Instrument"): a MIDI Out channel whose synth comes back
// from device inputs. The return's settings, the channel's audio and latency, the test note that measures the latency,
// and the rack: its MIDI leaves "early" (when rendered) and the input plays through the channel.

namespace hwinstr
{
lynx::ChannelDef channel (int input, bool stereo, float latencyMs, float gainDb = 0.0f, int port = 1)
{
    lynx::midiout::State st;
    st.channel = 2;
    st.port = port;
    lynx::ChannelDef c;
    c.name = "Hardware Instrument";
    c.instrument = lynx::InstrumentKind::midiOut;
    c.pluginState = lynx::midiout::write (st);
    c.hwReturn.on = true;
    c.hwReturn.input = input;
    c.hwReturn.stereo = stereo;
    c.hwReturn.latencyMs = latencyMs;
    c.hwReturn.gainDb = gainDb;
    return c;
}

std::vector<std::vector<std::uint8_t>> taken (lynx::Instrument& in)
{
    std::array<lynx::Instrument::HardwareMidi, 64> out {};
    std::vector<std::vector<std::uint8_t>> all;
    const auto n = in.takeHardwareMidi (out.data(), (int) out.size());
    for (int k = 0; k < n; ++k)
        all.push_back ({ out[(std::size_t) k].bytes.begin(), out[(std::size_t) k].bytes.begin() + out[(std::size_t) k].size });
    return all;
}
} // namespace hwinstr

TEST (hwinstrument_return_settings)
{
    using namespace lynx;
    HardwareReturn r;
    CHECK (! r.on && r.input < 0 && r.stereo && ! r.returns());
    r.on = true;
    CHECK (! r.returns()); // (no input chosen)
    r.input = 2;
    r.latencyMs = 12.5f;
    CHECK (r.returns() && hwreturn::latencySamples (r, 48000.0) == 600);
    r.latencyMs = 5000.0f; // (clamped to a second)
    CHECK (hwreturn::latencySamples (r, 48000.0) == 48000);
    r.on = false;
    CHECK (hwreturn::latencySamples (r, 48000.0) == 0);
    r.gainDb = -6.0f;
    CHECK (std::abs (hwreturn::gainOf (r) - 0.50119f) < 1e-4f);
    r.gainDb = 99.0f;
    CHECK (std::abs (hwreturn::gainOf (r) - std::pow (10.0f, 24.0f / 20.0f)) < 1e-3f);
    CHECK (hwreturn::clampLatency (std::nanf ("")) == 0.0f && hwreturn::clampGain (-1e9f) == hwreturn::minGainDb);
    CHECK (std::abs (hwreturn::msOfSamples (480, 48000.0) - 10.0f) < 1e-5f);

    const std::vector<float> quiet (64, 0.001f);
    auto loud = quiet;
    loud[41] = -0.2f;
    CHECK (hwreturn::onsetSample (quiet.data(), 64) == -1 && hwreturn::onsetSample (loud.data(), 64) == 41 && hwreturn::onsetSample (nullptr, 64) == -1);

    // the song: an instrument with a return opens the device input, and the export offers the real-time pass
    Song s;
    s.mixer = Song::defaultMixer (2);
    s.channels.push_back (hwinstr::channel (0, true, 8.0f));
    CHECK (hwinsert::countInstruments (s) == 1 && hwinsert::returnsFromInput (s) && hwinsert::countActive (s) == 0);
    s.channels[0].hwReturn.on = false;
    CHECK (hwinsert::countInstruments (s) == 0 && ! hwinsert::returnsFromInput (s));
    s.channels[0].hwReturn.on = true;
    s.channels[0].deactivated = true;
    CHECK (hwinsert::countInstruments (s) == 0);
    // (a channel compares its return: an edit of it is a change of the song)
    auto a = hwinstr::channel (0, true, 8.0f), b = a;
    b.hwReturn.gainDb = 1.0f;
    CHECK (! (a == b));
}

TEST (hwinstrument_channel_plays_its_input_and_reports_the_latency)
{
    using namespace lynx;
    auto in = midiout::makeInstrument();
    in->prepare (48000.0);
    // a plain MIDI Out: silent, idle, no latency, its MIDI waits for the audio
    {
        ChannelDef plain = hwinstr::channel (0, true, 10.0f);
        plain.hwReturn = {};
        in->configure (plain, 120.0);
        CHECK (in->idle() && in->latencySamples() == 0 && ! in->hardwareMidiEarly());
    }
    in->configure (hwinstr::channel (0, true, 10.0f, -6.0f), 120.0);
    CHECK (! in->idle() && in->latencySamples() == 480 && in->hardwareMidiEarly());

    LiveInput input;
    std::vector<float> inA (512), inB (512);
    for (int i = 0; i < 512; ++i)
    {
        inA[(std::size_t) i] = 0.5f * std::sin (0.05f * (float) i);
        inB[(std::size_t) i] = -0.25f;
    }
    input.numChannels = 2;
    input.channels[0] = inA.data();
    input.channels[1] = inB.data();

    // a chunk that starts 256 samples into the callback piece, rendered in two parts (a note between them)
    std::vector<float> l (256, 0.0f), r (256, 0.0f);
    in->beginChunk (256);
    in->setHardwareIo (&input, nullptr, 256);
    in->render (l.data(), r.data(), 100, 1.0f, 0.5f);
    in->render (l.data() + 100, r.data() + 100, 156, 1.0f, 0.5f);
    const auto g = std::pow (10.0f, -6.0f / 20.0f);
    auto ok = true;
    for (int i = 0; i < 256; ++i)
        ok = ok && std::abs (l[(std::size_t) i] - inA[(std::size_t) (256 + i)] * g) < 1e-6f && std::abs (r[(std::size_t) i] - inB[(std::size_t) (256 + i)] * g * 0.5f) < 1e-6f;
    CHECK (ok);

    // mono: the first input on both sides
    in->configure (hwinstr::channel (1, false, 10.0f), 120.0);
    std::fill (l.begin(), l.end(), 0.0f);
    std::fill (r.begin(), r.end(), 0.0f);
    in->beginChunk (256);
    in->setHardwareIo (&input, nullptr, 0);
    in->render (l.data(), r.data(), 256, 1.0f, 1.0f);
    CHECK (l[10] == inB[10] && r[10] == inB[10]);

    // offline (an export: no device input) and a channel the device does not have: silence, nothing read
    std::fill (l.begin(), l.end(), 0.0f);
    in->configure (hwinstr::channel (5, true, 10.0f), 120.0);
    in->beginChunk (256);
    in->setHardwareIo (&input, nullptr, 0);
    in->render (l.data(), r.data(), 256, 1.0f, 1.0f);
    in->configure (hwinstr::channel (0, true, 10.0f), 120.0);
    in->beginChunk (256);
    in->setHardwareIo (nullptr, nullptr, 0);
    in->render (l.data(), r.data(), 256, 1.0f, 1.0f);
    CHECK (std::all_of (l.begin(), l.end(), [] (float v) { return v == 0.0f; }));
}

TEST (hwinstrument_measure_times_the_test_note)
{
    using namespace lynx;
    auto in = midiout::makeInstrument();
    in->prepare (48000.0);
    in->configure (hwinstr::channel (0, false, 0.0f), 120.0);
    auto* m = dynamic_cast<HardwareReturnMeasure*> (in.get());
    CHECK (m != nullptr);
    if (m == nullptr)
        return;
    CHECK (m->measureState() == hwreturn::Measure::idle && m->measureRate() == 48000.0);

    LiveInput input;
    std::vector<float> silence (256, 0.0f), onset (256, 0.0f), noisy (256, 0.1f), l (256), r (256);
    onset[37] = 0.3f;
    input.numChannels = 1;
    auto block = [&] (const std::vector<float>& audio) {
        input.channels[0] = audio.data();
        in->beginChunk (256);
        in->setHardwareIo (&input, nullptr, 0);
        in->render (l.data(), r.data(), 256, 1.0f, 1.0f);
    };

    // no MIDI output device on the port: nothing can be measured
    m->startMeasure();
    block (silence);
    CHECK (m->measureState() == hwreturn::Measure::noOutput && m->measureSerial() == 1);

    in->setHardwareMidi (true);
    // the input is not quiet before the note
    m->startMeasure();
    block (noisy);
    CHECK (m->measureState() == hwreturn::Measure::noisy && m->measureSerial() == 2 && hwinstr::taken (*in).empty());

    // the note goes out at the start of the block it is asked in; its sound starts 3 blocks and 37 samples later
    m->startMeasure();
    block (silence);
    CHECK (m->measureState() == hwreturn::Measure::running);
    CHECK (hwinstr::taken (*in) == (std::vector<std::vector<std::uint8_t>> { { 0x92, 60, 100 } }));
    block (silence);
    block (silence);
    block (onset);
    CHECK (m->measureState() == hwreturn::Measure::done && m->measureSerial() == 3 && m->measuredSamples() == 3 * 256 + 37);
    CHECK (hwinstr::taken (*in) == (std::vector<std::vector<std::uint8_t>> { { 0x82, 60, 0 } })); // (the test note ends)
    CHECK (std::abs (hwreturn::msOfSamples (m->measuredSamples(), 48000.0) - 16.77f) < 0.01f);

    // nothing comes back: the note ends after 0.3 s, the measurement gives up after 2 s
    m->startMeasure();
    block (silence);
    hwinstr::taken (*in);
    auto blocks = 1;
    std::vector<std::vector<std::uint8_t>> sent;
    while (m->measureState() == hwreturn::Measure::running && blocks < 1000)
    {
        block (silence);
        ++blocks;
        for (auto& b : hwinstr::taken (*in))
            sent.push_back (b);
    }
    CHECK (m->measureState() == hwreturn::Measure::noSignal && blocks == (int) std::ceil (2.0 * 48000.0 / 256.0));
    CHECK (sent == (std::vector<std::vector<std::uint8_t>> { { 0x82, 60, 0 } }));
}

TEST (hwinstrument_rack_sends_early_and_plays_the_return)
{
    using namespace lynx;
    Song s;
    s.bpm = 120.0;
    s.mixer = Song::defaultMixer (2);
    s.channels.push_back (hwinstr::channel (0, true, 5.0f));
    s.channels.push_back (hw190jl::midiOutChannel (0, 1)); // a plain MIDI Out on the same port
    s.patterns.emplace_back();
    s.patterns[0].lengthTicks = ppq * 4;
    s.mode = PlayMode::pattern;
    for (int c = 0; c < 2; ++c)
    {
        Note n;
        n.channel = c;
        n.key = 64;
        n.start = 0;
        n.length = ppq / 2;
        s.patterns[0].notes.push_back (n);
    }
    auto state = RackState::build (s, nullptr, 48000.0);
    CHECK (state->hardwareMidiChannels.size() == 2);

    LiveInput input;
    HardwareOutput bus;
    bus.active.store (true);
    std::vector<float> inA (256, 0.25f), inB (256, 0.25f);
    input.numChannels = 2;
    input.channels[0] = inA.data();
    input.channels[1] = inB.data();

    RackRenderer r;
    r.prepare (48000.0, 256);
    r.setLiveInput (&input);
    r.setHardwareOutput (&bus);
    r.setHardwareMidiPorts (hw190jl::ports ({ 1 }));
    std::vector<float> l (256), rr (256);
    std::array<RackRenderer::HardwareMidiEvent, RackRenderer::hardwareMidiCapacity> events {};
    double tick = 0.0;
    auto early = 0, late = 0;
    auto heard = 0.0f;
    for (int b = 0; b < 8; ++b)
    {
        std::fill (l.begin(), l.end(), 0.0f);
        std::fill (rr.begin(), rr.end(), 0.0f);
        r.process (state.get(), true, tick, 256, l.data(), rr.data(), nullptr);
        tick += 256 * 120.0 * ppq / (60.0 * 48000.0);
        const auto n = r.takeHardwareMidi (events.data(), (int) events.size());
        for (int k = 0; k < n; ++k)
            if ((events[(std::size_t) k].bytes[0] & 0xF0) == 0x90)
                (events[(std::size_t) k].early ? early : late) += 1;
        for (const auto v : l)
            heard = std::max (heard, std::abs (v));
    }
    // the hardware instrument's note leaves when rendered; the plain MIDI Out's when the audio is heard
    CHECK (early == 1 && late == 1);
    // the input plays through the channel (and the mixer) to the output
    CHECK (heard > 0.01f);
    // its latency is the rack's to compensate
    const auto latencies = state->currentLatencies();
    CHECK (! latencies.empty() && latencies[0] == 240);
}
