#include "RigProcessor.h"
#include "RigEditor.h"

namespace sf::amps
{
namespace
{
struct Setting { const char* id; float value; };
struct FactoryBlock { const char* kind; const char* preset; bool on = true; std::vector<Setting> settings {}; };
struct FactoryRig { const char* name; std::vector<FactoryBlock> blocks; };

const std::vector<FactoryRig>& factory()
{
    static const std::vector<FactoryRig> rigs {
        { "Modern metal",       { { "581:drive", "Tighten an amp" }, { "581:amp", "Modern rhythm" }, { "581:eq", "Tight metal rhythm" }, { "581:delay", nullptr, false }, { "581:reverb", nullptr, false } } },
        { "Dual NAM, wide",     { { "581:drive", "Tighten an amp", false }, { "581:dualamp", "Wide stereo" }, { "581:eq", nullptr }, { "581:delay", nullptr, false }, { "581:reverb", nullptr, false } } },
        { "Dual NAM, tight",    { { "581:gate", nullptr }, { "581:drive", "Tighten an amp" }, { "581:dualamp", "Tight rhythm" }, { "581:proeq", nullptr } } },
        { "Low tuned djent",    { { "581:drive", "Tighten an amp" }, { "581:amp", "Low tuned djent" }, { "581:proeq", nullptr } } },
        { "Shred lead",         { { "581:wah", "Pedal", false }, { "581:drive", "Tighten an amp" }, { "581:amp", "Rock lead" }, { "581:delay", nullptr, true, { { "mix", 18.0f } } }, { "581:reverb", nullptr, true, { { "mix", 14.0f } } } } },
        { "Black metal",        { { "581:amp", "Black metal" }, { "581:reverb", nullptr, true, { { "mix", 22.0f } } } } },
        { "Doom",               { { "581:drive", "Tighten an amp", true, { { "typ", 3.0f }, { "drv", 6.0f } } }, { "581:amp", "Doom" }, { "581:reverb", nullptr, true, { { "mix", 12.0f } } } } },
        { "Classic crunch",     { { "581:drive", "Tighten an amp", false }, { "581:amp", "Classic crunch" }, { "581:delay", nullptr, false }, { "581:reverb", nullptr, true, { { "mix", 12.0f } } } } },
        { "Clean chorus",       { { "581:opto", nullptr }, { "581:amp", "Glassy clean" }, { "581:mod", "Lush chorus" }, { "581:delay", nullptr, true, { { "mix", 14.0f } } }, { "581:reverb", nullptr, true, { { "mix", 20.0f } } } } },
        { "Edge of breakup",    { { "581:amp", "Edge of breakup" }, { "581:reverb", nullptr, true, { { "mix", 15.0f } } } } },
        { "Metal bass",         { { "581:bass", "Modern metal" }, { "581:buscomp", nullptr, false } } },
        { "Empty",              {} } };
    return rigs;
}

const juce::PluginDescription* describe (const juce::String& kind)
{
    for (auto& d : RigProcessor::getKinds())
        if (d.fileOrIdentifier == kind) return &d;
    return nullptr;
}

/** How quickly the sound dips and returns when blocks change places. */
constexpr double dip = 0.012;
} // namespace

RigProcessor::RigProcessor()
    : AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo()).withOutput ("Out", juce::AudioChannelSet::stereo()))
{
    const auto id = [] (const juce::String& s) { return juce::ParameterID { s, 1 }; };
    // By itself, a guitar is nearly always in the interface's first input.
    addParameter (source = new juce::AudioParameterChoice (id ("source"), "Input from", { "Stereo", "Input 1", "Input 2" }, wrapperType == wrapperType_Standalone ? 1 : 0));
    addParameter (input = new juce::AudioParameterFloat (id ("input"), "Input", { -24.0f, 24.0f }, 0.0f));
    addParameter (output = new juce::AudioParameterFloat (id ("output"), "Output", { -48.0f, 12.0f }, 0.0f));
    addParameter (tempo = new juce::AudioParameterFloat (id ("tempo"), "Tempo", { 40.0f, 260.0f }, 120.0f));
    for (int i = 0; i < most; ++i)
        addParameter (on[i] = new juce::AudioParameterBool (id ("on" + juce::String (i + 1)), "Block " + juce::String (i + 1) + " on", true));
    work.setSize (2, PluginSlot::maxBlock);
    loadFactoryRig (0);
    startTimerHz (12);
}

RigProcessor::~RigProcessor()
{
    stopTimer();
    delete live;
    delete next.load();
    delete old.load();
}

