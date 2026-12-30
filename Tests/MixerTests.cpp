/*  Buses, sends, solo, VCAs, delay compensation, automation and the built-in effects. */
#include "TestRig.h"
#include "../Source/Mixer/BuiltInEffects.h"

class MixerTests final : public juce::UnitTest
{
public:
    MixerTests() : UnitTest ("Mixer", "Mixer") {}

    void runTest() override
    {
        testRouting();
        testSends();
        testSolo();
        testVca();
        testAlignment();
        testCurves();
        testAutomation();
        testPluginAutomation();
        testWriting();
        testDocument();
    }

private:
    juce::File folder = juce::File::createTempFile ("sf-mixer");

    /** Stereo tracks at a level where nothing touches a limiter. */
    static juce::String addSignal (Rig& rig, int length, int channel, float db = -20.0f)
    {
        const auto id = rig.addTrackWithSignal (length, channel);
        rig.session.editTrack (id, [db] (TrackData& t) { t.stereo = true; t.gainDb = db; });
        return id;
    }

    /** Plays, and returns the left output with index 0 at `from`. Stops afterwards. */
    std::vector<float> listen (Rig& rig, int64 from, int frames, int n = 256, int channel = 0)
    {
        for (int i = 0; i < 40; ++i) rig.block (256);          // let smoothing settle and plugins empty
        for (auto& c : rig.captured) c.clear();
        rig.clock = 0;
        expect (rig.session.play (from).wasOk());
        rig.waitUntilPlaying (n);
        const auto lead = rig.engine.getLeadIn();
        // The block in which playback began contains the end of the lead-in; find the timeline from the position.
        const auto origin = rig.clock - (rig.engine.getPosition() - from);
        juce::ignoreUnused (lead);
        while (rig.engine.getPosition() < from + frames + n) rig.block (n);
        const auto& c = rig.captured[channel];
        std::vector<float> out (c.begin() + (std::ptrdiff_t) origin, c.begin() + (std::ptrdiff_t) origin + frames);
        rig.stopAndSettle();
        return out;
    }

    /** Counts samples that differ from what is expected at each timeline position. */
    void check (const std::vector<float>& heard, int64 from, const std::function<double (int64)>& expected, const juce::String& what, float tolerance = 3.0e-6f)
    {
        int wrong = 0;
        float worst = 0.0f;
        for (size_t i = from > 0 ? 300 : 0; i < heard.size(); ++i)
        {
            const float error = std::abs (heard[i] - (float) expected (from + (int64) i));
            worst = juce::jmax (worst, error);
            wrong += error > tolerance;
        }
        expect (wrong == 0, what + ": " + juce::String (wrong) + " samples wrong, by up to " + juce::String (worst));
    }

    static constexpr double q = 0.1;            // -20 dB

    void testRouting()
    {
        beginTest ("Tracks play through buses, and buses through buses");
        Rig rig;
        const auto a = addSignal (rig, 60000, 0), b = addSignal (rig, 60000, 1);
        const auto inner = rig.session.addBus ("Guitars"), outer = rig.session.addBus ("Band");
        expect (rig.session.setOutput (a, inner).wasOk());
        expect (rig.session.setOutput (inner, outer).wasOk());
        rig.session.setControl (inner, "gain", -20.0f);
        rig.session.setControl (outer, "gain", 6.0f);
        const double g = q * std::pow (10.0, 0.3);
        check (listen (rig, 0, 20000), 0, [&] (int64 i) { return q * (signalAt (i, 0) * g + signalAt (i, 1)); }, "nested buses");

        expect (rig.session.setOutput (outer, inner).failed());
        expect (rig.session.addSend (outer, inner).failed());
        expect (rig.session.setOutput (inner, inner).failed());
        expect (rig.session.setOutput (a, b).failed());

        rig.session.editTrack (outer, [] (TrackData& t) { t.mute = true; });
        check (listen (rig, 0, 10000), 0, [&] (int64 i) { return q * signalAt (i, 1); }, "muted bus");

        rig.session.removeTrack (inner);
        expectEquals (rig.session.getTrack (a)->output, juce::String());
        check (listen (rig, 0, 10000), 0, [&] (int64 i) { return q * (signalAt (i, 0) + signalAt (i, 1)); }, "bus removed");
        rig.session.undo();
        expectEquals (rig.session.getTrack (a)->output, inner);

        rig.session.editTrack (b, [] (TrackData& t) { t.invert = true; });
        check (listen (rig, 0, 10000), 0, [&] (int64 i) { return -q * signalAt (i, 1); }, "polarity");
    }

