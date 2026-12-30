/*  581 Amps: the chain of every amp and effect, by itself or as a plugin. */
#include "TestRig.h"
#include "../Source/Amps/RigEditor.h"

using sf::amps::RigProcessor;

class AmpsTests final : public juce::UnitTest
{
public:
    AmpsTests() : UnitTest ("581 Amps", "Amps") {}

    void runTest() override
    {
        testRigs();
        testEverything();
        testOrder();
        testSaving();
        testLayouts();
        testWindow();
        testFinishedPlugin();
    }

private:
    static constexpr double pi = juce::MathConstants<double>::pi;
    static float pluck (int i)
    {
        const double t = std::fmod (i / 48000.0, 0.5);
        double v = 0;
        for (int k = 1; k < 12; ++k) v += std::sin (2 * pi * 110.0 * k * t + k) / (k * std::sqrt (k)) * std::exp (-(2.0 + 0.4 * k) * t);
        return (float) (0.2 * v);
    }

    /** Plays it in uneven pieces, some bigger than the effects can take at once. */
    static std::vector<float> play (RigProcessor& p, int frames, int from = 0, const std::function<void (int)>& meanwhile = {})
    {
        std::vector<float> out;
        juce::Random random (4);
        juce::AudioBuffer<float> b (2, 3000);
        juce::MidiBuffer midi;
        for (int at = 0; at < frames;)
        {
            const int n = juce::jmin (1 + random.nextInt (random.nextInt (6) == 0 ? 3000 : 600), frames - at);
            juce::AudioBuffer<float> view (b.getArrayOfWritePointers(), 2, n);
            for (int i = 0; i < n; ++i) { view.setSample (0, i, pluck (from + at + i)); view.setSample (1, i, pluck (from + at + i)); }
            {
                const juce::ScopedValueSetter<bool> guard (insideCallback, true);
                p.processBlock (view, midi);
            }
            for (int i = 0; i < n; ++i) out.push_back (view.getSample (0, i));
            at += n;
            if (meanwhile != nullptr) meanwhile (at);
        }
        return out;
    }
    static double loudness (const std::vector<float>& v)
    {
        double sum = 0;
        for (size_t i = v.size() / 4; i < v.size(); ++i) sum += (double) v[i] * v[i];
        return 10.0 * std::log10 (juce::jmax (1.0e-12, sum / (double) (v.size() * 3 / 4)));
    }
    static float peak (const std::vector<float>& v) { float m = 0; for (float x : v) m = std::isfinite (x) ? juce::jmax (m, std::abs (x)) : 1.0e9f; return m; }

    void testRigs()
    {
        beginTest ("Every rig that comes with 581 Amps plays at a sensible level");
        RigProcessor p;
        p.setPlayConfigDetails (2, 2, 48000.0, 512);
        for (int i = 0; i < RigProcessor::getFactoryRigs().size(); ++i)
        {
            p.loadFactoryRig (i);
            p.prepareToPlay (48000.0, 512);
            expectEquals (p.getRigName(), RigProcessor::getFactoryRigs()[i]);
            const auto out = play (p, 72000);
            logMessage ("  " + p.getRigName() + ": " + juce::String (loudness (out), 1) + " dB, peak " + juce::String (peak (out), 2) + ", latency " + juce::String (p.getLatencySamples()));
            expect (peak (out) < 1.6f && loudness (out) > -40.0 && loudness (out) < -6.0, p.getRigName() + " " + juce::String (loudness (out), 1));
        }
    }

    void testEverything()
    {
        beginTest ("Every 581 effect can be added, and there is a limit");
        RigProcessor p;
        p.setPlayConfigDetails (2, 2, 48000.0, 512);
        p.prepareToPlay (48000.0, 512);
        for (auto& d : RigProcessor::getKinds())
        {
            while (! p.getBlocks().empty()) p.remove (0);
            expect (p.add (d.fileOrIdentifier, 0), d.name);
            expect (peak (play (p, 20000)) < 4.0f, d.name);
        }
        while (p.add ("581:eq", 99)) {}
        expectEquals ((int) p.getBlocks().size(), RigProcessor::most);
        expect (! p.add ("581:nothing", 0));

        beginTest ("With every block off, the guitar comes through untouched and on time");
        p.loadFactoryRig (0);
        for (int i = 0; i < (int) p.getBlocks().size(); ++i) p.setOn (i, false);
        p.prepareToPlay (48000.0, 512);
        const auto first = play (p, 20000);
        const auto out = play (p, 20000, 20000);
        const int delay = p.getLatencySamples();
        expect (delay > 0);
        for (int i = 0; i < 20000; i += 37) expectWithinAbsoluteError (out[(size_t) i], pluck (20000 + i - delay), 1.0e-5f);
    }

