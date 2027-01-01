#include "SessionController.h"
#include "../Themes/Theme.h"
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
    dirty = changedSinceAutosave = false;
    sendChangeMessage();
}

juce::Result SessionController::open (const juce::File& f) { return openFrom (f, f); }

juce::Result SessionController::openFrom (const juce::File& source, const juce::File& f)
{
    if (isRecording())
        return juce::Result::fail ("Stop recording first.");

    SessionData loaded;
    if (auto r = SessionData::load (source, loaded); r.failed())
        return r;

    data = std::move (loaded);
    file = f;
    readers.clear();
    undoSteps.clear();
    redoSteps.clear();
    retireAllPlugins();
    runtimes.clear();
    recoveredTakes = 0;
    dirty = changedSinceAutosave = false;
    recoverTakes();
    loadPlugins();
    rebuildEngine();
    engine.locate (0);
    sendChangeMessage();
    return juce::Result::ok();
}

//==============================================================================
juce::File SessionController::nameBackup (const juce::File& f, juce::Time time)
{
    return f.getSiblingFile ("Backups").getChildFile (f.getFileNameWithoutExtension() + " " + time.formatted ("%Y-%m-%d %H.%M.%S") + ".sforge");
}

std::vector<juce::File> SessionController::findBackups (const juce::File& f)
{
    const auto start = f.getFileNameWithoutExtension() + " ";
    std::vector<juce::File> found;
    for (auto& b : f.getSiblingFile ("Backups").findChildFiles (juce::File::findFiles, false, "*.sforge"))
        if (const auto name = b.getFileNameWithoutExtension(); name.startsWith (start) && name.length() == start.length() + 19)      // not "Song 2" for "Song"
            found.push_back (b);
    std::sort (found.begin(), found.end(), [] (auto& a, auto& b) { return a.getFileName() > b.getFileName(); });
    return found;
}

std::vector<juce::File> SessionController::getBackups() const { return findBackups (file); }

juce::Result SessionController::writeSession()
{
    if (file.existsAsFile())
    {
        auto backups = findBackups (file);
        // The version being replaced is dated by when it was saved.
        if (const auto target = nameBackup (file, file.getLastModificationTime());
            backups.empty() || target.getFileName() > nameBackup (file, juce::Time (backups.front().getLastModificationTime()) + juce::RelativeTime::minutes (5)).getFileName())
        {
            if (! target.existsAsFile() && target.getParentDirectory().createDirectory().wasOk() && file.copyFileTo (target))
            {
                target.setLastModificationTime (file.getLastModificationTime());
                backups.insert (backups.begin(), target);
            }
        }
        for (size_t i = maxBackups; i < backups.size(); ++i)
            backups[i].deleteFile();
    }

    const auto r = data.save (file);
    if (r.wasOk())
    {
        getAutosaveFile (file).deleteFile();
        changedSinceAutosave = false;
    }
    return r;
}

juce::Result SessionController::autosave()
{
    if (! needsAutosave())
        return juce::Result::ok();
    changedSinceAutosave = false;
    capturePluginStates();
    return data.save (getAutosaveFile (file));
}

bool SessionController::hasUnsavedWork (const juce::File& f)
{
    const auto a = getAutosaveFile (f);
    return a.existsAsFile() && (! f.existsAsFile() || a.getLastModificationTime() >= f.getLastModificationTime());
}

juce::Result SessionController::openUnsavedWork (const juce::File& f)
{
    const auto r = openFrom (getAutosaveFile (f), f);
    if (r.wasOk())
        dirty = true;           // the autosave stays until the session is saved
    return r;
}

void SessionController::discardUnsavedWork (const juce::File& f)
{
    const auto a = getAutosaveFile (f);
    if (! a.existsAsFile())
        return;
    if (f.existsAsFile())
    {
        const auto target = nameBackup (f, a.getLastModificationTime());
        if (target.getParentDirectory().createDirectory().wasOk() && a.moveFileTo (target))
            return;
    }
    a.deleteFile();
    if (const auto folder = f.getParentDirectory(); folder.getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 0)
        folder.deleteFile();
}

juce::Result SessionController::openBackup (const juce::File& backup)
{
    if (isRecording())
        return juce::Result::fail ("Stop recording first.");
    const auto current = file;
    if (current.existsAsFile())
    {
        // Keep what is open now as well, so that going back can itself be undone.
        capturePluginStates();
        if (const auto now = nameBackup (current, juce::Time::getCurrentTime()); now != backup)
            if (auto r = data.save (now); r.failed())
                return r;
    }
    const auto r = openFrom (backup, current);
    if (r.wasOk())
        changed();
    return r;
}

