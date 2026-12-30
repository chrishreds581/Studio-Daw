#pragma once
#include "../AudioEngine/Loop.h"

namespace sf
{
/** Bars and beats, and snapping to them. */
struct TimeGrid
{
    Tempo tempo;
    double rate = 48000.0;
    double division = 1.0;             // snap step in quarter notes; 0 = off, -1 = whole bars

    double stepInSamples() const
    {
        return division < 0.0 ? tempo.samplesPerBar (rate) : division * tempo.samplesPerQuarter (rate);
    }

    juce::int64 snap (juce::int64 position) const
    {
        const double step = stepInSamples();
        return step <= 0.0 ? position : (juce::int64) std::llround (std::round ((double) position / step) * step);
    }

    /** "bar.beat.hundredths", counting from 1. */
    juce::String toText (juce::int64 position) const
    {
        const double beat = tempo.samplesPerBeat (rate), beats = (double) juce::jmax ((juce::int64) 0, position) / beat + 1.0e-6;
        const auto whole = (juce::int64) beats;
        return juce::String (whole / tempo.beats + 1) + "." + juce::String (whole % tempo.beats + 1) + "."
             + juce::String ((int) ((beats - (double) whole) * 100.0)).paddedLeft ('0', 2);
    }
};
} // namespace sf
