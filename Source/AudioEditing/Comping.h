#pragma once
#include "../ProjectManager/Session.h"

/** Several takes of the same part, and building one performance from the best of each. The takes stay as they were
    recorded; choosing part of one puts a copy of that part among the track's clips. */
namespace sf::edit
{
/** The passes in a recording that went round a loop. `whole` runs on without jumping back. */
std::vector<ClipData> splitPasses (const ClipData& whole, Loop);

/** Adds a recording to a track. If it went round a loop, or something was already recorded there, every version is
    kept as a take. The newest complete one is heard, joined to its surroundings by fades of `edge` samples. */
void addRecording (TrackData&, const ClipData& whole, Loop, juce::int64 edge);

/** Hear this take between two positions, with a crossfade of 2 x `half` samples at each join. */
void chooseTake (TrackData&, const juce::String& takeId, juce::int64 from, juce::int64 to, juce::int64 half);

/** The parts of a take that are being heard. */
std::vector<Loop> getChosenParts (const TrackData&, const TakeData&);
} // namespace sf::edit
