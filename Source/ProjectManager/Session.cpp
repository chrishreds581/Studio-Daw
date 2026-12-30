#include "Session.h"
#include "../Mixer/MixGraph.h"

namespace sf
{
using juce::var;

// Identifies the file format. It keeps the app's first name so that older sessions still open.
static constexpr auto formatName = "StudioForge Pro";

static juce::Result writeJson (const juce::File& file, const var& v)
{
    if (auto r = file.getParentDirectory().createDirectory(); r.failed())
        return r;

    return file.replaceWithText (juce::JSON::toString (v)) ? juce::Result::ok()
                                                           : juce::Result::fail ("Can't write " + file.getFullPathName());
}

/** An entry in a list, or nothing if a damaged file has something else there. */
static var item (const var& list, int i) { return list.isArray() && i < list.size() ? list[i] : var(); }

static var insertToVar (const InsertData& i)
{
    auto* p = new juce::DynamicObject();
    p->setProperty ("name", i.name);
    p->setProperty ("plugin", i.plugin);
    p->setProperty ("state", i.state);
    p->setProperty ("bypassed", i.bypassed);
    p->setProperty ("id", i.id);
    if (i.sidechain.isNotEmpty())
        p->setProperty ("sidechain", i.sidechain);
    return var (p);
}

static InsertData insertFromVar (const var& v)
{
    return { v["name"].toString(), v["plugin"].toString(), v["state"].toString(), (bool) v["bypassed"], v["id"].toString(), v["sidechain"].toString() };
}

static var clipToVar (const ClipData& c)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("file", c.file);
    o->setProperty ("start", c.start);
    o->setProperty ("sourceOffset", c.sourceOffset);
    o->setProperty ("length", c.length);
    o->setProperty ("id", c.id);
    if (c.fileLength != 0)      o->setProperty ("fileLength", c.fileLength);
    if (! juce::exactlyEqual (c.gainDb, 0.0f)) o->setProperty ("gainDb", c.gainDb);
    if (c.fadeIn != 0)          o->setProperty ("fadeIn", c.fadeIn);
    if (c.fadeOut != 0)         o->setProperty ("fadeOut", c.fadeOut);
    if (c.reversed)             o->setProperty ("reversed", true);
    if (c.name.isNotEmpty())    o->setProperty ("name", c.name);
    if (c.original.isNotEmpty())
    {
        o->setProperty ("original", c.original);
        o->setProperty ("stretch", c.stretch);
        o->setProperty ("semitones", c.semitones);
    }
    if (c.bpm > 0.0)            o->setProperty ("bpm", c.bpm);
    if (c.isMidi())
    {
        juce::Array<var> notes;
        for (auto& n : c.notes)
            notes.add (juce::Array<var> { n.start, n.length, n.key, n.velocity });
        o->setProperty ("notes", notes);
    }
    return var (o);
}

static ClipData clipFromVar (const var& cv)
{
    ClipData c;
    c.file         = cv["file"].toString();
    c.start        = (juce::int64) cv["start"];
    c.sourceOffset = (juce::int64) cv["sourceOffset"];
    c.length       = (juce::int64) cv["length"];
    c.id           = cv["id"].toString();
    c.fileLength   = (juce::int64) cv["fileLength"];
    c.gainDb       = (float) (double) cv["gainDb"];
    c.fadeIn       = (juce::int64) cv["fadeIn"];
    c.fadeOut      = (juce::int64) cv["fadeOut"];
    c.reversed     = (bool) cv["reversed"];
    c.name         = cv["name"].toString();
    c.original     = cv["original"].toString();
    if (c.original.isNotEmpty())
    {
        c.stretch   = juce::jlimit (0.25, 4.0, (double) cv["stretch"]);
        c.semitones = juce::jlimit (-24.0, 24.0, (double) cv["semitones"]);
    }
    c.bpm          = juce::jlimit (0.0, 400.0, (double) cv["bpm"]);
    if (auto* notes = cv["notes"].getArray())
        for (auto& n : *notes)
            c.notes.push_back ({ (double) item (n, 0), (double) item (n, 1), juce::jlimit (0, 127, (int) item (n, 2)), juce::jlimit (1, 127, (int) item (n, 3)) });
    return c;
}

