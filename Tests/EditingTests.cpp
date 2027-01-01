// Milestone 2 (editing) and instrument acceptance tests.
#include "TestRig.h"
#include "../Source/Instruments/BuiltInInstruments.h"

static ClipData audioClip (const juce::String& id, int64 start, int64 offset, int64 length, int64 file = 100000)
{
    ClipData c;
    c.file = "a.wav"; c.id = id; c.start = start; c.sourceOffset = offset; c.length = length; c.fileLength = file;
    return c;
}

class EditingTests final : public juce::UnitTest
{
public:
    EditingTests() : UnitTest ("Editing", "Editing") {}

    void runTest() override
    {
        testOperations();
        testCompositing();
        testReverseAndTrim();
        testUndo();
        testLoop();
        testClick();
        testResampler();
        testImport();
    }

private:
    void testOperations()
    {
        beginTest ("Move, trim, split, copy, paste and duplicate");
        SessionData d;
        d.tracks.resize (3);
        d.tracks[2].isInstrument = true;
        d.tracks[0].clips = { audioClip ("a", 1000, 500, 2000, 4000), audioClip ("b", 5000, 0, 1000, 1000) };

        edit::move (d, { "a", "b" }, -3000, 1);                  // stops at zero, keeps spacing
        expectEquals (edit::find (d, "a")->start, (int64) 0);
        expectEquals (edit::find (d, "b")->start, (int64) 4000);
        expectEquals ((int) d.tracks[1].clips.size(), 2);
        edit::move (d, { "a" }, 10, 1);                          // audio can't go on an instrument track
        expectEquals ((int) d.tracks[1].clips.size(), 2);

        edit::trimStart (d, { "a" }, -9999);
        expectEquals (edit::find (d, "a")->sourceOffset, (int64) 490);     // only 10 samples of timeline to the left
        edit::trimEnd (d, { "a" }, 99999);
        expectEquals (edit::find (d, "a")->length, (int64) (4000 - 490));
        edit::trimEnd (d, { "a" }, -99999);
        expect (edit::find (d, "a")->length > 0);

        edit::Selection s { "b" };
        edit::setFades (d, s, 100, 300);
        edit::split (d, s, 4400);
        expectEquals ((int) s.size(), 1);
        const auto* right = edit::find (d, *s.begin());
        expect (right != nullptr && right->start == 4400 && right->sourceOffset == 400 && right->length == 600 && right->fadeIn == 0 && right->fadeOut == 300);
        expectEquals (edit::find (d, "b")->length, (int64) 400);

        const auto copied = edit::copy (d, { "b" });
        edit::paste (d, copied, 9000, 0, s);
        expectEquals (d.tracks[0].clips.at (0).start, (int64) 9000);
        expect (d.tracks[0].clips[0].id != "b");
        edit::duplicate (d, s, 1000.0);
        expectEquals (edit::find (d, *s.begin())->start, (int64) 10000);
        edit::remove (d, s);
        expectEquals ((int) d.tracks[0].clips.size(), 1);

        beginTest ("Snapping and bar positions");
        TimeGrid g (Tempo { 120.0, 3, 4 }, 48000.0, 1.0);
        expectEquals (g.snap (35000), (int64) 24000);
        g.division = -1.0;
        expectEquals (g.snap (50000), (int64) 72000);
        g.division = 0.0;
        expectEquals (g.snap (50001), (int64) 50001);
        expectEquals (g.toText (72000 + 24000 + 12000), juce::String ("2.2.50"));

        beginTest ("Changing tempo moves MIDI with the bars and leaves audio alone");
        ClipData m;
        m.id = "m"; m.start = 48000; m.length = 96000;
        d.tracks[2].clips.push_back (m);
        const auto audioStart = d.tracks[0].clips[0].start;
        edit::setTempo (d, { 60.0, 4, 4 });
        expectEquals (edit::find (d, "m")->start, (int64) 96000);
        expectEquals (edit::find (d, "m")->length, (int64) 192000);
        expectEquals (d.tracks[0].clips[0].start, audioStart);
    }

