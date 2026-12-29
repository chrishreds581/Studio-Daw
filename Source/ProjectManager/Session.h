#pragma once
#include <juce_core/juce_core.h>
#include <vector>

namespace sf
{
struct ClipData
{
    juce::String file;                 // relative to the session's Audio folder
    juce::int64 start = 0, sourceOffset = 0, length = 0;
};

/** A plugin on a track. Kept as saved if the plugin is missing, so nothing is lost by opening on another computer. */
struct InsertData
{
    juce::String name;
    juce::String plugin;               // juce::PluginDescription as XML
    juce::String state;                // the plugin's own settings, base64
    bool bypassed = false;
};

struct TrackData
{
    juce::String id, name;
    float gainDb = 0.0f, pan = 0.0f;
    bool mute = false, solo = false, arm = false, monitor = false, stereo = false;
    int inputChannel = 0;
    juce::uint32 colour = 0;           // ARGB; 0 means the theme chooses
    std::vector<ClipData> clips;
    std::vector<InsertData> inserts;
};

/** The saved document. Plain data; positions and lengths are in samples at `sampleRate`. */
struct SessionData
{
    static constexpr int formatVersion = 1;

    double sampleRate = 0.0;           // 0 until the first audio exists
    float masterDb = 0.0f;
    int recordOffset = 0;              // user latency correction, samples
    int bitDepth = 32;                 // of new recordings
    std::vector<TrackData> tracks;

    juce::int64 getLength() const;
    bool hasAudio() const;

    juce::var toVar() const;
    static juce::Result fromVar (const juce::var&, SessionData&);

    /** Atomic: an interrupted save leaves the previous file intact. */
    juce::Result save (const juce::File&) const;
    static juce::Result load (const juce::File&, SessionData&);
};

/** Written next to the session while recording, so a crash can't orphan a take. */
struct RecoveryJournal
{
    struct Take { juce::String trackId, file; juce::int64 start = 0; int latency = 0; };

    double sampleRate = 0.0;
    std::vector<Take> takes;

    juce::Result save (const juce::File&) const;
    static bool load (const juce::File&, RecoveryJournal&);
};
} // namespace sf
