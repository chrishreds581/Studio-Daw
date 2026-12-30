#include "OfflineRenderer.h"

namespace sf
{
juce::Result renderToWav (AudioEngine& engine, juce::int64 length, int bitDepth, const juce::File& destination,
                          const std::function<bool (double)>& progress)
{
    const double sampleRate = engine.getSampleRate();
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
    float left[block], right[block];
    float* const outputs[] = { left, right };
    juce::Random random;
    const float lsb = bitDepth == 32 ? 0.0f : 1.0f / (float) (1 << (bitDepth - 1));

    engine.play (0);
    while (! engine.isReadyToRoll())
        juce::Thread::sleep (1);

    for (juce::int64 pos = -engine.getLeadIn(), n64 = 0; pos < length; pos += n64)
    {
        // Run through the lead-in first, and begin writing exactly at zero.
        const int n = (int) (n64 = juce::jmin ((juce::int64) block, (pos < 0 ? 0 : length) - pos));
        while (! engine.isDiskAhead (n))
            juce::Thread::sleep (1);
        engine.audioDeviceIOCallbackWithContext (nullptr, 0, outputs, 2, n, {});

        if (pos < 0)
            continue;

        if (lsb > 0.0f)
            for (int i = 0; i < n; ++i)
            {
                left[i]  += lsb * (random.nextFloat() - random.nextFloat());
                right[i] += lsb * (random.nextFloat() - random.nextFloat());
            }

        if (! writer->writeFromFloatArrays (outputs, 2, n))
            return juce::Result::fail ("Writing failed. The disk may be full.");

        if (progress != nullptr && ! progress ((double) (pos + n) / (double) length))
            return juce::Result::fail ("Export cancelled.");
    }

    writer.reset();
    return temp.overwriteTargetFileWithTemporary() ? juce::Result::ok()
                                                   : juce::Result::fail ("Can't replace " + destination.getFullPathName());
}
} // namespace sf
