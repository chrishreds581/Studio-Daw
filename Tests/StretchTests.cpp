/*  Speed and pitch, separately. */
#include "TestRig.h"
#include "../Source/AudioEditing/Stretch.h"

class StretchTests final : public juce::UnitTest
{
public:
    StretchTests() : UnitTest ("Stretch", "Stretch") {}

    void runTest() override
    {
        testSound();
        testTiming();
        testClips();
        testFollowing();
    }

private:
    juce::File folder = juce::File::createTempFile ("sf-stretch");

    juce::File write (const juce::String& fileName, int frames, const std::function<float (int, int)>& f, int channels = 1)
    {
        folder.createDirectory();
        juce::String error;
        const auto file = folder.getChildFile (fileName);
        file.deleteFile();
        auto take = RecordingTake::create (file, 48000.0, channels, 32, error);
        std::vector<float> l (1000), r (1000);
        for (int at = 0; at < frames; at += 1000)
        {
            const int n = juce::jmin (1000, frames - at);
            for (int i = 0; i < n; ++i) { l[(size_t) i] = f (at + i, 0); r[(size_t) i] = f (at + i, 1); }
            take->push (at, l.data(), r.data(), n);
            take->drain();
        }
        take->finish();
        while (! take->isClosed()) take->drain();
        return file;
    }

