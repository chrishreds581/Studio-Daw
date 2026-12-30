/*  Milestone 1 acceptance tests.

    These drive the real engine, disk thread and WAV files through simulated audio
    devices, so results are sample-exact and need no sound card. They do not replace
    testing with physical interfaces: see Documentation/TESTING.md.
*/
#include "TestRig.h"
#include "../Source/AudioEngine/DeviceController.h"
#include <new>

// --- Allocation detector -------------------------------------------------------
thread_local bool insideCallback = false;
std::atomic<int> callbackAllocations { 0 };
static void noteAllocation() noexcept { if (insideCallback) callbackAllocations.fetch_add (1); }

#if SF_WRAP_MALLOC
extern "C"
{
    void* __real_malloc (size_t); void* __real_calloc (size_t, size_t);
    void* __real_realloc (void*, size_t); void __real_free (void*);
    void* __wrap_malloc (size_t n)            { noteAllocation(); return __real_malloc (n); }
    void* __wrap_calloc (size_t a, size_t b)  { noteAllocation(); return __real_calloc (a, b); }
    void* __wrap_realloc (void* p, size_t n)  { noteAllocation(); return __real_realloc (p, n); }
    void  __wrap_free (void* p)               { if (p != nullptr) noteAllocation(); __real_free (p); }
}
#endif

void* operator new (size_t n)
{
    noteAllocation();
    if (auto* p = std::malloc (n == 0 ? 1 : n)) return p;
    throw std::bad_alloc();
}
void operator delete (void* p) noexcept          { if (p != nullptr) noteAllocation(); std::free (p); }
void operator delete (void* p, size_t) noexcept  { if (p != nullptr) noteAllocation(); std::free (p); }

//==============================================================================
class EngineTests final : public juce::UnitTest
{
public:
    EngineTests() : UnitTest ("Milestone 1", "Engine") {}

    void runTest() override
    {
        for (double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
            for (int bufferSize : { 32, 333, 1024, 2048 })
                testRecordingIsExact (rate, bufferSize);

        testBitDepths();
        testInputSelection();
        testPlaybackIsExact();
        testMixing();
        testOverdubAlignment();
        testStalledDiskKeepsTiming();
        testRecordingIntoTheMiddle();
        testSaveAndReopen();
        testDamagedSessions();
        testExportMatchesPlayback();
        testStopIsClickFree();
        testSeekWhilePlaying();
        testDeviceLossKeepsTake();
        testRecordAndStopInOneBuffer();
        testRecordWhilePlaybackFadesOut();
        testRefusals();
        testManyTracks();
        testNoAllocationsOnAudioThread();
    }

private:
    void testRecordingIsExact (double rate, int n)
    {
        beginTest ("Recording is bit-exact at " + juce::String (rate) + " Hz, " + juce::String (n) + "-sample buffers");
        Rig rig (rate);
        const auto id = rig.session.addTrack ("Gtr");
        rig.session.editTrack (id, [] (TrackData& t) { t.arm = t.stereo = true; });
        expect (rig.session.record (0).wasOk());
        rig.waitUntilPlaying (n);
        while (rig.engine.getPosition() < (int64) rate) rig.block (n);
        rig.stopAndSettle (n);

        const auto& clips = rig.session.getTrack (id)->clips;
        expectEquals ((int) clips.size(), 1);
        if (clips.empty()) return;
        const auto audio = rig.readFile (clips[0].file);
        expectEquals ((int64) audio.getNumSamples(), clips[0].length);
        expect (audio.getNumSamples() >= (int) rate);
        int wrong = 0;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < audio.getNumSamples(); ++i)
                wrong += ! juce::exactlyEqual (audio.getSample (ch, i), signalAt (rig.rollClock + i, ch));
        expectEquals (wrong, 0);
    }

    void testBitDepths()
    {
        for (int bits : { 16, 24 })
        {
            beginTest (juce::String (bits) + "-bit recording is accurate to one step");
            Rig rig;
            const auto id = rig.session.addTrack();
            rig.session.setBitDepth (bits);
            rig.session.editTrack (id, [] (TrackData& t) { t.arm = true; });
            expect (rig.session.record (0).wasOk());
            rig.waitUntilPlaying();
            for (int i = 0; i < 100; ++i) rig.block (256);
            rig.stopAndSettle();
            const auto audio = rig.readFile (rig.session.getTrack (id)->clips.at (0).file);
            float worst = 0;
            for (int i = 0; i < audio.getNumSamples(); ++i)
                worst = juce::jmax (worst, std::abs (audio.getSample (0, i) - signalAt (rig.rollClock + i)));
            expectLessOrEqual (worst, 1.01f / (float) (1 << (bits - 1)));
        }
    }

