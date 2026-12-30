#pragma once
#include "../AudioEngine/AudioEngine.h"
#include "../Mastering/Loudness.h"
#include <functional>

namespace sf
{
struct ExportFormat
{
    enum class Type { wav, aiff, flac, mp3 } type = Type::wav;
    int quality = 24;                          // bits, or kilobits per second for MP3; 32-bit WAV is floating point

    juce::String getExtension() const;
    juce::String getName() const;
    static const std::vector<ExportFormat>& getAll();
};

struct ExportReport { juce::String name; float loudness = 0.0f, truePeak = 0.0f, range = 0.0f; };

/** Runs an engine that has no device from the start of the song and writes what it plays to every target at once.
    Because it is the same engine that plays live, routing, plugins and automation can't differ between the two.

    16 and 24-bit files get TPDF dither. No existing file is touched unless everything succeeds.
    `progress` returns false to cancel. */
juce::Result renderToFiles (AudioEngine&, juce::int64 lengthInFrames, const std::vector<std::pair<juce::File, ExportFormat>>& targets,
                            const juce::String& title, ExportReport*, const std::function<bool (double)>& progress);

/** After a render: stops, and runs in silence until reverbs and delays have emptied. */
void settle (AudioEngine&, double seconds);
} // namespace sf
