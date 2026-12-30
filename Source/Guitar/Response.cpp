#include "Response.h"

namespace sf::effects
{
namespace
{
double magnitudeDb (const juce::AudioBuffer<float>& b, double rate, double hz)
{
    double re = 0, im = 0;
    for (int i = 0; i < b.getNumSamples(); ++i) { const double a = 2.0 * pi * hz * i / rate; re += b.getSample (0, i) * std::cos (a); im += b.getSample (0, i) * std::sin (a); }
    return 10.0 * std::log10 (juce::jmax (1.0e-12, re * re + im * im));
}
} // namespace

juce::Result Response::read (const juce::File& file)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr || reader->lengthInSamples < 8 || reader->sampleRate <= 0.0)
        return juce::Result::fail (file.getFileName() + " isn't an audio file 581 can read.");
    juce::AudioBuffer<float> b (juce::jlimit (1, 2, (int) reader->numChannels), (int) juce::jmin (reader->lengthInSamples, (juce::int64) (reader->sampleRate * 10.0)));
    reader->read (&b, 0, b.getNumSamples(), 0, true, true);

    // Leave out the silence before the sound arrives, and anything after half a second.
    const float top = b.getMagnitude (0, b.getNumSamples());
    if (! std::isfinite (top) || top < 1.0e-6f)
        return juce::Result::fail (file.getFileName() + " is silent.");
    int start = 0;
    while (b.getMagnitude (start, 1) < top * 0.003f) ++start;
    start = juce::jmax (0, start - 4);
    const int length = juce::jmin (b.getNumSamples() - start, (int) (reader->sampleRate * longest));
    if (b.getNumSamples() > start + length && (double) b.getNumSamples() / reader->sampleRate > 5.0)
        return juce::Result::fail (file.getFileName() + " is " + juce::String ((double) reader->lengthInSamples / reader->sampleRate, 1) + " seconds long. That looks like a recording, not an impulse response.");
    samples.setSize (b.getNumChannels(), length);
    for (int c = 0; c < b.getNumChannels(); ++c) samples.copyFrom (c, 0, b, c, start, length);
    rate = reader->sampleRate;
    name = file.getFileNameWithoutExtension();
    const int tail = juce::jmin (length / 4, (int) (rate * 0.01));
    samples.applyGainRamp (length - tail, tail, 1.0f, 0.0f);

    // Every cabinet ends up about as loud: level the middle of the range, where a guitar lives.
    double sum = 0.0;
    int count = 0;
    for (double hz = 150.0; hz < 4000.0; hz *= 1.06, ++count) sum += magnitudeDb (samples, rate, hz);
    samples.applyGain ((float) std::pow (10.0, -sum / count / 20.0));
    return juce::Result::ok();
}

void Response::save (juce::XmlElement& parent) const
{
    if (isEmpty()) return;
    juce::MemoryOutputStream m;
    for (int c = 0; c < samples.getNumChannels(); ++c)
        for (int i = 0; i < samples.getNumSamples(); ++i) m.writeFloat (samples.getSample (c, i));
    auto* e = parent.createNewChildElement ("RESPONSE");
    e->setAttribute ("name", name);
    e->setAttribute ("rate", rate);
    e->setAttribute ("channels", samples.getNumChannels());
    e->addTextElement (juce::Base64::toBase64 (m.getData(), m.getDataSize()));
}

bool Response::restore (const juce::XmlElement& parent)
{
    const auto* e = parent.getChildByName ("RESPONSE");
    if (e == nullptr) return false;
    juce::MemoryOutputStream m;
    const int channels = juce::jlimit (1, 2, e->getIntAttribute ("channels", 1));
    const double r = e->getDoubleAttribute ("rate");
    if (! juce::Base64::convertFromBase64 (m, e->getAllSubText()) || ! (r >= 8000.0 && r <= 400000.0)) return false;
    const int length = (int) (m.getDataSize() / sizeof (float)) / channels;
    if (length < 8 || length > (int) (r * longest) + 1) return false;
    juce::MemoryInputStream in (m.getData(), m.getDataSize(), false);
    juce::AudioBuffer<float> b (channels, length);
    for (int c = 0; c < channels; ++c)
        for (int i = 0; i < length; ++i)
        {
            const float v = in.readFloat();
            if (! std::isfinite (v)) return false;
            b.setSample (c, i, v);
        }
    if (b.getMagnitude (0, length) < 1.0e-9f) return false;
    samples = std::move (b);
    rate = r;
    name = e->getStringAttribute ("name");
    return true;
}

std::vector<float> Response::getCurve() const
{
    std::vector<float> curve;
    for (int i = 0; ! isEmpty() && i < 180; ++i) curve.push_back ((float) magnitudeDb (samples, rate, 20.0 * std::pow (1000.0, i / 179.0)));
    return curve;
}

void Response::paint (juce::Graphics& g, juce::Rectangle<float> r, const std::vector<float>& curve, const juce::String& whenEmpty)
{
    g.setColour (juce::Colour (0xff101214));
    g.fillRoundedRectangle (r, 4.0f);
    g.setFont (juce::FontOptions (10.5f));
    for (int hz : { 50, 100, 200, 500, 1000, 2000, 5000, 10000 })
    {
        const float x = r.getX() + r.getWidth() * (float) (std::log (hz / 20.0) / std::log (1000.0));
        g.setColour (juce::Colours::white.withAlpha (0.12f));
        g.fillRect (x, r.getY(), 1.0f, r.getHeight());
        g.setColour (juce::Colours::white.withAlpha (0.5f));
        g.drawText (hz >= 1000 ? juce::String (hz / 1000) + "k" : juce::String (hz), juce::Rectangle<float> (x + 3.0f, r.getBottom() - 14.0f, 30.0f, 12.0f), juce::Justification::left);
    }
    if (curve.empty())
    {
        g.setFont (juce::FontOptions (13.0f));
        g.drawText (whenEmpty, r, juce::Justification::centred);
        return;
    }
    juce::Path line;
    for (size_t i = 0; i < curve.size(); ++i)
    {
        const float x = r.getX() + r.getWidth() * (float) i / (float) (curve.size() - 1), y = r.getY() + r.getHeight() * juce::jlimit (0.0f, 1.0f, (15.0f - curve[i]) / 60.0f);
        i == 0 ? line.startNewSubPath (x, y) : line.lineTo (x, y);
    }
    const juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (r.toNearestInt());
    g.setColour (juce::Colour (0xff2f93ea));
    g.strokePath (line, juce::PathStrokeType (1.8f));
}
} // namespace sf::effects