juce::Result SessionController::save()
{
    capturePluginStates();
    auto r = writeSession();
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

        if (data.referenceFile.isNotEmpty())
            getAudioFolder().getChildFile (data.referenceFile).copyFileTo (target.getChildFile (data.referenceFile));

        discardUnsavedWork (file);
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

        const auto uses = [&] (auto& clips) { return std::any_of (clips.begin(), clips.end(), [&] (auto& c) { return c.file == jt.file; }); };
        const bool alreadyPlaced = uses (track->clips) || std::any_of (track->takes.begin(), track->takes.end(), [&] (auto& k) { return uses (k.clips); });
        if (alreadyPlaced)
            continue;

        ClipData c;
        c.file = jt.file;
        c.start = jt.start;
        c.sourceOffset = jt.latency;
        c.length = reader->lengthInSamples - jt.latency;
        c.fileLength = reader->lengthInSamples;
        edit::addRecording (*track, c, journal.loop, (juce::int64) (journal.sampleRate * 0.005));
        if (data.sampleRate <= 0.0)
            data.sampleRate = journal.sampleRate;
        ++recoveredTakes;
    }

    data.assignIds();

    // Keep the journal until the recovered clips are safely in the session file.
    if (recoveredTakes == 0 || writeSession().wasOk())
        getJournalFile().deleteFile();
}

//==============================================================================
TrackData* SessionController::findTrack (const juce::String& id)
{
    for (auto& t : data.tracks)
        if (t.id == id)
            return &t;
    return id == data.master.id ? &data.master : nullptr;
}

