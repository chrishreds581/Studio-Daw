#include "../Mixer/EffectBase.h"
#include "ToneStack.h"

namespace sf::effects
{
namespace
{
using Type = Matched::Type;

/** A setting for each parameter that glides to where the knob is, so nothing zips or clicks. */
template <size_t count>
struct Glide
{
    bool step (const BuiltIn& plugin, int n, double rate, std::initializer_list<size_t> switches, float& fade) noexcept
    {
        before = now;
        const float ease = 1.0f - std::exp (-(float) n / (0.02f * (float) rate));
        bool moving = false;
        for (size_t i = 0; i < count; ++i)
        {
            const float target = plugin.get ((int) i);
            if (juce::exactlyEqual (now[i], target)) continue;
            const bool stepped = std::find (switches.begin(), switches.end(), i) != switches.end();
            if (stepped) fade = 0.0f;                        // a short dip hides the switch
            now[i] = stepped || std::abs (target - now[i]) < 1.0e-3f * juce::jmax (1.0f, std::abs (target)) ? target : now[i] + (target - now[i]) * ease;
            moving = true;
        }
        return moving;
    }
    void jump (const BuiltIn& plugin) noexcept { for (size_t i = 0; i < count; ++i) now[i] = plugin.get ((int) i); before = now; }
    int choice (size_t i, int most) const noexcept { return juce::jlimit (0, most, (int) now[i]); }

