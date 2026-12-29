#include "SessionController.h"

namespace sf
{
SessionController::SessionController (AudioEngine& e, PluginHost* h) : engine (e), host (h)
{
    formats.registerBasicFormats();
}

SessionController::~SessionController()
{
    engine.setTracks ({});
    retireAllPlugins();

    // Plugins must be deleted here, so give the engine a moment to release them.
    for (int i = 0; i < 500 && ! retiredPlugins.empty(); ++i)
    {
        poll();
        if (! retiredPlugins.empty())
            juce::Thread::sleep (2);
    }
}

//==============================================================================
void SessionController::createNew (const juce::File& f)
{
    jassert (! isRecording());
    file = f;
    data = {};
    retireAllPlugins();
    pluginProblems.clear();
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
    retireAllPlugins();
    runtimes.clear();
    recoveredTakes = 0;
    dirty = false;
    recoverTakes();
    loadPlugins();
    rebuildEngine();
    engine.locate (0);
    sendChangeMessage();
    return juce::Result::ok();
}

juce::Result SessionController::save()
{
    capturePluginStates();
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

    if (const auto it = plugins.find (id); it != plugins.end())
    {
        for (auto& p : it->second)
            retire (std::move (p));
        plugins.erase (it);
    }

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

        std::shared_ptr<InsertChain> chain;
        if (const auto p = plugins.find (t.id); p != plugins.end())
        {
            chain = std::make_shared<InsertChain>();
            for (auto& slot : p->second)
                if (slot != nullptr)
                    chain->slots.push_back (slot);
        }
        entries.push_back ({ runtime, getTake (t.id), chain });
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
std::shared_ptr<PluginSlot> SessionController::instantiate (const InsertData& i, double rate, juce::String& error)
{
    juce::PluginDescription description;
    const auto xml = juce::parseXML (i.plugin);
    if (host == nullptr || xml == nullptr || ! description.loadFromXml (*xml))
    {
        error = i.name + " couldn't be loaded.";
        return {};
    }

    auto slot = host->load (description, rate, error);
    if (slot != nullptr)
    {
        juce::MemoryOutputStream state;
        if (i.state.isNotEmpty() && juce::Base64::convertFromBase64 (state, i.state))
            slot->getPlugin().setStateInformation (state.getData(), (int) state.getDataSize());

        slot->bypassed.store (i.bypassed);
        slot->prepare (rate);                    // settles latency and bypass after the state change
        slot->takeEdited();
    }
    return slot;
}

void SessionController::loadPlugins()
{
    pluginProblems.clear();
    const auto rate = engine.getSampleRate() > 0.0 ? engine.getSampleRate() : 48000.0;

    for (auto& t : data.tracks)
        for (auto& i : t.inserts)
        {
            juce::String error;
            auto slot = instantiate (i, rate, error);
            if (slot != nullptr)
                slot->getPlugin().setPlayHead (&engine.getPlayHead());
            else
                pluginProblems.add (error);
            plugins[t.id].push_back (std::move (slot));
        }
}

void SessionController::capturePluginStates()
{
    for (auto& t : data.tracks)
    {
        const auto it = plugins.find (t.id);
        for (size_t i = 0; it != plugins.end() && i < t.inserts.size(); ++i)
            if (auto& slot = it->second[i])
            {
                juce::MemoryBlock state;
                slot->getPlugin().getStateInformation (state);
                t.inserts[i].state = juce::Base64::toBase64 (state.getData(), state.getSize());
            }
    }
}

void SessionController::retire (std::shared_ptr<PluginSlot> p)
{
    if (p != nullptr)
        retiredPlugins.push_back (std::move (p));
}

void SessionController::retireAllPlugins()
{
    for (auto& [id, slots] : plugins)
        for (auto& p : slots)
            retire (std::move (p));
    plugins.clear();
}

void SessionController::insertsChanged()
{
    rebuildEngine();
    if (engine.getState() == AudioEngine::State::playing)
        engine.play (engine.getPosition());        // line the tracks up again for the new latency
    changed();
}

std::shared_ptr<PluginSlot> SessionController::getSlot (const juce::String& id, int index) const
{
    const auto it = plugins.find (id);
    return it != plugins.end() && juce::isPositiveAndBelow (index, (int) it->second.size()) ? it->second[(size_t) index] : nullptr;
}

juce::Result SessionController::addPlugin (const juce::String& id, const juce::PluginDescription& d)
{
    auto* t = findTrack (id);
    if (t == nullptr || isRecording())
        return juce::Result::fail ("Stop recording first.");
    if ((int) t->inserts.size() >= maxInserts)
        return juce::Result::fail ("This track already has " + juce::String (maxInserts) + " plugins.");

    InsertData i { d.name, d.createXml()->toString (juce::XmlElement::TextFormat().singleLine()), {}, false };
    juce::String error;
    auto slot = instantiate (i, engine.getSampleRate() > 0.0 ? engine.getSampleRate() : 48000.0, error);
    if (slot == nullptr)
        return juce::Result::fail (error);

    slot->getPlugin().setPlayHead (&engine.getPlayHead());
    t->inserts.push_back (std::move (i));
    plugins[id].push_back (std::move (slot));
    insertsChanged();
    return juce::Result::ok();
}

void SessionController::removePlugin (const juce::String& id, int index)
{
    auto* t = findTrack (id);
    if (t == nullptr || isRecording() || ! juce::isPositiveAndBelow (index, (int) t->inserts.size()))
        return;

    auto& slots = plugins[id];
    retire (std::move (slots[(size_t) index]));
    slots.erase (slots.begin() + index);
    t->inserts.erase (t->inserts.begin() + index);
    insertsChanged();
}

void SessionController::movePlugin (const juce::String& id, int from, int to)
{
    auto* t = findTrack (id);
    if (t == nullptr || isRecording() || from == to || ! juce::isPositiveAndBelow (from, (int) t->inserts.size())
        || ! juce::isPositiveAndBelow (to, (int) t->inserts.size()))
        return;

    const auto move = [&] (auto& v)
    {
        auto item = std::move (v[(size_t) from]);
        v.erase (v.begin() + from);
        v.insert (v.begin() + to, std::move (item));
    };
    move (t->inserts);
    move (plugins[id]);
    insertsChanged();
}

void SessionController::setPluginBypassed (const juce::String& id, int index, bool b)
{
    auto* t = findTrack (id);
    if (t == nullptr || ! juce::isPositiveAndBelow (index, (int) t->inserts.size()))
        return;

    t->inserts[(size_t) index].bypassed = b;
    if (const auto slot = getSlot (id, index))
        slot->bypassed.store (b);
    changed();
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

    capturePluginStates();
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
    // Once ours is the last reference, nobody else can pick it up again.
    retiredPlugins.erase (std::remove_if (retiredPlugins.begin(), retiredPlugins.end(), [] (auto& p) { return p.use_count() == 1; }),
                          retiredPlugins.end());

    bool edited = false, latencyChanged = false;
    for (auto& [id, slots] : plugins)
        for (auto& p : slots)
            if (p != nullptr)
            {
                edited = p->takeEdited() || edited;
                if (takes.empty())                       // never shift timing during a recording
                    latencyChanged = p->refreshLatency() || latencyChanged;
            }

    if (latencyChanged)
        insertsChanged();
    else if (edited && ! dirty)
        changed();

    if (takes.empty())
        return latencyChanged;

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
    capturePluginStates();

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

    capturePluginStates();
    juce::String problem;

    for (auto& t : data.tracks)
    {
        if (t.mute || (anySolo && ! t.solo))
            continue;

        // The export gets its own copy of every plugin, so playback can carry on undisturbed.
        InsertChain chain;
        for (size_t i = 0; i < t.inserts.size(); ++i)
            if (getSlot (t.id, (int) i) != nullptr)
            {
                juce::String error;
                if (auto slot = instantiate (t.inserts[i], data.sampleRate, error))
                    chain.slots.push_back (std::move (slot));
                else
                    problem = error;
            }

        tracks->push_back ({ openClips (t, false), juce::Decibels::decibelsToGain (t.gainDb, -80.0f), t.pan, t.stereo, std::move (chain) });
    }

    if (problem.isNotEmpty())
        return [problem] (const std::function<bool (double)>&) { return juce::Result::fail ("The export needs a second copy of each plugin. " + problem); };

    return [tracks, dest, bitDepth, length = data.getLength(), rate = data.sampleRate,
            master = juce::Decibels::decibelsToGain (data.masterDb, -80.0f)] (const std::function<bool (double)>& progress)
    {
        return renderMixToWav (*tracks, master, length, rate, bitDepth, dest, progress);
    };
}
} // namespace sf