    void testInputSelection()
    {
        beginTest ("Tracks record the chosen physical input, even when some inputs are disabled");
        Rig rig (48000.0, 8);
        rig.device.stop();
        rig.device.activeInputs.setBit (2);
        rig.device.activeInputs.setBit (5);
        rig.device.start (&rig.engine);
        const auto id = rig.session.addTrack();
        rig.session.editTrack (id, [] (TrackData& t) { t.arm = true; t.inputChannel = 5; });
        expect (rig.session.record (0).wasOk());
        rig.waitUntilPlaying();
        for (int i = 0; i < 40; ++i) rig.block (256);
        rig.stopAndSettle();
        const auto audio = rig.readFile (rig.session.getTrack (id)->clips.at (0).file);
        expectEquals (audio.getSample (0, 1000), signalAt (rig.rollClock + 1000, 1));   // input 6 is the second packed channel
    }

    void testPlaybackIsExact()
    {
        beginTest ("Playback is sample-exact, with changing buffer sizes");
        Rig rig;
        const auto id = rig.addTrackWithSignal (100000, 0, 5000);
        rig.session.editTrack (id, [] (TrackData& t) { t.stereo = true; });   // balance law: unity at centre
        expect (rig.session.play (0).wasOk());
        rig.waitUntilPlaying();
        juce::Random random (7);
        while (rig.engine.getPosition() < 120000) rig.block (1 + random.nextInt (1500));

        int wrong = 0;
        for (int i = 0; i < 115000; ++i)
        {
            const float expected = i >= 5000 && i < 105000 ? signalAt (i - 5000) : 0.0f;
            for (auto& c : rig.captured)
                wrong += std::abs (c[(size_t) (rig.rollClock + i)] - expected) > 1.0e-6f;
        }
        // The stereo switch ramps over 20 ms, but only silence plays during that time.
        expectEquals (wrong, 0);
        expectEquals (rig.engine.getPlaybackDropoutFrames(), (int64) 0);
    }

    float playedLevel (Rig& rig, int channel, int64 sourceIndex, int signalChannel)
    {
        return rig.captured[channel][(size_t) (rig.rollClock + sourceIndex)] / signalAt (sourceIndex, signalChannel);
    }

    void testMixing()
    {
        beginTest ("Level, pan, mute, solo and master behave");
        Rig rig;
        const auto a = rig.addTrackWithSignal (60000, 0);
        const auto b = rig.addTrackWithSignal (60000, 1);

        const auto run = [&]
        {
            for (auto& c : rig.captured) c.clear();
            rig.clock = 0;
            expect (rig.session.play (0).wasOk());
            rig.waitUntilPlaying();
            while (rig.engine.getPosition() < 20000) rig.block (256);
            rig.stopAndSettle();
        };

        rig.session.editTrack (b, [] (TrackData& t) { t.mute = true; });
        run();
        expectWithinAbsoluteError (playedLevel (rig, 0, 10000, 0), 0.70711f, 1.0e-4f);

        rig.session.editTrack (a, [] (TrackData& t) { t.pan = -1.0f; t.gainDb = -6.0f; });
        run();
        expectWithinAbsoluteError (playedLevel (rig, 0, 10000, 0), 0.50119f, 1.0e-4f);
        expectWithinAbsoluteError (playedLevel (rig, 1, 10000, 0), 0.0f, 1.0e-4f);

        rig.session.editTrack (b, [] (TrackData& t) { t.mute = false; t.solo = true; });
        rig.session.setMasterDb (-20.0f);
        run();
        expectWithinAbsoluteError (playedLevel (rig, 0, 10000, 1), 0.070711f, 1.0e-4f);
    }

    void testOverdubAlignment()
    {
        beginTest ("Overdubs line up exactly through a simulated 733-sample round trip");
        Rig rig (48000.0, 1, 300, 433);
        const auto a = rig.addTrackWithSignal (90000);
        rig.session.editTrack (a, [] (TrackData& t) { t.stereo = true; });
        const auto b = rig.session.addTrack ("Overdub");
        rig.session.editTrack (b, [] (TrackData& t) { t.arm = true; t.gainDb = -100.0f; });
        for (int i = 0; i < 10; ++i) rig.block (256);          // let the level changes settle

        // A cable from output to input, delayed by exactly the latency the driver reports.
        rig.inputFor = [&rig] (int, int64 n)
        {
            const auto i = n - 733;
            return i >= 0 && i < (int64) rig.captured[0].size() ? rig.captured[0][(size_t) i] : 0.0f;
        };

        expect (rig.session.record (0).wasOk());
        rig.waitUntilPlaying();
        while (rig.engine.getPosition() < 60000) rig.block (256);
        const auto position = rig.engine.getPosition();
        rig.stopAndSettle();

        const auto clip = rig.session.getTrack (b)->clips.at (0);
        const auto audio = rig.readFile (clip.file);
        expectEquals (clip.start, (int64) 0);
        expectGreaterOrEqual (clip.length, position);           // the tail was captured too
        int wrong = 0;
        for (int64 t = 0; t < position; ++t)
            wrong += std::abs (audio.getSample (0, (int) (clip.sourceOffset + t - clip.start)) - signalAt (t)) > 1.0e-6f;
        expectEquals (wrong, 0);
    }

