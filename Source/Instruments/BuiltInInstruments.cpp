#include "BuiltInInstruments.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <random>

namespace sf
{
namespace
{
constexpr double twoPi = juce::MathConstants<double>::twoPi;
double keyToHz (double key) { return 440.0 * std::pow (2.0, (key - 69.0) / 12.0); }

//==============================================================================
struct ParamSpec
{
    const char* id;
    const char* name;
    const char* group;
    float min, max, value;
    float centre = 0.0f;               // skew midpoint, 0 for linear
    const char* choices = nullptr;     // "A|B|C"
};

struct Preset { const char* name; std::vector<std::pair<const char*, float>> values; };

/** Parameters, presets, saving and sample-accurate MIDI splitting shared by every built-in instrument. */
class BuiltIn : public juce::AudioPluginInstance
{
public:
    BuiltIn (const juce::PluginDescription& d, std::vector<ParamSpec> s, std::vector<Preset> p)
        : AudioPluginInstance (BusesProperties().withOutput ("Out", juce::AudioChannelSet::stereo())),
          specs (std::move (s)), presets (std::move (p)), description (d)
    {
        for (auto& spec : specs)
        {
            const juce::ParameterID id { spec.id, 1 };
            if (spec.choices != nullptr)
            {
                addHostedParameter (std::make_unique<juce::AudioParameterChoice> (id, spec.name, juce::StringArray::fromTokens (spec.choices, "|", {}), (int) spec.value));
            }
            else
            {
                juce::NormalisableRange<float> range (spec.min, spec.max);
                if (spec.centre > 0.0f)
                    range.setSkewForCentre (spec.centre);
                addHostedParameter (std::make_unique<juce::AudioParameterFloat> (id, spec.name, range, spec.value));
            }
        }
        if (! presets.empty())
            setCurrentProgram (0);
    }

    const std::vector<ParamSpec> specs;
    const std::vector<Preset> presets;

    /** Current value in the parameter's own units. */
    float get (int index) const noexcept
    {
        auto* p = getParameters().getUnchecked (index);
        if (auto* f = dynamic_cast<juce::AudioParameterFloat*> (p))
            return f->get();
        return (float) static_cast<juce::AudioParameterChoice*> (p)->getIndex();
    }

    const juce::String getName() const override                { return description.name; }
    void fillInPluginDescription (juce::PluginDescription& d) const override { d = description; }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override { return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo(); }
    double getTailLengthSeconds() const override               { return 2.0; }
    bool acceptsMidi() const override                          { return true; }
    bool producesMidi() const override                         { return false; }
    bool hasEditor() const override                            { return true; }
    juce::AudioProcessorEditor* createEditor() override;
    int getNumPrograms() override                              { return juce::jmax (1, (int) presets.size()); }
    int getCurrentProgram() override                           { return program; }
    const juce::String getProgramName (int i) override         { return juce::isPositiveAndBelow (i, (int) presets.size()) ? presets[(size_t) i].name : ""; }
    void changeProgramName (int, const juce::String&) override {}

    void setCurrentProgram (int i) override
    {
        if (! juce::isPositiveAndBelow (i, (int) presets.size()))
            return;
        program = i;
        for (int p = 0; p < (int) specs.size(); ++p)
        {
            float v = specs[(size_t) p].value;
            for (auto& [id, value] : presets[(size_t) i].values)
                if (juce::String (id) == specs[(size_t) p].id)
                    v = value;
            setPlain (p, v);
        }
    }

    void getStateInformation (juce::MemoryBlock& m) override
    {
        juce::XmlElement xml ("STATE");
        xml.setAttribute ("program", program);
        for (int p = 0; p < (int) specs.size(); ++p)
            xml.setAttribute (specs[(size_t) p].id, (double) get (p));
        saveExtra (xml);
        copyXmlToBinary (xml, m);
    }

    void setStateInformation (const void* d, int size) override
    {
        if (const auto xml = getXmlFromBinary (d, size))
        {
            program = xml->getIntAttribute ("program");
            for (int p = 0; p < (int) specs.size(); ++p)
                setPlain (p, (float) xml->getDoubleAttribute (specs[(size_t) p].id, specs[(size_t) p].value));
            loadExtra (*xml);
        }
    }

    void prepareToPlay (double r, int) override { rate = r; reset(); }

    using juce::AudioPluginInstance::processBlock;
    void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer& midi) override
    {
        b.clear();
        update();
        int at = 0;
        for (const auto m : midi)
        {
            const int to = juce::jlimit (at, b.getNumSamples(), m.samplePosition);
            if (to > at)
                render (b.getWritePointer (0) + at, b.getWritePointer (1) + at, to - at);
            at = to;

            const int type = m.data[0] & 0xf0, a = m.numBytes > 1 ? m.data[1] : 0, v = m.numBytes > 2 ? m.data[2] : 0;
            if (type == 0x90 && v > 0)                                  noteOn (a, (float) v / 127.0f);
            else if (type == 0x80 || type == 0x90)                      noteOff (a);
            else if (type == 0xe0)                                      bend = (float) (((v << 7) | a) - 8192) / 8192.0f * 2.0f;
            else if (type == 0xb0 && a == 64)                           setPedal (v >= 64);
            else if (type == 0xb0 && a == 1)                            wheel = (float) v / 127.0f;
            else if (type == 0xb0 && (a == 120 || a == 123))            { setPedal (false); allOff(); }
        }
        if (at < b.getNumSamples())
            render (b.getWritePointer (0) + at, b.getWritePointer (1) + at, b.getNumSamples() - at);
    }

protected:
    virtual void update() noexcept = 0;                                 // read parameters, once per block
    virtual void render (float* l, float* r, int n) noexcept = 0;       // adds to a cleared buffer
    virtual void noteOn (int key, float velocity) noexcept = 0;
    virtual void noteOff (int key) noexcept = 0;
    virtual void allOff() noexcept = 0;
    virtual void setPedal (bool) noexcept {}
    virtual void saveExtra (juce::XmlElement&) {}
    virtual void loadExtra (const juce::XmlElement&) {}

    double rate = 48000.0;
    float bend = 0.0f, wheel = 0.0f;

private:
    void setPlain (int i, float v)
    {
        auto* p = static_cast<juce::RangedAudioParameter*> (getParameters()[i]);
        p->setValueNotifyingHost (p->convertTo0to1 (v));
    }

    const juce::PluginDescription description;
    int program = 0;
};

//==============================================================================
/** Exponential attack-decay-sustain-release envelope. */
struct Envelope
{
    enum class Stage { idle, attack, decay, release } stage = Stage::idle;
    float level = 0.0f, attackStep = 0.01f, decayCoeff = 0.99f, sustain = 1.0f, releaseCoeff = 0.99f;

