#pragma once
#include "../ProjectManager/Session.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <atomic>

namespace sf
{
struct MidiEvent
{
    juce::int64 position = 0;          // timeline samples
    juce::uint8 data[3] {};
    juce::uint8 size = 0;
};

/** A track's notes as time-ordered events. Immutable, so the audio thread can read it freely. */
struct MidiSequence
{
    std::vector<MidiEvent> events;
    static std::shared_ptr<const MidiSequence> build (const TrackData&, Tempo, double sampleRate);
};

/** Notes played live, from MIDI keyboards and the on-screen keys, on their way to the audio thread. */
class MidiInputQueue final : public juce::MidiInputCallback
{
public:
    struct Item { double seconds = 0.0; juce::uint8 data[3] {}; juce::uint8 size = 0; };

    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m) override { push (m); }
    /** Any thread but the audio thread. */
    void push (const juce::MidiMessage&);

    /** Audio thread: calls f (item) for up to `limit` waiting items. Never blocks. */
    template <typename Function>
    void drain (int limit, Function&& f) noexcept
    {
        fifo.read (juce::jmin (limit, fifo.getNumReady())).forEach ([&] (int i) { f (items[(size_t) i]); });
    }

private:
    juce::SpinLock writers;            // several devices can write at once; the reader never takes this
    juce::AbstractFifo fifo { 1024 };
    std::array<Item, 1024> items;
};

/** MIDI captured during a recording. Written by the audio thread; read once it has closed. */
class MidiTake
{
public:
    void push (const MidiEvent& e) noexcept
    {
        if (const int n = count.load (std::memory_order_relaxed); n < (int) events.size())
        {
            events[(size_t) n] = e;
            count.store (n + 1, std::memory_order_release);
        }
    }
    void finish (juce::int64 end) noexcept                { endPosition = end; closed.store (true, std::memory_order_release); }
    bool isClosed() const noexcept                        { return closed.load (std::memory_order_acquire); }
    juce::int64 getEnd() const noexcept                   { return endPosition; }

    /** A note in samples, counted on past the end of a loop rather than jumping back. */
    struct Note { juce::int64 on = 0, off = 0; int key = 60, velocity = 100; };
    /** Notes still held at the end stop there. */
    std::vector<Note> getNotes() const;

private:
    std::vector<MidiEvent> events { std::vector<MidiEvent> (65536) };
    std::atomic<int> count { 0 };
    std::atomic<bool> closed { false };
    juce::int64 endPosition = 0;
};
} // namespace sf