    void testSends()
    {
        beginTest ("Sends before and after the fader");
        Rig rig;
        const auto a = addSignal (rig, 60000, 0);
        const auto bus = rig.session.addBus();
        expect (rig.session.addSend (a, bus).wasOk());
        expect (rig.session.addSend (a, bus).wasOk());
        expectEquals ((int) rig.session.getTrack (a)->sends.size(), 1);          // only one to each bus
        rig.session.setControl (a, "send:" + bus, -6.0f);
        const double s = std::pow (10.0, -0.3);
        const auto x = [] (int64 i) { return (double) signalAt (i, 0); };

        check (listen (rig, 0, 10000), 0, [&] (int64 i) { return q * x (i) * (1 + s); }, "after the fader");
        const auto set = [&] (const std::function<void (SendData&)>& f) { rig.session.editTrack (a, [&] (TrackData& t) { f (t.sends[0]); }); };
        set ([] (SendData& d) { d.preFader = true; d.levelDb = -26.0f; });
        const double p = std::pow (10.0, -1.3);
        check (listen (rig, 0, 10000), 0, [&] (int64 i) { return x (i) * (q + p); }, "before the fader");
        rig.session.setControl (a, "gain", -100.0f);
        check (listen (rig, 0, 10000), 0, [&] (int64 i) { return x (i) * p; }, "fader down");
        rig.session.editTrack (a, [] (TrackData& t) { t.mute = true; });
        check (listen (rig, 0, 10000), 0, [] (int64) { return 0.0; }, "muted track");
        rig.session.editTrack (a, [] (TrackData& t) { t.mute = false; });
        set ([] (SendData& d) { d.on = false; });
        check (listen (rig, 0, 10000), 0, [] (int64) { return 0.0; }, "send off");
    }

    void testSolo()
    {
        beginTest ("Solo keeps the whole path of what is soloed, and nothing else");
        Rig rig;
        const auto a = addSignal (rig, 60000, 0), b = addSignal (rig, 60000, 1);
        const auto group = rig.session.addBus(), fx = rig.session.addBus();
        rig.session.setOutput (a, group);
        rig.session.setOutput (b, group);
        for (auto& id : { a, b })
        {
            rig.session.addSend (id, fx);
            rig.session.setControl (id, "send:" + fx, 0.0f);
        }
        const auto solo = [&] (const juce::String& id, bool on) { rig.session.editTrack (id, [on] (TrackData& t) { t.solo = on; }); };
        const auto x = [] (int64 i) { return q * signalAt (i, 0); };
        const auto y = [] (int64 i) { return q * signalAt (i, 1); };

        solo (a, true);
        check (listen (rig, 0, 8000), 0, [&] (int64 i) { return 2 * x (i); }, "one track");          // direct and through the effect bus
        solo (a, false);
        solo (group, true);
        check (listen (rig, 0, 8000), 0, [&] (int64 i) { return x (i) + y (i); }, "a group");
        solo (group, false);
        solo (fx, true);
        check (listen (rig, 0, 8000), 0, [&] (int64 i) { return x (i) + y (i); }, "an effect bus alone");
        solo (b, true);
        check (listen (rig, 0, 8000), 0, [&] (int64 i) { return x (i) + 2 * y (i); }, "a track and the effect bus");
    }

    void testVca()
    {
        beginTest ("A VCA scales and mutes its tracks without carrying their sound");
        Rig rig;
        const auto a = addSignal (rig, 60000, 0), b = addSignal (rig, 60000, 1);
        const auto v = rig.session.addVca();
        rig.session.editTrack (a, [&] (TrackData& t) { t.vca = v; });
        rig.session.setControl (v, "gain", -6.0f);
        const double s = std::pow (10.0, -0.3);
        check (listen (rig, 0, 8000), 0, [&] (int64 i) { return q * (s * signalAt (i, 0) + signalAt (i, 1)); }, "level");
        rig.session.editTrack (v, [] (TrackData& t) { t.mute = true; });
        check (listen (rig, 0, 8000), 0, [&] (int64 i) { return q * signalAt (i, 1); }, "mute");
        expect (rig.session.setOutput (a, v).failed());
        rig.session.removeTrack (v);
        expectEquals (rig.session.getTrack (a)->vca, juce::String());
        juce::ignoreUnused (b);
    }

    static juce::PluginDescription effect (int index) { return getBuiltInEffects()[(size_t) index]; }
    static constexpr int limiter = 5;            // 96 samples of latency at 48 kHz, and transparent below its ceiling