    void set (float a, float d, float s, float r, double rate) noexcept
    {
        attackStep = (float) (1.0 / (juce::jmax (0.001f, a) * rate));
        decayCoeff = (float) std::exp (-4.6 / (juce::jmax (0.002f, d) * rate));
        releaseCoeff = (float) std::exp (-4.6 / (juce::jmax (0.005f, r) * rate));
        sustain = s;
    }
    void start() noexcept   { stage = Stage::attack; }
    void release() noexcept { if (stage != Stage::idle) stage = Stage::release; }

    float next() noexcept
    {
        switch (stage)
        {
            case Stage::attack:  if ((level += attackStep) >= 1.0f) { level = 1.0f; stage = Stage::decay; } break;
            case Stage::decay:   level = sustain + (level - sustain) * decayCoeff; break;
            case Stage::release: if ((level *= releaseCoeff) < 1.0e-4f) { level = 0.0f; stage = Stage::idle; } break;
            case Stage::idle:    break;
        }
        return level;
    }
    bool active() const noexcept { return stage != Stage::idle; }
};

/** Voice allocation, sustain pedal and stealing. Voice needs key, down, order, amp (an Envelope). */
template <typename Voice, size_t count>
struct Voices
{
    std::array<Voice, count> voices;
    juce::uint32 counter = 0;
    bool pedal = false;

    Voice& allocate (int key) noexcept
    {
        Voice* best = nullptr;
        for (auto& v : voices)
            if (v.amp.active() && v.key == key)
                best = &v;                                       // retrigger the same note
        if (best == nullptr)
            for (auto& v : voices)
                if (! v.amp.active()) { best = &v; break; }
        if (best == nullptr)
        {
            best = &voices[0];
            for (auto& v : voices)                               // steal: released first, then oldest
                if (std::pair (v.down, v.order) < std::pair (best->down, best->order))
                    best = &v;
        }
        best->key = key;
        best->down = true;
        best->order = ++counter;
        return *best;
    }
    void noteOff (int key) noexcept
    {
        for (auto& v : voices)
            if (v.key == key && v.down) { v.down = false; if (! pedal) v.amp.release(); }
    }
    void setPedal (bool on) noexcept
    {
        pedal = on;
        if (! on)
            for (auto& v : voices)
                if (! v.down) v.amp.release();
    }
    void allOff() noexcept { for (auto& v : voices) { v.down = false; v.amp.release(); } }
    void kill() noexcept   { for (auto& v : voices) v = {}; }
};

//==============================================================================
/** Two band-limited oscillators, sub and noise through a resonant low-pass with its own envelope. */
class Synth final : public BuiltIn
{
public:
    enum { wave1, wave2, detune, semi2, mix, sub, noise, cutoff, reso, envAmount, fa, fd, fs, fr, a, d, s, r, glide, mono, vibrato, width, drive, level };

    explicit Synth (const juce::PluginDescription& desc) : BuiltIn (desc, {
        { "wave1", "Wave 1", "Oscillators", 0, 3, 0, 0, "Saw|Square|Triangle|Sine" },
        { "wave2", "Wave 2", "Oscillators", 0, 3, 0, 0, "Saw|Square|Triangle|Sine" },
        { "detune", "Detune", "Oscillators", 0, 50, 8 }, { "semi2", "Pitch 2", "Oscillators", -24, 24, 0 },
        { "mix", "Mix", "Oscillators", 0, 1, 0.5f }, { "sub", "Sub", "Oscillators", 0, 1, 0 }, { "noise", "Noise", "Oscillators", 0, 1, 0 },
        { "cutoff", "Cutoff", "Filter", 30, 18000, 6000, 1200 }, { "reso", "Resonance", "Filter", 0, 1, 0.15f },
        { "envAmount", "Envelope", "Filter", 0, 6, 1.5f }, { "fa", "Attack", "Filter", 0.001f, 4, 0.005f, 0.3f }, { "fd", "Decay", "Filter", 0.01f, 6, 0.4f, 0.8f },
        { "fs", "Sustain", "Filter", 0, 1, 0.4f }, { "fr", "Release", "Filter", 0.01f, 6, 0.4f, 0.8f },
        { "a", "Attack", "Amp", 0.001f, 4, 0.004f, 0.3f }, { "d", "Decay", "Amp", 0.01f, 6, 0.5f, 0.8f }, { "s", "Sustain", "Amp", 0, 1, 0.8f }, { "r", "Release", "Amp", 0.01f, 6, 0.3f, 0.8f },
        { "glide", "Glide", "Play", 0, 0.5f, 0, 0.08f }, { "mono", "Voices", "Play", 0, 1, 0, 0, "Poly|Mono" }, { "vibrato", "Vibrato", "Play", 0, 1, 0 },
        { "width", "Width", "Play", 0, 1, 0.5f }, { "drive", "Drive", "Play", 0, 1, 0 }, { "level", "Level", "Play", -36, 6, -10 } },
      { { "Saw Lead",     { { "mono", 1 }, { "glide", 0.05f }, { "detune", 12 }, { "cutoff", 7000 }, { "vibrato", 0.15f }, { "drive", 0.3f } } },
        { "Finger Bass",  { { "wave1", 2 }, { "wave2", 0 }, { "mix", 0.35f }, { "semi2", -12 }, { "sub", 0.6f }, { "cutoff", 350 }, { "envAmount", 2.6f }, { "fd", 0.25f }, { "fs", 0.15f }, { "s", 0.7f }, { "r", 0.08f }, { "width", 0 }, { "detune", 2 }, { "level", -6 } } },
        { "Pick Bass",    { { "wave1", 0 }, { "wave2", 1 }, { "mix", 0.3f }, { "semi2", -12 }, { "sub", 0.4f }, { "cutoff", 500 }, { "envAmount", 3.6f }, { "fd", 0.18f }, { "fs", 0.2f }, { "s", 0.6f }, { "r", 0.06f }, { "width", 0 }, { "detune", 3 }, { "drive", 0.45f }, { "level", -8 } } },
        { "Warm Pad",     { { "detune", 16 }, { "cutoff", 1400 }, { "envAmount", 1 }, { "fa", 1.2f }, { "fd", 2 }, { "a", 0.9f }, { "s", 0.9f }, { "r", 1.8f }, { "width", 1 }, { "vibrato", 0.08f }, { "level", -13 } } },
        { "Pluck",        { { "wave2", 1 }, { "semi2", 12 }, { "mix", 0.3f }, { "cutoff", 700 }, { "envAmount", 4 }, { "fd", 0.18f }, { "fs", 0 }, { "d", 0.45f }, { "s", 0 }, { "r", 0.3f }, { "level", -7 } } },
        { "Organ",        { { "wave1", 3 }, { "wave2", 3 }, { "semi2", 12 }, { "mix", 0.45f }, { "sub", 0.5f }, { "detune", 1 }, { "cutoff", 12000 }, { "envAmount", 0 }, { "s", 1 }, { "r", 0.05f }, { "vibrato", 0.1f } } },
        { "Dark Strings", { { "detune", 22 }, { "cutoff", 2400 }, { "envAmount", 0.5f }, { "a", 0.35f }, { "s", 1 }, { "r", 0.8f }, { "width", 1 }, { "vibrato", 0.12f }, { "level", -13 } } } }) {}