    std::array<float, count> now {}, before {};
};

struct Pole
{
    float low (int c, float x) noexcept { return z[c] += k * (x - z[c]); }
    float high (int c, float x) noexcept { return x - low (c, x); }
    void set (double hz, double rate) noexcept { k = (float) (1.0 - std::exp (-2.0 * pi * hz / rate)); }
    void reset() noexcept { z[0] = z[1] = 0.0f; }
    float k = 1.0f, z[2] {};
};

//==============================================================================
/** A valve amp from the input to the microphone: up to four gain stages with filters between them, a passive tone stack,
    a power stage that gives a little under load, and a speaker cabinet. Five channels, from clean to very tight. */
class GuitarAmp final : public Effect
{
public:
    explicit GuitarAmp (const juce::PluginDescription& d)
        : Effect (d, { { "inp", "Input", "Input", -18, 18, 0 }, { "gat", "Gate", "Input", -90, -20, -90 }, { "tgt", "Tight Hz", "Input", 20, 400, 80, 110 },
                       { "chn", "Channel", "Preamp", 0, 4, 2, 0, "Clean|Crunch|Lead|Modern|Djent" }, { "gai", "Gain", "Preamp", 0, 10, 5 },
                       { "bas", "Bass", "Tone", 0, 10, 5 }, { "mid", "Middle", "Tone", 0, 10, 5 }, { "tre", "Treble", "Tone", 0, 10, 5 },
                       { "prs", "Presence", "Power", 0, 10, 5 }, { "dep", "Depth", "Power", 0, 10, 4 }, { "pow", "Power", "Power", 0, 10, 3 }, { "sag", "Sag", "Power", 0, 10, 3 },
                       { "cab", "Cabinet", "Out", 0, 5, 4, 0, "None|1x12|2x12|4x12 Old|4x12 New|4x12 Dark" }, { "mic", "Mic", "Out", 0, 10, 4 }, { "out", "Output", "Out", -24, 12, 0 } },
                  { { "Rock lead", { { "chn", 2.0f }, { "gai", 6.0f }, { "mid", 6.5f }, { "gat", -65.0f }, { "cab", 3.0f } } },
                    { "Glassy clean", { { "chn", 0.0f }, { "gai", 3.0f }, { "bas", 5.0f }, { "mid", 4.0f }, { "tre", 6.5f }, { "tgt", 40.0f }, { "pow", 2.0f }, { "cab", 2.0f } } },
                    { "Edge of breakup", { { "chn", 0.0f }, { "gai", 8.5f }, { "mid", 6.5f }, { "pow", 6.0f }, { "sag", 6.0f }, { "cab", 1.0f } } },
                    { "Classic crunch", { { "chn", 1.0f }, { "gai", 6.0f }, { "mid", 6.0f }, { "tre", 6.0f }, { "pow", 5.0f }, { "cab", 3.0f } } },
                    { "Modern rhythm", { { "chn", 3.0f }, { "gai", 5.0f }, { "tgt", 120.0f }, { "bas", 5.5f }, { "mid", 4.0f }, { "tre", 5.5f }, { "gat", -58.0f }, { "dep", 5.5f } } },
                    { "Low tuned djent", { { "chn", 4.0f }, { "gai", 5.5f }, { "tgt", 180.0f }, { "bas", 5.0f }, { "mid", 6.0f }, { "tre", 5.5f }, { "prs", 6.0f }, { "gat", -50.0f }, { "sag", 1.0f } } },
                    { "Black metal", { { "chn", 3.0f }, { "gai", 8.0f }, { "tgt", 160.0f }, { "bas", 3.0f }, { "mid", 2.5f }, { "tre", 8.0f }, { "prs", 7.5f }, { "gat", -55.0f }, { "cab", 3.0f }, { "mic", 1.5f } } },
                    { "Doom", { { "out", 6.0f }, { "chn", 2.0f }, { "gai", 9.0f }, { "tgt", 30.0f }, { "bas", 8.0f }, { "mid", 6.0f }, { "tre", 3.5f }, { "dep", 7.0f }, { "sag", 8.0f }, { "pow", 7.0f }, { "cab", 5.0f }, { "mic", 7.0f } } } }) {}
    std::unique_ptr<juce::Component> createDisplay() override { return std::make_unique<HistoryDisplay> (*this); }

private:
    static constexpr int stages = 3;                         // eight times the rate
    struct Voice
    {
        int count;                                           // gain stages
        double least, range;                                 // dB of gain in all, from 0 to 10 on the knob
        double coupling, miller;                             // what gets through between stages
        double hump, humpDb;                                 // emphasis going in
        bool american;
        float trim;                                          // brings every channel to about the same loudness
    };
    static constexpr Voice voices[] = { { 1, -6, 27, 25, 14000, 700, 0, true, 6.0f }, { 2, 14, 30, 70, 11000, 800, 2, false, 1.0f }, { 3, 26, 34, 90, 9500, 850, 4, false, 0.0f },
                                        { 4, 34, 34, 110, 8500, 750, 4, false, 0.0f }, { 4, 36, 32, 150, 9000, 1100, 6, false, 0.5f } };

    void prepareToPlay (double r, int n) override
    {
        over.prepare (stages, 1024);
        setLatencySamples (over.getLatency());
        BuiltIn::prepareToPlay (r, n);
    }
    void update() noexcept override {}