    void testAlignment()
    {
        beginTest ("Everything lines up to the sample through plugins on tracks, buses, sends and the master");
        PluginHost host (folder);
        for (int n : { 64, 333, 1024 })
        {
            Rig rig (48000.0, 2, 0, 0, &host);
            const auto a = addSignal (rig, 90000, 0), b = addSignal (rig, 90000, 1);
            const auto group = rig.session.addBus(), fx = rig.session.addBus();
            rig.session.setOutput (b, group);
            rig.session.addSend (a, group);
            rig.session.addSend (b, fx);
            rig.session.setControl (a, "send:" + group, 0.0f);
            rig.session.setControl (b, "send:" + fx, 0.0f);
            for (auto& id : { b, b, group, fx, fx, fx, juce::String ("master") })
                expect (rig.session.addPlugin (id, effect (limiter)).wasOk());
            expectEquals (rig.session.getSlot ("master", 0)->getLatency(), 96);

            const auto expected = [] (int64 i) { return 2 * q * (signalAt (i, 0) + signalAt (i, 1)); };
            for (int64 from : { 0, 30000 })
            {
                check (listen (rig, from, 30000, n), from, expected, juce::String (n) + "-sample buffers from " + juce::String (from), 1.0e-5f);
                expectEquals (rig.engine.getLeadIn(), 6 * 96);           // two on b, three on the effect bus, one on the master
            }

            const auto dest = rig.session.getAudioFolder().getChildFile ("mix.wav");
            expect (rig.session.makeExportJob (dest, 32) (nullptr).wasOk());
            const auto mix = rig.readFile ("mix.wav");
            expectEquals (mix.getNumSamples(), 90000);
            check ({ mix.getReadPointer (0), mix.getReadPointer (0) + mix.getNumSamples() }, 0, expected, "export", 1.0e-5f);
        }
    }

    void testCurves()
    {
        beginTest ("Automation curves: reading, thinning and writing over");
        std::vector<AutomationPoint> p { { 100, 0.0f }, { 200, 10.0f }, { 200, 4.0f }, { 300, 4.0f } };
        expectWithinAbsoluteError (mix::valueAt (p, 0, 9.0f), 0.0f, 1.0e-6f);
        expectWithinAbsoluteError (mix::valueAt (p, 150, 9.0f), 5.0f, 1.0e-6f);
        expectWithinAbsoluteError (mix::valueAt (p, 200, 9.0f), 4.0f, 1.0e-6f);
        expectWithinAbsoluteError (mix::valueAt (p, 900, 9.0f), 4.0f, 1.0e-6f);
        expectWithinAbsoluteError (mix::valueAt ({}, 5, 9.0f), 9.0f, 1.0e-6f);

        std::vector<AutomationPoint> dense;
        for (int i = 0; i <= 1000; ++i)
            dense.push_back ({ i * 10, i < 400 ? (float) i * 0.01f : 4.0f + (float) std::sin (i * 0.02) - (float) std::sin (8.0) });
        auto thinned = dense;
        mix::thin (thinned, 0.05f);
        expect (thinned.size() < 60);
        for (auto& d : dense)
            expectWithinAbsoluteError (mix::valueAt (thinned, d.position, 0.0f), d.value, 0.051f);

        std::vector<AutomationPoint> lane { { 0, 1.0f }, { 1000, 1.0f }, { 5000, 1.0f } };
        mix::writeRange (lane, { { 2000, 3.0f }, { 3000, 5.0f } }, 0.0f, 100);
        for (auto [at, value] : { std::pair (1999, 1.0f), std::pair (2000, 3.0f), std::pair (2500, 4.0f), std::pair (3000, 5.0f), std::pair (3100, 1.0f), std::pair (4000, 1.0f) })
            expectWithinAbsoluteError (mix::valueAt (lane, at, 0.0f), value, 1.0e-4f);
    }

