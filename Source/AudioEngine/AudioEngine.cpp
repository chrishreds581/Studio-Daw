#include "AudioEngine.h"
#include "../Mixer/MixGraph.h"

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

    void relocate (juce::uint32 newGeneration, juce::int64 pos, int readAhead, Loop newLoop)
    {
        const std::lock_guard<std::mutex> l (lock);
        targetGeneration = newGeneration;
        targetPosition = pos;
        targetReadAhead = readAhead;
        targetLoop = newLoop;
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
            Loop wantedLoop;
            {
                const std::lock_guard<std::mutex> l (lock);
                work = entries;
                wanted = targetGeneration;
                target = targetPosition;
                readAhead = targetReadAhead;
                wantedLoop = targetLoop;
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

                if (e.isBus)
                    continue;                    // buses have no clips to stream

                auto& s = e.track->playback;

                if (s.getDiskGeneration() != wanted)
                    s.relocate (wanted, playhead, wantedLoop);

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
    Loop targetLoop;
};

//==============================================================================
AudioEngine::AudioEngine()
{
    inputMap.fill (-1);
    liveMidi.ensureSize (16384);
    trackMidi.ensureSize (65536);
    disk = std::make_unique<DiskThread> (*this);
}

AudioEngine::~AudioEngine()
{
    jassert (! deviceRunning.load());   // remove the engine from its device first
    disk.reset();
    delete pendingPlan.exchange (nullptr);
    delete plan;
}

void AudioEngine::setTracks (std::vector<PlanEntry> entries, PlanEntry master, std::shared_ptr<MidiTake> midiTake)
{
    leadIn = 0;
    for (auto& e : entries)
        leadIn = juce::jmax (leadIn, e.getReadAhead());

    auto next = std::make_unique<RenderPlan>();
    next->entries = entries;
    next->master = std::move (master);
    next->midiTake = std::move (midiTake);
    next->reference = reference;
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

bool AudioEngine::play (juce::int64 pos, bool record, int countIn)
{
    if (! deviceRunning.load())
        return false;

    pos = juce::jmax ((juce::int64) 0, pos);
    if (++lastGeneration == 0)
        ++lastGeneration;

    // Starting after the end of the loop plays on past it.
    const auto useLoop = record || pos >= loop.end ? Loop() : loop;
    disk->relocate (lastGeneration, pos - leadIn - countIn, leadIn, useLoop);
    return send ({ record ? Command::Type::record : Command::Type::play, pos, lastGeneration, leadIn, countIn, useLoop });
}

void AudioEngine::stop()
{
    if (deviceRunning.load())
        send ({ Command::Type::stop, 0, 0, 0, 0, {} });
}

void AudioEngine::locate (juce::int64 pos)
{
    pos = juce::jmax ((juce::int64) 0, pos);

    if (deviceRunning.load())
        send ({ Command::Type::locate, pos, 0, 0, 0, {} });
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
        if (rolling && ! e.isBus && e.track->playback.framesQueued() < frames + 2 * AudioChunk::capacity)
            return false;
        if (e.take != nullptr && ! e.take->stallForTesting.load() && e.take->isBacklogged())
            return false;
    }
    return true;
}

//==============================================================================
void AudioEngine::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    begin (device->getCurrentSampleRate(), device->getInputLatencyInSamples(), device->getOutputLatencyInSamples(), device->getActiveInputChannels());
}

void AudioEngine::prepareOffline (double rate) { begin (rate, 0, 0, {}); }

bool AudioEngine::isReadyToRoll() const noexcept { return disk->primedGeneration.load (std::memory_order_acquire) == lastGeneration; }

