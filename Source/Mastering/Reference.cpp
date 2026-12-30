#include "Reference.h"

namespace sf
{
std::shared_ptr<const ReferenceTrack> ReferenceTrack::load (const juce::File& f, const std::function<bool()>& cancelled)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f));
    if (reader == nullptr || reader->lengthInSamples < SpectrumBands::size || (double) reader->lengthInSamples > reader->sampleRate * 1200.0)
        return {};

    auto t = std::make_shared<ReferenceTrack>();
    const int length = (int) reader->lengthInSamples;
    t->rate = reader->sampleRate;
    t->audio.setSize (2, length);
    LoudnessMeter meter;
    meter.prepare (t->rate);
    constexpr int piece = 65536;
    for (int at = 0; at < length; at += piece)
    {
        const int n = juce::jmin (piece, length - at);
        reader->read (&t->audio, at, n, at, true, true);       // mono files fill both sides
        meter.process (t->audio.getReadPointer (0, at), t->audio.getReadPointer (1, at), n);
        if (cancelled != nullptr && cancelled())
            return {};
    }
    t->loudness = meter.getIntegrated();
    t->truePeak = meter.getTruePeakDb();
    t->range = meter.getRange();

    SpectrumBands bands;
    SpectrumBands::Levels one;
    std::vector<float> mono ((size_t) SpectrumBands::size);
    int windows = 0;
    const int hop = juce::jmax (SpectrumBands::size / 2, length / 1500);
    for (int at = 0; at + SpectrumBands::size <= length; at += hop, ++windows)
    {
        for (int i = 0; i < SpectrumBands::size; ++i) mono[(size_t) i] = 0.5f * (t->audio.getSample (0, at + i) + t->audio.getSample (1, at + i));
        bands.analyse (mono.data(), t->rate, one);
        for (size_t b = 0; b < one.size(); ++b) t->spectrum[b] += one[b];
    }
    for (auto& p : t->spectrum) p /= windows;

    for (int i = 0; i < 1000; ++i)
    {
        const int from = (int) ((juce::int64) length * i / 1000), to = juce::jmax (from + 1, (int) ((juce::int64) length * (i + 1) / 1000));
        t->outline.push_back (t->audio.getMagnitude (from, to - from));
    }
    return t;
}
} // namespace sf