    void design() noexcept
    {
        const auto& v = voices[knob.choice (3, 4)];
        const auto& k = knob.now;
        const double fast = rate * (1 << stages);
        input[0].set (Type::lowCut, fast, k[2], 0, 0.65);
        input[1].set (Type::bell, fast, v.hump, v.humpDb, 0.6);
        for (auto& c : coupling) c.set (v.coupling, fast);
        for (auto& c : miller) c.set (v.miller, fast);
        stack.set (v.american ? guitar::ToneStack::american : guitar::ToneStack::british, k[5] * 0.1, k[6] * 0.1, k[7] * 0.1, fast);
        presence.set (Type::highShelf, fast, 3200, (k[8] - 3.0) * 1.3, 0.6);
        depth.set (Type::bell, fast, 95, k[9] * 0.7, 0.9);

        // Cabinets: the box's resonance and dip, the cone breaking up, and a steep fall above that. Moving the microphone
        // from the centre of the cone to its edge softens the break-up and lowers where the top ends.
        struct Box { double cut, hum, humDb, dip, dipDb, body, bodyDb, bark, barkDb, top; };
        static constexpr Box boxes[] = { { 95, 130, 3.0, 420, -2.5, 1300, 1.0, 2900, 4.0, 5600 },   { 78, 110, 3.5, 450, -3.5, 1900, 1.5, 3400, 4.5, 5900 },
                                         { 72, 120, 4.0, 430, -4.0, 1500, 2.0, 2600, 5.0, 5100 },   { 66, 98, 4.5, 380, -4.5, 1700, 1.0, 3800, 6.0, 5900 },
                                         { 62, 92, 5.0, 340, -3.0, 1100, 1.5, 2300, 3.5, 4300 } };
        cabinet = knob.choice (12, 5) > 0;
        if (cabinet)
        {
            const auto& b = boxes[knob.choice (12, 5) - 1];
            const double edge = k[13] * 0.1, top = b.top * (1.12 - 0.42 * edge);
            box[0].set (Type::lowCut, rate, b.cut, 0, 0.9);
            box[1].set (Type::bell, rate, b.hum, b.humDb * 0.45, 1.2);
            box[2].set (Type::bell, rate, b.dip, b.dipDb, 0.8);
            box[3].set (Type::bell, rate, b.body, b.bodyDb, 1.4);
            box[4].set (Type::bell, rate, b.bark, (b.barkDb + 2.5) * (1.25 - 0.9 * edge), 1.0);
            box[5].set (Type::bell, rate, b.bark * 1.55, -3.0 - 2.0 * edge, 3.0);
            box[6].set (Type::highCut, rate, top, 0, 1.0);
            box[7].set (Type::highCut, rate, top * 1.15, 0, 0.75);
        }
    }

    void reset() override
    {
        over.reset();
        for (auto& f : input) f.reset();
        for (auto& f : coupling) f.reset();
        for (auto& f : miller) f.reset();
        stack.reset();
        presence.reset();
        depth.reset();
        for (auto& f : box) f.reset();
        blocker.reset();
        blocker.set (12.0, rate);
        level = supply = 0.0f;
        closed = fade = 1.0f;
        holdLeft = 0;
        knob.jump (*this);
        design();
    }

