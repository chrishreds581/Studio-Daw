#pragma once
#include "ChunkFifo.h"
#include "Loop.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <memory>
#include <mutex>

namespace sf
{
/** A piece of an audio file placed on the timeline, with its own open reader. */
struct ClipSource
{
    std::shared_ptr<juce::AudioFormatReader> reader;
    juce::int64 timelineStart = 0, sourceOffset = 0, length = 0;
    float gain = 1.0f;
    juce::int64 fadeIn = 0, fadeOut = 0;
    bool reversed = false;
};

using ClipSources = std::vector<ClipSource>;

/** Renders every clip overlapping [start, start + numFrames) into left/right.
    Later clips cover earlier ones, and a fade on a covering clip crossfades with what is underneath.
    Mono files feed both sides. Reads from disk: never call on the audio thread. */
void renderClips (ClipSources&, juce::int64 start, int numFrames, float* left, float* right);

/** Streams one track's clips from disk to the audio thread through a ChunkFifo.

    Every chunk carries its position and a transport generation, so a relocation
    needs no locking or flushing handshake: the audio thread simply drops chunks
    that belong to an older generation.
*/
class PlaybackStream
{
public:
    explicit PlaybackStream (double sampleRate) : fifo (chunksForSeconds (2.0, sampleRate)) {}

    // Message thread
    void setClips (ClipSources);

    // Disk thread
    void relocate (juce::uint32 generation, juce::int64 position, Loop);
    /** Writes at most one chunk; returns false if the queue is full. */
    bool fillOne (juce::int64 playhead);
    juce::uint32 getDiskGeneration() const noexcept  { return diskGeneration; }
    /** `extraFrames` allows for plugins that read ahead of the playhead. */
    bool isPrimed (int extraFrames) const noexcept
    {
        return chunksSinceRelocate >= juce::jmin (8 + extraFrames / AudioChunk::capacity, fifo.capacity());
    }

    // Audio thread (real-time safe)
    /** Copies audio for [position, position + n); gaps are silent. Returns frames that weren't ready. */
    int read (juce::uint32 generation, juce::int64 position, float* left, float* right, int n) noexcept;
    void discardStale (juce::uint32 generation) noexcept;

    /** Diagnostics: roughly how many frames are queued. */
    int framesQueued() const noexcept { return fifo.numReady() * AudioChunk::capacity; }

private:
    ChunkFifo fifo;
    std::mutex clipLock;               // message thread <-> disk thread only
    ClipSources clips;
    juce::uint32 diskGeneration = 0;
    juce::int64 nextPosition = 0;      // stream position: see Loop
    Loop loop;
    int chunksSinceRelocate = 0;
};
} // namespace sf
