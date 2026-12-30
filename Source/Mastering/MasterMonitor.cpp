#include "MasterMonitor.h"

namespace sf
{
void MasterMonitor::reset()
{
    output.reset();
    input.reset();
    average.fill (0.0);
    averaged = 0;
    history.clear();
    mono.clear();
    measured = false;
}

void MasterMonitor::update (AudioEngine& engine)
{
    const double now = engine.getSampleRate();
    if (now > 0.0 && ! juce::approximatelyEqual (now, rate))
    {
        rate = now;
        output.prepare (rate);
        input.prepare (rate);
        reset();
    }
    if (rate <= 0.0)
        return;

    const bool playing = engine.getState() == AudioEngine::State::playing;
    if (playing && ! wasPlaying)
        reset();
    wasPlaying = playing;

    engine.masterInput.read (l, r);
    if (playing)
        input.process (l.data(), r.data(), (int) l.size());

    engine.masterOutput.read (l, r);
    const auto n = l.size();
    if (n == 0)
        return;

    double lr = 0, ll = 0, rr = 0;
    recent.clear();
    for (size_t i = 0; i < n; ++i)
    {
        lr += l[i] * r[i];
        ll += l[i] * l[i];
        rr += r[i] * r[i];
        if (i % 4 == 0 && recent.size() < 700) recent.push_back ({ l[i], r[i] });
    }
    const double power = std::sqrt (ll * rr);
    correlation += ((power > 1.0e-9 ? (float) (lr / power) : 0.0f) - correlation) * 0.2f;

    if (playing)
    {
        output.process (l.data(), r.data(), (int) n);
        measured = true;
        while ((double) history.size() < output.getSeconds() * 10.0 - 0.5) history.push_back (output.getShortTerm());
    }

    for (size_t i = 0; i < n; ++i) mono.push_back (0.5f * (l[i] + r[i]));
    while (mono.size() >= (size_t) SpectrumBands::size)
    {
        SpectrumBands::Levels one;
        bands.analyse (mono.data(), rate, one);
        for (size_t b = 0; b < one.size(); ++b)
        {
            live[b] = juce::jmax (one[b], live[b] * 0.75);
            if (playing) average[b] += one[b];
        }
        if (playing) ++averaged;
        mono.erase (mono.begin(), mono.begin() + SpectrumBands::size / 4);
    }
}
} // namespace sf
