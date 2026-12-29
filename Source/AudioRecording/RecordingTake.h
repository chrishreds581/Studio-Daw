#pragma once
#include "../AudioEngine/ChunkFifo.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <memory>
#include <mutex>

namespace sf
{
/** One track's recording in progress: audio thread -> lock-free queue -> WAV file.

    If the disk ever stalls for longer than the queue can absorb, the missing
    frames are written as silence and counted, so later audio keeps its timing.
*/
class RecordingTake
{
public:
    /** Creates the file. Returns nullptr and fills `error` on failure. bitDepth: 16, 24 or 32 (float). */
    static std::shared_ptr<RecordingTake> create (const juce::File&, double sampleRate, int numChannels,
                                                  int bitDepth, juce::String& error);
    ~RecordingTake();

    // Audio thread (real-time safe) -----------------------------------------
    /** Positions must increase; right may equal left for mono. */
    void push (juce::int64 position, const float* left, const float* right, int n) noexcept;
    void finish() noexcept;

    // Disk thread ------------------------------------------------------------
    /** Writes everything queued; closes the file once finish() has been seen. Returns true if it did work. */
    bool drain();
    /** Test hook: simulates a stalled disk. */
    std::atomic<bool> stallForTesting { false };

    /** Diagnostics: true if over half the queue is waiting to be written. */
    bool isBacklogged() const noexcept           { return fifo.numReady() * 2 > fifo.capacity(); }

    // Any thread -------------------------------------------------------------
    bool isClosed() const noexcept               { return closed.load (std::memory_order_acquire); }
    bool hasWriteFailed() const noexcept         { return writeFailed.load(); }
    juce::int64 getLostFrames() const noexcept   { return lostFrames.load(); }
    juce::int64 getFramesWritten() const noexcept{ return framesWritten.load(); }
    /** Valid once the first frame has been written; -1 before. */
    juce::int64 getStartPosition() const noexcept{ return startPosition.load(); }
    const juce::File& getFile() const noexcept   { return file; }
    int getNumChannels() const noexcept          { return channels; }
    /** Peak level of each 1024-frame chunk so far, for the live waveform. */
    std::vector<float> copyPeaks() const;

private:
    RecordingTake (juce::File, double sampleRate, int numChannels);
    void write (const float* const*, int n);
    void writeSilence (juce::int64 n);

    juce::File file;
    const int channels;
    const double rate;
    ChunkFifo fifo;
    AudioChunk* current = nullptr;     // audio thread only

    std::unique_ptr<juce::AudioFormatWriter> writer;   // disk thread only
    juce::int64 nextPosition = 0;                      // disk thread only
    juce::uint32 lastFlush = 0;                        // disk thread only

    std::atomic<bool> finished { false }, closed { false }, writeFailed { false };
    std::atomic<juce::int64> lostFrames { 0 }, framesWritten { 0 }, startPosition { -1 };

    mutable std::mutex peakLock;       // disk thread <-> message thread only
    std::vector<float> peaks;

    JUCE_DECLARE_NON_COPYABLE (RecordingTake)
};
} // namespace sf
