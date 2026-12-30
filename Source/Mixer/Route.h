#pragma once
#include "../ProjectManager/Session.h"
#include "../PluginHost/PluginSlot.h"
#include <juce_audio_basics/juce_audio_basics.h>

namespace sf
{
/** The live settings of one connection. Outlives plans, so level changes stay smooth. */
struct EdgeRuntime
{
    std::atomic<float> gain { 1.0f };
    std::atomic<bool> open { true }, preFader { false }, touch { false };
    float current = -1.0f;                         // audio thread only; negative until first used
};

/** Holds a path back so that it lines up with a slower one beside it. */
class DelayLine
{
public:
    explicit DelayLine (int frames) : delay ((size_t) frames)
    {
        for (auto& d : data)
            d.assign ((size_t) juce::nextPowerOfTwo (frames + PluginSlot::maxBlock), 0.0f);
    }
    void process (float* l, float* r, int n) noexcept
    {
        const auto mask = data[0].size() - 1;
        for (int i = 0; i < n; ++i, ++write)
        {
            data[0][write & mask] = l[i];
            data[1][write & mask] = r[i];
            l[i] = data[0][(write - delay) & mask];
            r[i] = data[1][(write - delay) & mask];
        }
    }

private:
    const size_t delay;
    size_t write = 0;
    std::vector<float> data[2];
};

using Curve = std::vector<AutomationPoint>;

/** One connection as the audio thread sees it. */
struct Route
{
    std::shared_ptr<EdgeRuntime> edge;
    int to = -1;                                   // index in the plan; -1 is the master
    int wait = 0;                                  // length of `delay`
    std::shared_ptr<DelayLine> delay;              // null when none is needed
    Curve level;                                   // dB; empty when not automated
    std::shared_ptr<PluginSlot> key;               // for a sidechain: the plugin that listens
};

/** A track's automation. */
struct TrackCurves
{
    struct Parameter { PluginSlot* slot; int index; int ahead; Curve curve; };

    Curve gain, pan, mute;                         // dB, -1 to 1, 0 or 1
    Curve vca;                                     // the level of the VCA it belongs to, dB
    std::vector<Parameter> parameters;             // `ahead`: how far that plugin's input is ahead of the playhead
    bool movesFader() const noexcept { return ! (gain.empty() && pan.empty() && mute.empty() && vca.empty()); }
};
} // namespace sf
