#pragma once
#include "Session.h"
#include "../AudioEngine/AudioEngine.h"
#include "../Mixer/LiveMix.h"
#include "../Export/AudioExport.h"
#include "../PluginHost/PluginHost.h"
#include "../AudioEditing/AudioImport.h"
#include "../AudioEditing/ClipEditing.h"
#include "../AudioEditing/Stretch.h"
#include "../AudioEditing/Comping.h"
#include "../AudioEditing/TimeGrid.h"
#include <juce_events/juce_events.h>
#include <map>

namespace sf
{
/** Connects the saved session to the running engine. Message thread only.

    A session is a folder:  Name/Name.sforge and its recordings in Name/Audio
*/
class SessionController final : public juce::ChangeBroadcaster
{
public:
    /** Without a PluginHost, saved plugins are kept but not loaded. */
    explicit SessionController (AudioEngine&, PluginHost* = nullptr);
    ~SessionController() override;

    // Document ---------------------------------------------------------------
    void createNew (const juce::File& sessionFile);
    /** Also restores takes from a recording that was interrupted by a crash. */
    juce::Result open (const juce::File& sessionFile);
    juce::Result save();
    juce::Result saveCopyTo (const juce::File& newSessionFile);

    /** Writes unsaved changes to a file beside the session, in case of a crash. Does nothing if there are none. */
    juce::Result autosave();
    bool needsAutosave() const                    { return dirty && ! isRecording() && (changedSinceAutosave || ! getAutosaveFile (file).existsAsFile()); }
    /** True if 581 closed unexpectedly with changes to this session that were never saved. */
    static bool hasUnsavedWork (const juce::File& sessionFile);
    /** Opens a session with those changes. It counts as unsaved until save() is called. */
    juce::Result openUnsavedWork (const juce::File& sessionFile);
    /** Call when the user decides against saving. Changes to a saved session move to its backups. */
    static void discardUnsavedWork (const juce::File& sessionFile);

    /** Earlier versions of this session, newest first. One is kept when saving, at most every five minutes. */
    std::vector<juce::File> getBackups() const;
    /** Replaces what is open with an earlier version. The session file itself changes only when saved. */
    juce::Result openBackup (const juce::File& backup);
    static constexpr int maxBackups = 30;

    const SessionData& getData() const noexcept   { return data; }
    const juce::File& getFile() const noexcept    { return file; }
    juce::File getAudioFolder() const             { return file.getSiblingFile ("Audio"); }
    bool isDirty() const noexcept                 { return dirty; }
    int getNumRecoveredTakes() const noexcept     { return recoveredTakes; }
    const juce::StringArray& getMissingFiles() const noexcept { return missingFiles; }

    // Editing ----------------------------------------------------------------
    /** Applies any change to the document as one undoable step. Steps with the same non-empty `mergeKey` in quick
        succession, such as a fader being dragged, become one. Refused while recording. */
    bool edit (const juce::String& name, const std::function<void (SessionData&)>&, const juce::String& mergeKey = {});
    /** Undoes or redoes clips, tracks, levels, tempo and plugins. A plugin's own settings are left to the plugin. */
    void undo();
    void redo();
    juce::String getUndoName() const              { return undoSteps.empty() ? juce::String() : undoSteps.back().name; }
    juce::String getRedoName() const              { return redoSteps.empty() ? juce::String() : redoSteps.back().name; }

    TimeGrid getGrid() const;
    /** Settings that aren't worth an undo step. */
    void setMetronome (bool);
    void setCountIn (int bars);
    void setSnap (double division);
    void setLoop (bool on, Loop);

    /** Places imported audio on a track, or on new tracks if `trackId` is empty. */
    void addImportedAudio (const std::vector<ImportedAudio>&, const juce::String& trackId, juce::int64 position);
    /** Swaps clips to files made by prepareStretch(), as one step with whatever `also` does. */
    void applyStretches (const std::vector<StretchResult>&, const juce::String& undoName, const std::function<void (SessionData&)>& also = {});
    /** Adds an instrument track for each part of a .mid file. */
    /** With the id of an instrument track, everything in the file goes onto that track as one clip. Otherwise each
        part of the file gets a new instrument track. */
    juce::Result importMidiFile (const juce::File&, juce::int64 position, const juce::String& trackId = {});
    static juce::Result exportMidiFile (const ClipData&, const TempoMap&, const juce::File&);

