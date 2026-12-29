#include "SessionController.h"

namespace sf
{
SessionController::SessionController (AudioEngine& e) : engine (e)
{
    formats.registerBasicFormats();
}

SessionController::~SessionController() { engine.setTracks ({}); }

//==============================================================================
void SessionController::createNew (const juce::File& f)
{
    jassert (! isRecording());
    file = f;
    data = {};
    runtimes.clear();
    missingFiles.clear();
    recoveredTakes = 0;
    rebuildEngine();
    engine.locate (0);
    dirty = false;
    sendChangeMessage();
}

juce::Result SessionController::open (const juce::File& f)
{
    if (isRecording())
        return juce::Result::fail ("Stop recording first.");

    SessionData loaded;
    if (auto r = SessionData::load (f, loaded); r.failed())
        return r;

    data = std::move (loaded);
    file = f;
    runtimes.clear();
    recoveredTakes = 0;
    dirty = false;
    recoverTakes();
    rebuildEngine();
    engine.locate (0);
    sendChangeMessage();
    return juce::Result::ok();
}

juce::Result SessionController::save()
{
    auto r = data.save (file);
    if (r.wasOk())
        dirty = false;
    sendChangeMessage();
    return r;
}

juce::Result SessionController::saveCopyTo (const juce::File& newFile)
{
    if (isRecording())
        return juce::Result::fail ("Stop recording first.");

    if (newFile != file)
    {
        const auto target = newFile.getSiblingFile ("Audio");
        if (auto r = target.createDirectory(); r.failed())
            return r;

        for (auto& t : data.tracks)
            for (auto& c : t.clips)
            {
                const auto source = getAudioFolder().getChildFile (c.file);
                const auto dest = target.getChildFile (c.file);
                if (source != dest && source.existsAsFile() && ! dest.existsAsFile() && ! source.copyFileTo (dest))
                    return juce::Result::fail ("Can't copy " + c.file);
            }

        file = newFile;
        rebuildEngine();
    }

    return save();
}

void SessionController::recoverTakes()
{
    RecoveryJournal journal;
    if (! RecoveryJournal::load (getJournalFile(), journal))
        return;

    for (auto& jt : journal.takes)
    {
        auto* track = findTrack (jt.trackId);
        const auto audio = getAudioFolder().getChildFile (jt.file);
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (audio));

        if (track == nullptr || reader == nullptr || reader->lengthInSamples <= jt.latency)
            continue;

        const bool alreadyPlaced = std::any_of (track->clips.begin(), track->clips.end(),
                                                [&] (auto& c) { return c.file == jt.file; });
        if (alreadyPlaced)
            continue;

        track->clips.push_back ({ jt.file, jt.start, jt.latency, reader->lengthInSamples - jt.latency });
        if (data.sampleRate <= 0.0)
            data.sampleRate = journal.sampleRate;
        ++recoveredTakes;
    }

    // Keep the journal until the recovered clips are safely in the session file.
    if (recoveredTakes == 0 || data.save (file).wasOk())
        getJournalFile().deleteFile();
}

//==============================================================================
TrackData* SessionController::findTrack (const juce::String& id)
{
    for (auto& t : data.tracks)
        if (t.id == id)
            return &t;
    return nullptr;
}

const TrackData* SessionController::getTrack (const juce::String& id) const
{
    return const_cast<SessionController*> (this)->findTrack (id);
}

TrackRuntime* SessionController::getRuntime (const juce::String& id) const
{
    const auto it = runtimes.find (id);
    return it != runtimes.end() ? it->second.get() : nullptr;
}

juce::String SessionController::addTrack (const juce::String& name)
{
    TrackData t;
    t.id = juce::Uuid().toString();
    t.name = name.isNotEmpty() ? name : "Track " + juce::String (data.tracks.size() + 1);
    data.tracks.push_back (t);
    rebuildEngine();
    changed();
    return t.id;
}

void SessionController::removeTrack (const juce::String& id)
{
    if (isRecording())
        return;

    data.tracks.erase (std::remove_if (data.tracks.begin(), data.tracks.end(), [&] (auto& t) { return t.id == id; }),
                       data.tracks.end());
    rebuildEngine();
    changed();
}

void SessionController::editTrack (const juce::String& id, const std::function<void (TrackData&)>& edit)
{
    if (auto* t = findTrack (id))
    {
        edit (*t);
        applyParameters (*t);
        changed();
    }
}

