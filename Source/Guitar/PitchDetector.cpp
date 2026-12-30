#include "PitchDetector.h"
#include <complex>

namespace sf
{
PitchDetector::PitchDetector (double r) : rate (r), factor (juce::jmax (1, (int) (r / 22000.0))), window ((int) (r * 0.19))
{
    small.resize ((size_t) (window / factor));
    score.resize (small.size() / 2);
}

PitchDetector::Result PitchDetector::analyse (const float* in)
{
    // Average down to about 22 kHz, which also takes the edge off pick noise.
    const int count = (int) small.size();
    double power = 0.0, mean = 0.0;
    for (int i = 0; i < count; ++i)
    {
        float sum = 0.0f;
        for (int k = 0; k < factor; ++k) sum += in[i * factor + k];
        small[(size_t) i] = sum / (float) factor;
        mean += small[(size_t) i];
    }
    mean /= count;
    for (auto& s : small) { s -= (float) mean; power += s * s; }
    if (power / count < 1.0e-8)                                     // about -80 dB
        return {};

    // Normalised square difference: 1 where the wave repeats exactly.
    const double slow = rate / factor;
    const int first = juce::jmax (2, (int) (slow / 1500.0)), last = juce::jmin ((int) score.size() - 1, (int) (slow / 22.0));
    for (int lag = 0; lag <= last; ++lag)
    {
        double match = 0.0, energy = 0.0;
        for (int i = 0; i + lag < count; ++i)
        {
            const double a = small[(size_t) i], b = small[(size_t) (i + lag)];
            match += a * b;
            energy += a * a + b * b;
        }
        score[(size_t) lag] = energy > 0.0 ? (float) (2.0 * match / energy) : 0.0f;
    }

    // The first peak nearly as high as the best one is the period; later ones are its multiples.
    int lag = 1;
    while (lag < last && score[(size_t) lag] > 0.0f) ++lag;
    float best = 0.0f;
    std::vector<std::pair<int, float>> peaks;
    for (int i = juce::jmax (lag, first); i < last; ++i)
        if (score[(size_t) i] > 0.0f && score[(size_t) i] > score[(size_t) i - 1] && score[(size_t) i] >= score[(size_t) i + 1])
        {
            // The true height, between the samples
            const float left = score[(size_t) i - 1], middle = score[(size_t) i], right = score[(size_t) i + 1], curve = left - 2.0f * middle + right;
            const float height = curve < -1.0e-9f ? middle - juce::square (left - right) / (8.0f * curve) : middle;
            peaks.emplace_back (i, height);
            best = juce::jmax (best, height);
        }
    if (best < 0.8f)
        return {};
    int chosen = peaks.front().first;
    for (auto [p, height] : peaks)
        if (height >= best * 0.93f) { chosen = p; break; }

    const auto summit = [] (double left, double middle, double right)
    {
        const double curve = left - 2.0 * middle + right;
        return std::abs (curve) > 1.0e-12 ? juce::jlimit (-1.0, 1.0, 0.5 * (left - right) / curve) : 0.0;
    };
    double period = (chosen + summit (score[(size_t) chosen - 1], score[(size_t) chosen], score[(size_t) chosen + 1])) * factor;

    // Measure again at the full rate across as many periods as fit in half the window, doubling each time.
    const auto difference = [&] (int by)
    {
        double sum = 0.0, energy = 1.0e-30;            // relative to the energy, so a dying note isn't misread
        for (int i = 0; i + by < window; ++i)
        {
            const double a = in[i] - mean, b = in[i + by] - mean;
            sum += (a - b) * (a - b);
            energy += a * a + b * b;
        }
        return sum / energy;
    };
    const int most = juce::jmax (1, (int) (window * 0.65 / period));
    for (int periods = 1;; periods = juce::jmin (most, periods * 2))
    {
        const int centre = (int) std::lround (period * periods);
        int at = centre;
        double lowest = difference (centre);
        const int reach = juce::jmax (1, periods == 1 ? factor : 2);
        for (int o = -reach; o <= reach; ++o)
            if (const double d = centre + o > 0 ? difference (centre + o) : lowest; d < lowest) { lowest = d; at = centre + o; }
        if (at > 1)
            period = (at + summit (difference (at - 1), lowest, difference (at + 1))) / periods;
        if (periods == most) break;
    }

    // Last, see how far the lowest overtones turn between two overlapping stretches. This is the most exact measure there
    // is, but only works once the answer is nearly known.
    const int hop = window / 3, length = window - hop;
    const double hz = rate / period;
    double total = 0.0, weights = 0.0;
    for (int h = 1; h <= 4 && hz * h < rate * 0.4; ++h)
    {
        const double step = juce::MathConstants<double>::twoPi * hz * h / rate;
        std::complex<double> stretch[2];
        const auto turn = std::polar (1.0, -step);
        for (int s = 0; s < 2; ++s)
        {
            auto spin = std::polar (1.0, -step * s * hop);
            for (int i = 0; i < length; ++i, spin *= turn)
                stretch[s] += (0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / length)) * (in[s * hop + i] - mean) * spin;
        }
        const double strength = std::abs (stretch[0]) * std::abs (stretch[1]);
        total += strength * hz * (1.0 + std::arg (stretch[1] * std::conj (stretch[0])) / (step * hop));
        weights += strength;
    }
    const double exact = weights > 0.0 ? total / weights : hz;
    return { std::abs (std::log2 (exact / hz)) < 0.02 ? exact : hz, score[(size_t) chosen] };
}

NoteName NoteName::from (double hz, double a4)
{
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const double exact = 69.0 + 12.0 * std::log2 (hz / a4);
    NoteName n;
    n.key = (int) std::lround (exact);
    n.cents = (exact - n.key) * 100.0;
    n.name = names[((n.key % 12) + 12) % 12];
    n.octave = (int) std::floor (n.key / 12.0) - 1;
    return n;
}

const std::vector<Tuning>& getTunings()
{
    static const std::vector<Tuning> all {
        { "Any note", {} },
        { "Guitar: standard E", { 40, 45, 50, 55, 59, 64 } }, { "Guitar: Eb standard", { 39, 44, 49, 54, 58, 63 } }, { "Guitar: D standard", { 38, 43, 48, 53, 57, 62 } },
        { "Guitar: drop D", { 38, 45, 50, 55, 59, 64 } }, { "Guitar: drop C#", { 37, 44, 49, 54, 58, 63 } }, { "Guitar: drop C", { 36, 43, 48, 53, 57, 62 } },
        { "Guitar: drop B", { 35, 42, 47, 52, 56, 61 } }, { "Guitar: drop A", { 33, 40, 45, 50, 54, 59 } },
        { "7-string: standard B", { 35, 40, 45, 50, 55, 59, 64 } }, { "7-string: drop A", { 33, 40, 45, 50, 55, 59, 64 } },
        { "8-string: standard F#", { 30, 35, 40, 45, 50, 55, 59, 64 } }, { "8-string: drop E", { 28, 35, 40, 45, 50, 55, 59, 64 } },
        { "Bass: standard E", { 28, 33, 38, 43 } }, { "Bass: drop D", { 26, 33, 38, 43 } }, { "Bass: drop C", { 24, 31, 36, 41 } },
        { "Bass: 5-string B", { 23, 28, 33, 38, 43 } }, { "Bass: 5-string drop A", { 21, 28, 33, 38, 43 } }
    };
    return all;
}
} // namespace sf
