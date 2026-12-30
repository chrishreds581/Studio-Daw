#pragma once
#include "../AudioEngine/TempoMap.h"

namespace sf
{
/** Bars and beats, and snapping to them. */
struct TimeGrid
{
    TimeGrid (TempoMap m, double snapDivision) : map (std::move (m)), rate (map.getRate()), division (snapDivision) {}
    TimeGrid (Tempo t, double r, double snapDivision) : TimeGrid (TempoMap (t, {}, r), snapDivision) {}

    TempoMap map;
    double rate;
    double division;                   // snap step in quarter notes; 0 = off, -1 = whole bars

    double stepInSamples (juce::int64 at = 0) const
    {
        const auto& t = map.atSample ((double) at).tempo;
        return division < 0.0 ? t.samplesPerBar (rate) : division * t.samplesPerQuarter (rate);
    }

    juce::int64 snap (juce::int64 position) const
    {
        const double step = stepInSamples (position);
        if (step <= 0.0)
            return position;
        const auto& s = map.atSample ((double) position);
        return (juce::int64) std::llround (juce::jmin (map.endOf (s), s.sample + std::round (((double) position - s.sample) / step) * step));
    }

    /** "bar.beat.hundredths", counting from 1. */
    juce::String toText (juce::int64 position) const
    {
        const double p = (double) juce::jmax ((juce::int64) 0, position);
        const auto& s = map.atSample (p);
        const double beats = (p - s.sample) / s.tempo.samplesPerBeat (rate) + 1.0e-6;
        const auto whole = (juce::int64) beats;
        return juce::String (s.bar + whole / s.tempo.beats + 1) + "." + juce::String (whole % s.tempo.beats + 1) + "."
             + juce::String ((int) ((beats - (double) whole) * 100.0)).paddedLeft ('0', 2);
    }
};
} // namespace sf
