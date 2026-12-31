/*  Plugin hosting tests. They scan and run real VST3 files: two built alongside the tests, plus whatever effects
    are installed on the machine if SF_TEST_INSTALLED_PLUGINS is set. */
#include "TestRig.h"

class PluginTests final : public juce::UnitTest
{
public:
    PluginTests() : UnitTest ("Plugins", "Plugins") {}

    void runTest() override
    {
        folder = juce::File::createTempFile ("sf-plugins");
        const auto plugins = folder.getChildFile ("VST3");
        for (juce::String path : { SF_TestDelay_PATH, SF_TestCrash_PATH })
        {
            const juce::File f (path);
            const auto dest = plugins.getChildFile (f.getFileName());
            f.isDirectory() ? f.copyDirectoryTo (dest) : f.copyFileTo (dest);
        }

        testScanning (plugins);
        if (delay.name.isNotEmpty())
        {
            testDelayCompensation();
            testRecordingIsClean();
            testBypass();
            testLiveInput();
            testSaveReopenAndExport();
            testEditing();
            testSidechain();
        }
        testMissingPlugin();
        if (juce::SystemStats::getEnvironmentVariable ("SF_TEST_INSTALLED_PLUGINS", {}).isNotEmpty())
            testInstalledPlugins();

        folder.deleteRecursively();
    }

private:
    juce::File folder;
    juce::PluginDescription delay;

    static void scanAndWait (PluginHost& host, bool everything)
    {
        host.startScan (everything);
        while (host.isScanning()) juce::Thread::sleep (10);
    }

    juce::File settings() const { return folder.getChildFile ("settings"); }

    void testScanning (const juce::File& plugins)
    {
        beginTest ("Scanning finds a VST3, and survives one that crashes");
        {
            logMessage ("  scan: starting");
            PluginHost host (settings());
            host.setExtraFolders ({ plugins.getFullPathName() });
            scanAndWait (host, false);
            logMessage ("  scan: finished, checking the list");
            for (auto& d : host.getEffects())
                if (d.name == "SFTestDelay")
                    delay = d;
            expectEquals (delay.name, juce::String ("SFTestDelay"));
            bool failed = false;
            for (auto& f : host.getFailed())
                failed = failed || f.contains ("TestCrash");
            expect (failed);
            host.setFavourite (delay, true);
            logMessage ("  scan: trying the failed one again");
            host.retryFailed();               // also saves the list
            while (host.isScanning()) juce::Thread::sleep (10);
            host.setFavourite (delay, true);
        }

        beginTest ("The plugin list is remembered, and a plugin that crashed on loading is switched off");
        settings().getChildFile (".loading-plugin").replaceWithText (delay.fileOrIdentifier);
        {
            PluginHost host (settings());
            expect (host.isFavourite (delay));
            expect (! host.getEffects().empty());
            juce::String error;
            expect (host.load (delay, 48000.0, error) == nullptr);
            expect (error.contains ("crashed"));
            host.retryFailed();
            while (host.isScanning()) juce::Thread::sleep (10);
            error.clear();
            expect (host.load (delay, 48000.0, error) != nullptr);
            expectEquals (error, juce::String());
            host.setFavourite (delay, true);
        }
    }

    static int64 firstSound (const std::vector<float>& v)
    {
        for (size_t i = 0; i < v.size(); ++i)
            if (std::abs (v[i]) > 1.0e-6f)
                return (int64) i;
        return -1;
    }

    void playFor (Rig& rig, int64 position, int frames, int n = 256)
    {
        for (auto& c : rig.captured) c.clear();
        rig.clock = 0;
        expect (rig.session.play (position).wasOk());
        rig.waitUntilPlaying (n);
        while (rig.engine.getPosition() < position + frames) rig.block (n);
    }

    void testDelayCompensation()
    {
        beginTest ("Tracks stay lined up to the sample when plugins add latency, and the first note isn't lost");
        PluginHost host (settings());
        for (int n : { 64, 333, 1024 })
        {
            Rig rig (48000.0, 2, 0, 0, &host);
            const auto a = rig.addTrackWithSignal (90000, 0);
            const auto b = rig.addTrackWithSignal (90000, 1);
            for (auto& id : { a, b }) rig.session.editTrack (id, [] (TrackData& t) { t.stereo = true; });
            expect (rig.session.addPlugin (b, delay).wasOk());
            expect (rig.session.addPlugin (b, delay).wasOk());       // 1000 samples in all
            expectEquals (rig.session.getSlot (b, 0)->getLatency(), 500);
            for (int i = 0; i < 20; ++i) rig.block (256);

            for (int64 from : { 0, 30000 })
            {
                playFor (rig, from, 40000, n);
                const auto start = firstSound (rig.captured[0]) - (from > 0 ? 1 : 0);
                expect (start >= 0);
                int wrong = 0;
                for (int64 i = from > 0 ? 256 : 0; i < 38000; ++i)
                    wrong += std::abs (rig.captured[0][(size_t) (start + i)] - (signalAt (from + i, 0) + signalAt (from + i, 1))) > 2.0e-6f;
                expectEquals (wrong, 0);
                rig.stopAndSettle();
                for (int i = 0; i < 10; ++i) rig.block (256);        // let the plugins empty
            }
            expectEquals (rig.engine.getPlaybackDropoutFrames(), (int64) 0);
        }
    }

