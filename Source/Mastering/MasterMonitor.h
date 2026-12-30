#pragma once
#include "../AudioEngine/AudioEngine.h"
#include "Loudness.h"
#include "Spectrum.h"

namespace sf
{
/** Everything the mastering page measures. The audio thread only copies samples; the work is done here, on the message
    thread, whenever update() is called. */
class MasterMonitor
{
public:
    /** Call regularly. Starting playback starts a new measurement. */
    void update (AudioEngine&);
    void reset();

    LoudnessMeter output, input;                    // after and before the master's plugins
    SpectrumBands::Levels live {}, average {};      // power
    int averaged = 0;                               // windows in `average`
    float correlation = 0.0f;
    std::vector<juce::Point<float>> recent;         // left and right, for the stereo picture
    std::vector<float> history;                     // short-term loudness, ten a second
    bool measured = false;

private:
    double rate = 0.0;
    bool wasPlaying = false;
    std::vector<float> l, r, mono;
    SpectrumBands bands;
};
} // namespace sf