    void reset() override { v.kill(); lastPitch = -1.0; lfo = 0.0; }

private:
    struct Voice
    {
        Envelope amp, filter;
        int key = 0;
        bool down = false;
        juce::uint32 order = 0;
        float velocity = 0.0f;
        double pitch = 60.0, phase[4] {}, subPhase = 0.0;
        float z1[2] {}, z2[2] {};
    };

    // Rounds off the steps that would otherwise alias.
    static double blep (double t, double dt) noexcept
    {
        if (t < dt)       { t /= dt; return t + t - t * t - 1.0; }
        if (t > 1.0 - dt) { t = (t - 1.0) / dt; return t * t + t + t + 1.0; }
        return 0.0;
    }
    static double oscillator (int wave, double p, double dt) noexcept
    {
        switch (wave)
        {
            case 0:  return 2.0 * p - 1.0 - blep (p, dt);
            case 1:  { const double q = p < 0.5 ? p + 0.5 : p - 0.5; return (p < 0.5 ? 1.0 : -1.0) + blep (p, dt) - blep (q, dt); }
            case 2:  return 1.0 - 4.0 * std::abs (p - 0.5);
            default: return std::sin (twoPi * p);
        }
    }

    void update() noexcept override
    {
        for (int i = 0; i < numValues; ++i) p[(size_t) i] = get (i);
        for (auto& voice : v.voices)
        {
            voice.amp.set (p[a], p[d], p[s], p[r], rate);
            voice.filter.set (p[fa], p[fd], p[fs], p[fr], rate);
        }
        gain = juce::Decibels::decibelsToGain (p[level]);
        glideCoeff = p[glide] > 0.001f ? std::exp (-1.0 / (p[glide] * rate)) : 0.0;
    }

    void noteOn (int key, float velocity) noexcept override
    {
        const bool legato = p[mono] > 0.5f && v.voices[0].down;
        auto& voice = p[mono] > 0.5f ? v.voices[0] : v.allocate (key);
        if (p[mono] > 0.5f)
        {
            if (heldCount < (int) held.size()) held[(size_t) heldCount++] = key;
            voice.key = key;
            voice.down = true;
        }
        voice.velocity = velocity;
        if (! voice.amp.active() && ! legato)
            voice.pitch = lastPitch >= 0.0 && glideCoeff > 0.0 ? lastPitch : key;
        else if (glideCoeff <= 0.0)
            voice.pitch = key;
        lastPitch = key;
        if (! legato)
        {
            voice.amp.start();
            voice.filter.start();
        }
    }

    void noteOff (int key) noexcept override
    {
        if (p[mono] <= 0.5f)
        {
            for (auto& voice : v.voices)
                if (voice.key == key && voice.down && ! v.pedal)
                    voice.filter.release();
            return v.noteOff (key);
        }
        heldCount = (int) (std::remove (held.begin(), held.begin() + heldCount, key) - held.begin());
        auto& voice = v.voices[0];
        if (heldCount > 0)
        {
            voice.key = held[(size_t) (heldCount - 1)];      // back to the note still held, as a lead player expects
            if (glideCoeff <= 0.0) voice.pitch = voice.key;
            lastPitch = voice.key;
        }
        else
        {
            voice.down = false;
            voice.amp.release();
            voice.filter.release();
        }
    }
    void allOff() noexcept override           { heldCount = 0; v.allOff(); }
    void setPedal (bool on) noexcept override { v.setPedal (on); }

    void render (float* l, float* right, int n) noexcept override
    {
        const double detuneRatio = std::pow (2.0, p[detune] / 2400.0), vib = p[vibrato] * 0.35 + wheel * 0.5;
        const float spread = p[width] * 0.5f, k = 2.0f - 1.9f * p[reso];
        const float push = 1.0f + p[drive] * 8.0f, trim = 1.0f / std::sqrt (push);

        for (auto& voice : v.voices)
        {
            if (! voice.amp.active())
                continue;

            double phase = lfo;
            float g = 0, a1 = 0, a2 = 0, a3 = 0;
            double step1 = 0, step2 = 0;

            for (int i = 0; i < n; ++i)
            {
                const float env = voice.filter.next(), amp = voice.amp.next();
                voice.pitch = voice.key + (voice.pitch - voice.key) * glideCoeff;

                if ((i & 7) == 0)                          // pitch and filter move slowly enough to update every 8 samples
                {
                    const double pitch = voice.pitch + bend + vib * std::sin (twoPi * phase);
                    step1 = keyToHz (pitch) / rate;
                    step2 = keyToHz (pitch + p[semi2]) / rate;
                    const double hz = p[cutoff] * std::pow (2.0, env * p[envAmount] * (0.4f + 0.6f * voice.velocity) + (voice.key - 60) / 24.0);
                    g = (float) std::tan (juce::MathConstants<double>::pi * juce::jlimit (20.0, rate * 0.45, hz) / rate);
                    a1 = 1.0f / (1.0f + g * (g + k));
                    a2 = g * a1;
                    a3 = g * a2;
                    phase += 8.0 * 5.5 / rate;
                }

                const float common = p[sub] * (float) std::sin (twoPi * voice.subPhase) + p[noise] * (random.nextFloat() * 2.0f - 1.0f) * 0.7f;
                voice.subPhase = std::fmod (voice.subPhase + step1 * 0.5, 1.0);

                float out[2];
                for (int ch = 0; ch < 2; ++ch)
                {
                    const double ratio = ch == 0 ? detuneRatio : 1.0 / detuneRatio;
                    const double d1 = juce::jmin (0.45, step1 * ratio), d2 = juce::jmin (0.45, step2 / ratio);
                    auto& p1 = voice.phase[ch];
                    auto& p2 = voice.phase[2 + ch];
                    const float x = (float) (oscillator ((int) p[wave1], p1, d1) * (1.0f - p[mix]) + oscillator ((int) p[wave2], p2, d2) * p[mix]) + common;
                    p1 = std::fmod (p1 + d1, 1.0);
                    p2 = std::fmod (p2 + d2, 1.0);

                    // State-variable low-pass
                    const float v3 = x - voice.z2[ch], v1 = a1 * voice.z1[ch] + a2 * v3, v2 = voice.z2[ch] + a2 * voice.z1[ch] + a3 * v3;
                    voice.z1[ch] = 2.0f * v1 - voice.z1[ch];
                    voice.z2[ch] = 2.0f * v2 - voice.z2[ch];
                    out[ch] = push > 1.001f ? std::tanh (v2 * push) * trim : v2;
                }

                const float loud = amp * gain * (0.35f + 0.65f * voice.velocity);
                l[i]     += loud * (out[0] * (0.5f + spread) + out[1] * (0.5f - spread));
                right[i] += loud * (out[1] * (0.5f + spread) + out[0] * (0.5f - spread));
            }
        }
        lfo = std::fmod (lfo + n * 5.5 / rate, 1.0);
    }