    /** Plays from the start and returns what was heard, aligned to position 0. */
    static std::vector<float> play (Rig& rig, int frames)
    {
        for (auto& c : rig.captured) c.clear();
        rig.clock = 0;
        rig.session.play (0);
        rig.waitUntilPlaying();
        while ((int64) rig.captured[0].size() < rig.rollClock + frames) rig.block (256);
        std::vector<float> out (rig.captured[0].begin() + (std::ptrdiff_t) rig.rollClock, rig.captured[0].begin() + (std::ptrdiff_t) rig.rollClock + frames);
        rig.stopAndSettle();
        return out;
    }

    void testCompositing()
    {
        beginTest ("The clip on top is heard, and fades crossfade with what is underneath");
        Rig rig;
        rig.addTrackWithSignal (60000, 1);
        const auto a = rig.addTrackWithSignal (60000, 0);
        rig.session.edit ("Stack", [&] (SessionData& d)
        {
            auto top = d.tracks[0].clips[0];                     // signal 1 over signal 0, on one track
            top.id = "top"; top.start = 20000; top.length = 10000; top.fadeIn = 1000; top.gainDb = -6.0206f;
            d.tracks[1].clips.push_back (top);
            d.tracks[0].mute = true;
            d.tracks[1].stereo = true;
        });
        for (int i = 0; i < 10; ++i) rig.block (256);
        const auto out = play (rig, 40000);
        int wrong = 0;
        for (int i = 0; i < 40000; ++i)
        {
            float expected = signalAt (i, 0);
            if (i >= 20000 && i < 30000)
            {
                const float cover = i < 21000 ? (float) (i - 20000) / 1000.0f : 1.0f;
                expected = expected * (1.0f - cover) + 0.5f * signalAt (i - 20000, 1) * cover;
            }
            wrong += std::abs (out[(size_t) i] - expected) > 1.0e-5f;
        }
        expectEquals (wrong, 0);
        juce::ignoreUnused (a);
    }

    void testReverseAndTrim()
    {
        beginTest ("Reversed clips play backwards, and trim and split at the right samples");
        Rig rig;
        rig.addTrackWithSignal (30000, 0);
        rig.session.edit ("Reverse", [] (SessionData& d)
        {
            d.tracks[0].stereo = true;
            edit::Selection s { d.tracks[0].clips[0].id };
            edit::reverse (d, s);
            edit::trimStart (d, s, 5000);
            edit::trimEnd (d, s, -2000);
            edit::split (d, s, 12000);
        });
        for (int i = 0; i < 10; ++i) rig.block (256);
        const auto out = play (rig, 30000);
        int wrong = 0;
        for (int i = 0; i < 30000; ++i)
            wrong += std::abs (out[(size_t) i] - (i >= 5000 && i < 28000 ? signalAt (29999 - i) : 0.0f)) > 1.0e-6f;
        expectEquals (wrong, 0);
    }

    void testUndo()
    {
        beginTest ("Undo and redo restore every step, including plugins");
        const auto folder = juce::File::createTempFile ("sf-undo");
        {
            PluginHost host (folder);
            Rig rig (48000.0, 2, 0, 0, &host);
            const auto text = [&] { return juce::JSON::toString (rig.session.getData().toVar()); };
            const auto id = rig.addTrackWithSignal (30000);
            const auto start = text();
            for (int i = 0; i < 20; ++i)                         // one drag of a fader
                rig.session.editTrack (id, [i] (TrackData& t) { t.gainDb = (float) -i; }, "Level");
            rig.session.edit ("Split", [] (SessionData& d) { edit::Selection s; edit::split (d, s, 10000); });
            juce::String synth;
            expect (rig.session.addInstrumentTrack (getBuiltInInstruments()[0], synth).wasOk());
            rig.session.getInstrument (synth)->getPlugin().getParameters()[7]->setValue (0.123f);
            rig.session.removeTrack (synth);
            expect (rig.session.getInstrument (synth) == nullptr);

            rig.session.undo();
            expect (rig.session.getInstrument (synth) != nullptr);
            expectWithinAbsoluteError (rig.session.getInstrument (synth)->getPlugin().getParameters()[7]->getValue(), 0.123f, 0.001f);
            rig.session.undo();
            expectEquals (rig.session.getUndoName(), juce::String ("Split"));
            rig.session.undo();
            expectEquals ((int) rig.session.getTrack (id)->clips.size(), 1);
            rig.session.undo();
            expectEquals (text(), start);
            for (int i = 0; i < 3; ++i) rig.session.redo();
            expectEquals ((int) rig.session.getTrack (id)->clips.size(), 2);
            expectEquals (rig.session.getTrack (id)->gainDb, -19.0f);
            expect (rig.session.getInstrument (synth) != nullptr);
            for (int i = 0; i < 10; ++i) { rig.block (256); rig.session.poll(); }
        }
        folder.deleteRecursively();
    }

