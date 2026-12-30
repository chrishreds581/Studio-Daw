#pragma once
#include "AudioEngine.h"
#include <functional>

namespace sf
{
/** Runs an engine that has no device from the start of the song and writes what it plays to a WAV file. Because it is
    the same engine that plays live, routing, plugins and automation can't differ between the two.

    16 and 24-bit files get TPDF dither; 32-bit is float. `progress` returns false to cancel. */
juce::Result renderToWav (AudioEngine&, juce::int64 lengthInFrames, int bitDepth, const juce::File& destination,
                          const std::function<bool (double)>& progress);
} // namespace sf
