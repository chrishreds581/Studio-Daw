#include "Session.h"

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
            auto* o = new juce::DynamicObject();
            o->setProperty ("file", c.file);
            o->setProperty ("start", c.start);
            o->setProperty ("sourceOffset", c.sourceOffset);
            o->setProperty ("length", c.length);
            clipList.add (var (o));
        }

        juce::Array<var> insertList;
        for (auto& i : t.inserts)
        {
            auto* p = new juce::DynamicObject();
            p->setProperty ("name", i.name);
            p->setProperty ("plugin", i.plugin);
            p->setProperty ("state", i.state);
            p->setProperty ("bypassed", i.bypassed);
            insertList.add (var (p));
        }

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
        o->setProperty ("inserts", insertList);
        o->setProperty ("clips", clipList);
        trackList.add (var (o));
    }

    auto* o = new juce::DynamicObject();
    o->setProperty ("application", formatName);
    o->setProperty ("formatVersion", formatVersion);
    o->setProperty ("sampleRate", sampleRate);
    o->setProperty ("masterDb", masterDb);
    o->setProperty ("recordOffset", recordOffset);
    o->setProperty ("bitDepth", bitDepth);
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
                t.clips.push_back ({ cv["file"].toString(), (juce::int64) cv["start"],
                                     (juce::int64) cv["sourceOffset"], (juce::int64) cv["length"] });

        if (auto* list = tv["inserts"].getArray())
            for (auto& iv : *list)
                t.inserts.push_back ({ iv["name"].toString(), iv["plugin"].toString(), iv["state"].toString(), (bool) iv["bypassed"] });

        s.tracks.push_back (std::move (t));
    }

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
    o->setProperty ("takes", list);
    return writeJson (file, var (o));
}

bool RecoveryJournal::load (const juce::File& file, RecoveryJournal& j)
{
    var v;
    if (! file.existsAsFile() || juce::JSON::parse (file.loadFileAsString(), v).failed() || ! v["takes"].isArray())
        return false;

    j.sampleRate = (double) v["sampleRate"];
    for (auto& t : *v["takes"].getArray())
        j.takes.push_back ({ t["trackId"].toString(), t["file"].toString(),
                             (juce::int64) t["start"], (int) t["latency"] });
    return true;
}
} // namespace sf
