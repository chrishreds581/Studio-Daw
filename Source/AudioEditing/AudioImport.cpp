#include "AudioImport.h"
#include <numeric>

namespace sf
{
static double bessel0 (double x)
{
    double sum = 1.0, term = 1.0;
    for (int k = 1; term > sum * 1.0e-17; ++k)
    {
        term *= (x * 0.5 / k) * (x * 0.5 / k);
        sum += term;
    }
    return sum;
}

Resampler::Resampler (double inputRate, double outputRate)
{
    const auto in = (juce::int64) std::llround (inputRate), out = (juce::int64) std::llround (outputRate);
    const auto divisor = std::gcd (in, out);
    up = out / divisor;
    down = in / divisor;

    // When reducing the rate, stretch the kernel so it also removes what the new rate can't hold.
    const double scale = juce::jmin (1.0, outputRate / inputRate);
    half = (int) std::ceil (96.0 / scale);
    const double cutoff = scale * (1.0 - 0.0406);        // of the input's Nyquist: stopband starts at the lower Nyquist
    const double beta = 12.27, norm = 1.0 / bessel0 (beta);

    table.resize ((size_t) (up * 2 * half));
    for (juce::int64 phase = 0; phase < up; ++phase)
    {
        std::vector<double> taps ((size_t) (2 * half));
        double sum = 0.0;
        for (int t = 0; t < 2 * half; ++t)
        {
            const double x = (double) (t - half + 1) - (double) phase / (double) up;
            const double w = x / half;
            const double angle = juce::MathConstants<double>::pi * cutoff * x;
            const double sinc = std::abs (angle) < 1.0e-9 ? 1.0 : std::sin (angle) / angle;
            sum += taps[(size_t) t] = std::abs (w) >= 1.0 ? 0.0 : sinc * bessel0 (beta * std::sqrt (1.0 - w * w)) * norm;
        }
        for (int t = 0; t < 2 * half; ++t)
            table[(size_t) (phase * 2 * half + t)] = (float) (taps[(size_t) t] / sum);     // unity gain at every phase
    }
}

void Resampler::inputRange (juce::int64 firstOutput, int count, juce::int64& firstInput, int& inputCount) const
{
    firstInput = firstOutput * down / up - half + 1;
    inputCount = (int) ((firstOutput + count - 1) * down / up + half - firstInput + 1);
}

void Resampler::process (const float* input, juce::int64 firstInput, juce::int64 firstOutput, float* output, int count) const
{
    for (int i = 0; i < count; ++i)
    {
        const auto at = (firstOutput + i) * down;
        const float* taps = table.data() + (at % up) * 2 * half;
        const float* in = input + (at / up - half + 1 - firstInput);
        double sum = 0.0;
        for (int t = 0; t < 2 * half; ++t)
            sum += (double) in[t] * (double) taps[t];
        output[i] = (float) sum;
    }
}

juce::Result importAudioFile (const juce::File& source, const juce::File& folder, double rate, ImportedAudio& result,
                              const std::function<bool (double)>& progress)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (source));
    if (reader == nullptr || reader->lengthInSamples <= 0 || reader->sampleRate <= 0.0)
        return juce::Result::fail (source.getFileName() + " isn't an audio file 581 can read.");

    if (auto r = folder.createDirectory(); r.failed())
        return r;

    const auto dest = folder.getChildFile (juce::File::createLegalFileName (source.getFileNameWithoutExtension()) + ".wav").getNonexistentSibling();
    result.file = dest.getFileName();
    result.channels = juce::jlimit (1, 2, (int) reader->numChannels);
    const bool sameRate = juce::approximatelyEqual (reader->sampleRate, rate);

    if (sameRate && source.hasFileExtension ("wav") && reader->numChannels <= 2)
    {
        result.length = reader->lengthInSamples;
        reader.reset();
        return source.copyFileTo (dest) ? juce::Result::ok() : juce::Result::fail ("Can't copy " + source.getFileName());
    }

    std::unique_ptr<juce::OutputStream> stream = dest.createOutputStream();
    if (stream == nullptr)
        return juce::Result::fail ("Can't write to " + folder.getFullPathName());

    using Options = juce::AudioFormatWriterOptions;
    auto writer = juce::WavAudioFormat().createWriterFor (stream, Options{}.withSampleRate (rate).withNumChannels (result.channels)
                                                                      .withBitsPerSample (32).withSampleFormat (Options::SampleFormat::floatingPoint));
    if (writer == nullptr)
        return juce::Result::fail ("Can't write to " + folder.getFullPathName());

    const Resampler resampler (reader->sampleRate, rate);
    result.length = sameRate ? reader->lengthInSamples : resampler.outputLength (reader->lengthInSamples);
    constexpr int block = 8192;
    juce::AudioBuffer<float> in, out (2, block);

    for (juce::int64 pos = 0; pos < result.length; pos += block)
    {
        const int n = (int) juce::jmin ((juce::int64) block, result.length - pos);
        if (sameRate)
        {
            reader->read (&out, 0, n, pos, true, true);
        }
        else
        {
            juce::int64 first;
            int count;
            resampler.inputRange (pos, n, first, count);
            in.setSize (2, count, false, false, true);
            in.clear();
            // Outside the file there is only silence.
            const auto from = juce::jmax ((juce::int64) 0, first), to = juce::jmin (reader->lengthInSamples, first + count);
            if (to > from)
                reader->read (&in, (int) (from - first), (int) (to - from), from, true, true);
            for (int ch = 0; ch < result.channels; ++ch)
                resampler.process (in.getReadPointer (ch), first, pos, out.getWritePointer (ch), n);
        }

        const bool ok = writer->writeFromAudioSampleBuffer (out, 0, n);
        if (! ok || (progress != nullptr && ! progress ((double) (pos + n) / (double) result.length)))
        {
            writer.reset();
            dest.deleteFile();
            return juce::Result::fail (ok ? "Import cancelled." : "Writing failed. The disk may be full.");
        }
    }
    return juce::Result::ok();
}
} // namespace sf
