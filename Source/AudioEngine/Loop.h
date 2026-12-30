#pragma once
#include <juce_core/juce_core.h>

namespace sf
{
/** A repeating section. Playback runs on an ever-increasing "stream" position; map() turns that into the
    place on the timeline, so looping needs no seeking and is seamless. */
struct Loop
{
    juce::int64 start = 0, end = 0;

    bool isActive() const noexcept { return end > start; }

    juce::int64 map (juce::int64 stream) const noexcept
    {
        return isActive() && stream >= end ? start + (stream - start) % (end - start) : stream;
    }

    /** Frames from `stream` until playback next jumps back. */
    juce::int64 untilWrap (juce::int64 stream) const noexcept
    {
        return isActive() ? end - map (stream) : std::numeric_limits<juce::int64>::max();
    }
};

/** A single tempo and time signature. `bpm` counts quarter notes. */
struct Tempo
{
    double bpm = 120.0;
    int beats = 4, unit = 4;           // e.g. 6 and 8

    double samplesPerQuarter (double rate) const noexcept { return rate * 60.0 / bpm; }
    double samplesPerBeat (double rate) const noexcept    { return samplesPerQuarter (rate) * 4.0 / unit; }
    double samplesPerBar (double rate) const noexcept     { return samplesPerBeat (rate) * beats; }
};
} // namespace sf
