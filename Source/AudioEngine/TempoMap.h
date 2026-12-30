#pragma once
#include "Loop.h"
#include <vector>

namespace sf
{
/** The tempo and time signature from the start of a bar, counting from 0, until the next change. */
struct TempoChange
{
    int bar = 1;
    Tempo tempo;
    bool operator== (const TempoChange& o) const noexcept
    {
        return bar == o.bar && juce::exactlyEqual (tempo.bpm, o.tempo.bpm) && tempo.beats == o.tempo.beats && tempo.unit == o.tempo.unit;
    }
};

/** Converts between samples, quarter notes and bars in a song whose tempo can change. Reading it is real-time safe. */
class TempoMap
{
public:
    struct Segment
    {
        juce::int64 bar = 0;
        double quarter = 0.0, sample = 0.0;        // where it starts
        Tempo tempo;
    };

    TempoMap() : TempoMap (Tempo(), {}, 48000.0) {}
    /** Changes must be in order. */
    TempoMap (Tempo first, const std::vector<TempoChange>& changes, double r) : rate (r)
    {
        segments.push_back ({ 0, 0.0, 0.0, first });
        for (auto& c : changes)
        {
            const auto& last = segments.back();
            if (c.bar <= last.bar)
                continue;
            const double bars = (double) (c.bar - last.bar);
            segments.push_back ({ c.bar, last.quarter + bars * quartersPerBar (last.tempo), last.sample + bars * last.tempo.samplesPerBar (rate), c.tempo });
        }
    }

    double getRate() const noexcept                              { return rate; }
    const std::vector<Segment>& getSegments() const noexcept     { return segments; }
    static double quartersPerBar (const Tempo& t) noexcept       { return t.beats * 4.0 / t.unit; }

    /** Times before the start of the song belong to the first segment. */
    const Segment& atSample (double s) const noexcept            { return find ([s] (auto& x) { return x.sample <= s + 1.0e-6; }); }
    const Segment& atQuarter (double q) const noexcept           { return find ([q] (auto& x) { return x.quarter <= q + 1.0e-9; }); }
    const Segment& atBar (juce::int64 b) const noexcept          { return find ([b] (auto& x) { return x.bar <= b; }); }
    /** Where a segment gives way to the next, in samples. */
    double endOf (const Segment& s) const noexcept               { return &s == &segments.back() ? std::numeric_limits<double>::max() : (&s + 1)->sample; }

    double toQuarter (double sample) const noexcept
    {
        const auto& s = atSample (sample);
        return s.quarter + (sample - s.sample) / s.tempo.samplesPerQuarter (rate);
    }
    double toSample (double quarter) const noexcept
    {
        const auto& s = atQuarter (quarter);
        return s.sample + (quarter - s.quarter) * s.tempo.samplesPerQuarter (rate);
    }
    juce::int64 toWholeSample (double quarter) const noexcept    { return (juce::int64) std::llround (toSample (quarter)); }
    double barToSample (juce::int64 bar) const noexcept
    {
        const auto& s = atBar (bar);
        return s.sample + (double) (bar - s.bar) * s.tempo.samplesPerBar (rate);
    }
    /** The bar containing a sample; just short of a bar line counts as on it. */
    juce::int64 barAt (double sample) const noexcept
    {
        const auto& s = atSample (sample);
        return s.bar + (juce::int64) std::floor ((sample - s.sample) / s.tempo.samplesPerBar (rate) + 1.0e-6);
    }
    /** The first bar line at or after a sample. */
    double nextBar (double sample) const noexcept
    {
        const auto b = barAt (sample);
        const double line = barToSample (b);
        return line >= sample - 0.5 ? line : barToSample (b + 1);
    }

    /** The same bars with one sample to a quarter note, for drawing against notes. */
    TempoMap inQuarters() const
    {
        auto m = *this;
        m.rate = 1.0;
        for (auto& s : m.segments) { s.sample = s.quarter; s.tempo.bpm = 60.0; }
        return m;
    }

private:
    template <typename Test>
    const Segment& find (Test&& begun) const noexcept
    {
        size_t i = segments.size() - 1;
        while (i > 0 && ! begun (segments[i])) --i;
        return segments[i];
    }

    std::vector<Segment> segments;
    double rate;
};
} // namespace sf
