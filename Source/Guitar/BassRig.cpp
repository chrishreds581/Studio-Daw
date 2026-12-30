#include "../Mixer/EffectBase.h"

namespace sf::effects
{
namespace
{
using Type = Matched::Type;

/** A modern bass sound in one plugin. The lows are split off and kept clean and compressed while everything above is
    distorted, so the note stays solid however much grind is on top. Then tone controls and a speaker cabinet. */
class BassRig final : public Effect
{
public:
    explicit BassRig (const juce::PluginDescription& d)
        : Effect (d, { { "inp", "Input", "Input", -12, 24, 0 }, { "gat", "Gate", "Input", -90, -20, -90 },
                       { "spl", "Split Hz", "Low end", 60, 500, 160, 180 }, { "cmp", "Squeeze", "Low end", 0, 100, 45 }, { "low", "Level", "Low end", -24, 12, 0 },
                       { "drv", "Drive", "Grind", 0, 100, 50 }, { "gro", "Growl", "Grind", 0, 2, 1, 0, "Tight|Full|Thick" }, { "bit", "Bite", "Grind", 0, 2, 1, 0, "Smooth|Edge|Sharp" },
                       { "ton", "Tone Hz", "Grind", 1500, 12000, 6000, 4500 }, { "grl", "Level", "Grind", -36, 12, -4 }, { "cln", "Clean", "Grind", 0, 100, 25 },
                       { "bas", "Bass", "Tone", -12, 12, 0 }, { "lmf", "Low mid Hz", "Tone", 200, 1000, 500, 450 }, { "lmg", "Low mid", "Tone", -12, 12, 0 },
                       { "hmf", "High mid Hz", "Tone", 700, 3500, 1500, 1600 }, { "hmg", "High mid", "Tone", -12, 12, 0 }, { "tre", "Treble", "Tone", -12, 12, 0 },
                       { "cab", "Cabinet", "Out", 0, 4, 1, 0, "None|8x10|4x10|1x15|2x12" }, { "out", "Output", "Out", -24, 12, 0 } },
                  { { "Modern metal", { { "gat", -62.0f }, { "drv", 62.0f }, { "bit", 2.0f }, { "lmg", -3.0f }, { "hmg", 2.5f }, { "hmf", 2200.0f }, { "bas", 1.5f } } },
                    { "Pick clank", { { "gat", -60.0f }, { "drv", 45.0f }, { "gro", 0.0f }, { "bit", 2.0f }, { "ton", 8500.0f }, { "cln", 40.0f }, { "tre", 3.0f }, { "cab", 2.0f } } },
                    { "Clean fingers", { { "drv", 8.0f }, { "bit", 0.0f }, { "gro", 1.0f }, { "ton", 4000.0f }, { "grl", -14.0f }, { "cln", 100.0f }, { "cmp", 35.0f }, { "cab", 2.0f } } },
                    { "Warm drive", { { "drv", 35.0f }, { "gro", 2.0f }, { "bit", 0.0f }, { "ton", 3200.0f }, { "cln", 45.0f }, { "bas", 2.0f }, { "cab", 1.0f } } },
                    { "Doom fuzz", { { "drv", 100.0f }, { "gro", 2.0f }, { "bit", 1.0f }, { "ton", 2600.0f }, { "cln", 0.0f }, { "spl", 100.0f }, { "bas", 4.0f }, { "cab", 3.0f } } },
                    { "Low tuned djent", { { "gat", -56.0f }, { "spl", 130.0f }, { "cmp", 65.0f }, { "drv", 72.0f }, { "gro", 0.0f }, { "bit", 2.0f }, { "ton", 7000.0f }, { "lmg", -4.0f }, { "hmg", 4.0f }, { "hmf", 2800.0f } } } }) {}
    std::unique_ptr<juce::Component> createDisplay() override { return std::make_unique<HistoryDisplay> (*this); }

private:
    static constexpr int stages = 3;                         // eight times the rate
    struct Pole { float z = 0; float low (float x, float k) noexcept { return z += k * (x - z); } };

    void prepareToPlay (double r, int n) override
    {
        over.prepare (stages, 1024);
        for (auto* d : { &lowWait, &cleanWait }) d->prepare (over.getLatency());
        for (auto* v : { &lowL, &lowR, &cleanL, &cleanR }) v->assign (1024, 0.0f);
        setLatencySamples (over.getLatency());
        BuiltIn::prepareToPlay (r, n);
    }
    std::array<float, 19> read() const noexcept { std::array<float, 19> v; for (size_t i = 0; i < v.size(); ++i) v[i] = get ((int) i); return v; }
    void update() noexcept override { target = read(); }

