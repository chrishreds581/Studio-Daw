#include "PlaybackStream.h"

namespace sf
{
void renderClips (ClipSources& clips, juce::int64 start, int numFrames, float* left, float* right)
{
    juce::FloatVectorOperations::clear (left, numFrames);
    juce::FloatVectorOperations::clear (right, numFrames);

    float tempL[AudioChunk::capacity], tempR[AudioChunk::capacity];

    for (auto& c : clips)
    {
        if (c.reader == nullptr)
            continue;

        const auto from = juce::jmax (start, c.timelineStart), to = juce::jmin (start + numFrames, c.timelineStart + c.length);

        for (auto at = from; at < to;)
        {
            const int n = (int) juce::jmin ((juce::int64) AudioChunk::capacity, to - at);
            const auto local = at - c.timelineStart;             // frames into the clip
            float* dest[] = { tempL, tempR };
            juce::AudioBuffer<float> view (dest, 2, n);
            view.clear();
            c.reader->read (&view, 0, n, c.sourceOffset + (c.reversed ? c.length - local - n : local), true, true);
            if (c.reversed)
                view.reverse (0, n);

            float* outL = left + (at - start);
            float* outR = right + (at - start);

            if (juce::exactlyEqual (c.gain, 1.0f) && local >= c.fadeIn && local + n <= c.length - c.fadeOut)
            {
                juce::FloatVectorOperations::copy (outL, tempL, n);
                juce::FloatVectorOperations::copy (outR, tempR, n);
            }
            else
            {
                for (int i = 0; i < n; ++i)
                {
                    const auto k = local + i;
                    float cover = 1.0f;
                    if (k < c.fadeIn)               cover = (float) k / (float) c.fadeIn;
                    if (k >= c.length - c.fadeOut)  cover *= (float) (c.length - k) / (float) c.fadeOut;
                    outL[i] = outL[i] * (1.0f - cover) + tempL[i] * c.gain * cover;
                    outR[i] = outR[i] * (1.0f - cover) + tempR[i] * c.gain * cover;
                }
            }
            at += n;
        }
    }
}

void PlaybackStream::setClips (ClipSources newClips)
{
    const std::lock_guard<std::mutex> lock (clipLock);
    clips.swap (newClips);
}

void PlaybackStream::relocate (juce::uint32 generation, juce::int64 position, Loop l)
{
    loop = l;
    diskGeneration = generation;
    nextPosition = position;
    chunksSinceRelocate = 0;
}

bool PlaybackStream::fillOne (juce::int64 playhead)
{
    auto* chunk = fifo.beginWrite();
    if (chunk == nullptr)
        return false;

    // If the disk fell behind, jump to the playhead rather than reading audio that is already too late.
    if (nextPosition + AudioChunk::capacity < playhead)
        nextPosition = playhead;

    {
        const std::lock_guard<std::mutex> lock (clipLock);
        for (int done = 0; done < AudioChunk::capacity;)
        {
            const auto stream = nextPosition + done;
            const int n = (int) juce::jmin ((juce::int64) (AudioChunk::capacity - done), loop.untilWrap (stream));
            renderClips (clips, loop.map (stream), n, chunk->data[0] + done, chunk->data[1] + done);
            done += n;
        }
    }

    chunk->start = nextPosition;
    chunk->generation = diskGeneration;
    chunk->numFrames = AudioChunk::capacity;
    fifo.commitWrite();

    nextPosition += AudioChunk::capacity;
    ++chunksSinceRelocate;
    return true;
}

void PlaybackStream::discardStale (juce::uint32 generation) noexcept
{
    while (auto* c = fifo.front())
    {
        if ((juce::int32) (c->generation - generation) >= 0)
            break;
        fifo.pop();
    }
}

int PlaybackStream::read (juce::uint32 generation, juce::int64 position, float* left, float* right, int n) noexcept
{
    discardStale (generation);
    int done = 0, missing = 0;

    while (done < n)
    {
        auto* c = fifo.front();
        if (c == nullptr || c->generation != generation)
            break;

        const auto offset = position + done - c->start;

        if (offset >= c->numFrames)
        {
            fifo.pop();
            continue;
        }

        if (offset < 0)
        {
            const int gap = (int) juce::jmin ((juce::int64) (n - done), -offset);
            juce::FloatVectorOperations::clear (left + done, gap);
            juce::FloatVectorOperations::clear (right + done, gap);
            done += gap;
            missing += gap;
            continue;
        }

        const int count = juce::jmin (n - done, c->numFrames - (int) offset);
        juce::FloatVectorOperations::copy (left + done,  c->data[0] + offset, count);
        juce::FloatVectorOperations::copy (right + done, c->data[1] + offset, count);
        done += count;

        if (offset + count >= c->numFrames)
            fifo.pop();
    }

    if (done < n)
    {
        juce::FloatVectorOperations::clear (left + done, n - done);
        juce::FloatVectorOperations::clear (right + done, n - done);
        missing += n - done;
    }

    return missing;
}
} // namespace sf
