/*  Songs whose tempo and time signature change. */
#include "TestRig.h"

class TempoTests final : public juce::UnitTest
{
public:
    TempoTests() : UnitTest ("Tempo", "Tempo") {}

    void runTest() override
    {
        testMap();
        testNotesKeepTheirBars();
        testMoving();
        testClicksAndNotes();
        testPlayHead();
        testFiles();
    }

private:
    static std::vector<TempoChange> randomChanges (juce::Random& r)
    {
        std::vector<TempoChange> c;
        for (int bar = 1 + r.nextInt (4); c.size() < 6; bar += 1 + r.nextInt (6))
            c.push_back ({ bar, { 40.0 + r.nextInt (2000) * 0.1, 2 + r.nextInt (7), r.nextBool() ? 4 : 8 } });
        return c;
    }

    void testMap()
    {
        beginTest ("Samples, quarter notes and bars convert back and forth");
        const TempoMap m ({ 120.0, 4, 4 }, { { 2, { 60.0, 3, 4 } }, { 4, { 120.0, 6, 8 } } }, 48000.0);
        expectWithinAbsoluteError (m.barToSample (2), 192000.0, 1.0e-6);                      // two bars of 2 s
        expectWithinAbsoluteError (m.barToSample (3), 192000.0 + 144000.0, 1.0e-6);           // one of 3 s
        expectWithinAbsoluteError (m.barToSample (5), 192000.0 + 288000.0 + 72000.0, 1.0e-6); // two of 3 s, one of 1.5 s
        expectWithinAbsoluteError (m.toQuarter (192000.0 + 48000.0), 9.0, 1.0e-9);
        expectWithinAbsoluteError (m.toSample (-1.0), -24000.0, 1.0e-6);
        expectEquals (m.barAt (191999.0), (int64) 1);
        expectEquals (m.barAt (192000.0), (int64) 2);
        expectWithinAbsoluteError (m.nextBar (192000.0), 192000.0, 1.0e-6);
        expectWithinAbsoluteError (m.nextBar (192001.0), 336000.0, 1.0e-6);

        juce::Random random (581);
        for (int i = 0; i < 200; ++i)
        {
            const TempoMap r ({ 40.0 + random.nextInt (200), 4, 4 }, randomChanges (random), 44100.0);
            double last = -1.0e9;
            for (int k = 0; k < 50; ++k)
            {
                const double q = random.nextDouble() * 150.0, s = r.toSample (q);
                expectWithinAbsoluteError (r.toQuarter (s), q, 1.0e-6);
                const double line = r.barToSample (k);
                expect (line > last);
                last = line;
                expectEquals (r.barAt (std::ceil (line)), (int64) k);
            }
        }

        beginTest ("Snapping and the clock restart at each change");
        const TimeGrid g (m, 1.0), bars (m, -1.0);
        expectEquals (g.snap (192000 + 30000), (int64) 192000 + 48000);                       // a beat is now a second
        expectEquals (g.snap (191000), (int64) 192000);
        expectEquals (bars.snap (192000 + 80000), (int64) 192000 + 144000);
        expectEquals (g.toText (192000 + 48000), juce::String ("3.2.00"));
        expectEquals (g.toText (192000 + 288000 + 12000), juce::String ("5.2.00"));           // eighths now
    }

    static ClipData midi (int64 start, int64 length)
    {
        ClipData c;
        c.id = juce::Uuid().toString();
        c.start = start; c.length = length;
        for (int i = 0; i < 16; ++i) c.notes.push_back ({ i * 0.5, 0.25, 60 + i, 100 });
        return c;
    }

    static std::vector<double> quartersOf (const SessionData& d, const TrackData& t)
    {
        std::vector<double> q;
        const auto map = d.getTempoMap();
        const auto sequence = MidiSequence::build (t, map);
        for (auto& e : sequence->events) q.push_back (map.toQuarter ((double) e.position));
        return q;
    }

