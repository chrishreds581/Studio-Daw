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

        auto from = juce::jmax (start, c.timelineStart);
        const auto to = juce::jmin (start + numFrames, c.timelineStart + c.length);

        while (from < to)
        {
            const int n = (int) juce::jmin ((juce::int64) AudioChunk::capacity, to - from);
            float* dest[] = { tempL, tempR };
            juce::AudioBuffer<float> view (dest, 2, n);
            view.clear();
            c.reader->read (&view, 0, n, c.sourceOffset + (from - c.timelineStart), true, true);

            const auto offset = (int) (from - start);
            juce::FloatVectorOperations::add (left + offset, tempL, n);
            juce::FloatVectorOperations::add (right + offset, tempR, n);
            from += n;
        }
    }
}

void PlaybackStream::setClips (ClipSources newClips)
{
    const std::lock_guard<std::mutex> lock (clipLock);
    clips.swap (newClips);
}

void PlaybackStream::relocate (juce::uint32 generation, juce::int64 position)
{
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
        renderClips (clips, nextPosition, AudioChunk::capacity, chunk->data[0], chunk->data[1]);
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