    void testLoop()
    {
        beginTest ("Looping is seamless to the sample");
        Rig rig;
        const auto id = rig.addTrackWithSignal (60000);
        rig.session.editTrack (id, [] (TrackData& t) { t.stereo = true; });
        rig.session.setLoop (true, { 5000, 12345 });
        for (int i = 0; i < 10; ++i) rig.block (256);
        const auto out = play (rig, 50000);
        int wrong = 0;
        for (int i = 0; i < 50000; ++i)
            wrong += std::abs (out[(size_t) i] - signalAt (i < 12345 ? i : 5000 + (i - 5000) % 7345)) > 1.0e-6f;
        expectEquals (wrong, 0);
        expect (rig.engine.getPosition() >= 5000 && rig.engine.getPosition() < 12345);
        expectEquals (rig.engine.getPlaybackDropoutFrames(), (int64) 0);
    }

    void testClick()
    {
        beginTest ("The click lands on every beat, and the count-in is exactly one bar");
        Rig rig;
        rig.session.edit ("Tempo", [] (SessionData& d) { edit::setTempo (d, { 100.0, 4, 4 }); });
        rig.session.setMetronome (true);
        const auto out = play (rig, 48000 * 3);
        const auto onsets = [] (const std::vector<float>& v)
        {
            std::vector<int> found;
            int quiet = 10000;
            for (int i = 0; i < (int) v.size(); ++i)
            {
                if (std::abs (v[(size_t) i]) > 1.0e-4f) { if (quiet > 5000) found.push_back (i); quiet = 0; }
                else ++quiet;
            }
            return found;
        };
        const auto beats = onsets (out);
        expectEquals ((int) beats.size(), 5);
        for (int i = 0; i < (int) beats.size(); ++i)
            expectWithinAbsoluteError (beats[(size_t) i], i * 28800, 2);

        rig.session.setMetronome (false);
        rig.session.setCountIn (1);
        const auto id = rig.session.addTrack();
        rig.session.editTrack (id, [] (TrackData& t) { t.arm = true; });
        for (auto& c : rig.captured) c.clear();
        rig.clock = 0;
        expect (rig.session.record (0).wasOk());
        rig.waitUntilPlaying();
        const auto rolled = rig.rollClock;
        for (int i = 0; i < 40; ++i) rig.block (256);
        rig.stopAndSettle();
        const auto count = onsets (rig.captured[0]);
        expectEquals ((int) count.size(), 4);
        if (count.size() == 4)
            expectWithinAbsoluteError ((int) rolled - count[0], 4 * 28800, 256);
        const auto clip = rig.session.getTrack (id)->clips.at (0);
        expectEquals (clip.start, (int64) 0);
        const auto audio = rig.readFile (clip.file);
        // The recording begins exactly one bar after the first click was sent out.
        expectWithinAbsoluteError (audio.getSample (0, 0), signalAt (count[0] - 1 + 4 * 28800), 0.0f);
    }