static void writeMixer (const TrackData& t, juce::DynamicObject& o)
{
    if (t.isBus)                    o.setProperty ("isBus", true);
    if (t.isVca)                    o.setProperty ("isVca", true);
    if (t.output.isNotEmpty())      o.setProperty ("output", t.output);
    if (t.vca.isNotEmpty())         o.setProperty ("vca", t.vca);
    if (t.invert)                   o.setProperty ("invert", true);
    if (t.shownLane.isNotEmpty())   o.setProperty ("shownLane", t.shownLane);
    if (t.writeAutomation)          o.setProperty ("writeAutomation", true);

    juce::Array<var> sends, lanes;
    for (auto& s : t.sends)
    {
        auto* p = new juce::DynamicObject();
        p->setProperty ("target", s.target);
        p->setProperty ("levelDb", s.levelDb);
        p->setProperty ("on", s.on);
        p->setProperty ("preFader", s.preFader);
        sends.add (var (p));
    }
    for (auto& a : t.automation)
    {
        juce::Array<var> points;
        for (auto& q : a.points)
            points.add (juce::Array<var> { q.position, q.value });
        auto* p = new juce::DynamicObject();
        p->setProperty ("target", a.target);
        p->setProperty ("on", a.on);
        p->setProperty ("points", points);
        lanes.add (var (p));
    }
    if (! sends.isEmpty()) o.setProperty ("sends", sends);
    if (! lanes.isEmpty()) o.setProperty ("automation", lanes);
}

static void readMixer (const var& v, TrackData& t)
{
    t.isBus = (bool) v["isBus"];
    t.isVca = (bool) v["isVca"];
    t.output = v["output"].toString();
    t.vca = v["vca"].toString();
    t.invert = (bool) v["invert"];
    t.shownLane = v["shownLane"].toString();
    t.writeAutomation = (bool) v["writeAutomation"];
    if (auto* sends = v["sends"].getArray())
        for (auto& s : *sends)
            t.sends.push_back ({ s["target"].toString(), (float) (double) s["levelDb"], (bool) s["on"], (bool) s["preFader"] });
    if (auto* lanes = v["automation"].getArray())
        for (auto& a : *lanes)
        {
            AutomationData lane;
            lane.target = a["target"].toString();
            lane.on = (bool) a["on"];
            if (auto* points = a["points"].getArray())
                for (auto& q : *points)
                    lane.points.push_back ({ (juce::int64) item (q, 0), (float) (double) item (q, 1) });
            std::stable_sort (lane.points.begin(), lane.points.end(), [] (auto& x, auto& y) { return x.position < y.position; });
            t.automation.push_back (std::move (lane));
        }
}

void SessionData::assignIds()
{
    const auto give = [] (juce::String& id) { if (id.isEmpty()) id = juce::Uuid().toString(); };
    for (auto& t : tracks)
    {
        give (t.id);
        for (auto& c : t.clips)   give (c.id);
        for (auto& k : t.takes)
        {
            give (k.id);
            for (auto& c : k.clips) give (c.id);
        }
        for (auto& i : t.inserts) give (i.id);
        if (t.isInstrument)       give (t.instrument.id);
    }
    for (auto& i : master.inserts)
        give (i.id);
}

juce::int64 SessionData::getLength() const
{
    juce::int64 end = 0;
    for (auto& t : tracks)
        for (auto& c : t.clips)
            end = juce::jmax (end, c.start + c.length);
    return end;
}

bool SessionData::hasAudio() const
{
    for (auto& t : tracks)
        if (! t.clips.empty())
            return true;
    return false;
}