    void testAutomation()
    {
        beginTest ("Level, pan, mute, send and VCA automation act at the right moment, even behind latency");
        PluginHost host (folder);
        Rig rig (48000.0, 2, 0, 0, &host);
        const auto a = addSignal (rig, 90000, 0);
        const auto bus = rig.session.addBus();
        rig.session.setOutput (a, bus);
        for (auto& id : { a, bus, bus })
            expect (rig.session.addPlugin (id, effect (limiter)).wasOk());

        const auto lane = [&] (const juce::String& id, const juce::String& target, std::vector<AutomationPoint> p)
        {
            rig.session.editAutomation (id, target, [&] (AutomationData& d) { d.points = p; }, "Draw");
        };
        const auto db = [] (double x) { return std::pow (10.0, x / 20.0); };
        const auto ramp = [] (int64 i, double from, double to) { return i < 10000 ? from : i > 30000 ? to : from + (to - from) * (double) (i - 10000) / 20000.0; };

        lane (a, "gain", { { 10000, -40.0f }, { 30000, -14.0f } });
        const auto level = [&] (int64 i) { return signalAt (i, 0) * db (ramp (i, -40, -14)); };
        check (listen (rig, 0, 40000), 0, level, "level", 2.0e-4f);
        check (listen (rig, 20000, 15000, 100), 20000, level, "level from the middle", 2.0e-4f);

        const auto dest = rig.session.getAudioFolder().getChildFile ("mix.wav");
        expect (rig.session.makeExportJob (dest, 32) (nullptr).wasOk());
        const auto mix = rig.readFile ("mix.wav");
        check ({ mix.getReadPointer (0), mix.getReadPointer (0) + 60000 }, 0, level, "level in the export", 2.0e-4f);

        rig.session.editAutomation (a, "gain", [] (AutomationData& d) { d.on = false; }, "Off");
        check (listen (rig, 0, 20000), 0, [] (int64 i) { return q * signalAt (i, 0); }, "switched off", 1.0e-5f);

        // The mute falls between two of the short pieces a curve is followed in, so allow one piece either side.
        lane (a, "mute", { { 0, 0.0f }, { 14999, 0.0f }, { 15000, 1.0f }, { 24999, 1.0f }, { 25000, 0.0f } });
        const auto muted = listen (rig, 0, 40000);
        int wrong = 0;
        for (int64 i = 0; i < 40000; ++i)
        {
            const bool edge = std::abs (i - 15000) < 34 || std::abs (i - 25000) < 34;
            const float e = i >= 15000 && i < 25000 ? 0.0f : (float) q * signalAt (i, 0);
            wrong += ! edge && std::abs (muted[(size_t) i] - e) > 1.0e-5f;
        }
        expectEquals (wrong, 0);
        rig.session.editAutomation (a, "mute", [] (AutomationData& d) { d.on = false; }, "Off");

        lane (a, "pan", { { 10000, 0.0f }, { 30000, 1.0f } });
        check (listen (rig, 0, 40000, 256, 0), 0, [&] (int64 i) { return q * signalAt (i, 0) * (1.0 - ramp (i, 0, 1)); }, "pan left", 2.0e-4f);
        check (listen (rig, 0, 40000, 256, 1), 0, [&] (int64 i) { return q * signalAt (i, 0); }, "pan right", 2.0e-4f);
        rig.session.editAutomation (a, "pan", [] (AutomationData& d) { d.on = false; }, "Off");

        const auto v = rig.session.addVca();
        rig.session.editTrack (a, [&] (TrackData& t) { t.vca = v; });
        lane (v, "gain", { { 10000, 0.0f }, { 30000, -20.0f } });
        check (listen (rig, 0, 40000), 0, [&] (int64 i) { return q * signalAt (i, 0) * db (ramp (i, 0, -20)); }, "VCA", 2.0e-4f);
        rig.session.removeTrack (v);

        const auto fx = rig.session.addBus();
        rig.session.addSend (a, fx);
        lane (a, "send:" + fx, { { 10000, -30.0f }, { 30000, 0.0f } });
        check (listen (rig, 0, 40000), 0, [&] (int64 i) { return q * signalAt (i, 0) * (1 + db (ramp (i, -30, 0))); }, "send", 2.0e-4f);

        lane ("master", "gain", { { 10000, 0.0f }, { 30000, -30.0f } });
        rig.session.removeSend (a, fx);
        expect (rig.session.getTrack (a)->findAutomation ("send:" + fx) == nullptr);
        check (listen (rig, 0, 40000), 0, [&] (int64 i) { return q * signalAt (i, 0) * db (ramp (i, 0, -30)); }, "master", 2.0e-4f);

        // Loops read the curve where the song is, not where the stream is.
        rig.session.setLoop (true, { 12000, 20000 });
        const auto looped = listen (rig, 12000, 7000);
        check (looped, 12000, [&] (int64 i) { return q * signalAt (i, 0) * db (ramp (i, 0, -30)); }, "in a loop", 2.0e-4f);
    }

    void testPluginAutomation()
    {
        beginTest ("Plugin settings follow their automation");
        PluginHost host (folder);
        Rig rig (48000.0, 2, 0, 0, &host);
        const auto a = addSignal (rig, 90000, 0);
        expect (rig.session.addPlugin (a, effect (limiter)).wasOk());
        expect (rig.session.addPlugin (a, effect (0)).wasOk());              // the equaliser's output level is its last setting
        const auto target = "param:" + rig.session.getTrack (a)->inserts[1].id + ":12";
        rig.session.editAutomation (a, target, [] (AutomationData& d) { d.points = { { 0, 0.5f }, { 29999, 0.5f }, { 30000, 0.0f } }; }, "Draw");
        const auto heard = listen (rig, 0, 50000);
        const auto power = [&] (int from, int to) { double s = 0; for (int i = from; i < to; ++i) s += std::pow (heard[(size_t) i], 2); return s / (to - from); };
        const auto source = [&] (int from, int to) { double s = 0; for (int i = from; i < to; ++i) s += std::pow (q * signalAt (i, 0), 2); return s / (to - from); };
        expectWithinAbsoluteError (10.0 * std::log10 (power (10000, 29900) / source (10000, 29900)), 0.0, 0.01);
        expectWithinAbsoluteError (10.0 * std::log10 (power (36000, 50000) / source (36000, 50000)), -18.0, 0.05);
        rig.session.removePlugin (a, 1);
        expect (rig.session.getTrack (a)->findAutomation (target) == nullptr);
        rig.session.undo();
        expect (rig.session.getTrack (a)->findAutomation (target) != nullptr);
    }

