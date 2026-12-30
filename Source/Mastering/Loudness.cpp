#include "Loudness.h"

namespace sf
{
static double besselI0 (double x)
{
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 40; ++k) sum += term *= juce::square (x / (2.0 * k));
    return sum;
}

/** One windowed-sinc kernel per in-between position. */
static const std::array<std::array<float, TruePeakFollower::taps>, 3>& kernels()
{
    static const auto table = []
    {
        std::array<std::array<float, TruePeakFollower::taps>, 3> t {};
        constexpr double pi = juce::MathConstants<double>::pi, half = TruePeakFollower::taps / 2;
        for (int k = 0; k < 3; ++k)
        {
            double total = 0.0;
            std::array<double, TruePeakFollower::taps> v {};
            for (int i = 0; i < TruePeakFollower::taps; ++i)
            {
                const double x = i - (half - 1.0) - 0.25 * (k + 1), w = x / half;
                v[(size_t) i] = std::sin (pi * x) / (pi * x) * besselI0 (5.0 * std::sqrt (juce::jmax (0.0, 1.0 - w * w))) / besselI0 (5.0);
                total += v[(size_t) i];
            }
            for (int i = 0; i < TruePeakFollower::taps; ++i) t[(size_t) k][(size_t) i] = (float) (v[(size_t) i] / total);
        }
        return t;
    }();
    return table;
}

float TruePeakFollower::push (float x) noexcept
{
    history[(size_t) at] = history[(size_t) (at + taps)] = x;
    at = (at + 1) % taps;
    const float* oldest = history.data() + at;
    float most = std::abs (oldest[taps / 2 - 1]);
    static const auto& table = kernels();
    for (auto& k : table)
    {
        float sum = 0.0f;
        for (int i = 0; i < taps; ++i) sum += oldest[i] * k[(size_t) i];
        most = juce::jmax (most, std::abs (sum));
    }
    return most;
}

//==============================================================================
void LoudnessMeter::prepare (double rate)
{
    // The standard gives its filters for 48 kHz; these are the analogue ones behind them, so any rate reads the same.
    const double pi = juce::MathConstants<double>::pi;
    Filter s, c;
    {
        const double K = std::tan (pi * 1681.974450955533 / rate), Q = 0.7071752369554196, high = std::pow (10.0, 3.999843853973347 / 20.0), band = std::pow (high, 0.4996667741545416);
        const double a0 = 1 + K / Q + K * K;
        s.b0 = (high + band * K / Q + K * K) / a0;
        s.b1 = 2 * (K * K - high) / a0;
        s.b2 = (high - band * K / Q + K * K) / a0;
        s.a1 = 2 * (K * K - 1) / a0;
        s.a2 = (1 - K / Q + K * K) / a0;
    }
    {
        const double K = std::tan (pi * 38.13547087602444 / rate), Q = 0.5003270373238773, a0 = 1 + K / Q + K * K;
        c.b0 = 1; c.b1 = -2; c.b2 = 1;
        c.a1 = 2 * (K * K - 1) / a0;
        c.a2 = (1 - K / Q + K * K) / a0;
    }
    for (int i = 0; i < 2; ++i) { shelf[i] = s; cut[i] = c; }
    stepLength = juce::roundToInt (rate * 0.1);
    reset();
}

void LoudnessMeter::reset()
{
    for (auto* f : { shelf, cut }) for (int i = 0; i < 2; ++i) f[i].z1 = f[i].z2 = 0.0;
    for (auto& p : peaks) p.reset();
    steps.clear();
    gated.clear();
    shorts.clear();
    inStep = 0;
    sum = 0.0;
    momentary = shortTerm = maxMomentary = maxShortTerm = silence;
    truePeak = 0.0f;
}

void LoudnessMeter::process (const float* l, const float* r, int n)
{
    for (int i = 0; i < n; ++i)
    {
        truePeak = juce::jmax (truePeak, peaks[0].push (l[i]), peaks[1].push (r[i]));
        const double a = cut[0].process (shelf[0].process (l[i])), b = cut[1].process (shelf[1].process (r[i]));
        sum += a * a + b * b;
        if (++inStep == stepLength)
            finishStep();
    }
}

void LoudnessMeter::finishStep()
{
    steps.push_back (sum / stepLength);
    sum = 0.0;
    inStep = 0;
    const auto recent = [this] (size_t count)
    {
        double total = 0.0;
        for (size_t i = steps.size() - juce::jmin (count, steps.size()); i < steps.size(); ++i) total += steps[i];
        return total / (double) count;
    };
    const double quick = recent (4), slow = recent (30);
    momentary = toLufs (quick);
    shortTerm = toLufs (slow);
    if (steps.size() >= 4)  { gated.push_back (quick); maxMomentary = juce::jmax (maxMomentary, momentary); }
    if (steps.size() >= 30) { shorts.push_back (slow); maxShortTerm = juce::jmax (maxShortTerm, shortTerm); }
}

static double averageAbove (const std::vector<double>& v, double floor)
{
    double total = 0.0;
    int count = 0;
    for (double p : v) if (p > floor) { total += p; ++count; }
    return count > 0 ? total / count : 0.0;
}
static double powerAt (double lufs) { return std::pow (10.0, (lufs + 0.691) / 10.0); }

float LoudnessMeter::getIntegrated() const
{
    const double quiet = powerAt (-70.0), first = averageAbove (gated, quiet);
    return toLufs (averageAbove (gated, juce::jmax (quiet, first * 0.1)));               // 10 LU below the first answer
}

float LoudnessMeter::getRange() const
{
    const double quiet = powerAt (-70.0), floor = juce::jmax (quiet, averageAbove (shorts, quiet) * 0.01);
    std::vector<double> kept;
    for (double p : shorts) if (p > floor) kept.push_back (p);
    if (kept.size() < 2) return 0.0f;
    std::sort (kept.begin(), kept.end());
    const auto at = [&] (double part) { return kept[(size_t) std::lround (part * (double) (kept.size() - 1))]; };
    return toLufs (at (0.95)) - toLufs (at (0.10));
}
} // namespace sf