    static double levelOf (const std::vector<float>& x, double hz, double rate)
    {
        double re = 0, im = 0, sum = 0;
        const int from = (int) x.size() / 4, n = (int) x.size() / 2;
        for (int i = 0; i < n; ++i)
        {
            const double w = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / n);
            re += w * x[(size_t) (from + i)] * std::cos (juce::MathConstants<double>::twoPi * hz * i / rate);
            im += w * x[(size_t) (from + i)] * std::sin (juce::MathConstants<double>::twoPi * hz * i / rate);
            sum += w;
        }
        return 20.0 * std::log10 (juce::jmax (1.0e-12, 2.0 * std::sqrt (re * re + im * im) / sum));
    }

    static std::vector<float> convert (double hz, double from, double to, double& residualDb)
    {
        const Resampler r (from, to);
        std::vector<float> in ((size_t) from / 2), out ((size_t) r.outputLength ((int64) in.size()));
        for (size_t i = 0; i < in.size(); ++i) in[i] = 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * hz * (double) i / from);
        for (int64 pos = 0; pos < (int64) out.size(); pos += 1000)
        {
            const int n = (int) juce::jmin ((int64) 1000, (int64) out.size() - pos);
            int64 first; int count;
            r.inputRange (pos, n, first, count);
            std::vector<float> window ((size_t) count);
            for (int i = 0; i < count; ++i)
                if (first + i >= 0 && first + i < (int64) in.size()) window[(size_t) i] = in[(size_t) (first + i)];
            r.process (window.data(), first, pos, out.data() + pos, n);
        }
        double worst = 0;
        for (size_t i = out.size() / 4; i < out.size() * 3 / 4; ++i)
            worst = juce::jmax (worst, std::abs (out[i] - 0.5 * std::sin (juce::MathConstants<double>::twoPi * hz * (double) i / to)));
        residualDb = 20.0 * std::log10 (juce::jmax (1.0e-12, worst / 0.5));
        return out;
    }

    void testResampler()
    {
        beginTest ("Sample-rate conversion is clean");
        for (auto [hz, from, to] : { std::tuple (1000.0, 44100.0, 48000.0), std::tuple (18000.0, 44100.0, 48000.0), std::tuple (18000.0, 48000.0, 44100.0),
                                     std::tuple (15000.0, 96000.0, 44100.0), std::tuple (997.0, 22050.0, 96000.0) })
        {
            double error;
            convert (hz, from, to, error);
            logMessage ("  " + juce::String (hz) + " Hz, " + juce::String (from) + " to " + juce::String (to) + ": error " + juce::String (error, 1) + " dB");
            expectLessThan (error, -100.0);
        }
        double ignored;
        const auto out = convert (30000.0, 96000.0, 44100.0, ignored);         // would fold back to 14.1 kHz
        const double alias = levelOf (out, 14100.0, 44100.0);
        logMessage ("  30 kHz tone folded back at " + juce::String (alias, 1) + " dB");
        expectLessThan (alias, -100.0);
    }

    void testImport()
    {
        beginTest ("Importing converts files to the session's rate and can be undone");
        Rig rig;
        rig.folder.createDirectory();
        const auto source = rig.folder.getChildFile ("Riff & co.wav");
        {
            juce::String error;
            auto take = RecordingTake::create (source, 44100.0, 2, 24, error);
            std::vector<float> l (1024), r (1024);
            for (int b = 0; b < 100; ++b)
            {
                for (int i = 0; i < 1024; ++i)
                {
                    l[(size_t) i] = 0.5f * std::sin ((float) (b * 1024 + i) * 0.05f);
                    r[(size_t) i] = -l[(size_t) i];
                }
                take->push (b * 1024, l.data(), r.data(), 1024);
                take->drain();
            }
            take->finish();
            take->drain();
        }
        ImportedAudio imported;
        expect (importAudioFile (source, rig.session.getAudioFolder(), 48000.0, imported, nullptr).wasOk());
        expectWithinAbsoluteError ((double) imported.length, 102400.0 * 48000.0 / 44100.0, 1.0);
        rig.session.addImportedAudio ({ imported }, {}, 7000);
        expectEquals ((int) rig.session.getData().tracks.size(), 1);
        expect (rig.session.getData().tracks[0].stereo);
        expectEquals (rig.session.getData().tracks[0].clips.at (0).start, (int64) 7000);
        rig.session.undo();
        expectEquals ((int) rig.session.getData().tracks.size(), 0);
        rig.folder.getChildFile ("notes.txt").replaceWithText ("hello");
        expect (importAudioFile (rig.folder.getChildFile ("notes.txt"), rig.session.getAudioFolder(), 48000.0, imported, nullptr).failed());
    }
};
static EditingTests editingTests;

//==============================================================================
class InstrumentTests final : public juce::UnitTest
{
public:
    InstrumentTests() : UnitTest ("Instruments", "Instruments") {}

    void runTest() override
    {
        folder = juce::File::createTempFile ("sf-inst");
        testEveryInstrument();
        testTimingAndTuning();
        testNoHangingNotes();
        testRecording();
        testMidiFiles();
        testExport();
        folder.deleteRecursively();
    }

private:
    juce::File folder;

