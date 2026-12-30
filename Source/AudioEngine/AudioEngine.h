#pragma once
#include "TrackRuntime.h"
#include "WorkerPool.h"
#include "../AudioRecording/RecordingTake.h"
#include "../PluginHost/PluginSlot.h"
#include "../MIDI/MidiEngine.h"
#include "../Mixer/Route.h"
#include "../Mastering/Reference.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <array>

namespace sf
{
/** Hands one input to the tuner. */
struct TunerTap
{
    std::atomic<int> channel { -1 };             // physical; -1 when nobody is listening
    std::atomic<bool> muteOutput { false };

    void push (const float* data, int n) noexcept                       // audio thread
    {
        int i = 0;
        fifo.write (juce::jmin (n, fifo.getFreeSpace())).forEach ([&] (int at) { buffer[(size_t) at] = data[i++]; });
    }
    /** Scrolls the newest audio into `recent`. False if there was none. */
    bool readLatest (std::vector<float>& recent)                        // message thread
    {
        const int ready = fifo.getNumReady();
        fresh.clear();
        fifo.read (ready).forEach ([&] (int at) { fresh.push_back (buffer[(size_t) at]); });
        const auto count = juce::jmin (fresh.size(), recent.size());
        std::move (recent.begin() + (std::ptrdiff_t) count, recent.end(), recent.begin());
        std::copy (fresh.end() - (std::ptrdiff_t) count, fresh.end(), recent.end() - (std::ptrdiff_t) count);
        return ready > 0;
    }

private:
    juce::AbstractFifo fifo { 65536 };
    std::vector<float> buffer = std::vector<float> (65536), fresh;
};

/** Copies a stereo signal to the message thread for metering. Drops audio rather than ever waiting. */
struct StereoTap
{
    void push (const float* l, const float* r, int n) noexcept          // audio thread
    {
        int i = 0;
        fifo.write (juce::jmin (n, fifo.getFreeSpace())).forEach ([&] (int at) { buffer[0][(size_t) at] = l[i]; buffer[1][(size_t) at] = r[i]; ++i; });
    }
    void read (std::vector<float>& l, std::vector<float>& r)            // message thread; everything since last time
    {
        l.clear();
        r.clear();
        fifo.read (fifo.getNumReady()).forEach ([&] (int at) { l.push_back (buffer[0][(size_t) at]); r.push_back (buffer[1][(size_t) at]); });
    }

private:
    static constexpr int size = 1 << 17;
    juce::AbstractFifo fifo { size };
    std::vector<float> buffer[2] { std::vector<float> (size), std::vector<float> (size) };
};

/** The real-time engine: transport, disk streaming, recording capture, monitoring and mixdown.

    Threads
      message  owns the public API below
      disk     one background thread; all file access for playback and recording
      audio    the device callback; never allocates, locks or touches files

    Message -> audio traffic is a lock-free command queue plus an atomically swapped,
    immutable RenderPlan. Retired plans are handed to the disk thread for deletion.
    The engine knows nothing about the UI.

    Plugin delay: a track with L samples of latency between its clips and the output, in its own plugins and in the
    buses it goes through, reads its clips L samples early, so everything lines up at the output. Only where one
    track takes two paths of different length is the shorter one held back. Playback starts with a short lead-in,
    as long as the largest L, so the first note isn't cut off.
*/
class AudioEngine final : public juce::AudioIODeviceCallback
{
public:
    struct PlanEntry
    {
        std::shared_ptr<TrackRuntime>  track;
        std::shared_ptr<RecordingTake> take;     // null unless this track is recording
        std::shared_ptr<const InsertChain> inserts {};   // may be null
        std::shared_ptr<PluginSlot> instrument {};       // instrument tracks only, with their notes
        std::shared_ptr<const MidiSequence> midi {};
        std::vector<Route> routes {};                    // where the output goes; none means nowhere
        std::shared_ptr<const TrackCurves> curves {};    // automation; may be null
        bool isBus = false;
        int downstream = 0;                           // latency after this track's fader

        /** From the clips to the final output. */
        int getReadAhead() const noexcept { return getLatency() + downstream; }
        int getLatency() const noexcept
        {
            return (instrument != nullptr ? instrument->getLatency() : 0) + (inserts != nullptr ? inserts->getLatency() : 0);
        }
    };

    enum class State { stopped, preroll, playing, tail };

    AudioEngine();
    ~AudioEngine() override;

    // Message thread ---------------------------------------------------------
    /** Entries must be in processing order: anything feeding a bus before the bus. `master` needs only its plugins
        and automation. */
    void setTracks (std::vector<PlanEntry>, PlanEntry master, std::shared_ptr<MidiTake>);
    void setTracks (std::vector<PlanEntry> entries) { setTracks (std::move (entries), PlanEntry(), nullptr); }
    MidiInputQueue& getMidiInput() noexcept        { return midiInput; }

    /** Starts (or relocates) playback. Audio begins once every track has buffered audio.
        With `record`, takes in the current plan capture from `position`, after `countIn` frames of clicks.
        False if no device is running. */
    bool play (juce::int64 position, bool record = false, int countIn = 0);
    /** Used from the next play(). A recording goes round it too, as one continuous take. */
    void setLoop (Loop l) noexcept                  { loop = l; }
    /** Takes effect with the next setTracks(). */
    void setTempo (TempoMap m)                     { tempo = std::make_shared<const TempoMap> (std::move (m)); }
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

