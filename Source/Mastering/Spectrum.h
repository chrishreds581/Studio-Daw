#pragma once
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <vector>

namespace sf
{
/** Turns audio into the level of 120 bands, evenly spaced to the ear from 20 Hz to 20 kHz. One thread. */
class SpectrumBands
{
public:
    static constexpr int size = 8192, count = 120;
    using Levels = std::array<double, count>;                  // power

    static float frequencyOf (int band) { return 20.0f * std::pow (1000.0f, ((float) band + 0.5f) / (float) count); }

    void analyse (const float* mono, double rate, Levels& out)
    {
        std::copy (mono, mono + size, work.begin());
        window.multiplyWithWindowingTable (work.data(), (size_t) size);
        std::fill (work.begin() + size, work.end(), 0.0f);
        fft.performFrequencyOnlyForwardTransform (work.data());
        const double width = rate / size;
        for (int b = 0; b < count; ++b)
        {
            const double from = 20.0 * std::pow (1000.0, (double) b / count) / width, to = 20.0 * std::pow (1000.0, (b + 1.0) / count) / width;
            const int first = juce::jlimit (1, size / 2 - 1, (int) std::floor (from + 0.5)), last = juce::jlimit (first, size / 2 - 1, (int) std::floor (to - 0.5));
            double total = 0.0;
            for (int i = first; i <= last; ++i) total += juce::square ((double) work[(size_t) i]);
            out[(size_t) b] = total / (last - first + 1) * (to - from) * (16.0 / 3.0) / ((double) size * size);
        }
    }

private:
    juce::dsp::FFT fft { 13 };
    juce::dsp::WindowingFunction<float> window { (size_t) size, juce::dsp::WindowingFunction<float>::hann, false };
    std::vector<float> work = std::vector<float> (2 * size);
};
} // namespace sf