var SessionData::toVar() const
{
    juce::Array<var> trackList;

    for (auto& t : tracks)
    {
        juce::Array<var> clipList;
        for (auto& c : t.clips)
        {
            clipList.add (clipToVar (c));
        }

        juce::Array<var> insertList;
        for (auto& i : t.inserts)
            insertList.add (insertToVar (i));

        auto* o = new juce::DynamicObject();
        o->setProperty ("id", t.id);
        o->setProperty ("name", t.name);
        o->setProperty ("gainDb", t.gainDb);
        o->setProperty ("pan", t.pan);
        o->setProperty ("mute", t.mute);
        o->setProperty ("solo", t.solo);
        o->setProperty ("arm", t.arm);
        o->setProperty ("monitor", t.monitor);
        o->setProperty ("stereo", t.stereo);
        o->setProperty ("inputChannel", t.inputChannel);
        if (t.colour != 0)
            o->setProperty ("colour", juce::String::toHexString ((juce::int64) t.colour));
        if (t.isInstrument)
            o->setProperty ("instrument", insertToVar (t.instrument));
        writeMixer (t, *o);
        o->setProperty ("inserts", insertList);
        o->setProperty ("clips", clipList);
        if (! t.takes.empty())
        {
            juce::Array<var> takeList;
            for (auto& k : t.takes)
            {
                juce::Array<var> takeClips;
                for (auto& c : k.clips) takeClips.add (clipToVar (c));
                auto* p = new juce::DynamicObject();
                p->setProperty ("id", k.id);
                p->setProperty ("name", k.name);
                p->setProperty ("clips", takeClips);
                takeList.add (var (p));
            }
            o->setProperty ("takes", takeList);
        }
        trackList.add (var (o));
    }

    auto* o = new juce::DynamicObject();
    o->setProperty ("application", formatName);
    // Older versions of 581 can still open anything they would play correctly.
    o->setProperty ("formatVersion", tempoChanges.empty() ? 2 : formatVersion);
    o->setProperty ("sampleRate", sampleRate);
    o->setProperty ("masterDb", masterDb);
    o->setProperty ("recordOffset", recordOffset);
    o->setProperty ("bitDepth", bitDepth);
    o->setProperty ("tempo", tempo.bpm);
    o->setProperty ("beats", tempo.beats);
    o->setProperty ("beatUnit", tempo.unit);
    if (! tempoChanges.empty())
    {
        juce::Array<var> changes;
        for (auto& c : tempoChanges)
            changes.add (juce::Array<var> { c.bar, c.tempo.bpm, c.tempo.beats, c.tempo.unit });
        o->setProperty ("tempoChanges", changes);
    }
    o->setProperty ("metronome", metronome);
    o->setProperty ("countInBars", countInBars);
    o->setProperty ("loopOn", loopOn);
    o->setProperty ("loopStart", loop.start);
    o->setProperty ("loopEnd", loop.end);
    o->setProperty ("snap", snap);
    {
        auto* m = new juce::DynamicObject();
        juce::Array<var> inserts;
        for (auto& i : master.inserts)
            inserts.add (insertToVar (i));
        m->setProperty ("inserts", inserts);
        writeMixer (master, *m);
        o->setProperty ("master", var (m));
    }
    if (referenceFile.isNotEmpty())
    {
        o->setProperty ("referenceFile", referenceFile);
        o->setProperty ("referenceName", referenceName);
    }
    o->setProperty ("tracks", trackList);
    return var (o);
}

