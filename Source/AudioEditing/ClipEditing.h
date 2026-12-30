#pragma once
#include "../ProjectManager/Session.h"
#include <set>

/** Edits on the document's clips. Plain functions on plain data: the interface previews a drag by applying the
    same function to a copy, and undo is a matter of keeping the previous document. */
namespace sf::edit
{
using Selection = std::set<juce::String>;      // clip ids

struct Copied { int track; ClipData clip; };   // track relative to the topmost copied clip
using Clipboard = std::vector<Copied>;

const ClipData* find (const SessionData&, const juce::String& clipId, int* track = nullptr);
ClipData* find (SessionData&, const juce::String& clipId, int* track = nullptr);

/** Moves along the timeline and between tracks, stopping at the edges. Audio and MIDI stay on their own kind
    of track. Moved clips land on top. */
void move (SessionData&, const Selection&, juce::int64 delta, int trackDelta);
/** Moves the left or right edge; audio can't be trimmed out past the ends of its file. */
void trimStart (SessionData&, const Selection&, juce::int64 delta);
void trimEnd (SessionData&, const Selection&, juce::int64 delta);
/** Splits clips that contain `position`; with nothing selected, every such clip. Selects the right-hand parts. */
void split (SessionData&, Selection&, juce::int64 position);
void remove (SessionData&, const Selection&);
Clipboard copy (const SessionData&, const Selection&);
/** Puts the earliest copied clip at `position` and the topmost on `track`; selects the new clips. */
void paste (SessionData&, const Clipboard&, juce::int64 position, int track, Selection&);
/** Repeats the selection directly after itself, rounded up to `step` samples if that isn't 0. */
void duplicate (SessionData&, Selection&, double step);
void setFades (SessionData&, const Selection&, std::optional<juce::int64> in, std::optional<juce::int64> out);
void changeGain (SessionData&, const Selection&, float dbDelta);
void reverse (SessionData&, const Selection&);
/** Fades each selected clip across wherever it overlaps an earlier clip. */
void crossfade (SessionData&, const Selection&);
/** Changes tempo. MIDI and the loop keep their bars; audio keeps its place in time. */
void setTempo (SessionData&, Tempo first, std::vector<TempoChange>);
void setTempo (SessionData&, Tempo first);
/** Changes the tempo that applies at a bar, up to the next change. */
void setTempoAt (SessionData&, juce::int64 bar, Tempo);
/** Starts a new tempo at a bar, or with nothing, removes the change there. */
void putTempoChange (SessionData&, int bar, std::optional<Tempo>);
/** Puts a MIDI clip somewhere else, keeping its length in beats. */
void place (ClipData&, const TempoMap&, juce::int64 newStart);
} // namespace sf::edit