    void process (float* l, float* r, int n) noexcept override
    {
        if (knob.step (*this, n, rate, { 3, 12 }, fade))
            design();
        const auto& k = knob.now;
        const auto& was = knob.before;
        const auto& v = voices[knob.choice (3, 4)];
        const float fs = (float) rate;

        // Input level and gate
        const float in0 = toGain (was[0]), in1 = toGain (k[0]), shut = toGain (k[1]), drop = std::exp (-1.0f / (0.010f * fs));
        const float opening = 1.0f - std::exp (-1.0f / (0.0008f * fs)), closing = 1.0f - std::exp (-1.0f / (0.035f * fs));
        for (int i = 0; i < n; ++i)
        {
            const float g = in0 + (in1 - in0) * (float) (i + 1) / (float) n;
            const float a = l[i] * g, b = r[i] * g;
            level = juce::jmax (std::abs (a), std::abs (b), level * drop);
            if (level >= shut || k[1] <= -89.5f) { holdLeft = (int) (0.03f * fs); closed += (1.0f - closed) * opening; }
            else if (--holdLeft < 0)              closed -= closed * closing;
            l[i] = a * closed;
            r[i] = b * closed;
        }

        // A guitar recorded in mono arrives the same on both sides, and then half the work is enough.
        const bool mono = std::equal (l, l + n, r);
        if (! mono && wasMono) copyState();
        wasMono = mono;

        const auto drive = [&] (float knobValue) { return toGain ((float) ((v.least + v.range * knobValue * 0.1) / v.count)); };
        const float gain0 = drive (was[4]), gain1 = drive (k[4]);
        const float power0 = toGain (-14.0f + 2.6f * was[10]), power1 = toGain (-14.0f + 2.6f * k[10]), give = k[11] * 0.045f;
        // Turning the power stage up makes it work harder, not simply louder.
        const float back0 = std::pow (power0, -0.62f), back1 = std::pow (power1, -0.62f);
        const float fast = fs * (float) (1 << stages), drains = 1.0f - std::exp (-1.0f / (0.012f * fast)), refills = 1.0f - std::exp (-1.0f / (0.12f * fast));
        over.process (l, r, n, [&] (float* a, float* b, int frames) noexcept
        {
            float* channels[] = { a, b };
            const int used = mono ? 1 : 2;
            for (int i = 0; i < frames; ++i)
            {
                const float along = (float) (i + 1) / (float) frames, g = gain0 + (gain1 - gain0) * along;
                const float power = power0 + (power1 - power0) * along, back = back0 + (back1 - back0) * along;
                float load = 0.0f;
                for (int c = 0; c < used; ++c)
                {
                    float x = (float) input[1].process (c, input[0].process (c, channels[c][i]));
                    for (int s = 0; s < v.count; ++s)
                    {
                        // Each valve is biased to one side, and alternate ones are upside down, as they are in an amp.
                        constexpr float bias[] = { 0.12f, 0.28f, 0.20f, 0.10f };
                        x = valve (x * g * 1.35f, bias[s]) * (s % 2 == 0 ? -1.0f : 1.0f);
                        x = miller[(size_t) s].low (c, coupling[(size_t) s].high (c, x));
                    }
                    x = (float) stack.process (c, x) * (v.american ? 3.6f : 2.6f);
                    x = (float) depth.process (c, x);
                    // The supply drops when a lot is asked of it, so loud notes bloom a moment after they are struck.
                    const float room = 1.0f - give * supply;
                    x = softClip (x * power * 1.6f / room) * room * back;
                    load = juce::jmax (load, std::abs (x * power));
                    channels[c][i] = (float) presence.process (c, x) * 0.13f;
                }
                supply += (juce::jmin (1.0f, load) - supply) * (load > supply ? drains : refills);
                if (mono) b[i] = a[i];
            }
        });
        showReduction (toDb (1.0f / (1.0f - give * supply)));

        const float out0 = toGain (was[14] + v.trim), out1 = toGain (k[14] + v.trim), wake = 1.0f / (0.012f * fs);
        float* channels[] = { l, r };
        for (int i = 0; i < n; ++i)
        {
            fade = juce::jmin (1.0f, fade + wake);
            const float g = (out0 + (out1 - out0) * (float) (i + 1) / (float) n) * fade;
            for (int c = 0; c < (mono ? 1 : 2); ++c)
            {
                double x = channels[c][i];
                if (cabinet)
                    for (auto& f : box) x = f.process (c, x);
                channels[c][i] = blocker.high (c, (float) x) * g;
            }
            if (mono) r[i] = l[i];
        }
    }

    /** Rounds one side of the wave sooner than the other. */
    static float valve (float x, float bias) noexcept
    {
        const float y = x + bias;
        return (y > 0.0f ? softClip (y) : softClip (y * 0.72f) / 0.80f) - softClip (bias);
    }

    void copyState() noexcept
    {
        const auto copy = [] (auto& f) { std::copy (std::begin (f.z[0]), std::end (f.z[0]), std::begin (f.z[1])); };
        for (auto& f : input) copy (f);
        for (auto& f : box) copy (f);
        copy (stack);
        copy (presence);
        copy (depth);
        for (auto& f : coupling) f.z[1] = f.z[0];
        for (auto& f : miller) f.z[1] = f.z[0];
        blocker.z[1] = blocker.z[0];
    }