    static constexpr int numValues = level + 1;
    std::array<float, numValues> p {};
    Voices<Voice, 16> v;
    std::array<int, 32> held {};
    int heldCount = 0;
    double lastPitch = -1.0, glideCoeff = 0.0, lfo = 0.0;
    float gain = 0.3f;
    juce::Random random;
};

//==============================================================================
/** Two FM pairs: a warm body whose brightness follows how hard you play, and a short metallic tine. */
class ElectricPiano final : public BuiltIn
{
public:
    enum { bark, tine, decay, release, tremRate, tremDepth, level };

    explicit ElectricPiano (const juce::PluginDescription& desc) : BuiltIn (desc, {
        { "bark", "Bark", "Tone", 0, 1, 0.45f }, { "tine", "Tine", "Tone", 0, 1, 0.4f }, { "decay", "Decay", "Tone", 0.5f, 10, 4, 3 }, { "release", "Release", "Tone", 0.02f, 2, 0.18f, 0.3f },
        { "tremRate", "Rate", "Tremolo", 0.5f, 10, 4.5f }, { "tremDepth", "Depth", "Tremolo", 0, 1, 0.3f }, { "level", "Level", "Output", -36, 6, -8 } },
      { { "Suitcase", {} }, { "Clean Tines", { { "bark", 0.15f }, { "tine", 0.75f }, { "tremDepth", 0 } } },
        { "Growl", { { "bark", 0.95f }, { "tine", 0.2f }, { "decay", 3 }, { "tremDepth", 0.15f } } } }) {}

    void reset() override { v.kill(); lfo = 0.0; }

private:
    struct Voice
    {
        Envelope amp;
        int key = 0;
        bool down = false;
        juce::uint32 order = 0;
        float velocity = 0.0f, index = 0.0f, tineLevel = 0.0f;
        double carrier = 0.0, modulator = 0.0, tinePhase = 0.0, tineMod = 0.0;
    };

    void update() noexcept override
    {
        for (int i = 0; i <= level; ++i) p[(size_t) i] = get (i);
        for (auto& voice : v.voices)
            voice.amp.set (0.002f, p[decay] * (float) std::pow (2.0, (60 - voice.key) / 30.0), 0.0f, p[release], rate);
    }
    void noteOn (int key, float velocity) noexcept override
    {
        auto& voice = v.allocate (key);
        voice.velocity = velocity;
        voice.index = p[bark] * (0.3f + 3.2f * velocity * velocity) * (float) std::pow (2.0, (60 - key) / 36.0);
        voice.tineLevel = p[tine] * velocity;
        voice.amp.set (0.002f, p[decay] * (float) std::pow (2.0, (60 - key) / 30.0), 0.0f, p[release], rate);
        voice.amp.start();
    }
    void noteOff (int key) noexcept override  { v.noteOff (key); }
    void allOff() noexcept override           { v.allOff(); }
    void setPedal (bool on) noexcept override { v.setPedal (on); }

    void render (float* l, float* r, int n) noexcept override
    {
        const float gain = juce::Decibels::decibelsToGain (p[level]) * 0.5f;
        const float indexDecay = (float) std::exp (-1.0 / (0.55 * rate)), tineDecay = (float) std::exp (-1.0 / (0.12 * rate));

        for (auto& voice : v.voices)
        {
            if (! voice.amp.active())
                continue;
            const double step = keyToHz (voice.key + bend) / rate;
            const double tineStep = juce::jmin (0.45, step * 14.0);
            double phase = lfo;
            for (int i = 0; i < n; ++i)
            {
                const float amp = voice.amp.next() * gain * (0.25f + 0.75f * voice.velocity);
                const double body = std::sin (twoPi * voice.carrier + voice.index * std::sin (twoPi * voice.modulator));
                const double ping = voice.tineLevel * std::sin (twoPi * voice.tinePhase + 1.2 * std::sin (twoPi * voice.tineMod));
                voice.index *= indexDecay;
                voice.tineLevel *= tineDecay;
                voice.carrier = std::fmod (voice.carrier + step, 1.0);
                voice.modulator = std::fmod (voice.modulator + step, 1.0);
                voice.tinePhase = std::fmod (voice.tinePhase + step, 1.0);
                voice.tineMod = std::fmod (voice.tineMod + tineStep, 1.0);

                const float pan = p[tremDepth] * 0.5f * (float) std::sin (twoPi * phase);
                phase += p[tremRate] / rate;
                const float x = amp * (float) (body + 0.6 * ping);
                l[i] += x * (1.0f - 0.5f * p[tremDepth] + pan);
                r[i] += x * (1.0f - 0.5f * p[tremDepth] - pan);
            }
        }
        lfo = std::fmod (lfo + n * (double) p[tremRate] / rate, 1.0);
    }

    std::array<float, level + 1> p {};
    Voices<Voice, 24> v;
    double lfo = 0.0;
};

//==============================================================================
/** A synthesised drum kit on the General MIDI drum notes. */
class Drums final : public BuiltIn
{
public:
    enum { kickTune, kickDecay, kickClick, kickLevel, snareTune, snareSnap, snareLevel, tomTune, tomLevel, hatDecay, hatLevel, cymbalLevel, drive, level };