    static float peak (const std::vector<float>& v, size_t from, size_t to)
    {
        float p = 0;
        for (auto i = from; i < juce::jmin (to, v.size()); ++i) p = juce::jmax (p, std::abs (v[i]));
        return p;
    }

    void testEveryInstrument()
    {
        PluginHost host (folder);
        for (auto& d : getBuiltInInstruments())
        {
            beginTest (d.name + ": every preset sounds, stays in range, stops, and reopens the same");
            Rig rig (48000.0, 2, 0, 0, &host);
            juce::String id;
            expect (rig.session.addInstrumentTrack (d, id).wasOk());
            auto* plugin = &rig.session.getInstrument (id)->getPlugin();

            if (d.name.contains ("Sampler"))
            {
                // Give it a sound the way the Load button does: through its saved state.
                juce::MemoryBlock state;
                {
                    juce::String error;
                    const auto f = folder.getChildFile ("tone.wav");
                    auto take = RecordingTake::create (f, 48000.0, 1, 24, error);
                    std::vector<float> x (1024);
                    for (int b = 0; b < 48; ++b)
                    {
                        for (int i = 0; i < 1024; ++i) x[(size_t) i] = 0.7f * std::sin ((float) (b * 1024 + i) * 0.0342f);
                        take->push (b * 1024, x.data(), x.data(), 1024);
                        take->drain();
                    }
                    take->finish(); take->drain(); take.reset();
                    juce::MemoryBlock bytes;
                    f.loadFileAsData (bytes);
                    juce::XmlElement xml ("STATE");
                    xml.setAttribute ("soundName", "tone.wav");
                    xml.setAttribute ("sound", bytes.toBase64Encoding());
                    juce::AudioProcessor::copyXmlToBinary (xml, state);
                }
                plugin->setStateInformation (state.getData(), (int) state.getSize());
            }

            for (int program = 0; program < plugin->getNumPrograms(); ++program)
            {
                plugin->setCurrentProgram (program);
                for (auto& c : rig.captured) c.clear();
                const int keys[] = { 36, 38, 42, 45, 49, 60 };
                for (int k : keys) rig.engine.getMidiInput().push (juce::MidiMessage::noteOn (1, k, (juce::uint8) 110));
                for (int i = 0; i < 90; ++i) rig.block (256);
                const float loud = peak (rig.captured[0], 0, 1 << 20);
                expect (loud > 0.03f && loud < 4.0f, juce::String (plugin->getProgramName (program)) + " peak " + juce::String (loud));
                for (int k : keys) rig.engine.getMidiInput().push (juce::MidiMessage::noteOff (1, k));
                for (int i = 0; i < 1900; ++i) rig.block (256);
                expect (peak (rig.captured[0], rig.captured[0].size() - 4096, rig.captured[0].size()) < 0.001f, "still sounding");
            }

            plugin->getParameters()[0]->setValueNotifyingHost (0.4f);
            const float value = plugin->getParameters()[0]->getValue();
            expect (rig.session.save().wasOk() && rig.session.open (rig.session.getFile()).wasOk());
            expect (rig.session.getInstrument (id) != nullptr);
            expectWithinAbsoluteError (rig.session.getInstrument (id)->getPlugin().getParameters()[0]->getValue(), value, 0.01f);
        }
    }

    /** An organ-like patch: instant attack, steady tone. */
    static juce::String addOrgan (Rig& rig, std::vector<NoteData> notes, int64 clipStart, int64 length)
    {
        juce::String id;
        rig.session.addInstrumentTrack (getBuiltInInstruments()[0], id);
        rig.session.getInstrument (id)->getPlugin().setCurrentProgram (5);
        rig.session.edit ("Notes", [&] (SessionData& d)
        {
            d.sampleRate = 48000.0;
            ClipData c;
            c.start = clipStart; c.length = length; c.notes = notes;
            for (auto& t : d.tracks) if (t.id == id) { t.clips.push_back (c); t.arm = false; }
        });
        return id;
    }

