#pragma once
#include "../AudioEngine/Loop.h"
#include <vector>

namespace sf
{
/** A MIDI note. Times are in quarter notes from the start of the clip's content. */
struct NoteData
{
    double start = 0.0, length = 1.0;
    int key = 60, velocity = 100;
};

/** A piece of audio or MIDI on the timeline. Later clips on a track cover earlier ones. */
struct ClipData
{
    juce::String file;                 // audio: relative to the session's Audio folder. Empty for MIDI
    juce::int64 start = 0, sourceOffset = 0, length = 0;
    juce::String id;
    juce::int64 fileLength = 0;        // how far an audio clip can be trimmed out
    float gainDb = 0.0f;
    juce::int64 fadeIn = 0, fadeOut = 0;
    bool reversed = false;
    juce::String name;                 // empty: use the file's
    std::vector<NoteData> notes;

    bool isMidi() const noexcept       { return file.isEmpty(); }
    juce::int64 getEnd() const noexcept { return start + length; }
};

/** A plugin on a track. Kept as saved if the plugin is missing, so nothing is lost by opening on another computer. */
struct InsertData
{
    juce::String name;
    juce::String plugin;               // juce::PluginDescription as XML
    juce::String state;                // the plugin's own settings, base64
    bool bypassed = false;
    juce::String id;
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
    bool isInstrument = false;
    InsertData instrument;             // for instrument tracks
};

/** The saved document. Plain data; positions and lengths are in samples at `sampleRate`. */
struct SessionData
{
    static constexpr int formatVersion = 1;

    double sampleRate = 0.0;           // 0 until the first audio exists
    float masterDb = 0.0f;
    int recordOffset = 0;              // user latency correction, samples
    int bitDepth = 32;                 // of new recordings
    Tempo tempo;
    bool metronome = false, loopOn = false;
    int countInBars = 0;
    Loop loop;
    double snap = 1.0;                 // see TimeGrid::division
    std::vector<TrackData> tracks;

    juce::int64 getLength() const;
    bool hasAudio() const;             // or MIDI
    /** Gives every clip and plugin an id. */
    void assignIds();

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
