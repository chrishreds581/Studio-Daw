#pragma once
#include "../Mixer/EffectBase.h"

namespace sf::effects
{
/** A speaker cabinet somebody has measured, from a WAV or AIFF file. Kept inside the session, so nothing goes missing
    when the session moves to another computer. */
struct Response
{
    static constexpr double longest = 0.5;                   // seconds
    static constexpr const char* wildcard = "*.wav;*.aif;*.aiff;*.flac";

    /** Trims the silence at the start, fades the end, and sets the level. */
    juce::Result read (const juce::File&);
    void save (juce::XmlElement& parent) const;
    /** False, changing nothing, when there is none or it is damaged. */
    bool restore (const juce::XmlElement& parent);
    bool isEmpty() const noexcept      { return samples.getNumSamples() == 0; }
    double getSeconds() const noexcept { return samples.getNumSamples() / rate; }

    /** What it does to each frequency from 20 Hz to 20 kHz, in dB. Empty when there is no response. */
    std::vector<float> getCurve() const;
    static void paint (juce::Graphics&, juce::Rectangle<float>, const std::vector<float>& curve, const juce::String& whenEmpty);

    juce::AudioBuffer<float> samples;
    double rate = 48000.0;
    juce::String name;
};
} // namespace sf::effects