    void testOrder()
    {
        beginTest ("Blocks can be moved, added, removed and switched while playing");
        RigProcessor p;
        p.setPlayConfigDetails (2, 2, 48000.0, 512);
        p.loadFactoryRig (4);
        p.prepareToPlay (48000.0, 512);
        const auto kind = [&] (int i) { return p.getBlocks()[(size_t) i].kind; };
        const auto a = kind (0), b = kind (1), c = kind (2);
        p.setOn (0, false);
        p.move (0, 2);
        expect (kind (0) == b && kind (1) == c && kind (2) == a && ! p.isOn (2) && p.isOn (0));
        p.move (2, 0);
        expect (kind (0) == a && ! p.isOn (0) && p.isOn (2));

        juce::Random random (6);
        const auto out = play (p, 400000, 0, [&] (int)
        {
            const int count = (int) p.getBlocks().size();
            if (random.nextInt (4) != 0) return;
            switch (random.nextInt (4))
            {
                case 0: p.add (RigProcessor::getKinds()[(size_t) random.nextInt ((int) RigProcessor::getKinds().size())].fileOrIdentifier, random.nextInt (count + 1)); break;
                case 1: p.remove (random.nextInt (juce::jmax (1, count))); break;
                case 2: if (count > 1) p.move (random.nextInt (count), random.nextInt (count)); break;
                default: p.setOn (random.nextInt (RigProcessor::most), random.nextBool()); break;
            }
        });
        expect (peak (out) < 40.0f, juce::String (peak (out)));
    }

    void testSaving()
    {
        beginTest ("A rig file and a DAW's session both bring back the same sound");
        RigProcessor p, q;
        for (auto* each : { &p, &q }) { each->setPlayConfigDetails (2, 2, 48000.0, 512); each->prepareToPlay (48000.0, 512); }
        p.loadFactoryRig (1);
        const juce::File examples (SF_NAM_EXAMPLES);
        expect (sf::effects::loadDualAmp (p.getBlocks()[1].slot->getPlugin(), 0, examples.getChildFile ("wavenet_a1_standard.nam")).wasOk());
        expect (sf::effects::loadDualAmp (p.getBlocks()[1].slot->getPlugin(), 1, examples.getChildFile ("lstm.nam")).wasOk());
        p.setOn (0, true);
        p.input->setValueNotifyingHost (p.input->convertTo0to1 (3.0f));
        p.prepareToPlay (48000.0, 512);
        const auto before = play (p, 40000);

        juce::MemoryBlock state;
        p.getStateInformation (state);
        q.setStateInformation (state.getData(), (int) state.getSize());
        q.prepareToPlay (48000.0, 512);
        expectEquals (q.getRigName(), p.getRigName());
        const auto after = play (q, 40000);
        double worst = 0;
        for (size_t i = 0; i < before.size(); ++i) worst = juce::jmax (worst, (double) std::abs (before[i] - after[i]));
        expect (worst < 1.0e-4, juce::String (worst, 7));

        const auto file = juce::File::createTempFile (RigProcessor::rigExtension);
        expect (p.saveRig (file).wasOk());
        RigProcessor r;
        r.setPlayConfigDetails (2, 2, 48000.0, 512);
        r.input->setValueNotifyingHost (r.input->convertTo0to1 (3.0f));        // a rig leaves the input level alone
        expect (r.loadRig (file).wasOk());
        r.prepareToPlay (48000.0, 512);
        const auto third = play (r, 40000);
        worst = 0;
        for (size_t i = 0; i < before.size(); ++i) worst = juce::jmax (worst, (double) std::abs (before[i] - third[i]));
        expect (worst < 1.0e-4, juce::String (worst, 7));

        file.replaceWithText ("<OTHER/>");
        expect (r.loadRig (file).failed() && r.getBlocks().size() == p.getBlocks().size());
        file.replaceWithText ("nonsense");
        expect (r.loadRig (file).failed());
        file.replaceWithText ("<RIG581 tempo=\"nan\"><BLOCK kind=\"581:future\">x</BLOCK><BLOCK kind=\"581:eq\">!!</BLOCK></RIG581>");
        expect (r.loadRig (file).failed() && r.getBlocks().size() == 1);
        file.deleteFile();
    }

    void testLayouts()
    {
        beginTest ("Works on mono and stereo tracks, and the input choice picks the right input");
        RigProcessor p;
        for (auto [in, out] : { std::pair (1, 1), std::pair (1, 2), std::pair (2, 2) })
        {
            juce::AudioProcessor::BusesLayout layout;
            layout.inputBuses.add (juce::AudioChannelSet::canonicalChannelSet (in));
            layout.outputBuses.add (juce::AudioChannelSet::canonicalChannelSet (out));
            expect (p.setBusesLayout (layout));
            p.setRateAndBufferSizeDetails (48000.0, 512);
            p.loadFactoryRig (0);
            p.prepareToPlay (48000.0, 512);
            juce::AudioBuffer<float> b (juce::jmax (in, out), 512);
            juce::MidiBuffer midi;
            float loud = 0;
            for (int k = 0; k < 40; ++k)
            {
                b.clear();
                for (int c = 0; c < in; ++c) for (int i = 0; i < 512; ++i) b.setSample (c, i, pluck (k * 512 + i));
                p.processBlock (b, midi);
                for (int c = 0; c < out; ++c) loud = juce::jmax (loud, b.getMagnitude (c, 0, 512));
            }
            expect (loud > 0.05f && loud < 2.0f, juce::String (loud));
        }
        p.loadFactoryRig (RigProcessor::getFactoryRigs().indexOf ("Empty"));
        for (int choice = 0; choice < 3; ++choice)
        {
            p.source->setValueNotifyingHost (p.source->convertTo0to1 ((float) choice));
            p.prepareToPlay (48000.0, 512);
            juce::AudioBuffer<float> b (2, 512);
            juce::MidiBuffer midi;
            for (int i = 0; i < 512; ++i) { b.setSample (0, i, 0.25f); b.setSample (1, i, -0.5f); }
            p.processBlock (b, midi);
            expectWithinAbsoluteError (b.getSample (0, 500), choice == 2 ? -0.5f : 0.25f, 1.0e-6f);
            expectWithinAbsoluteError (b.getSample (1, 500), choice == 1 ? 0.25f : -0.5f, 1.0e-6f);
        }
    }