    void testWriting()
    {
        beginTest ("Fader moves are recorded while playing, and undone in one step");
        Rig rig;
        const auto a = addSignal (rig, 200000, 0, 0.0f);
        rig.session.editTrack (a, [] (TrackData& t) { t.writeAutomation = true; });
        for (int i = 0; i < 40; ++i) rig.block (256);
        rig.session.play (0);
        rig.waitUntilPlaying();
        const auto runTo = [&] (int64 to) { while (rig.engine.getPosition() < to) { rig.block (256); rig.session.poll(); } };

        runTo (20000);
        rig.session.beginTouch (a, "gain");
        const auto began = rig.engine.getPosition();
        for (int i = 0; i <= 50; ++i)
        {
            rig.session.setControl (a, "gain", -0.4f * (float) i);
            rig.block (256);
        }
        const auto held = rig.engine.getPosition();
        runTo (held + 20000);
        expectWithinAbsoluteError (rig.session.getLiveValue (a, "gain"), -20.0f, 1.0e-4f);
        rig.session.endTouch (a, "gain");
        const auto ended = rig.engine.getPosition();
        runTo (ended + 10000);
        rig.stopAndSettle();

        const auto* lane = rig.session.getTrack (a)->findAutomation ("gain");
        expect (lane != nullptr && lane->points.size() < 12);
        if (lane != nullptr)
        {
            expectWithinAbsoluteError (mix::valueAt (lane->points, began - 2, 0.0f), 0.0f, 0.01f);
            expectWithinAbsoluteError (mix::valueAt (lane->points, began + 25 * 256, 0.0f), -10.0f, 0.3f);
            expectWithinAbsoluteError (mix::valueAt (lane->points, held + 10000, 0.0f), -20.0f, 0.11f);
        }
        expectWithinAbsoluteError (rig.session.getTrack (a)->gainDb, 0.0f, 1.0e-6f);        // the fader's own setting is untouched

        // Heard again without a hand on it
        const auto heard = listen (rig, held, 15000);
        check (heard, held, [] (int64 i) { return q * signalAt (i, 0); }, "played back", 1.2e-3f);

        rig.session.undo();
        expect (rig.session.getTrack (a)->findAutomation ("gain") == nullptr);
        rig.session.redo();

        beginTest ("A hand on a fader overrides its automation until it lets go");
        rig.session.editTrack (a, [] (TrackData& t) { t.writeAutomation = false; });
        const auto before = rig.session.getTrack (a)->findAutomation ("gain")->points.size();
        rig.session.beginTouch (a, "gain");
        rig.session.setControl (a, "gain", -40.0f);
        check (listen (rig, held, 8000), held, [] (int64 i) { return 0.01 * signalAt (i, 0); }, "held", 1.0e-5f);
        rig.session.endTouch (a, "gain");
        check (listen (rig, held, 8000), held, [] (int64 i) { return q * signalAt (i, 0); }, "let go", 1.2e-3f);
        expectEquals (rig.session.getTrack (a)->findAutomation ("gain")->points.size(), before);

        beginTest ("With the transport stopped, a move adds one point");
        rig.session.editTrack (a, [] (TrackData& t) { t.writeAutomation = true; });
        rig.engine.locate (150000);
        rig.block (256);
        rig.session.beginTouch (a, "pan");
        for (float p : { 0.1f, 0.3f, 0.5f }) rig.session.setControl (a, "pan", p);
        rig.session.endTouch (a, "pan");
        const auto* pan = rig.session.getTrack (a)->findAutomation ("pan");
        expect (pan != nullptr && pan->points.size() == 2);
        if (pan != nullptr)
            expectWithinAbsoluteError (mix::valueAt (pan->points, 150000, 0.0f), 0.5f, 1.0e-6f);

        beginTest ("Mute presses are recorded, and hold until the next one");
        const auto press = [&] (int64 at, float value)
        {
            rig.engine.locate (at);
            rig.block (256);
            rig.session.beginTouch (a, "mute");
            rig.session.setControl (a, "mute", value);
            rig.session.endTouch (a, "mute");
        };
        press (20000, 1.0f);
        press (30000, 0.0f);
        const auto& mutes = rig.session.getTrack (a)->findAutomation ("mute")->points;
        for (auto [at, value] : { std::pair (19999, 0.0f), std::pair (20000, 1.0f), std::pair (29999, 1.0f), std::pair (30000, 0.0f), std::pair (90000, 0.0f) })
            expectWithinAbsoluteError (mix::heldAt (mutes, at, 0.0f), value, 1.0e-6f);
        expect (! rig.session.getTrack (a)->mute);
    }