void SessionController::removeClip (const juce::String& trackId, int index)
{
    auto* t = findTrack (trackId);
    if (t == nullptr || isRecording() || ! juce::isPositiveAndBelow (index, (int) t->clips.size()))
        return;

    t->clips.erase (t->clips.begin() + index);     // the audio file itself is kept
    rebuildEngine();

    if (engine.getState() == AudioEngine::State::playing)
        engine.play (engine.getPosition());        // drop audio that was already buffered

    changed();
}

void SessionController::setMasterDb (float db)
{
    data.masterDb = db;
    engine.masterGain.store (juce::Decibels::decibelsToGain (db, -80.0f));
    changed();
}

void SessionController::setRecordOffset (int samples)
{
    data.recordOffset = samples;
    engine.setRecordOffset (samples);
    changed();
}

void SessionController::setBitDepth (int bits)
{
    data.bitDepth = bits;
    changed();
}

void SessionController::changed()
{
    dirty = true;
    sendChangeMessage();
}

void SessionController::applyParameters (const TrackData& t)
{
    if (auto* r = getRuntime (t.id))
    {
        r->gain.store (juce::Decibels::decibelsToGain (t.gainDb, -80.0f));
        r->pan.store (t.pan);
        r->mute.store (t.mute);
        r->solo.store (t.solo);
        r->monitor.store (t.monitor);
        r->stereo.store (t.stereo);
        r->inputChannel.store (t.inputChannel);
    }
}

ClipSources SessionController::openClips (const TrackData& t, bool reportMissing)
{
    ClipSources sources;

    for (auto& c : t.clips)
    {
        const auto f = getAudioFolder().getChildFile (c.file);
        std::shared_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f));

        if (reader != nullptr)
            sources.push_back ({ reader, c.start, c.sourceOffset, c.length });
        else if (reportMissing)
            missingFiles.addIfNotAlreadyThere (c.file);
    }

    return sources;
}

void SessionController::rebuildEngine()
{
    // Stream buffers are sized in seconds, so rebuild them if the device rate changed.
    const auto rate = engine.getSampleRate() > 0.0 ? engine.getSampleRate() : 48000.0;
    if (! juce::approximatelyEqual (rate, runtimeRate) && ! isRecording())
    {
        runtimes.clear();
        runtimeRate = rate;
    }

    missingFiles.clear();
    std::map<juce::String, std::shared_ptr<TrackRuntime>> next;
    std::vector<AudioEngine::PlanEntry> entries;

    for (auto& t : data.tracks)
    {
        auto it = runtimes.find (t.id);
        auto runtime = it != runtimes.end() ? it->second : std::make_shared<TrackRuntime> (runtimeRate);
        next[t.id] = runtime;
        entries.push_back ({ runtime, getTake (t.id) });
    }

    runtimes.swap (next);

    for (auto& t : data.tracks)
    {
        applyParameters (t);
        runtimes[t.id]->playback.setClips (openClips (t, true));
    }

    engine.masterGain.store (juce::Decibels::decibelsToGain (data.masterDb, -80.0f));
    engine.setRecordOffset (data.recordOffset);
    engine.setTracks (std::move (entries));
}

//==============================================================================
juce::Result SessionController::checkSampleRate() const
{
    if (! engine.isDeviceRunning())
        return juce::Result::fail ("No audio device is running. Choose one in Audio Settings.");

    if (data.hasAudio() && ! juce::approximatelyEqual (data.sampleRate, engine.getSampleRate()))
        return juce::Result::fail ("This session is " + juce::String (data.sampleRate) + " Hz but the audio device is running at "
                                   + juce::String (engine.getSampleRate()) + " Hz. Change the device's sample rate in Audio Settings.");

    return juce::Result::ok();
}

juce::Result SessionController::play (juce::int64 position)
{
    if (isRecording())
        return juce::Result::fail ("Stop recording first.");

    if (auto r = checkSampleRate(); r.failed())
        return r;

    if (! juce::approximatelyEqual (runtimeRate, engine.getSampleRate()))
        rebuildEngine();

    return engine.play (position) ? juce::Result::ok() : juce::Result::fail ("The audio engine is not responding.");
}