    Oversampler over;
    Glide<15> knob;
    std::array<Matched, 2> input;
    std::array<Pole, 4> coupling, miller;
    guitar::ToneStack stack;
    Matched presence, depth;
    std::array<Matched, 8> box;
    Pole blocker;
    float level = 0, supply = 0, closed = 1, fade = 1;
    int holdLeft = 0;
    bool cabinet = true, wasMono = true;
};

//==============================================================================
/** Five pedals to put in front of an amp. */
class DrivePedal final : public Effect
{
public:
    explicit DrivePedal (const juce::PluginDescription& d)
        : Effect (d, { { "typ", "Pedal", "Pedal", 0, 4, 0, 0, "Overdrive|Clear drive|Distortion|Fuzz|Boost" }, { "drv", "Drive", "Pedal", 0, 10, 4 }, { "ton", "Tone", "Pedal", 0, 10, 5 },
                       { "lev", "Level", "Pedal", -24, 24, 0 }, { "low", "Low cut Hz", "Shape", 20, 800, 20, 130 }, { "cln", "Clean", "Shape", 0, 100, 0 } },
                  { { "Tighten an amp", { { "typ", 0.0f }, { "drv", 1.0f }, { "ton", 6.0f }, { "lev", 9.0f }, { "low", 60.0f } } },
                    { "Blues drive", { { "typ", 0.0f }, { "drv", 5.5f } } },
                    { "Always on", { { "typ", 1.0f }, { "drv", 3.5f }, { "ton", 5.5f } } },
                    { "Hard distortion", { { "typ", 2.0f }, { "drv", 6.5f } } },
                    { "Wall of fuzz", { { "typ", 3.0f }, { "drv", 8.0f }, { "ton", 4.5f } } },
                    { "Djent boost", { { "typ", 0.0f }, { "drv", 0.0f }, { "ton", 7.0f }, { "lev", 12.0f }, { "low", 180.0f } } },
                    { "Solo boost", { { "typ", 4.0f }, { "drv", 5.0f } } } }) {}

private:
    static constexpr int stages = 3;
    void prepareToPlay (double r, int n) override
    {
        over.prepare (stages, 1024);
        wait.prepare (over.getLatency());
        for (auto& c : clean) c.assign (1024, 0.0f);
        setLatencySamples (over.getLatency());
        BuiltIn::prepareToPlay (r, n);
    }
    void update() noexcept override {}
    void reset() override
    {
        over.reset();
        wait.reset();
        for (auto* f : { &cut, &shape, &after[0], &after[1] }) f->reset();
        for (auto* p : { &split, &coupling, &smooth }) p->reset();
        fade = 1.0f;
        knob.jump (*this);
        design();
    }
    void design() noexcept
    {
        const auto& k = knob.now;
        const double fast = rate * (1 << stages), tone = k[2] * 0.1;
        const int type = knob.choice (0, 4);
        cut.set (Type::lowCut, fast, k[4], 0, 0.7);
        coupling.set (type == 3 ? 40.0 : 20.0, fast);
        // An overdrive leaves everything below this undistorted, which is where its mid hump and tightness come from.
        split.set (type == 1 ? 250.0 : 720.0, fast);
        smooth.set (type == 3 ? 4500.0 : type == 2 ? 9000.0 : 7000.0, fast);
        shape.setFlat();
        after[0].setFlat();
        after[1].setFlat();
        switch (type)
        {
            case 0:  after[0].set (Type::highShelf, fast, 1400, (tone - 0.55) * 18.0, 0.6); after[1].set (Type::lowCut, fast, 55, 0, 0.7); break;
            case 1:  after[0].set (Type::highShelf, fast, 2200, (tone - 0.5) * 16.0, 0.6); break;
            case 2:  shape.set (Type::bell, fast, 1100, 6, 0.5); after[0].set (Type::highCut, fast, 900.0 * std::pow (14.0, tone), 0, 0.65); break;
            case 3:                                          // the scoop between a bass side and a treble side that Tone fades across
                after[0].set (Type::bell, fast, 750, -9, 0.6);
                after[1].set (Type::highShelf, fast, 1000, (tone - 0.5) * 22.0, 0.6);
                break;
            default: after[0].set (Type::highShelf, fast, 2500, (tone - 0.5) * 12.0, 0.6); break;
        }
    }
    void process (float* l, float* r, int n) noexcept override
    {
        if (knob.step (*this, n, rate, { 0 }, fade))
            design();
        const auto& k = knob.now;
        const auto& was = knob.before;
        const int type = knob.choice (0, 4);
        std::copy (l, l + n, clean[0].begin());
        std::copy (r, r + n, clean[1].begin());
        wait.process (clean[0].data(), clean[1].data(), n);

        static constexpr float least[] = { 12, 2, 20, 6, 0 }, range[] = { 34, 30, 40, 46, 24 }, back[] = { 0.36f, 0.48f, 0.24f, 0.26f, 1.0f };
        const float gain0 = toGain (least[type] + range[type] * was[1] * 0.1f), gain1 = toGain (least[type] + range[type] * k[1] * 0.1f);
        over.process (l, r, n, [&] (float* a, float* b, int frames) noexcept
        {
            float* channels[] = { a, b };
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < frames; ++i)
                {
                    const float g = gain0 + (gain1 - gain0) * (float) (i + 1) / (float) frames;
                    float x = (float) cut.process (c, channels[c][i]);
                    switch (type)
                    {
                        case 0:
                        case 1:                              // diodes in the feedback: the clean signal always comes through as well
                        {
                            const float high = split.high (c, x);
                            const float bent = type == 0 ? softClip (high * g) : softClip (high * g + 0.15f) - softClip (0.15f);
                            x = smooth.low (c, bent) + x * (type == 0 ? 0.9f : 1.2f);
                            break;
                        }
                        case 2:
                            x = (float) shape.process (c, x) * g;
                            x = x / std::pow (1.0f + std::pow (std::abs (x), 2.6f), 1.0f / 2.6f);           // a hard corner
                            x = smooth.low (c, coupling.high (c, x));
                            break;
                        case 3:
                            x = softClip (x * g + 0.25f) - softClip (0.25f);
                            x = softClip (coupling.high (c, x) * 5.0f + 0.1f);
                            x = smooth.low (c, x);
                            break;
                        default:
                            x = 2.2f * softClip (x * g / 2.2f);
                            break;
                    }
                    channels[c][i] = (float) after[1].process (c, after[0].process (c, x)) * back[type];
                }
        });