    void testDocument()
    {
        beginTest ("The mixer survives saving, reopening, tempo changes and damaged files");
        PluginHost host (folder);
        Rig rig (48000.0, 2, 0, 0, &host);
        const auto a = addSignal (rig, 60000, 0);
        const auto bus = rig.session.addBus ("Verb"), v = rig.session.addVca ("All");
        rig.session.addSend (a, bus);
        rig.session.editTrack (a, [&] (TrackData& t) { t.vca = v; t.invert = true; t.sends[0].preFader = true; t.sends[0].levelDb = -7.5f; });
        rig.session.editAutomation (a, "send:" + bus, [] (AutomationData& d) { d.points = { { 5, -7.0f }, { 9000, -3.0f } }; }, "Draw");
        rig.session.editAutomation ("master", "gain", [] (AutomationData& d) { d.points = { { 0, -1.0f }, { 9000, -2.0f } }; }, "Draw");
        rig.session.addPlugin (bus, effect (4));
        rig.session.addPlugin ("master", effect (limiter));
        auto* mix = rig.session.getSlot (bus, 0)->getPlugin().getParameters().getLast();
        mix->setValueNotifyingHost (1.0f);

        const auto before = listen (rig, 0, 20000);
        expect (rig.session.save().wasOk());
        expect (rig.session.open (rig.session.getFile()).wasOk());
        const auto& t = *rig.session.getTrack (a);
        expect (t.invert && t.vca == v && t.sends.size() == 1 && t.sends[0].preFader && t.sends[0].target == bus);
        expectWithinAbsoluteError (rig.session.getSlot (bus, 0)->getPlugin().getParameters().getLast()->getValue(), 1.0f, 1.0e-6f);
        const auto after = listen (rig, 0, 20000);
        double difference = 0;
        for (size_t i = 0; i < before.size(); ++i) difference = juce::jmax (difference, (double) std::abs (before[i] - after[i]));
        expectLessThan (difference, 2.0e-4);

        // A hand-edited file with buses feeding each other in a circle
        auto d = rig.session.getData();
        TrackData second;
        second.id = "second"; second.isBus = true; second.output = bus;
        for (auto& track : d.tracks) if (track.id == bus) track.output = "second";
        d.tracks.push_back (second);
        const auto file = rig.session.getFile().getSiblingFile ("Circle.sforge");
        expect (d.save (file).wasOk());
        SessionData loaded;
        expect (SessionData::load (file, loaded).wasOk());
        expectEquals ((int) std::count_if (loaded.tracks.begin(), loaded.tracks.end(), [] (auto& x) { return x.output.isNotEmpty(); }), 1);

        SessionData notes;
        TrackData synth;
        synth.isInstrument = true;
        synth.automation.push_back ({ "gain", true, { { 48000, 1.0f } } });
        notes.tracks.push_back (synth);
        edit::setTempo (notes, { 60.0, 4, 4 });
        expectEquals (notes.tracks[0].automation[0].points[0].position, (int64) 96000);
    }
};
static MixerTests mixerTests;

//==============================================================================
class EffectTests final : public juce::UnitTest
{
public:
    EffectTests() : UnitTest ("Effects", "Mixer") {}

    void runTest() override
    {
        testAll();
        testEqualiser();
        testDynamics();
        testLimiter();
        testDelayAndReverb();
    }

private:
    std::shared_ptr<PluginSlot> make (int index, double rate = 48000.0)
    {
        juce::String error;
        auto slot = PluginSlot::create (createBuiltInEffect (getBuiltInEffects()[(size_t) index]), rate, false, error);
        expectEquals (error, juce::String());
        return slot;
    }

