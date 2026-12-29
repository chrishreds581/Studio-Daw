#include "AudioEngine.h"

namespace sf
{
//==============================================================================
class AudioEngine::DiskThread final : public juce::Thread
{
public:
    explicit DiskThread (AudioEngine& e) : juce::Thread ("StudioForge disk"), engine (e)
    {
        startThread (juce::Thread::Priority::high);
    }

    ~DiskThread() override
    {
        stopThread (10000);
        deleteRetired();
    }

    void setEntries (std::vector<PlanEntry> newEntries)
    {
        const std::lock_guard<std::mutex> l (lock);
        entries = std::move (newEntries);
        notify();
    }

    std::vector<PlanEntry> getEntries()
    {
        const std::lock_guard<std::mutex> l (lock);
        return entries;
    }

    void relocate (juce::uint32 newGeneration, juce::int64 pos, int readAhead)
    {
        const std::lock_guard<std::mutex> l (lock);
        targetGeneration = newGeneration;
        targetPosition = pos;
        targetReadAhead = readAhead;
        notify();
    }

    std::atomic<juce::uint32> primedGeneration { 0 };

private:
    void run() override
    {
        while (! threadShouldExit())
        {
            deleteRetired();

            std::vector<PlanEntry> work;
            juce::uint32 wanted;
            juce::int64 target;
            int readAhead;
            {
                const std::lock_guard<std::mutex> l (lock);
                work = entries;
                wanted = targetGeneration;
                target = targetPosition;
                readAhead = targetReadAhead;
            }

            bool busy = false, allPrimed = true;

            // Until the audio thread has adopted this generation, its position belongs to the old one.
            const bool adopted = engine.adoptedGeneration.load (std::memory_order_acquire) == wanted
                                 && engine.getState() == State::playing;
            const auto playhead = adopted ? engine.streamPosition.load() : target;

            for (auto& e : work)
            {
                if (e.take != nullptr)
                    busy |= e.take->drain();

                auto& s = e.track->playback;

                if (s.getDiskGeneration() != wanted)
                    s.relocate (wanted, playhead);

                if (wanted != 0)
                    for (int i = 0; i < 4 && s.fillOne (playhead); ++i)
                        busy = true;

                allPrimed = allPrimed && s.isPrimed (readAhead);
            }

            if (allPrimed && wanted != 0)
                primedGeneration.store (wanted, std::memory_order_release);

            if (! busy)
                wait (2);
        }
    }

    void deleteRetired()
    {
        const auto scope = engine.retiredFifo.read (engine.retiredFifo.getNumReady());
        scope.forEach ([this] (int i) { delete std::exchange (engine.retired[(size_t) i], nullptr); });
    }

    AudioEngine& engine;
    std::mutex lock;                   // message thread <-> disk thread only
    std::vector<PlanEntry> entries;
    juce::uint32 targetGeneration = 0;
    juce::int64 targetPosition = 0;
    int targetReadAhead = 0;
};

//==============================================================================
AudioEngine::AudioEngine()
{
    inputMap.fill (-1);
    disk = std::make_unique<DiskThread> (*this);
}

AudioEngine::~AudioEngine()
{
    jassert (! deviceRunning.load());   // remove the engine from its device first
    disk.reset();
    delete pendingPlan.exchange (nullptr);
    delete plan;
}

void AudioEngine::setTracks (std::vector<PlanEntry> entries)
{
    leadIn = 0;
    for (auto& e : entries)
        if (e.inserts != nullptr)
            leadIn = juce::jmax (leadIn, e.inserts->getLatency());

    auto next = std::make_unique<RenderPlan>();
    next->entries = entries;
    disk->setEntries (std::move (entries));
    delete pendingPlan.exchange (next.release(), std::memory_order_acq_rel);

    if (! deviceRunning.load())
        swapPlan();        // no audio thread to do it
}

bool AudioEngine::send (Command c) noexcept
{
    const auto scope = commandFifo.write (1);
    scope.forEach ([&] (int i) { commands[(size_t) i] = c; });
    return scope.blockSize1 + scope.blockSize2 == 1;
}

bool AudioEngine::play (juce::int64 pos, bool record)
{
    if (! deviceRunning.load())
        return false;

    pos = juce::jmax ((juce::int64) 0, pos);
    if (++lastGeneration == 0)
        ++lastGeneration;

    disk->relocate (lastGeneration, pos - leadIn, leadIn);
    return send ({ record ? Command::Type::record : Command::Type::play, pos, lastGeneration, leadIn });
}

void AudioEngine::stop()
{
    if (deviceRunning.load())
        send ({ Command::Type::stop, 0, 0, 0 });
}

void AudioEngine::locate (juce::int64 pos)
{
    pos = juce::jmax ((juce::int64) 0, pos);

    if (deviceRunning.load())
        send ({ Command::Type::locate, pos, 0, 0 });
    else
        position.store (pos);
}

int AudioEngine::getRecordLatency() const noexcept
{
    return juce::jmax (0, deviceLatency.load() + recordOffset.load());
}

bool AudioEngine::isDiskAhead (int frames)
{
    const bool rolling = getState() == State::playing;

    for (auto& e : disk->getEntries())
    {
        if (rolling && e.track->playback.framesQueued() < frames + 2 * AudioChunk::capacity)
            return false;
        if (e.take != nullptr && ! e.take->stallForTesting.load() && e.take->isBacklogged())
            return false;
    }
    return true;
}

//==============================================================================
void AudioEngine::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    const auto rate = device->getCurrentSampleRate();
    sampleRate.store (rate);
    deviceLatency.store (device->getInputLatencyInSamples() + device->getOutputLatencyInSamples());