    void design() noexcept
    {
        for (int i = 0; i < 2; ++i)                          // fourth order, and flat when added back together
        {
            under[i].set (Biquadratic::low, rate, now[2]);
            above[i].set (Biquadratic::high, rate, now[2]);
        }
        // What reaches the clippers decides most of the character.
        static constexpr double growl[] = { 420, 220, 110 }, bite[] = { 0, 5, 10 };
        const double fast = rate * (1 << stages);
        pre[0].set (Type::lowCut, fast, growl[choice (6, 2)], 0, 0.6);
        pre[1].set (Type::bell, fast, 2400, bite[choice (7, 2)], 0.7);
        between.set (Type::lowCut, fast, 160, 0, 0.7);
        smooth.set (Type::highCut, fast, 11000, 0, 0.7);      // keeps the second clipper from chewing on fizz
        post[0].set (Type::highCut, fast, now[8], 0, 0.62);
        post[1].set (Type::highCut, fast, now[8] * 1.6, 0, 0.8);

        tone[0].set (Type::lowShelf, rate, 100, now[11], 0.7);
        tone[1].set (Type::bell, rate, now[12], now[13], 0.9);
        tone[2].set (Type::bell, rate, now[14], now[15], 0.9);
        tone[3].set (Type::highShelf, rate, 4500, now[16], 0.7);

        // Cabinets: bottom resonance, box dip, cone presence and a steep fall above the drivers' range
        struct Box { double cut, hum, humDb, dip, dipDb, bark, barkDb, top; };
        static constexpr Box boxes[] = { { 45, 85, 2.5, 420, -4, 1900, 4, 4300 }, { 50, 95, 2, 500, -3, 2500, 5, 5200 }, { 35, 65, 4, 380, -3, 1200, 2.5, 3000 }, { 55, 110, 1.5, 550, -2.5, 3000, 4.5, 6000 } };
        cabinet = choice (17, 4) > 0;
        if (cabinet)
        {
            const auto& b = boxes[choice (17, 4) - 1];
            box[0].set (Type::lowCut, rate, b.cut, 0, 0.8);
            box[1].set (Type::bell, rate, b.hum, b.humDb, 1.1);
            box[2].set (Type::bell, rate, b.dip, b.dipDb, 0.9);
            box[3].set (Type::bell, rate, b.bark, b.barkDb, 1.1);
            box[4].set (Type::highCut, rate, b.top, 0, 0.9);
            box[5].set (Type::highCut, rate, b.top * 1.12, 0, 0.7);
        }
    }
    int choice (size_t i, int most) const noexcept { return juce::jlimit (0, most, (int) now[i]); }

    void reset() override
    {
        over.reset();
        lowWait.reset();
        cleanWait.reset();
        for (int i = 0; i < 2; ++i) { under[i].reset(); above[i].reset(); pre[i].reset(); post[i].reset(); }
        between.reset();
        smooth.reset();
        for (auto& f : tone) f.reset();
        for (auto& f : box) f.reset();
        for (auto& f : blocker) f = {};
        level = squeeze = 0.0f;
        closed = 1.0f;
        holdLeft = 0;
        now = target = read();
        design();
        fade = 1.0f;
    }

    void process (float* l, float* r, int n) noexcept override
    {
        const float fs = (float) rate;
        const float ease = 1.0f - std::exp (-(float) n / (0.02f * fs));
        const auto before = now;
        bool moving = false;
        for (size_t i = 0; i < now.size(); ++i)
            if (! juce::exactlyEqual (now[i], target[i]))
            {
                const bool stepped = i == 6 || i == 7 || i == 17;
                if (stepped) fade = 0.0f;                    // a short dip hides the switch
                now[i] = stepped || std::abs (target[i] - now[i]) < 1.0e-3f * juce::jmax (1.0f, std::abs (target[i])) ? target[i] : now[i] + (target[i] - now[i]) * ease;
                moving = true;
            }
        if (moving) design();

        const auto ramp = [n] (float from, float to, int i) { return from + (to - from) * (float) (i + 1) / (float) n; };

        // Input, gate and split
        const float in0 = toGain (before[0]), in1 = toGain (now[0]), shut = toGain (now[1]), drop = std::exp (-1.0f / (0.012f * fs));
        const float opening = 1.0f - std::exp (-1.0f / (0.001f * fs)), closing = 1.0f - std::exp (-1.0f / (0.05f * fs));
        const float rise = std::exp (-1.0f / (0.012f * fs)), fall = std::exp (-1.0f / (0.16f * fs)), amount = now[3] * 0.01f;
        const float threshold = -14.0f - 20.0f * amount, makeup = amount * 7.0f;
        float most = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float g = ramp (in0, in1, i);
            float a = l[i] * g, b = r[i] * g;

            level = juce::jmax (std::abs (a), std::abs (b), level * drop);
            if (level >= shut || now[1] <= -89.5f) { holdLeft = (int) (0.04f * fs); closed += (1.0f - closed) * opening; }
            else if (--holdLeft < 0)               closed -= closed * closing;
            a *= closed;
            b *= closed;

            const double la = under[1].process (0, under[0].process (0, a)), lb = under[1].process (1, under[0].process (1, b));
            const double ha = above[1].process (0, above[0].process (0, a)), hb = above[1].process (1, above[0].process (1, b));

            // The lows are held steady, four to one with a soft corner.
            const float over_ = toDb ((float) juce::jmax (std::abs (la), std::abs (lb))) - threshold;
            const float wanted = amount <= 0.0f || over_ < -6.0f ? 0.0f : over_ > 6.0f ? 0.75f * over_ : 0.75f * juce::square (over_ + 6.0f) / 24.0f;
            squeeze = wanted > squeeze ? wanted + (squeeze - wanted) * rise : juce::jmax (wanted, squeeze * fall);
            most = juce::jmax (most, squeeze);
            const float held = toGain (makeup - squeeze);
            lowL[(size_t) i] = (float) la * held;
            lowR[(size_t) i] = (float) lb * held;
            cleanL[(size_t) i] = (float) ha;
            cleanR[(size_t) i] = (float) hb;
            l[i] = a;                                        // the clippers get the whole signal and filter it themselves
            r[i] = b;
        }
        showReduction (most);
        lowWait.process (lowL.data(), lowR.data(), n);
        cleanWait.process (cleanL.data(), cleanR.data(), n);

