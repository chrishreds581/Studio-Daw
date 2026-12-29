#include "RecordingTake.h"

namespace sf
{
RecordingTake::RecordingTake (juce::File f, double sampleRate, int numChannels)
    : file (std::move (f)), channels (numChannels), rate (sampleRate),
      fifo (chunksForSeconds (4.0, sampleRate))
{
}

RecordingTake::~RecordingTake() = default;

std::shared_ptr<RecordingTake> RecordingTake::create (const juce::File& f, double sampleRate, int numChannels,
                                                      int bitDepth, juce::String& error)
{
    jassert (numChannels == 1 || numChannels == 2);

    if (auto r = f.getParentDirectory().createDirectory(); r.failed())
    {
        error = r.getErrorMessage();
        return {};
    }

    std::unique_ptr<juce::OutputStream> stream = f.createOutputStream (1 << 16);
    if (stream == nullptr)
    {
        error = "Can't create " + f.getFullPathName();
        return {};
    }

    using Options = juce::AudioFormatWriterOptions;
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream, Options{}.withSampleRate (sampleRate)
                                                        .withNumChannels (numChannels)
                                                        .withBitsPerSample (bitDepth)
                                                        .withSampleFormat (bitDepth == 32 ? Options::SampleFormat::floatingPoint
                                                                                          : Options::SampleFormat::integral));
    if (writer == nullptr)
    {
        error = "Unsupported WAV format";
        return {};
    }

    std::shared_ptr<RecordingTake> take (new RecordingTake (f, sampleRate, numChannels));
    take->writer = std::move (writer);
    take->lastFlush = juce::Time::getMillisecondCounter();
    return take;
}

void RecordingTake::push (juce::int64 position, const float* left, const float* right, int n) noexcept
{
    int done = 0;

    while (done < n)
    {
        if (current == nullptr)
        {
            current = fifo.beginWrite();

            if (current == nullptr)
            {
                lostFrames.fetch_add (n - done, std::memory_order_relaxed);
                return;
            }

            current->start = position + done;
            current->numFrames = 0;
        }

        const int count = juce::jmin (n - done, AudioChunk::capacity - current->numFrames);
        juce::FloatVectorOperations::copy (current->data[0] + current->numFrames, left + done, count);
        if (channels == 2)
            juce::FloatVectorOperations::copy (current->data[1] + current->numFrames, right + done, count);

        current->numFrames += count;
        done += count;

        if (current->numFrames == AudioChunk::capacity)
        {
            fifo.commitWrite();
            current = nullptr;
        }
    }
}

void RecordingTake::finish() noexcept
{
    if (current != nullptr)
    {
        fifo.commitWrite();
        current = nullptr;
    }

    finished.store (true, std::memory_order_release);
}

bool RecordingTake::drain()
{
    if (closed.load() || stallForTesting.load())
        return false;

    // Read before draining: once this is set, nothing more will be queued.
    const bool lastPass = finished.load (std::memory_order_acquire);
    bool worked = false;

    while (auto* c = fifo.front())
    {
        if (startPosition.load() < 0)
        {
            startPosition.store (c->start);
            nextPosition = c->start;
        }

        if (c->start > nextPosition)
            writeSilence (c->start - nextPosition);

        const float* data[] = { c->data[0], c->data[1] };
        write (data, c->numFrames);
        nextPosition = c->start + c->numFrames;

        float peak = 0.0f;
        for (int ch = 0; ch < channels; ++ch)
        {
            const auto r = juce::FloatVectorOperations::findMinAndMax (c->data[ch], c->numFrames);
            peak = juce::jmax (peak, -r.getStart(), r.getEnd());
        }
        {
            const std::lock_guard<std::mutex> lock (peakLock);
            peaks.push_back (peak);
        }

        fifo.pop();
        worked = true;
    }

    // Rewrite the WAV header regularly, so a crash costs at most the last second.
    const auto now = juce::Time::getMillisecondCounter();
    if (writer != nullptr && now - lastFlush >= 1000)
    {
        writer->flush();
        lastFlush = now;
    }

    if (lastPass)
    {
        writer.reset();
        closed.store (true, std::memory_order_release);
        worked = true;
    }

    return worked;
}

void RecordingTake::write (const float* const* data, int n)
{
    if (writer != nullptr && ! writer->writeFromFloatArrays (data, channels, n))
        writeFailed.store (true);
    else
        framesWritten.fetch_add (n);
}

void RecordingTake::writeSilence (juce::int64 n)
{
    const float zeros[AudioChunk::capacity] {};
    const float* data[] = { zeros, zeros };

    const std::lock_guard<std::mutex> lock (peakLock);

    while (n > 0)
    {
        const int count = (int) juce::jmin (n, (juce::int64) AudioChunk::capacity);
        write (data, count);
        peaks.push_back (0.0f);
        n -= count;
    }
}

std::vector<float> RecordingTake::copyPeaks() const
{
    const std::lock_guard<std::mutex> lock (peakLock);
    return peaks;
}
} // namespace sf
