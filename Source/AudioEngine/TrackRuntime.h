#pragma once
#include "PlaybackStream.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <bitset>

namespace sf
{
/** Peak meter written by the audio thread and read-and-reset by the UI. */
class PeakMeter
{
public:
    void push (int channel, const float* data, int n) noexcept
    {
        const auto r = juce::FloatVectorOperations::findMinAndMax (data, n);
        const float peak = juce::jmax (-r.getStart(), r.getEnd());
        auto& p = peaks[channel];
        if (peak > p.load (std::memory_order_relaxed))
            p.store (peak, std::memory_order_relaxed);

        // The average power over the last few hundredths of a second, for the VU needles
        float sum = 0.0f;
        for (int i = 0; i < n; ++i)
            sum += data[i] * data[i];
        const float keep = 1500.0f / (1500.0f + (float) n), before = powers[channel].load (std::memory_order_relaxed);
        const float now = sum / (float) juce::jmax (1, n) * (1.0f - keep) + before * keep;
        powers[channel].store (std::isfinite (now) && now > 1.0e-12f ? now : 0.0f, std::memory_order_relaxed);
    }

    float getPower (int channel) const noexcept { return powers[channel].load (std::memory_order_relaxed); }
    float takePeak (int channel) noexcept { return peaks[channel].exchange (0.0f, std::memory_order_relaxed); }

private:
    std::atomic<float> peaks[2] { { 0.0f }, { 0.0f } }, powers[2] { { 0.0f }, { 0.0f } };
};

struct StereoGain { float left, right; };

/** Mono sources use a constant-power pan (-3 dB centre); stereo sources use a balance control (0 dB centre). */
inline StereoGain panGains (float gain, float pan, bool stereoSource) noexcept
{
    if (stereoSource)
        return { gain * juce::jmin (1.0f, 1.0f - pan), gain * juce::jmin (1.0f, 1.0f + pan) };

    const float angle = (pan + 1.0f) * juce::MathConstants<float>::pi * 0.25f;
    return { gain * std::cos (angle), gain * std::sin (angle) };
}

/** Everything the audio thread needs to know about one track. */
struct TrackRuntime
{
    explicit TrackRuntime (double sampleRate) : playback (sampleRate) {}

    // Written by the message thread, read by the audio thread
    std::atomic<float> gain { 1.0f }, pan { 0.0f }, vca { 1.0f };
    std::atomic<bool>  touchGain { false }, touchPan { false }, touchVca { false };      // a hand on the control overrides its automation
    std::atomic<bool>  mute { false }, invert { false }, monitor { false }, stereo { false };
    std::atomic<bool>  playsKeys { false };  // instrument track that should sound live MIDI
    std::atomic<int>   inputChannel { 0 };   // physical device channel; stereo uses this and the next

    PlaybackStream playback;
    PeakMeter outputMeter, inputMeter;

    // Audio thread, or whichever helper is working on this track
    std::vector<float> busL { std::vector<float> (AudioChunk::capacity) }, busR { std::vector<float> (AudioChunk::capacity) };
    std::vector<float> outL { std::vector<float> (AudioChunk::capacity) }, outR { std::vector<float> (AudioChunk::capacity) };      // after the fader
    std::vector<float> preL { std::vector<float> (AudioChunk::capacity) }, preR { std::vector<float> (AudioChunk::capacity) };      // before it, if a send wants that
    float cost = 0.0f;                       // seconds the plugins take, averaged
    juce::SmoothedValue<float> gainL, gainR;
    float handGain = 0.0f, handPan = 0.0f;   // what the controls say, smoothed, or the curve while that is in charge
    bool smoothersReady = false, silent = false, hasPre = false;
    std::bitset<128> sounding, live;         // notes started by clips and by hand
    juce::uint32 midiGeneration = 0;
};
} // namespace sf
