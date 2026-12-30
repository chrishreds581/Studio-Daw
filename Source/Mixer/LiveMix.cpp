#include "LiveMix.h"

namespace sf
{
static float toGain (float db) { return juce::Decibels::decibelsToGain (db, -80.0f); }

static Curve curveFor (const TrackData& t, const juce::String& target)
{
    const auto* lane = t.findAutomation (target);
    return lane != nullptr && lane->on ? lane->points : Curve();
}

LiveMix::Plan LiveMix::build (const SessionData& d, double rate, const Runtimes& runtimes, const Sources& sources)
{
    const TempoMap map (d.tempo, d.tempoChanges, rate);
    const auto prepare = [&] (const TrackData& t)
    {
        AudioEngine::PlanEntry e;
        e.track = runtimes.at (t.id);
        e.isBus = t.isBus;
        auto chain = std::make_shared<InsertChain>();
        for (int i = 0; i < (int) t.inserts.size(); ++i)
            if (auto slot = sources.insert (t, i))
                chain->slots.push_back (std::move (slot));
        e.inserts = std::move (chain);
        if (t.isInstrument)
        {
            e.instrument = sources.instrument (t);
            e.midi = MidiSequence::build (t, map);
        }
        if (sources.take != nullptr)
            e.take = sources.take (t);
        return e;
    };

    const auto automate = [&] (const TrackData& t, AudioEngine::PlanEntry& e)
    {
        auto c = std::make_shared<TrackCurves>();
        c->gain = curveFor (t, "gain");
        c->pan = curveFor (t, "pan");
        c->mute = curveFor (t, "mute");
        if (const int v = mix::indexOf (d, t.vca); v >= 0)
            c->vca = curveFor (d.tracks[(size_t) v], "gain");

        int ahead = e.getReadAhead() - (e.instrument != nullptr ? e.instrument->getLatency() : 0);
        for (int i = 0; i < (int) t.inserts.size(); ++i)
            if (auto slot = sources.insert (t, i))
            {
                const auto prefix = "param:" + t.inserts[(size_t) i].id + ":";
                for (auto& a : t.automation)
                    if (a.on && ! a.points.empty() && a.target.startsWith (prefix))
                        c->parameters.push_back ({ slot.get(), a.target.substring (prefix.length()).getIntValue(), ahead, a.points });
                ahead -= slot->getLatency();
            }
        if (c->movesFader() || ! c->parameters.empty())
            e.curves = std::move (c);
    };

    std::vector<AudioEngine::PlanEntry> byTrack;
    std::vector<int> latency;
    for (auto& t : d.tracks)
    {
        byTrack.push_back (t.isVca ? AudioEngine::PlanEntry() : prepare (t));
        latency.push_back (byTrack.back().getLatency());
    }

    Plan plan;
    plan.master = prepare (d.master);
    const auto graph = mix::build (d, latency, plan.master.getLatency(), [&] (int track, int insert)
    {
        const auto& t = track < 0 ? d.master : d.tracks[(size_t) track];
        const auto& e = track < 0 ? plan.master : byTrack[(size_t) track];
        int total = e.instrument != nullptr ? e.instrument->getLatency() : 0;
        for (int i = 0; i < insert; ++i)
            if (const auto slot = sources.insert (t, i)) total += slot->getLatency();
        return total;
    });

    std::vector<int> place (d.tracks.size(), -1);
    int next = 0;
    for (int i : graph.order)
        if (! d.tracks[(size_t) i].isVca)
            place[(size_t) i] = next++;

    decltype (edges) keptEdges;
    decltype (delays) keptDelays;
    for (auto& g : graph.edges)
    {
        const auto& t = d.tracks[(size_t) g.from];
        const auto name = key (d, g);
        Route r;
        if (g.insert >= 0)
        {
            r.key = sources.insert (g.to < 0 ? d.master : d.tracks[(size_t) g.to], g.insert);
            if (r.key == nullptr || ! r.key->hasSidechain())
                continue;
        }
        r.to = g.to < 0 ? -1 : place[(size_t) g.to];
        auto& edge = edges[name];
        r.edge = keptEdges[name] = edge != nullptr ? edge : (edge = std::make_shared<EdgeRuntime>());
        if (g.insert >= 0)
            edge->preFader.store (true);
        if (g.delay > 0)
        {
            auto& old = delays[name];
            if (old.second == nullptr || old.first != g.delay)
                old = { g.delay, std::make_shared<DelayLine> (g.delay) };
            keptDelays[name] = old;
            r.delay = old.second;
            r.wait = g.delay;
        }
        if (g.send >= 0)
            r.level = curveFor (t, "send:" + t.sends[(size_t) g.send].target);
        byTrack[(size_t) g.from].routes.push_back (std::move (r));
    }
    edges.swap (keptEdges);
    delays.swap (keptDelays);

    for (int i : graph.order)
        if (! d.tracks[(size_t) i].isVca)
        {
            auto& e = byTrack[(size_t) i];
            e.downstream = graph.downstream[(size_t) i];
            automate (d.tracks[(size_t) i], e);
            plan.entries.push_back (std::move (e));
        }
    automate (d.master, plan.master);
    return plan;
}

void LiveMix::applyLevels (const SessionData& d, const Runtimes& runtimes, const juce::String& preview, int onlyIntoMaster)
{
    for (auto& t : d.tracks)
        if (const auto it = runtimes.find (t.id); it != runtimes.end())
        {
            auto& r = *it->second;
            const int v = mix::indexOf (d, t.vca);
            const auto* vca = v >= 0 ? &d.tracks[(size_t) v] : nullptr;
            r.gain.store (toGain (t.gainDb));
            r.vca.store (vca != nullptr ? toGain (vca->gainDb) : 1.0f);
            r.pan.store (t.pan);
            r.mute.store (t.mute || (vca != nullptr && vca->mute));
            r.invert.store (t.invert);
            r.monitor.store (t.monitor && ! t.isInstrument && ! t.isBus);
            r.playsKeys.store (t.isInstrument && (t.arm || t.monitor || t.id == preview));
            r.stereo.store (t.stereo || t.isBus);
            r.inputChannel.store (t.inputChannel);
        }

    // Solo depends on the routing but not on latency.
    for (auto& g : mix::build (d, std::vector<int> (d.tracks.size(), 0), 0).edges)
    {
        const auto& t = d.tracks[(size_t) g.from];
        if (const auto it = edges.find (key (d, g)); it != edges.end())
        {
            const auto* send = g.send >= 0 ? &t.sends[(size_t) g.send] : nullptr;
            it->second->open.store (g.open && (send == nullptr || send->on) && (onlyIntoMaster < 0 || g.to >= 0 || g.insert >= 0 || g.from == onlyIntoMaster));
            it->second->preFader.store (g.insert >= 0 || (send != nullptr && send->preFader));
            it->second->gain.store (send != nullptr ? toGain (send->levelDb) : 1.0f);
        }
    }
}

void LiveMix::touchSend (const juce::String& track, const juce::String& bus, bool held)
{
    if (const auto it = edges.find (track + ">" + bus); it != edges.end())
        it->second->touch.store (held);
}
} // namespace sf
