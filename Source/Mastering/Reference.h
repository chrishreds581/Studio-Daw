#pragma once
#include "Loudness.h"
#include "Spectrum.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <functional>
#include <memory>

namespace sf
{
/** A finished song to compare the mix with, held in memory. Never changes once made. */
struct ReferenceTrack
{
    juce::AudioBuffer<float> audio;            // two channels
    double rate = 0.0;
    float loudness = LoudnessMeter::silence, truePeak = LoudnessMeter::silence, range = 0.0f;
    SpectrumBands::Levels spectrum {};         // average power
    std::vector<float> outline;                // 1000 peaks, for drawing

    /** Reads and measures a file. Any thread. Null if it can't be read, is longer than 20 minutes, or is cancelled. */
    static std::shared_ptr<const ReferenceTrack> load (const juce::File&, const std::function<bool()>& cancelled = {});
};
} // namespace sf
