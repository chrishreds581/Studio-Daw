#include "MixGraph.h"

namespace sf::mix
{
int indexOf (const SessionData& d, const juce::String& id)
{
    for (size_t i = 0; i < d.tracks.size(); ++i)
        if (d.tracks[i].id == id)
            return (int) i;
    return -1;
}

static bool feeds (const SessionData& d, int from, int to, int depth = 0)
{
    if (from == to)
        return true;
    if (depth > (int) d.tracks.size())
        return false;
    const auto& t = d.tracks[(size_t) from];
    if (const int o = indexOf (d, t.output); o >= 0 && feeds (d, o, to, depth + 1))
        return true;
    for (auto& s : t.sends)
        if (const int o = indexOf (d, s.target); o >= 0 && feeds (d, o, to, depth + 1))
            return true;
    for (size_t i = 0; i < d.tracks.size(); ++i)
        for (auto& p : d.tracks[i].inserts)
            if (p.sidechain == t.id && feeds (d, (int) i, to, depth + 1))
                return true;
    return false;
}

bool canRoute (const SessionData& d, const juce::String& from, const juce::String& to)
{
    const int a = indexOf (d, from), b = indexOf (d, to);
    return a >= 0 && b >= 0 && d.tracks[(size_t) b].isBus && ! d.tracks[(size_t) a].isVca && ! feeds (d, b, a);
}

bool canSidechain (const SessionData& d, const juce::String& from, const juce::String& to)
{
    const int a = indexOf (d, from), b = indexOf (d, to);
    return a >= 0 && ! d.tracks[(size_t) a].isVca && (to == d.master.id || (b >= 0 && b != a && ! d.tracks[(size_t) b].isVca && ! feeds (d, b, a)));
}

void tidy (SessionData& d)
{
    // Reconnect one at a time, so the first of a set of circular connections survives.
    auto wanted = d.tracks;
    for (auto& t : d.tracks) { t.output.clear(); t.sends.clear(); for (auto& p : t.inserts) p.sidechain.clear(); }
    for (size_t i = 0; i < d.tracks.size(); ++i)
    {
        auto& t = d.tracks[i];
        if (canRoute (d, t.id, wanted[i].output))
            t.output = wanted[i].output;
        for (auto& s : wanted[i].sends)
            if (canRoute (d, t.id, s.target) && std::none_of (t.sends.begin(), t.sends.end(), [&] (auto& other) { return other.target == s.target; }))
                t.sends.push_back (s);
        if (const int v = indexOf (d, t.vca); v < 0 || ! d.tracks[(size_t) v].isVca || t.isVca)
            t.vca.clear();
    }

    for (size_t i = 0; i < d.tracks.size(); ++i)
        for (size_t k = 0; k < d.tracks[i].inserts.size(); ++k)
            if (const auto& from = wanted[i].inserts[k].sidechain; canSidechain (d, from, d.tracks[i].id))
                d.tracks[i].inserts[k].sidechain = from;
    for (auto& p : d.master.inserts)
        if (! canSidechain (d, p.sidechain, d.master.id))
            p.sidechain.clear();

    const auto prune = [] (TrackData& t)
    {
        const auto gone = [&] (const AutomationData& a)
        {
            if (a.target.startsWith ("send:"))
                return std::none_of (t.sends.begin(), t.sends.end(), [&] (auto& s) { return a.target == "send:" + s.target; });
            if (a.target.startsWith ("param:"))
                return std::none_of (t.inserts.begin(), t.inserts.end(), [&] (auto& i) { return a.target.startsWith ("param:" + i.id + ":"); });
            return false;
        };
        t.automation.erase (std::remove_if (t.automation.begin(), t.automation.end(), gone), t.automation.end());
    };
    for (auto& t : d.tracks)
        prune (t);
    prune (d.master);
}

Graph build (const SessionData& d, const std::vector<int>& own, int masterLatency, const std::function<int (int, int)>& before)
{
    const int count = (int) d.tracks.size();
    Graph g;
    for (int i = 0; i < count; ++i)
    {
        const auto& t = d.tracks[(size_t) i];
        if (t.isVca)
            continue;
        g.edges.push_back ({ i, indexOf (d, t.output), -1 });        // indexOf is -1, the master, when unset
        for (int s = 0; s < (int) t.sends.size(); ++s)
            if (const int to = indexOf (d, t.sends[(size_t) s].target); to >= 0)
                g.edges.push_back ({ i, to, s });
    }

    for (int i = -1; i < count; ++i)
    {
        const auto& inserts = i < 0 ? d.master.inserts : d.tracks[(size_t) i].inserts;
        for (int k = 0; k < (int) inserts.size(); ++k)
            if (const int from = indexOf (d, inserts[(size_t) k].sidechain); from >= 0)
            {
                Edge e { from, i, -1 };
                e.insert = k;
                g.edges.push_back (e);
            }
    }

    // Order: repeatedly take whatever has no unplaced input.
    std::vector<bool> placed ((size_t) count, false);
    for (bool found = true; found;)
    {
        found = false;
        for (int i = 0; i < count; ++i)
            if (! placed[(size_t) i] && std::none_of (g.edges.begin(), g.edges.end(), [&] (auto& e) { return e.to == i && ! placed[(size_t) e.from]; }))
            {
                placed[(size_t) i] = found = true;
                g.order.push_back (i);
            }
    }

    // Latency from each fader to the output, working back from the end.
    g.downstream.assign ((size_t) count, 0);
    const auto arrival = [&] (const Edge& e)
    {
        const int whole = e.to == Edge::master ? masterLatency : own[(size_t) e.to] + g.downstream[(size_t) e.to];
        return e.insert >= 0 && before != nullptr ? whole - before (e.to, e.insert) : whole;
    };
    for (auto i = g.order.rbegin(); i != g.order.rend(); ++i)
        for (auto& e : g.edges)
            if (e.from == *i)
                g.downstream[(size_t) *i] = juce::jmax (g.downstream[(size_t) *i], arrival (e));
    for (auto& e : g.edges)
        e.delay = g.downstream[(size_t) e.from] - arrival (e);

    // Solo: hear a connection if it carries a soloed channel onward, or leads to one.
    std::vector<bool> carries ((size_t) count, false), leads ((size_t) count, false);
    bool any = false;
    for (int i = 0; i < count; ++i)
        if (d.tracks[(size_t) i].solo && ! d.tracks[(size_t) i].isVca)
            any = carries[(size_t) i] = leads[(size_t) i] = true;
    if (any)
    {
        for (int i : g.order)
            for (auto& e : g.edges)
                if (e.insert < 0 && e.to == i && carries[(size_t) e.from])
                    carries[(size_t) i] = true;
        for (auto i = g.order.rbegin(); i != g.order.rend(); ++i)
            for (auto& e : g.edges)
                if (e.insert < 0 && e.to == *i && leads[(size_t) *i])
                    leads[(size_t) e.from] = true;
        for (auto& e : g.edges)
            e.open = e.insert >= 0 || carries[(size_t) e.from] || (e.to >= 0 && leads[(size_t) e.to]);
    }
    return g;
}

//==============================================================================
float valueAt (const std::vector<AutomationPoint>& p, juce::int64 position, float fallback)
{
    if (p.empty())
        return fallback;
    const auto after = std::upper_bound (p.begin(), p.end(), position, [] (juce::int64 x, auto& q) { return x < q.position; });
    if (after == p.begin()) return after->value;
    const auto before = after - 1;
    if (after == p.end() || after->position == before->position) return before->value;
    const float along = (float) ((double) (position - before->position) / (double) (after->position - before->position));
    return before->value + (after->value - before->value) * along;
}

float heldAt (const std::vector<AutomationPoint>& p, juce::int64 position, float fallback)
{
    if (p.empty())
        return fallback;
    const auto after = std::upper_bound (p.begin(), p.end(), position, [] (juce::int64 x, auto& q) { return x < q.position; });
    return after == p.begin() ? after->value : (after - 1)->value;
}

void writeRange (std::vector<AutomationPoint>& lane, std::vector<AutomationPoint> recorded, float before, juce::int64 glide)
{
    if (recorded.empty())
        return;
    const auto from = recorded.front().position, to = recorded.back().position + glide;
    const float entry = valueAt (lane, from, before), exit = valueAt (lane, to, before);
    const bool followed = ! lane.empty() && lane.back().position > to;

    lane.erase (std::remove_if (lane.begin(), lane.end(), [&] (auto& q) { return q.position >= from && q.position <= to; }), lane.end());
    if (from > 0)
        lane.push_back ({ from - 1, entry });                  // hold the old value right up to the new move
    if (followed)
        recorded.push_back ({ to, exit });
    lane.insert (lane.end(), recorded.begin(), recorded.end());
    std::stable_sort (lane.begin(), lane.end(), [] (auto& x, auto& y) { return x.position < y.position; });
}

void thin (std::vector<AutomationPoint>& p, float tolerance)
{
    if (p.size() < 3)
        return;
    std::vector<AutomationPoint> kept { p.front() };
    size_t anchor = 0;
    for (size_t i = 2; i < p.size(); ++i)
    {
        const std::vector<AutomationPoint> line { p[anchor], p[i] };
        bool straight = true;
        for (size_t k = anchor + 1; k < i && straight; ++k)
            straight = std::abs (valueAt (line, p[k].position, 0.0f) - p[k].value) <= tolerance;
        if (! straight)
        {
            anchor = i - 1;
            kept.push_back (p[anchor]);
        }
    }
    kept.push_back (p.back());
    p = std::move (kept);
}
} // namespace sf::mix
