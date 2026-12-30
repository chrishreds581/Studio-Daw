/*  Several takes of one part, and choosing between them. */
#include "TestRig.h"

class CompingTests final : public juce::UnitTest
{
public:
    CompingTests() : UnitTest ("Takes", "Takes") {}

    void runTest() override
    {
        testLoopRecording();
        testChoosing();
        testRandom();
        testSaving();
        testMidi();
    }

private:
    static ClipData clip (const char* file, int64 start, int64 length, int64 offset = 0)
    {
        ClipData c;
        c.file = file; c.start = start; c.length = length; c.sourceOffset = offset; c.fileLength = 10000000;
        return c;
    }

    void testLoopRecording()
    {
        beginTest ("Recording round a loop keeps every pass, each exactly where it was played");
        Rig rig;
        const auto id = rig.session.addTrack ("Riff");
        rig.session.editTrack (id, [] (TrackData& t) { t.arm = true; });
        rig.session.setLoop (true, { 24000, 72000 });
        expect (rig.session.record (12000).wasOk());
        rig.waitUntilPlaying();
        const auto began = rig.clock;                        // close to the first captured frame
        while (rig.clock - began < 60000 + 2 * 48000 + 10000) rig.block (256);
        rig.stopAndSettle();

        const auto* t = rig.session.getTrack (id);
        expectEquals ((int) t->takes.size(), 4);
        if (t->takes.size() != 4) return;
        expectEquals (t->takes[0].clips[0].start, (int64) 12000);
        expectEquals (t->takes[0].clips[0].getEnd(), (int64) 72000);
        for (size_t i = 1; i < 4; ++i)
        {
            expectEquals (t->takes[i].clips[0].start, (int64) 24000);
            expectEquals (t->takes[i].clips[0].sourceOffset - t->takes[0].clips[0].sourceOffset, (int64) 60000 + (int64) (i - 1) * 48000);
        }
        expectEquals (t->takes[2].clips[0].length, (int64) 48000);
        expect (t->takes[3].clips[0].length < 48000);

        // The third pass is the newest complete one; the first supplies the run-up.
        expectEquals ((int) t->clips.size(), 2);
        expect (edit::getChosenParts (*t, t->takes[3]).empty() && edit::getChosenParts (*t, t->takes[1]).empty());
        expect (std::abs (edit::getChosenParts (*t, t->takes[2])[0].start - 24000) <= 120);       // mid-crossfade

        // What plays there is what came in during that pass
        rig.session.setLoop (false, { 24000, 72000 });
        for (auto& c : rig.captured) c.clear();
        const auto file = rig.session.getAudioFolder().getChildFile (t->clips.back().file);
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        expect (reader != nullptr);
        if (reader == nullptr) return;
        juce::AudioBuffer<float> b (1, 1000);
        int64 shift = -1;
        reader->read (&b, 0, 1000, 0, true, false);
        for (int64 s = juce::jmax ((int64) 0, began - 40000); s < began + 40000 && shift < 0; ++s)
        {
            int same = 0;
            while (same < 64 && std::abs (b.getSample (0, same) - signalAt (s + same, 0)) < 1.0e-5f) ++same;
            if (same == 64) shift = s;
        }
        expect (shift >= 0);
        const auto& c = t->clips.back();
        reader->read (&b, 0, 1000, c.sourceOffset, true, false);
        int wrong = 0;
        for (int i = 0; i < 1000; ++i) wrong += std::abs (b.getSample (0, i) - signalAt (shift + c.sourceOffset + i, 0)) > 1.0e-5f ? 1 : 0;
        expectEquals (wrong, 0);

        beginTest ("Undo takes back the whole recording");
        rig.session.undo();
        expect (rig.session.getTrack (id)->clips.empty() && rig.session.getTrack (id)->takes.empty());
        rig.session.redo();
        expectEquals ((int) rig.session.getTrack (id)->takes.size(), 4);
    }

    void testChoosing()
    {
        beginTest ("Choosing parts of takes");
        TrackData t;
        edit::addRecording (t, clip ("a.wav", 0, 100000), {}, 240);
        expect (t.takes.empty() && t.clips.size() == 1);                 // one recording isn't a choice
        edit::addRecording (t, clip ("b.wav", 0, 100000, 50), {}, 240);
        expectEquals ((int) t.takes.size(), 2);
        edit::addRecording (t, clip ("c.wav", 200000, 5000), {}, 240);   // somewhere else entirely
        expectEquals ((int) t.takes.size(), 2);
        expect (t.clips.back().file == "c.wav");

        edit::chooseTake (t, t.takes[1].id, 0, 100000, 240);
        edit::chooseTake (t, t.takes[0].id, 30000, 60000, 240);
        std::vector<ClipData> here;
        for (auto& c : t.clips) if (c.start < 100000) here.push_back (c);
        expectEquals ((int) here.size(), 3);
        if (here.size() != 3) return;
        expect (here[0].file == "b.wav" && here[1].file == "a.wav" && here[2].file == "b.wav");
        expectEquals (here[1].start, (int64) 30000 - 240);
        expectEquals (here[1].fadeIn, (int64) 480);
        expectEquals (here[0].getEnd(), here[1].start + 480);
        expectEquals (here[2].start, here[1].getEnd() - 480);
        expectEquals (here[2].fadeIn, (int64) 480);

        // Going back joins everything up again
        edit::chooseTake (t, t.takes[1].id, 20000, 70000, 240);
        here.clear();
        for (auto& c : t.clips) if (c.start < 100000) here.push_back (c);
        expectEquals ((int) here.size(), 1);
        expect (here[0].file == "b.wav" && here[0].start == 0 && here[0].length == 100000 && here[0].sourceOffset == 50 && here[0].fadeIn == 0);
    }

