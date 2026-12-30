#include "SessionController.h"
#include "../Instruments/BuiltInInstruments.h"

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
    readers.clear();
    undoSteps.clear();
    redoSteps.clear();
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
    readers.clear();
    undoSteps.clear();
    redoSteps.clear();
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
        readers.clear();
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

        ClipData c;
        c.file = jt.file;
        c.start = jt.start;
        c.sourceOffset = jt.latency;
        c.length = reader->lengthInSamples - jt.latency;
        c.fileLength = reader->lengthInSamples;
        track->clips.push_back (std::move (c));
        if (data.sampleRate <= 0.0)
            data.sampleRate = journal.sampleRate;
        ++recoveredTakes;
    }

    data.assignIds();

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
    pushUndo ("Add Track", {});
    TrackData t;
    t.id = juce::Uuid().toString();
    t.name = name.isNotEmpty() ? name : "Track " + juce::String (data.tracks.size() + 1);
    data.tracks.push_back (t);
    rebuildEngine();
    changed();
    return t.id;
}

juce::Result SessionController::addInstrumentTrack (const juce::PluginDescription& d, juce::String& newId)
{
    if (isRecording())
        return juce::Result::fail ("Stop recording first.");

    InsertData i { d.name, d.createXml()->toString (juce::XmlElement::TextFormat().singleLine()), {}, false, juce::Uuid().toString() };
    juce::String error;
    auto slot = instantiate (i, engine.getSampleRate() > 0.0 ? engine.getSampleRate() : 48000.0, error);
    if (slot == nullptr)
        return juce::Result::fail (error);

    pushUndo ("Add " + d.name, {});
    captureState (i, slot);
    TrackData t;
    t.id = newId = juce::Uuid().toString();
    t.name = d.name;
    t.isInstrument = t.stereo = t.arm = true;
    t.instrument = std::move (i);
    data.tracks.push_back (std::move (t));
    slot->getPlugin().setPlayHead (&engine.getPlayHead());
    instruments[newId] = std::move (slot);
    insertsChanged();
    return juce::Result::ok();
}

juce::Result SessionController::setInstrument (const juce::String& id, const juce::PluginDescription& d)
{
    auto* t = findTrack (id);
    if (t == nullptr || ! t->isInstrument || isRecording())
        return juce::Result::fail ("Stop recording first.");

    InsertData i { d.name, d.createXml()->toString (juce::XmlElement::TextFormat().singleLine()), {}, false, juce::Uuid().toString() };
    juce::String error;
    auto slot = instantiate (i, engine.getSampleRate() > 0.0 ? engine.getSampleRate() : 48000.0, error);
    if (slot == nullptr)
        return juce::Result::fail (error);

    captureState (t->instrument, instruments[id]);
    pushUndo ("Change Instrument", {});
    retire (std::move (instruments[id]));
    slot->getPlugin().setPlayHead (&engine.getPlayHead());
    instruments[id] = std::move (slot);
    t->instrument = std::move (i);
    insertsChanged();
    return juce::Result::ok();
}

std::shared_ptr<PluginSlot> SessionController::getInstrument (const juce::String& id) const
{
    const auto it = instruments.find (id);
    return it != instruments.end() ? it->second : nullptr;
}

void SessionController::removeTrack (const juce::String& id)
{
    if (isRecording() || findTrack (id) == nullptr)
        return;

    capturePluginStates();                 // so undo brings the plugins back as they were
    pushUndo ("Remove Track", {});

    if (const auto it = plugins.find (id); it != plugins.end())
    {
        for (auto& p : it->second)
            retire (std::move (p));
        plugins.erase (it);
    }
    if (const auto it = instruments.find (id); it != instruments.end())
    {
        retire (std::move (it->second));
        instruments.erase (it);
    }

    data.tracks.erase (std::remove_if (data.tracks.begin(), data.tracks.end(), [&] (auto& t) { return t.id == id; }),
                       data.tracks.end());
    rebuildEngine();
    changed();
}

