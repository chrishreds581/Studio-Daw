#pragma once
#include "PlaybackStream.h"
#include "../PluginHost/PluginSlot.h"
#include "../MIDI/MidiEngine.h"
#include <functional>

namespace sf
{
/** One track's contribution to an offline mixdown. */
struct OfflineTrack
{
    ClipSources clips;
    float gain = 1.0f, pan = 0.0f;
    bool stereo = false;
    InsertChain inserts;      // instances made for this render, not the ones being played
    std::shared_ptr<PluginSlot> instrument;
    std::shared_ptr<const MidiSequence> midi;

    int getLatency() const { return inserts.getLatency() + (instrument != nullptr ? instrument->getLatency() : 0); }
};

/** Renders a stereo mix, including plugins and their tails, to a WAV file, using the same clip reading and pan law as the real-time engine.
    16 and 24-bit files get TPDF dither; 32-bit is float. `progress` returns false to cancel. */
juce::Result renderMixToWav (std::vector<OfflineTrack>&, Tempo, float masterGain, juce::int64 lengthInFrames,
                             double sampleRate, int bitDepth, const juce::File& destination,
                             const std::function<bool (double)>& progress);
} // namespace sf