    void testNotesKeepTheirBars()
    {
        beginTest ("However the tempo changes, notes keep their bars, audio keeps its time, and undo is exact");
        Rig rig;
        rig.session.edit ("Build", [] (SessionData& d)
        {
            d.sampleRate = 48000.0;
            TrackData notes, audio;
            notes.id = "notes"; notes.isInstrument = true;
            auto c = midi (48000, 192000);
            c.start += 24000; c.length -= 24000; c.sourceOffset = 24000;                      // trimmed by a quarter
            notes.clips.push_back (c);
            notes.automation.push_back ({ "gain", true, { { 96000, -6.0f } } });
            audio.id = "audio";
            ClipData a; a.file = "x.wav"; a.start = 100000; a.length = 5000; a.fileLength = 5000;
            audio.clips.push_back (a);
            d.tracks = { notes, audio };
            d.loop = { 48000, 96000 };
        });
        const auto before = quartersOf (rig.session.getData(), rig.session.getData().tracks[0]);
        const auto original = juce::JSON::toString (rig.session.getData().toVar());
        expect (! before.empty());
        juce::Random random (7);
        for (int i = 0; i < 60; ++i)
        {
            const auto changes = randomChanges (random);
            const Tempo first { 50.0 + random.nextInt (200), 4, 4 };
            rig.session.edit ("Tempo", [&] (SessionData& d) { edit::setTempo (d, first, changes); });
            const auto& d = rig.session.getData();
            const auto now = quartersOf (d, d.tracks[0]);
            expectEquals (now.size(), before.size());
            double worst = 0.0;
            for (size_t k = 0; k < juce::jmin (now.size(), before.size()); ++k) worst = juce::jmax (worst, std::abs (now[k] - before[k]));
            expect (worst < 0.003, juce::String (worst, 6));                                  // rounding to samples adds up a little over 60 edits
            expectEquals (d.tracks[1].clips[0].start, (int64) 100000);
            expectWithinAbsoluteError (d.getTempoMap().toQuarter ((double) d.loop.end), 4.0, 0.003);
            expectWithinAbsoluteError (d.getTempoMap().toQuarter ((double) d.tracks[0].automation[0].points[0].position), 4.0, 0.003);
        }
        for (int i = 0; i < 60; ++i) rig.session.undo();
        expectEquals (juce::JSON::toString (rig.session.getData().toVar()), original);

        rig.session.edit ("Add", [] (SessionData& d) { edit::putTempoChange (d, 4, Tempo { 90.0, 3, 4 }); edit::putTempoChange (d, 2, Tempo { 150.0, 4, 4 }); });
        expectEquals ((int) rig.session.getData().tempoChanges.size(), 2);
        rig.session.edit ("At", [] (SessionData& d) { edit::setTempoAt (d, 3, Tempo { 151.0, 4, 4 }); });
        expectEquals (rig.session.getData().tempoChanges[0].tempo.bpm, 151.0);
        SessionData back;
        expect (SessionData::fromVar (rig.session.getData().toVar(), back).wasOk());
        expect (back.tempoChanges == rig.session.getData().tempoChanges);
        rig.session.edit ("Remove", [] (SessionData& d) { edit::putTempoChange (d, 2, {}); });
        expectEquals (rig.session.getData().tempoChanges[0].bar, 4);
    }

    void testMoving()
    {
        beginTest ("A MIDI clip moved or copied into another tempo keeps its rhythm");
        SessionData d;
        d.sampleRate = 48000.0;
        d.tempoChanges = { { 4, { 60.0, 4, 4 } } };                    // from 8 seconds
        d.tracks.emplace_back();
        d.tracks[0].isInstrument = true;
        d.tracks[0].clips.push_back (midi (96000, 96000));             // one bar of 2 s
        const auto id = d.tracks[0].clips[0].id;
        edit::move (d, { id }, 384000 - 96000, 0);
        expectEquals (d.tracks[0].clips[0].start, (int64) 384000);
        expectEquals (d.tracks[0].clips[0].length, (int64) 192000);
        edit::Selection s;
        edit::paste (d, edit::copy (d, { id }), 0, 0, s);
        expectEquals (d.tracks[0].clips[1].length, (int64) 96000);
        const auto q = quartersOf (d, d.tracks[0]);
        for (auto x : q) expectWithinAbsoluteError (std::abs (x * 4.0 - std::round (x * 4.0)), 0.0, 1.0e-3);
    }

