/*  Sharing work between processor cores, and how long it takes. */
#include "TestRig.h"
#include "../Source/Mixer/BuiltInEffects.h"

class PerformanceTests final : public juce::UnitTest
{
public:
    PerformanceTests() : UnitTest ("Performance", "Performance") {}

    void runTest() override
    {
        testPool();
        testIdentical();
        testSpeed();
        if (const int minutes = juce::SystemStats::getEnvironmentVariable ("SF_SOAK_MINUTES", {}).getIntValue(); minutes > 0)
            soak (minutes);
    }

private:
    void testPool()
    {
        beginTest ("The worker pool does everything exactly once, whoever does it");
        WorkerPool pool;
        juce::Random random (581);
        std::vector<int> done (300);                            // plain ints: the thread checker would notice a race
        struct Context { std::vector<int>* done; int spin; } context { &done, 0 };
        for (int threads : { 0, 1, 3, 7, 2 })
        {
            pool.start (threads, threads % 2 == 0 ? 0.0 : 5.0, {});
            expectEquals (pool.getNumThreads(), threads);
            for (int round = 0; round < 4000; ++round)
            {
                const int first = random.nextInt (50), last = first + random.nextInt (round % 10 == 0 ? 250 : 12);
                std::fill (done.begin(), done.end(), 0);
                context.spin = random.nextInt (200);
                pool.run (first, last, [] (void* c, int item, int) noexcept
                {
                    auto& x = *static_cast<Context*> (c);
                    volatile float v = 1.0f;
                    for (int i = 0; i < x.spin; ++i) v = v * 1.0001f;
                    ++(*x.done)[(size_t) item];
                }, &context);
                bool right = true;
                for (int i = 0; i < (int) done.size(); ++i)
                    right = right && done[(size_t) i] == (i >= first && i < last ? 1 : 0);
                if (! right) { expect (false, "round " + juce::String (round)); break; }
            }
        }
        pool.stop();
        pool.stop();
        expectEquals (pool.getNumThreads(), 0);
    }

    static juce::PluginDescription effect (const juce::String& name)
    {
        for (auto& d : getBuiltInEffects())
            if (d.name == name) return d;
        jassertfalse;
        return {};
    }

    /** A song with plugins on tracks, buses into buses, sends before and after the fader, and automation. */
    static void build (Rig& rig, int tracks)
    {
        auto& s = rig.session;
        const auto group = s.addBus ("Group"), outer = s.addBus ("Outer"), room = s.addBus ("Room");
        s.setOutput (group, outer);
        s.addPlugin (group, effect ("581 Bus Compressor"));
        s.addPlugin (outer, effect ("581 Tube EQ"));
        s.addPlugin (room, effect ("581 Reverb"));
        const char* names[] = { "581 FET Compressor", "581 Pro EQ", "581 Bass Rig", "581 Delay" };
        for (int i = 0; i < tracks; ++i)
        {
            const auto id = rig.addTrackWithSignal (96000, i);
            s.editTrack (id, [i] (TrackData& t) { t.stereo = i % 2 == 0; t.gainDb = -20.0f - (float) i; t.pan = (float) (i % 5) * 0.4f - 0.8f; });
            s.addPlugin (id, effect (names[i % 4]));
            if (i % 3 == 0) s.setOutput (id, group);
            if (i % 2 == 0) s.addSend (id, room);
        }
    }

    static std::vector<float> play (Rig& rig, int frames)
    {
        for (int i = 0; i < 100; ++i) rig.block (256);
        for (auto& c : rig.captured) c.clear();
        rig.session.play (0);
        rig.waitUntilPlaying();
        while (rig.engine.getPosition() < frames) rig.block (256);
        // The device runs freely before playback, so line up on the first sound.
        const auto& c = rig.captured[0];
        const auto start = std::find_if (c.begin(), c.end(), [] (float x) { return ! juce::exactlyEqual (x, 0.0f); });
        std::vector<float> out (start, c.end());
        rig.stopAndSettle();
        return out;
    }

    void testIdentical()
    {
        beginTest ("Sharing work between cores doesn't change a single bit");
        const auto folder = juce::File::createTempFile ("sf-perf");
        std::vector<float> heard[2];
        for (size_t shared = 0; shared < 2; ++shared)
        {
            PluginHost host (folder);
            Rig rig (48000.0, 2, 0, 0, &host);
            build (rig, 9);
            rig.engine.useAllCores.store (shared == 1);
            const auto before = rig.engine.getSharedCount();
            heard[shared] = play (rig, 60000);
            const auto count = rig.engine.getSharedCount() - before;
            expect (shared == 1 ? count > 200 : count == 0, juce::String (count));
        }
        const auto n = juce::jmin (heard[0].size(), heard[1].size());
        expect (n > 50000, juce::String ((int) n));
        size_t wrong = 0;
        for (size_t i = 0; i < n; ++i) wrong += juce::exactlyEqual (heard[0][i], heard[1][i]) ? 0u : 1u;
        expectEquals ((int) wrong, 0);
        folder.deleteRecursively();
    }