    const auto active = device->getActiveInputChannels();
    int packed = 0;
    for (int i = 0; i < maxInputs; ++i)
        inputMap[(size_t) i] = active[i] ? packed++ : -1;

    masterSmoothed.reset (rate, 0.02);
    masterSmoothed.setCurrentAndTargetValue (masterGain.load());

    // No callback can be running yet, so plugins can be told about a new sample rate here.
    swapPlan();
    if (plan != nullptr)
        for (auto& e : plan->entries)
        {
            e.track->smoothersReady = false;
            if (e.inserts != nullptr)
                for (auto& p : e.inserts->slots)
                    if (! juce::approximatelyEqual (p->getPreparedRate(), rate))
                        p->prepare (rate);
        }

    deviceRunning.store (true);
}

void AudioEngine::audioDeviceStopped()
{
    // The device guarantees no callback is running now, so this thread may stand in for the audio thread.
    deviceRunning.store (false);
    swapPlan();
    commandFifo.read (commandFifo.getNumReady());   // discard anything unprocessed
    hasPendingStart = false;
    pendingLocate = -1;
    enterStopped();
}

void AudioEngine::swapPlan() noexcept
{
    if (retiredFifo.getFreeSpace() < 1)
        return;

    if (auto* next = pendingPlan.exchange (nullptr, std::memory_order_acq_rel))
    {
        if (plan != nullptr)
            retiredFifo.write (1).forEach ([this] (int i) { retired[(size_t) i] = plan; });
        plan = next;
    }
}

void AudioEngine::finishTakes() noexcept
{
    if (plan != nullptr)
        for (auto& e : plan->entries)
            if (e.take != nullptr)
                e.take->finish();
}

void AudioEngine::enterStopped() noexcept
{
    // If a new start is waiting for the old position to fade out, the plan's takes belong to that start.
    if (! hasPendingStart)
        finishTakes();

    capturing = stopping = false;
    tailRemaining = 0;

    if (pendingLocate >= 0)
        position.store (std::exchange (pendingLocate, -1));

    state.store (State::stopped, std::memory_order_release);
}

void AudioEngine::handleCommands (int numCommands) noexcept
{
    const auto begin = [this] (const Command& c)
    {
        generation = c.generation;
        startPos = capturePos = c.position;
        playPos = c.position - c.leadIn;
        position.store (startPos);
        streamPosition.store (playPos);
        adoptedGeneration.store (generation, std::memory_order_release);
        pendingLocate = -1;
        capturing = c.type == Command::Type::record;
        state.store (State::preroll, std::memory_order_release);
    };

    if (hasPendingStart && ! stopping)
    {
        hasPendingStart = false;
        begin (pendingStart);
    }

    commandFifo.read (numCommands).forEach ([&] (int i)
    {
        const auto& c = commands[(size_t) i];
        const auto s = state.load (std::memory_order_relaxed);

        switch (c.type)
        {
            case Command::Type::play:
            case Command::Type::record:
                if (capturing)
                    break;                            // never abandon a take by relocating
                if (s == State::playing)              // fade the old position out first
                {
                    stopping = true;
                    hasPendingStart = true;
                    pendingStart = c;
                }
                else
                {
                    begin (c);
                }
                break;

            case Command::Type::stop:
                hasPendingStart = false;
                if (s == State::playing)
                    stopping = true;
                else if (s == State::preroll)
                    enterStopped();
                break;

            case Command::Type::locate:
                if (s == State::stopped)
                    position.store (c.position);
                else
                    pendingLocate = c.position;
                break;
        }
    });
}

