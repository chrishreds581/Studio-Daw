#pragma once
#include <juce_core/juce_core.h>
#include <vector>

namespace sf
{
/** Finds the pitch of a single note, from below an 8-string's low string to the top of the neck. Message thread. */
class PitchDetector
{
public:
    explicit PitchDetector (double sampleRate);
    /** How many of the latest samples analyse() wants. */
    int getWindow() const noexcept { return window; }
    struct Result { double hz = 0.0; float clarity = 0.0f; };      // hz is 0 if there is no steady note
    Result analyse (const float* samples);

private:
    const double rate;
    const int factor, window;                       // the first look is at a lower rate
    std::vector<float> small, score;
};

struct NoteName
{
    juce::String name;
    int octave = 0, key = 0;
    double cents = 0.0;
    static NoteName from (double hz, double a4);
    static double toHz (int key, double a4) { return a4 * std::pow (2.0, (key - 69) / 12.0); }
};

struct Tuning { const char* name; std::vector<int> keys; };        // low string first
const std::vector<Tuning>& getTunings();
} // namespace sf