juce::Result SessionData::fromVar (const var& v, SessionData& result)
{
    if (v["application"].toString() != formatName || ! v["tracks"].isArray())
        return juce::Result::fail ("This isn't a 581 session.");

    if ((int) v["formatVersion"] > formatVersion)
        return juce::Result::fail ("This session was saved by a newer version of 581.");

    SessionData s;
    s.sampleRate   = (double) v["sampleRate"];
    s.masterDb     = (float) (double) v["masterDb"];
    s.recordOffset = (int) v["recordOffset"];
    s.bitDepth     = (int) v["bitDepth"];

    if (v.hasProperty ("tempo"))       // absent from the first version's files
    {
        s.tempo.bpm    = juce::jlimit (20.0, 400.0, (double) v["tempo"]);
        s.tempo.beats  = juce::jlimit (1, 32, (int) v["beats"]);
        s.tempo.unit   = juce::jlimit (1, 32, (int) v["beatUnit"]);
        s.metronome    = (bool) v["metronome"];
        s.countInBars  = juce::jlimit (0, 4, (int) v["countInBars"]);
        s.loopOn       = (bool) v["loopOn"];
        s.loop         = { (juce::int64) v["loopStart"], (juce::int64) v["loopEnd"] };
        s.snap         = (double) v["snap"];
    }

    if (auto* changes = v["tempoChanges"].getArray())
        for (auto& c : *changes)
            if (const int bar = (int) item (c, 0); bar > (s.tempoChanges.empty() ? 0 : s.tempoChanges.back().bar))
                s.tempoChanges.push_back ({ bar, { juce::jlimit (20.0, 400.0, (double) item (c, 1)), juce::jlimit (1, 32, (int) item (c, 2)), juce::jlimit (1, 32, (int) item (c, 3)) } });

    if (s.bitDepth != 16 && s.bitDepth != 24)
        s.bitDepth = 32;

    for (auto& tv : *v["tracks"].getArray())
    {
        TrackData t;
        t.id           = tv["id"].toString();
        t.name         = tv["name"].toString();
        t.gainDb       = (float) (double) tv["gainDb"];
        t.pan          = juce::jlimit (-1.0f, 1.0f, (float) (double) tv["pan"]);
        t.mute         = (bool) tv["mute"];
        t.solo         = (bool) tv["solo"];
        t.arm          = (bool) tv["arm"];
        t.monitor      = (bool) tv["monitor"];
        t.stereo       = (bool) tv["stereo"];
        t.inputChannel = juce::jmax (0, (int) tv["inputChannel"]);

        t.colour       = (juce::uint32) tv["colour"].toString().getHexValue64();

        if (t.id.isEmpty())
            t.id = juce::Uuid().toString();

        if (auto* list = tv["clips"].getArray())
            for (auto& cv : *list)
            {
                t.clips.push_back (clipFromVar (cv));
            }

        if (auto* list = tv["takes"].getArray())
            for (auto& kv : *list)
            {
                TakeData k { kv["id"].toString(), kv["name"].toString(), {} };
                if (auto* clips = kv["clips"].getArray())
                    for (auto& cv : *clips)
                        k.clips.push_back (clipFromVar (cv));
                t.takes.push_back (std::move (k));
            }

        if (auto* list = tv["inserts"].getArray())
            for (auto& iv : *list)
                t.inserts.push_back (insertFromVar (iv));

        readMixer (tv, t);
        t.isInstrument = tv["instrument"].isObject();
        if (t.isInstrument)
            t.instrument = insertFromVar (tv["instrument"]);

        s.tracks.push_back (std::move (t));
    }

    if (auto* list = v["master"]["inserts"].getArray())
        for (auto& iv : *list)
            s.master.inserts.push_back (insertFromVar (iv));
    readMixer (v["master"], s.master);
    s.referenceFile = v["referenceFile"].toString();
    s.referenceName = v["referenceName"].toString();
    s.master.isBus = s.master.isVca = false;

    s.assignIds();
    mix::tidy (s);
    result = std::move (s);
    return juce::Result::ok();
}

juce::Result SessionData::save (const juce::File& file) const { return writeJson (file, toVar()); }

juce::Result SessionData::load (const juce::File& file, SessionData& result)
{
    if (! file.existsAsFile())
        return juce::Result::fail ("Can't find " + file.getFullPathName());

    var v;
    if (auto r = juce::JSON::parse (file.loadFileAsString(), v); r.failed())
        return juce::Result::fail ("The session file is damaged: " + r.getErrorMessage());

    return fromVar (v, result);
}

juce::Result RecoveryJournal::save (const juce::File& file) const
{
    juce::Array<var> list;
    for (auto& t : takes)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("trackId", t.trackId);
        o->setProperty ("file", t.file);
        o->setProperty ("start", t.start);
        o->setProperty ("latency", t.latency);
        list.add (var (o));
    }

    auto* o = new juce::DynamicObject();
    o->setProperty ("sampleRate", sampleRate);
    o->setProperty ("loopStart", loop.start);
    o->setProperty ("loopEnd", loop.end);
    o->setProperty ("takes", list);
    return writeJson (file, var (o));
}

bool RecoveryJournal::load (const juce::File& file, RecoveryJournal& j)
{
    var v;
    if (! file.existsAsFile() || juce::JSON::parse (file.loadFileAsString(), v).failed() || ! v["takes"].isArray())
        return false;

    j.sampleRate = (double) v["sampleRate"];
    j.loop = { (juce::int64) v["loopStart"], (juce::int64) v["loopEnd"] };
    for (auto& t : *v["takes"].getArray())
        j.takes.push_back ({ t["trackId"].toString(), t["file"].toString(),
                             (juce::int64) t["start"], (int) t["latency"] });
    return true;
}
} // namespace sf