    void testSidechain()
    {
        beginTest ("A sidechain reaches the right plugin, lined up to the sample, whatever the faders do");
        PluginHost host (settings());
        for (int n : { 100, 1024 })
        {
            Rig rig (48000.0, 2, 0, 0, &host);
            const auto b = rig.addTrackWithSignal (60000, 1), a = rig.addTrackWithSignal (60000, 0);      // the source comes later in the list
            for (auto& id : { a, b }) rig.session.editTrack (id, [] (TrackData& t) { t.stereo = true; });
            for (int i = 0; i < 3; ++i) expect (rig.session.addPlugin (b, delay).wasOk());
            expect (rig.session.getSlot (b, 1)->canSidechain() && ! rig.session.getSlot (b, 1)->hasSidechain());
            rig.session.getSlot (b, 1)->setParameter (0, 1.0f);
            expect (rig.session.setSidechain (b, 1, a).wasOk());                                          // 500 samples in
            expect (rig.session.getSlot (b, 1)->hasSidechain() && ! rig.session.getSlot (b, 0)->hasSidechain());

            const auto check = [&] (double ofA, const juce::String& what)
            {
                for (int i = 0; i < 40; ++i) rig.block (256);
                playFor (rig, 0, 30000, n);
                const auto origin = rig.clock - rig.engine.getPosition();
                int wrong = 0;
                for (int64 i = 2000; i < 28000; ++i)
                    wrong += std::abs (rig.captured[0][(size_t) (origin + i)] - ((float) ofA * signalAt (i, 0) + signalAt (i, 1))) > 3.0e-6f;
                expectEquals (wrong, 0, what);
                rig.stopAndSettle();
            };
            check (2.0, "with both heard");
            rig.session.editTrack (a, [] (TrackData& t) { t.mute = true; });
            check (1.0, "source muted");
            rig.session.editTrack (a, [] (TrackData& t) { t.mute = false; });
            rig.session.editTrack (b, [] (TrackData& t) { t.solo = true; });
            check (1.0, "listener soloed");
            rig.session.editTrack (b, [] (TrackData& t) { t.solo = false; });

            const auto dest = rig.session.getAudioFolder().getChildFile ("mix.wav");
            expect (rig.session.makeExportJob (dest, 32) (nullptr).wasOk());
            const auto mix = rig.readFile ("mix.wav");
            int wrong = 0;
            for (int i = 0; i < 60000; ++i) wrong += std::abs (mix.getSample (0, i) - (2.0f * signalAt (i, 0) + signalAt (i, 1))) > 3.0e-6f;
            expectEquals (wrong, 0, "export");

            // Circles are refused, in either direction
            expect (rig.session.addPlugin (a, delay).wasOk());
            expect (rig.session.setSidechain (a, 0, b).failed());
            expect (rig.session.setSidechain (b, 0, b).failed());

            const auto file = rig.session.getFile();
            expect (rig.session.save().wasOk() && rig.session.open (file).wasOk());
            expectEquals (rig.session.getTrack (b)->inserts[1].sidechain, a);
            expect (rig.session.getSlot (b, 1)->hasSidechain());

            expect (rig.session.setSidechain (b, 1, {}).wasOk());
            expect (! rig.session.getSlot (b, 1)->hasSidechain());
            rig.session.undo();
            expect (rig.session.getSlot (b, 1)->hasSidechain());
            rig.session.removeTrack (a);                             // what it listened to has gone
            expect (rig.session.getTrack (b)->inserts[1].sidechain.isEmpty() && ! rig.session.getSlot (b, 1)->hasSidechain());
            rig.session.undo();
            expect (rig.session.getSlot (b, 1)->hasSidechain());
            // And the master can listen too
            expect (rig.session.addPlugin ("master", delay).wasOk() && rig.session.setSidechain ("master", 0, b).wasOk());
        }
    }