    explicit Drums (const juce::PluginDescription& desc) : BuiltIn (desc, {
        { "kickTune", "Tune", "Kick", 35, 80, 50 }, { "kickDecay", "Decay", "Kick", 0.08f, 1, 0.28f }, { "kickClick", "Click", "Kick", 0, 1, 0.5f }, { "kickLevel", "Level", "Kick", -30, 6, 0 },
        { "snareTune", "Tune", "Snare", 120, 300, 185 }, { "snareSnap", "Snap", "Snare", 0, 1, 0.6f }, { "snareLevel", "Level", "Snare", -30, 6, 0 },
        { "tomTune", "Tune", "Toms", -12, 12, 0 }, { "tomLevel", "Level", "Toms", -30, 6, 0 },
        { "hatDecay", "Decay", "Cymbals", 0.3f, 3, 1 }, { "hatLevel", "Hats", "Cymbals", -30, 6, -6 }, { "cymbalLevel", "Crash/Ride", "Cymbals", -30, 6, -6 },
        { "drive", "Drive", "Output", 0, 1, 0.15f }, { "level", "Level", "Output", -36, 6, -6 } },
      { { "Rock Kit", {} },
        { "Metal Kit", { { "kickTune", 56 }, { "kickDecay", 0.16f }, { "kickClick", 1 }, { "snareTune", 205 }, { "snareSnap", 0.8f }, { "drive", 0.4f }, { "level", -8 } } },
        { "Electronic", { { "kickTune", 44 }, { "kickDecay", 0.7f }, { "kickClick", 0.15f }, { "snareTune", 160 }, { "snareSnap", 0.45f }, { "drive", 0 } } } }) {}

    void reset() override { for (auto& h : hits) h.type = none; }

private:
    enum Type { none, kick, snare, stick, clap, tom, closedHat, openHat, crash, ride };
    struct Hit
    {
        Type type = none;
        juce::uint32 order = 0;
        float velocity = 0.0f, pan = 0.0f, choke = 1.0f, chokeStep = 1.0f;
        double hz = 100.0, phase = 0.0, phase2 = 0.0, metal[6] {};
        int age = 0;
        float low[2] {}, high[2] {};
    };

    void update() noexcept override { for (int i = 0; i <= level; ++i) p[(size_t) i] = get (i); }

    void noteOn (int key, float velocity) noexcept override
    {
        Type type;
        float pan = 0.0f;
        double hz = 0.0;
        switch (key)
        {
            case 35: case 36:           type = kick; break;
            case 37:                    type = stick; break;
            case 38: case 40:           type = snare; break;
            case 39:                    type = clap; break;
            case 42: case 44:           type = closedHat; pan = 0.3f; break;
            case 46:                    type = openHat; pan = 0.3f; break;
            case 41: type = tom; hz = 72;  pan = -0.45f; break;
            case 43: type = tom; hz = 88;  pan = -0.3f; break;
            case 45: type = tom; hz = 108; pan = -0.1f; break;
            case 47: type = tom; hz = 130; pan = 0.1f; break;
            case 48: type = tom; hz = 155; pan = 0.25f; break;
            case 50: type = tom; hz = 180; pan = 0.4f; break;
            case 49: case 52: case 55:  type = crash; pan = -0.4f; break;
            case 57:                    type = crash; pan = 0.45f; hz = 1.12; break;
            case 51: case 53: case 59:  type = ride; pan = 0.35f; break;
            default:                    return;
        }

        if (type == closedHat || type == openHat)
            for (auto& h : hits)
                if (h.type == openHat)
                    h.chokeStep = (float) std::exp (-1.0 / (0.012 * rate));

        auto* hit = &hits[0];
        for (auto& h : hits)
        {
            if (h.type == none) { hit = &h; break; }
            if (h.order < hit->order) hit = &h;
        }
        *hit = {};
        hit->type = type;
        hit->order = ++counter;
        hit->velocity = velocity;
        hit->pan = pan;
        hit->hz = hz;
    }
    void noteOff (int) noexcept override {}         // drums ring out
    void allOff() noexcept override { for (auto& h : hits) h.chokeStep = (float) std::exp (-1.0 / (0.01 * rate)); }

    float white() noexcept { return random.nextFloat() * 2.0f - 1.0f; }
    static float lowpass (float& z, float x, float c) noexcept { return z += c * (x - z); }
    float coefficient (double hz) const noexcept { return (float) (1.0 - std::exp (-twoPi * juce::jmin (hz, rate * 0.45) / rate)); }
    static float fall (double t, double time) noexcept { return (float) std::exp (-t / time); }

    /** Six clashing square waves: the usual basis of synthetic cymbals. */
    float metal (Hit& h, double tune) noexcept
    {
        static const double hz[] = { 2.0, 3.0, 4.16, 5.43, 6.79, 8.21 };
        float sum = 0.0f;
        for (int i = 0; i < 6; ++i)
        {
            h.metal[i] = std::fmod (h.metal[i] + tune * hz[i] / rate, 1.0);
            sum += h.metal[i] < 0.5 ? 1.0f : -1.0f;
        }
        return sum / 6.0f;
    }

