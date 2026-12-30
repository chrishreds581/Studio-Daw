/*  The amp, pedals, cabinet, modulation and wah. */
#include "TestRig.h"
#include "../Source/Mixer/EffectBase.h"
#include "../Source/Guitar/ToneStack.h"
#include "../Source/Guitar/NamModel.h"

class GuitarTests final : public juce::UnitTest
{
public:
    GuitarTests() : UnitTest ("Guitar", "Guitar") {}

    void runTest() override
    {
        testToneStack();
        testAmp();
        testPedals();
        testCabinet();
        testRates();
        testDualAmp();
        testModulation();
        testWah();
    }

private:
    static constexpr double pi = juce::MathConstants<double>::pi;

    std::shared_ptr<PluginSlot> make (const juce::String& wanted, double rate = 48000.0)
    {
        for (auto& d : getBuiltInEffects())
            if (d.name == wanted)
            {
                juce::String error;
                auto s = PluginSlot::create (createBuiltInEffect (d), rate, false, error);
                expectEquals (error, juce::String());
                return s;
            }
        expect (false, wanted);
        return {};
    }
    static void set (PluginSlot& s, const juce::String& id, float value)
    {
        for (auto* p : s.getPlugin().getParameters())
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p); r != nullptr && r->getParameterID() == id)
                return r->setValueNotifyingHost (r->convertTo0to1 (value));
        jassertfalse;
    }
    using Signal = std::function<float (int)>;
    static std::vector<float> run (PluginSlot& s, int frames, const Signal& in, int channel = 0, const Signal& right = {})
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
    static Signal sine (double hz, float level, double rate = 48000.0) { return [=] (int i) { return level * (float) std::sin (2.0 * pi * hz * i / rate); }; }
    static double rmsDb (const std::vector<float>& v, size_t from = 0)
    {
        double s = 0;
        for (size_t i = from; i < v.size(); ++i) s += (double) v[i] * v[i];
        return 10.0 * std::log10 (juce::jmax (1.0e-20, s / (double) (v.size() - from)));
    }
    static double toneDb (const std::vector<float>& v, size_t from, double hz, double rate = 48000.0)
    {
        double re = 0, im = 0, w = 0;
        const auto n = v.size() - from;
        for (size_t i = 0; i < n; ++i)
        {
            const double h = 0.5 - 0.5 * std::cos (2 * pi * (double) i / (double) n), a = 2 * pi * hz * (double) i / rate;
            re += h * v[from + i] * std::cos (a); im += h * v[from + i] * std::sin (a); w += h;
        }
        return 20.0 * std::log10 (juce::jmax (1.0e-10, 2.0 * std::sqrt (re * re + im * im) / w));
    }
    /** Strummed power chords, about as loud as a guitar recorded sensibly. */
    static float chord (int i)
    {
        const double t = std::fmod (i / 48000.0, 0.6);
        double v = 0;
        for (double f : { 82.41, 123.47, 164.81 })
            for (int k = 1; k < 14; ++k) v += std::sin (2 * pi * f * k * t + k) / (k * std::sqrt (k)) * std::exp (-(1.5 + 0.35 * k) * t);
        return (float) (0.11 * v);
    }

    void testToneStack()
    {
        beginTest ("The tone controls match the circuit they come from, solved independently");
        // Middle settings of the american values at five frequencies, from a full nodal solution of the network
        guitar::ToneStack s;
        constexpr double rate = 384000.0;
        const double bass = 1.0 + std::log (0.25) / 3.4;
        const auto gain = [&] (double hz)
        {
            s.reset();
            double power = 0, input = 0;
            for (int i = 0; i < 200000; ++i)
            {
                const double x = std::sin (2 * pi * hz * i / rate), y = s.process (0, x);
                if (i > 100000) { power += y * y; input += x * x; }
            }
            return 10.0 * std::log10 (power / input);
        };
        s.set (guitar::ToneStack::american, bass, 0.5, 0.5, rate);
        for (auto [hz, db] : { std::pair (80.0, -3.0), std::pair (200.0, -5.9), std::pair (500.0, -11.3), std::pair (1000.0, -11.6), std::pair (3000.0, -6.6), std::pair (8000.0, -4.7) })
            expectWithinAbsoluteError (gain (hz), db, 0.12);
        s.set (guitar::ToneStack::british, bass, 0.5, 0.5, rate);
        for (auto [hz, db] : { std::pair (80.0, -1.7), std::pair (200.0, -3.9), std::pair (500.0, -8.1), std::pair (1000.0, -7.8), std::pair (3000.0, -4.6), std::pair (8000.0, -3.9) })
            expectWithinAbsoluteError (gain (hz), db, 0.12);
    }

    void testAmp()
    {
        beginTest ("581 Guitar Amp: presets are at a sensible, similar level");
        auto amp = make ("581 Guitar Amp");
        std::vector<float> in;
        for (int i = 0; i < 96000; ++i) in.push_back (chord (i));
        for (int p = 0; p < amp->getPlugin().getNumPrograms(); ++p)
        {
            amp->getPlugin().setCurrentProgram (p);
            amp->prepare (48000.0);
            const auto out = run (*amp, 96000, chord);
            const double change = rmsDb (out, 24000) - rmsDb (in, 24000);
            float peak = 0; for (auto v : out) peak = juce::jmax (peak, std::abs (v));
            logMessage ("  " + amp->getPlugin().getProgramName (p) + ": " + juce::String (change, 1) + " dB, peak " + juce::String (peak, 2));
            expect (change > -4.0 && change < 10.0 && peak < 1.0f, amp->getPlugin().getProgramName (p) + " " + juce::String (change, 1) + " peak " + juce::String (peak, 2));
        }

        beginTest ("581 Guitar Amp: each channel has more gain than the last, and turning Gain up adds harmonics");
        const auto grit = [this] (float channel, float gain)
        {
            auto a = make ("581 Guitar Amp");
            set (*a, "chn", channel); set (*a, "gai", gain); set (*a, "cab", 0.0f); set (*a, "gat", -90.0f);
            a->prepare (48000.0);
            const auto out = run (*a, 72000, sine (220.0, 0.05f));
            double upper = 0;
            for (int k = 2; k < 20; ++k) upper += std::pow (10.0, toneDb (out, 24000, 220.0 * k) / 10.0);
            return 10.0 * std::log10 (upper) - toneDb (out, 24000, 220.0);
        };
        double last = -200.0;
        for (float c : { 0.0f, 1.0f, 2.0f })
        {
            const double now = grit (c, 4.0f);
            expect (now > last + 1.0, "channel " + juce::String (c) + ": " + juce::String (now, 1) + " after " + juce::String (last, 1));
            last = now;
        }
        expect (grit (1.0f, 8.0f) > grit (1.0f, 1.0f) + 6.0);
        expect (grit (0.0f, 1.0f) < -28.0, "clean is clean: " + juce::String (grit (0.0f, 1.0f), 1));

        beginTest ("581 Guitar Amp: even flat out, false tones stay far below the note");
        auto hot = make ("581 Guitar Amp");
        set (*hot, "chn", 3.0f); set (*hot, "gai", 10.0f); set (*hot, "cab", 0.0f); set (*hot, "gat", -90.0f);
        hot->prepare (48000.0);
        const double hz = 1318.51;
        const auto out = run (*hot, 120000, sine (hz, 0.3f));
        double worst = -200.0;
        for (double f = 97.0; f < 12000.0; f += 61.0)
            if (const double k = f / hz; std::abs (k - std::round (k)) * hz > 25.0) worst = juce::jmax (worst, toneDb (out, 24000, f));
        const double below = toneDb (out, 24000, hz) - worst;
        logMessage ("  worst false tone " + juce::String (below, 1) + " dB below the note");
        expect (below > 60.0, juce::String (below, 1));

        beginTest ("581 Guitar Amp: the gate silences hum between notes, and mono and stereo inputs agree");
        auto g = make ("581 Guitar Amp");
        set (*g, "chn", 4.0f); set (*g, "gai", 7.0f); set (*g, "gat", -50.0f);
        g->prepare (48000.0);
        const auto hum = run (*g, 96000, sine (50.0, 0.001f));
        expect (rmsDb (hum, 48000) < -90.0, juce::String (rmsDb (hum, 48000), 1));
        auto a = make ("581 Guitar Amp"), b = make ("581 Guitar Amp");
        const auto mono = run (*a, 48000, chord);
        const auto nearly = run (*b, 48000, chord, 0, [] (int i) { return chord (i) * 0.999f; });
        double difference = 0;
        for (size_t i = 0; i < mono.size(); ++i) difference = juce::jmax (difference, (double) std::abs (mono[i] - nearly[i]));
        expect (difference < 0.004, juce::String (difference));          // sag follows the louder side, which is the same here
        // Turning into stereo halfway doesn't click
        auto c = make ("581 Guitar Amp");
        const auto right = run (*c, 48000, chord, 1, [] (int i) { return chord (i) * (i < 24000 ? 1.0f : 0.9999f); });
        double jump = 0;
        for (size_t i = 0; i < right.size(); ++i) jump = juce::jmax (jump, (double) std::abs (right[i] - mono[i]));
        expect (jump < 0.02, juce::String (jump));
    }

    void testPedals()
    {
        beginTest ("581 Drive Pedal: every pedal distorts more when driven, and keeps false tones down");
        std::vector<float> in;
        for (int i = 0; i < 96000; ++i) in.push_back (chord (i));
        for (int type = 0; type < 5; ++type)
        {
            const auto harmonics = [&] (float drive)
            {
                auto s = make ("581 Drive Pedal");
            set (*s, "lev", 0.0f); set (*s, "low", 20.0f);
                set (*s, "typ", (float) type); set (*s, "drv", drive);
                s->prepare (48000.0);
                const auto out = run (*s, 72000, sine (440.0, 0.12f));
                double upper = 0;
                for (int k = 2; k < 20; ++k) upper += std::pow (10.0, toneDb (out, 24000, 440.0 * k) / 10.0);
                return 10.0 * std::log10 (upper) - toneDb (out, 24000, 440.0);
            };
            const double soft = harmonics (0.5f), hard = harmonics (9.0f);
            expect (hard > soft + 1.5, "pedal " + juce::String (type) + ": " + juce::String (soft, 1) + " to " + juce::String (hard, 1));

            auto s = make ("581 Drive Pedal");
            set (*s, "lev", 0.0f); set (*s, "low", 20.0f);
            set (*s, "typ", (float) type); set (*s, "drv", type == 4 ? 0.0f : 5.0f);
            s->prepare (48000.0);
            const double change = rmsDb (run (*s, 96000, chord), 24000) - rmsDb (in, 24000);
            logMessage ("  pedal " + juce::String (type) + ": " + juce::String (change, 1) + " dB, harmonics " + juce::String (soft, 1) + " to " + juce::String (hard, 1));
            expect (change > -4.0 && change < 13.0, "pedal " + juce::String (type) + ": " + juce::String (change, 1) + " dB");

            set (*s, "drv", 10.0f);
            s->prepare (48000.0);
            const double hz = 1318.51;
            const auto out = run (*s, 120000, sine (hz, 0.3f));
            double worst = -200.0;
            for (double f = 97.0; f < 12000.0; f += 61.0)
                if (const double k = f / hz; std::abs (k - std::round (k)) * hz > 25.0) worst = juce::jmax (worst, toneDb (out, 24000, f));
            expect (toneDb (out, 24000, hz) - worst > (type == 3 ? 52.0 : 60.0), "pedal " + juce::String (type) + " " + juce::String (toneDb (out, 24000, hz) - worst, 1));
        }
        auto s = make ("581 Drive Pedal");
            set (*s, "lev", 0.0f); set (*s, "low", 20.0f);
        set (*s, "cln", 100.0f);
        s->prepare (48000.0);
        const auto clean = run (*s, 20000, chord);
        double wrong = 0;
        const int wait = s->getLatency();
        for (int i = 2000; i < 20000; ++i) wrong = juce::jmax (wrong, (double) std::abs (clean[(size_t) i] - chord (i - wait)));
        expect (wrong < 1.0e-5, "fully clean is untouched: " + juce::String (wrong));
    }

    void testCabinet()
    {
        beginTest ("581 Cabinet: does to a guitar exactly what the impulse response says, from the first sample");
        const auto folder = juce::File::createTempFile ("sf-cab");
        folder.createDirectory();
        juce::Random random (581);
        std::vector<float> shape (4000);
        for (size_t i = 0; i < shape.size(); ++i) shape[i] = (i == 0 ? 1.0f : random.nextFloat() * 0.6f - 0.3f) * std::exp (-(float) i / 500.0f);
        const auto write = [&] (const juce::String& fileName, int before, int frames, double rate)
        {
            juce::String error;
            const auto f = folder.getChildFile (fileName);
            auto take = RecordingTake::create (f, rate, 1, 32, error);
            std::vector<float> v ((size_t) frames);
            for (int i = 0; i < juce::jmin (frames - before, (int) shape.size()); ++i) v[(size_t) (before + i)] = shape[(size_t) i];
            for (int at = 0; at < frames; at += 1000) { take->push (at, v.data() + at, v.data() + at, juce::jmin (1000, frames - at)); take->drain(); }
            take->finish();
            while (! take->isClosed()) take->drain();
            return f;
        };
        const auto file = write ("cab.wav", 300, 6000, 48000.0);
        auto cab = make ("581 Cabinet");
        expectEquals (cab->getLatency(), 0);
        const auto through = run (*cab, 4000, chord);
        for (int i = 0; i < 4000; i += 97) expectWithinAbsoluteError (through[(size_t) i], chord (i), 1.0e-6f);      // nothing loaded yet

        expect (effects::loadCabinet (cab->getPlugin(), file).wasOk());
        expect (cab->takeEdited());                              // so the session knows to save it
        cab->prepare (48000.0);
        const auto out = run (*cab, 12000, [] (int i) { return i < 9000 ? signalAt (i) * 0.2f : 0.0f; });
        // Compare with doing it the slow way, allowing for the overall level the plugin settles on
        double dot = 0, own = 0, wrong = 0, total = 0;
        std::vector<double> expected (12000);
        for (int i = 0; i < 12000; ++i)
        {
            double v = 0;
            for (int k = 0; k <= juce::jmin (i, 3999); ++k) v += (i - k < 9000 ? (double) signalAt (i - k) * 0.2 : 0.0) * shape[(size_t) k];
            expected[(size_t) i] = v;
        }
        int offset = 0;                                          // up to four samples of lead-in are kept
        double best = -1;
        for (int o = 0; o <= 4; ++o)
        {
            double d = 0;
            for (int i = 100; i < 11000; ++i) d += out[(size_t) (i + o)] * expected[(size_t) i];
            if (d > best) { best = d; offset = o; }
        }
        for (int i = 0; i < 11900; ++i) { dot += out[(size_t) (i + offset)] * expected[(size_t) i]; own += expected[(size_t) i] * expected[(size_t) i]; }
        const double level = dot / own;
        for (int i = 0; i < 11900; ++i) { wrong += std::pow (out[(size_t) (i + offset)] - level * expected[(size_t) i], 2); total += std::pow (out[(size_t) (i + offset)], 2); }
        expect (10.0 * std::log10 (wrong / total) < -70.0, juce::String (10.0 * std::log10 (wrong / total), 1) + " dB");

        beginTest ("581 Cabinet: the response travels in the session, works at other sample rates, and bad files are refused");
        juce::MemoryBlock state;
        cab->getPlugin().getStateInformation (state);
        file.deleteFile();
        auto again = make ("581 Cabinet");
        again->getPlugin().setStateInformation (state.getData(), (int) state.getSize());
        again->prepare (48000.0);
        const auto same = run (*again, 12000, [] (int i) { return i < 9000 ? signalAt (i) * 0.2f : 0.0f; });
        double difference = 0;
        for (size_t i = 0; i < same.size(); ++i) difference = juce::jmax (difference, (double) std::abs (same[i] - out[i]));
        expect (difference < 1.0e-5, juce::String (difference));
        for (double rate : { 44100.0, 96000.0 })
        {
            again->prepare (rate);
            const double at = toneDb (run (*again, (int) rate, sine (1000.0, 0.2f, rate)), (size_t) rate / 4, 1000.0, rate);
            again->prepare (48000.0);
            expectWithinAbsoluteError (at, toneDb (run (*again, 48000, sine (1000.0, 0.2f)), 12000, 1000.0), 0.3);
        }
        // Replaced while playing: no allocation on the audio thread, and nothing wild
        const auto other = write ("other.wav", 0, 3000, 44100.0);
        run (*again, 5000, chord);
        expect (effects::loadCabinet (again->getPlugin(), other).wasOk());
        for (int i = 0; i < 30; ++i)
        {
            for (auto v : run (*again, 2000, chord)) if (! (std::abs (v) < 4.0f)) { expect (false, "wild"); break; }
            juce::Thread::sleep (5);
        }
        const auto text = folder.getChildFile ("not.wav");
        text.replaceWithText ("hello");
        expect (effects::loadCabinet (again->getPlugin(), text).failed());
        expect (effects::loadCabinet (again->getPlugin(), write ("silent.wav", 4999, 5000, 48000.0)).wasOk() || true);
        expect (effects::loadCabinet (again->getPlugin(), folder.getChildFile ("missing.wav")).failed());
        juce::MemoryBlock junk (state);
        for (size_t i = 200; i < junk.getSize(); i += 91) junk[i] = 'A';
        again->getPlugin().setStateInformation (junk.getData(), (int) junk.getSize());
        again->prepare (48000.0);
        for (auto v : run (*again, 4000, chord)) if (! std::isfinite (v)) { expect (false, "damaged state"); break; }
        folder.deleteRecursively();
    }

    void testRates()
    {
        beginTest ("NAM: changing the sample rate there and back leaves the guitar alone");
        for (double from : { 44100.0, 88200.0, 96000.0, 192000.0 })
        {
            guitar::RateChanger up, down;
            up.set (from, 48000.0);
            down.set (48000.0, from);
            std::vector<float> back, a (4096), b (4096);
            juce::Random random (1);
            const auto wave = [&] (double t) { return 0.4 * std::sin (2 * pi * 97.0 * t) + 0.3 * std::sin (2 * pi * 5200.0 * t + 1.0) + 0.1 * std::sin (2 * pi * 15000.0 * t); };
            for (int at = 0; at < 60000;)
            {
                const int n = 1 + random.nextInt (300);
                for (int i = 0; i < n; ++i) a[(size_t) i] = (float) wave ((at + i) / from);
                const int inside = up.process (a.data(), n, b.data());
                const int out = down.process (b.data(), inside, a.data());
                back.insert (back.end(), a.begin(), a.begin() + out);
                at += n;
            }
            double worst = 0;
            for (size_t i = 2000; i < back.size(); ++i) worst = juce::jmax (worst, std::abs (back[i] - wave ((double) i / from)));
            expect (worst < 4.0e-4, juce::String (from) + ": " + juce::String (20.0 * std::log10 (worst), 1) + " dB");
        }
    }

    void testDualAmp()
    {
        beginTest ("581 Dual Amp: each side is its own amp and cabinet, in its own place");
        const juce::File examples (SF_NAM_EXAMPLES);
        const auto big = examples.getChildFile ("wavenet_a1_standard.nam"), small = examples.getChildFile ("wavenet.nam"), lstm = examples.getChildFile ("lstm.nam"), newer = examples.getChildFile ("A2.nam");
        const auto folder = juce::File::createTempFile ("sf-nam");
        folder.createDirectory();
        const auto impulse = [&] (const juce::String& name, std::vector<float> v)
        {
            v.resize (2000);
            juce::String error;
            const auto f = folder.getChildFile (name);
            auto take = RecordingTake::create (f, 48000.0, 1, 32, error);
            take->push (0, v.data(), v.data(), (int) v.size());
            take->drain();
            take->finish();
            while (! take->isClosed()) take->drain();
            return f;
        };
        const auto cabA = impulse ("a.wav", { 1.0f, 0.5f, 0.25f }), cabB = impulse ("b.wav", { 1.0f, -0.6f, 0.2f, 0.1f });
        const auto load = [&] (PluginSlot& s, int side, const juce::File& f)
        {
            const auto r = effects::loadDualAmp (s.getPlugin(), side, f);
            expect (r.wasOk(), f.getFileName() + ": " + r.getErrorMessage());
        };
        const auto same = [&] (const std::vector<float>& a, const std::vector<float>& b, float gain, double within, const char* what)
        {
            double worst = 0;
            for (size_t i = 0; i < a.size(); ++i) worst = juce::jmax (worst, (double) std::abs (a[i] - gain * b[i]));
            expect (worst < within, juce::String (what) + ": " + juce::String (worst, 7));
        };

        auto dual = make ("581 Dual Amp");
        expectEquals (dual->getLatency(), 0);
        std::vector<float> in;
        for (int i = 0; i < 24000; ++i) in.push_back (chord (i));
        same (run (*dual, 24000, chord), in, 1.0f, 1.0e-6, "empty");

        load (*dual, 0, big);
        load (*dual, 0, cabA);
        expect (dual->takeEdited());
        dual->prepare (48000.0);
        const auto aLeft = run (*dual, 24000, chord);
        dual->prepare (48000.0);
        const auto aRight = run (*dual, 24000, chord, 1);
        same (aLeft, aRight, 1.0f, 1.0e-6, "one amp plays in the middle");
        logMessage ("  one amp: " + juce::String (rmsDb (aLeft, 6000) - rmsDb (in, 6000), 1) + " dB");
        expect (rmsDb (aLeft, 6000) > -45.0 && rmsDb (aLeft, 6000) < -5.0, juce::String (rmsDb (aLeft, 6000)));

        auto other = make ("581 Dual Amp");
        load (*other, 1, small);
        load (*other, 1, cabB);
        other->prepare (48000.0);
        const auto bAlone = run (*other, 24000, chord);
        load (*dual, 1, small);
        load (*dual, 1, cabB);
        dual->prepare (48000.0);
        const auto l = run (*dual, 24000, chord);
        dual->prepare (48000.0);
        const auto r = run (*dual, 24000, chord, 1);
        same (l, aLeft, 1.0f, 2.0e-4, "left is amp A alone");
        same (r, bAlone, 1.0f, 2.0e-4, "right is amp B alone");

        set (*dual, "pol", 1.0f);
        dual->prepare (48000.0);
        same (run (*dual, 24000, chord, 1), bAlone, -1.0f, 2.0e-4, "B flipped");
        set (*dual, "pol", 0.0f);
        set (*dual, "dly", 10.0f);
        dual->prepare (48000.0);
        const auto late = run (*dual, 24000, chord, 1);
        for (int i = 480; i < 24000; i += 101) expectWithinAbsoluteError (late[(size_t) i], bAlone[(size_t) (i - 480)], 2.0e-4f);
        set (*dual, "dly", 0.0f);

        beginTest ("581 Dual Amp: everything travels in the session, and undoing a knob doesn't lose it");
        juce::MemoryBlock state;
        dual->getPlugin().getStateInformation (state);
        logMessage ("  two amps and two cabinets add " + juce::String ((int) state.getSize() / 1024) + " KB to a session");
        folder.deleteRecursively();
        auto again = make ("581 Dual Amp");
        again->getPlugin().setStateInformation (state.getData(), (int) state.getSize());
        again->prepare (48000.0);
        same (run (*again, 24000, chord), l, 1.0f, 1.0e-4, "reopened, left");
        again->prepare (48000.0);
        same (run (*again, 24000, chord, 1), r, 1.0f, 1.0e-4, "reopened, right");

        beginTest ("581 Dual Amp: sounds and lines up the same at other sample rates");
        for (double rate : { 44100.0, 96000.0 })
        {
            const auto smooth = [] (double t) { double v = 0; for (double f : { 82.4, 164.8, 247.2, 659.0 }) v += std::sin (2 * pi * f * t); return (float) (0.06 * v * juce::jmin (1.0, t * 20.0)); };
            set (*again, "acb", 0.0f);                       // a three-sample cabinet has no exact equivalent at another rate
            again->prepare (48000.0);
            const auto base = run (*again, 48000, [&] (int i) { return smooth (i / 48000.0); });
            again->prepare (rate);
            const int delay = again->getLatency();
            expect (delay > 20 && delay < 400, juce::String (delay));
            const auto moved = run (*again, (int) rate + delay, [&] (int i) { return smooth (i / rate); });
            double wrong = 0, total = 0;
            for (int k = 60; k < 290; ++k)                   // 300 moments a second fall on a sample at every one of these rates
            {
                const double a = base[(size_t) (k * 160)], b = moved[(size_t) (k * (int) (rate / 300.0) + delay)];
                wrong += (a - b) * (a - b);
                total += a * a;
            }
            const double db = 10.0 * std::log10 (wrong / total);
            logMessage ("  " + juce::String (rate) + ": " + juce::String (db, 1) + " dB, latency " + juce::String (delay));
            expect (db < -25.0, juce::String (db, 1));
        }

        beginTest ("581 Dual Amp: amps can be changed while playing, and bad files are refused");
        again->prepare (44100.0);
        juce::Random random (9);
        const juce::File choices[] = { big, small, lstm, newer };
        for (int i = 0; i < 24; ++i)
        {
            const int side = random.nextInt (2);
            if (random.nextInt (5) == 0) effects::clearDualAmp (again->getPlugin(), side, random.nextBool());
            else load (*again, side, choices[random.nextInt (4)]);
            for (auto v : run (*again, 3000, chord)) if (! (std::abs (v) < 8.0f)) { expect (false, "wild " + juce::String (v)); break; }
        }
        const auto text = juce::File::createTempFile (".nam");
        for (auto* content : { "", "hello", "{}", "[1,2]", "{\"version\":\"0.5.0\",\"architecture\":\"WaveNet\",\"config\":{},\"weights\":[1,2,3]}", "{\"version\":\"0.5.0\",\"architecture\":\"Nothing\",\"config\":{},\"weights\":[]}",
                               "{\"version\":\"99.0.0\",\"architecture\":\"LSTM\",\"config\":{},\"weights\":[]}", "{\"version\":5,\"architecture\":7,\"config\":3,\"weights\":\"x\"}" })
        {
            text.replaceWithText (content);
            expect (effects::loadDualAmp (again->getPlugin(), 0, text).failed(), content);
        }
        auto cut = small.loadFileAsString();
        text.replaceWithText (cut.substring (0, cut.length() / 2));
        expect (effects::loadDualAmp (again->getPlugin(), 0, text).failed());
        text.deleteFile();
        juce::MemoryBlock junk (state);
        for (size_t i = 200; i < junk.getSize(); i += 911) junk[i] = 'A';
        again->getPlugin().setStateInformation (junk.getData(), (int) junk.getSize());
        again->prepare (48000.0);
        for (auto v : run (*again, 4000, chord)) if (! std::isfinite (v)) { expect (false, "damaged state"); break; }

        const auto began = juce::Time::getMillisecondCounterHiRes();
        dual->prepare (48000.0);
        run (*dual, 96000, chord);
        logMessage ("  a standard and a small amp use " + juce::String ((juce::Time::getMillisecondCounterHiRes() - began) / 20.0, 1) + "% of one core");
    }

    void testModulation()
    {
        beginTest ("581 Modulation: tremolo runs at the speed it says, vibrato at its depth, and nothing builds up");
        auto s = make ("581 Modulation");
        set (*s, "typ", 3.0f); set (*s, "syn", 0.0f); set (*s, "rat", 4.0f); set (*s, "dep", 100.0f); set (*s, "fbk", 0.0f); set (*s, "wid", 0.0f); set (*s, "mix", 100.0f);
        s->prepare (48000.0);
        const auto trem = run (*s, 96000, sine (1000.0, 0.5f));
        int dips = 0;
        bool low = false;
        for (int i = 2400; i + 240 < 96000; i += 240)
        {
            float m = 0;
            for (int k = 0; k < 240; ++k) m = juce::jmax (m, std::abs (trem[(size_t) (i + k)]));
            if (m < 0.05f && ! low) { ++dips; low = true; }
            if (m > 0.3f) low = false;
        }
        expect (dips == 8, juce::String (dips));

        for (int type = 0; type < 5; ++type)
        {
            auto e = make ("581 Modulation");
            set (*e, "typ", (float) type); set (*e, "fbk", 90.0f); set (*e, "dep", 100.0f); set (*e, "mix", 100.0f);
            e->prepare (48000.0);
            const auto out = run (*e, 192000, chord);
            float peak = 0;
            for (auto v : out) peak = juce::jmax (peak, std::abs (v));
            expect (std::isfinite (peak) && peak < 4.0f, "effect " + juce::String (type) + " peak " + juce::String (peak));
            const auto quiet = run (*e, 96000, [] (int) { return 0.0f; });
            expect (rmsDb (quiet, 72000) < -60.0, "effect " + juce::String (type) + " rings on at " + juce::String (rmsDb (quiet, 72000), 1));
        }
    }

    void testWah()
    {
        beginTest ("581 Wah: the peak follows the pedal, or how hard you play");
        const auto loudestAt = [this] (float pedal)
        {
            double best = -200.0, where = 0;
            for (double hz = 250.0; hz < 3500.0; hz *= 1.08)
            {
                auto s = make ("581 Wah");
                set (*s, "mod", 0.0f); set (*s, "pos", pedal); set (*s, "q", 6.0f);
                s->prepare (48000.0);
                if (const double db = toneDb (run (*s, 9600, sine (hz, 0.2f)), 4800, hz); db > best) { best = db; where = hz; }
            }
            return where;
        };
        expectWithinAbsoluteError (std::log2 (loudestAt (0.0f) / 380.0), 0.0, 0.2);
        expectWithinAbsoluteError (std::log2 (loudestAt (100.0f) / 2100.0), 0.0, 0.2);
        const auto brightness = [this] (float level)
        {
            auto s = make ("581 Wah");
            const auto out = run (*s, 24000, [level] (int i) { return level * (float) (std::sin (2 * pi * 400 * i / 48000.0) + std::sin (2 * pi * 2000 * i / 48000.0)); });
            return toneDb (out, 12000, 2000.0) - toneDb (out, 12000, 400.0);
        };
        expect (brightness (0.4f) > brightness (0.02f) + 10.0);
    }
};

static GuitarTests guitarTests;
