#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <memory>
#include <vector>

namespace sf
{
/** One loaded effect or instrument. Always presents stereo in and out, whatever the plugin's own layout.

    Created, prepared, edited and destroyed on the message thread; process() runs on one audio thread.
*/
class PluginSlot final : private juce::AudioProcessorListener
{
public:
    static constexpr int maxBlock = 1024;

    /** Returns null and fills `error` if the plugin can't work in the wanted role. */
    static std::shared_ptr<PluginSlot> create (std::unique_ptr<juce::AudioPluginInstance>, double sampleRate, bool asInstrument, juce::String& error,
                                               bool withSidechain = false);
    ~PluginSlot() override;

    /** Must not run while process() might. */
    double getPreparedRate() const noexcept { return preparedRate; }
    void prepare (double sampleRate);

    /** Real-time safe apart from whatever the plugin itself does. n <= maxBlock. */
    void process (float* left, float* right, int n, const juce::MidiBuffer* events = nullptr) noexcept;

    /** Bypassing fades to the input, delayed by the plugin's latency so timing doesn't jump. */
    std::atomic<bool> bypassed { false };

    /** Latency the engine is compensating for. */
    int getLatency() const noexcept { return latency.load(); }
    /** Adopts the plugin's current latency; true if it changed. Message thread. */
    bool refreshLatency();
    /** True once after the user (or the plugin) changed a setting. */
    bool takeEdited() noexcept { return edited.exchange (false); }

    /** Automation; audio thread. */
    void setParameter (int index, float value) noexcept;
    /** The setting last moved by hand, or -1. */
    int getLastTouched() const noexcept { return lastTouched.load(); }

    juce::AudioPluginInstance& getPlugin() noexcept { return *plugin; }

    /** Whether the plugin has a second input to listen to, and whether it was created with it switched on. */
    bool canSidechain() const               { return plugin->getBusCount (true) > 1; }
    bool hasSidechain() const noexcept      { return keyed; }
    /** Audio thread: add to this what the plugin should hear at its next process(), which then empties it. */
    float* getSidechain (int channel) noexcept { return key[channel].data(); }

private:
    explicit PluginSlot (std::unique_ptr<juce::AudioPluginInstance>);
    void audioProcessorParameterChanged (juce::AudioProcessor*, int index, float) override { edited.store (true); lastTouched.store (index); }
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override { edited.store (true); }
    int clampLatency (int) const noexcept;

    std::unique_ptr<juce::AudioPluginInstance> plugin;
    juce::AudioBuffer<float> work;
    juce::MidiBuffer midi;
    std::vector<float> dry[2];                 // power-of-two ring holding the delayed input
    size_t dryWrite = 0;
    std::vector<float> key[2];
    bool keyed = false;
    float wet = 1.0f, wetStep = 0.01f;
    double preparedRate = 0.0;
    std::atomic<int> latency { 0 }, lastTouched { -1 };
    std::atomic<bool> edited { false };

    JUCE_DECLARE_NON_COPYABLE (PluginSlot)
};

/** The effects on one track, in order. Immutable once the engine has it. */
struct InsertChain
{
    std::vector<std::shared_ptr<PluginSlot>> slots;

    int getLatency() const noexcept
    {
        int total = 0;
        for (auto& s : slots)
            total += s->getLatency();
        return total;
    }

    void process (float* left, float* right, int n) const noexcept
    {
        for (auto& s : slots)
            s->process (left, right, n);
    }
};
} // namespace sf
