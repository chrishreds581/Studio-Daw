#include "ClipEditing.h"

namespace sf::edit
{
using juce::int64;
static constexpr int64 minLength = 32;

template <typename Data>
static auto* findIn (Data& d, const juce::String& id, int* track)
{
    for (size_t t = 0; t < d.tracks.size(); ++t)
        for (auto& c : d.tracks[t].clips)
            if (c.id == id)
            {
                if (track != nullptr) *track = (int) t;
                return &c;
            }
    return static_cast<decltype (&d.tracks[0].clips[0])> (nullptr);
}

const ClipData* find (const SessionData& d, const juce::String& id, int* track) { return findIn (d, id, track); }
ClipData* find (SessionData& d, const juce::String& id, int* track)             { return findIn (d, id, track); }

template <typename Function>
static void forEach (SessionData& d, const Selection& s, Function&& f)
{
    for (auto& t : d.tracks)
        for (auto& c : t.clips)
            if (s.count (c.id) != 0)
                f (c);
}

static void fitFades (ClipData& c)
{
    c.fadeIn  = juce::jlimit ((int64) 0, c.length, c.fadeIn);
    c.fadeOut = juce::jlimit ((int64) 0, c.length - c.fadeIn, c.fadeOut);
}

static bool belongs (const ClipData& c, const TrackData& t) { return c.isMidi() == t.isInstrument && ! t.isBus && ! t.isVca; }

void move (SessionData& d, const Selection& s, int64 delta, int trackDelta)
{
    int64 earliest = std::numeric_limits<int64>::max();
    bool tracksFit = true;
    for (int t = 0; t < (int) d.tracks.size(); ++t)
        for (auto& c : d.tracks[(size_t) t].clips)
            if (s.count (c.id) != 0)
            {
                earliest = juce::jmin (earliest, c.start);
                const int to = t + trackDelta;
                tracksFit = tracksFit && juce::isPositiveAndBelow (to, (int) d.tracks.size()) && belongs (c, d.tracks[(size_t) to]);
            }

    if (earliest == std::numeric_limits<int64>::max())
        return;

    delta = juce::jmax (delta, -earliest);
    if (! tracksFit)
        trackDelta = 0;

    const auto map = d.getTempoMap();
    std::vector<std::pair<size_t, ClipData>> moving;
    for (size_t t = 0; t < d.tracks.size(); ++t)
    {
        auto& clips = d.tracks[t].clips;
        for (auto it = clips.begin(); it != clips.end();)
        {
            if (s.count (it->id) == 0) { ++it; continue; }
            place (*it, map, it->start + delta);
            moving.emplace_back ((size_t) ((int) t + trackDelta), std::move (*it));
            it = clips.erase (it);
        }
    }
    for (auto& [t, c] : moving)
        d.tracks[t].clips.push_back (std::move (c));
}

void trimStart (SessionData& d, const Selection& s, int64 delta)
{
    forEach (d, s, [delta] (ClipData& c)
    {
        // Reversed clips run through the file backwards, so their left edge uncovers its later end.
        const auto spare = c.reversed ? juce::jmax ((int64) 0, c.fileLength - c.sourceOffset - c.length) : c.sourceOffset;
        const auto by = juce::jlimit (-juce::jmin (spare, c.start), juce::jmax ((int64) 0, c.length - minLength), delta);
        c.start += by;
        c.length -= by;
        if (! c.reversed)
            c.sourceOffset += by;
        fitFades (c);
    });
}

void trimEnd (SessionData& d, const Selection& s, int64 delta)
{
    forEach (d, s, [delta] (ClipData& c)
    {
        const auto spare = c.isMidi()   ? std::numeric_limits<int64>::max() / 4
                         : c.reversed   ? c.sourceOffset
                                        : juce::jmax ((int64) 0, c.fileLength - c.sourceOffset - c.length);
        const auto by = juce::jlimit (-juce::jmax ((int64) 0, c.length - minLength), spare, delta);
        c.length += by;
        if (c.reversed)
            c.sourceOffset -= by;
        fitFades (c);
    });
}

void split (SessionData& d, Selection& s, int64 position)
{
    Selection right;
    for (auto& t : d.tracks)
        for (size_t i = 0; i < t.clips.size(); ++i)
        {
            auto& c = t.clips[i];
            if ((! s.empty() && s.count (c.id) == 0) || position <= c.start || position >= c.getEnd())
                continue;

            auto second = c;
            const auto first = position - c.start;
            second.id = juce::Uuid().toString();
            second.start = position;
            second.length = c.length - first;
            second.fadeIn = 0;
            if (! c.reversed)
                second.sourceOffset += first;
            else
                c.sourceOffset += second.length;
            c.length = first;
            c.fadeOut = 0;
            fitFades (c);
            fitFades (second);
            right.insert (second.id);
            t.clips.insert (t.clips.begin() + (std::ptrdiff_t) ++i, std::move (second));
        }
    if (! right.empty())
        s = right;
}

void remove (SessionData& d, const Selection& s)
{
    for (auto& t : d.tracks)
        t.clips.erase (std::remove_if (t.clips.begin(), t.clips.end(), [&] (auto& c) { return s.count (c.id) != 0; }), t.clips.end());
}

Clipboard copy (const SessionData& d, const Selection& s)
{
    Clipboard result;
    for (size_t t = 0; t < d.tracks.size(); ++t)
        for (auto& c : d.tracks[t].clips)
            if (s.count (c.id) != 0)
                result.push_back ({ (int) t, c });

    if (! result.empty())
    {
        const int top = result.front().track;
        for (auto& c : result)
            c.track -= top;
    }
    return result;
}

void paste (SessionData& d, const Clipboard& copied, int64 position, int track, Selection& s)
{
    if (copied.empty())
        return;

    auto earliest = copied.front().clip.start;
    for (auto& c : copied)
        earliest = juce::jmin (earliest, c.clip.start);

    const auto map = d.getTempoMap();
    s.clear();
    for (auto& c : copied)
    {
        const int t = track + c.track;
        if (! juce::isPositiveAndBelow (t, (int) d.tracks.size()) || ! belongs (c.clip, d.tracks[(size_t) t]))
            continue;
        auto clip = c.clip;
        clip.id = juce::Uuid().toString();
        place (clip, map, clip.start + position - earliest);
        s.insert (clip.id);
        d.tracks[(size_t) t].clips.push_back (std::move (clip));
    }
}

void duplicate (SessionData& d, Selection& s, double step)
{
    int64 from = std::numeric_limits<int64>::max(), to = 0;
    int top = -1;
    for (size_t t = 0; t < d.tracks.size(); ++t)
        for (auto& c : d.tracks[t].clips)
            if (s.count (c.id) != 0)
            {
                from = juce::jmin (from, c.start);
                to = juce::jmax (to, c.getEnd());
                if (top < 0) top = (int) t;
            }
    if (top < 0)
        return;

    auto distance = to - from;
    if (step > 0.0)
        distance = (int64) std::llround (std::ceil ((double) distance / step - 1.0e-6) * step);
    paste (d, copy (d, s), from + distance, top, s);
}

void setFades (SessionData& d, const Selection& s, std::optional<int64> in, std::optional<int64> out)
{
    forEach (d, s, [&] (ClipData& c)
    {
        if (c.isMidi()) return;
        if (in)  c.fadeIn  = juce::jlimit ((int64) 0, c.length - c.fadeOut, *in);
        if (out) c.fadeOut = juce::jlimit ((int64) 0, c.length - c.fadeIn, *out);
    });
}

void changeGain (SessionData& d, const Selection& s, float by)
{
    forEach (d, s, [by] (ClipData& c) { c.gainDb = juce::jlimit (-60.0f, 24.0f, c.gainDb + by); });
}

void reverse (SessionData& d, const Selection& s)
{
    forEach (d, s, [] (ClipData& c)
    {
        if (c.isMidi()) return;
        c.reversed = ! c.reversed;
        std::swap (c.fadeIn, c.fadeOut);
    });
}

void crossfade (SessionData& d, const Selection& s)
{
    for (auto& t : d.tracks)
        for (size_t i = 0; i < t.clips.size(); ++i)
        {
            auto& c = t.clips[i];
            if (s.count (c.id) == 0 || c.isMidi())
                continue;
            for (size_t j = 0; j < i; ++j)
            {
                const auto& under = t.clips[j];
                if (under.start < c.start && under.getEnd() > c.start && under.getEnd() < c.getEnd())
                    c.fadeIn = under.getEnd() - c.start;
                if (under.start > c.start && under.start < c.getEnd() && under.getEnd() > c.getEnd())
                    c.fadeOut = c.getEnd() - under.start;
            }
            fitFades (c);
        }
}

void place (ClipData& c, const TempoMap& map, int64 newStart)
{
    if (! c.isMidi() || map.getSegments().size() == 1)
    {
        c.start = newStart;
        return;
    }
    const double start = map.toQuarter ((double) c.start), by = map.toQuarter ((double) newStart) - start;
    const auto end = map.toWholeSample (map.toQuarter ((double) c.getEnd()) + by);
    const auto origin = map.toWholeSample (map.toQuarter ((double) (c.start - c.sourceOffset)) + by);
    c.start = newStart;
    c.length = juce::jmax (minLength, end - newStart);
    c.sourceOffset = newStart - origin;
}

void setTempo (SessionData& d, Tempo t) { setTempo (d, t, d.tempoChanges); }

void setTempoAt (SessionData& d, int64 bar, Tempo t)
{
    auto changes = d.tempoChanges;
    auto first = d.tempo;
    auto* target = &first;
    for (auto& c : changes)
        if (c.bar <= bar) target = &c.tempo;
    *target = t;
    setTempo (d, first, std::move (changes));
}

void putTempoChange (SessionData& d, int bar, std::optional<Tempo> t)
{
    if (bar <= 0)
    {
        if (t) setTempo (d, *t);
        return;
    }
    auto changes = d.tempoChanges;
    changes.erase (std::remove_if (changes.begin(), changes.end(), [bar] (auto& c) { return c.bar == bar; }), changes.end());
    if (t) changes.push_back ({ bar, *t });
    std::sort (changes.begin(), changes.end(), [] (auto& a, auto& b) { return a.bar < b.bar; });
    setTempo (d, d.tempo, std::move (changes));
}

void setTempo (SessionData& d, Tempo t, std::vector<TempoChange> changes)
{
    const auto before = d.getTempoMap();
    d.tempo = t;
    d.tempoChanges = std::move (changes);
    const auto after = d.getTempoMap();
    const auto scale = [&] (int64& v) { v = after.toWholeSample (before.toQuarter ((double) v)); };
    for (auto& track : d.tracks)
        for (auto& c : track.clips)
            if (c.isMidi())
            {
                auto origin = c.start - c.sourceOffset, end = c.getEnd();
                scale (c.start);
                scale (origin);
                scale (end);
                c.length = end - c.start;
                c.sourceOffset = c.start - origin;
            }

    // Automation goes with whatever it belongs to: notes move with the tempo, recordings don't.
    const auto follow = [&] (TrackData& track, bool moves)
    {
        if (moves)
            for (auto& a : track.automation)
                for (auto& p : a.points)
                    scale (p.position);
    };
    bool recordings = false;
    for (auto& track : d.tracks)
        for (auto& c : track.clips)
            recordings = recordings || ! c.isMidi();
    for (auto& track : d.tracks)
        follow (track, track.isInstrument || ((track.isBus || track.isVca) && ! recordings));
    follow (d.master, ! recordings);
    scale (d.loop.start);
    scale (d.loop.end);
}
} // namespace sf::edit