    static void set (PluginSlot& s, const juce::String& id, float value)
    {
        for (auto* p : s.getPlugin().getParameters())
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p); r != nullptr && r->getParameterID() == id)
                return r->setValueNotifyingHost (r->convertTo0to1 (value));
        jassertfalse;
    }

    /** Runs a signal through and returns the left output (or the right). */
    static std::vector<float> run (PluginSlot& s, int frames, const std::function<float (int)>& in, int channel = 0, const std::function<float (int)>& right = {})
    {
        std::vector<float> out;
        float l[512], r[512];
        juce::Random random (3);
        for (int at = 0; at < frames;)
        {
            const int n = juce::jmin (1 + random.nextInt (512), frames - at);
            for (int i = 0; i < n; ++i) { l[i] = in (at + i); r[i] = right != nullptr ? right (at + i) : l[i]; }
            {
                const juce::ScopedNoDenormals noDenormals;
                const juce::ScopedValueSetter<bool> guard (insideCallback, true);
                s.process (l, r, n);
            }
            out.insert (out.end(), channel == 0 ? l : r, (channel == 0 ? l : r) + n);
            at += n;
        }
        return out;
    }

    static std::function<float (int)> sine (double hz, double rate, float level = 0.5f)
    {
        return [=] (int i) { return level * (float) std::sin (2.0 * juce::MathConstants<double>::pi * hz * i / rate); };
    }
    static double rmsDb (const std::vector<float>& v, size_t from)
    {
        double s = 0;
        for (size_t i = from; i < v.size(); ++i) s += (double) v[i] * v[i];
        return 10.0 * std::log10 (juce::jmax (1.0e-20, s / (double) (v.size() - from)));
    }
    static double peak (const std::vector<float>& v, size_t from = 0) { double p = 0; for (size_t i = from; i < v.size(); ++i) p = juce::jmax (p, (double) std::abs (v[i])); return p; }

    void testAll()
    {
        for (int e = 0; e < (int) getBuiltInEffects().size(); ++e)
        {
            beginTest (getBuiltInEffects()[(size_t) e].name + ": every preset at every rate stays sane, recovers from bad input, and reopens the same");
            for (double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
            {
                auto slot = make (e, rate);
                for (int p = 0; p < slot->getPlugin().getNumPrograms(); ++p)
                {
                    slot->getPlugin().setCurrentProgram (p);
                    const auto out = run (*slot, 30000, [] (int i) { return signalAt (i); });
                    expect (peak (out) < 20.0 && std::isfinite (rmsDb (out, 0)));
                }
                run (*slot, 600, [] (int i) { return i == 300 ? std::numeric_limits<float>::quiet_NaN() : signalAt (i); });
                const auto after = run (*slot, 40000, sine (440.0, rate, 0.7f));
                expect (std::isfinite (peak (after)) && peak (after) > 0.05);

                // Extremes of every setting, changed while running
                juce::Random random (e + 1);
                for (int k = 0; k < 40; ++k)
                {
                    for (auto* p : slot->getPlugin().getParameters()) p->setValueNotifyingHost ((float) random.nextInt (3) * 0.5f);
                    const auto out = run (*slot, 3000, [] (int i) { return signalAt (i); });
                    expect (std::isfinite (peak (out)) && peak (out) < 4000.0);
                }
            }

            auto one = make (e), two = make (e);
            juce::Random random (9);
            for (auto* p : one->getPlugin().getParameters()) p->setValueNotifyingHost (random.nextFloat());
            juce::MemoryBlock state;
            one->getPlugin().getStateInformation (state);
            two->getPlugin().setStateInformation (state.getData(), (int) state.getSize());
            for (int p = 0; p < one->getPlugin().getParameters().size(); ++p)
                expectWithinAbsoluteError (two->getPlugin().getParameters()[p]->getValue(), one->getPlugin().getParameters()[p]->getValue(), 1.0e-4f);
        }
    }

    void testEqualiser()
    {
        beginTest ("581 EQ: flat is untouched, and each band does what its knobs say");
        auto flat = make (0);
        const auto same = run (*flat, 20000, [] (int i) { return signalAt (i); });
        double worst = 0;
        for (int i = 0; i < 20000; ++i) worst = juce::jmax (worst, (double) std::abs (same[(size_t) i] - signalAt (i)));
        expectLessThan (worst, 1.0e-6);

        const auto response = [this] (double hz, const std::vector<std::pair<const char*, float>>& settings)
        {
            auto eq = make (0);
            for (auto& [id, v] : settings) set (*eq, id, v);
            const auto out = run (*eq, 96000, sine (hz, 48000.0));
            return rmsDb (out, 48000) - 20.0 * std::log10 (0.5 / std::sqrt (2.0));
        };
        expectWithinAbsoluteError (response (1000, { { "p1f", 1000.0f }, { "p1g", 9.0f } }), 9.0, 0.05);
        expectWithinAbsoluteError (response (3000, { { "p2f", 3000.0f }, { "p2g", -12.0f } }), -12.0, 0.05);
        expectWithinAbsoluteError (response (100, { { "lcf", 100.0f } }), -3.0, 0.1);
        expectWithinAbsoluteError (response (50, { { "lcf", 100.0f } }), -24.1, 0.3);
        expectWithinAbsoluteError (response (5000, { { "hcf", 5000.0f } }), -3.0, 0.1);
        expectWithinAbsoluteError (response (30, { { "lsf", 200.0f }, { "lsg", 6.0f } }), 6.0, 0.2);
        expectWithinAbsoluteError (response (16000, { { "hsf", 3000.0f }, { "hsg", -6.0f } }), -6.0, 0.2);
        expectWithinAbsoluteError (response (1000, { { "out", -5.0f } }), -5.0, 0.02);
    }

    void testDynamics()
    {
        beginTest ("581 Compressor: steady levels land on the curve");
        const auto level = [this] (float inDb, float threshold, float ratio)
        {
            auto c = make (1);
            set (*c, "thr", threshold); set (*c, "rat", ratio); set (*c, "kne", 0.0f); set (*c, "rel", 400.0f); set (*c, "att", 5.0f); set (*c, "gai", 0.0f);
            const float amplitude = juce::Decibels::decibelsToGain (inDb);
            const auto out = run (*c, 96000, sine (1000.0, 48000.0, amplitude));
            return juce::Decibels::gainToDecibels (peak (out, 60000));
        };
        expectWithinAbsoluteError (level (-6.0f, -18.0f, 4.0f), -15.0, 0.3);
        expectWithinAbsoluteError (level (-10.0f, -30.0f, 2.0f), -20.0, 0.3);
        expectWithinAbsoluteError (level (-30.0f, -18.0f, 4.0f), -30.0, 0.05);

        beginTest ("581 Gate: noise is shut out, notes come through whole");
        auto gate = make (2);
        set (*gate, "thr", -40.0f); set (*gate, "rng", 80.0f); set (*gate, "att", 0.05f); set (*gate, "hld", 20.0f); set (*gate, "rel", 30.0f);
        const auto tone = sine (82.4, 48000.0, 0.3f), hiss = sine (3000.0, 48000.0, 0.001f);
        const auto out = run (*gate, 144000, [&] (int i) { return i < 48000 || i >= 96000 ? hiss (i) : tone (i); });
        expectLessThan (rmsDb ({ out.begin(), out.begin() + 48000 }, 24000), -130.0);
        int wrong = 0;
        for (int i = 49000; i < 96000; ++i) wrong += std::abs (out[(size_t) i] - tone (i)) > 1.0e-3f;
        expectEquals (wrong, 0);                                              // doesn't chatter on a low E
        expectLessThan (rmsDb (out, 125000), -130.0);
    }

    void testLimiter()
    {
        beginTest ("581 Limiter: nothing gets over the ceiling, and quiet audio only arrives later");
        auto l = make (5);
        expectEquals (l->getLatency(), 96);
        set (*l, "cei", -3.0f);
        set (*l, "inp", 18.0f);
        juce::Random random (5);
        const auto loud = run (*l, 200000, [&] (int i) { return signalAt (i) * (float) (0.5 + 0.5 * std::sin (i * 0.0003)); });
        expectLessOrEqual (peak (loud, 20000), (double) juce::Decibels::decibelsToGain (-3.0f) * 1.00001);
        expectGreaterThan (peak (loud, 5000), 0.6);

        auto quiet = make (5);
        const auto out = run (*quiet, 20000, [] (int i) { return 0.5f * signalAt (i); });
        int wrong = 0;
        for (int i = 96; i < 20000; ++i) wrong += std::abs (out[(size_t) i] - 0.5f * signalAt (i - 96)) > 1.0e-5f;
        expectEquals (wrong, 0);
    }

    void testDelayAndReverb()
    {
        beginTest ("581 Delay: repeats land on time and fade at the feedback setting");
        struct Head final : juce::AudioPlayHead
        {
            juce::Optional<PositionInfo> getPosition() const override { PositionInfo p; p.setBpm (150.0); return p; }
        } head;
        auto d = make (3);
        d->getPlugin().setPlayHead (&head);
        set (*d, "syn", 3.0f);                    // a quarter note: 19200 samples at 150 bpm
        set (*d, "fbk", 50.0f); set (*d, "mix", 100.0f); set (*d, "lc", 20.0f); set (*d, "hc", 18000.0f);
        d->prepare (48000.0);
        const auto out = run (*d, 90000, [] (int i) { return i == 0 ? 1.0f : 0.0f; });
        const auto strongest = [&] (int from, int to) { int best = from; for (int i = from; i < to; ++i) if (std::abs (out[(size_t) i]) > std::abs (out[(size_t) best])) best = i; return best; };
        for (int k = 1; k <= 3; ++k)
            expectWithinAbsoluteError (strongest (19200 * k - 5000, 19200 * k + 5000), 19200 * k, 2);
        const auto energy = [&] (int at) { double e = 0; for (int i = at - 100; i < at + 3000; ++i) e += std::pow (out[(size_t) i], 2); return e; };
        expectWithinAbsoluteError (10.0 * std::log10 (energy (38400) / energy (19200)), -6.0, 2.0);
        d->getPlugin().setPlayHead (nullptr);

        beginTest ("581 Reverb: the tail falls 60 dB in the decay time, differs left to right, and starts after the pre-delay");
        for (float decay : { 1.0f, 3.0f })
        {
            const auto render = [&] (int channel)
            {
                auto r = make (4);
                set (*r, "dec", decay); set (*r, "mix", 100.0f); set (*r, "dmp", 18000.0f); set (*r, "pre", 100.0f); set (*r, "lc", 20.0f);
                r->prepare (48000.0);
                juce::Random random (4);
                return run (*r, (int) (48000 * (decay + 1)), [&] (int i) { return i < 2400 ? random.nextFloat() - 0.5f : 0.0f; }, channel);
            };
            const auto left = render (0), right = render (1);
            expectLessThan (peak ({ left.begin(), left.begin() + 4800 }), 1.0e-6);
            const auto window = [&] (double seconds) { const auto at = (size_t) (seconds * 48000); return rmsDb ({ left.begin() + (std::ptrdiff_t) at, left.begin() + (std::ptrdiff_t) at + 9600 }, 0); };
            const double slope = (window (0.3 + decay * 0.5) - window (0.3)) / (decay * 0.5);
            logMessage ("  asked for " + juce::String (decay, 1) + " s, measured " + juce::String (-60.0 / slope, 2) + " s");
            expectWithinAbsoluteError (-60.0 / slope, (double) decay, decay * 0.15);
            double both = 0, a = 0, b = 0;
            for (size_t i = 9600; i < left.size(); ++i) { both += left[i] * right[i]; a += left[i] * left[i]; b += right[i] * right[i]; }
            expectLessThan (std::abs (both / std::sqrt (a * b)), 0.5);
        }
    }
};
static EffectTests effectTests;
