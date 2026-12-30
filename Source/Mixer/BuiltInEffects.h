#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

namespace sf
{
/** 581's own channel effects. Like its instruments, the host sees them as ordinary plugins. */
std::vector<juce::PluginDescription> getBuiltInEffects();
/** Null if the description isn't one of them. */
std::unique_ptr<juce::AudioPluginInstance> createBuiltInEffect (const juce::PluginDescription&);

namespace effects
{
/** Loads a .nam amp or an impulse response, whichever the file is, into side 0 or 1 of a "581 Dual Amp". Message thread. */
juce::Result loadDualAmp (juce::AudioProcessor&, int side, const juce::File&);
void clearDualAmp (juce::AudioProcessor&, int side, bool amp);
}
} // namespace sf