    void testClicksAndNotes()
    {
        beginTest ("The click lands on every beat through tempo changes, at any buffer size");
        for (int n : { 64, 480, 1024 })
        {
            Rig rig;
            rig.session.edit ("Tempo", [] (SessionData& d)
            {
                d.sampleRate = 48000.0;
                d.tempo = { 131.0, 4, 4 };
                d.tempoChanges = { { 1, { 97.3, 3, 4 } }, { 3, { 180.0, 7, 8 } } };
            });
            rig.session.setMetronome (true);
            for (auto& c : rig.captured) c.clear();
            rig.clock = 0;
            expect (rig.session.play (0).wasOk());
            rig.waitUntilPlaying (n);
            const auto map = rig.session.getData().getTempoMap();
            const auto length = (int64) map.barToSample (5);
            while (rig.engine.getPosition() < length) rig.block (n);
            const auto origin = rig.clock - rig.engine.getPosition();
            const auto& heard = rig.captured[0];

            std::vector<int64> expected, found;
            for (int bar = 0; bar < 5; ++bar)
            {
                const auto& t = map.atBar (bar).tempo;
                for (int b = 0; b < t.beats; ++b) expected.push_back (std::llround (map.barToSample (bar) + b * t.samplesPerBeat (48000.0)));
            }
            for (int64 i = 0; i < length - 100; ++i)
            {
                // A click starts from exactly zero after silence
                const auto at = (size_t) (origin + i);
                if (std::abs (heard[at + 1]) > 0.01f && std::abs (heard[at]) < 1.0e-6f && (at == 0 || std::abs (heard[at - 1]) < 0.01f)) found.push_back (i);
            }
            expect (found == expected, juce::String ((int) found.size()) + " clicks, " + juce::String ((int) expected.size()) + " expected");
            rig.stopAndSettle();
        }
    }

    void testPlayHead()
    {
        beginTest ("Plugins are told the right tempo and beat");
        Rig rig;
        rig.session.edit ("Tempo", [] (SessionData& d) { d.sampleRate = 48000.0; d.tempo = { 120.0, 4, 4 }; d.tempoChanges = { { 1, { 60.0, 3, 4 } } }; });
        expect (rig.session.play (0).wasOk());
        rig.waitUntilPlaying();
        const auto map = rig.session.getData().getTempoMap();
        int checked = 0;
        while (rig.engine.getPosition() < 400000)
        {
            const auto at = rig.engine.getPosition();
            rig.block (256);
            const auto info = rig.engine.getPlayHead().getPosition();
            if (! info || *info->getTimeInSamples() < at) continue;
            const auto s = (double) *info->getTimeInSamples();
            if (std::abs (*info->getPpqPosition() - map.toQuarter (s)) > 1.0e-6) { expect (false, "beat"); break; }
            if (! juce::exactlyEqual (*info->getBpm(), s < 96000.0 ? 120.0 : 60.0) || info->getTimeSignature()->numerator != (s < 96000.0 ? 4 : 3)) { expect (false, "tempo"); break; }
            const double bar = map.toQuarter (map.barToSample (map.barAt (s)));
            if (std::abs (*info->getPpqPositionOfLastBarStart() - bar) > 1.0e-6) { expect (false, "bar"); break; }
            ++checked;
        }
        expect (checked > 1000, juce::String (checked));
        rig.stopAndSettle();
    }

    void testFiles()
    {
        beginTest ("A MIDI file carries the tempo changes, and damaged ones in a session are dropped");
        SessionData d;
        d.sampleRate = 48000.0;
        d.tempoChanges = { { 2, { 60.0, 3, 4 } } };
        const auto f = juce::File::createTempFile ("mid");
        expect (SessionController::exportMidiFile (midi (96000, 300000), d.getTempoMap(), f).wasOk());
        juce::MidiFile m;
        juce::FileInputStream in (f);
        expect (m.readFrom (in));
        juce::MidiMessageSequence tempos;
        m.findAllTempoEvents (tempos);
        expectEquals (tempos.getNumEvents(), 2);
        if (tempos.getNumEvents() == 2)
        {
            expectWithinAbsoluteError (tempos.getEventPointer (1)->message.getTimeStamp(), 4 * 960.0, 0.1);
            expectWithinAbsoluteError (tempos.getEventPointer (1)->message.getTempoSecondsPerQuarterNote(), 1.0, 1.0e-6);
        }
        f.deleteFile();

        auto v = d.toVar();
        expectEquals ((int) v["formatVersion"], 3);
        v.getDynamicObject()->setProperty ("tempoChanges", juce::JSON::parse ("[[3,100,4,4],[2,90,4,4],[9,99999,400,0],[-4,1,1,1],\"x\"]"));
        SessionData back;
        v.getDynamicObject()->setProperty ("tracks", juce::JSON::parse (R"([{"id":"a","instrument":{},"clips":[{"notes":[1,"x",[],[1,2]]},7],"automation":[{"target":"gain","points":[3,[1]]},"y"],"takes":[4]},5])"));
        expect (SessionData::fromVar (v, back).wasOk());
        expectEquals ((int) back.tempoChanges.size(), 2);
        expectEquals (back.tempoChanges[1].tempo.bpm, 400.0);
        d.tempoChanges.clear();
        expectEquals ((int) d.toVar()["formatVersion"], 2);
    }
};

static TempoTests tempoTests;
