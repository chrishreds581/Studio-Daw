#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

namespace sf
{
/** 581's own instruments, presented to the host exactly like installed plugins, so saving, windows, export and
    delay compensation need nothing special. */
std::unique_ptr<juce::AudioPluginFormat> createBuiltInFormat();
std::vector<juce::PluginDescription> getBuiltInInstruments();
} // namespace sf
