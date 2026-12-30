#pragma once
#include "../Guitar/TunerTap.h"
#include "../Mixer/BuiltInEffects.h"
#include "../PluginHost/PluginSlot.h"

namespace sf::amps
{
/** 581 Amps: every amp and effect 581 has, in a chain you can put in any order. Runs by itself or inside another DAW. */
class RigProcessor final : public juce::AudioProcessor, private juce::Timer
{
public:
    static constexpr int most = 12;                          // blocks in one rig

    RigProcessor();
    ~RigProcessor() override;

    //==============================================================================
    // The chain. Message thread.
    struct Block
    {
        juce::String kind;                                   // "581:amp"
        juce::String name;                                   // "Guitar Amp"
        juce::String category;                               // "Fx|Guitar"
        std::shared_ptr<PluginSlot> slot;
    };
    /** Everything that can be added, in menu order. */
    static const std::vector<juce::PluginDescription>& getKinds();
    const std::vector<Block>& getBlocks() const noexcept { return blocks; }
    /** False when the rig is full or there is no such effect. `at` is its place in the chain. */
    bool add (const juce::String& kind, int at);
    void remove (int index);
    void move (int from, int to);
    bool isOn (int index) const { return on[index]->get(); }
    void setOn (int index, bool);

    /** Rigs that come with the app. */
    static juce::StringArray getFactoryRigs();
    void loadFactoryRig (int index);
    /** A whole rig in one file, with the amps and cabinets loaded into it. */
    juce::Result saveRig (const juce::File&);
    juce::Result loadRig (const juce::File&);
    static juce::File getRigFolder();
    static constexpr const char* rigExtension = ".581rig";
    juce::String getRigName() const { return rigName; }
    /** Goes up whenever blocks come, go or change places. */
    int getVersion() const noexcept { return version; }

    TunerTap tuner;
    /** Highest level since last asked. */
    float takePeak (bool ofOutput, int channel) noexcept { return peaks[ofOutput ? 1 : 0][channel].exchange (0.0f); }

    juce::AudioParameterChoice* source;
    juce::AudioParameterFloat *input, *output, *tempo;
    juce::AudioParameterBool* on[most];

    //==============================================================================
    const juce::String getName() const override { return "581 Amps"; }
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void prepareToPlay (double, int) override;
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;
    double getTailLengthSeconds() const override { return 6.0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return rigName; }
    void changeProgramName (int, const juce::String&) override {}

private:
    /** What the audio thread plays. Never changed once it has been handed over. */
    using Chain = std::vector<std::shared_ptr<PluginSlot>>;

    /** Tells effects how fast the song is: the DAW's tempo, or our own when there is none. */
    struct Tempo final : public juce::AudioPlayHead
    {
        explicit Tempo (RigProcessor& p) : owner (p) {}
        juce::Optional<PositionInfo> getPosition() const override;
        RigProcessor& owner;
    };

    std::shared_ptr<PluginSlot> make (const juce::String& kind);
    void handOver();
    void settleLatency();
    void timerCallback() override;
    std::unique_ptr<juce::XmlElement> toXml (bool wholeState);
    juce::Result fromXml (const juce::XmlElement&);
    void setAll (std::vector<Block>, const std::vector<bool>& switchedOn, const juce::String& name);

    std::vector<Block> blocks;
    juce::String rigName;
    int version = 0;
    double rate = 48000.0;
    Tempo head { *this };

    std::atomic<Chain*> next { nullptr }, old { nullptr };
    Chain* live = nullptr;                                   // audio thread
    float fade = 1.0f, inGain = 1.0f, outGain = 1.0f;        // audio thread
    juce::AudioBuffer<float> work;
    std::atomic<float> peaks[2][2] {};
};
} // namespace sf::amps