const std::vector<juce::PluginDescription>& RigProcessor::getKinds()
{
    static const auto kinds = [] { return getBuiltInEffects(); }();
    return kinds;
}

std::shared_ptr<PluginSlot> RigProcessor::make (const juce::String& kind)
{
    const auto* d = describe (kind);
    if (d == nullptr) return {};
    juce::String error;
    auto s = PluginSlot::create (createBuiltInEffect (*d), rate, false, error);
    if (s != nullptr) s->getPlugin().setPlayHead (&head);
    return s;
}

static RigProcessor::Block blockFrom (const juce::String& kind, std::shared_ptr<PluginSlot> s)
{
    const auto* d = describe (kind);
    return { kind, d->name.fromFirstOccurrenceOf ("581 ", false, false), d->category, std::move (s) };
}

bool RigProcessor::add (const juce::String& kind, int at)
{
    if ((int) blocks.size() >= most) return false;
    auto s = make (kind);
    if (s == nullptr) return false;
    at = juce::jlimit (0, (int) blocks.size(), at);
    auto all = blocks;
    all.insert (all.begin() + at, blockFrom (kind, std::move (s)));
    std::vector<bool> lit;
    for (int i = 0; i < (int) blocks.size(); ++i) lit.push_back (isOn (i));
    lit.insert (lit.begin() + at, true);
    setAll (std::move (all), lit, rigName);
    return true;
}

void RigProcessor::remove (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) blocks.size())) return;
    auto all = blocks;
    all.erase (all.begin() + index);
    std::vector<bool> lit;
    for (int i = 0; i < (int) blocks.size(); ++i) if (i != index) lit.push_back (isOn (i));
    setAll (std::move (all), lit, rigName);
}

void RigProcessor::move (int from, int to)
{
    const int count = (int) blocks.size();
    if (! juce::isPositiveAndBelow (from, count) || ! juce::isPositiveAndBelow (to, count) || from == to) return;
    auto all = blocks;
    std::vector<bool> lit;
    for (int i = 0; i < count; ++i) lit.push_back (isOn (i));
    const auto b = all[(size_t) from];
    const bool l = lit[(size_t) from];
    all.erase (all.begin() + from);
    lit.erase (lit.begin() + from);
    all.insert (all.begin() + to, b);
    lit.insert (lit.begin() + to, l);
    setAll (std::move (all), lit, rigName);
}

void RigProcessor::setOn (int index, bool lit)
{
    if (juce::isPositiveAndBelow (index, most)) on[index]->setValueNotifyingHost (lit ? 1.0f : 0.0f);
}

void RigProcessor::setAll (std::vector<Block> all, const std::vector<bool>& lit, const juce::String& name)
{
    blocks = std::move (all);
    rigName = name;
    for (int i = 0; i < most; ++i) setOn (i, i >= (int) lit.size() || lit[(size_t) i]);
    ++version;
    handOver();
    settleLatency();
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

void RigProcessor::handOver()
{
    delete old.exchange (nullptr);
    auto chain = std::make_unique<Chain>();
    for (auto& b : blocks) chain->push_back (b.slot);
    chain->reserve (most);
    delete next.exchange (chain.release());
}

void RigProcessor::settleLatency()
{
    int total = 0;
    for (auto& b : blocks) { b.slot->refreshLatency(); total += b.slot->getLatency(); }
    if (total != getLatencySamples()) setLatencySamples (total);
}

void RigProcessor::timerCallback()
{
    delete old.exchange (nullptr);
    bool edited = false;
    for (auto& b : blocks) edited = b.slot->takeEdited() || edited;
    if (! edited) return;
    settleLatency();
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));       // so the DAW knows to save
}

//==============================================================================
bool RigProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
    const auto fine = [] (const juce::AudioChannelSet& s) { return s == juce::AudioChannelSet::mono() || s == juce::AudioChannelSet::stereo(); };
    return fine (in) && fine (out);
}

void RigProcessor::prepareToPlay (double r, int)
{
    rate = r;
    if (auto* fresh = next.exchange (nullptr)) { delete live; live = fresh; }
    delete old.exchange (nullptr);
    for (auto& b : blocks) b.slot->prepare (r);
    fade = 1.0f;
    inGain = juce::Decibels::decibelsToGain (input->get());
    outGain = juce::Decibels::decibelsToGain (output->get());
    settleLatency();
}