    void render (float* l, float* r, int n) noexcept override
    {
        const auto db = [this] (int i) { return juce::Decibels::decibelsToGain (p[(size_t) i]); };
        const float push = 1.0f + p[drive] * 5.0f, out = db (level) / std::sqrt (push);
        const float hiss = coefficient (7500.0), bright = coefficient (4500.0), wires = coefficient (1800.0), air = coefficient (9000.0);

        for (int i = 0; i < n; ++i)
        {
            float left = 0.0f, right = 0.0f;
            for (auto& h : hits)
            {
                if (h.type == none)
                    continue;

                const double t = h.age++ / rate;
                const float v = h.velocity;
                float x = 0.0f, end = 1.0f;

                switch (h.type)
                {
                    case kick:
                        h.phase += (p[kickTune] * (1.0 + 3.8 * fall (t, 0.018) + 0.6 * fall (t, 0.07))) / rate;
                        x = (float) std::sin (twoPi * h.phase) * fall (t, p[kickDecay] * 0.5) * 1.15f;
                        x += p[kickClick] * (lowpass (h.low[0], white(), bright) * fall (t, 0.004) * 1.4f + (float) std::sin (twoPi * 3400.0 * t) * fall (t, 0.003) * 0.5f) * v;
                        x *= db (kickLevel);
                        end = fall (t, p[kickDecay] * 0.5);
                        break;

                    case snare:
                    {
                        h.phase += p[snareTune] * (1.0 + 0.5 * fall (t, 0.012)) / rate;
                        h.phase2 += p[snareTune] * 1.78 / rate;
                        const float shell = (float) (std::sin (twoPi * h.phase) * 0.7 + std::sin (twoPi * h.phase2) * 0.35) * fall (t, 0.07);
                        const float hissNoise = white();
                        const float rattle = lowpass (h.low[0], hissNoise - lowpass (h.high[0], hissNoise, wires), air) * (fall (t, 0.09) * 0.9f + fall (t, 0.012) * 0.8f);
                        x = (shell * (1.1f - 0.5f * p[snareSnap]) + rattle * p[snareSnap] * 2.0f) * db (snareLevel);
                        end = fall (t, 0.09);
                        break;
                    }

                    case stick:
                        x = (float) (std::sin (twoPi * 1700.0 * t) + 0.6 * std::sin (twoPi * 2470.0 * t)) * fall (t, 0.012) * 0.6f * db (snareLevel);
                        end = fall (t, 0.012);
                        break;

                    case clap:
                    {
                        float burst = fall (t, 0.09) * (t > 0.03 ? 0.8f : 0.0f);
                        for (double s : { 0.0, 0.011, 0.022, 0.03 })
                            if (t >= s) burst = juce::jmax (burst, fall (t - s, 0.006));
                        const float w = white();
                        x = lowpass (h.low[0], w - lowpass (h.high[0], w, coefficient (900.0)), coefficient (2600.0)) * burst * 1.8f * db (snareLevel);
                        end = t < 0.05 ? 1.0f : fall (t, 0.09);
                        break;
                    }

                    case tom:
                    {
                        const double hz = h.hz * std::pow (2.0, p[tomTune] / 12.0), length = 0.13 + 14.0 / h.hz;
                        h.phase += hz * (1.0 + 0.55 * fall (t, 0.03)) / rate;
                        x = ((float) std::sin (twoPi * h.phase) * fall (t, length) + lowpass (h.low[0], white(), bright) * fall (t, 0.006) * 0.5f) * 0.95f * db (tomLevel);
                        end = fall (t, length);
                        break;
                    }

                    case closedHat: case openHat: case crash: case ride:
                    {
                        const bool hat = h.type == closedHat || h.type == openHat;
                        const double tune = (hat ? 1050.0 : h.type == ride ? 800.0 : 640.0) * (h.hz > 0.0 ? h.hz : 1.0);
                        const double length = (h.type == closedHat ? 0.035 : h.type == openHat ? 0.28 : h.type == ride ? 0.7 : 0.75) * p[hatDecay];
                        const float source = metal (h, tune) * (h.type == ride ? 0.8f : 0.45f) + white() * (h.type == ride ? 0.2f : 0.55f);
                        // Two high-pass stages leave only the sizzle.
                        const float a1 = source - lowpass (h.high[0], source, h.type == crash ? bright : hiss);
                        const float a2 = a1 - lowpass (h.high[1], a1, h.type == crash ? bright : hiss);
                        x = a2 * (fall (t, length) + fall (t, 0.01) * 0.5f) * (hat ? 1.3f * db (hatLevel) : 1.2f * db (cymbalLevel));
                        if (h.type == ride)
                            x += (float) std::sin (twoPi * 3150.0 * t) * fall (t, 0.12) * 0.12f * db (cymbalLevel);
                        end = fall (t, length);
                        break;
                    }
                    case none: break;
                }

                h.choke *= h.chokeStep;
                x *= v * v * h.choke;
                left  += x * std::sqrt (0.5f * (1.0f - h.pan)) * 1.414f;
                right += x * std::sqrt (0.5f * (1.0f + h.pan)) * 1.414f;
                if (end * h.choke < 1.0e-4f)
                    h.type = none;
            }
            l[i] += (p[drive] > 0.0f ? std::tanh (left * push) : left) * out;
            r[i] += (p[drive] > 0.0f ? std::tanh (right * push) : right) * out;
        }
    }

    std::array<float, level + 1> p {};
    std::array<Hit, 32> hits;
    juce::uint32 counter = 0;
    juce::Random random;
};

//==============================================================================
/** Plays one audio file across the keyboard. The sound is stored inside the session. */
class Sampler final : public BuiltIn
{
public:
    enum { root, tune, mode, a, d, s, r, level };

    explicit Sampler (const juce::PluginDescription& desc) : BuiltIn (desc, {
        { "root", "Root key", "Sample", 0, 127, 60 }, { "tune", "Tune", "Sample", -100, 100, 0 }, { "mode", "Mode", "Sample", 0, 2, 0, 0, "While held|One shot|Loop" },
        { "a", "Attack", "Amp", 0.001f, 4, 0.002f, 0.3f }, { "d", "Decay", "Amp", 0.01f, 6, 0.5f, 0.8f }, { "s", "Sustain", "Amp", 0, 1, 1 }, { "r", "Release", "Amp", 0.01f, 6, 0.1f, 0.8f },
        { "level", "Level", "Output", -36, 12, -6 } }, {}) {}

    struct Sound { juce::AudioBuffer<float> audio; double rate = 48000.0; juce::String name; juce::MemoryBlock file; };

    juce::Result loadFile (const juce::File& f)
    {
        juce::MemoryBlock data;
        if (f.getSize() > 64 * 1024 * 1024)
            return juce::Result::fail ("That file is too big. The sampler holds sounds up to 64 MB.");
        return f.loadFileAsData (data) ? setSound (f.getFileName(), std::move (data)) : juce::Result::fail ("Can't read " + f.getFileName());
    }
    juce::String getSoundName() const { return sound != nullptr ? sound->name : juce::String(); }
    const Sound* getSound() const     { return sound.get(); }

    void reset() override { v.kill(); }

private:
    struct Voice { Envelope amp; int key = 0; bool down = false; juce::uint32 order = 0; float velocity = 0.0f; double position = 0.0; };

    juce::Result setSound (const juce::String& name, juce::MemoryBlock data)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (std::make_unique<juce::MemoryInputStream> (data, true)));
        if (reader == nullptr || reader->lengthInSamples < 2)
            return juce::Result::fail (name + " isn't an audio file 581 can read.");