void SessionController::editTrack (const juce::String& id, const std::function<void (TrackData&)>& change, const juce::String& undoName)
{
    if (auto* t = findTrack (id))
    {
        if (undoName.isNotEmpty())
            pushUndo (undoName, undoName + id);
        change (*t);
        applyParameters (*t);
        changed();
    }
}

//==============================================================================
void SessionController::pushUndo (const juce::String& name, const juce::String& mergeKey)
{
    const auto now = juce::Time::getMillisecondCounter();
    if (mergeKey.isNotEmpty() && ! undoSteps.empty() && redoSteps.empty() && undoSteps.back().mergeKey == mergeKey && now - undoSteps.back().time < 1000)
    {
        undoSteps.back().time = now;
        return;
    }

    undoSteps.push_back ({ name, mergeKey, data, now });
    if (undoSteps.size() > 200)
        undoSteps.erase (undoSteps.begin());
    redoSteps.clear();
}

bool SessionController::edit (const juce::String& name, const std::function<void (SessionData&)>& change, const juce::String& mergeKey)
{
    if (isRecording())
        return false;

    pushUndo (name, mergeKey);
    change (data);
    data.assignIds();
    rebuildEngine();
    relocateIfPlaying();
    changed();
    return true;
}

void SessionController::undo()
{
    if (undoSteps.empty() || isRecording())
        return;
    capturePluginStates();
    auto step = std::move (undoSteps.back());
    undoSteps.pop_back();
    redoSteps.push_back ({ step.name, {}, data, 0 });
    restore (std::move (step.before));
}

void SessionController::redo()
{
    if (redoSteps.empty() || isRecording())
        return;
    capturePluginStates();
    auto step = std::move (redoSteps.back());
    redoSteps.pop_back();
    undoSteps.push_back ({ step.name, {}, data, 0 });
    restore (std::move (step.before));
}

void SessionController::restore (SessionData target)
{
    // Plugins that are still here keep running with their current settings; others are loaded again.
    std::map<juce::String, std::pair<std::shared_ptr<PluginSlot>, juce::String>> alive;
    for (auto& t : data.tracks)
    {
        for (size_t i = 0; i < t.inserts.size(); ++i)
            if (auto slot = getSlot (t.id, (int) i))
                alive[t.inserts[i].id] = { std::move (slot), t.inserts[i].state };
        if (auto slot = getInstrument (t.id))
            alive[t.instrument.id] = { std::move (slot), t.instrument.state };
    }

    const auto rate = engine.getSampleRate() > 0.0 ? engine.getSampleRate() : 48000.0;
    const auto bring = [&] (InsertData& i) -> std::shared_ptr<PluginSlot>
    {
        if (const auto it = alive.find (i.id); it != alive.end())
        {
            auto slot = std::move (it->second.first);
            i.state = it->second.second;
            slot->bypassed.store (i.bypassed);
            alive.erase (it);
            return slot;
        }
        juce::String error;
        auto slot = instantiate (i, rate, error);
        if (slot != nullptr)
            slot->getPlugin().setPlayHead (&engine.getPlayHead());
        return slot;
    };

    std::map<juce::String, Slots> nextPlugins;
    std::map<juce::String, std::shared_ptr<PluginSlot>> nextInstruments;
    for (auto& t : target.tracks)
    {
        // How tracks are being listened to isn't part of history.
        if (const auto* now = findTrack (t.id))
        {
            t.arm = now->arm;
            t.monitor = now->monitor;
            t.mute = now->mute;
            t.solo = now->solo;
        }
        for (auto& i : t.inserts)
            nextPlugins[t.id].push_back (bring (i));
        if (t.isInstrument)
            nextInstruments[t.id] = bring (t.instrument);
    }

    for (auto& [id, left] : alive)
        retire (std::move (left.first));
    plugins = std::move (nextPlugins);
    instruments = std::move (nextInstruments);

    target.metronome = data.metronome;
    target.countInBars = data.countInBars;
    target.snap = data.snap;
    target.loopOn = data.loopOn;
    data = std::move (target);
    rebuildEngine();
    relocateIfPlaying();
    changed();
}

