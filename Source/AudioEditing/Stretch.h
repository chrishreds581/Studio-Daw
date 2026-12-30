#pragma once
#include "../ProjectManager/Session.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <functional>

namespace sf
{
/** Changing the speed and pitch of recordings independently. The recording itself is never altered: the result is a new
    file beside it, always made from the original, so changing your mind repeatedly costs no quality. */
struct StretchRequest
{
    juce::String clip;                 // id
    double stretch = 1.0;              // length compared with the original recording
    double semitones = 0.0;
    std::optional<double> bpm {};      // the recording's own tempo, if that has just been learnt
    std::optional<juce::int64> start {};      // where the clip should go, if it also moves
};

struct StretchResult
{
    StretchRequest request;
    juce::String file, original;
    juce::int64 length = 0;            // of the file
};

static constexpr double minStretch = 0.25, maxStretch = 4.0, maxSemitones = 24.0;

/** Writes `source`, stretched and shifted, to `dest`. Any thread. `progress` returns false to cancel. */
juce::Result stretchFile (const juce::File& source, const juce::File& dest, double stretch, double semitones, const std::function<bool (double)>& progress);

/** Makes the file a clip needs, or finds the one made last time. Any thread. */
juce::Result prepareStretch (const ClipData&, const juce::File& audioFolder, const StretchRequest&, StretchResult&, const std::function<bool (double)>& progress);

namespace edit
{
/** Points a clip at its new file, keeping the same part of the recording in it. */
void applyStretch (ClipData&, const StretchResult&);
/** What it takes for a clip to play at the song's tempo where it starts. Null if the clip's own tempo isn't known. */
std::optional<StretchRequest> matchTempo (const ClipData&, const TempoMap&);
/** What keeps recordings in their bars after a tempo change. Skips clips whose own tempo isn't known. */
std::vector<StretchRequest> followTempo (const SessionData& before, const SessionData& after);
} // namespace edit
} // namespace sf
