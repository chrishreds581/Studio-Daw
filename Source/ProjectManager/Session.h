#pragma once
#include "../AudioEngine/TempoMap.h"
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
    juce::String id {};
    juce::int64 fileLength = 0;        // how far an audio clip can be trimmed out
    float gainDb = 0.0f;
    juce::int64 fadeIn = 0, fadeOut = 0;
    bool reversed = false;
    juce::String name {};              // empty: use the file's
    std::vector<NoteData> notes {};
    // Audio played at another speed or pitch, from a file made for the purpose; see Stretch.h
    juce::String original {};          // the recording that file was made from; empty when `file` is the recording
    double stretch = 1.0;              // length compared with the recording
    double semitones = 0.0;
    double bpm = 0.0;                  // the recording's own tempo; 0 if not known

    bool isMidi() const noexcept       { return file.isEmpty(); }
    juce::int64 getEnd() const noexcept { return start + length; }
};

/** One of several recordings of the same part; see Comping.h. */
struct TakeData
{
    juce::String id, name;
    std::vector<ClipData> clips;       // more than one if recorded in separate places
};

/** A plugin on a track. Kept as saved if the plugin is missing, so nothing is lost by opening on another computer. */
struct InsertData
{
    juce::String name;
    juce::String plugin;               // juce::PluginDescription as XML
    juce::String state;                // the plugin's own settings, base64
    bool bypassed = false;
    juce::String id {};
    juce::String sidechain {};         // id of the track this plugin listens to; empty is its own
};

/** A copy of a track's sound going to a bus as well as to its main output. */
struct SendData
{
    juce::String target;               // bus id
    float levelDb = -10.0f;
    bool on = true, preFader = false;
};

struct AutomationPoint
{
    juce::int64 position = 0;
    float value = 0.0f;
};

/** One automated setting. Targets: "gain" and "send:<bus id>" in dB, "pan" -1 to 1, "mute" 0 or 1, and
    "param:<insert id>:<parameter index>" 0 to 1. */
struct AutomationData
{
    juce::String target;
    bool on = true;
    std::vector<AutomationPoint> points;
};

struct TrackData
{
    juce::String id, name;
    float gainDb = 0.0f, pan = 0.0f;
    bool mute = false, solo = false, arm = false, monitor = false, stereo = false;
    int inputChannel = 0;
    juce::uint32 colour = 0;           // ARGB; 0 means the theme chooses
    std::vector<ClipData> clips;
    std::vector<TakeData> takes;       // not heard themselves
    std::vector<InsertData> inserts;
    bool isInstrument = false;
    InsertData instrument;             // for instrument tracks
    bool isBus = false, isVca = false; // a VCA only scales the levels of tracks that name it
    juce::String output;               // bus id; empty is the master
    juce::String vca;
    std::vector<SendData> sends;
    std::vector<AutomationData> automation;
    bool invert = false, writeAutomation = false;
    juce::String shownLane;            // the automation drawn on the track; empty shows clips

    /** Whether pressing record does anything for this track. */
    bool records() const { return arm && ! isBus && ! isVca; }

    const AutomationData* findAutomation (const juce::String& target) const
    {
        for (auto& a : automation)
            if (a.target == target)
                return &a;
        return nullptr;
    }
};

/** The saved document. Plain data; positions and lengths are in samples at `sampleRate`. */
struct SessionData
{
    static constexpr int formatVersion = 3;       // 2 added buses, sends and automation; 3 tempo changes

    double sampleRate = 0.0;           // 0 until the first audio exists
    float masterDb = 0.0f;
    int recordOffset = 0;              // user latency correction, samples
    int bitDepth = 32;                 // of new recordings
    Tempo tempo;                       // at the start
    std::vector<TempoChange> tempoChanges;         // in order of bar
    bool metronome = false, loopOn = false;
    int countInBars = 0;
    Loop loop;
    double snap = 1.0;                 // see TimeGrid::division
    std::vector<TrackData> tracks;
    juce::String referenceFile, referenceName;    // a song to compare with, in the Audio folder
    TrackData master;                  // its plugins and automation; its level is masterDb

    SessionData() { master.id = "master"; master.name = "Master"; master.stereo = true; }

    juce::int64 getLength() const;
    TempoMap getTempoMap() const       { return { tempo, tempoChanges, sampleRate > 0.0 ? sampleRate : 48000.0 }; }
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
    Loop loop;                         // if the recording is going round one
    std::vector<Take> takes;

    juce::Result save (const juce::File&) const;
    static bool load (const juce::File&, RecoveryJournal&);
};
} // namespace sf