void AudioEngine::begin (double rate, int inputLatency, int outLatency, const juce::BigInteger& active)
{
    sampleRate.store (rate);
    outputLatency.store (outLatency);
    deviceLatency.store (inputLatency + outLatency);

    int packed = 0;
    for (int i = 0; i < maxInputs; ++i)
        inputMap[(size_t) i] = active[i] ? packed++ : -1;

    masterSmoothed.reset (rate, 0.02);
    masterSmoothed.setCurrentAndTargetValue (masterGain.load());

    // No callback can be running yet, so plugins can be told about a new sample rate here.
    swapPlan();
    if (plan != nullptr)
    {
        const auto prepare = [rate] (PlanEntry& e)
        {
            if (e.track != nullptr)
                e.track->smoothersReady = false;
            if (e.instrument != nullptr && ! juce::approximatelyEqual (e.instrument->getPreparedRate(), rate))
                e.instrument->prepare (rate);
            if (e.inserts != nullptr)
                for (auto& p : e.inserts->slots)
                    if (! juce::approximatelyEqual (p->getPreparedRate(), rate))
                        p->prepare (rate);
        };
        for (auto& e : plan->entries)
            prepare (e);
        prepare (plan->master);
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

    if (plan != nullptr && plan->midiTake != nullptr && ! plan->midiTake->isClosed())
        plan->midiTake->finish (position.load());
}

void AudioEngine::enterStopped() noexcept
{
    // If a new start is waiting for the old position to fade out, the plan's takes belong to that start.
    if (! hasPendingStart)
        finishTakes();

    capturing = stopping = false;
    countingIn.store (false);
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
        playPos = c.position - c.leadIn - c.countIn;
        countInLength = c.countIn;
        activeLoop = c.loop;
        countingIn.store (c.countIn > 0);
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

    // Make room for the new position even if this callback has no frames, as when an export is waiting to start.
    if (state.load (std::memory_order_relaxed) == State::preroll && plan != nullptr)
        for (auto& e : plan->entries)
            if (! e.isBus)
                e.track->playback.discardStale (generation);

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

    callbackTime = juce::Time::getMillisecondCounterHiRes() * 0.001;

    callbackCount.fetch_add (1, std::memory_order_relaxed);
}

void AudioEngine::setTempo (Tempo t) noexcept
{
    bpm.store (t.bpm);
    beatsPerBar.store (t.beats);
    beatUnit.store (t.unit);
}

void AudioEngine::addClicks (int n) noexcept
{
    const bool always = metronome.load (std::memory_order_relaxed);
    if (! always && playPos >= startPos)
        return;

    const auto rate = sampleRate.load (std::memory_order_relaxed);
    const Tempo tempo { bpm.load (std::memory_order_relaxed), beatsPerBar.load (std::memory_order_relaxed), beatUnit.load (std::memory_order_relaxed) };
    const double beat = tempo.samplesPerBeat (rate);
    const float level = clickGain.load (std::memory_order_relaxed);
    const double length = rate * 0.03;

    for (int i = 0; i < n; ++i)
    {
        const auto stream = playPos + i;
        if (stream < startPos - countInLength || (! always && stream >= startPos))
            continue;

        const auto at = stream < startPos ? stream : activeLoop.map (stream);
        const auto index = (juce::int64) std::floor (((double) at + 0.5) / beat);
        const double age = (double) (at - std::llround ((double) index * beat));

        if (age < length)
        {
            const bool accent = ((index % tempo.beats) + tempo.beats) % tempo.beats == 0;
            const float s = level * (float) (std::sin (juce::MathConstants<double>::twoPi * (accent ? 1760.0 : 1175.0) * age / rate)
                                             * std::exp (-age / (rate * 0.006)));
            mixL[i] += s;
            mixR[i] += s;
        }
    }
}

void AudioEngine::collectLiveMidi (int n) noexcept
{
    liveMidi.clear();
    const auto rate = sampleRate.load (std::memory_order_relaxed);
    auto* take = plan != nullptr && capturing ? plan->midiTake.get() : nullptr;

    // Spreading events over this block the way they arrived over the last one keeps their timing even.
    midiInput.drain (512, [&] (const MidiInputQueue::Item& e)
    {
        const int offset = juce::jlimit (0, n - 1, (int) ((e.seconds - callbackTime) * rate));
        liveMidi.addEvent (e.data, e.size, offset);

        if (take != nullptr)
        {
            // What was played goes with what was being heard, one output latency ago. A note just ahead of the
            // first beat, during the count-in, belongs to it.
            const auto at = playPos + offset - outputLatency.load (std::memory_order_relaxed);
            if (at >= startPos - (juce::int64) (rate * 0.12))
                take->push ({ juce::jmax (startPos, at), { e.data[0], e.data[1], e.data[2] }, e.size });
        }
    });
}

void AudioEngine::playInstrument (PlanEntry& e, juce::int64 readPos, bool playing, int n) noexcept
{
    auto& t = *e.track;
    trackMidi.clear();

    const auto release = [this] (std::bitset<128>& notes, int offset)
    {
        for (int k = 0; notes.any() && k < 128; ++k)
            if (notes[(size_t) k])
            {
                const juce::uint8 off[] = { 0x80, (juce::uint8) k, 0 };
                trackMidi.addEvent (off, 3, offset);
                notes.reset ((size_t) k);
            }
    };

    // Stopping or jumping mustn't leave notes hanging.
    if (! playing || t.midiGeneration != generation)
        release (t.sounding, 0);
    t.midiGeneration = generation;

    if (playing && e.midi != nullptr)
    {
        const auto& events = e.midi->events;
        for (int done = juce::jmax (0, (int) juce::jmin ((juce::int64) n, startPos - readPos)); done < n;)
        {
            const auto stream = readPos + done;
            const auto wrap = activeLoop.untilWrap (stream);
            const int run = (int) juce::jmin ((juce::int64) (n - done), wrap);
            const auto from = activeLoop.map (stream);

            for (auto it = std::lower_bound (events.begin(), events.end(), from, [] (auto& ev, juce::int64 p) { return ev.position < p; });
                 it != events.end() && it->position < from + run; ++it)
            {
                trackMidi.addEvent (it->data, it->size, done + (int) (it->position - from));
                t.sounding.set (it->data[1], (it->data[0] & 0xf0) == 0x90);
            }

            done += run;
            if (run == wrap)
                release (t.sounding, juce::jmin (done, n - 1));
        }
    }

    if (t.playsKeys.load (std::memory_order_relaxed))
    {
        for (const auto m : liveMidi)
        {
            trackMidi.addEvent (m.data, m.numBytes, m.samplePosition);
            if (const int type = m.data[0] & 0xf0; type == 0x90 || type == 0x80)
                t.live.set (m.data[1] & 0x7f, type == 0x90 && m.data[2] > 0);
        }
    }
    else
    {
        release (t.live, 0);
    }

    e.instrument->process (trackL, trackR, n, &trackMidi);
}

void AudioEngine::applyParameters (const PlanEntry& e, bool playing) noexcept
{
    if (e.curves != nullptr)
        for (auto& p : e.curves->parameters)
            p.slot->setParameter (p.index, mix::valueAt (p.curve, timelineAt (playPos + p.ahead, playing), 0.0f));
}

void AudioEngine::applyFader (PlanEntry& e, float* left, float* right, int n, float manualGain, bool stereo, bool playing) noexcept
{
    auto& t = *e.track;
    const float manualPan = t.pan.load (std::memory_order_relaxed), manualVca = t.vca.load (std::memory_order_relaxed);
    const bool muted = t.mute.load (std::memory_order_relaxed);
    const auto fixed = panGains (muted ? 0.0f : manualGain * manualVca, manualPan, stereo);

    if (! t.smoothersReady)
    {
        t.gainL.reset (sampleRate.load (std::memory_order_relaxed), 0.02);
        t.gainR.reset (sampleRate.load (std::memory_order_relaxed), 0.02);
        t.gainL.setCurrentAndTargetValue (fixed.left);
        t.gainR.setCurrentAndTargetValue (fixed.right);
        t.handGain = manualGain;
        t.handPan = manualPan;
        t.smoothersReady = true;
    }

    if (e.curves == nullptr || ! e.curves->movesFader())
    {
        t.silent = muted;
        t.handGain = manualGain;
        t.handPan = manualPan;
        t.gainL.setTargetValue (fixed.left);
        t.gainR.setTargetValue (fixed.right);
        t.gainL.applyGain (left, n);
        t.gainR.applyGain (right, n);
        return;
    }

    const auto& c = *e.curves;
    const bool byHand = c.gain.empty() || t.touchGain.load (std::memory_order_relaxed);
    const bool panByHand = c.pan.empty() || t.touchPan.load (std::memory_order_relaxed);
    const bool vcaByHand = c.vca.empty() || t.touchVca.load (std::memory_order_relaxed);
    const auto db = [] (const Curve& curve, juce::int64 at) { return juce::Decibels::decibelsToGain (mix::valueAt (curve, at, 0.0f), -80.0f); };

    for (int done = 0; done < n;)
    {
        // Follow the curves in short straight pieces.
        const int run = juce::jmin (32, n - done);
        const auto at = timelineAt (playPos + e.downstream + done + run, playing);
        const float ease = juce::jmin (1.0f, (float) run / (0.01f * (float) sampleRate.load (std::memory_order_relaxed)));
        t.handGain = byHand ? t.handGain + (manualGain - t.handGain) * ease : db (c.gain, at);
        t.handPan = panByHand ? t.handPan + (manualPan - t.handPan) * ease : mix::valueAt (c.pan, at, 0.0f);
        t.silent = muted || (! c.mute.empty() && mix::heldAt (c.mute, at, 0.0f) >= 0.5f);
        const auto g = panGains (t.silent ? 0.0f : t.handGain * (vcaByHand ? manualVca : db (c.vca, at)), t.handPan, stereo);

        const float fromL = t.gainL.getCurrentValue(), fromR = t.gainR.getCurrentValue();
        const float stepL = (g.left - fromL) / (float) run, stepR = (g.right - fromR) / (float) run;
        for (int i = 0; i < run; ++i)
        {
            left[done + i]  *= fromL + stepL * (float) (i + 1);
            right[done + i] *= fromR + stepR * (float) (i + 1);
        }
        t.gainL.setCurrentAndTargetValue (g.left);
        t.gainR.setCurrentAndTargetValue (g.right);
        done += run;
    }
}

void AudioEngine::send (PlanEntry& from, const Route& r, const float* left, const float* right, int n, bool muted, bool playing) noexcept
{
    auto& e = *r.edge;
    auto* destL = r.to < 0 ? mixL : plan->entries[(size_t) r.to].track->busL.data();
    auto* destR = r.to < 0 ? mixR : plan->entries[(size_t) r.to].track->busR.data();

    const bool audible = e.open.load (std::memory_order_relaxed) && ! muted;
    const bool automated = ! r.level.empty() && ! e.touch.load (std::memory_order_relaxed);
    const float manual = e.gain.load (std::memory_order_relaxed);
    if (e.current < 0.0f)
        e.current = audible && ! automated ? manual : 0.0f;

    if (r.delay == nullptr && ! automated && juce::exactlyEqual (e.current, audible ? manual : 0.0f))
    {
        if (e.current > 0.0f)
        {
            juce::FloatVectorOperations::addWithMultiply (destL, left, e.current, n);
            juce::FloatVectorOperations::addWithMultiply (destR, right, e.current, n);
        }
        return;
    }

    juce::FloatVectorOperations::copy (edgeL, left, n);
    juce::FloatVectorOperations::copy (edgeR, right, n);
    if (r.delay != nullptr)
        r.delay->process (edgeL, edgeR, n);

    // A curve is followed in short straight pieces; anything else changes by at most full scale in 20 ms.
    for (int done = 0; done < n;)
    {
        const int run = automated ? juce::jmin (32, n - done) : n;
        float target = audible ? manual : 0.0f;
        if (automated && audible)
            target = juce::Decibels::decibelsToGain (mix::valueAt (r.level, timelineAt (playPos + from.downstream - r.wait + done + run, playing), 0.0f), -80.0f);
        else
        {
            const float limit = (float) (run / (0.02 * juce::jmax (1.0, sampleRate.load (std::memory_order_relaxed))));
            target = e.current + juce::jlimit (-limit, limit, target - e.current);
        }
        const float step = (target - e.current) / (float) run;
        for (int i = 0; i < run; ++i)
        {
            const float g = e.current + step * (float) (i + 1);
            destL[done + i] += edgeL[done + i] * g;
            destR[done + i] += edgeR[done + i] * g;
        }
        e.current = target;
        done += run;
    }
}

void AudioEngine::playReference (bool playing, int n) noexcept
{
    const auto* song = plan != nullptr ? plan->reference.get() : nullptr;
    const bool on = song != nullptr && referenceOn.load (std::memory_order_relaxed) && juce::approximatelyEqual (song->rate, sampleRate.load (std::memory_order_relaxed));
    const float compare = compareGain.load (std::memory_order_relaxed), level = referenceGain.load (std::memory_order_relaxed);
    if (! on && referenceMix <= 0.0f && juce::exactlyEqual (compareLevel, compare) && juce::exactlyEqual (compare, 1.0f))
        return;

    const float step = 1.0f / (0.015f * (float) juce::jmax (1.0, sampleRate.load (std::memory_order_relaxed)));
    const auto offset = referenceOffset.load (std::memory_order_relaxed);
    for (int i = 0; i < n; ++i)
    {
        compareLevel = std::abs (compare - compareLevel) < 1.0e-4f ? compare : compareLevel + (compare - compareLevel) * step;
        referenceLevel = std::abs (level - referenceLevel) < 1.0e-4f ? level : referenceLevel + (level - referenceLevel) * step;
        referenceMix = on ? juce::jmin (1.0f, referenceMix + step) : juce::jmax (0.0f, referenceMix - step);
        float l = 0.0f, r = 0.0f;
        if (song != nullptr && playing && playPos + i >= startPos && referenceMix > 0.0f)
        {
            const auto length = (juce::int64) song->audio.getNumSamples();
            const auto at = (int) (((timelineAt (playPos + i, true) + offset) % length + length) % length);
            l = song->audio.getReadPointer (0)[at] * referenceLevel;
            r = song->audio.getReadPointer (1)[at] * referenceLevel;
        }
        mixL[i] = mixL[i] * compareLevel * (1.0f - referenceMix) + l * referenceMix;
        mixR[i] = mixR[i] * compareLevel * (1.0f - referenceMix) + r * referenceMix;
    }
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

    const Tempo tempo { bpm.load (std::memory_order_relaxed), beatsPerBar.load (std::memory_order_relaxed), beatUnit.load (std::memory_order_relaxed) };
    const auto rate = juce::jmax (1.0, sampleRate.load (std::memory_order_relaxed));
    const auto here = activeLoop.map (juce::jmax (playPos, startPos));
    playHead.info.setTimeInSamples (here);
    playHead.info.setTimeInSeconds ((double) here / rate);
    playHead.info.setPpqPosition ((double) here / tempo.samplesPerQuarter (rate));
    playHead.info.setPpqPositionOfLastBarStart (std::floor ((double) here / tempo.samplesPerBar (rate)) * tempo.beats * 4.0 / tempo.unit);
    playHead.info.setTimeSignature (juce::AudioPlayHead::TimeSignature { tempo.beats, tempo.unit });
    playHead.info.setIsLooping (activeLoop.isActive());
    playHead.info.setIsPlaying (playing);
    playHead.info.setIsRecording (capture);
    playHead.info.setBpm (tempo.bpm);

    collectLiveMidi (n);

    // A short ramp hides the discontinuity when playback starts or stops mid-waveform.
    const int ramp = juce::jmin (n, 256);

    const auto inputPointer = [&] (int physical) noexcept -> const float*
    {
        if (physical < 0 || physical >= maxInputs)
            return silence;
        const int packed = inputMap[(size_t) physical];
        return packed >= 0 && packed < numIn && in[packed] != nullptr ? in[packed] + offset : silence;
    };

    if (const int channel = tuner.channel.load (std::memory_order_relaxed); channel >= 0)
        tuner.push (inputPointer (channel), n);

    if (plan != nullptr)
    {
        juce::int64 missing = 0;

        for (auto& e : plan->entries)
        {
            auto& t = *e.track;
            const bool stereo = t.stereo.load (std::memory_order_relaxed);
            const auto readPos = playPos + e.getReadAhead();
            applyParameters (e, playing);

            if (e.isBus)
            {
                juce::FloatVectorOperations::copy (trackL, t.busL.data(), n);
                juce::FloatVectorOperations::copy (trackR, t.busR.data(), n);
                juce::FloatVectorOperations::clear (t.busL.data(), n);
                juce::FloatVectorOperations::clear (t.busR.data(), n);
            }
            else
            {
                const int firstInput = t.inputChannel.load (std::memory_order_relaxed);
                const float* inL = inputPointer (firstInput);
                const float* inR = stereo ? inputPointer (firstInput + 1) : inL;

                t.inputMeter.push (0, inL, n);
                t.inputMeter.push (1, inR, n);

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

                if (e.instrument != nullptr)
                {
                    juce::FloatVectorOperations::clear (trackL, n);
                    juce::FloatVectorOperations::clear (trackR, n);
                    playInstrument (e, readPos, playing, n);
                }
                else if (t.monitor.load (std::memory_order_relaxed))
                {
                    juce::FloatVectorOperations::add (trackL, inL, n);
                    juce::FloatVectorOperations::add (trackR, inR, n);
                }

            }

            // Recording was taken above, before the plugins, so takes are always the clean input.
            if (e.inserts != nullptr)
                e.inserts->process (trackL, trackR, n);

            if (t.invert.load (std::memory_order_relaxed))
            {
                juce::FloatVectorOperations::negate (trackL, trackL, n);
                juce::FloatVectorOperations::negate (trackR, trackR, n);
            }

            bool anyPre = false;
            for (auto& r : e.routes)
                anyPre = anyPre || r.edge->preFader.load (std::memory_order_relaxed);
            if (anyPre)
            {
                juce::FloatVectorOperations::copy (preL, trackL, n);
                juce::FloatVectorOperations::copy (preR, trackR, n);
            }

            applyFader (e, trackL, trackR, n, t.gain.load (std::memory_order_relaxed), stereo, playing);
            t.outputMeter.push (0, trackL, n);
            t.outputMeter.push (1, trackR, n);

            for (auto& r : e.routes)
            {
                const bool pre = r.edge->preFader.load (std::memory_order_relaxed);
                send (e, r, pre ? preL : trackL, pre ? preR : trackR, n, pre && t.silent, playing);
            }
        }

        if (missing > 0)
            dropoutFrames.fetch_add (missing, std::memory_order_relaxed);
    }

    // Master ------------------------------------------------------------------
    const float masterLevel = masterGain.load (std::memory_order_relaxed);
    bool automated = false;
    if (plan != nullptr)
    {
        auto& m = plan->master;
        applyParameters (m, playing);
        masterInput.push (mixL, mixR, n);
        if (m.inserts != nullptr)
            m.inserts->process (mixL, mixR, n);
        if (m.track != nullptr && m.curves != nullptr && m.curves->movesFader())
        {
            applyFader (m, mixL, mixR, n, masterLevel, true, playing);
            automated = true;
        }
    }

    masterSmoothed.setTargetValue (masterLevel);
    for (int i = 0; i < n; ++i)
    {
        const float level = masterSmoothed.getNextValue(), g = automated ? 1.0f : level;
        const float l = mixL[i] * g, r = mixR[i] * g;
        mixL[i] = std::isfinite (l) ? l : 0.0f;       // never send NaN or infinity to the speakers
        mixR[i] = std::isfinite (r) ? r : 0.0f;
    }

    masterOutput.push (mixL, mixR, n);
    playReference (playing, n);

    if (playing)
        addClicks (n);

    if (tuner.muteOutput.load (std::memory_order_relaxed))
    {
        juce::FloatVectorOperations::clear (mixL, n);
        juce::FloatVectorOperations::clear (mixR, n);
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
        position.store (activeLoop.map (juce::jmax (playPos, startPos)), std::memory_order_relaxed);
        if (playPos >= startPos)
            countingIn.store (false, std::memory_order_relaxed);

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