void SessionController::relocateIfPlaying()
{
    if (engine.getState() == AudioEngine::State::playing && ! isRecording())
        engine.play (engine.getPosition());        // drop what was already buffered
}

TimeGrid SessionController::getGrid() const
{
    const double rate = data.sampleRate > 0.0 ? data.sampleRate : engine.getSampleRate() > 0.0 ? engine.getSampleRate() : 48000.0;
    return { data.tempo, rate, data.snap };
}

void SessionController::setPreviewTrack (const juce::String& id)
{
    previewTrack = id;
    for (auto& t : data.tracks)
        applyParameters (t);
}

void SessionController::setMetronome (bool on)
{
    data.metronome = on;
    engine.metronome.store (on);
    changed();
}

void SessionController::setCountIn (int bars) { data.countInBars = bars; changed(); }
void SessionController::setSnap (double d)    { data.snap = d; changed(); }

void SessionController::setLoop (bool on, Loop l)
{
    data.loopOn = on && l.isActive();
    data.loop = l;
    engine.setLoop (data.loopOn ? l : Loop());
    relocateIfPlaying();
    changed();
}

void SessionController::addImportedAudio (const std::vector<ImportedAudio>& files, const juce::String& trackId, juce::int64 position)
{
    if (files.empty() || isRecording())
        return;

    if (! data.hasAudio() && data.sampleRate <= 0.0)
        data.sampleRate = getGrid().rate;

    edit ("Import Audio", [&] (SessionData& d)
    {
        auto at = position;
        for (auto& f : files)
        {
            TrackData* track = nullptr;
            for (auto& t : d.tracks)
                if (t.id == trackId && ! t.isInstrument)
                    track = &t;

            const auto name = juce::File::createFileWithoutCheckingPath (f.file).getFileNameWithoutExtension();
            if (track == nullptr)
            {
                TrackData t;
                t.id = juce::Uuid().toString();
                t.name = name;
                t.stereo = f.channels > 1;
                d.tracks.push_back (std::move (t));
                track = &d.tracks.back();
                at = position;
            }
            ClipData c;
            c.file = f.file;
            c.start = at;
            c.length = c.fileLength = f.length;
            at += f.length;                       // several files on one track follow each other
            track->clips.push_back (std::move (c));
        }
    });
}

juce::Result SessionController::importMidiFile (const juce::File& f, juce::int64 position)
{
    juce::FileInputStream stream (f);
    juce::MidiFile midi;
    if (! stream.openedOk() || ! midi.readFrom (stream) || midi.getTimeFormat() <= 0)
        return juce::Result::fail (f.getFileName() + " isn't a MIDI file 581 can read.");

    const double ticks = midi.getTimeFormat();
    const auto synth = getBuiltInInstruments();
    int added = 0;

    for (int t = 0; t < midi.getNumTracks(); ++t)
    {
        juce::MidiMessageSequence sequence (*midi.getTrack (t));
        sequence.updateMatchedPairs();
        ClipData clip;
        double end = 0.0;
        bool drums = false;
        juce::String name;
        for (auto* e : sequence)
        {
            const auto& m = e->message;
            if (m.isTrackNameEvent())
                name = m.getTextFromTextMetaEvent().trim();
            if (! m.isNoteOn())
                continue;
            drums = drums || m.getChannel() == 10;
            const double start = m.getTimeStamp() / ticks;
            const double length = e->noteOffObject != nullptr ? (e->noteOffObject->message.getTimeStamp() - m.getTimeStamp()) / ticks : 0.25;
            clip.notes.push_back ({ start, juce::jmax (0.02, length), m.getNoteNumber(), (int) m.getVelocity() });
            end = juce::jmax (end, start + length);
        }
        if (clip.notes.empty())
            continue;

        juce::String id;
        if (auto r = addInstrumentTrack (synth[drums ? 2 : 0], id); r.failed())
            return r;

        const auto grid = getGrid();
        const double bar = data.tempo.beats * 4.0 / data.tempo.unit;
        clip.start = position;
        clip.name = name.isNotEmpty() ? name : f.getFileNameWithoutExtension();
        clip.length = (juce::int64) std::llround (std::ceil (end / bar - 1.0e-6) * bar * data.tempo.samplesPerQuarter (grid.rate));
        if (data.sampleRate <= 0.0)
            data.sampleRate = grid.rate;
        undoSteps.back().name = "Import MIDI";
        auto* track = findTrack (id);
        track->name = clip.name;
        track->arm = false;
        track->clips.push_back (std::move (clip));
        data.assignIds();
        rebuildEngine();
        ++added;
    }
    changed();
    return added > 0 ? juce::Result::ok() : juce::Result::fail (f.getFileName() + " has no notes in it.");
}

