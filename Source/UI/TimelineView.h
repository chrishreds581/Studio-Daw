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
    const auto barX = [&] (juce::int64 b) { return v.toX (g.map.barToSample (b) / g.rate); };
    const auto& shown = g.map.atSample (v.start * g.rate).tempo;
    const double bar = shown.samplesPerBar (g.rate) / g.rate;                                    // seconds
    int every = 1;                                                                               // bars between labels
    while (every * bar * v.pixelsPerSecond < 56.0)
        every *= 2;

    for (auto b = juce::jmax ((juce::int64) 0, g.map.barAt (v.start * g.rate)) / every * every; barX (b) < width; b += every)
    {
        const auto& tempo = g.map.atBar (b).tempo;
        const double beat = tempo.samplesPerBeat (g.rate) / g.rate, pixels = beat * v.pixelsPerSecond;
        f (barX (b), b, 0, true);
        if (pixels >= 14.0 && every == 1)
            for (int i = 1; i < tempo.beats; ++i)
                f (barX (b) + (float) (i * pixels), b, i, pixels >= 44.0);
    }
}
} // namespace sf
