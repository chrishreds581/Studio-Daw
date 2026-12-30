// A VST3 effect for the hosting tests. It delays audio by exactly 500 samples, says so, and has a gain setting.
// It adds whatever arrives at its sidechain to its input.
#include <juce_audio_processors/juce_audio_processors.h>

struct TestDelay final : juce::AudioProcessor
{
    static constexpr int delay = 500;

    TestDelay() : AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo()).withInput ("Key", juce::AudioChannelSet::stereo(), false)
                                                  .withOutput ("Out", juce::AudioChannelSet::stereo()))
    {
        addParameter (gain = new juce::AudioParameterFloat ({ "gain", 1 }, "Gain", 0.0f, 1.0f, 1.0f));
    }

    const juce::String getName() const override             { return "SFTestDelay"; }
    void prepareToPlay (double, int) override               { setLatencySamples (delay); for (auto& l : line) l.assign (delay, 0.0f); at = 0; }
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) override
    {
        const float g = *gain;
        const bool keyed = getChannelCountOfBus (true, 1) == 2 && b.getNumChannels() >= 4;
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            for (int ch = 0; ch < juce::jmin (2, b.getNumChannels()); ++ch)
            {
                const float in = b.getSample (ch, i) + (keyed ? b.getSample (ch + 2, i) : 0.0f);
                b.setSample (ch, i, line[ch][(size_t) at] * g);
                line[ch][(size_t) at] = in;
            }
            at = (at + 1) % delay;
        }
    }
    double getTailLengthSeconds() const override            { return 0.0; }
    bool acceptsMidi() const override                       { return false; }
    bool producesMidi() const override                      { return false; }
    juce::AudioProcessorEditor* createEditor() override     { return new juce::GenericAudioProcessorEditor (*this); }
    bool hasEditor() const override                         { return true; }
    int getNumPrograms() override                           { return 1; }
    int getCurrentProgram() override                        { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override        { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock& m) override { juce::MemoryOutputStream (m, false).writeFloat (*gain); }
    void setStateInformation (const void* d, int n) override { *gain = juce::MemoryInputStream (d, (size_t) n, false).readFloat(); }

    juce::AudioParameterFloat* gain;
    std::vector<float> line[2] { std::vector<float> (delay), std::vector<float> (delay) };
    int at = 0;
};

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new TestDelay(); }
