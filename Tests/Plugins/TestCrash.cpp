// A VST3 effect that takes its process down as soon as it is created, for testing the scanner.
#include <juce_audio_processors/juce_audio_processors.h>
#include <cstdlib>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { std::_Exit (3); }
