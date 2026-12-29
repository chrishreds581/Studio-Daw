#pragma once
#include "Session.h"
#include "../AudioEngine/AudioEngine.h"
#include "../AudioEngine/OfflineRenderer.h"
#include "../PluginHost/PluginHost.h"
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

    const SessionData& getData() const noexcept   { return data; }
    const juce::File& getFile() const noexcept    { return file; }
    juce::File getAudioFolder() const             { return file.getSiblingFile ("Audio"); }
    bool isDirty() const noexcept                 { return dirty; }
    int getNumRecoveredTakes() const noexcept     { return recoveredTakes; }
    const juce::StringArray& getMissingFiles() const noexcept { return missingFiles; }

    // Tracks -----------------------------------------------------------------
    juce::String addTrack (const juce::String& name = {});
    void removeTrack (const juce::String& id);
    const TrackData* getTrack (const juce::String& id) const;
    /** Changes a track's settings (not its clips) and applies them to the engine. */
    void editTrack (const juce::String& id, const std::function<void (TrackData&)>&);
    void removeClip (const juce::String& trackId, int index);
    void setMasterDb (float);
    void setRecordOffset (int samples);
    void setBitDepth (int);
    TrackRuntime* getRuntime (const juce::String& id) const;

    // Plugins (refused while recording) ---------------------------------------
    static constexpr int maxInserts = 8;
    juce::Result addPlugin (const juce::String& trackId, const juce::PluginDescription&);
    void removePlugin (const juce::String& trackId, int index);
    void movePlugin (const juce::String& trackId, int from, int to);
    void setPluginBypassed (const juce::String& trackId, int index, bool);
    /** Null if the plugin is missing or failed to load. */
    std::shared_ptr<PluginSlot> getSlot (const juce::String& trackId, int index) const;
    /** Plugins that couldn't be loaded when the session was opened. */
    const juce::StringArray& getPluginProblems() const noexcept { return pluginProblems; }

    // Transport --------------------------------------------------------------
    juce::Result play (juce::int64 position);
    /** Records onto every armed track. The session is saved first so the take can be recovered. */
    juce::Result record (juce::int64 position);
    void stop();
    bool isRecording() const noexcept             { return ! takes.empty(); }
    std::shared_ptr<RecordingTake> getTake (const juce::String& trackId) const;
    /** Turns finished takes into clips. Call regularly; returns true if anything changed. */
    bool poll();
    /** Problems from the last recording (lost audio, failed writes); cleared by reading. */
    juce::String takeWarning()                    { return std::exchange (warning, {}); }

    using ExportJob = std::function<juce::Result (const std::function<bool (double)>& progress)>;
    /** Snapshots the session; the returned job can then run on any thread, but must be deleted on this one. */
    ExportJob makeExportJob (const juce::File&, int bitDepth);

private:
    struct ActiveTake { juce::String trackId; std::shared_ptr<RecordingTake> take; int latency; };

    juce::File getJournalFile() const { return file.getSiblingFile (".recording.json"); }
    TrackData* findTrack (const juce::String& id);
    ClipSources openClips (const TrackData&, bool reportMissing);
    juce::Result checkSampleRate() const;
    void rebuildEngine();
    void applyParameters (const TrackData&);
    void recoverTakes();
    std::shared_ptr<PluginSlot> instantiate (const InsertData&, double rate, juce::String& error);
    void loadPlugins();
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
    Slots retiredPlugins;              // kept until the engine lets go, so they are always deleted on this thread
    juce::StringArray pluginProblems;
    PluginHost* const host;
    double runtimeRate = 0.0;
    std::vector<ActiveTake> takes;
    bool dirty = false;
    int recoveredTakes = 0;
    juce::StringArray missingFiles;
    juce::String warning;

    JUCE_DECLARE_NON_COPYABLE (SessionController)
};
} // namespace sf