    void testStalledDiskKeepsTiming()
    {
        beginTest ("A stalled disk is reported and later audio keeps its position");
        Rig rig;
        const auto id = rig.session.addTrack();
        rig.session.editTrack (id, [] (TrackData& t) { t.arm = true; });
        expect (rig.session.record (0).wasOk());
        auto take = rig.session.getTake (id);
        rig.waitUntilPlaying();
        for (int i = 0; i < 50; ++i) rig.block (512);
        take->stallForTesting = true;
        for (int i = 0; i < 600; ++i) rig.block (512);           // over 6 s with a 4 s queue
        take->stallForTesting = false;
        for (int i = 0; i < 100; ++i) { rig.block (512); juce::Thread::sleep (1); }
        rig.stopAndSettle();

        expect (take->getLostFrames() > 0);
        expect (rig.session.takeWarning().isNotEmpty());
        const auto audio = rig.readFile (rig.session.getTrack (id)->clips.at (0).file);
        expectEquals ((int64) audio.getNumSamples(), rig.engine.getPosition());
        const int last = audio.getNumSamples() - 1;
        expectEquals (audio.getSample (0, last), signalAt (rig.rollClock + last));
        expectEquals (audio.getSample (0, 1000), signalAt (rig.rollClock + 1000));
    }

    void testRecordingIntoTheMiddle()
    {
        beginTest ("Recording from the middle of the timeline lands there");
        Rig rig (48000.0, 2, 100, 100);
        const auto id = rig.session.addTrack();
        rig.session.editTrack (id, [] (TrackData& t) { t.arm = true; });
        expect (rig.session.record (48000).wasOk());
        rig.waitUntilPlaying();
        for (int i = 0; i < 30; ++i) rig.block (256);
        rig.stopAndSettle();
        const auto clip = rig.session.getTrack (id)->clips.at (0);
        expectEquals (clip.start, (int64) 48000);
        expectEquals (clip.sourceOffset, (int64) 200);
        expectEquals (clip.start + clip.length, rig.engine.getPosition());
    }

    void testSaveAndReopen()
    {
        beginTest ("A session reopens intact and sounds the same");
        Rig rig;
        const auto id = rig.addTrackWithSignal (50000);
        rig.session.editTrack (id, [] (TrackData& t) { t.name = juce::String::fromUTF8 ("Gu\xc3\xadtar \"lead\""); t.gainDb = -3.5f;
                                                       t.pan = 0.25f; t.monitor = true; t.inputChannel = 3; t.colour = 0xffe03a5a; });
        rig.session.setMasterDb (-1.5f);
        rig.session.setRecordOffset (-17);
        rig.session.setBitDepth (24);
        expect (rig.session.save().wasOk());
        const auto before = juce::JSON::toString (rig.session.getData().toVar());

        expect (rig.session.saveCopyTo (rig.folder.getChildFile ("Copy").getChildFile ("Copy.sforge")).wasOk());
        AudioEngine otherEngine;
        SessionController other (otherEngine);
        expect (other.open (rig.folder.getChildFile ("Copy").getChildFile ("Copy.sforge")).wasOk());
        expectEquals (juce::JSON::toString (other.getData().toVar()), before);
        expect (other.getMissingFiles().isEmpty());
        expect (other.getData().tracks.at (0).colour == 0xffe03a5a);

        other.getAudioFolder().getChildFile ("signal0.wav").deleteFile();
        expect (other.open (other.getFile()).wasOk());
        expectEquals (other.getMissingFiles().size(), 1);
    }

    void testDamagedSessions()
    {
        beginTest ("Damaged or newer session files are refused and leave the open session alone");
        Rig rig;
        rig.session.addTrack ("Keep me");
        rig.folder.createDirectory();
        for (auto* text : { "", "{ not json", "[]", "{\"application\":\"StudioForge Pro\"}",
                            "{\"application\":\"StudioForge Pro\",\"formatVersion\":99,\"tracks\":[]}" })
        {
            const auto f = rig.folder.getChildFile ("bad.sforge");
            f.replaceWithText (text);
            expect (rig.session.open (f).failed());
            expectEquals (rig.session.getData().tracks.at (0).name, juce::String ("Keep me"));
        }
    }

    void testExportMatchesPlayback()
    {
        beginTest ("Exported mix equals real-time playback");
        Rig rig;
        const auto a = rig.addTrackWithSignal (50000, 0);
        const auto b = rig.addTrackWithSignal (30000, 1, 700);
        rig.session.editTrack (a, [] (TrackData& t) { t.pan = 0.3f; t.gainDb = -4.0f; });
        rig.session.editTrack (b, [] (TrackData& t) { t.pan = -0.6f; });
        for (int i = 0; i < 10; ++i) rig.block (256);
        const auto start = rig.captured[0].size();
        juce::ignoreUnused (start);
        expect (rig.session.play (0).wasOk());
        rig.waitUntilPlaying();
        while (rig.engine.getPosition() < 50000) rig.block (256);

        const auto dest = rig.session.getAudioFolder().getChildFile ("mix.wav");
        expect (rig.session.makeExportJob (dest, 32) (nullptr).wasOk());
        const auto mix = rig.readFile ("mix.wav");
        expectEquals (mix.getNumSamples(), 50000);
        float worst = 0;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < mix.getNumSamples(); ++i)
                worst = juce::jmax (worst, std::abs (mix.getSample (ch, i) - rig.captured[ch][(size_t) (rig.rollClock + i)]));
        expectLessThan (worst, 1.0e-6f);

