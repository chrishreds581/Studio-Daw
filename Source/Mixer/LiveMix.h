#pragma once
#include "MixGraph.h"
#include "../AudioEngine/AudioEngine.h"
#include <functional>
#include <map>

namespace sf
{
/** Turns the document's mixer into what an engine runs. Playback and export each have one. Message thread. */
class LiveMix
{
public:
    using Runtimes = std::map<juce::String, std::shared_ptr<TrackRuntime>>;     // by track id, with "master"

    struct Sources
    {
        std::function<std::shared_ptr<PluginSlot> (const TrackData&, int index)> insert;
        std::function<std::shared_ptr<PluginSlot> (const TrackData&)> instrument;
        std::function<std::shared_ptr<RecordingTake> (const TrackData&)> take;      // may be null
    };

    struct Plan { std::vector<AudioEngine::PlanEntry> entries; AudioEngine::PlanEntry master; };

    Plan build (const SessionData&, double sampleRate, const Runtimes&, const Sources&);
    /** Levels, pans, mutes, solos, VCAs and send levels: everything that needs no new plan.
        `onlyIntoMaster` is for stems: the one track or bus whose output reaches the master. */
    void applyLevels (const SessionData&, const Runtimes&, const juce::String& previewTrack, int onlyIntoMaster = -1);
    /** Lets a hand on a send override its automation. */
    void touchSend (const juce::String& track, const juce::String& bus, bool);

private:
    static juce::String key (const SessionData& d, const mix::Edge& e)
    {
        const auto& t = d.tracks[(size_t) e.from];
        if (e.insert >= 0) return t.id + "|" + (e.to < 0 ? d.master : d.tracks[(size_t) e.to]).inserts[(size_t) e.insert].id;
        return e.send < 0 ? t.id : t.id + ">" + t.sends[(size_t) e.send].target;
    }
    std::map<juce::String, std::shared_ptr<EdgeRuntime>> edges;
    std::map<juce::String, std::pair<int, std::shared_ptr<DelayLine>>> delays;     // kept, so a rebuild makes no gap
};
} // namespace sf