void AudioEngine::audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut,
                                                    int numSamples, const juce::AudioIODeviceCallbackContext&)
{
    const juce::ScopedNoDenormals noDenormals;

    // A plan is always published before the command that relies on it. Counting the commands first, then
    // taking the plan, then acting guarantees that every command sees the plan (and takes) it was sent with.
    const int numCommands = commandFifo.getNumReady();
    swapPlan();
    handleCommands (numCommands);

    if (state.load (std::memory_order_relaxed) == State::preroll
        && disk->primedGeneration.load (std::memory_order_acquire) == generation)
        state.store (State::playing, std::memory_order_release);

    for (int offset = 0, n = 0; offset < numSamples; offset += n)
    {
        n = juce::jmin (maxSlice, numSamples - offset);
        if (state.load (std::memory_order_relaxed) == State::playing && playPos < startPos)
            n = (int) juce::jmin ((juce::int64) n, startPos - playPos);      // end a slice exactly where the lead-in ends
        processSlice (in, numIn, out, numOut, offset, n);
    }

    callbackCount.fetch_add (1, std::memory_order_relaxed);
}

void AudioEngine::processSlice (const float* const* in, int numIn, float* const* out, int numOut,
                                int offset, int n) noexcept
{
    const auto s = state.load (std::memory_order_relaxed);
    const bool playing = s == State::playing;
    const bool capture = (playing && capturing && playPos >= startPos) || s == State::tail;
    const int captureFrames = s == State::tail ? juce::jmin (n, tailRemaining) : n;

    juce::FloatVectorOperations::clear (mixL, n);
    juce::FloatVectorOperations::clear (mixR, n);

    playHead.info.setTimeInSamples (juce::jmax (playPos, startPos));
    playHead.info.setTimeInSeconds ((double) juce::jmax (playPos, startPos) / juce::jmax (1.0, sampleRate.load (std::memory_order_relaxed)));
    playHead.info.setIsPlaying (playing);
    playHead.info.setIsRecording (capture);
    playHead.info.setBpm (120.0);                    // until there is a tempo track

    // A short ramp hides the discontinuity when playback starts or stops mid-waveform.
    const int ramp = juce::jmin (n, 256);

    const auto inputPointer = [&] (int physical) noexcept -> const float*
    {
        if (physical < 0 || physical >= maxInputs)
            return silence;
        const int packed = inputMap[(size_t) physical];
        return packed >= 0 && packed < numIn && in[packed] != nullptr ? in[packed] + offset : silence;
    };

    if (plan != nullptr)
    {
        bool anySolo = false;
        for (auto& e : plan->entries)
            anySolo = anySolo || e.track->solo.load (std::memory_order_relaxed);

        juce::int64 missing = 0;

        for (auto& e : plan->entries)
        {
            auto& t = *e.track;
            const bool stereo = t.stereo.load (std::memory_order_relaxed);
            const int firstInput = t.inputChannel.load (std::memory_order_relaxed);
            const float* inL = inputPointer (firstInput);
            const float* inR = stereo ? inputPointer (firstInput + 1) : inL;

            t.inputMeter.push (0, inL, n);
            t.inputMeter.push (1, inR, n);

            const auto readPos = playPos + (e.inserts != nullptr ? e.inserts->getLatency() : 0);

            if (playing)
                missing += t.playback.read (generation, readPos, trackL, trackR, n);
            else
                t.playback.discardStale (generation);

            const bool recordingThis = capture && e.take != nullptr;

            if (! playing || recordingThis)      // a recording track plays its input, not old clips
            {
                juce::FloatVectorOperations::clear (trackL, n);
                juce::FloatVectorOperations::clear (trackR, n);
            }
            else
            {
                // Nothing from before the start point is heard, and a start in mid-song ramps up over 256 samples.
                for (int i = 0; i < n && readPos + i < startPos + 256; ++i)
                {
                    const auto since = readPos + i - startPos;
                    const float g = since < 0 ? 0.0f : startPos > 0 ? (float) since / 256.0f : 1.0f;
                    trackL[i] *= g;
                    trackR[i] *= g;
                }

                if (stopping)
                {
                    for (int i = 0; i < ramp; ++i)
                    {
                        const float g = 1.0f - (float) (i + 1) / (float) ramp;
                        trackL[i] *= g;
                        trackR[i] *= g;
                    }
                    juce::FloatVectorOperations::clear (trackL + ramp, n - ramp);
                    juce::FloatVectorOperations::clear (trackR + ramp, n - ramp);
                }
            }

            if (recordingThis)
                e.take->push (capturePos, inL, inR, captureFrames);

            if (t.monitor.load (std::memory_order_relaxed))
            {
                juce::FloatVectorOperations::add (trackL, inL, n);
                juce::FloatVectorOperations::add (trackR, inR, n);
            }

            // Recording was taken above, before the plugins, so takes are always the clean input.
            if (e.inserts != nullptr)
                e.inserts->process (trackL, trackR, n);

            const bool audible = ! t.mute.load (std::memory_order_relaxed)
                                 && (! anySolo || t.solo.load (std::memory_order_relaxed));
            const auto g = panGains (audible ? t.gain.load (std::memory_order_relaxed) : 0.0f,
                                     t.pan.load (std::memory_order_relaxed), stereo);

            if (! t.smoothersReady)
            {
                t.gainL.reset (sampleRate.load (std::memory_order_relaxed), 0.02);
                t.gainR.reset (sampleRate.load (std::memory_order_relaxed), 0.02);
                t.gainL.setCurrentAndTargetValue (g.left);
                t.gainR.setCurrentAndTargetValue (g.right);
                t.smoothersReady = true;
            }

            t.gainL.setTargetValue (g.left);
            t.gainR.setTargetValue (g.right);
            t.gainL.applyGain (trackL, n);
            t.gainR.applyGain (trackR, n);

            t.outputMeter.push (0, trackL, n);
            t.outputMeter.push (1, trackR, n);

            juce::FloatVectorOperations::add (mixL, trackL, n);
            juce::FloatVectorOperations::add (mixR, trackR, n);
        }

        if (missing > 0)
            dropoutFrames.fetch_add (missing, std::memory_order_relaxed);
    }

    // Master ------------------------------------------------------------------
    masterSmoothed.setTargetValue (masterGain.load (std::memory_order_relaxed));
    for (int i = 0; i < n; ++i)
    {
        const float g = masterSmoothed.getNextValue();
        const float l = mixL[i] * g, r = mixR[i] * g;
        mixL[i] = std::isfinite (l) ? l : 0.0f;       // never send NaN or infinity to the speakers
        mixR[i] = std::isfinite (r) ? r : 0.0f;
    }

    masterMeter.push (0, mixL, n);
    masterMeter.push (1, mixR, n);

    for (int ch = 0; ch < numOut; ++ch)
    {
        if (out[ch] == nullptr)
            continue;

        auto* dest = out[ch] + offset;

        if (numOut == 1)
            for (int i = 0; i < n; ++i)
                dest[i] = 0.5f * (mixL[i] + mixR[i]);
        else if (ch < 2)
            juce::FloatVectorOperations::copy (dest, ch == 0 ? mixL : mixR, n);
        else
            juce::FloatVectorOperations::clear (dest, n);
    }

    // Transport ---------------------------------------------------------------
    if (capture)
        capturePos += captureFrames;

    if (playing)
    {
        playPos += n;
        streamPosition.store (playPos, std::memory_order_relaxed);
        position.store (juce::jmax (playPos, startPos), std::memory_order_relaxed);

        if (stopping)
        {
            stopping = false;
            tailRemaining = capturing ? getRecordLatency() : 0;

            if (tailRemaining > 0)
                state.store (State::tail, std::memory_order_release);
            else
                enterStopped();
        }
    }
    else if (s == State::tail)
    {
        tailRemaining -= captureFrames;
        if (tailRemaining <= 0)
            enterStopped();
    }
}
} // namespace sf