        expect (rig.session.makeExportJob (dest, 24) ([] (double) { return false; }).failed());
        expectEquals (rig.readFile ("mix.wav").getNumSamples(), 50000);      // a cancelled export leaves the old file
    }

    void testStopIsClickFree()
    {
        beginTest ("Stopping fades out instead of cutting off");
        Rig rig;
        rig.session.addTrack();
        juce::String error;
        auto take = RecordingTake::create (rig.session.getAudioFolder().getChildFile ("dc.wav"), 48000, 1, 32, error);
        const std::vector<float> ones (1024, 1.0f);
        for (int i = 0; i < 100; ++i) { take->push (i * 1024, ones.data(), ones.data(), 1024); take->drain(); }
        take->finish(); take->drain();
        auto d = rig.session.getData();
        d.sampleRate = 48000;
        d.tracks[0].clips.push_back ({ "dc.wav", 0, 0, 102400 });
        d.save (rig.session.getFile());
        rig.session.open (rig.session.getFile());
        expect (rig.session.play (0).wasOk());
        rig.waitUntilPlaying();
        for (int i = 0; i < 20; ++i) rig.block (256);
        const auto from = rig.captured[0].size() - 10;
        rig.stopAndSettle();
        rig.block (256);
        float worst = 0;
        for (auto i = from; i < rig.captured[0].size(); ++i)
            worst = juce::jmax (worst, std::abs (rig.captured[0][i] - rig.captured[0][i - 1]));
        expectLessThan (worst, 0.01f);
        expectEquals (rig.captured[0].back(), 0.0f);
    }

    void testSeekWhilePlaying()
    {
        beginTest ("Seeking backwards and forwards while playing resumes at the right sample");
        Rig rig;
        const auto id = rig.addTrackWithSignal (400000);
        rig.session.editTrack (id, [] (TrackData& t) { t.stereo = true; });
        for (int i = 0; i < 10; ++i) rig.block (256);
        expect (rig.session.play (0).wasOk());
        rig.waitUntilPlaying();

        for (int64 target : { 200000, 1000, 390000, 50000, 50000, 0 })
        {
            for (int i = 0; i < 20; ++i) rig.block (256);
            expect (rig.session.play (target).wasOk());
            rig.block (256);                                     // old position fades out here
            for (int i = 0; i < 5000 && ! (rig.engine.getState() == State::playing && rig.engine.getPosition() >= target + 2048
                                           && rig.engine.getPosition() < target + 9000); ++i)
            {
                rig.block (256);
                juce::Thread::sleep (rig.engine.getState() == State::playing ? 0 : 1);
            }
            const auto pos = rig.engine.getPosition();
            expectWithinAbsoluteError (rig.captured[0].back(), signalAt (pos - 1), 1.0e-6f);
        }
        expectEquals (rig.engine.getPlaybackDropoutFrames(), (int64) 0);
    }

    void testDeviceLossKeepsTake()
    {
        beginTest ("Losing the device mid-recording keeps the take");
        Rig rig;
        const auto id = rig.session.addTrack();
        rig.session.editTrack (id, [] (TrackData& t) { t.arm = true; });
        expect (rig.session.record (0).wasOk());
        rig.waitUntilPlaying();
        for (int i = 0; i < 101; ++i) rig.block (333);
        rig.device.stop();                                       // no Stop command, no tail
        for (int i = 0; i < 2000 && ! rig.session.poll(); ++i) juce::Thread::sleep (1);

        const auto& clips = rig.session.getTrack (id)->clips;
        expectEquals ((int) clips.size(), 1);
        if (! clips.empty())
            expectEquals (clips[0].length, rig.engine.getPosition());
        expect (! rig.engine.isDeviceRunning());
        expect (rig.engine.getState() == State::stopped);

        rig.device.start (&rig.engine);
        expect (rig.session.play (0).wasOk());
        rig.waitUntilPlaying();
    }

    void testRecordAndStopInOneBuffer()
    {
        beginTest ("Pressing stop within the same buffer as record doesn't leave the session stuck");
        Rig rig;
        const auto id = rig.session.addTrack();
        rig.session.editTrack (id, [] (TrackData& t) { t.arm = true; });
        expect (rig.session.record (0).wasOk());
        rig.stopAndSettle();                                     // no block has run since record()
        expect (! rig.session.isRecording());
        expect (rig.engine.getState() == State::stopped);
        expectEquals ((int) rig.session.getTrack (id)->clips.size(), 0);
    }

    void testRecordWhilePlaybackFadesOut()
    {
        beginTest ("A recording that starts while playback is still fading out keeps its take open");
        Rig rig;
        auto track = std::make_shared<TrackRuntime> (48000.0);
        rig.engine.setTracks ({ { track, nullptr } });
        rig.engine.play (0);
        rig.waitUntilPlaying();

        juce::String error;
        auto take = RecordingTake::create (rig.folder.getChildFile ("take.wav"), 48000.0, 1, 32, error);
        rig.engine.setTracks ({ { track, take } });
        rig.engine.play (96000, true);
        rig.block (256);
        rig.waitUntilPlaying();
        for (int i = 0; i < 40; ++i) rig.block (256);
        rig.engine.stop();
        for (int i = 0; i < 2000 && ! take->isClosed(); ++i) { rig.block (256); juce::Thread::sleep (1); }
        expect (take->isClosed());
        expectEquals (take->getStartPosition(), (int64) 96000);
        expectGreaterThan (take->getFramesWritten(), (int64) 10000);
    }

    void testRefusals()
    {
        beginTest ("Impossible requests explain themselves");
        Rig rig;
        expect (rig.session.record (0).getErrorMessage().containsIgnoreCase ("arm"));
        const auto id = rig.addTrackWithSignal (1000);
        rig.session.editTrack (id, [] (TrackData& t) { t.arm = true; });
        rig.device.stop();
        expect (rig.session.play (0).getErrorMessage().containsIgnoreCase ("device"));
        FakeDevice other (44100.0);
        other.start (&rig.engine);
        expect (rig.session.play (0).getErrorMessage().contains ("44100"));
        expect (rig.session.record (0).failed());
        other.stop();
    }

    void testManyTracks()
    {
        beginTest ("64 tracks play without dropouts, faster than real time");
        Rig rig;
        rig.addTrackWithSignal (480000);
        auto d = rig.session.getData();
        for (int i = 1; i < 64; ++i)
        {
            auto t = d.tracks[0];
            t.id = juce::Uuid().toString();
            d.tracks.push_back (t);
        }
        d.save (rig.session.getFile());
        rig.session.open (rig.session.getFile());
        expect (rig.session.play (0).wasOk());
        rig.waitUntilPlaying();

        juce::AudioBuffer<float> in (2, 256), out (2, 256);
        in.clear();
        double busy = 0, worst = 0;
        int blocks = 0;
        while (rig.engine.getPosition() < 400000)
        {
            while (! rig.engine.isDiskAhead (256)) juce::Thread::sleep (1);
            const auto t = juce::Time::getMillisecondCounterHiRes();
            rig.device.process (in, out);
            const auto ms = juce::Time::getMillisecondCounterHiRes() - t;
            busy += ms;
            worst = juce::jmax (worst, ms);
            ++blocks;
        }
        const double budget = 256.0 / 48.0;
        logMessage ("  64 tracks, 256 samples at 48 kHz: average " + juce::String (100.0 * busy / blocks / budget, 2)
                    + "% of the time available, worst " + juce::String (100.0 * worst / budget, 1) + "%");
        expectEquals (rig.engine.getPlaybackDropoutFrames(), (int64) 0);
        expectLessThan (busy / blocks, budget * 0.5);
    }

    void testNoAllocationsOnAudioThread()
    {
        beginTest ("No memory allocation in any audio callback so far");
        {
            const juce::ScopedValueSetter<bool> guard (insideCallback, true);
            static int* volatile sink;     // prove the detector works; volatile stops the pair being optimised away
            sink = new int (1);
            delete sink;
        }
        const int canaries = callbackAllocations.exchange (0);
       #if SF_WRAP_MALLOC
        expectEquals (canaries, 4);      // new (which mallocs) and delete (which frees), and nothing else
       #else
        expectEquals (canaries, 2);
       #endif
    }
};
static EngineTests engineTests;