    void testTimingAndTuning()
    {
        beginTest ("Notes start on the exact sample, at the right pitch, whatever the buffer size");
        PluginHost host (folder);
        for (int n : { 64, 480, 1024 })
        {
            Rig rig (48000.0, 2, 0, 0, &host);
            const auto id = addOrgan (rig, { { 1.0, 1.0, 69, 100 } }, 12000, 96000);
            rig.session.getInstrument (id)->getPlugin().getParameters()[4]->setValue (0.0f);      // first oscillator only
            rig.session.getInstrument (id)->getPlugin().getParameters()[5]->setValue (0.0f);
            rig.session.getInstrument (id)->getPlugin().getParameters()[20]->setValue (0.0f);
            rig.session.play (0);
            rig.waitUntilPlaying (n);
            while (rig.engine.getPosition() < 70000) rig.block (n);
            const auto& out = rig.captured[0];
            const auto start = (size_t) rig.rollClock + 12000 + 24000;
            expect (peak (out, (size_t) rig.rollClock, start) < 1.0e-6f);
            expect (peak (out, start, start + 16) > 1.0e-6f);

            int crossings = 0;
            for (size_t i = start + 2000; i < start + 2000 + 19200; ++i)
                crossings += out[i - 1] < 0.0f && out[i] >= 0.0f;
            expectWithinAbsoluteError (crossings, 176, 1);                // 440 Hz for 0.4 s
        }
    }

    void testNoHangingNotes()
    {
        beginTest ("Stopping, jumping, looping and disarming never leave a note hanging");
        PluginHost host (folder);
        Rig rig (48000.0, 2, 0, 0, &host);
        const auto id = addOrgan (rig, { { 0.0, 100.0, 60, 100 } }, 0, 4800000);
        const auto silent = [&]
        {
            for (int i = 0; i < 60; ++i) rig.block (256);
            return peak (rig.captured[0], rig.captured[0].size() - 2048, rig.captured[0].size()) < 1.0e-4f;
        };
        rig.session.play (0);
        rig.waitUntilPlaying();
        for (int i = 0; i < 40; ++i) rig.block (256);
        expect (! silent());
        rig.session.stop();
        expect (silent());

        rig.session.play (0);
        rig.waitUntilPlaying();
        for (int i = 0; i < 20; ++i) rig.block (256);
        rig.session.play (100000);                                         // past the start of the note
        for (int i = 0; i < 40; ++i) { rig.block (256); juce::Thread::sleep (1); }
        expect (silent());
        rig.stopAndSettle();

        rig.session.setLoop (true, { 1000, 9000 });
        rig.session.play (0);
        rig.waitUntilPlaying();
        for (int i = 0; i < 80; ++i) rig.block (256);
        expect (silent());
        rig.stopAndSettle();

        rig.session.editTrack (id, [] (TrackData& t) { t.arm = true; });
        rig.engine.getMidiInput().push (juce::MidiMessage::noteOn (1, 64, (juce::uint8) 100));
        expect (! silent());
        rig.session.editTrack (id, [] (TrackData& t) { t.arm = false; });
        expect (silent());
    }

    void testRecording()
    {
        beginTest ("Playing a keyboard while recording makes a clip that plays back in time");
        PluginHost host (folder);
        Rig rig (48000.0, 2, 0, 0, &host);
        juce::String id;
        expect (rig.session.addInstrumentTrack (getBuiltInInstruments()[1], id).wasOk());
        expect (rig.session.record (24000).wasOk());
        rig.waitUntilPlaying();
        for (int k = 0; k < 4; ++k)
        {
            rig.engine.getMidiInput().push (juce::MidiMessage::noteOn (1, 60 + k, (juce::uint8) (80 + k)));
            for (int i = 0; i < 50; ++i) rig.block (256);
            if (k < 3) rig.engine.getMidiInput().push (juce::MidiMessage::noteOff (1, 60 + k));     // the last is still held at the end
        }
        rig.stopAndSettle();
        expect (! rig.session.isRecording());
        const auto& clips = rig.session.getTrack (id)->clips;
        expectEquals ((int) clips.size(), 1);
        if (clips.empty()) return;
        expectEquals (clips[0].start, (int64) 24000);
        expectEquals ((clips[0].getEnd()) % 96000, (int64) 0);
        expectEquals ((int) clips[0].notes.size(), 4);
        for (int k = 0; k < (int) clips[0].notes.size(); ++k)
        {
            const auto& n = clips[0].notes[(size_t) k];
            expectEquals (n.key, 60 + k);
            expectEquals (n.velocity, 80 + k);
            expectWithinAbsoluteError (n.start * 24000.0, k * 12800.0, 600.0);
            expectWithinAbsoluteError (n.length * 24000.0, 12800.0, 900.0);
        }
        rig.session.undo();
        expectEquals ((int) rig.session.getTrack (id)->clips.size(), 0);
    }