    void testWindow()
    {
        beginTest ("The window opens on every rig and closes cleanly");
        RigProcessor p;
        p.setPlayConfigDetails (2, 2, 48000.0, 512);
        p.prepareToPlay (48000.0, 512);
        for (int i = 0; i < RigProcessor::getFactoryRigs().size(); ++i)
        {
            p.loadFactoryRig (i);
            const std::unique_ptr<juce::AudioProcessorEditor> e (p.createEditorAndMakeActive());
            expect (e != nullptr && e->getWidth() >= 820);
            juce::Image picture (juce::Image::ARGB, e->getWidth(), e->getHeight(), true);
            juce::Graphics g (picture);
            e->paintEntireComponent (g, true);
            if (! p.getBlocks().empty()) p.remove (0);       // while its controls are on screen
        }
    }

    void testFinishedPlugin()
    {
        beginTest ("The finished VST3 loads in a DAW and plays a captured amp exactly like the app");
        juce::String step;
        try
        {
        step = "  making the rig"; logMessage (step);
        RigProcessor p;
        p.setPlayConfigDetails (2, 2, 48000.0, 512);
        p.loadFactoryRig (1);
        const juce::File examples (SF_NAM_EXAMPLES);
        for (auto [side, file] : { std::pair (0, "wavenet_a1_standard.nam"), std::pair (1, "A2.nam") })
            expect (sf::effects::loadDualAmp (p.getBlocks()[1].slot->getPlugin(), side, examples.getChildFile (file)).wasOk());
        step = "  preparing the rig"; logMessage (step);
        p.prepareToPlay (48000.0, 512);
        juce::MemoryBlock state, wrapped;
        p.getStateInformation (state);

        step = "  opening the VST3"; logMessage (step);
        juce::VST3PluginFormat format;
        juce::OwnedArray<juce::PluginDescription> found;
        format.findAllTypesForFile (found, SF_AMPS_PATH);
        expect (found.size() == 1 && found[0]->name == "581 Amps");
        if (found.isEmpty()) return;
        juce::String error;
        const auto plugin = format.createInstanceFromDescription (*found[0], 48000.0, 512, error);
        expect (plugin != nullptr, error);
        if (plugin == nullptr) return;
        step = "  handing the VST3 the rig"; logMessage (step);
        juce::XmlElement xml ("VST3PluginState");
        xml.createNewChildElement ("IComponent")->addTextElement (state.toBase64Encoding());
        juce::AudioProcessor::copyXmlToBinary (xml, wrapped);
        plugin->setPlayConfigDetails (2, 2, 48000.0, 512);
        plugin->setStateInformation (wrapped.getData(), (int) wrapped.getSize());
        plugin->prepareToPlay (48000.0, 512);

        step = "  playing both"; logMessage (step);
        double wrong = 0, total = 0;
        juce::MidiBuffer midi;
        for (int k = 0; k < 90; ++k)
        {
            juce::AudioBuffer<float> a (2, 512), b (2, 512);
            for (int c = 0; c < 2; ++c) for (int i = 0; i < 512; ++i) a.setSample (c, i, pluck (k * 512 + i));
            b.makeCopyOf (a);
            p.processBlock (a, midi);
            plugin->processBlock (b, midi);
            for (int c = 0; k > 40 && c < 2; ++c)
                for (int i = 0; i < 512; ++i) { wrong += std::pow (a.getSample (c, i) - b.getSample (c, i), 2); total += std::pow (a.getSample (c, i), 2); }
        }
        expect (total > 1.0 && 10.0 * std::log10 (juce::jmax (1.0e-20, wrong) / total) < -50.0, juce::String (10.0 * std::log10 (juce::jmax (1.0e-20, wrong) / total), 1) + " dB");
        expectEquals (plugin->getLatencySamples(), p.getLatencySamples());
        plugin->releaseResources();
        }
        catch (const std::exception& e) { expect (false, step + ": " + e.what()); }
        catch (...) { expect (false, step + ": something that is not a C++ error"); }
    }
};
static AmpsTests ampsTests;
