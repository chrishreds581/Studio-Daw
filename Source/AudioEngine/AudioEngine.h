#pragma once
#include "TrackRuntime.h"
#include "../AudioRecording/RecordingTake.h"
#include "../PluginHost/PluginSlot.h"
#include "../MIDI/MidiEngine.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <array>

namespace sf
{
/** The real-time engine: transport, disk streaming, recording capture, monitoring and mixdown.

    Threads
      message  owns the public API below
      disk     one background thread; all file access for playback and recording
      audio    the device callback; never allocates, locks or touches files

    Message -> audio traffic is a lock-free command queue plus an atomically swapped,
    immutable RenderPlan. Retired plans are handed to the disk thread for deletion.
    The engine knows nothing about the UI.

    Plugin delay: a track whose plugins add L samples of latency reads its clips L samples early, so what
    comes out lines up with every other track. Nothing else is delayed, which keeps live monitoring quick.
    Playback starts with a short lead-in, as long as the largest L, so the first note isn't cut off.
*/
class AudioEngine final : public juce::AudioIODeviceCallback
{
public:
    struct PlanEntry
    {
        std::shared_ptr<TrackRuntime>  track;
        std::shared_ptr<RecordingTake> take;     // null unless this track is recording
        std::shared_ptr<const InsertChain> inserts;   // may be null
        std::shared_ptr<PluginSlot> instrument;       // instrument tracks only, with their notes
        std::shared_ptr<const MidiSequence> midi;

        int getLatency() const noexcept
        {
            return (instrument != nullptr ? instrument->getLatency() : 0) + (inserts != nullptr ? inserts->getLatency() : 0);
        }
    };

    enum class State { stopped, preroll, playing, tail };

    AudioEngine();
    ~AudioEngine() override;

    // Message thread ---------------------------------------------------------
    void setTracks (std::vector<PlanEntry>, std::shared_ptr<MidiTake> = nullptr);
    MidiInputQueue& getMidiInput() noexcept        { return midiInput; }

    /** Starts (or relocates) playback. Audio begins once every track has buffered audio.
        With `record`, takes in the current plan capture from `position`, after `countIn` frames of clicks.
        False if no device is running. */
    bool play (juce::int64 position, bool record = false, int countIn = 0);
    /** Used from the next play(). Recording never loops. */
    void setLoop (Loop l) noexcept                  { loop = l; }
    void setTempo (Tempo) noexcept;
    std::atomic<bool> metronome { false };
    std::atomic<float> clickGain { 0.5f };
    bool isCountingIn() const noexcept             { return countingIn.load(); }
    /** Recording takes keep capturing for the round-trip latency so the end of a performance isn't lost. */
    void stop();
    /** Moves the stopped playhead. */
    void locate (juce::int64 position);

    State getState() const noexcept                { return state.load (std::memory_order_acquire); }
    juce::int64 getPosition() const noexcept       { return position.load (std::memory_order_relaxed); }
    bool isDeviceRunning() const noexcept          { return deviceRunning.load(); }
    double getSampleRate() const noexcept          { return sampleRate.load(); }
    /** Input plus output latency reported by the driver, plus the user's correction. */
    int getRecordLatency() const noexcept;
    void setRecordOffset (int frames) noexcept     { recordOffset.store (frames); }

    std::atomic<float> masterGain { 1.0f };
    PeakMeter masterMeter;

    /** Tells plugins where the transport is. */
    juce::AudioPlayHead& getPlayHead() noexcept    { return playHead; }

    // Diagnostics ------------------------------------------------------------
    juce::uint64 getCallbackCount() const noexcept { return callbackCount.load(); }
    /** Track-frames that were silent because the disk couldn't keep up. */
    juce::int64 getPlaybackDropoutFrames() const noexcept { return dropoutFrames.load(); }
    /** True once disk threads are at least `frames` ahead; lets tests drive the engine faster than real time. */
    bool isDiskAhead (int frames);

    // AudioIODeviceCallback --------------------------------------------------
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const*, int, int,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override;

private:
    struct RenderPlan { std::vector<PlanEntry> entries; std::shared_ptr<MidiTake> midiTake; };

    struct Command
    {
        enum class Type { play, record, stop, locate } type = Type::stop;
        juce::int64 position = 0;
        juce::uint32 generation = 0;
        int leadIn = 0, countIn = 0;
        Loop loop;
    };

    struct PlayHead final : juce::AudioPlayHead
    {
        juce::Optional<PositionInfo> getPosition() const override { return info; }
        PositionInfo info;                           // audio thread only
    };

    class DiskThread;

    bool send (Command) noexcept;
    void handleCommands (int numCommands) noexcept;
    void swapPlan() noexcept;
    void processSlice (const float* const* in, int numIn, float* const* out, int numOut, int offset, int n) noexcept;
    void addClicks (int n) noexcept;
    void collectLiveMidi (int n) noexcept;
    void playInstrument (PlanEntry&, juce::int64 readPos, bool playing, int n) noexcept;
    void finishTakes() noexcept;
    void enterStopped() noexcept;

    static constexpr int maxSlice = 1024, maxInputs = 256;

    // Message -> audio
    std::array<Command, 64> commands;
    juce::AbstractFifo commandFifo { 64 };
    std::atomic<RenderPlan*> pendingPlan { nullptr };
    std::array<RenderPlan*, 64> retired {};
    juce::AbstractFifo retiredFifo { 64 };

    // Audio thread only
    RenderPlan* plan = nullptr;
    juce::int64 playPos = 0, startPos = 0, capturePos = 0, pendingLocate = -1;
    juce::uint32 generation = 0;
    bool capturing = false, stopping = false;
    int tailRemaining = 0, countInLength = 0;
    Loop activeLoop;
    Command pendingStart;
    bool hasPendingStart = false;
    std::array<int, maxInputs> inputMap {};      // physical channel -> packed callback index, or -1
    alignas (32) float trackL[maxSlice], trackR[maxSlice], mixL[maxSlice], mixR[maxSlice], silence[maxSlice] {};
    juce::MidiBuffer liveMidi, trackMidi;
    double callbackTime = 0.0;
    juce::SmoothedValue<float> masterSmoothed;
    PlayHead playHead;

    // Published
    std::atomic<State> state { State::stopped };
    std::atomic<juce::int64> position { 0 }, streamPosition { 0 }, dropoutFrames { 0 };
    std::atomic<juce::uint64> callbackCount { 0 };
    std::atomic<juce::uint32> adoptedGeneration { 0 };
    std::atomic<double> sampleRate { 0.0 };
    MidiInputQueue midiInput;
    std::atomic<int> deviceLatency { 0 }, outputLatency { 0 }, recordOffset { 0 };
    std::atomic<bool> deviceRunning { false }, countingIn { false };
    std::atomic<double> bpm { 120.0 };
    std::atomic<int> beatsPerBar { 4 }, beatUnit { 4 };

    juce::uint32 lastGeneration = 0;             // message thread only
    int leadIn = 0;                              // message thread only
    Loop loop;                                   // message thread only
    std::unique_ptr<DiskThread> disk;

    JUCE_DECLARE_NON_COPYABLE (AudioEngine)
};
} // namespace sf
