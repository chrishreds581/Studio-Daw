/*  Loudness, mastering effects, the reference track, and every kind of export. */
#include "TestRig.h"
#include "../Source/Mastering/MasterMonitor.h"
#include "../Source/Mixer/BuiltInEffects.h"

class MasteringTests final : public juce::UnitTest
{
public:
    MasteringTests() : UnitTest ("Mastering", "Mastering") {}

    void runTest() override
    {
        testLoudness();
        testMultiband();
        testImager();
        testMaximizer();
        testMonitorAndReference();
        testFormats();
        testStems();
    }

private:
    static constexpr double tau = 6.283185307179586;
    juce::File folder = juce::File::createTempFile ("sf-mastering");

    /** Stretches of 1 kHz tone, given as seconds and dBFS, on both sides. */
    static LoudnessMeter measure (double rate, const std::vector<std::pair<double, double>>& parts, double hz = 1000.0)
    {
        LoudnessMeter m;
        m.prepare (rate);
        double phase = 0;
        for (auto [seconds, db] : parts)
        {
            std::vector<float> x ((size_t) (seconds * rate));
            for (auto& s : x) { s = (float) (std::pow (10.0, db / 20) * std::sin (phase)); phase = std::fmod (phase + tau * hz / rate, tau); }
            m.process (x.data(), x.data(), (int) x.size());
        }
        return m;
    }