    void testMidiFiles()
    {
        beginTest ("MIDI files survive a round trip");
        PluginHost host (folder);
        Rig rig (48000.0, 2, 0, 0, &host);
        ClipData c;
        c.notes = { { 0.0, 0.5, 40, 90 }, { 1.25, 2.0, 52, 101 }, { 4.0, 0.25, 47, 64 } };
        const auto f = folder.getChildFile ("part.mid");
        expect (SessionController::exportMidiFile (c, TempoMap(), f).wasOk());
        expect (rig.session.importMidiFile (f, 48000).wasOk());
        const auto& clip = rig.session.getData().tracks.at (0).clips.at (0);
        expectEquals (clip.start, (int64) 48000);
        expectEquals (clip.getEnd(), (int64) 192000);                  // a bar line
        expectEquals ((int) clip.notes.size(), 3);
        for (size_t i = 0; i < clip.notes.size(); ++i)
        {
            expectWithinAbsoluteError (clip.notes[i].start, c.notes[i].start, 0.002);
            expectWithinAbsoluteError (clip.notes[i].length, c.notes[i].length, 0.002);
            expectEquals (clip.notes[i].key, c.notes[i].key);
            expectEquals (clip.notes[i].velocity, c.notes[i].velocity);
        }
        expect (rig.session.importMidiFile (folder.getChildFile ("tone.wav"), 0).failed());

        beginTest ("A MIDI file dropped on an instrument track goes onto that track");
        const auto id = rig.session.getData().tracks.at (0).id;
        expect (rig.session.importMidiFile (f, 192000, id).wasOk());
        expectEquals ((int) rig.session.getData().tracks.size(), 1);
        const auto& clips = rig.session.getData().tracks.at (0).clips;
        expectEquals ((int) clips.size(), 2);
        expectEquals (clips.back().start, (int64) 192000);
        expectEquals ((int) clips.back().notes.size(), 3);
        rig.session.undo();
        expectEquals ((int) rig.session.getData().tracks.at (0).clips.size(), 1);
    }

    void testExport()
    {
        beginTest ("Exported instruments match playback");
        PluginHost host (folder);
        Rig rig (48000.0, 2, 0, 0, &host);
        addOrgan (rig, { { 0.0, 1.0, 57, 100 }, { 1.0, 1.0, 64, 80 }, { 2.0, 1.5, 60, 120 } }, 0, 96000);
        for (int i = 0; i < 10; ++i) rig.block (256);
        rig.captured[0].clear();
        rig.clock = 0;
        rig.session.play (0);
        rig.waitUntilPlaying();
        while (rig.engine.getPosition() < 96000) rig.block (256);
        const auto dest = rig.session.getAudioFolder().getChildFile ("mix.wav");
        dest.getParentDirectory().createDirectory();
        std::shared_ptr<PluginSlot> loaded;
        for (auto& t : rig.session.getData().tracks)
            if (t.isInstrument)
                loaded = rig.session.getInstrument (t.id);
        expect (loaded != nullptr);
        {
            const auto job = rig.session.makeExportJob (dest, 32);
            // The export plays the instrument that is already loaded, told that this isn't live.
            expect (rig.engine.isSuspended() && loaded->getPlugin().isNonRealtime());
            expect (job (nullptr).wasOk());
        }
        expect (! rig.engine.isSuspended() && ! loaded->getPlugin().isNonRealtime());
        const auto mix = rig.readFile ("mix.wav");
        double playedPower = 0, mixPower = 0;
        for (int i = 0; i < 90000; ++i)
        {
            playedPower += std::pow (rig.captured[0][(size_t) (rig.rollClock + i)], 2);
            mixPower += std::pow (mix.getSample (0, i), 2);
        }
        expect (playedPower > 1.0);
        expectWithinAbsoluteError (mixPower / playedPower, 1.0, 0.05);
    }
};
static InstrumentTests instrumentTests;