//==============================================================================
/** A device type whose devices can be unplugged, with a real callback thread. */
class PluggableType final : public juce::AudioIODeviceType
{
public:
    PluggableType() : AudioIODeviceType ("Pluggable") {}

    struct Device final : FakeDevice, juce::Thread
    {
        Device (PluggableType& t, juce::String n) : Thread ("fake audio"), type (t), deviceName (n) { name = n; typeName = "Pluggable"; }
        ~Device() override { close(); }

        void start (juce::AudioIODeviceCallback* c) override
        {
            stop();
            allowWarmUp = true;
            warmedUp = false;
            FakeDevice::start (c);
            if (c != nullptr) startThread();
        }
        void stop() override                 { stopThread (2000); FakeDevice::stop(); }
        void run() override
        {
            juce::AudioBuffer<float> in (2, 256), out (2, 256);
            in.clear();
            while (! threadShouldExit())
            {
                if (type.plugged.load() || deviceName == "Built-in")
                    process (in, out);
                wait (2);
            }
        }
        PluggableType& type;
        const juce::String deviceName;
    };

    void scanForDevices() override {}
    juce::StringArray getDeviceNames (bool) const override
    {
        juce::StringArray s { "Built-in" };
        if (plugged.load()) s.add ("Interface");
        return s;
    }
    int getDefaultDeviceIndex (bool) const override { return 0; }
    int getIndexOfDevice (juce::AudioIODevice* d, bool in) const override { return d != nullptr ? getDeviceNames (in).indexOf (d->getName()) : -1; }
    bool hasSeparateInputsAndOutputs() const override { return false; }
    juce::AudioIODevice* createDevice (const juce::String& out, const juce::String& in) override
    {
        const auto n = out.isNotEmpty() ? out : in;
        return getDeviceNames (false).contains (n) ? new Device (*this, n) : nullptr;
    }