    // Tracks -----------------------------------------------------------------
    juce::String addTrack (const juce::String& name = {});
    /** Adds a track that plays `instrument`, ready for the keyboard. Empty id and an error on failure. */
    juce::Result addInstrumentTrack (const juce::PluginDescription&, juce::String& newTrackId);
    /** Swaps the instrument, keeping the notes. */
    juce::Result setInstrument (const juce::String& trackId, const juce::PluginDescription&);
    std::shared_ptr<PluginSlot> getInstrument (const juce::String& trackId) const;
    /** The instrument whose notes are being edited; it sounds live keys even when not armed. */
    void setPreviewTrack (const juce::String& trackId);
    void removeTrack (const juce::String& id)                  { removeTracks ({ id }); }
    /** Removes all of these in one undo step. */
    void removeTracks (const std::set<juce::String>& ids);
    /** Puts these tracks, in their present order, in front of the track now at `before` (or last). */
    void moveTracks (const std::set<juce::String>& ids, int before);
    const TrackData* getTrack (const juce::String& id) const;
    /** Changes a track's settings (not its clips) and applies them to the engine. */
    void editTrack (const juce::String& id, const std::function<void (TrackData&)>&, const juce::String& undoName = {});
    void setMasterDb (float);
    void setRecordOffset (int samples);
    void setBitDepth (int);
    TrackRuntime* getRuntime (const juce::String& id) const;

    // Mixer ------------------------------------------------------------------
    // Everywhere a track id is wanted, "master" is the master channel.
    juce::String addBus (const juce::String& name = {});
    juce::String addVca (const juce::String& name = {});
    /** Empty is the master. Fails if it would make a loop. */
    juce::Result setOutput (const juce::String& trackId, const juce::String& busId);
    juce::Result addSend (const juce::String& trackId, const juce::String& busId);
    void removeSend (const juce::String& trackId, const juce::String& busId);

    /** A control's own value, and what it is right now if automation is moving it. See AutomationData for targets. */
    float getStaticValue (const juce::String& trackId, const juce::String& target) const;
    float getLiveValue (const juce::String& trackId, const juce::String& target) const;
    bool isAutomated (const juce::String& trackId, const juce::String& target) const;
    /** Moves a control. Between begin and endTouch it overrides its automation; if the track is writing, the moves
        are recorded over the old curve, or added as one point if the transport is stopped. */
    void setControl (const juce::String& trackId, const juce::String& target, float value);
    void beginTouch (const juce::String& trackId, const juce::String& target);
    void endTouch (const juce::String& trackId, const juce::String& target);
    void editAutomation (const juce::String& trackId, const juce::String& target, const std::function<void (AutomationData&)>&, const juce::String& undoName, const juce::String& mergeKey = {});

    // Plugins (refused while recording) ---------------------------------------
    static constexpr int maxInserts = 8;
    juce::Result addPlugin (const juce::String& trackId, const juce::PluginDescription&);
    void removePlugin (const juce::String& trackId, int index);
    void movePlugin (const juce::String& trackId, int from, int to);
    void setPluginBypassed (const juce::String& trackId, int index, bool);
    /** Makes a plugin listen to another track, before its fader, instead of its own input. Empty goes back. */
    juce::Result setSidechain (const juce::String& trackId, int index, const juce::String& fromTrack);
    /** Null if the plugin is missing or failed to load. */
    std::shared_ptr<PluginSlot> getSlot (const juce::String& trackId, int index) const;
    /** Plugins that couldn't be loaded when the session was opened. */
    const juce::StringArray& getPluginProblems() const noexcept { return pluginProblems; }

    // Transport --------------------------------------------------------------
    juce::Result play (juce::int64 position);
    /** Records onto every armed track. The session is saved first so the take can be recovered. */
    juce::Result record (juce::int64 position);
    void stop();
    bool isRecording() const noexcept             { return ! takes.empty() || midiTake != nullptr; }
    std::shared_ptr<RecordingTake> getTake (const juce::String& trackId) const;
    /** Turns finished takes into clips. Call regularly; returns true if anything changed. */
    bool poll();
    /** Problems from the last recording (lost audio, failed writes); cleared by reading. */
    juce::String takeWarning()                    { return std::exchange (warning, {}); }