    void testRecordingIsClean()
    {
        beginTest ("Recording through a plugin stores the clean input, in the right place");
        PluginHost host (settings());
        Rig rig (48000.0, 1, 0, 0, &host);
        const auto id = rig.session.addTrack();
        expect (rig.session.addPlugin (id, delay).wasOk());
        rig.session.editTrack (id, [] (TrackData& t) { t.arm = t.monitor = true; });
        expect (rig.session.record (48000).wasOk());
        rig.waitUntilPlaying();
        for (int i = 0; i < 60; ++i) rig.block (256);
        rig.stopAndSettle();

        const auto clip = rig.session.getTrack (id)->clips.at (0);
        expectEquals (clip.start, (int64) 48000);
        expectEquals (clip.start + clip.length, rig.engine.getPosition());
        const auto audio = rig.readFile (clip.file);
        int64 offset = 0;
        while (offset < 200000 && ! juce::exactlyEqual (signalAt (offset), audio.getSample (0, 0))) ++offset;
        int wrong = 0;
        for (int i = 0; i < audio.getNumSamples(); ++i)
            wrong += ! juce::exactlyEqual (audio.getSample (0, i), signalAt (offset + i));
        expectEquals (wrong, 0);
    }

    void testLiveInput()
    {
        beginTest ("Live input is heard through the plugin, and isn't delayed by plugins on other tracks");
        PluginHost host (settings());
        Rig rig (48000.0, 2, 0, 0, &host);
        const auto live = rig.session.addTrack();
        const auto other = rig.session.addTrack();
        rig.session.editTrack (live, [] (TrackData& t) { t.monitor = t.stereo = true; });
        expect (rig.session.addPlugin (other, delay).wasOk());
        for (int i = 0; i < 20; ++i) rig.block (256);
        expectWithinAbsoluteError (rig.captured[0].back(), signalAt (rig.clock - 1), 1.0e-6f);

        expect (rig.session.addPlugin (live, delay).wasOk());
        for (int i = 0; i < 20; ++i) rig.block (256);
        expectWithinAbsoluteError (rig.captured[0].back(), signalAt (rig.clock - 1 - 500), 1.0e-6f);
    }

    void testBypass()
    {
        beginTest ("Bypassing keeps the timing");
        PluginHost host (settings());
        Rig rig (48000.0, 2, 0, 0, &host);
        const auto id = rig.addTrackWithSignal (90000);
        rig.session.editTrack (id, [] (TrackData& t) { t.stereo = true; });
        expect (rig.session.addPlugin (id, delay).wasOk());
        rig.session.getSlot (id, 0)->getPlugin().getParameters()[0]->setValue (0.25f);
        rig.session.setPluginBypassed (id, 0, true);
        for (int i = 0; i < 20; ++i) rig.block (256);
        playFor (rig, 0, 20000);
        rig.session.setPluginBypassed (id, 0, false);
        const auto changedAt = (int64) rig.captured[0].size();
        while (rig.engine.getPosition() < 40000) rig.block (256);
        const auto start = firstSound (rig.captured[0]);
        expectWithinAbsoluteError (rig.captured[0][(size_t) (start + 15000)], signalAt (15000), 1.0e-6f);
        const auto later = changedAt - start + 5000;
        expectWithinAbsoluteError (rig.captured[0][(size_t) (start + later)], 0.25f * signalAt (later), 1.0e-4f);
    }

    void testSaveReopenAndExport()
    {
        beginTest ("Plugin settings survive saving and reopening, and the export matches playback");
        PluginHost host (settings());
        Rig rig (48000.0, 2, 0, 0, &host);
        const auto a = rig.addTrackWithSignal (50000, 0);
        const auto b = rig.addTrackWithSignal (50000, 1);
        expect (rig.session.addPlugin (b, delay).wasOk());
        rig.session.getSlot (b, 0)->getPlugin().getParameters()[0]->setValue (0.5f);
        rig.session.setPluginBypassed (b, 0, false);
        expect (rig.session.save().wasOk());

        expect (rig.session.open (rig.session.getFile()).wasOk());
        expect (rig.session.getPluginProblems().isEmpty());
        const auto slot = rig.session.getSlot (b, 0);
        expect (slot != nullptr);
        if (slot == nullptr) return;
        expectWithinAbsoluteError (slot->getPlugin().getParameters()[0]->getValue(), 0.5f, 1.0e-5f);

        for (int i = 0; i < 20; ++i) rig.block (256);
        playFor (rig, 0, 48000);
        const auto dest = rig.session.getAudioFolder().getChildFile ("mix.wav");
        expect (rig.session.makeExportJob (dest, 32) (nullptr).wasOk());
        const auto mix = rig.readFile ("mix.wav");
        expectEquals (mix.getNumSamples(), 50000);
        const auto start = firstSound (rig.captured[0]);
        float worst = 0;
        for (int i = 0; i < 46000; ++i)
            worst = juce::jmax (worst, std::abs (mix.getSample (0, i) - rig.captured[0][(size_t) (start + i)]));
        expectLessThan (worst, 2.0e-5f);
        juce::ignoreUnused (a);
    }