juce::Optional<juce::AudioPlayHead::PositionInfo> RigProcessor::Tempo::getPosition() const
{
    PositionInfo info;
    if (auto* host = owner.getPlayHead())
        if (const auto p = host->getPosition()) info = *p;
    if (! info.getBpm().hasValue() || ! (*info.getBpm() > 0.0)) info.setBpm ((double) owner.tempo->get());
    return info;
}

void RigProcessor::processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&)
{
    const juce::ScopedNoDenormals noDenormals;
    const int ins = getTotalNumInputChannels(), outs = getTotalNumOutputChannels(), from = source->getIndex();
    const float in1 = juce::Decibels::decibelsToGain (input->get()), out1 = juce::Decibels::decibelsToGain (output->get(), -47.9f);
    const bool quiet = tuner.muteOutput.load (std::memory_order_relaxed);
    const float step = (float) (1.0 / (dip * rate));

    for (int at = 0; at < b.getNumSamples();)
    {
        const int n = juce::jmin (PluginSlot::maxBlock, b.getNumSamples() - at);
        float* l = work.getWritePointer (0);
        float* r = work.getWritePointer (1);
        const int first = ins > 1 && from == 2 ? 1 : 0, second = ins > 1 && from != 1 ? 1 : 0;
        if (ins > 0)
        {
            std::copy (b.getReadPointer (first, at), b.getReadPointer (first, at) + n, l);
            std::copy (b.getReadPointer (second, at), b.getReadPointer (second, at) + n, r);
        }
        else work.clear();

        if (tuner.channel.load (std::memory_order_relaxed) >= 0)
            tuner.push (l, n);

        const float glide = 1.0f - std::exp (-(float) n / (0.02f * (float) rate));
        const auto ramp = [&] (float& now, float target)
        {
            const float was = now;
            now += (target - now) * glide;
            for (int i = 0; i < n; ++i) { const float g = was + (now - was) * (float) (i + 1) / (float) n; l[i] *= g; r[i] *= g; }
        };
        const auto measure = [&] (int which)
        {
            for (int c = 0; c < 2; ++c)
                if (const float p = work.getMagnitude (c, 0, n); p > peaks[which][c].load (std::memory_order_relaxed)) peaks[which][c].store (p, std::memory_order_relaxed);
        };
        ramp (inGain, in1);
        measure (0);

        // A new chain is let in during a short dip.
        bool waiting = next.load (std::memory_order_acquire) != nullptr && old.load (std::memory_order_relaxed) == nullptr;
        if (waiting && fade <= 0.0f)
        {
            old.store (live, std::memory_order_release);
            live = next.exchange (nullptr, std::memory_order_acquire);
            waiting = false;
        }
        if (live != nullptr)
            for (size_t i = 0; i < live->size(); ++i)
            {
                auto& s = *(*live)[i];
                if (! waiting) s.bypassed.store (! on[i]->get(), std::memory_order_relaxed);
                s.process (l, r, n);
            }
        ramp (outGain, quiet ? 0.0f : out1);
        const float target = waiting && fade > 0.0f ? 0.0f : 1.0f;
        for (int i = 0; i < n; ++i)
        {
            fade = target > fade ? juce::jmin (target, fade + step) : juce::jmax (target, fade - step);
            l[i] *= fade;
            r[i] *= fade;
        }
        measure (1);

        if (outs > 1)
        {
            b.copyFrom (0, at, l, n);
            b.copyFrom (1, at, r, n);
            for (int c = 2; c < b.getNumChannels(); ++c) b.clear (c, at, n);
        }
        else if (outs == 1)
        {
            b.copyFrom (0, at, l, n, 0.5f);
            b.addFrom (0, at, r, n, 0.5f);
        }
        at += n;
    }
}

//==============================================================================
std::unique_ptr<juce::XmlElement> RigProcessor::toXml (bool whole)
{
    auto xml = std::make_unique<juce::XmlElement> ("RIG581");
    xml->setAttribute ("version", 1);
    xml->setAttribute ("name", rigName);
    xml->setAttribute ("tempo", (double) tempo->get());
    if (whole)                                               // these belong to the room, not the rig
    {
        xml->setAttribute ("source", source->getIndex());
        xml->setAttribute ("input", (double) input->get());
        xml->setAttribute ("output", (double) output->get());
    }
    for (int i = 0; i < (int) blocks.size(); ++i)
    {
        auto* e = xml->createNewChildElement ("BLOCK");
        e->setAttribute ("kind", blocks[(size_t) i].kind);
        e->setAttribute ("on", isOn (i));
        juce::MemoryBlock state;
        blocks[(size_t) i].slot->getPlugin().getStateInformation (state);
        e->addTextElement (juce::Base64::toBase64 (state.getData(), state.getSize()));
    }
    return xml;
}

