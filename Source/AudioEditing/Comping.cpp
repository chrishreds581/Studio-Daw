#include "Comping.h"

namespace sf::edit
{
using juce::int64;

static bool overlaps (const ClipData& c, int64 from, int64 to) { return c.start < to && c.getEnd() > from; }

/** Whether two clips play the same part of the same recording at the same time. */
static bool sameSound (const ClipData& a, const ClipData& b)
{
    return a.file == b.file && a.reversed == b.reversed && a.start - a.sourceOffset == b.start - b.sourceOffset;
}

std::vector<ClipData> splitPasses (const ClipData& whole, Loop loop)
{
    std::vector<ClipData> passes;
    auto rest = whole;
    if (loop.isActive() && whole.start < loop.end)
        while (rest.getEnd() > loop.end)
        {
            auto pass = rest;
            pass.length = loop.end - rest.start;
            rest.sourceOffset += pass.length;
            rest.length -= pass.length;
            rest.start = loop.start;
            passes.push_back (std::move (pass));
        }
    if (rest.length > 0)
        passes.push_back (rest);
    return passes;
}

void addRecording (TrackData& t, const ClipData& whole, Loop loop, int64 edge)
{
    auto passes = splitPasses (whole, loop);
    if (passes.empty())
        return;

    auto from = passes.front().start, to = passes.front().getEnd();
    for (auto& p : passes) { from = juce::jmin (from, p.start); to = juce::jmax (to, p.getEnd()); }

    // Keep what was there before as a take too, unless it came from one.
    std::vector<ClipData> before;
    bool takesHere = false;
    for (auto& take : t.takes)
        for (auto& c : take.clips)
            takesHere = takesHere || overlaps (c, from, to);
    for (auto& c : t.clips)
        if (overlaps (c, from, to))
        {
            const bool known = std::any_of (t.takes.begin(), t.takes.end(), [&] (auto& take)
            {
                return std::any_of (take.clips.begin(), take.clips.end(), [&] (auto& k) { return sameSound (k, c); });
            });
            if (! known) before.push_back (c);
        }

    const auto addTake = [&t] (std::vector<ClipData> clips)
    {
        // Below every take it overlaps, so that takes read downwards in the order they were played.
        size_t row = 0;
        for (size_t i = 0; i < t.takes.size(); ++i)
            for (auto& k : t.takes[i].clips)
                for (auto& c : clips)
                    if (overlaps (k, c.start, c.getEnd())) row = i + 1;
        while (t.takes.size() <= row)
            t.takes.push_back ({ juce::Uuid().toString(), "Take " + juce::String (t.takes.size() + 1), {} });
        for (auto& c : clips)
        {
            c.id = juce::Uuid().toString();
            c.fadeIn = c.fadeOut = 0;
            t.takes[row].clips.push_back (std::move (c));
        }
    };

    if (passes.size() > 1 || takesHere || ! before.empty())
    {
        if (! before.empty()) addTake (before);
        for (auto& p : passes) addTake ({ p });
    }

    // Heard: the newest pass that is all there, or else the longest.
    const auto place = [&t, edge] (ClipData c)
    {
        c.id = {};
        const auto fade = juce::jmin (c.length / 2, edge);
        for (auto& old : t.clips)
        {
            if (old.start < c.start && old.getEnd() > c.start)        c.fadeIn = fade;
            if (old.start < c.getEnd() && old.getEnd() > c.getEnd())  c.fadeOut = fade;
        }
        t.clips.push_back (std::move (c));
    };
    size_t best = 0;
    for (size_t i = 1; i < passes.size(); ++i)
        if (const auto full = loop.end - loop.start; passes[i].length >= full - full / 50 || passes[i].length > passes[best].length)
            best = i;
    if (best > 0)
        place (passes.front());                      // the run-up to the loop
    place (passes[best]);
}

namespace
{
/** What is heard between two positions: part of one take. Parts never overlap; fades are added at the end. */
struct Part
{
    int64 from = 0, to = 0;
    ClipData clip;                     // placed anywhere, as long as it is the same sound
    int64 first = 0, last = 0;         // how far the take itself reaches
};
}

static void paint (std::vector<Part>& parts, Part p)
{
    if (p.to <= p.from)
        return;
    std::vector<Part> next;
    for (auto& q : parts)
    {
        if (q.to <= p.from || q.from >= p.to) { next.push_back (q); continue; }
        if (q.from < p.from) { auto left = q;  left.to = p.from;  next.push_back (std::move (left)); }
        if (q.to > p.to)     { auto right = q; right.from = p.to; next.push_back (std::move (right)); }
    }
    next.push_back (std::move (p));
    std::sort (next.begin(), next.end(), [] (auto& a, auto& b) { return a.from < b.from; });
    parts = std::move (next);
}

static void join (std::vector<Part>& parts)
{
    for (size_t i = 1; i < parts.size();)
    {
        auto& a = parts[i - 1];
        auto& b = parts[i];
        if (a.to == b.from && sameSound (a.clip, b.clip) && juce::exactlyEqual (a.clip.gainDb, b.clip.gainDb))
        {
            a.to = b.to;
            a.clip.fadeOut = b.clip.fadeOut;
            parts.erase (parts.begin() + (std::ptrdiff_t) i);
        }
        else
            ++i;
    }
}

/** Also gives the clips that didn't come from takes. */
static std::vector<Part> findHeard (const TrackData& t, std::vector<ClipData>& others)
{
    // What is heard now. Later clips cover earlier ones, and a crossfade changes over in the middle.
    std::vector<Part> parts;
    const auto covered = [&parts] (int64 p) { return std::any_of (parts.begin(), parts.end(), [p] (auto& q) { return q.from < p && q.to > p; }); };
    for (auto& c : t.clips)
    {
        const ClipData* source = nullptr;
        for (auto& k : t.takes)
            for (auto& s : k.clips)
                if (! c.isMidi() && ! c.reversed && sameSound (s, c) && overlaps (s, c.start, c.getEnd())) source = &s;
        if (source == nullptr) { others.push_back (c); continue; }
        paint (parts, { covered (c.start) ? c.start + c.fadeIn / 2 : c.start, covered (c.getEnd()) ? c.getEnd() - c.fadeOut / 2 : c.getEnd(),
                        c, juce::jmin (c.start, source->start), juce::jmax (c.getEnd(), source->getEnd()) });
    }
    return parts;
}

void chooseTake (TrackData& t, const juce::String& takeId, int64 from, int64 to, int64 half)
{
    const auto take = std::find_if (t.takes.begin(), t.takes.end(), [&] (auto& x) { return x.id == takeId; });
    if (take == t.takes.end())
        return;

    std::vector<ClipData> others;
    auto parts = findHeard (t, others);
    for (auto& s : take->clips)
        if (const auto a = juce::jmax (from, s.start), b = juce::jmin (to, s.getEnd()); b - a >= juce::jmax ((int64) 32, 2 * half))
            paint (parts, { a, b, s, s.start, s.getEnd() });
    join (parts);

    // A sliver too short to fade in and out of is better given to a neighbour.
    for (size_t i = 0; i < parts.size();)
    {
        const auto p = parts[i];
        if (p.to - p.from >= 2 * half) { ++i; continue; }
        if (i > 0 && parts[i - 1].to == p.from && parts[i - 1].last >= p.to)                              parts[i - 1].to = p.to;
        else if (i + 1 < parts.size() && parts[i + 1].from == p.to && parts[i + 1].first <= p.from)       parts[i + 1].from = p.from;
        else { ++i; continue; }
        parts.erase (parts.begin() + (std::ptrdiff_t) i);
        join (parts);
        i = 0;
    }

    t.clips = std::move (others);
    const size_t beneath = t.clips.size();
    for (size_t i = 0; i < parts.size(); ++i)
    {
        const auto& p = parts[i];
        const bool joinsLeft = i > 0 && parts[i - 1].to == p.from, joinsRight = i + 1 < parts.size() && parts[i + 1].from == p.to;
        const auto reach = [half] (const Part& q) { return juce::jmin (half, (q.to - q.from) / 2); };
        // Each side reaches past the join as far as its recording goes. The one on the right lies on top and fades in.
        const auto early = joinsLeft ? juce::jmin (p.from - p.first, reach (parts[i - 1])) : 0;
        const auto late = joinsRight ? juce::jmin (p.last - p.to, reach (parts[i + 1])) : 0;

        auto c = p.clip;
        c.start = p.from - early;
        c.sourceOffset = p.clip.sourceOffset + c.start - p.clip.start;
        c.length = p.to + late - c.start;
        if (joinsLeft)
            c.fadeIn = early + juce::jmin (parts[i - 1].last - parts[i - 1].to, reach (p));
        else if (c.start != p.clip.start)
            c.fadeIn = 0;
        if (joinsRight || c.getEnd() != p.clip.getEnd())
            c.fadeOut = 0;
        for (size_t k = 0; k < beneath; ++k)
        {
            if (! joinsLeft && t.clips[k].start < c.start && t.clips[k].getEnd() > c.start)                         c.fadeIn = juce::jmax (c.fadeIn, half);
            if (! joinsRight && t.clips[k].start < c.getEnd() && t.clips[k].getEnd() > c.getEnd())                  c.fadeOut = juce::jmax (c.fadeOut, half);
        }
        c.fadeIn = juce::jmin (c.fadeIn, c.length);
        c.fadeOut = juce::jmin (c.fadeOut, c.length - c.fadeIn);
        c.id = juce::Uuid().toString();
        t.clips.push_back (std::move (c));
    }
}

std::vector<Loop> getChosenParts (const TrackData& t, const TakeData& take)
{
    std::vector<Loop> parts;
    std::vector<ClipData> others;
    for (auto& p : findHeard (t, others))
        for (auto& k : take.clips)
            if (sameSound (k, p.clip) && overlaps (k, p.from, p.to))
                parts.push_back ({ juce::jmax (p.from, k.start), juce::jmin (p.to, k.getEnd()) });
    return parts;
}
} // namespace sf::edit
