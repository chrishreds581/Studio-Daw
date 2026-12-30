#include "EffectBase.h"
#include <complex>

namespace sf::effects
{
double Matched::analogue (Type type, double x, double db, double q)
{
    const std::complex<double> s (0.0, x);
    const auto s2 = s * s;
    const double A = std::pow (10.0, db / 40.0), k = std::sqrt (A) / q;
    switch (type)
    {
        case Type::bell:      return std::abs ((s2 + s * (A / q) + 1.0) / (s2 + s / (A * q) + 1.0));
        case Type::lowShelf:  return std::abs (A * (s2 + s * k + A) / (A * s2 + s * k + 1.0));
        case Type::highShelf: return std::abs (A * (A * s2 + s * k + 1.0) / (s2 + s * k + A));
        case Type::lowCut:    return std::abs (s2 / (s2 + s / q + 1.0));
        case Type::highCut:   return std::abs (1.0 / (s2 + s / q + 1.0));
        case Type::notch:     return std::abs ((s2 + 1.0) / (s2 + s / q + 1.0));
    }
    return 1.0;
}

void Matched::set (Type type, double rate, double hz, double db, double q) noexcept
{
    if (type == Type::bell && db < 0.0)              // a cut is the exact opposite of the same boost
    {
        set (type, rate, hz, -db, q);
        const double g = 1.0 / b0, n1 = b1 * g, n2 = b2 * g;
        b0 = g;
        b1 = a1 * g;
        b2 = a2 * g;
        a1 = n1;
        a2 = n2;
        return;
    }

    const double w = 2.0 * pi * juce::jlimit (5.0, rate * 0.47, hz) / rate, A = std::pow (10.0, db / 40.0);

    // Where the analogue poles are
    double pole = w, damping = 1.0 / (2.0 * q);
    if (type == Type::bell)      damping /= A;
    if (type == Type::lowShelf)  pole /= std::sqrt (A);
    if (type == Type::highShelf) pole *= std::sqrt (A);
    pole = juce::jmin (pole, 0.97 * pi);
    const double fall = std::exp (-damping * pole);
    a1 = damping <= 1.0 ? -2.0 * fall * std::cos (std::sqrt (1.0 - damping * damping) * pole)
                        : -(std::exp ((-damping + std::sqrt (damping * damping - 1.0)) * pole) + std::exp ((-damping - std::sqrt (damping * damping - 1.0)) * pole));
    a2 = fall * fall;

    // The squared numerator, from three points on the analogue curve
    const double A0 = (1 + a1 + a2) * (1 + a1 + a2), A1 = (1 - a1 + a2) * (1 - a1 + a2), A2 = -4.0 * a2;
    const double p1 = std::sin (w / 2) * std::sin (w / 2), p0 = 1 - p1, p2 = 4 * p0 * p1;
    if (type == Type::lowCut)                        // both zeros belong at 0 Hz
    {
        b0 = b2 = q * std::sqrt (A0 * p0 + A1 * p1 + A2 * p2) / (4.0 * p1);
        b1 = -2.0 * b0;
        return;
    }
    const auto squared = [] (double v) { return v * v; };
    const double low = squared (analogue (type, 0.0, db, q)), top = squared (analogue (type, pi / w, db, q)), middle = squared (analogue (type, 1.0, db, q));
    const double B0 = low * A0, B1 = top * A1, B2 = (middle * (A0 * p0 + A1 * p1 + A2 * p2) - B0 * p0 - B1 * p1) / p2;

    const double r0 = std::sqrt (B0), r1 = std::sqrt (B1), W = 0.5 * (r0 + r1);
    b0 = 0.5 * (W + std::sqrt (juce::jmax (0.0, W * W + B2)));
    b1 = 0.5 * (r0 - r1);
    b2 = b0 > 1.0e-15 ? -B2 / (4.0 * b0) : 0.0;
}

double Matched::magnitudeAt (double hz, double rate) const
{
    const auto e = std::polar (1.0, -2.0 * pi * hz / rate);
    return std::abs ((b0 + b1 * e + b2 * e * e) / (1.0 + a1 * e + a2 * e * e));
}

void Oversampler::prepare (int stages, int maxBlock)
{
    using O = juce::dsp::Oversampling<float>;
    engine = std::make_unique<O> (2, stages, O::filterHalfBandFIREquiripple, true, true);
    engine->initProcessing ((size_t) maxBlock);
}

//==============================================================================
void HistoryDisplay::timerCallback()
{
    const float reduction = effect.takeReduction();
    history[at] = { toDb (effect.takePeak()), reduction };
    at = (at + 1) % history.size();
    shown = juce::jmax (reduction, shown * 0.9f);
    repaint();
}

void HistoryDisplay::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    g.setColour (juce::Colours::black.withAlpha (0.4f));
    g.fillRoundedRectangle (r, 4.0f);
    for (int db : { 6, 12, 18 })
    {
        const float y = r.getHeight() * (float) db / 24.0f;
        g.setColour (juce::Colours::white.withAlpha (0.1f));
        g.fillRect (0.0f, y, r.getWidth(), 1.0f);
        g.setColour (juce::Colours::white.withAlpha (0.45f));
        g.setFont (juce::FontOptions (10.0f));
        g.drawText ("-" + juce::String (db), juce::Rectangle<float> (3.0f, y - 12.0f, 26.0f, 12.0f), juce::Justification::left);
    }

    juce::Path level, reduction;
    level.startNewSubPath (0.0f, r.getBottom());
    for (size_t i = 0; i < history.size(); ++i)
    {
        const auto [peak, gr] = history[(at + i) % history.size()];
        const float x = r.getWidth() * (float) i / (float) (history.size() - 1);
        level.lineTo (x, r.getHeight() * juce::jlimit (0.0f, 1.0f, -peak / 48.0f));
        const float y = r.getHeight() * juce::jlimit (0.0f, 1.0f, gr / 24.0f);
        i == 0 ? reduction.startNewSubPath (x, y) : reduction.lineTo (x, y);
    }
    level.lineTo (r.getRight(), r.getBottom());
    level.closeSubPath();
    g.reduceClipRegion (getLocalBounds());
    g.setColour (juce::Colour (0xff2f93ea).withAlpha (0.35f));
    g.fillPath (level);
    g.setColour (juce::Colour (0xfff5cb3a));
    g.strokePath (reduction, juce::PathStrokeType (1.8f));
    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    g.drawText (juce::String (shown, 1) + " dB", r.reduced (6.0f, 4.0f), juce::Justification::topRight);
}
} // namespace sf::effects