    std::atomic<bool> plugged { true };
};

class RecoveryTests final : public juce::UnitTest
{
public:
    RecoveryTests() : UnitTest ("Milestone 1 recovery", "Recovery") {}

    void runTest() override
    {
        testUnsavedWork();
        testBackups();
        testUnplugAndReplug();
        testCrashRecovery();
        testThreadedStress();
    }

private:
    static void pollFor (DeviceController& d, SessionController& s, int ms, std::function<bool()> done)
    {
        for (int t = 0; t < ms && ! done(); t += 20)
        {
            juce::Thread::sleep (20);
            d.poll();
            s.poll();
        }
    }

    void testUnplugAndReplug()
    {
        beginTest ("Unplugging mid-recording saves the take, falls back, then returns to the interface");
        const auto folder = juce::File::createTempFile ("sf");
        AudioEngine engine;
        SessionController session (engine);
        DeviceController devices (engine);
        auto* type = new PluggableType();
        auto& manager = devices.getManager();
        manager.addAudioDeviceType (std::unique_ptr<juce::AudioIODeviceType> (type));
        manager.setCurrentAudioDeviceType ("Pluggable", true);

        const auto xml = juce::parseXML ("<DEVICESETUP deviceType=\"Pluggable\" audioOutputDeviceName=\"Interface\""
                                         " audioInputDeviceName=\"Interface\" audioDeviceRate=\"48000\"/>");
        expectEquals (devices.open (xml.get()), juce::String());
        expectEquals (manager.getCurrentAudioDevice()->getName(), juce::String ("Interface"));

        session.createNew (folder.getChildFile ("Unplug.sforge"));
        const auto id = session.addTrack();
        session.editTrack (id, [] (TrackData& t) { t.arm = true; });
        expect (session.record (0).wasOk());
        pollFor (devices, session, 3000, [&] { return engine.getPosition() > 20000; });
        expect (engine.getPosition() > 20000);

        type->plugged = false;
        pollFor (devices, session, 6000, [&] { return devices.getStatus() == DeviceController::Status::fallback && ! session.isRecording(); });
        expect (devices.getStatus() == DeviceController::Status::fallback);
        expectEquals (manager.getCurrentAudioDevice()->getName(), juce::String ("Built-in"));
        expectEquals ((int) session.getTrack (id)->clips.size(), 1);

        type->plugged = true;
        pollFor (devices, session, 6000, [&] { return devices.getStatus() == DeviceController::Status::running; });
        expectEquals (manager.getCurrentAudioDevice()->getName(), juce::String ("Interface"));
        expect (session.play (0).wasOk());
        pollFor (devices, session, 3000, [&] { return engine.getState() == State::playing; });
        expect (engine.getState() == State::playing);
        folder.deleteRecursively();
    }

    void testCrashRecovery()
    {
        beginTest ("A take survives the process being killed while recording");
        const auto folder = juce::File::createTempFile ("sf");
        const auto file = folder.getChildFile ("Crash.sforge");

        juce::ChildProcess child;
        expect (child.start (juce::StringArray { juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName(),
                                                 "--crash-while-recording", file.getFullPathName() }));
        child.waitForProcessToFinish (30000);
        expect (file.getSiblingFile (".recording.json").existsAsFile());

        Rig rig;
        expect (rig.session.open (file).wasOk());
        expectEquals (rig.session.getNumRecoveredTakes(), 1);
        const auto& clips = rig.session.getData().tracks.at (0).clips;
        expectEquals ((int) clips.size(), 1);
        if (! clips.empty())
        {
            logMessage ("  recovered " + juce::String ((double) clips[0].length / 48000.0, 2) + " s of audio");
            expectGreaterThan (clips[0].length, (int64) 48000);
            const auto audio = rig.readFile (clips[0].file);
            const auto first = audio.getSample (0, 0);
            int64 offset = 0;
            while (offset < 1000000 && ! juce::exactlyEqual (signalAt (offset), first)) ++offset;
            int wrong = 0;
            for (int i = 0; i < audio.getNumSamples(); ++i)
                wrong += ! juce::exactlyEqual (audio.getSample (0, i), signalAt (offset + i));
            expectEquals (wrong, 0);
        }
        expect (! file.getSiblingFile (".recording.json").existsAsFile());
        expect (rig.session.open (file).wasOk());
        expectEquals (rig.session.getNumRecoveredTakes(), 0);       // recovered once, not twice
        folder.deleteRecursively();
    }