    static juce::AudioBuffer<float> read (const juce::File& f)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (f));
        if (r == nullptr) return {};
        juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
        r->read (&b, 0, b.getNumSamples(), 0, true, true);
        return b;
    }

    /** How much of `hz` is in the middle of a sound, as an amplitude. */
    static double amount (const juce::AudioBuffer<float>& b, int ch, double hz)
    {
        const int from = b.getNumSamples() / 4, n = b.getNumSamples() / 2;
        double re = 0, im = 0, weight = 0;
        for (int i = 0; i < n; ++i)
        {
            const double w = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / n), a = juce::MathConstants<double>::twoPi * hz * i / 48000.0;
            re += w * b.getSample (ch, from + i) * std::cos (a);
            im += w * b.getSample (ch, from + i) * std::sin (a);
            weight += w;
        }
        return 2.0 * std::sqrt (re * re + im * im) / weight;
    }

    void testSound()
    {
        beginTest ("Speed changes leave the pitch alone, and pitch changes the speed");
        for (const double hz : { 82.41, 440.0 })
        {
        const auto source = write ("tone.wav", 192000, [hz] (int i, int ch) { return 0.4f * (float) std::sin (juce::MathConstants<double>::twoPi * hz * (ch == 0 ? 1.0 : 1.5) * i / 48000.0); }, 2);
        for (auto [k, st] : { std::pair (1.25, 0.0), std::pair (0.8, 0.0), std::pair (1.0, 3.0), std::pair (1.0, -5.0), std::pair (0.6667, 2.0), std::pair (2.0, 0.0), std::pair (1.0, 0.5), std::pair (1.3, -12.0) })
        {
            const auto dest = folder.getChildFile ("out.wav");
            expect (stretchFile (source, dest, k, st, nullptr).wasOk());
            const auto b = read (dest);
            const auto what = juce::String (k) + " " + juce::String (st);
            expectEquals (b.getNumSamples(), (int) std::llround (192000 * k), what);
            const double p = std::pow (2.0, st / 12.0);
            for (int ch = 0; ch < 2; ++ch)
            {
                const double right = amount (b, ch, hz * (ch == 0 ? 1.0 : 1.5) * p);
                expect (std::abs (juce::Decibels::gainToDecibels (right / 0.4)) < 1.5, what + ": level " + juce::String (right));
                expect (amount (b, ch, hz * (ch == 0 ? 1.0 : 1.5) * p * 1.03) < 0.03, what + ": nothing a quarter-tone away");
                expect (amount (b, 1 - ch, hz * (ch == 0 ? 1.0 : 1.5) * p) < 0.004, what + ": channels stay apart");
            }
        }
        }
        const auto source = folder.getChildFile ("tone.wav");
        // A quick cancel leaves nothing behind
        expect (stretchFile (source, folder.getChildFile ("no.wav"), 1.5, 0.0, [] (double) { return false; }).failed());
        expect (! folder.getChildFile ("no.wav").exists());
        expectEquals (folder.getNumberOfChildFiles (juce::File::findFiles), 2);
    }

    void testTiming()
    {
        beginTest ("Hits land where they should all the way through a long recording");
        // A burst every half second for a minute
        const auto source = write ("hits.wav", 48000 * 60, [] (int i, int)
        {
            const int since = i % 24000;
            return since < 4800 ? (float) (0.7 * std::exp (-since / 900.0) * std::sin (since * 0.09)) : 0.0f;
        });
        for (double k : { 0.8, 1.2, 1.37 })
        {
            const auto dest = folder.getChildFile ("out.wav");
            expect (stretchFile (source, dest, k, 0.0, nullptr).wasOk());
            const auto b = read (dest);
            double worst = 0.0;
            float missing = 1.0f;
            for (int hit = 0; hit < 119; ++hit)
            {
                // The loudest 5 ms near where it belongs
                const int expected = (int) (hit * 24000 * k);
                float best = 0.0f;
                int at = 0;
                for (int i = juce::jmax (0, expected - 5000); i < juce::jmin (b.getNumSamples() - 240, expected + 5000); i += 48)
                    if (const float m = b.getMagnitude (0, i, 240); m > best) { best = m; at = i; }
                worst = juce::jmax (worst, std::abs (at - expected) / 48.0);
                missing = juce::jmin (missing, best);
            }
            expect (worst < 25.0, "x" + juce::String (k) + ": " + juce::String (worst, 1) + " ms out");
            expect (missing > 0.15f, "x" + juce::String (k) + ": quietest " + juce::String (missing));
            logMessage ("  x" + juce::String (k) + ": hits within " + juce::String (worst, 1) + " ms");
        }
    }

    void testClips()
    {
        beginTest ("A stretched clip keeps its place in the recording, and can always go back exactly");
        const auto source = write ("riff.wav", 96000, [] (int i, int) { return signalAt (i, 0); });
        ClipData c;
        c.id = "a"; c.file = "riff.wav"; c.start = 1000; c.sourceOffset = 24000; c.length = 48000; c.fileLength = 96000; c.fadeIn = 480; c.bpm = 100.0;
        const auto before = c;
        StretchResult r;
        expect (prepareStretch (c, folder, { "a", 1.5, 0.0 }, r, nullptr).wasOk());
        edit::applyStretch (c, r);
        expectEquals (c.sourceOffset, (int64) 36000);
        expectEquals (c.length, (int64) 72000);
        expectEquals (c.fadeIn, (int64) 720);
        expectEquals (c.fileLength, (int64) 144000);
        expectEquals (c.original, juce::String ("riff.wav"));
        const auto made = folder.getChildFile (c.file);
        const auto stamp = made.getLastModificationTime();

        // Again from the original, not from the stretched file
        StretchResult again;
        expect (prepareStretch (c, folder, { "a", 0.75, 2.0 }, again, nullptr).wasOk());
        edit::applyStretch (c, again);
        expectEquals (c.original, juce::String ("riff.wav"));
        expectEquals (c.length, (int64) 36000);
        // The same request twice reuses the file
        expect (prepareStretch (before, folder, { "a", 1.5, 0.0 }, r, [] (double) { return false; }).wasOk());
        expect (made.getLastModificationTime() == stamp);

        expect (prepareStretch (c, folder, { "a", 1.0, 0.0 }, again, nullptr).wasOk());
        edit::applyStretch (c, again);
        expect (c.file == before.file && c.sourceOffset == before.sourceOffset && c.length == before.length && c.fadeIn == before.fadeIn && c.original.isEmpty());

        // Many changes in a row don't drift
        for (int i = 0; i < 6; ++i)
        {
            expect (prepareStretch (c, folder, { "a", 0.7 + i * 0.13, 0.0 }, r, nullptr).wasOk());
            edit::applyStretch (c, r);
        }
        expect (prepareStretch (c, folder, { "a", 1.0, 0.0 }, again, nullptr).wasOk());
        edit::applyStretch (c, again);
        expect (std::abs (c.sourceOffset - before.sourceOffset) <= 6 && std::abs (c.length - before.length) <= 8);

        SessionData d;
        d.sampleRate = 48000.0;
        d.tracks.emplace_back();
        c.original = "riff.wav"; c.stretch = 1.25; c.semitones = -2.0;
        d.tracks[0].clips.push_back (c);
        SessionData back;
        expect (SessionData::fromVar (d.toVar(), back).wasOk());
        expect (back.tracks[0].clips[0].original == "riff.wav" && juce::exactlyEqual (back.tracks[0].clips[0].stretch, 1.25)
                && juce::exactlyEqual (back.tracks[0].clips[0].semitones, -2.0) && juce::exactlyEqual (back.tracks[0].clips[0].bpm, 100.0));
        juce::ignoreUnused (source);
    }

    void testFollowing()
    {
        beginTest ("Recordings follow a tempo change bar for bar, in one undoable step");
        Rig rig;
        const auto id = rig.addTrackWithSignal (96000, 0);                  // two seconds, one bar at 120
        rig.session.edit ("Place", [] (SessionData& d) { d.tracks[0].clips[0].start = 96000; d.tracks[0].clips[0].bpm = 120.0; });
        const auto before = rig.session.getData();
        auto after = before;
        const auto change = [] (SessionData& d) { edit::setTempo (d, { 100.0, 4, 4 }); };
        change (after);
        std::vector<StretchResult> results;
        for (auto& r : edit::followTempo (before, after))
        {
            StretchResult one;
            expect (prepareStretch (*edit::find (before, r.clip), rig.session.getAudioFolder(), r, one, nullptr).wasOk());
            results.push_back (one);
        }
        expectEquals ((int) results.size(), 1);
        rig.session.applyStretches (results, "Tempo", change);
        const auto& c = rig.session.getTrack (id)->clips[0];
        const auto map = rig.session.getData().getTempoMap();
        expectWithinAbsoluteError (map.toQuarter ((double) c.start), 4.0, 1.0e-4);
        expectWithinAbsoluteError (map.toQuarter ((double) c.getEnd()), 8.0, 1.0e-4);
        expectWithinAbsoluteError (edit::matchTempo (c, map)->stretch, c.stretch, 1.0e-9);         // already matches
        expect (rig.session.getMissingFiles().isEmpty());
        rig.session.undo();
        expectEquals (rig.session.getData().tempo.bpm, 120.0);
        expectEquals (rig.session.getTrack (id)->clips[0].start, (int64) 96000);
        expect (rig.session.getTrack (id)->clips[0].original.isEmpty());
        folder.deleteRecursively();
    }
};

static StretchTests stretchTests;