    /** Shares tracks and buses between processor cores when their plugins are heavy enough to be worth it. The result
        is the same to the last bit either way. */
    std::atomic<bool> useAllCores { true };
    /** Seconds of plugin work in one go that make sharing worthwhile. */
    std::atomic<float> sharingThreshold { 0.00015f };
    int getNumHelperThreads() const noexcept       { return workers.getNumThreads(); }
    juce::int64 getSharedCount() const noexcept    { return sharedCount.load(); }     // how often work was shared
    /** Overrides the number of helper threads; for tests. Takes effect when the device next starts. */
    int helperThreads = -1;

    TunerTap tuner;
    StereoTap masterInput, masterOutput;           // before and after the master's plugins

    /** Plays a finished song instead of the mix, at the same place, while referenceOn is set. Used from the next
        setTracks(). It is never exported. */
    void setReference (std::shared_ptr<const ReferenceTrack> r) { reference = std::move (r); }
    std::atomic<bool> referenceOn { false };
    std::atomic<float> referenceGain { 1.0f };
    std::atomic<juce::int64> referenceOffset { 0 };    // added to the song position
    /** Level of the mix; for hearing a louder and a quieter version equally loud. */
    std::atomic<float> compareGain { 1.0f };

    /** Tells plugins where the transport is. */
    juce::AudioPlayHead& getPlayHead() noexcept    { return playHead; }

    // Offline use --------------------------------------------------------------
    /** Runs without a device: afterwards the caller plays the part of the audio thread through the callback. */
    void prepareOffline (double sampleRate);
    /** True once play() can begin without waiting for the disk. */
    bool isReadyToRoll() const noexcept;
    int getLeadIn() const noexcept                 { return leadIn; }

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
    struct RenderPlan
    {
        std::vector<PlanEntry> entries;
        PlanEntry master;
        std::shared_ptr<MidiTake> midiTake;
        std::shared_ptr<const ReferenceTrack> reference;
        std::shared_ptr<const TempoMap> tempo;
        std::vector<int> order, stageEnds;           // entries in stages; those in one stage don't depend on each other
        void findStages();
    };

    /** What everything working on the current slice needs to know. */
    struct Slice
    {
        const float* const* in = nullptr;
        int numIn = 0, offset = 0, n = 0, captureFrames = 0;
        bool playing = false, capture = false;
    };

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
    void begin (double rate, int inputLatency, int outputLatency, const juce::BigInteger& activeInputs);
    void applyFader (PlanEntry&, float* left, float* right, int n, float manualGain, bool stereoSource, bool playing) noexcept;
    void applyParameters (const PlanEntry&, bool playing) noexcept;
    void send (PlanEntry&, const Route&, const float* left, const float* right, int n, bool muted, bool playing) noexcept;
    juce::int64 timelineAt (juce::int64 stream, bool playing) const noexcept { return playing ? activeLoop.map (juce::jmax (stream, startPos)) : position.load (std::memory_order_relaxed); }
    const float* inputPointer (int physical) const noexcept;
    void renderEntry (PlanEntry&, juce::MidiBuffer&) noexcept;
    void renderEntries() noexcept;
    void addClicks (int n) noexcept;
    void playReference (bool playing, int n) noexcept;
    void collectLiveMidi (int n) noexcept;
    void playInstrument (PlanEntry&, juce::MidiBuffer&, juce::int64 readPos, bool playing, int n) noexcept;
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
    alignas (32) float mixL[maxSlice], mixR[maxSlice], silence[maxSlice] {};
    alignas (32) float edgeL[maxSlice], edgeR[maxSlice];
    juce::MidiBuffer liveMidi;
    std::array<juce::MidiBuffer, WorkerPool::maxThreads + 1> trackMidi;       // one for each thread
    Slice slice;
    WorkerPool workers;
    double callbackTime = 0.0;
    juce::SmoothedValue<float> masterSmoothed;
    float referenceMix = 0.0f, referenceLevel = 1.0f, compareLevel = 1.0f;
    PlayHead playHead;

    // Published
    std::atomic<State> state { State::stopped };
    std::atomic<juce::int64> position { 0 }, streamPosition { 0 }, dropoutFrames { 0 }, sharedCount { 0 };
    std::atomic<juce::uint64> callbackCount { 0 };
    std::atomic<juce::uint32> adoptedGeneration { 0 };
    std::atomic<double> sampleRate { 0.0 };
    MidiInputQueue midiInput;
    std::atomic<int> deviceLatency { 0 }, outputLatency { 0 }, recordOffset { 0 };
    std::atomic<bool> deviceRunning { false }, countingIn { false };

    juce::uint32 lastGeneration = 0;             // message thread only
    int leadIn = 0;                              // message thread only
    std::shared_ptr<const ReferenceTrack> reference;   // message thread only
    Loop loop;                                   // message thread only
    std::shared_ptr<const TempoMap> tempo { std::make_shared<const TempoMap>() };     // likewise
    const TempoMap steadyTempo;                  // until there is a plan
    std::unique_ptr<DiskThread> disk;

    JUCE_DECLARE_NON_COPYABLE (AudioEngine)
};
} // namespace sf