        // Two clipping stages with a filter between them; the first is lopsided, which adds even harmonics.
        const float gain0 = toGain (4.0f + 0.46f * before[5]), gain1 = toGain (4.0f + 0.46f * now[5]), second = 1.0f + 0.035f * now[5];
        const float even = 1.0f / (1.0f + 0.018f * now[5]);
        over.process (l, r, n, [&] (float* a, float* b, int frames) noexcept
        {
            constexpr float bias = 0.18f;
            const float rest = softClip (bias);
            float* channels[] = { a, b };
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < frames; ++i)
                {
                    const float g = gain0 + (gain1 - gain0) * (float) (i + 1) / (float) frames;
                    double x = pre[1].process (c, pre[0].process (c, channels[c][i]));
                    x = softClip ((float) x * g + bias) - rest;
                    x = softClip ((float) smooth.process (c, between.process (c, x)) * second * 1.4f);
                    channels[c][i] = (float) post[1].process (c, post[0].process (c, x)) * even;
                }
        });

        // Together again, then tone and cabinet
        const float low0 = toGain (before[4]), low1 = toGain (now[4]), grind0 = 0.5f * toGain (before[9]), grind1 = 0.5f * toGain (now[9]);
        const float clean0 = before[10] * 0.01f, clean1 = now[10] * 0.01f, out0 = toGain (before[18]), out1 = toGain (now[18]);
        const float block = (float) (2.0 * pi * 8.0 / rate), wake = 1.0f / (0.012f * fs);
        for (int i = 0; i < n; ++i)
        {
            const float lowGain = ramp (low0, low1, i), grind = ramp (grind0, grind1, i), clean = ramp (clean0, clean1, i);
            fade = juce::jmin (1.0f, fade + wake);
            const float g = ramp (out0, out1, i) * fade;
            float* channels[] = { l, r };
            const float lows[] = { lowL[(size_t) i], lowR[(size_t) i] }, highs[] = { cleanL[(size_t) i], cleanR[(size_t) i] };
            for (int c = 0; c < 2; ++c)
            {
                double x = lows[c] * lowGain + highs[c] * clean + channels[c][i] * grind;
                for (auto& f : tone) x = f.process (c, x);
                if (cabinet)
                    for (auto& f : box) x = f.process (c, x);
                x -= blocker[c].low ((float) x, block);
                channels[c][i] = (float) x * g;
            }
        }
    }

    /** Plain second-order Butterworth halves of a crossover. Ordinary digital ones, because these add back up exactly. */
    struct Biquadratic : Matched
    {
        enum Kind { low, high };
        void set (Kind kind, double fs, double hz) noexcept
        {
            const double w = 2.0 * pi * hz / fs, c = std::cos (w), alpha = std::sin (w) * 0.70710678118654752, a0 = 1 + alpha;
            a1 = -2 * c / a0;
            a2 = (1 - alpha) / a0;
            b1 = (kind == low ? 1 - c : -(1 + c)) / a0;
            b0 = b2 = 0.5 * std::abs (b1);
        }
    };

    Oversampler over;
    FixedDelay lowWait, cleanWait;
    std::vector<float> lowL, lowR, cleanL, cleanR;
    Biquadratic under[2], above[2];
    Matched pre[2], between, smooth, post[2];
    std::array<Matched, 4> tone;
    std::array<Matched, 6> box;
    Pole blocker[2];
    std::array<float, 19> now {}, target {};
    float level = 0, squeeze = 0, closed = 1, fade = 1;
    int holdLeft = 0;
    bool cabinet = true;
};
} // namespace

std::unique_ptr<juce::AudioPluginInstance> createBassRig (const juce::PluginDescription& d)
{
    if (d.fileOrIdentifier == "581:bass") return std::make_unique<BassRig> (d);
    return {};
}
} // namespace sf::effects
