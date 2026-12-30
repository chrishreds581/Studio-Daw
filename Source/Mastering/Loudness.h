#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <vector>

namespace sf
{
/** Finds how high the wave goes between the samples, by filling in three more points between each pair. */
class TruePeakFollower
{
public:
    /** The highest of the four points that follow the sample taken `latency` samples ago. */
    float push (float x) noexcept;
    void reset() noexcept { history.fill (0.0f); at = 0; }
    static constexpr int taps = 24, latency = taps / 2;

private:
    std::array<float, 2 * taps> history {};         // written twice, so a run of `taps` is always contiguous
    int at = 0;
};

/** Loudness as streaming services and broadcasters measure it (ITU-R BS.1770-4 and EBU R 128). One thread. */
class LoudnessMeter
{
public:
    void prepare (double sampleRate);
    void reset();
    void process (const float* left, const float* right, int frames);

    static constexpr float silence = -120.0f;
    float getMomentary() const noexcept            { return momentary; }          // last 0.4 s, LUFS
    float getShortTerm() const noexcept            { return shortTerm; }          // last 3 s
    /** The whole programme, leaving out silences and quiet passages. */
    float getIntegrated() const;
    /** How far apart the quiet and loud parts are, in LU. */
    float getRange() const;
    float getMaxMomentary() const noexcept         { return maxMomentary; }
    float getMaxShortTerm() const noexcept         { return maxShortTerm; }
    float getTruePeakDb() const noexcept           { return juce::Decibels::gainToDecibels (truePeak, silence); }
    double getSeconds() const noexcept             { return (double) steps.size() * 0.1; }
    /** Peak to loudness: how much punch is left. */
    float getPeakToLoudness() const                { return getTruePeakDb() - getIntegrated(); }

private:
    struct Filter
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        double process (double x) noexcept { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
    };
    void finishStep();
    static float toLufs (double power) { return power > 1.0e-12 ? (float) (-0.691 + 10.0 * std::log10 (power)) : silence; }

    Filter shelf[2], cut[2];
    TruePeakFollower peaks[2];
    int stepLength = 4800, inStep = 0;
    double sum = 0.0;
    std::vector<double> steps;                      // mean power of each tenth of a second
    std::vector<double> gated, shorts;              // power of each 0.4 s and 3 s window
    float momentary = silence, shortTerm = silence, maxMomentary = silence, maxShortTerm = silence, truePeak = 0.0f;
};
} // namespace sf