juce::Result SessionController::exportMidiFile (const ClipData& c, Tempo tempo, const juce::File& f)
{
    juce::MidiMessageSequence s;
    s.addEvent (juce::MidiMessage::tempoMetaEvent ((int) std::lround (60000000.0 / tempo.bpm)));
    s.addEvent (juce::MidiMessage::timeSignatureMetaEvent (tempo.beats, tempo.unit));
    for (auto& n : c.notes)
    {
        s.addEvent (juce::MidiMessage::noteOn (1, n.key, (juce::uint8) n.velocity).withTimeStamp (n.start * 960.0));
        s.addEvent (juce::MidiMessage::noteOff (1, n.key).withTimeStamp ((n.start + n.length) * 960.0));
    }
    s.updateMatchedPairs();
    juce::MidiFile file;
    file.setTicksPerQuarterNote (960);
    file.addTrack (s);
    juce::TemporaryFile temp (f);
    {
        juce::FileOutputStream out (temp.getFile());
        if (! out.openedOk() || ! file.writeTo (out))
            return juce::Result::fail ("Can't write " + f.getFullPathName());
    }
    return temp.overwriteTargetFileWithTemporary() ? juce::Result::ok() : juce::Result::fail ("Can't write " + f.getFullPathName());
}

void SessionController::setMasterDb (float db)
{
    pushUndo ("Master Level", "master");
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
        r->monitor.store (t.monitor && ! t.isInstrument);
        r->playsKeys.store (t.isInstrument && (t.arm || t.monitor || t.id == previewTrack));
        r->stereo.store (t.stereo);
        r->inputChannel.store (t.inputChannel);
    }
}

std::shared_ptr<juce::AudioFormatReader> SessionController::openReader (const juce::String& name)
{
    auto& r = readers[name];
    if (r == nullptr)
        r.reset (formats.createReaderFor (getAudioFolder().getChildFile (name)));
    return r;
}

