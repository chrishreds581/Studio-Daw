#pragma once
#include "PluginSlot.h"
#include <juce_events/juce_events.h>

namespace sf
{
/** Finds the VST3 plugins (and on a Mac the Audio Units) on this computer and loads them.

    Each plugin file is inspected in a separate process, so one that crashes or hangs while being scanned is
    listed as failed instead of taking the app down. A plugin that crashes the app while loading is remembered
    and not loaded again until the user retries it.
*/
class PluginHost final : public juce::ChangeBroadcaster,
                         private juce::Thread,
                         private juce::AsyncUpdater
{
public:
    /** `folder` keeps the plugin list between runs. */
    explicit PluginHost (const juce::File& folder);
    ~PluginHost() override;

    // Scanning ---------------------------------------------------------------
    /** Looks for new or changed plugins in the background. With `everything`, checks every plugin again. */
    void startScan (bool everything);
    void stopScan();
    bool isScanning() const                       { return isThreadRunning(); }
    float getScanProgress() const noexcept        { return progress.load(); }
    juce::String getScanningName() const;

    /** If this process was started to inspect one plugin, does that and never returns. Call first thing at startup. */
    static void runScannerIfRequested (const juce::StringArray& commandLine);
    static bool isScannerCommandLine (const juce::StringArray& commandLine) { return commandLine.contains (scannerFlag); }

    // The list ---------------------------------------------------------------
    /** Built-in effects first, then installed ones by manufacturer and name. */
    std::vector<juce::PluginDescription> getEffects() const;
    /** Built-in instruments first, then installed ones. */
    std::vector<juce::PluginDescription> getInstruments() const;
    juce::StringArray getFailed() const           { return known.getBlacklistedFiles(); }
    void retryFailed();

    juce::FileSearchPath getFolders() const;
    juce::StringArray getExtraFolders() const     { return extraFolders; }
    void setExtraFolders (const juce::StringArray&);

    bool isFavourite (const juce::PluginDescription&) const;
    void setFavourite (const juce::PluginDescription&, bool);

    // Loading ----------------------------------------------------------------
    /** Message thread. Returns null and fills `error` on failure. */
    std::shared_ptr<PluginSlot> load (const juce::PluginDescription&, double sampleRate, juce::String& error, bool withSidechain = false);

private:
    static constexpr auto scannerFlag = "--inspect-plugin";

    void run() override;
    void handleAsyncUpdate() override             { save(); sendChangeMessage(); }
    void save();
    static bool inspect (const juce::File& scanner, const juce::String& plugin, juce::Thread*, juce::OwnedArray<juce::PluginDescription>&);

    juce::AudioPluginFormatManager formats;
    juce::KnownPluginList known;                  // has its own lock
    const juce::File listFile, loadingMarker;
    juce::StringArray favourites, extraFolders;
    bool scanEverything = false;
    std::atomic<float> progress { 0.0f };
    juce::CriticalSection nameLock;
    juce::String scanningName;
    juce::FileSearchPath scanPaths;

    JUCE_DECLARE_NON_COPYABLE (PluginHost)
};
} // namespace sf