std::vector<TrackData*> SessionController::channels()
{
    std::vector<TrackData*> all;
    for (auto& t : data.tracks)
        all.push_back (&t);
    all.push_back (&data.master);
    return all;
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

void SessionController::removeTracks (const std::set<juce::String>& ids)
{
    std::vector<juce::String> found;
    for (auto& id : ids)
        if (id != data.master.id && findTrack (id) != nullptr)
            found.push_back (id);
    if (isRecording() || found.empty())
        return;

    capturePluginStates();                 // so undo brings the plugins back as they were
    pushUndo (found.size() > 1 ? "Remove Tracks" : "Remove Track", {});

    for (auto& id : found)
    {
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
    }
    mix::tidy (data);                      // whatever went to a removed bus goes to the master
    rebuildEngine();
    relocateIfPlaying();
    changed();
}

void SessionController::moveTracks (const std::set<juce::String>& ids, int before)
{
    const int count = (int) data.tracks.size();
    std::vector<int> order;
    const auto moving = [&] (int i) { return ids.count (data.tracks[(size_t) i].id) != 0; };
    const int at = juce::jlimit (0, count, before);
    for (int i = 0; i < at; ++i)     if (! moving (i)) order.push_back (i);
    for (int i = 0; i < count; ++i)  if (moving (i))   order.push_back (i);
    for (int i = at; i < count; ++i) if (! moving (i)) order.push_back (i);
    if (std::is_sorted (order.begin(), order.end()))
        return;                            // already there

    edit ("Move Tracks", [&] (SessionData& d)
    {
        // A track without a chosen colour takes it from its place, so pin the colours before moving.
        for (int i = 0; i < count; ++i)
            if (d.tracks[(size_t) i].colour == 0)
                d.tracks[(size_t) i].colour = colours::forTrack (i).getARGB();
        std::vector<TrackData> sorted;
        for (int i : order)
            sorted.push_back (std::move (d.tracks[(size_t) i]));
        d.tracks = std::move (sorted);
    });
}

void SessionController::editTrack (const juce::String& id, const std::function<void (TrackData&)>& change, const juce::String& undoName)
{
    if (auto* t = findTrack (id))
    {
        if (undoName.isNotEmpty())
            pushUndo (undoName, undoName + id);
        change (*t);
        applyLevels();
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
    mix::tidy (data);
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
    for (auto* t : channels())
    {
        for (size_t i = 0; i < t->inserts.size(); ++i)
            if (auto slot = getSlot (t->id, (int) i))
                alive[t->inserts[i].id] = { std::move (slot), t->inserts[i].state };
        if (auto slot = getInstrument (t->id))
            alive[t->instrument.id] = { std::move (slot), t->instrument.state };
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
            t.writeAutomation = now->writeAutomation;
            t.shownLane = now->shownLane;
        }
        for (auto& i : t.inserts)
            nextPlugins[t.id].push_back (bring (i));
        if (t.isInstrument)
            nextInstruments[t.id] = bring (t.instrument);
    }
    target.master.writeAutomation = data.master.writeAutomation;
    target.master.shownLane = data.master.shownLane;
    for (auto& i : target.master.inserts)
        nextPlugins[target.master.id].push_back (bring (i));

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
    return { TempoMap (data.tempo, data.tempoChanges, rate), data.snap };
}

void SessionController::setPreviewTrack (const juce::String& id)
{
    previewTrack = id;
    applyLevels();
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
                if (t.id == trackId && ! t.isInstrument && ! t.isBus && ! t.isVca)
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

void SessionController::applyStretches (const std::vector<StretchResult>& results, const juce::String& name, const std::function<void (SessionData&)>& also)
{
    edit (name, [&] (SessionData& d)
    {
        if (also != nullptr)
            also (d);
        for (auto& r : results)
            if (auto* c = edit::find (d, r.request.clip); c != nullptr && ! c->isMidi())
                edit::applyStretch (*c, r);
    });
}

juce::Result SessionController::importMidiFile (const juce::File& f, juce::int64 position, const juce::String& trackId)
{
    juce::FileInputStream stream (f);
    juce::MidiFile midi;
    if (! stream.openedOk() || ! midi.readFrom (stream) || midi.getTimeFormat() <= 0)
        return juce::Result::fail (f.getFileName() + " isn't a MIDI file 581 can read.");

    const double ticks = midi.getTimeFormat();
    const auto synth = getBuiltInInstruments();
    int added = 0;

    const auto* destination = getTrack (trackId);
    const bool onto = destination != nullptr && destination->isInstrument;
    ClipData together;                  // every part of the file, when it all goes onto one track
    double togetherEnd = 0.0;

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

        if (onto)
        {
            together.notes.insert (together.notes.end(), clip.notes.begin(), clip.notes.end());
            togetherEnd = juce::jmax (togetherEnd, end);
            continue;
        }

        juce::String id;
        if (auto r = addInstrumentTrack (synth[drums ? 2 : 0], id); r.failed())
            return r;

        const auto grid = getGrid();
        const double from = grid.map.toQuarter ((double) position);
        clip.start = position;
        clip.name = name.isNotEmpty() ? name : f.getFileNameWithoutExtension();
        clip.length = (juce::int64) std::llround (grid.map.nextBar (grid.map.toSample (from + end))) - position;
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

    if (onto && ! together.notes.empty())
    {
        std::stable_sort (together.notes.begin(), together.notes.end(), [] (auto& a, auto& b) { return a.start < b.start; });
        const auto grid = getGrid();
        together.start = position;
        together.name = f.getFileNameWithoutExtension();
        together.length = (juce::int64) std::llround (grid.map.nextBar (grid.map.toSample (grid.map.toQuarter ((double) position) + togetherEnd))) - position;
        if (data.sampleRate <= 0.0)
            data.sampleRate = grid.rate;
        pushUndo ("Import MIDI", {});
        findTrack (trackId)->clips.push_back (std::move (together));
        data.assignIds();
        rebuildEngine();
        ++added;
    }
    changed();
    return added > 0 ? juce::Result::ok() : juce::Result::fail (f.getFileName() + " has no notes in it.");
}

juce::Result SessionController::exportMidiFile (const ClipData& c, const TempoMap& map, const juce::File& f)
{
    juce::MidiMessageSequence s;
    // The file starts where the clip's content does, with every tempo change up to its end.
    const double origin = map.toQuarter ((double) (c.start - c.sourceOffset)), end = map.toQuarter ((double) c.getEnd());
    const auto* first = &map.atQuarter (origin);
    for (auto& m : map.getSegments())
        if (&m == first || (m.quarter > origin && m.quarter < end))
        {
            const double at = juce::jmax (0.0, m.quarter - origin) * 960.0;
            s.addEvent (juce::MidiMessage::tempoMetaEvent ((int) std::lround (60000000.0 / m.tempo.bpm)).withTimeStamp (at));
            s.addEvent (juce::MidiMessage::timeSignatureMetaEvent (m.tempo.beats, m.tempo.unit).withTimeStamp (at));
        }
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
    setControl (data.master.id, "gain", db);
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
    changedSinceAutosave = true;
    dirty = true;
    sendChangeMessage();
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
    matchSidechains();

    // Stream buffers are sized in seconds, so rebuild them if the device rate changed.
    const auto rate = engine.getSampleRate() > 0.0 ? engine.getSampleRate() : 48000.0;
    if (! juce::approximatelyEqual (rate, runtimeRate) && ! isRecording())
    {
        runtimes.clear();
        runtimeRate = rate;
    }

    missingFiles.clear();
    LiveMix::Runtimes next;
    for (auto* t : channels())
    {
        const auto it = runtimes.find (t->id);
        next[t->id] = it != runtimes.end() ? it->second : std::make_shared<TrackRuntime> (runtimeRate);
    }
    runtimes.swap (next);

    auto plan = mixer.build (data, runtimeRate, runtimes, { [this] (auto& t, int i) { return getSlot (t.id, i); },
                                                            [this] (auto& t) { return getInstrument (t.id); },
                                                            [this] (auto& t) { return getTake (t.id); } });
    applyLevels();
    runtimes[data.master.id]->stereo.store (true);

    for (auto& t : data.tracks)
    {
        for (auto& c : t.clips)                    // sessions from the first version don't record this
            if (! c.isMidi() && c.fileLength <= 0)
                if (const auto r = openReader (c.file))
                    c.fileLength = r->lengthInSamples;
        runtimes[t.id]->playback.setClips (openClips (t, true));
    }

    engine.setTempo ({ data.tempo, data.tempoChanges, runtimeRate });
    engine.setLoop (data.loopOn ? data.loop : Loop());
    engine.metronome.store (data.metronome);

    engine.masterGain.store (juce::Decibels::decibelsToGain (data.masterDb, -80.0f));
    engine.setRecordOffset (data.recordOffset);
    engine.setTracks (std::move (plan.entries), std::move (plan.master), midiTake);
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

    auto slot = host->load (description, rate, error, i.sidechain.isNotEmpty());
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

    for (auto* t : channels())
        for (auto& i : t->inserts)
        {
            juce::String error;
            auto slot = instantiate (i, rate, error);
            if (slot != nullptr)
                slot->getPlugin().setPlayHead (&engine.getPlayHead());
            else
                pluginProblems.add (error);
            plugins[t->id].push_back (std::move (slot));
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
    for (auto* t : channels())
    {
        const auto it = plugins.find (t->id);
        for (size_t i = 0; it != plugins.end() && i < t->inserts.size(); ++i)
            captureState (t->inserts[i], it->second[i]);
        if (t->isInstrument)
            captureState (t->instrument, getInstrument (t->id));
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
    if (t->isVca)
        return juce::Result::fail ("A VCA has no sound of its own, so it can't have plugins.");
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
    mix::tidy (data);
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

/** A plugin's inputs are fixed once it is running, so one whose sidechain was connected or disconnected is replaced
    by a copy with the same settings. */
void SessionController::matchSidechains()
{
    if (isRecording())
        return;
    for (auto* t : channels())
        for (size_t i = 0; i < t->inserts.size(); ++i)
        {
            const auto slot = getSlot (t->id, (int) i);
            if (slot == nullptr || slot->hasSidechain() == t->inserts[i].sidechain.isNotEmpty())
                continue;
            captureState (t->inserts[i], slot);
            juce::String error;
            auto next = instantiate (t->inserts[i], slot->getPreparedRate(), error);
            if (next == nullptr)
            {
                t->inserts[i].sidechain.clear();                 // leave it as it was
                continue;
            }
            next->getPlugin().setPlayHead (&engine.getPlayHead());
            retire (std::exchange (plugins[t->id][i], std::move (next)));
        }
}

juce::Result SessionController::setSidechain (const juce::String& id, int index, const juce::String& from)
{
    auto* t = findTrack (id);
    const auto slot = getSlot (id, index);
    if (t == nullptr || slot == nullptr || isRecording())
        return juce::Result::fail ("Stop recording first.");
    if (from.isNotEmpty() && ! slot->canSidechain())
        return juce::Result::fail (t->inserts[(size_t) index].name + " has no sidechain input.");
    if (from.isNotEmpty() && ! mix::canSidechain (data, from, id))
        return juce::Result::fail ("That would send the track back into itself.");
    if (t->inserts[(size_t) index].sidechain == from)
        return juce::Result::ok();

    pushUndo ("Sidechain", {});
    t->inserts[(size_t) index].sidechain = from;
    insertsChanged();
    return t->inserts[(size_t) index].sidechain == from ? juce::Result::ok()
                                                        : juce::Result::fail (t->inserts[(size_t) index].name + " wouldn't switch its sidechain on.");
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

    if (std::none_of (data.tracks.begin(), data.tracks.end(), [] (auto& t) { return t.records(); }))
        return juce::Result::fail ("Arm at least one track (press its R button) before recording.");

    if (! data.hasAudio())
        data.sampleRate = engine.getSampleRate();

    const auto latency = engine.getRecordLatency();
    const auto stamp = juce::Time::getCurrentTime().formatted ("%Y%m%d-%H%M%S");
    RecoveryJournal journal;
    journal.sampleRate = data.sampleRate;
    if (data.loopOn && position < data.loop.end)
        journal.loop = data.loop;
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
        if (! t.records() || t.isInstrument)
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
    if (auto r = writeSession(); r.failed())
        return abandon (r.getErrorMessage());
    if (auto r = journal.save (getJournalFile()); r.failed())
        return abandon (r.getErrorMessage());

    takes = std::move (newTakes);
    if (recordsMidi)
        midiTake = std::make_shared<MidiTake>();
    midiTakeStart = position;
    takeLoop = data.loopOn && position < data.loop.end ? data.loop : Loop();
    rebuildEngine();

    const int countIn = (int) std::llround (data.countInBars * data.getTempoMap().atSample ((double) position).tempo.samplesPerBar (data.sampleRate));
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

    for (auto& t : touches)
        if (isWriting (t) && engine.getState() == AudioEngine::State::playing)
            recordMove (t);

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
            c.bpm = data.getTempoMap().atSample ((double) c.start).tempo.bpm;
            edit::addRecording (*track, c, takeLoop, (juce::int64) (data.sampleRate * 0.005));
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
        // Each time round a loop adds to the same part, which is how drums are built up.
        const auto map = data.getTempoMap();
        const bool looped = takeLoop.isActive() && midiTake->getEnd() > takeLoop.end;
        std::vector<std::pair<Loop, MidiTake::Note>> played;             // where on the timeline
        auto from = midiTakeStart;
        for (auto& n : midiTake->getNotes())
        {
            const auto on = takeLoop.map (n.on);
            played.push_back ({ { on, on + juce::jmin (n.off - n.on, takeLoop.untilWrap (n.on)) }, n });
            from = juce::jmin (from, on);
        }
        if (! played.empty())
        {
            std::vector<NoteData> notes;
            for (auto& [where, n] : played)
            {
                const double start = map.toQuarter ((double) where.start);
                notes.push_back ({ start - map.toQuarter ((double) from), juce::jmax (0.02, map.toQuarter ((double) where.end) - start), n.key, n.velocity });
            }
            std::stable_sort (notes.begin(), notes.end(), [] (auto& x, auto& y) { return x.start < y.start; });
            for (auto& t : data.tracks)
                if (t.isInstrument && t.arm)
                {
                    ClipData c;
                    c.start = from;
                    // End on a bar line, which is what you want to repeat or edit.
                    c.length = looped ? takeLoop.end - from : (juce::int64) std::llround (map.nextBar ((double) midiTake->getEnd())) - from;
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

    if (writeSession().wasOk())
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

void SessionController::setReferenceFile (const juce::String& f, const juce::String& name)
{
    data.referenceFile = f;
    data.referenceName = name;
    changed();
}

void SessionController::setReference (std::shared_ptr<const ReferenceTrack> r)
{
    engine.setReference (std::move (r));
    rebuildEngine();
}

void SessionController::setMasterBypassed (bool b)
{
    masterBypassed = b;
    for (int i = 0; i < (int) data.master.inserts.size(); ++i)
        if (const auto slot = getSlot (data.master.id, i))
            slot->bypassed.store (b || data.master.inserts[(size_t) i].bypassed);
}

SessionController::ExportJob SessionController::makeExportJob (const juce::File& dest, int bitDepth)
{
    ExportRequest r;
    r.folder = dest.getParentDirectory();
    r.name = dest.getFileNameWithoutExtension();
    r.formats = { { ExportFormat::Type::wav, bitDepth } };
    return makeExportJob (r);
}

SessionController::ExportJob SessionController::makeExportJob (const ExportRequest& request, std::shared_ptr<std::vector<ExportReport>> reports)
{
    /** An engine of its own with its own copy of every plugin, so playback can carry on undisturbed. */
    struct Studio
    {
        AudioEngine engine;
        std::map<juce::String, std::shared_ptr<PluginSlot>> slots;     // by insert id
        juce::int64 length = 0;
        SessionData data;
        LiveMix mix;
        LiveMix::Runtimes runtimes;
        double tail = 0.0;

        // The instruments that are loaded and playing, borrowed for the length of the export.
        struct Borrowed { std::shared_ptr<PluginSlot> slot; double rate; };
        std::vector<Borrowed> borrowed;
        AudioEngine* live = nullptr;

        ~Studio()
        {
            for (auto& b : borrowed)
            {
                b.slot->getPlugin().setNonRealtime (false);
                b.slot->prepare (b.rate);
                b.slot->getPlugin().setPlayHead (&live->getPlayHead());
            }
            if (live != nullptr)
                live->setSuspended (false);
        }
    };
    auto studio = std::make_shared<Studio>();
    const auto rate = data.sampleRate;

    capturePluginStates();
    juce::String problem;
    double tail = 0.0;
    const auto copy = [&] (const InsertData& i)
    {
        juce::String error;
        auto slot = instantiate (i, rate, error);
        if (slot == nullptr)
        {
            problem = error;
            return;
        }
        auto& p = slot->getPlugin();
        p.setNonRealtime (true);
        slot->prepare (rate);           // a plugin hears that this is an export when it is prepared
        p.setPlayHead (&studio->engine.getPlayHead());
        if (const auto seconds = p.getTailLengthSeconds(); seconds > 0.0 && ! i.bypassed)
            tail = juce::jmax (tail, juce::jmin (10.0, seconds));
        studio->slots[i.id] = std::move (slot);
    };

    // A second copy of a drum or sample library starts rendering before its sounds have loaded, and parts of
    // the kit go missing. So the export plays the very instruments that are already loaded.
    engine.stop();
    engine.setSuspended (true);
    studio->live = &engine;
    const auto borrow = [&] (const InsertData& i, std::shared_ptr<PluginSlot> slot)
    {
        auto& p = slot->getPlugin();
        studio->borrowed.push_back ({ slot, slot->getPreparedRate() });
        p.setNonRealtime (true);
        slot->prepare (rate);
        p.reset();                      // no notes left ringing from playing the song
        p.setPlayHead (&studio->engine.getPlayHead());
        if (const auto seconds = p.getTailLengthSeconds(); seconds > 0.0)
            tail = juce::jmax (tail, juce::jmin (10.0, seconds));
        studio->slots[i.id] = std::move (slot);
    };

    auto& own = studio->runtimes;
    for (auto* t : channels())
    {
        own[t->id] = std::make_shared<TrackRuntime> (rate);
        own[t->id]->playback.setClips (openClips (*t, false));
        for (size_t i = 0; i < t->inserts.size(); ++i)
            if (getSlot (t->id, (int) i) != nullptr)
                copy (t->inserts[i]);
        if (t->isInstrument && getInstrument (t->id) != nullptr)
        {
            borrow (t->instrument, getInstrument (t->id));
            tail = juce::jmax (tail, 2.0);          // room for the last notes to ring out
        }
    }

    if (problem.isNotEmpty())
        return [problem] (const std::function<bool (double)>&) { return juce::Result::fail ("The export needs a second copy of each plugin. " + problem); };

    const auto find = [&] (const InsertData& i) -> std::shared_ptr<PluginSlot>
    {
        const auto it = studio->slots.find (i.id);
        return it != studio->slots.end() ? it->second : nullptr;
    };

    studio->data = data;
    auto plan = studio->mix.build (data, rate, own, { [&] (auto& t, int i) { return find (t.inserts[(size_t) i]); }, [&] (auto& t) { return find (t.instrument); }, nullptr });
    studio->mix.applyLevels (data, own, {});
    for (auto& t : studio->data.tracks)             // nothing live belongs in an export
    {
        t.monitor = t.arm = false;
    }
    studio->mix.applyLevels (studio->data, own, {});
    own[data.master.id]->stereo.store (true);

    auto& e = studio->engine;
    e.setTempo ({ data.tempo, data.tempoChanges, rate });
    e.masterGain.store (juce::Decibels::decibelsToGain (data.masterDb, -80.0f));
    e.setTracks (std::move (plan.entries), std::move (plan.master), nullptr);
    e.prepareOffline (rate);
    const auto length = data.getLength();
    studio->length = length > 0 ? length + (juce::int64) (tail * rate) : 0;
    studio->tail = tail;

    return [studio, request, reports] (const std::function<bool (double)>& progress)
    {
        struct Pass { juce::String title; juce::File base; int solo; };          // solo is a track, or -1 for the whole mix
        std::vector<Pass> passes;
        const auto& tracks = studio->data.tracks;
        if (request.mix)
            passes.push_back ({ request.name, request.folder.getChildFile (request.name), -1 });
        if (request.stems != ExportRequest::Stems::none)
        {
            const auto folder = request.folder.getChildFile (request.name + " Stems");
            int number = 0;
            for (int i = 0; i < (int) tracks.size(); ++i)
            {
                const auto& t = tracks[(size_t) i];
                const bool wanted = request.stems == ExportRequest::Stems::tracks ? ! t.isBus : t.output.isEmpty();
                if (t.isVca || t.mute || ! wanted)
                    continue;
                auto name = juce::File::createLegalFileName (t.name).trim();
                if (name.isEmpty()) name = "Track";
                passes.push_back ({ t.name, folder.getChildFile (juce::String (++number).paddedLeft ('0', 2) + " " + name), i });
            }
        }

        for (size_t p = 0; p < passes.size(); ++p)
        {
            const auto& pass = passes[p];
            if (pass.solo >= 0)
            {
                auto d = studio->data;
                // A track's stem takes its effects with it. A group's leaves them to the effect bus, which has its own.
                const bool groups = request.stems == ExportRequest::Stems::groups;
                for (int i = 0; i < (int) d.tracks.size(); ++i) d.tracks[(size_t) i].solo = ! groups && i == pass.solo;
                studio->mix.applyLevels (d, studio->runtimes, {}, groups ? pass.solo : -1);
                for (auto& i : d.master.inserts)
                    if (const auto it = studio->slots.find (i.id); it != studio->slots.end())
                        it->second->bypassed.store (i.bypassed || ! request.stemsThroughMaster);
            }
            settle (studio->engine, p == 0 ? 0.05 : studio->tail + 0.5);

            std::vector<std::pair<juce::File, ExportFormat>> targets;
            for (auto& f : request.formats)
            {
                // Two versions with the same extension need telling apart.
                const bool alone = std::count_if (request.formats.begin(), request.formats.end(), [&] (auto& o) { return o.type == f.type; }) == 1;
                const auto name = pass.base.getFileName() + (alone ? juce::String() : " " + juce::String (f.quality) + (f.type == ExportFormat::Type::mp3 ? "k" : "-bit"));
                targets.push_back ({ pass.base.getSiblingFile (name + f.getExtension()), f });
            }
            ExportReport report;
            const auto r = renderToFiles (studio->engine, studio->length, targets, pass.title, &report,
                                          progress == nullptr ? progress : [&] (double x) { return progress (((double) p + x) / (double) passes.size()); });
            if (r.failed())
                return r;
            if (reports != nullptr)
                reports->push_back (report);
        }
        return passes.empty() ? juce::Result::fail ("There is nothing to export.") : juce::Result::ok();
    };
}

//==============================================================================
static juce::String nextName (const SessionData& d, const juce::String& kind, bool TrackData::* member)
{
    return kind + " " + juce::String (1 + std::count_if (d.tracks.begin(), d.tracks.end(), [&] (auto& t) { return t.*member; }));
}

juce::String SessionController::addBus (const juce::String& name)
{
    TrackData t;
    t.id = juce::Uuid().toString();
    t.isBus = t.stereo = true;
    t.name = name.isNotEmpty() ? name : nextName (data, "Bus", &TrackData::isBus);
    return edit ("Add Bus", [&] (SessionData& d) { d.tracks.push_back (t); }) ? t.id : juce::String();
}

juce::String SessionController::addVca (const juce::String& name)
{
    TrackData t;
    t.id = juce::Uuid().toString();
    t.isVca = true;
    t.name = name.isNotEmpty() ? name : nextName (data, "VCA", &TrackData::isVca);
    return edit ("Add VCA", [&] (SessionData& d) { d.tracks.push_back (t); }) ? t.id : juce::String();
}

juce::Result SessionController::setOutput (const juce::String& id, const juce::String& bus)
{
    if (isRecording())
        return juce::Result::fail ("Stop recording first.");
    if (bus.isNotEmpty() && ! mix::canRoute (data, id, bus))
        return juce::Result::fail ("That would send the bus back into itself.");
    edit ("Change Output", [&] (SessionData& d) { if (const int i = mix::indexOf (d, id); i >= 0) d.tracks[(size_t) i].output = bus; });
    return juce::Result::ok();
}

juce::Result SessionController::addSend (const juce::String& id, const juce::String& bus)
{
    if (isRecording())
        return juce::Result::fail ("Stop recording first.");
    if (! mix::canRoute (data, id, bus))
        return juce::Result::fail ("That would send the bus back into itself.");
    edit ("Add Send", [&] (SessionData& d) { d.tracks[(size_t) mix::indexOf (d, id)].sends.push_back ({ bus }); });     // tidy drops a duplicate
    return juce::Result::ok();
}

void SessionController::removeSend (const juce::String& id, const juce::String& bus)
{
    edit ("Remove Send", [&] (SessionData& d)
    {
        if (const int i = mix::indexOf (d, id); i >= 0)
        {
            auto& s = d.tracks[(size_t) i].sends;
            s.erase (std::remove_if (s.begin(), s.end(), [&] (auto& x) { return x.target == bus; }), s.end());
        }
    });
}

//==============================================================================
float SessionController::getStaticValue (const juce::String& id, const juce::String& target) const
{
    const auto* t = getTrack (id);
    if (t == nullptr)                     return 0.0f;
    if (target == "gain")                 return t == &data.master ? data.masterDb : t->gainDb;
    if (target == "pan")                  return t->pan;
    if (target == "mute")                 return t->mute ? 1.0f : 0.0f;
    if (target.startsWith ("send:"))
        for (auto& s : t->sends)
            if (target == "send:" + s.target)
                return s.levelDb;
    if (target.startsWith ("param:"))
        for (int i = 0; i < (int) t->inserts.size(); ++i)
            if (const auto prefix = "param:" + t->inserts[(size_t) i].id + ":"; target.startsWith (prefix))
                if (const auto slot = getSlot (id, i))
                    if (auto* p = slot->getPlugin().getParameters()[target.substring (prefix.length()).getIntValue()])
                        return p->getValue();
    return 0.0f;
}

bool SessionController::isAutomated (const juce::String& id, const juce::String& target) const
{
    const auto* t = getTrack (id);
    const auto* a = t != nullptr ? t->findAutomation (target) : nullptr;
    return a != nullptr && a->on && ! a->points.empty();
}

float SessionController::getLiveValue (const juce::String& id, const juce::String& target) const
{
    if (! isAutomated (id, target) || const_cast<SessionController*> (this)->findTouch (id, target) != nullptr)
        return getStaticValue (id, target);
    const auto& points = getTrack (id)->findAutomation (target)->points;
    return target == "mute" ? juce::jmax (getStaticValue (id, target), mix::heldAt (points, engine.getPosition(), 0.0f))
                            : mix::valueAt (points, engine.getPosition(), 0.0f);
}

SessionController::Touch* SessionController::findTouch (const juce::String& id, const juce::String& target)
{
    for (auto& t : touches)
        if (t.id == id && t.target == target)
            return &t;
    return nullptr;
}

bool SessionController::isWriting (const Touch& touch) const
{
    const auto* t = getTrack (touch.id);
    return t != nullptr && t->writeAutomation && ! isRecording();
}

void SessionController::holdOverAutomation (const Touch& touch, bool held)
{
    const auto* t = getTrack (touch.id);
    if (t == nullptr)
        return;
    if (touch.target.startsWith ("send:"))
        mixer.touchSend (touch.id, touch.target.substring (5), held);
    else if (t->isVca)
    {
        for (auto& member : data.tracks)
            if (member.vca == touch.id)
                if (auto* r = getRuntime (member.id))
                    r->touchVca.store (held);
    }
    else if (auto* r = getRuntime (touch.id); r != nullptr && touch.target != "mute")
        (touch.target == "pan" ? r->touchPan : r->touchGain).store (held);
}

void SessionController::assignControl (const juce::String& id, const juce::String& target, float v)
{
    auto* t = findTrack (id);
    if (t == nullptr)
        return;
    if (target == "gain")       (t == &data.master ? data.masterDb : t->gainDb) = v;
    else if (target == "pan")   t->pan = v;
    else if (target == "mute")  t->mute = v >= 0.5f;
    else
        for (auto& s : t->sends)
            if (target == "send:" + s.target)
                s.levelDb = v;
    engine.masterGain.store (juce::Decibels::decibelsToGain (data.masterDb, -80.0f));
    applyLevels();
}

void SessionController::beginTouch (const juce::String& id, const juce::String& target)
{
    if (getTrack (id) == nullptr || findTouch (id, target) != nullptr)
        return;

    Touch touch { id, target, getStaticValue (id, target), {} };
    const float now = getLiveValue (id, target);
    touches.push_back (touch);
    if (isAutomated (id, target))
        assignControl (id, target, now);           // pick it up from where the curve had it
    holdOverAutomation (touch, true);
}

void SessionController::setControl (const juce::String& id, const juce::String& target, float value)
{
    auto* touch = findTouch (id, target);
    if (touch != nullptr && isWriting (*touch))
    {
        assignControl (id, target, value);
        if (engine.getState() == AudioEngine::State::playing)
            recordMove (*touch);
        else
            touch->moves = { { engine.getPosition(), value } };
        sendChangeMessage();
        return;
    }

    if (touch == nullptr || ! isAutomated (id, target))        // a passing override isn't an edit
        pushUndo (target == "pan" ? "Pan" : target == "gain" ? "Level" : "Send Level", target + id);
    assignControl (id, target, value);
    changed();
}

void SessionController::recordMove (Touch& touch)
{
    const auto at = engine.getPosition();
    if (! touch.moves.empty() && at < touch.moves.back().position)
        writeMoves (touch);                        // the loop came round
    if (! touch.moves.empty() && touch.moves.back().position == at)
        touch.moves.pop_back();
    touch.moves.push_back ({ at, getStaticValue (touch.id, touch.target) });
}

void SessionController::writeMoves (Touch& touch)
{
    auto* t = findTrack (touch.id);
    if (t == nullptr || touch.moves.empty())
        return;

    const float value = getStaticValue (touch.id, touch.target);
    assignControl (touch.id, touch.target, touch.before);      // the curve changes; the control's own value doesn't
    pushUndo ("Write Automation", {});

    auto lane = std::find_if (t->automation.begin(), t->automation.end(), [&] (auto& a) { return a.target == touch.target; });
    if (lane == t->automation.end())
    {
        t->automation.push_back ({ touch.target, true, {} });
        lane = t->automation.end() - 1;
    }
    lane->on = true;

    if (touch.moves.size() == 1 || touch.target == "mute")
    {
        auto& p = lane->points;
        const auto point = touch.moves.front();
        if (p.empty() && point.position > 0)
            p.push_back ({ 0, touch.before });
        p.erase (std::remove_if (p.begin(), p.end(), [&] (auto& q) { return q.position == point.position; }), p.end());
        p.push_back (point);
        std::stable_sort (p.begin(), p.end(), [] (auto& a, auto& b) { return a.position < b.position; });
    }
    else
    {
        mix::thin (touch.moves, touch.target == "pan" ? 0.01f : 0.1f);
        mix::writeRange (lane->points, touch.moves, touch.before, (juce::int64) (getGrid().rate * 0.1));
    }

    touch.moves.clear();
    assignControl (touch.id, touch.target, value);
    rebuildEngine();
    holdOverAutomation (touch, true);
}

void SessionController::endTouch (const juce::String& id, const juce::String& target)
{
    auto* touch = findTouch (id, target);
    if (touch == nullptr)
        return;

    if (isWriting (*touch) && ! touch->moves.empty())
    {
        if (engine.getState() == AudioEngine::State::playing)
            recordMove (*touch);
        writeMoves (*touch);
    }
    if (isAutomated (id, target))
        assignControl (id, target, touch->before);
    holdOverAutomation (*touch, false);
    touches.erase (touches.begin() + (touch - touches.data()));
    changed();
}

void SessionController::editAutomation (const juce::String& id, const juce::String& target, const std::function<void (AutomationData&)>& change,
                                        const juce::String& name, const juce::String& mergeKey)
{
    auto* t = findTrack (id);
    if (t == nullptr || isRecording())
        return;
    pushUndo (name, mergeKey);
    auto lane = std::find_if (t->automation.begin(), t->automation.end(), [&] (auto& a) { return a.target == target; });
    if (lane == t->automation.end())
    {
        t->automation.push_back ({ target, true, {} });
        lane = t->automation.end() - 1;
    }
    change (*lane);
    std::stable_sort (lane->points.begin(), lane->points.end(), [] (auto& a, auto& b) { return a.position < b.position; });
    rebuildEngine();                               // clips are unchanged, so playback carries straight on
    changed();
}
} // namespace sf