        auto next = std::make_shared<Sound>();
        const int length = (int) juce::jmin (reader->lengthInSamples, (juce::int64) (reader->sampleRate * 600.0));
        next->audio.setSize (2, length + 4);
        next->audio.clear();
        reader->read (&next->audio, 0, length, 0, true, true);
        next->rate = reader->sampleRate;
        next->name = name;
        next->file = std::move (data);
        {
            const juce::SpinLock::ScopedLockType l (soundLock);
            std::swap (sound, next);
            swapped = true;
        }
        return juce::Result::ok();                 // `next`, now the old sound, is freed here, not on the audio thread
    }

    void saveExtra (juce::XmlElement& xml) override
    {
        if (sound != nullptr)
        {
            xml.setAttribute ("soundName", sound->name);
            xml.setAttribute ("sound", sound->file.toBase64Encoding());
        }
    }
    void loadExtra (const juce::XmlElement& xml) override
    {
        juce::MemoryBlock data;
        if (xml.hasAttribute ("sound") && data.fromBase64Encoding (xml.getStringAttribute ("sound")))
            setSound (xml.getStringAttribute ("soundName"), std::move (data));
    }

    void update() noexcept override
    {
        for (int i = 0; i <= level; ++i) p[(size_t) i] = get (i);
        for (auto& voice : v.voices)
            voice.amp.set (p[a], p[d], p[s], p[r], rate);
    }
    void noteOn (int key, float velocity) noexcept override
    {
        auto& voice = v.allocate (key);
        voice.velocity = velocity;
        voice.position = 0.0;
        voice.amp.level = 0.0f;
        voice.amp.start();
    }
    void noteOff (int key) noexcept override  { if ((int) p[mode] != 1) v.noteOff (key); }
    void allOff() noexcept override           { v.allOff(); }
    void setPedal (bool on) noexcept override { v.setPedal (on); }

    void render (float* l, float* r_, int n) noexcept override
    {
        const juce::SpinLock::ScopedTryLockType lock (soundLock);
        if (! lock.isLocked() || sound == nullptr)
            return;
        if (std::exchange (swapped, false))
            v.kill();

        const float* data[] = { sound->audio.getReadPointer (0), sound->audio.getReadPointer (1) };
        const int length = sound->audio.getNumSamples() - 4;
        const float gain = juce::Decibels::decibelsToGain (p[level]);

        for (auto& voice : v.voices)
        {
            if (! voice.amp.active())
                continue;
            const double step = std::pow (2.0, (voice.key - (int) p[root] + bend + p[tune] / 100.0) / 12.0) * sound->rate / rate;
            for (int i = 0; i < n && voice.amp.active(); ++i)
            {
                const auto at = (int) voice.position;
                if (at >= length)
                {
                    if ((int) p[mode] != 2) { voice.amp = {}; voice.down = false; break; }
                    voice.position = std::fmod (voice.position, (double) length);
                    --i;
                    continue;
                }
                const float f = (float) (voice.position - at), amp = voice.amp.next() * gain * (0.3f + 0.7f * voice.velocity);
                float out[2];
                for (int ch = 0; ch < 2; ++ch)
                {
                    // Four-point Hermite interpolation
                    const float y0 = data[ch][juce::jmax (0, at - 1)], y1 = data[ch][at], y2 = data[ch][at + 1], y3 = data[ch][at + 2];
                    const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
                    out[ch] = ((c3 * f + c2) * f + c1) * f + y1;
                }
                l[i] += out[0] * amp;
                r_[i] += out[1] * amp;
                voice.position += step;
            }
        }
    }

    std::array<float, level + 1> p {};
    Voices<Voice, 32> v;
    juce::SpinLock soundLock;
    std::shared_ptr<Sound> sound;
    bool swapped = false;
};

//==============================================================================
/** Knobs in labelled groups, a preset menu, and a sound loader for the sampler. */
class BuiltInEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit BuiltInEditor (BuiltIn& i) : AudioProcessorEditor (i), instrument (i), sampler (dynamic_cast<Sampler*> (&i))
    {
        for (int n = 0; n < i.getNumPrograms() && ! i.presets.empty(); ++n)
            presets.addItem (i.getProgramName (n), n + 1);
        presets.onChange = [this] { if (presets.getSelectedId() > 0) instrument.setCurrentProgram (presets.getSelectedId() - 1); };
        addChildComponent (presets);
        presets.setVisible (! i.presets.empty());

        load.setButtonText ("Load Sound...");
        load.onClick = [this] { chooseSound(); };
        addChildComponent (load);
        load.setVisible (sampler != nullptr);

        int widest = 0;
        for (int n = 0; n < (int) i.specs.size(); ++n)
        {
            const auto& spec = i.specs[(size_t) n];
            auto& parameter = *static_cast<juce::RangedAudioParameter*> (i.getParameters()[n]);
            auto c = std::make_unique<Control>();
            c->group = spec.group;
            c->label.setText (spec.name, juce::dontSendNotification);
            c->label.setJustificationType (juce::Justification::centred);
            c->label.setFont (juce::FontOptions (12.0f));
            addAndMakeVisible (c->label);

            if (spec.choices != nullptr)
            {
                c->combo.addItemList (juce::StringArray::fromTokens (spec.choices, "|", {}), 1);
                c->comboLink = std::make_unique<juce::ComboBoxParameterAttachment> (parameter, c->combo);
                addAndMakeVisible (c->combo);
            }
            else
            {
                c->knob.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
                c->knob.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
                c->knob.setPopupDisplayEnabled (true, true, this);
                c->knobLink = std::make_unique<juce::SliderParameterAttachment> (parameter, c->knob);
                c->knob.setNumDecimalPlacesToDisplay (spec.max >= 50.0f ? 0 : 2);
                c->knob.setDoubleClickReturnValue (true, spec.value);
                addAndMakeVisible (c->knob);
            }

            if (groups.empty() || groups.back().first != juce::String (spec.group))
                groups.emplace_back (spec.group, 0);
            widest = juce::jmax (widest, ++groups.back().second);
            controls.push_back (std::move (c));
        }

        // Groups flow into rows up to eight controls wide.
        int x = 0, rows = 1;
        for (auto& g : groups)
        {
            if (x > 0 && x + g.second > 8) { ++rows; x = 0; }
            x += g.second;
            columns = juce::jmax (columns, x);
        }
        setSize (juce::jmax (380, columns * 72 + 24), 52 + rows * 112 + (sampler != nullptr ? 90 : 0));
        timerCallback();
        startTimer (500);
    }

    ~BuiltInEditor() override { instrument.editorBeingDeleted (this); }

    void paint (juce::Graphics& g) override
    {
        const auto panel = getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId);
        g.fillAll (panel);
        g.setColour (juce::Colours::white);
        g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
        g.drawText (instrument.getName(), 14, 10, 220, 28, juce::Justification::centredLeft);
        for (auto& [name, area] : boxes)
        {
            g.setColour (juce::Colours::black.withAlpha (0.25f));
            g.fillRoundedRectangle (area.toFloat(), 5.0f);
            g.setColour (juce::Colours::white.withAlpha (0.65f));
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            g.drawText (name, area.reduced (8, 4).removeFromTop (14), juce::Justification::centredLeft);
        }

        if (sampler != nullptr)
        {
            const auto area = getLocalBounds().removeFromBottom (90).reduced (12, 8);
            g.setColour (juce::Colours::black.withAlpha (0.4f));
            g.fillRect (area);
            g.setColour (juce::Colours::white.withAlpha (0.75f));
            if (const auto* s = sampler->getSound())
            {
                const auto& a = s->audio;
                for (int px = 0; px < area.getWidth(); ++px)
                {
                    const int from = (int) ((juce::int64) px * a.getNumSamples() / area.getWidth()), count = juce::jmax (1, a.getNumSamples() / area.getWidth());
                    const float h = juce::jmin (1.0f, a.getMagnitude (0, from, juce::jmin (count, a.getNumSamples() - from))) * (float) area.getHeight();
                    g.fillRect ((float) (area.getX() + px), (float) area.getCentreY() - h * 0.5f, 1.0f, juce::jmax (1.0f, h));
                }
            }
            else
            {
                g.drawText ("Load a sound to play it across the keyboard", area, juce::Justification::centred);
            }
        }
    }

    void resized() override
    {
        presets.setBounds (getWidth() - 194, 12, 180, 24);
        load.setBounds (getWidth() - 194, 12, 180, 24);
        boxes.clear();
        int x = 0, y = 48;
        size_t control = 0;
        for (auto& [name, count] : groups)
        {
            if (x > 0 && x + count > 8) { x = 0; y += 112; }
            const juce::Rectangle<int> box (12 + x * 72, y, count * 72 - 4, 106);
            boxes.emplace_back (name, box);
            for (int i = 0; i < count; ++i, ++control)
            {
                auto cell = juce::Rectangle<int> (box.getX() + i * 72, y + 20, 68, 84);
                controls[control]->label.setBounds (cell.removeFromBottom (20));
                controls[control]->knob.setBounds (cell.withSizeKeepingCentre (54, 54));
                controls[control]->combo.setBounds (cell.withSizeKeepingCentre (66, 24));
            }
            x += count;
        }
    }

