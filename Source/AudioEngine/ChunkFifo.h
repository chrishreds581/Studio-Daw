#pragma once
#include <juce_core/juce_core.h>
#include <atomic>
#include <vector>

namespace sf
{
/** A fixed-size run of up to two channels of audio, stamped with its timeline position. */
struct AudioChunk
{
    static constexpr int capacity = 1024;

    juce::int64  start = 0;       // timeline position of frame 0
    juce::uint32 generation = 0;  // which transport relocation this belongs to
    int          numFrames = 0;
    float        data[2][capacity] {};
};

/** Wait-free single-producer / single-consumer queue of AudioChunks.

    All storage is allocated in the constructor. One thread may call the write
    functions and one (other) thread the read functions; neither ever blocks.
    Chunks are filled and read in place, so nothing is copied through the queue.
*/
class ChunkFifo
{
public:
    explicit ChunkFifo (int numChunks) : slots ((size_t) juce::jmax (2, numChunks)) {}

    int capacity() const noexcept { return (int) slots.size(); }

    int numReady() const noexcept
    {
        return (int) (written.load (std::memory_order_acquire) - consumed.load (std::memory_order_acquire));
    }

    // Producer ---------------------------------------------------------------
    /** Returns the next free chunk, or nullptr if the queue is full. */
    AudioChunk* beginWrite() noexcept
    {
        const auto w = written.load (std::memory_order_relaxed);
        if (w - consumed.load (std::memory_order_acquire) >= slots.size())
            return nullptr;
        return &slots[(size_t) (w % slots.size())];
    }

    void commitWrite() noexcept { written.fetch_add (1, std::memory_order_release); }

    // Consumer ---------------------------------------------------------------
    const AudioChunk* front() const noexcept
    {
        const auto c = consumed.load (std::memory_order_relaxed);
        if (c == written.load (std::memory_order_acquire))
            return nullptr;
        return &slots[(size_t) (c % slots.size())];
    }

    void pop() noexcept { consumed.fetch_add (1, std::memory_order_release); }

private:
    std::vector<AudioChunk> slots;
    alignas (64) std::atomic<juce::uint64> written { 0 };
    alignas (64) std::atomic<juce::uint64> consumed { 0 };

    JUCE_DECLARE_NON_COPYABLE (ChunkFifo)
};

/** Number of chunks needed to hold `seconds` of audio. */
inline int chunksForSeconds (double seconds, double sampleRate)
{
    return juce::jmax (8, (int) std::ceil (seconds * sampleRate / AudioChunk::capacity));
}
} // namespace sf