juce::Result RigProcessor::fromXml (const juce::XmlElement& xml)
{
    if (! xml.hasTagName ("RIG581"))
        return juce::Result::fail ("That isn't a 581 rig.");
    std::vector<Block> all;
    std::vector<bool> lit;
    int unknown = 0;
    for (auto* e : xml.getChildWithTagNameIterator ("BLOCK"))
    {
        if ((int) all.size() >= most) break;
        auto s = make (e->getStringAttribute ("kind"));
        if (s == nullptr) { ++unknown; continue; }
        juce::MemoryOutputStream m;
        if (juce::Base64::convertFromBase64 (m, e->getAllSubText()) && m.getDataSize() > 0)
        {
            s->getPlugin().setStateInformation (m.getData(), (int) m.getDataSize());
            s->prepare (rate);
        }
        all.push_back (blockFrom (e->getStringAttribute ("kind"), std::move (s)));
        lit.push_back (e->getBoolAttribute ("on", true));
    }
    const auto put = [&] (juce::RangedAudioParameter* p, const char* name)
    {
        if (xml.hasAttribute (name) && std::isfinite (xml.getDoubleAttribute (name)))
            p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, p->convertTo0to1 ((float) xml.getDoubleAttribute (name))));
    };
    put (tempo, "tempo");
    put (source, "source");
    put (input, "input");
    put (output, "output");
    setAll (std::move (all), lit, xml.getStringAttribute ("name"));
    return unknown == 0 ? juce::Result::ok() : juce::Result::fail ("This rig was made by a newer version. " + juce::String (unknown) + " of its effects had to be left out.");
}

void RigProcessor::getStateInformation (juce::MemoryBlock& m) { copyXmlToBinary (*toXml (true), m); }
void RigProcessor::setStateInformation (const void* d, int size)
{
    if (const auto xml = getXmlFromBinary (d, size)) fromXml (*xml);
}

juce::File RigProcessor::getRigFolder() { return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("581").getChildFile ("Rigs"); }

juce::Result RigProcessor::saveRig (const juce::File& f)
{
    if (const auto r = f.getParentDirectory().createDirectory(); r.failed()) return r;
    const auto before = rigName;
    rigName = f.getFileNameWithoutExtension();
    juce::TemporaryFile temp (f);
    if (toXml (false)->writeTo (temp.getFile()) && temp.overwriteTargetFileWithTemporary()) return juce::Result::ok();
    rigName = before;
    return juce::Result::fail ("The rig couldn't be saved to " + f.getFullPathName() + ".");
}

juce::Result RigProcessor::loadRig (const juce::File& f)
{
    const auto xml = juce::parseXML (f);
    if (xml == nullptr) return juce::Result::fail (f.getFileName() + " isn't a 581 rig, or it is damaged.");
    const auto r = fromXml (*xml);
    if (xml->hasTagName ("RIG581")) rigName = f.getFileNameWithoutExtension();
    return r;
}

juce::StringArray RigProcessor::getFactoryRigs()
{
    juce::StringArray names;
    for (auto& r : factory()) names.add (r.name);
    return names;
}

void RigProcessor::loadFactoryRig (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) factory().size())) return;
    const auto& rig = factory()[(size_t) index];
    std::vector<Block> all;
    std::vector<bool> lit;
    for (auto& f : rig.blocks)
    {
        auto s = make (f.kind);
        jassert (s != nullptr);
        if (s == nullptr) continue;
        auto& p = s->getPlugin();
        for (int i = 0; f.preset != nullptr && i < p.getNumPrograms(); ++i)
            if (p.getProgramName (i) == f.preset) p.setCurrentProgram (i);
        for (auto& [id, value] : f.settings)
            for (auto* each : p.getParameters())
                if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (each); ranged != nullptr && ranged->getParameterID() == id)
                    ranged->setValueNotifyingHost (ranged->convertTo0to1 (value));
        s->prepare (rate);
        all.push_back (blockFrom (f.kind, std::move (s)));
        lit.push_back (f.on);
    }
    setAll (std::move (all), lit, rig.name);
}

juce::AudioProcessorEditor* RigProcessor::createEditor() { return new RigEditor (*this); }
} // namespace sf::amps

#if ! SF_AMPS_IN_TESTS
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new sf::amps::RigProcessor(); }
#endif