juce::Result SessionController::record (juce::int64 position)
{
    if (isRecording() || engine.getState() != AudioEngine::State::stopped)
        return juce::Result::fail ("Stop the transport before recording.");

    if (auto r = checkSampleRate(); r.failed())
        return r;

    if (std::none_of (data.tracks.begin(), data.tracks.end(), [] (auto& t) { return t.arm; }))
        return juce::Result::fail ("Arm at least one track (press its R button) before recording.");

    if (! data.hasAudio())
        data.sampleRate = engine.getSampleRate();

    const auto latency = engine.getRecordLatency();
    const auto stamp = juce::Time::getCurrentTime().formatted ("%Y%m%d-%H%M%S");
    RecoveryJournal journal;
    journal.sampleRate = data.sampleRate;
    std::vector<ActiveTake> newTakes;

    const auto abandon = [&] (const juce::String& message)
    {
        for (auto& t : newTakes)
        {
            const auto f = t.take->getFile();
            t.take.reset();
            f.deleteFile();
        }
        return juce::Result::fail (message);
    };

    for (auto& t : data.tracks)
    {
        if (! t.arm)
            continue;

        auto base = juce::File::createLegalFileName (t.name).trim();
        if (base.isEmpty())
            base = "Track";

        const auto f = getAudioFolder().getChildFile (base + " " + stamp + ".wav").getNonexistentSibling();
        juce::String error;
        auto take = RecordingTake::create (f, data.sampleRate, t.stereo ? 2 : 1, data.bitDepth, error);

        if (take == nullptr)
            return abandon (error);

        journal.takes.push_back ({ t.id, f.getFileName(), position, latency });
        newTakes.push_back ({ t.id, std::move (take), latency });
    }

    if (auto r = data.save (file); r.failed())
        return abandon (r.getErrorMessage());
    if (auto r = journal.save (getJournalFile()); r.failed())
        return abandon (r.getErrorMessage());

    takes = std::move (newTakes);
    rebuildEngine();

    if (! engine.play (position, true))
    {
        for (auto& t : takes)
            t.take->finish();       // no callback is running, so this thread may do it
        return juce::Result::fail ("The audio device stopped.");
    }

    sendChangeMessage();
    return juce::Result::ok();
}

void SessionController::stop() { engine.stop(); }

std::shared_ptr<RecordingTake> SessionController::getTake (const juce::String& id) const
{
    for (auto& t : takes)
        if (t.trackId == id)
            return t.take;
    return {};
}

bool SessionController::poll()
{
    if (takes.empty())
        return false;

    // A full disk can't be fixed by carrying on; stop and keep what was written.
    if (std::any_of (takes.begin(), takes.end(), [] (auto& t) { return t.take->hasWriteFailed(); }))
        engine.stop();

    if (! std::all_of (takes.begin(), takes.end(), [] (auto& t) { return t.take->isClosed(); }))
        return false;

    juce::int64 lost = 0;
    bool failed = false;

    for (auto& t : takes)
    {
        lost += t.take->getLostFrames();
        failed = failed || t.take->hasWriteFailed();
        const auto length = t.take->getFramesWritten() - t.latency;

        if (auto* track = findTrack (t.trackId); track != nullptr && length > 0)
            track->clips.push_back ({ t.take->getFile().getFileName(), t.take->getStartPosition(), t.latency, length });
        else
            t.take->getFile().deleteFile();         // stopped before any audio arrived
    }

    if (failed)
        warning = "Recording stopped because the disk couldn't be written. Audio up to that point was kept.";
    else if (lost > 0)
        warning = "The disk couldn't keep up: " + juce::String (lost) + " samples were replaced with silence.";

    takes.clear();
    rebuildEngine();

    if (data.save (file).wasOk())
    {
        getJournalFile().deleteFile();
        dirty = false;
    }
    else
    {
        dirty = true;
    }

    sendChangeMessage();
    return true;
}

SessionController::ExportJob SessionController::makeExportJob (const juce::File& dest, int bitDepth)
{
    const bool anySolo = std::any_of (data.tracks.begin(), data.tracks.end(), [] (auto& t) { return t.solo; });
    auto tracks = std::make_shared<std::vector<OfflineTrack>>();

    for (auto& t : data.tracks)
        if (! t.mute && (! anySolo || t.solo))
            tracks->push_back ({ openClips (t, false), juce::Decibels::decibelsToGain (t.gainDb, -80.0f), t.pan, t.stereo });

    return [tracks, dest, bitDepth, length = data.getLength(), rate = data.sampleRate,
            master = juce::Decibels::decibelsToGain (data.masterDb, -80.0f)] (const std::function<bool (double)>& progress)
    {
        return renderMixToWav (*tracks, master, length, rate, bitDepth, dest, progress);
    };
}
} // namespace sf