    void testLoudness()
    {
        beginTest ("Loudness agrees with the EBU test signals at every sample rate");
        for (double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
        {
            expectWithinAbsoluteError (measure (rate, { { 20, -23 } }).getIntegrated(), -23.0f, 0.1f);                              // Tech 3341, case 1
            expectWithinAbsoluteError (measure (rate, { { 20, -33 } }).getIntegrated(), -33.0f, 0.1f);                              // case 2
            expectWithinAbsoluteError (measure (rate, { { 10, -36 }, { 60, -23 }, { 10, -36 } }).getIntegrated(), -23.0f, 0.1f);    // case 3
            expectWithinAbsoluteError (measure (rate, { { 10, -72 }, { 10, -36 }, { 60, -23 }, { 10, -36 }, { 10, -72 } }).getIntegrated(), -23.0f, 0.1f);      // case 4
            expectWithinAbsoluteError (measure (rate, { { 20, -20 }, { 20, -30 } }).getRange(), 10.0f, 1.0f);                       // Tech 3342, case 1
            expectWithinAbsoluteError (measure (rate, { { 20, -40 }, { 20, -20 } }).getRange(), 20.0f, 1.0f);                       // case 3
        }
        const auto m = measure (48000, { { 5, -23 } });
        expectWithinAbsoluteError (m.getMomentary(), -23.0f, 0.1f);
        expectWithinAbsoluteError (m.getShortTerm(), -23.0f, 0.1f);
        expectWithinAbsoluteError (LoudnessMeter().getIntegrated(), LoudnessMeter::silence, 0.01f);

        beginTest ("True peak finds what lies between the samples");
        for (double rate : { 44100.0, 48000.0, 96000.0 })
            for (auto [part, turn] : { std::pair (0.25, 0.125), std::pair (1.0 / 6, 1.0 / 12), std::pair (0.125, 0.0625), std::pair (0.02, 0.013) })
            {
                LoudnessMeter p;
                p.prepare (rate);
                std::vector<float> x (48000);
                for (size_t i = 0; i < x.size(); ++i) x[i] = (float) (0.5 * std::min (1.0, (double) i / 5000) * std::sin (tau * (part * (double) i + turn)));
                p.process (x.data(), x.data(), (int) x.size());
                expect (p.getTruePeakDb() > -6.02f - 0.4f && p.getTruePeakDb() < -6.02f + 0.2f, juce::String (part) + ": " + juce::String (p.getTruePeakDb()));      // Tech 3341's tolerance
            }
    }

    std::shared_ptr<PluginSlot> make (const juce::String& id, double rate = 48000.0)
    {
        juce::String error;
        for (auto& d : getBuiltInEffects())
            if (d.fileOrIdentifier == id)
                return PluginSlot::create (createBuiltInEffect (d), rate, false, error);
        return {};
    }
    static void set (PluginSlot& s, const juce::String& id, float value)
    {
        for (auto* p : s.getPlugin().getParameters())
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p); r != nullptr && r->getParameterID() == id)
                return r->setValueNotifyingHost (r->convertTo0to1 (value));
        jassertfalse;
    }
    using Stereo = std::array<std::vector<float>, 2>;
    static Stereo run (PluginSlot& s, int frames, const std::function<float (int)>& left, const std::function<float (int)>& right)
    {
        Stereo out { std::vector<float> ((size_t) frames), std::vector<float> ((size_t) frames) };
        for (int i = 0; i < frames; ++i) { out[0][(size_t) i] = left (i); out[1][(size_t) i] = right (i); }
        juce::Random random (3);
        for (int at = 0; at < frames;)
        {
            const int n = juce::jmin (1 + random.nextInt (700), frames - at);
            const juce::ScopedValueSetter<bool> guard (insideCallback, true);
            s.process (out[0].data() + at, out[1].data() + at, n);
            at += n;
        }
        return out;
    }
    static std::function<float (int)> tone (double hz, double level) { return [=] (int i) { return (float) (level * std::sin (tau * hz * i / 48000.0)); }; }
    static double db (const std::vector<float>& v, size_t from)
    {
        double s = 0;
        for (size_t i = from; i < v.size(); ++i) s += (double) v[i] * v[i];
        return 10.0 * std::log10 (juce::jmax (1.0e-20, 2.0 * s / (double) (v.size() - from)));       // 0 for a full-scale sine
    }

    void testMultiband()
    {
        beginTest ("581 Multiband: flat when idle, and each band minds its own business");
        const auto idle = [] (PluginSlot& s) { for (auto* r : { "r1", "r2", "r3", "r4" }) set (s, r, 1.0f); s.prepare (48000.0); };
        for (double hz : { 30.0, 120.0, 500.0, 900.0, 3000.0, 5000.0, 12000.0 })
        {
            auto m = make ("581:multiband");
            idle (*m);
            expectWithinAbsoluteError (db (run (*m, 48000, tone (hz, 0.5), tone (hz, 0.5))[0], 24000), -6.02, 0.05);
            set (*m, "mix", 50.0f);
            m->prepare (48000.0);
            expectWithinAbsoluteError (db (run (*m, 48000, tone (hz, 0.5), tone (hz, 0.5))[0], 24000), -6.02, 0.05);      // no comb at half mix
        }
        const auto through = [&] (double hz)
        {
            auto m = make ("581:multiband");
            for (auto* r : { "r2", "r3", "r4" }) set (*m, r, 1.0f);
            set (*m, "r1", 4.0f); set (*m, "t1", -30.0f); set (*m, "e1", 1000.0f);
            m->prepare (48000.0);
            return db (run (*m, 144000, tone (hz, 0.5), tone (hz, 0.5))[0], 96000);
        };
        expectWithinAbsoluteError (through (30), -24.0, 0.8);           // 24 dB over at 4:1
        expectWithinAbsoluteError (through (2000), -6.02, 0.05);
        auto solo = make ("581:multiband");
        idle (*solo);
        set (*solo, "s4", 1.0f);
        solo->prepare (48000.0);
        expectLessThan (db (run (*solo, 48000, tone (300, 0.5), tone (300, 0.5))[0], 24000), -60.0);
    }

    void testImager()
    {
        beginTest ("581 Imager: changes the sides and never the mono sum");
        for (double hz : { 50.0, 400.0, 2000.0, 9000.0 })
        {
            auto i = make ("581:imager");
            i->prepare (48000.0);
            const auto left = tone (hz, 0.4), other = tone (hz * 1.37, 0.3);
            const auto out = run (*i, 48000, left, other);
            auto plain = make ("581:imager");
            for (auto* w : { "w1", "w2", "w3", "w4" }) set (*plain, w, 100.0f);
            plain->prepare (48000.0);
            const auto same = run (*plain, 48000, left, other);
            double worst = 0;
            for (size_t k = 0; k < out[0].size(); ++k) worst = juce::jmax (worst, (double) std::abs (out[0][k] + out[1][k] - same[0][k] - same[1][k]));
            expectLessThan (worst, 1.0e-5);
        }
        const auto sides = [&] (double hz, float width, const char* band)
        {
            auto i = make ("581:imager");
            set (*i, band, width);
            i->prepare (48000.0);
            const auto t = tone (hz, 0.25);
            return db (run (*i, 48000, t, [t] (int k) { return -t (k); })[0], 24000) + 12.04;
        };
        expectLessThan (sides (40, 0, "w1"), -30.0);
        expectWithinAbsoluteError (sides (12000, 200, "w4"), 6.0, 0.2);
        expectWithinAbsoluteError (sides (2000, 100, "w3"), 0.0, 0.1);
    }

    void testMaximizer()
    {
        beginTest ("581 Maximizer: true peaks stay under the ceiling at every rate, however hard it is driven");
        juce::Random random (6);
        double worst = -100;
        for (double rate : { 44100.0, 48000.0, 96000.0 })
            for (int kind = 0; kind < 4; ++kind)
                for (float drive : { 0.0f, 9.0f, 20.0f })
                {
                    auto m = make ("581:maximizer", rate);
                    set (*m, "drv", drive);
                    set (*m, "cei", -1.0f);
                    set (*m, "rel", (float) (kind % 4));
                    set (*m, "lnk", kind == 1 ? 0.0f : 100.0f);
                    m->prepare (rate);
                    std::vector<float> noise (150000);
                    for (auto& x : noise) x = random.nextFloat() * 1.8f - 0.9f;
                    const auto source = [&] (int i)
                    {
                        const double t = i / rate;
                        if (kind == 0) return noise[(size_t) i];
                        if (kind == 1) return (float) (0.95 * std::sin (tau * (rate / 4) * t + tau / 8));                        // the worst case between samples
                        if (kind == 2) return (float) (std::fmod (t, 0.4) < 0.02 ? 1.4 * std::sin (tau * 900 * t) : 0.1 * std::sin (tau * 200 * t));
                        return (float) std::copysign (0.9, std::sin (tau * 97 * t));                                             // square wave
                    };
                    const auto out = run (*m, 150000, source, [&] (int i) { return kind == 1 ? 0.3f * source (i) : source (i); });
                    // Starting to listen in the middle of a wave would look like a click, so fade in.
                    auto heard = out;
                    for (auto& c : heard) for (int i = 0; i < 2000; ++i) c[(size_t) (10000 + i)] *= (float) i / 2000.0f;
                    LoudnessMeter p;
                    p.prepare (rate);
                    p.process (heard[0].data() + 10000, heard[1].data() + 10000, 140000);
                    worst = juce::jmax (worst, (double) p.getTruePeakDb());
                    if (p.getTruePeakDb() > -0.95f) logMessage ("  kind " + juce::String (kind) + " drive " + juce::String (drive) + " rate " + juce::String (rate) + ": " + juce::String (p.getTruePeakDb(), 3));
                }
        logMessage ("  highest true peak with the ceiling at -1: " + juce::String (worst, 3) + " dBTP");
        expectLessThan (worst, -0.95);

        auto quiet = make ("581:maximizer");
        set (*quiet, "drv", 0.0f);
        quiet->prepare (48000.0);
        const auto out = run (*quiet, 20000, [] (int i) { return 0.3f * signalAt (i); }, [] (int i) { return 0.3f * signalAt (i, 1); });
        int wrong = 0;
        for (int i = quiet->getLatency(); i < 20000; ++i) wrong += std::abs (out[0][(size_t) i] - 0.3f * signalAt (i - quiet->getLatency())) > 1.0e-5f;
        expectEquals (wrong, 0);

        auto loud = make ("581:maximizer");
        set (*loud, "drv", 12.0f);
        loud->prepare (48000.0);
        LoudnessMeter before, after;
        before.prepare (48000);
        after.prepare (48000);
        const auto music = [] (int i) { double v = 0; for (int k = 1; k < 9; ++k) v += std::sin (tau * 110.0 * k * i / 48000.0 + k * k) / k; return (float) (0.12 * v * (1.0 - 0.6 * std::fmod (i / 24000.0, 1.0))); };
        std::vector<float> in (240000);
        for (int i = 0; i < 240000; ++i) in[(size_t) i] = music (i);
        before.process (in.data(), in.data(), 240000);
        const auto big = run (*loud, 240000, music, music);
        after.process (big[0].data(), big[1].data(), 240000);
        logMessage ("  12 dB of drive made it " + juce::String (after.getIntegrated() - before.getIntegrated(), 1) + " LU louder");
        expectGreaterThan (after.getIntegrated() - before.getIntegrated(), 5.0f);
    }

    /** A song of plain tones as a WAV in the session's Audio folder. */
    static juce::File writeSong (Rig& rig, const juce::String& name, int length, const std::function<float (int, int)>& f)
    {
        const auto file = rig.session.getAudioFolder().getChildFile (name);
        file.getParentDirectory().createDirectory();
        juce::AudioBuffer<float> b (2, length);
        for (int c = 0; c < 2; ++c) for (int i = 0; i < length; ++i) b.setSample (c, i, f (c, i));
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        juce::WavAudioFormat wav;
        const auto w = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (48000).withNumChannels (2).withBitsPerSample (32).withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        w->writeFromAudioSampleBuffer (b, 0, length);
        return file;
    }

    void testMonitorAndReference()
    {
        beginTest ("The reference plays in step with the song, matched in level, and is never exported");
        PluginHost host (folder);
        Rig rig (48000.0, 2, 0, 0, &host);
        const auto a = rig.addTrackWithSignal (200000, 0);
        rig.session.editTrack (a, [] (TrackData& t) { t.stereo = true; t.gainDb = -20.0f; });
        const auto file = writeSong (rig, "song.wav", 150000, [] (int c, int i) { return signalAt (i, 5 + c); });
        const auto song = ReferenceTrack::load (file);
        expect (song != nullptr);
        expect (ReferenceTrack::load (file.getSiblingFile ("nothing.wav")) == nullptr);
        rig.session.setReference (song);
        rig.engine.referenceGain.store (0.25f);
        rig.engine.referenceOffset.store (1000);
        rig.engine.referenceOn.store (true);
        for (int i = 0; i < 40; ++i) rig.block (256);
        rig.captured[0].clear();
        rig.clock = 0;
        rig.session.play (0);
        rig.waitUntilPlaying();
        while (rig.engine.getPosition() < 180000) rig.block (256);          // past the end of the song, where it starts over
        const auto origin = rig.clock - rig.engine.getPosition();
        int wrong = 0;
        for (int i = 0; i < 170000; ++i) wrong += std::abs (rig.captured[0][(size_t) (origin + i)] - 0.25f * signalAt ((i + 1000) % 150000, 5)) > 2.0e-6f;
        expectEquals (wrong, 0);
        rig.stopAndSettle();

        const auto dest = rig.session.getAudioFolder().getChildFile ("mix.wav");
        expect (rig.session.makeExportJob (dest, 32) (nullptr).wasOk());
        const auto mix = rig.readFile ("mix.wav");
        wrong = 0;
        for (int i = 0; i < 100000; ++i) wrong += std::abs (mix.getSample (0, i) - 0.1f * signalAt (i, 0)) > 2.0e-6f;
        expectEquals (wrong, 0);
        rig.engine.referenceOn.store (false);

        beginTest ("The mastering page's meters read before and after the master's plugins");
        for (auto& d : getBuiltInEffects())
            if (d.fileOrIdentifier == "581:eq") expect (rig.session.addPlugin ("master", d).wasOk());
        rig.session.getSlot ("master", 0)->getPlugin().getParameters().getLast()->setValueNotifyingHost (juce::NormalisableRange<float> (-18, 18).convertTo0to1 (-6.0f));
        MasterMonitor monitor;
        monitor.update (rig.engine);
        rig.session.play (0);
        rig.waitUntilPlaying();
        while (rig.engine.getPosition() < 190000) { rig.block (512); monitor.update (rig.engine); }
        expectWithinAbsoluteError (monitor.input.getIntegrated() - monitor.output.getIntegrated(), 6.0f, 0.1f);
        expect (monitor.averaged > 50 && monitor.history.size() > 30);
        expectGreaterThan (monitor.correlation, 0.99f);
        rig.session.setMasterBypassed (true);
        rig.stopAndSettle();
        monitor.update (rig.engine);
        rig.session.play (0);
        rig.waitUntilPlaying();
        while (rig.engine.getPosition() < 190000) { rig.block (512); monitor.update (rig.engine); }
        expectWithinAbsoluteError (monitor.input.getIntegrated() - monitor.output.getIntegrated(), 0.0f, 0.1f);
        rig.session.setMasterBypassed (false);
        expect (! rig.session.getSlot ("master", 0)->bypassed.load());

        rig.session.setReferenceFile ("song.wav", "My Song");
        expect (rig.session.save().wasOk());
        SessionData loaded;
        expect (SessionData::load (rig.session.getFile(), loaded).wasOk());
        expectEquals (loaded.referenceFile, juce::String ("song.wav"));
        expectEquals (loaded.referenceName, juce::String ("My Song"));
    }

    static juce::AudioBuffer<float> read (const juce::File& f, double* rate = nullptr)
    {
        juce::AudioFormatManager m;
        m.registerBasicFormats();
        const std::unique_ptr<juce::AudioFormatReader> r (m.createReaderFor (f));
        if (r == nullptr) return {};
        if (rate != nullptr) *rate = r->sampleRate;
        juce::AudioBuffer<float> b (2, (int) r->lengthInSamples);
        r->read (&b, 0, b.getNumSamples(), 0, true, true);
        return b;
    }

    void testFormats()
    {
        beginTest ("Every export format opens again with the right sound in it, and the report is right");
        for (double rate : { 44100.0, 48000.0, 96000.0 })
        {
            Rig rig (rate);
            const auto id = rig.addTrackWithSignal (100, 0);
            const auto file = writeSong (rig, "tone.wav", (int) rate * 4, [&] (int, int i) { return (float) (0.25 * std::sin (tau * 440.0 * i / rate)); });
            rig.session.edit ("Clip", [&] (SessionData& d) { d.tracks[0].stereo = true; d.tracks[0].clips.clear(); ClipData c; c.file = "tone.wav"; c.length = c.fileLength = (int64) rate * 4; d.tracks[0].clips.push_back (c); });
            juce::ignoreUnused (id, file);

            SessionController::ExportRequest request;
            request.folder = rig.folder.getChildFile ("Out");
            request.name = "Song";
            request.formats = ExportFormat::getAll();
            auto reports = std::make_shared<std::vector<ExportReport>>();
            const auto result = rig.session.makeExportJob (request, reports) (nullptr);
            expect (result.wasOk(), result.getErrorMessage());
            const auto files = request.folder.findChildFiles (juce::File::findFiles, false);
            expectEquals (files.size(), (int) ExportFormat::getAll().size());
            for (auto& f : files)
            {
                double fileRate = 0;
                const auto b = read (f, &fileRate);
                const bool mp3 = f.hasFileExtension ("mp3");
                expectWithinAbsoluteError (fileRate, mp3 ? juce::jmin (48000.0, rate) : rate, 0.1);
                expectWithinAbsoluteError (b.getNumSamples() / juce::jmax (1.0, fileRate), 4.0, mp3 ? 0.08 : 0.0001);
                const int quarter = b.getNumSamples() / 4;
                expectWithinAbsoluteError (b.getNumSamples() > 0 ? b.getRMSLevel (0, quarter, 2 * quarter) : 0.0f, 0.17678f, mp3 ? 0.006f : 0.0001f);      // LAME turns lower bit rates down by a quarter of a decibel
            }
            expectEquals ((int) reports->size(), 1);
            expectWithinAbsoluteError (reports->front().loudness, measure (rate, { { 4, -12.04 } }, 440.0).getIntegrated(), 0.05f);
            expectWithinAbsoluteError (reports->front().truePeak, -12.04f, 0.1f);
        }
    }

    void testStems()
    {
        beginTest ("Stems line up and add back up to the mix, with their effects");
        PluginHost host (folder);
        Rig rig (48000.0, 2, 0, 0, &host);
        const auto a = rig.addTrackWithSignal (90000, 0), b = rig.addTrackWithSignal (90000, 1), silent = rig.addTrackWithSignal (90000, 2);
        for (auto& id : { a, b, silent }) rig.session.editTrack (id, [] (TrackData& t) { t.stereo = true; t.gainDb = -20.0f; });
        rig.session.editTrack (silent, [] (TrackData& t) { t.mute = true; });
        rig.session.editTrack (a, [] (TrackData& t) { t.name = "Rhythm: L/R"; });
        const auto group = rig.session.addBus ("Guitars"), fx = rig.session.addBus ("Echo");
        rig.session.setOutput (a, group);
        for (auto& id : { a, b }) { rig.session.addSend (id, fx); }
        for (auto& d : getBuiltInEffects())
        {
            if (d.name == "581 Delay") expect (rig.session.addPlugin (fx, d).wasOk());
            if (d.name == "581 Maximizer") { expect (rig.session.addPlugin (group, d).wasOk()); expect (rig.session.addPlugin ("master", d).wasOk()); }
        }
        for (auto* p : rig.session.getSlot (group, 0)->getPlugin().getParameters())
            if (p->getName (40) == "Loudness dB") p->setValueNotifyingHost (0.0f);

        SessionController::ExportRequest request;
        request.name = "Song";
        request.formats = { { ExportFormat::Type::wav, 32 } };
        request.mix = false;
        const auto sumOf = [&] (const juce::File& f, int expected)
        {
            auto files = f.findChildFiles (juce::File::findFiles, false);
            expectEquals (files.size(), expected);
            juce::AudioBuffer<float> total;
            for (auto& x : files)
            {
                const auto s = read (x);
                if (total.getNumSamples() == 0) { total.setSize (2, s.getNumSamples()); total.clear(); }
                expectEquals (s.getNumSamples(), total.getNumSamples());
                total.addFrom (0, 0, s, 0, 0, juce::jmin (total.getNumSamples(), s.getNumSamples()));
            }
            return total;
        };
        request.folder = rig.folder.getChildFile ("T");
        request.stems = SessionController::ExportRequest::Stems::tracks;
        expect (rig.session.makeExportJob (request) (nullptr).wasOk());
        const auto byTrack = sumOf (request.folder.getChildFile ("Song Stems"), 2);
        request.folder = rig.folder.getChildFile ("G");
        request.stems = SessionController::ExportRequest::Stems::groups;
        expect (rig.session.makeExportJob (request) (nullptr).wasOk());
        const auto byGroup = sumOf (request.folder.getChildFile ("Song Stems"), 3);

        rig.session.setPluginBypassed ("master", 0, true);                  // stems leave the master's plugins out unless asked
        const auto dest = rig.folder.getChildFile ("mix.wav");
        expect (rig.session.makeExportJob (dest, 32) (nullptr).wasOk());
        const auto mix = read (dest);
        double worstTrack = 0, worstGroup = 0;
        for (int i = 0; i < juce::jmin (mix.getNumSamples(), byTrack.getNumSamples()); ++i)
        {
            worstTrack = juce::jmax (worstTrack, (double) std::abs (mix.getSample (0, i) - byTrack.getSample (0, i)));
            worstGroup = juce::jmax (worstGroup, (double) std::abs (mix.getSample (0, i) - byGroup.getSample (0, i)));
        }
        expect (mix.getMagnitude (0, mix.getNumSamples()) > 0.1f);
        logMessage ("  furthest from the mix: " + juce::String (worstTrack, 7) + " by track, " + juce::String (worstGroup, 7) + " by group");
        expectLessThan (worstTrack, 2.0e-5);
        expectLessThan (worstGroup, 2.0e-5);

        int calls = 0;
        request.folder = rig.folder.getChildFile ("C");
        expect (rig.session.makeExportJob (request) ([&] (double) { return ++calls < 5; }).failed());
        expectEquals (request.folder.getChildFile ("Song Stems").getNumberOfChildFiles (juce::File::findFiles), 0);
    }
};
static MasteringTests masteringTests;
