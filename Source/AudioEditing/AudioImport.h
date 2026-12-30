#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <functional>

namespace sf
{
struct ImportedAudio
{
    juce::String file;                 // name inside the session's Audio folder
    juce::int64 length = 0;
    int channels = 1;
};

/** Copies an audio file into `folder`, converting its sample rate if needed. Safe on a background thread.
    `progress` returns false to cancel. */
juce::Result importAudioFile (const juce::File& source, const juce::File& folder, double sampleRate, ImportedAudio&,
                              const std::function<bool (double)>& progress);

/** Band-limited sample-rate conversion for whole files: a 192-tap (or longer, when reducing the rate) Kaiser-windowed
    sinc evaluated at the exact output positions. Passes to about 92% of the lower Nyquist frequency; images and
    aliases are more than 100 dB down. */
class Resampler
{
public:
    Resampler (double inputRate, double outputRate);

    juce::int64 outputLength (juce::int64 inputLength) const { return (juce::int64) std::ceil ((double) inputLength * (double) up / (double) down); }
    /** How much input is needed around the block's position. */
    void inputRange (juce::int64 firstOutput, int count, juce::int64& firstInput, int& inputCount) const;
    /** `input` starts at `firstInput` from inputRange(). */
    void process (const float* input, juce::int64 firstInput, juce::int64 firstOutput, float* output, int count) const;

private:
    juce::int64 up, down;              // exact ratio of the two rates
    int half;                          // taps each side
    std::vector<float> table;          // one kernel per phase
};
} // namespace sf
