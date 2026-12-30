#pragma once
#include "../AudioEditing/TimeGrid.h"

namespace sf
{
/** What part of the timeline is visible; shared by the ruler and every lane. */
struct TimelineView
{
    double start = 0.0, pixelsPerSecond = 60.0;     // seconds
    double toSeconds (float x) const { return start + x / pixelsPerSecond; }
    float  toX (double seconds) const { return (float) ((seconds - start) * pixelsPerSecond); }
};

/** Calls f (x, bar, beat, labelled) for each grid line worth drawing at this zoom. Bars and beats count from 0. */
template <typename Function>
void forEachGridLine (const TimelineView& v, const TimeGrid& g, float width, Function&& f)
{
    const double bar = g.tempo.samplesPerBar (g.rate) / g.rate, beat = bar / g.tempo.beats;     // seconds
    int every = 1;                                                                               // bars between labels
    while (every * bar * v.pixelsPerSecond < 56.0)
        every *= 2;

    const bool beats = beat * v.pixelsPerSecond >= 14.0, labelBeats = beat * v.pixelsPerSecond >= 44.0;
    for (auto b = (juce::int64) (v.start / bar) / every * every; v.toX ((double) b * bar) < width; b += every)
    {
        f (v.toX ((double) b * bar), b, 0, true);
        if (beats && every == 1)
            for (int i = 1; i < g.tempo.beats; ++i)
                f (v.toX ((double) b * bar + i * beat), b, i, labelBeats);
    }
}
} // namespace sf
