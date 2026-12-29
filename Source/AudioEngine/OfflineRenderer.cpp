#include "OfflineRenderer.h"
#include "TrackRuntime.h"

namespace sf
{
juce::Result renderMixToWav (std::vector<OfflineTrack>& tracks, float masterGain, juce::int64 length,
                             double sampleRate, int bitDepth, const juce::File& destination,
                             const std::function<bool (double)>& progress)
{
    if (length <= 0)
        return juce::Result::fail ("There is no audio to export.");

    juce::TemporaryFile temp (destination);     // the old file survives a cancelled or failed export
    std::unique_ptr<juce::OutputStream> stream = temp.getFile().createOutputStream();
    if (stream == nullptr)
        return juce::Result::fail ("Can't write to " + destination.getFullPathName());

    using Options = juce::AudioFormatWriterOptions;
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream, Options{}.withSampleRate (sampleRate).withNumChannels (2)
                                                        .withBitsPerSample (bitDepth)
                                                        .withSampleFormat (bitDepth == 32 ? Options::SampleFormat::floatingPoint
                                                                                          : Options::SampleFormat::integral));
    if (writer == nullptr)
        return juce::Result::fail ("Unsupported export format.");

    constexpr int block = AudioChunk::capacity;
    float left[block], right[block], mixL[block], mixR[block];
    juce::Random random;
    const float lsb = bitDepth == 32 ? 0.0f : 1.0f / (float) (1 << (bitDepth - 1));

    for (juce::int64 pos = 0; pos < length; pos += block)
    {
        const int n = (int) juce::jmin ((juce::int64) block, length - pos);
        juce::FloatVectorOperations::clear (mixL, n);
        juce::FloatVectorOperations::clear (mixR, n);

        for (auto& t : tracks)
        {
            const auto g = panGains (t.gain, t.pan, t.stereo);
            renderClips (t.clips, pos, n, left, right);
            juce::FloatVectorOperations::multiply (left, g.left, n);
            juce::FloatVectorOperations::multiply (right, g.right, n);
            juce::FloatVectorOperations::add (mixL, left, n);
            juce::FloatVectorOperations::add (mixR, right, n);
        }

        for (int i = 0; i < n; ++i)
        {
            mixL[i] *= masterGain;
            mixR[i] *= masterGain;

            if (lsb > 0.0f)
            {
                mixL[i] += lsb * (random.nextFloat() - random.nextFloat());
                mixR[i] += lsb * (random.nextFloat() - random.nextFloat());
            }
        }

        const float* data[] = { mixL, mixR };
        if (! writer->writeFromFloatArrays (data, 2, n))
            return juce::Result::fail ("Writing failed. The disk may be full.");

        if (progress != nullptr && ! progress ((double) (pos + n) / (double) length))
            return juce::Result::fail ("Export cancelled.");
    }

    writer.reset();
    return temp.overwriteTargetFileWithTemporary() ? juce::Result::ok()
                                                   : juce::Result::fail ("Can't replace " + destination.getFullPathName());
}
} // namespace sf