private:
    struct Control
    {
        juce::String group;
        juce::Label label;
        juce::Slider knob;
        juce::ComboBox combo;
        std::unique_ptr<juce::SliderParameterAttachment> knobLink;
        std::unique_ptr<juce::ComboBoxParameterAttachment> comboLink;
    };

    void timerCallback() override
    {
        if (! instrument.presets.empty())
            presets.setSelectedId (instrument.getCurrentProgram() + 1, juce::dontSendNotification);
    }

    void chooseSound()
    {
        chooser = std::make_unique<juce::FileChooser> ("Choose a sound", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const auto& c)
        {
            if (c.getResult() == juce::File())
                return;
            if (const auto r = sampler->loadFile (c.getResult()); r.failed())
                juce::AlertWindow::showAsync (juce::MessageBoxOptions::makeOptionsOk (juce::MessageBoxIconType::NoIcon, "Sampler", r.getErrorMessage()), nullptr);
            instrument.updateHostDisplay();
            repaint();
        });
    }

    BuiltIn& instrument;
    Sampler* const sampler;
    juce::ComboBox presets;
    juce::TextButton load;
    std::vector<std::unique_ptr<Control>> controls;
    std::vector<std::pair<juce::String, int>> groups;
    std::vector<std::pair<juce::String, juce::Rectangle<int>>> boxes;
    int columns = 0;
    std::unique_ptr<juce::FileChooser> chooser;
};

juce::AudioProcessorEditor* BuiltIn::createEditor() { return new BuiltInEditor (*this); }

//==============================================================================
class BuiltInFormat final : public juce::AudioPluginFormat
{
public:
    juce::String getName() const override { return "581"; }
    void findAllTypesForFile (juce::OwnedArray<juce::PluginDescription>& found, const juce::String& id) override
    {
        for (auto& d : getBuiltInInstruments())
            if (d.fileOrIdentifier == id)
                found.add (new juce::PluginDescription (d));
    }
    bool fileMightContainThisPluginType (const juce::String& id) override { return id.startsWith ("581:"); }
    juce::String getNameOfPluginFromIdentifier (const juce::String& id) override { return id.fromFirstOccurrenceOf (":", false, false); }
    bool pluginNeedsRescanning (const juce::PluginDescription&) override { return false; }
    bool doesPluginStillExist (const juce::PluginDescription&) override { return true; }
    bool canScanForPlugins() const override { return false; }
    bool isTrivialToScan() const override { return true; }
    juce::StringArray searchPathsForPlugins (const juce::FileSearchPath&, bool, bool) override { return {}; }
    juce::FileSearchPath getDefaultLocationsToSearch() override { return {}; }
    bool requiresUnblockedMessageThreadDuringCreation (const juce::PluginDescription&) const override { return false; }

private:
    void createPluginInstance (const juce::PluginDescription& d, double, int, PluginCreationCallback callback) override
    {
        std::unique_ptr<juce::AudioPluginInstance> p;
        if (d.fileOrIdentifier == "581:synth")   p = std::make_unique<Synth> (d);
        if (d.fileOrIdentifier == "581:epiano")  p = std::make_unique<ElectricPiano> (d);
        if (d.fileOrIdentifier == "581:drums")   p = std::make_unique<Drums> (d);
        if (d.fileOrIdentifier == "581:sampler") p = std::make_unique<Sampler> (d);
        const juce::String error = p == nullptr ? "Unknown built-in instrument" : "";
        callback (std::move (p), error);
    }
};
} // namespace

std::unique_ptr<juce::AudioPluginFormat> createBuiltInFormat() { return std::make_unique<BuiltInFormat>(); }

std::vector<juce::PluginDescription> getBuiltInInstruments()
{
    std::vector<juce::PluginDescription> list;
    for (auto [id, name, category] : { std::tuple ("581:synth", "581 Synth", "Instrument|Synth"), std::tuple ("581:epiano", "581 Electric Piano", "Instrument|Piano"),
                                       std::tuple ("581:drums", "581 Drums", "Instrument|Drum"), std::tuple ("581:sampler", "581 Sampler", "Instrument|Sampler") })
    {
        juce::PluginDescription d;
        d.name = d.descriptiveName = name;
        d.pluginFormatName = "581";
        d.category = category;
        d.manufacturerName = "Built in";
        d.version = "1";
        d.fileOrIdentifier = id;
        d.uniqueId = juce::String (id).hashCode();
        d.isInstrument = true;
        d.numOutputChannels = 2;
        list.push_back (d);
    }
    return list;
}
} // namespace sf