    void testEditing()
    {
        beginTest ("Plugins can be added, moved and removed while playing");
        PluginHost host (settings());
        Rig rig (48000.0, 2, 0, 0, &host);
        const auto id = rig.addTrackWithSignal (480000);
        rig.session.play (0);
        rig.waitUntilPlaying();
        for (int step = 0; step < 24; ++step)
        {
            const auto count = (int) rig.session.getTrack (id)->inserts.size();
            if (step % 4 == 3 && count > 0) rig.session.removePlugin (id, 0);
            else if (step % 4 == 2)         rig.session.movePlugin (id, 0, count - 1);
            else                            rig.session.addPlugin (id, delay);
            for (int i = 0; i < 10; ++i) { rig.block (256); rig.session.poll(); }
        }
        expectEquals ((int) rig.session.getTrack (id)->inserts.size(), 6);
        expect (rig.engine.getState() != State::stopped);

        rig.stopAndSettle();
        while (rig.session.addPlugin (id, delay).wasOk()) {}
        expectEquals ((int) rig.session.getTrack (id)->inserts.size(), SessionController::maxInserts);
        rig.session.removeTrack (id);
        for (int i = 0; i < 20; ++i) { rig.block (256); rig.session.poll(); }
    }

    void testMissingPlugin()
    {
        beginTest ("A missing plugin is reported, and its settings are kept for next time");
        PluginHost host (settings());
        Rig rig (48000.0, 2, 0, 0, &host);
        rig.session.addTrack();
        auto d = rig.session.getData();
        auto gone = delay;
        gone.name = "Gone";
        gone.fileOrIdentifier = "/nowhere/Gone.vst3";
        d.tracks[0].inserts.push_back ({ "Gone", gone.createXml()->toString(), "c2V0dGluZ3M=", true });
        d.save (rig.session.getFile());
        expect (rig.session.open (rig.session.getFile()).wasOk());
        expectEquals (rig.session.getPluginProblems().size(), 1);
        expect (rig.session.getSlot (d.tracks[0].id, 0) == nullptr);
        expect (rig.session.save().wasOk());
        SessionData again;
        SessionData::load (rig.session.getFile(), again);
        expectEquals (again.tracks[0].inserts.at (0).state, juce::String ("c2V0dGluZ3M="));
        expect (again.tracks[0].inserts[0].bypassed);
    }

    void testInstalledPlugins()
    {
        beginTest ("Every installed effect loads, passes audio, and keeps its settings");
        PluginHost host (folder.getChildFile ("installed"));
        scanAndWait (host, false);
        const int ours = callbackAllocations.load();        // what other companies' plugins do isn't counted against us
        const juce::ScopeGuard restore { [ours] { callbackAllocations.store (ours); } };
        for (auto& f : host.getFailed()) logMessage ("  failed to scan: " + f);

        for (auto& d : host.getEffects())
        {
            Rig rig (48000.0, 2, 0, 0, &host);
            rig.inputFor = [] (int, int64 n) { return 0.25f * std::sin ((float) n * 0.0576f); };
            const auto id = rig.session.addTrack();
            rig.session.editTrack (id, [] (TrackData& t) { t.monitor = true; });
            const auto r = rig.session.addPlugin (id, d);
            if (r.failed()) { expect (false, d.name + ": " + r.getErrorMessage()); continue; }

            const auto start = juce::Time::getMillisecondCounterHiRes();
            for (int i = 0; i < 400; ++i) rig.block (256);
            const auto load = (juce::Time::getMillisecondCounterHiRes() - start) / (400 * 256 / 48.0);
            float peak = 0;
            for (auto i = rig.captured[0].size() / 2; i < rig.captured[0].size(); ++i)
                peak = juce::jmax (peak, std::abs (rig.captured[0][i]));
            expect (rig.session.save().wasOk() && rig.session.open (rig.session.getFile()).wasOk());
            expect (rig.session.getSlot (id, 0) != nullptr, d.name + " didn't reopen");
            logMessage ("  " + d.manufacturerName + " " + d.name + ": peak " + juce::String (peak, 3) + ", latency "
                        + juce::String (rig.session.getSlot (id, 0)->getLatency()) + ", CPU " + juce::String (100.0 * load, 1) + "%");
            expect (std::isfinite (peak));
        }
    }
};
static PluginTests pluginTests;