    void testThreadedStress()
    {
        beginTest ("Random edits, seeks and recordings against a live audio thread");
        const auto folder = juce::File::createTempFile ("sf");
        AudioEngine engine;
        SessionController session (engine);
        PluggableType type;
        PluggableType::Device device (type, "Built-in");
        device.open ({}, {}, 48000.0, 256);
        device.start (&engine);
        session.createNew (folder.getChildFile ("Stress.sforge"));
        juce::Random random (42);
        int recordings = 0;

        for (int step = 0; step < 600; ++step)
        {
            const auto& tracks = session.getData().tracks;
            const auto any = tracks.empty() ? juce::String() : tracks[(size_t) random.nextInt ((int) tracks.size())].id;
            switch (random.nextInt (14))
            {
                case 0: if (tracks.size() < 8) session.addTrack(); break;
                case 1: if (tracks.size() > 4) session.removeTrack (any); break;
                case 2: session.editTrack (any, [&] (TrackData& t) { t.pan = random.nextFloat() * 2 - 1; t.gainDb = random.nextFloat() * -40; }); break;
                case 3: session.editTrack (any, [&] (TrackData& t) { t.arm = true; t.stereo = random.nextBool(); }); break;
                case 4: session.editTrack (any, [&] (TrackData& t) { t.monitor = random.nextBool(); t.solo = random.nextBool(); }); break;
                case 5: session.play (random.nextInt (100000)); break;
                case 6: session.stop(); break;
                case 7: recordings += session.record (random.nextInt (100000)).wasOk(); break;
                case 8: session.edit ("Edit", [&] (SessionData& d) { edit::Selection sel; edit::split (d, sel, random.nextInt (100000)); if (random.nextBool()) edit::remove (d, sel); }); if (random.nextInt (4) == 0) session.undo(); break;
                case 9: if (tracks.size() < 12) random.nextBool() ? session.addBus() : session.addVca(); break;
                case 10: for (auto& t : tracks) if (t.isBus && random.nextBool()) { session.setOutput (any, t.id); break; } break;
                case 11: for (auto& t : tracks) if (t.isBus && random.nextBool()) { session.addSend (any, t.id); break; } break;
                case 12: for (auto& t : tracks) if (t.isVca) { session.editTrack (any, [id = t.id] (TrackData& d) { if (! d.isVca) d.vca = id; }); break; } break;
                case 13:
                    session.editTrack (any, [] (TrackData& t) { t.writeAutomation = true; });
                    session.beginTouch (any, "gain");
                    for (int i = 0; i < 4; ++i) { session.setControl (any, "gain", random.nextFloat() * -20.0f); juce::Thread::sleep (2); }
                    session.endTouch (any, "gain");
                    break;
                default: break;
            }
            session.poll();
            juce::Thread::sleep (random.nextInt (6));
        }

        session.stop();
        for (int i = 0; i < 3000 && (session.isRecording() || engine.getState() != State::stopped); ++i)
        {
            session.poll();
            juce::Thread::sleep (1);
        }
        logMessage ("  " + juce::String (recordings) + " recordings made during the run");
        expect (recordings > 3);
        expect (! session.isRecording());
        expect (engine.getState() == State::stopped);
        device.close();
        folder.deleteRecursively();
    }

    void testUnsavedWork()
    {
        beginTest ("Unsaved changes survive a crash, and only unsaved ones are offered back");
        const auto folder = juce::File::createTempFile ("sf-unsaved");
        const auto file = folder.getChildFile ("Song.sforge");
        juce::String id;
        {
            Rig rig;
            auto& s = rig.session;
            s.createNew (file);
            expect (! s.needsAutosave() && s.autosave().wasOk());
            expect (! SessionController::hasUnsavedWork (file));

            id = s.addTrack ("Riff");
            expect (s.needsAutosave() && s.autosave().wasOk());
            expect (! s.needsAutosave() && s.isDirty());                 // still unsaved, but safe
            expect (! file.existsAsFile() && SessionController::hasUnsavedWork (file));
        }
        {
            Rig rig;                                                     // after a crash, a session that was never saved
            auto& s = rig.session;
            expect (s.openUnsavedWork (file).wasOk());
            expect (s.getTrack (id) != nullptr && s.isDirty() && s.getFile() == file);
            expect (SessionController::hasUnsavedWork (file));           // a second crash loses nothing either
            expect (s.save().wasOk());
            expect (! SessionController::hasUnsavedWork (file) && ! s.isDirty());

            s.editTrack (id, [] (TrackData& t) { t.name = "Louder riff"; });
            expect (s.autosave().wasOk() && SessionController::hasUnsavedWork (file));
        }
        {
            Rig rig;                                                     // the last save is untouched
            auto& s = rig.session;
            expect (s.open (file).wasOk());
            expectEquals (s.getTrack (id)->name, juce::String ("Riff"));
            expect (s.openUnsavedWork (file).wasOk());
            expectEquals (s.getTrack (id)->name, juce::String ("Louder riff"));

            // Deciding against it still leaves a copy among the backups
            expect (s.open (file).wasOk());
            SessionController::discardUnsavedWork (file);
            expect (! SessionController::hasUnsavedWork (file));
            const auto backups = s.getBackups();
            expectEquals ((int) backups.size(), 1);
            if (! backups.empty())
            {
                expect (s.openBackup (backups.front()).wasOk());
                expectEquals (s.getTrack (id)->name, juce::String ("Louder riff"));
                expect (s.isDirty() && s.getFile() == file);
            }

            // A damaged autosave is refused and leaves what is open alone
            file.getSiblingFile (".Song.autosave").replaceWithText ("{ \"half a fi");
            expect (s.openUnsavedWork (file).failed());
            expectEquals (s.getTrack (id)->name, juce::String ("Louder riff"));
        }
        const auto never = folder.getChildFile ("Never").getChildFile ("Never.sforge");
        {
            Rig rig;
            rig.session.createNew (never);
            rig.session.addTrack();
            expect (rig.session.autosave().wasOk());
            SessionController::discardUnsavedWork (never);
            expect (! never.getParentDirectory().exists());              // no litter
        }
        folder.deleteRecursively();
    }