    using ExportJob = std::function<juce::Result (const std::function<bool (double)>& progress)>;
    /** Snapshots the session; the returned job can then run on any thread, but must be deleted on this one. */
    struct ExportRequest
    {
        juce::File folder;
        juce::String name;                       // of the files, without an extension
        std::vector<ExportFormat> formats;       // each file is written in all of these at once
        bool mix = true;
        enum class Stems { none, tracks, groups } stems = Stems::none;     // groups: whatever feeds the master directly
        bool stemsThroughMaster = false;
    };
    ExportJob makeExportJob (const ExportRequest&, std::shared_ptr<std::vector<ExportReport>> = nullptr);
    /** Just the mix, as a WAV file. */
    ExportJob makeExportJob (const juce::File&, int bitDepth);

    // Mastering --------------------------------------------------------------
    /** Remembers the file in the session; an empty one removes it. */
    void setReferenceFile (const juce::String& file, const juce::String& name);
    void setReference (std::shared_ptr<const ReferenceTrack>);
    /** Hear the mix without the master's plugins. Not saved, and exports ignore it. */
    void setMasterBypassed (bool);
    bool isMasterBypassed() const noexcept       { return masterBypassed; }

private:
    struct ActiveTake { juce::String trackId; std::shared_ptr<RecordingTake> take; int latency; };

    juce::File getJournalFile() const { return file.getSiblingFile (".recording.json"); }
    TrackData* findTrack (const juce::String& id);
    ClipSources openClips (const TrackData&, bool forPlayback);
    juce::Result checkSampleRate() const;
    void rebuildEngine();
    std::shared_ptr<juce::AudioFormatReader> openReader (const juce::String& name);
    void relocateIfPlaying();
    struct Step { juce::String name, mergeKey; SessionData before; juce::uint32 time; };
    void pushUndo (const juce::String& name, const juce::String& mergeKey);
    void restore (SessionData);
    void captureState (InsertData&, const std::shared_ptr<PluginSlot>&);
    void applyLevels() { mixer.applyLevels (data, runtimes, previewTrack); }
    std::vector<TrackData*> channels();                          // tracks, then the master
    struct Touch { juce::String id, target; float before = 0.0f; std::vector<AutomationPoint> moves; };
    Touch* findTouch (const juce::String& id, const juce::String& target);
    void holdOverAutomation (const Touch&, bool);
    bool isWriting (const Touch&) const;
    void recordMove (Touch&);
    void writeMoves (Touch&);
    void assignControl (const juce::String& id, const juce::String& target, float value);
    void recoverTakes();
    juce::Result openFrom (const juce::File& source, const juce::File& sessionFile);
    juce::Result writeSession();
    static juce::File getAutosaveFile (const juce::File& f) { return f.getSiblingFile ("." + f.getFileNameWithoutExtension() + ".autosave"); }
    static std::vector<juce::File> findBackups (const juce::File& sessionFile);
    static juce::File nameBackup (const juce::File& sessionFile, juce::Time);
    std::shared_ptr<PluginSlot> instantiate (const InsertData&, double rate, juce::String& error);
    void loadPlugins();
    void matchSidechains();
    void capturePluginStates();
    void retire (std::shared_ptr<PluginSlot>);
    void retireAllPlugins();
    void insertsChanged();
    void changed();

    AudioEngine& engine;
    juce::AudioFormatManager formats;
    SessionData data;
    juce::File file;
    std::map<juce::String, std::shared_ptr<TrackRuntime>> runtimes;
    using Slots = std::vector<std::shared_ptr<PluginSlot>>;     // parallel to TrackData::inserts
    std::map<juce::String, Slots> plugins;
    std::map<juce::String, std::shared_ptr<PluginSlot>> instruments;     // by track id
    Slots retiredPlugins;              // kept until the engine lets go, so they are always deleted on this thread
    juce::StringArray pluginProblems;
    PluginHost* const host;
    LiveMix mixer;
    std::vector<Touch> touches;
    double runtimeRate = 0.0;
    std::vector<ActiveTake> takes;
    std::shared_ptr<MidiTake> midiTake;
    juce::int64 midiTakeStart = 0;
    Loop takeLoop;                     // what the recording in progress is going round
    std::vector<Step> undoSteps, redoSteps;
    std::map<juce::String, std::shared_ptr<juce::AudioFormatReader>> readers;     // used for playback by the disk thread only
    juce::String previewTrack;
    bool dirty = false, changedSinceAutosave = false, masterBypassed = false;
    int recoveredTakes = 0;
    juce::StringArray missingFiles;
    juce::String warning;

    JUCE_DECLARE_NON_COPYABLE (SessionController)
};
} // namespace sf