ClipSources SessionController::openClips (const TrackData& t, bool forPlayback)
{
    ClipSources sources;

    for (auto& c : t.clips)
    {
        if (c.isMidi())
            continue;

        // An export runs beside playback, so it needs readers of its own.
        std::shared_ptr<juce::AudioFormatReader> reader (forPlayback ? openReader (c.file)
                                                                      : std::shared_ptr<juce::AudioFormatReader> (formats.createReaderFor (getAudioFolder().getChildFile (c.file))));
        if (reader != nullptr)
            sources.push_back ({ reader, c.start, c.sourceOffset, c.length, juce::Decibels::decibelsToGain (c.gainDb, -100.0f), c.fadeIn, c.fadeOut, c.reversed });
        else if (forPlayback)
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
        entries.push_back ({ runtime, getTake (t.id), chain, getInstrument (t.id), t.isInstrument ? MidiSequence::build (t, data.tempo, runtimeRate) : nullptr });
    }

    runtimes.swap (next);

    for (auto& t : data.tracks)
    {
        applyParameters (t);
        for (auto& c : t.clips)                    // sessions from the first version don't record this
            if (! c.isMidi() && c.fileLength <= 0)
                if (const auto r = openReader (c.file))
                    c.fileLength = r->lengthInSamples;
        runtimes[t.id]->playback.setClips (openClips (t, true));
    }

    engine.setTempo (data.tempo);
    engine.setLoop (data.loopOn ? data.loop : Loop());
    engine.metronome.store (data.metronome);

    engine.masterGain.store (juce::Decibels::decibelsToGain (data.masterDb, -80.0f));
    engine.setRecordOffset (data.recordOffset);
    engine.setTracks (std::move (entries), midiTake);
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

    for (auto& t : data.tracks)
        if (t.isInstrument)
        {
            juce::String error;
            auto slot = instantiate (t.instrument, rate, error);
            if (slot != nullptr)
                slot->getPlugin().setPlayHead (&engine.getPlayHead());
            else
                pluginProblems.add (error);
            instruments[t.id] = std::move (slot);
        }
}

void SessionController::captureState (InsertData& i, const std::shared_ptr<PluginSlot>& slot)
{
    if (slot != nullptr)
    {
        juce::MemoryBlock state;
        slot->getPlugin().getStateInformation (state);
        i.state = juce::Base64::toBase64 (state.getData(), state.getSize());
    }
}