    void testSpeed()
    {
        beginTest ("Heavy songs: 24 tracks with a bass rig on each");
        const auto folder = juce::File::createTempFile ("sf-perf");
        PluginHost host (folder);
        Rig rig (48000.0, 2, 0, 0, &host);
        for (int i = 0; i < 24; ++i)
        {
            const auto id = rig.addTrackWithSignal (200000, 0);
            expect (rig.session.addPlugin (id, effect ("581 Bass Rig")).wasOk());
        }
        rig.device.stop();
        rig.engine.helperThreads = -1;                      // as many as this machine deserves
        rig.device.start (&rig.engine);
        double used[2] {};
        juce::AudioBuffer<float> in (2, 256), out (2, 256);
        in.clear();
        for (size_t shared = 0; shared < 2; ++shared)
        {
            rig.engine.useAllCores.store (shared == 1);
            expect (rig.session.play (0).wasOk());
            rig.waitUntilPlaying();
            int blocks = 0;
            const auto began = juce::Time::getMillisecondCounter();
            while (rig.engine.getPosition() < 96000 && juce::Time::getMillisecondCounter() - began < 4000)      // the thread checker makes this very slow
            {
                while (! rig.engine.isDiskAhead (256)) juce::Thread::sleep (1);
                const auto t = juce::Time::getMillisecondCounterHiRes();
                rig.device.process (in, out);
                used[shared] += juce::Time::getMillisecondCounterHiRes() - t;
                ++blocks;
            }
            used[shared] = 100.0 * used[shared] / blocks / (256.0 / 48.0);
            rig.stopAndSettle();
        }
        logMessage ("  " + juce::String (used[0], 1) + "% of the time available on one core, " + juce::String (used[1], 1) + "% shared with "
                    + juce::String (rig.engine.getNumHelperThreads()) + " helpers on a machine with " + juce::String (juce::SystemStats::getNumCpus()) + " cores");
        expectEquals (rig.engine.getPlaybackDropoutFrames(), (int64) 0);
        folder.deleteRecursively();
    }

    static double megabytesInUse()
    {
        const auto parts = juce::StringArray::fromTokens (juce::File ("/proc/self/statm").loadFileAsString(), false);
        return parts[1].getDoubleValue() * 4096.0 / 1.0e6;                // resident pages; 0 where there is no /proc
    }

    /** A long recording while other tracks play through plugins. Slow, so only on request. */
    void soak (int minutes)
    {
        beginTest ("Recording for " + juce::String (minutes) + " minutes over a playing song loses nothing");
        const auto folder = juce::File::createTempFile ("sf-soak");
        PluginHost host (folder);
        Rig rig (48000.0, 2, 0, 0, &host);
        build (rig, 6);
        const auto left = rig.session.addTrack ("Left"), right = rig.session.addTrack ("Right");
        rig.session.editTrack (left, [] (TrackData& t) { t.arm = true; t.inputChannel = 0; });
        rig.session.editTrack (right, [] (TrackData& t) { t.arm = true; t.inputChannel = 1; });
        expect (rig.session.record (0).wasOk());

        juce::AudioBuffer<float> in (2, 256), out (2, 256);
        const auto step = [&]
        {
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 256; ++i) in.setSample (ch, i, signalAt (rig.clock + i, ch));
            while (! rig.engine.isDiskAhead (256)) juce::Thread::sleep (1);
            rig.device.process (in, out);
            rig.clock += 256;
        };
        while (rig.engine.getState() != State::playing) { step(); juce::Thread::sleep (1); }
        for (int i = 0; i < 4000; ++i) step();                             // let every buffer reach its working size
        const double memory = megabytesInUse();
        const auto frames = (int64) minutes * 60 * 48000;
        juce::Random random (581);
        double worst = 0.0;
        for (int i = 0; rig.engine.getPosition() < frames; ++i)
        {
            const auto t = juce::Time::getMillisecondCounterHiRes();
            step();
            worst = juce::jmax (worst, juce::Time::getMillisecondCounterHiRes() - t);
            if (i % 400 == 0)
            {
                const auto& tracks = rig.session.getData().tracks;
                rig.session.setControl (tracks[(size_t) random.nextInt ((int) tracks.size())].id, "gain", -10.0f - random.nextFloat() * 30.0f);
                rig.session.poll();
            }
        }
        const double grown = megabytesInUse() - memory;
        rig.session.stop();
        for (int i = 0; i < 20000 && rig.session.isRecording(); ++i) { step(); rig.session.poll(); juce::Thread::sleep (1); }
        expect (! rig.session.isRecording());

        for (const auto& id : { left, right })
        {
            const auto* t = rig.session.getTrack (id);
            expect (t != nullptr && t->clips.size() == 1);
            if (t == nullptr || t->clips.empty()) continue;
            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (rig.session.getAudioFolder().getChildFile (t->clips[0].file)));
            expect (reader != nullptr && reader->lengthInSamples >= frames);
            if (reader == nullptr) continue;
            const int channel = id == left ? 0 : 1;
            juce::AudioBuffer<float> b (1, 65536);
            reader->read (&b, 0, 4096, 0, true, false);
            int64 shift = -1;                                            // where on the device's clock the take began
            for (int64 s = 0; s < rig.clock && shift < 0; ++s)
            {
                int same = 0;
                while (same < 64 && std::abs (b.getSample (0, same) - signalAt (s + same, channel)) < 1.0e-6f) ++same;
                if (same == 64) shift = s;
            }
            expect (shift >= 0);
            int64 wrong = 0;
            for (int64 at = 0; at < reader->lengthInSamples; at += b.getNumSamples())
            {
                const int n = (int) juce::jmin ((int64) b.getNumSamples(), reader->lengthInSamples - at);
                reader->read (&b, 0, n, at, true, false);
                for (int i = 0; i < n; ++i) wrong += std::abs (b.getSample (0, i) - signalAt (shift + at + i, channel)) > 1.0e-6f ? 1 : 0;
            }
            expectEquals (wrong, (int64) 0);
        }
        expectEquals (rig.engine.getPlaybackDropoutFrames(), (int64) 0);
        expect (grown < 20.0, "memory grew by " + juce::String (grown, 1) + " MB");
        logMessage ("  memory grew by " + juce::String (grown, 1) + " MB; slowest step " + juce::String (worst, 2) + " ms, including waits for this machine's disk");
        folder.deleteRecursively();
    }
};

static PerformanceTests performanceTests;
