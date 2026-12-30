#pragma once
#include "../ProjectManager/Session.h"
#include <functional>

/** Signal flow between tracks, buses and the master. Plain functions on the document. */
namespace sf::mix
{
/** One connection. `send` is the index into the track's sends, or -1 for its main output. */
struct Edge
{
    int from = 0, to = master, send = -1;
    int delay = 0;                     // samples to wait so that parallel paths arrive together
    bool open = true;                  // false when solo elsewhere silences this path
    int insert = -1;                   // for a sidechain: which of `to`'s plugins it goes to
    static constexpr int master = -1;
};

struct Graph
{
    std::vector<int> order;            // track indices; everything feeding a bus comes before it
    std::vector<Edge> edges;
    std::vector<int> downstream;       // by track: latency between its fader and the final output
};

/** `ownLatency` is each track's plugin latency. `latencyBefore` (track, insert) is how much of it comes before a
    plugin, for lining up sidechains; track is -1 for the master. */
Graph build (const SessionData&, const std::vector<int>& ownLatency, int masterLatency, const std::function<int (int, int)>& latencyBefore = {});

int indexOf (const SessionData&, const juce::String& id);
/** True if `from` may feed `to`: a bus, and not one that already feeds `from`. */
bool canRoute (const SessionData&, const juce::String& from, const juce::String& to);
/** True if a plugin on `to`, which may be "master", can listen to `from` without going in a circle. */
bool canSidechain (const SessionData&, const juce::String& from, const juce::String& to);
/** Drops connections to things that no longer exist or would go in circles. */
void tidy (SessionData&);

// Automation ------------------------------------------------------------------
float valueAt (const std::vector<AutomationPoint>&, juce::int64 position, float fallback);
/** For switches: the last point's value, without sliding to the next. */
float heldAt (const std::vector<AutomationPoint>&, juce::int64 position, float fallback);
/** Replaces what is between the first and last new point, then takes `glide` samples to return to what was there.
    `before` is the value that applied until then. */
void writeRange (std::vector<AutomationPoint>&, std::vector<AutomationPoint> recorded, float before, juce::int64 glide);
/** Removes points that a straight line through their neighbours explains to within `tolerance`. */
void thin (std::vector<AutomationPoint>&, float tolerance);
} // namespace sf::mix