        const float out0 = toGain (was[3]), out1 = toGain (k[3]), dry0 = was[5] * 0.01f, dry1 = k[5] * 0.01f, wake = 1.0f / (0.012f * (float) rate);
        for (int i = 0; i < n; ++i)
        {
            const float along = (float) (i + 1) / (float) n, dry = dry0 + (dry1 - dry0) * along;
            fade = juce::jmin (1.0f, fade + wake);
            const float g = (out0 + (out1 - out0) * along) * fade;
            l[i] = (l[i] * (1.0f - dry) + clean[0][(size_t) i] * dry) * g;
            r[i] = (r[i] * (1.0f - dry) + clean[1][(size_t) i] * dry) * g;
        }
    }

    Oversampler over;
    FixedDelay wait;
    std::vector<float> clean[2];
    Glide<6> knob;
    Matched cut, shape, after[2];
    Pole split, coupling, smooth;
    float fade = 1.0f;
};
} // namespace

std::unique_ptr<juce::AudioPluginInstance> createGuitarAmp (const juce::PluginDescription& d)
{
    if (d.fileOrIdentifier == "581:amp")   return std::make_unique<GuitarAmp> (d);
    if (d.fileOrIdentifier == "581:drive") return std::make_unique<DrivePedal> (d);
    return createGuitarEffect (d);
}
} // namespace sf::effects