    void testBackups()
    {
        beginTest ("Saving keeps earlier versions, spaced out and limited in number");
        const auto folder = juce::File::createTempFile ("sf-backups");
        const auto file = folder.getChildFile ("Song.sforge"), other = folder.getChildFile ("Song 2.sforge");
        Rig rig;
        auto& s = rig.session;
        s.createNew (other);
        s.addTrack();
        expect (s.save().wasOk() && s.save().wasOk());                   // makes a backup that isn't Song's

        s.createNew (file);
        const auto id = s.addTrack ("Take 0");
        expect (s.save().wasOk());
        expect (s.getBackups().empty());
        const auto now = juce::Time::getCurrentTime();
        for (int i = 1; i <= 40; ++i)
        {
            // As if each save were ten minutes after the last
            file.setLastModificationTime (now - juce::RelativeTime::minutes (10 * (41 - i)));
            s.editTrack (id, [i] (TrackData& t) { t.name = "Take " + juce::String (i); });
            expect (s.save().wasOk());
        }
        auto backups = s.getBackups();
        expectEquals ((int) backups.size(), SessionController::maxBackups);
        const auto before = backups.size();
        for (int i = 0; i < 3; ++i) expect (s.save().wasOk());           // straight after each other
        expect (s.getBackups().size() <= before && s.getBackups().front() != file);

        expect (s.openBackup (backups[1]).wasOk());
        expectEquals (s.getTrack (id)->name, juce::String ("Take 38"));
        SessionData saved;
        expect (SessionData::load (file, saved).wasOk());
        expectEquals (saved.tracks[0].name, juce::String ("Take 40"));   // unchanged until saved
        expect (s.getBackups().size() >= before);
        folder.deleteRecursively();
    }
};
static RecoveryTests recoveryTests;

//==============================================================================
static int crashWhileRecording (const juce::File& file)
{
    static Rig rig;
    rig.session.createNew (file);
    const auto id = rig.session.addTrack ("Crash");
    rig.session.editTrack (id, [] (TrackData& t) { t.arm = true; });
    if (rig.session.record (0).failed()) return 1;
    rig.waitUntilPlaying();
    const auto start = juce::Time::getMillisecondCounter();
    // Long enough for the file to have been made safe at least once, however slow this machine is
    while (juce::Time::getMillisecondCounter() - start < 2600 || rig.clock < 150000)
    {
        rig.block (480);
        juce::Thread::sleep (8);
    }
    std::_Exit (3);      // no destructors, no flushing: as abrupt as a crash
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const juce::StringArray args (argv + 1, argc - 1);

    PluginHost::runScannerIfRequested (args);

    if (args[0] == "--crash-while-recording")
        return crashWhileRecording (juce::File (args[1]));

    WorkerPool::probe = [] (bool working) { insideCallback = working; };

    struct Runner final : juce::UnitTestRunner
    {
        void logMessage (const juce::String& m) override { std::cout << m << std::endl; }
    } runner;
    runner.setAssertOnFailure (false);
    const auto only = juce::SystemStats::getEnvironmentVariable ("SF_TEST_CATEGORY", {});     // Engine, Recovery, Plugins, Editing, Instruments, Mixer or Mastering
    const auto seed = args.isEmpty() ? (juce::int64) 0x5f0e : args[0].getLargeIntValue();
    only.isEmpty() ? runner.runAllTests (seed) : runner.runTestsInCategory (only, seed);

    int failures = 0, passes = 0;
    for (int i = 0; i < runner.getNumResults(); ++i)
    {
        failures += runner.getResult (i)->failures;
        passes += runner.getResult (i)->passes;
    }

    const int allocations = callbackAllocations.load();
    std::cout << "Allocations inside audio callbacks: " << allocations << std::endl
              << passes << " checks passed, " << failures << " failed" << std::endl;
    return failures + allocations > 0 ? 1 : 0;
}