void SessionController::capturePluginStates()
{
    for (auto& t : data.tracks)
    {
        const auto it = plugins.find (t.id);
        for (size_t i = 0; it != plugins.end() && i < t.inserts.size(); ++i)
            captureState (t.inserts[i], it->second[i]);
        if (t.isInstrument)
            captureState (t.instrument, getInstrument (t.id));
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
    for (auto& [id, p] : instruments)
        retire (std::move (p));
    instruments.clear();
}

void SessionController::insertsChanged()
{
    rebuildEngine();
    relocateIfPlaying();                           // line the tracks up again for the new latency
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

    InsertData i { d.name, d.createXml()->toString (juce::XmlElement::TextFormat().singleLine()), {}, false, juce::Uuid().toString() };
    juce::String error;
    auto slot = instantiate (i, engine.getSampleRate() > 0.0 ? engine.getSampleRate() : 48000.0, error);
    if (slot == nullptr)
        return juce::Result::fail (error);

    pushUndo ("Add " + d.name, {});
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
    captureState (t->inserts[(size_t) index], slots[(size_t) index]);
    pushUndo ("Remove " + t->inserts[(size_t) index].name, {});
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

    pushUndo ("Move Plugin", {});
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

    pushUndo ("Bypass", {});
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

    bool recordsMidi = false;
    for (auto& t : data.tracks)
    {
        recordsMidi = recordsMidi || (t.arm && t.isInstrument);
        if (! t.arm || t.isInstrument)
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
    if (recordsMidi)
        midiTake = std::make_shared<MidiTake>();
    midiTakeStart = position;
    rebuildEngine();

    const int countIn = (int) std::llround (data.countInBars * data.tempo.samplesPerBar (data.sampleRate));
    if (! engine.play (position, true, countIn))
    {
        for (auto& t : takes)
            t.take->finish();       // no callback is running, so this thread may do it
        if (midiTake != nullptr)
            midiTake->finish (position);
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
                if (! isRecording())                     // never shift timing during a recording
                    latencyChanged = p->refreshLatency() || latencyChanged;
            }

    for (auto& [id, p] : instruments)
        if (p != nullptr)
        {
            edited = p->takeEdited() || edited;
            if (! isRecording())
                latencyChanged = p->refreshLatency() || latencyChanged;
        }

    if (latencyChanged)
        insertsChanged();
    else if (edited && ! dirty)
        changed();

    if (! isRecording())
        return latencyChanged;

    // A full disk can't be fixed by carrying on; stop and keep what was written.
    if (std::any_of (takes.begin(), takes.end(), [] (auto& t) { return t.take->hasWriteFailed(); }))
        engine.stop();

    if (! std::all_of (takes.begin(), takes.end(), [] (auto& t) { return t.take->isClosed(); })
        || (midiTake != nullptr && ! midiTake->isClosed()))
        return false;

    pushUndo ("Record", {});

    juce::int64 lost = 0;
    bool failed = false;

    for (auto& t : takes)
    {
        lost += t.take->getLostFrames();
        failed = failed || t.take->hasWriteFailed();
        const auto length = t.take->getFramesWritten() - t.latency;

        if (auto* track = findTrack (t.trackId); track != nullptr && length > 0)
        {
            ClipData c;
            c.file = t.take->getFile().getFileName();
            c.start = t.take->getStartPosition();
            c.sourceOffset = t.latency;
            c.length = length;
            c.fileLength = t.take->getFramesWritten();
            // A take over older audio gets a 5 ms crossfade at each end instead of a click.
            const auto edge = juce::jmin (length / 2, (juce::int64) (data.sampleRate * 0.005));
            for (auto& old : track->clips)
            {
                if (old.start < c.start && old.getEnd() > c.start)        c.fadeIn = edge;
                if (old.start < c.getEnd() && old.getEnd() > c.getEnd())  c.fadeOut = edge;
            }
            track->clips.push_back (std::move (c));
        }
        else
            t.take->getFile().deleteFile();         // stopped before any audio arrived
    }

    if (failed)
        warning = "Recording stopped because the disk couldn't be written. Audio up to that point was kept.";
    else if (lost > 0)
        warning = "The disk couldn't keep up: " + juce::String (lost) + " samples were replaced with silence.";

    if (midiTake != nullptr)
    {
        const auto notes = midiTake->toNotes (midiTakeStart, data.tempo.samplesPerQuarter (data.sampleRate));
        if (! notes.empty())
        {
            const double bar = data.tempo.samplesPerBar (data.sampleRate);
            for (auto& t : data.tracks)
                if (t.isInstrument && t.arm)
                {
                    ClipData c;
                    c.start = midiTakeStart;
                    // End on a bar line, which is what you want to repeat or edit.
                    c.length = (juce::int64) std::llround (std::ceil ((double) midiTake->getEnd() / bar) * bar) - midiTakeStart;
                    c.name = t.name;
                    c.notes = notes;
                    t.clips.push_back (std::move (c));
                }
        }
        midiTake.reset();
    }

    takes.clear();
    data.assignIds();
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

        tracks->push_back ({ openClips (t, false), juce::Decibels::decibelsToGain (t.gainDb, -80.0f), t.pan, t.stereo, std::move (chain), nullptr, nullptr });
        if (t.isInstrument && getInstrument (t.id) != nullptr)
        {
            juce::String error;
            tracks->back().instrument = instantiate (t.instrument, data.sampleRate, error);
            tracks->back().midi = MidiSequence::build (t, data.tempo, data.sampleRate);
            if (tracks->back().instrument == nullptr)
                problem = error;
        }
    }

    if (problem.isNotEmpty())
        return [problem] (const std::function<bool (double)>&) { return juce::Result::fail ("The export needs a second copy of each plugin. " + problem); };

    return [tracks, dest, bitDepth, length = data.getLength(), rate = data.sampleRate, tempo = data.tempo,
            master = juce::Decibels::decibelsToGain (data.masterDb, -80.0f)] (const std::function<bool (double)>& progress)
    {
        return renderMixToWav (*tracks, tempo, master, length, rate, bitDepth, dest, progress);
    };
}
} // namespace sf
