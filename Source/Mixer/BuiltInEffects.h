#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

namespace sf
{
/** 581's own channel effects. Like its instruments, the host sees them as ordinary plugins. */
std::vector<juce::PluginDescription> getBuiltInEffects();
/** Null if the description isn't one of them. */
std::unique_ptr<juce::AudioPluginInstance> createBuiltInEffect (const juce::PluginDescription&);
} // namespace sf