    /** Which take is heard at each point must follow from the choices, whatever order they were made in, and the
        level through every join must stay even. */
    void testRandom()
    {
        beginTest ("Hundreds of choices: always the right take, no gaps, and level joins");
        juce::Random random (581);
        for (int song = 0; song < 20; ++song)
        {
            // Three takes with constant values, so that the sum shows what is being heard
            const auto folder = juce::File::createTempFile ("sf-comp");
            folder.createDirectory();
            TrackData t;
            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            for (int i = 0; i < 3; ++i)
            {
                juce::AudioBuffer<float> b (1, 20000);
                for (int k = 0; k < 20000; ++k) b.setSample (0, k, 0.25f * (float) (i + 1));
                writeWav (folder.getChildFile (juce::String (i) + ".wav"), b);
                edit::addRecording (t, clip ((juce::String (i) + ".wav").toRawUTF8(), 0, 20000), {}, 100);
            }
            std::vector<int> wanted (20000, 2);
            for (int choice = 0; choice < 25; ++choice)
            {
                const int take = random.nextInt (3), a = random.nextInt (19000), b = juce::jmin (20000, a + 400 + random.nextInt (8000));
                edit::chooseTake (t, t.takes[(size_t) take].id, a, b, 100);
                std::fill (wanted.begin() + a, wanted.begin() + b, take);
                // Slivers too short to fade in and out of go to a neighbour
                for (size_t i = 0; i < wanted.size();)
                {
                    size_t end = i;
                    while (end < wanted.size() && wanted[end] == wanted[i]) ++end;
                    if (end - i >= 200) { i = end; continue; }
                    std::fill (wanted.begin() + (int) i, wanted.begin() + (int) end, i > 0 ? wanted[i - 1] : wanted[end]);
                    i = 0;
                }
            }

            ClipSources sources;
            for (auto& c : t.clips)
                sources.push_back ({ std::shared_ptr<juce::AudioFormatReader> (formats.createReaderFor (folder.getChildFile (c.file))), c.start, c.sourceOffset, c.length, 1.0f, c.fadeIn, c.fadeOut, false });
            std::vector<float> left (20000), right (20000);
            renderClips (sources, 0, 20000, left.data(), right.data());
            int wrong = 0, silent = 0;
            float jump = 0.0f;
            for (int i = 0; i < 20000; ++i)
            {
                silent += left[(size_t) i] < 0.2f && i > 100 && i < 19900 ? 1 : 0;
                if (i > 0) jump = juce::jmax (jump, std::abs (left[(size_t) i] - left[(size_t) i - 1]));
                bool steady = true;                      // away from joins the choice is certain
                for (int k = juce::jmax (0, i - 101); steady && k < juce::jmin (20000, i + 102); k += 10) steady = wanted[(size_t) k] == wanted[(size_t) i];
                for (int k : { i - 101, i + 101 }) steady = steady && (k < 0 || k >= 20000 || wanted[(size_t) k] == wanted[(size_t) i]);
                if (steady && std::abs (left[(size_t) i] - 0.25f * (float) (wanted[(size_t) i] + 1)) > 0.001f) ++wrong;
            }
            expectEquals (wrong, 0);
            expectEquals (silent, 0);
            expect (jump < 0.02f, "jump of " + juce::String (jump));
            folder.deleteRecursively();
        }
    }

    static void writeWav (const juce::File& f, const juce::AudioBuffer<float>& b)
    {
        juce::String error;
        auto take = RecordingTake::create (f, 48000.0, 1, 32, error);
        for (int at = 0; at < b.getNumSamples(); at += 1000)
        {
            take->push (at, b.getReadPointer (0, at), b.getReadPointer (0, at), juce::jmin (1000, b.getNumSamples() - at));
            take->drain();
        }
        take->finish();
        while (! take->isClosed()) take->drain();
    }

    void testSaving()
    {
        beginTest ("Takes are saved with the session");
        SessionData d;
        d.sampleRate = 48000.0;
        d.tracks.emplace_back();
        edit::addRecording (d.tracks[0], clip ("a.wav", 0, 1000), {}, 240);
        edit::addRecording (d.tracks[0], clip ("b.wav", 0, 1000), {}, 240);
        d.tracks[0].takes[1].name = "The good one";
        d.assignIds();
        SessionData back;
        expect (SessionData::fromVar (juce::JSON::parse (juce::JSON::toString (d.toVar())), back).wasOk());
        expectEquals (juce::JSON::toString (back.toVar()), juce::JSON::toString (d.toVar()));
        expectEquals (back.tracks[0].takes[1].name, juce::String ("The good one"));
    }

    void testMidi()
    {
        beginTest ("MIDI recorded round a loop builds up one part");
        MidiTake take;
        const Loop loop { 48000, 96000 };
        take.push ({ 50000, { 0x90, 36, 100 }, 3 });
        take.push ({ 52000, { 0x80, 36, 0 }, 3 });
        take.push ({ 48000 + 54000, { 0x90, 38, 100 }, 3 });
        take.push ({ 48000 + 200000, { 0x80, 38, 0 }, 3 });
        take.finish (300000);
        const auto notes = take.getNotes();
        expectEquals ((int) notes.size(), 2);
        expectEquals (loop.map (notes[1].on), (int64) 54000);
        expectEquals (loop.untilWrap (notes[1].on), (int64) 42000);
    }
};

static CompingTests compingTests;
