#include "EffectBase.h"

namespace sf::effects
{
namespace
{
constexpr int maxBlock = 1024;

/** Coefficient of a one-pole follower that covers 63% of a step in `ms`. */
float follow (double ms, double rate) noexcept { return (float) std::exp (-1.0 / (0.001 * juce::jmax (1.0e-3, ms) * rate)); }

/** Takes the bottom out of what the detector hears, so a kick or low string doesn't pump everything else. */
struct DetectorFilter
{
    void set (float hz, double rate) noexcept
    {
        on = hz > 20.5f;
        if (on) f.set (Matched::Type::lowCut, rate, hz, 0.0, 0.7071);
    }
    float level (float l, float r) noexcept
    {
        if (on) { l = (float) f.process (0, l); r = (float) f.process (1, r); }
        return juce::jmax (std::abs (l), std::abs (r));
    }
    Matched f;
    bool on = false;
};

/** What the three have in common: a gain computer, optional colour at a higher rate, make-up and mix. */
class Character : public Effect
{
public:
    Character (const juce::PluginDescription& d, std::vector<ParamSpec> s, std::vector<Preset> p) : Effect (d, std::move (s), std::move (p), true) {}
    std::unique_ptr<juce::Component> createDisplay() override { return std::make_unique<HistoryDisplay> (*this); }

protected:
    static constexpr int stages = 2;                 // four times the rate
    void prepareToPlay (double r, int n) override
    {
        oversampler.prepare (stages, maxBlock);
        dry.prepare (oversampler.getLatency());
        for (auto& d : clean) d.assign (maxBlock, 0.0f);
        setLatencySamples (oversampler.getLatency());
        BuiltIn::prepareToPlay (r, n);
    }
    void reset() override
    {
        oversampler.reset();
        dry.reset();
        side.f.reset();
        follower = 0.0f;
        clear();
        update();
        outNow = outTarget;
        mixNow = mixTarget;
        inNow = inTarget;
    }
    virtual void clear() noexcept = 0;
    /** Reduction in dB, given the detector's level in dB. Runs at the higher rate. */
    virtual float reduce (float level) noexcept = 0;
    virtual float colour (float x) const noexcept = 0;

    void process (float* l, float* r, int n) noexcept override
    {
        std::copy (l, l + n, clean[0].begin());
        std::copy (r, r + n, clean[1].begin());
        dry.process (clean[0].data(), clean[1].data(), n);

        float most = 0.0f;
        oversampler.process (l, r, n, [&] (float* a, float* b, int frames) noexcept
        {
            const float ease = 1.0f / (0.01f * (float) fast()), droop = follow (25.0, fast());
            for (int i = 0; i < frames; ++i)
            {
                inNow += (inTarget - inNow) * ease;
                outNow += (outTarget - outNow) * ease;
                const float x = a[i] * inNow, y = b[i] * inNow;
                // Following the peaks keeps the reduction from rippling at the pitch of the note.
                const auto k = (size_t) (i >> stages);
                const float now = key[0] != nullptr ? side.level (key[0][k] * inTarget, key[1][k] * inTarget) : side.level (x, y);
                follower = now > follower ? now : now + (follower - now) * droop;
                const float gr = reduce (toDb (followsPeaks ? follower : now));
                most = juce::jmax (most, gr);
                const float g = toGain (-gr);
                a[i] = colour (x * g) * outNow;
                b[i] = colour (y * g) * outNow;
            }
        });
        showReduction (most);

        const float ease = 1.0f / (0.01f * (float) rate);
        for (int i = 0; i < n; ++i)
        {
            mixNow += (mixTarget - mixNow) * ease;
            l[i] = clean[0][(size_t) i] + (l[i] - clean[0][(size_t) i]) * mixNow;
            r[i] = clean[1][(size_t) i] + (r[i] - clean[1][(size_t) i]) * mixNow;
        }
    }
    double fast() const noexcept { return rate * (1 << stages); }

    DetectorFilter side;
    bool followsPeaks = true;
    float inTarget = 1.0f, outTarget = 1.0f, mixTarget = 1.0f;

private:
    Oversampler oversampler;
    FixedDelay dry;
    std::vector<float> clean[2];
    float follower = 0.0f;
    float inNow = 1.0f, outNow = 1.0f, mixNow = 1.0f;
};

//==============================================================================
/** Very fast and aggressive. The threshold is fixed, so Input sets how hard it works. The detector listens to the
    output, which is what makes the corner soft and the higher ratios bite. */
class Fet final : public Character
{
public:
    explicit Fet (const juce::PluginDescription& d)
        : Character (d, { { "inp", "Input dB", "Level", 0, 48, 18 }, { "out", "Output dB", "Level", -36, 12, -8 },
                          { "att", "Attack us", "Timing", 20, 800, 200, 150 }, { "rel", "Release ms", "Timing", 50, 1100, 200, 250 },
                          { "rat", "Ratio", "Timing", 0, 4, 0, 0, "4:1|8:1|12:1|20:1|All" },
                          { "hpf", "Ignore below", "Detector", 20, 500, 20, 100 }, { "mix", "Mix %", "Out", 0, 100, 100 } },
                     { { "Vocal up front", { { "inp", 20.0f }, { "out", -9.0f }, { "att", 350.0f }, { "rel", 120.0f } } },
                       { "Snare crack", { { "inp", 22.0f }, { "out", -10.0f }, { "att", 700.0f }, { "rel", 60.0f }, { "rat", 1.0f } } },
                       { "Bass, locked in", { { "inp", 22.0f }, { "out", -10.0f }, { "att", 500.0f }, { "rel", 160.0f }, { "rat", 2.0f } } },
                       { "Room smash", { { "inp", 34.0f }, { "out", -16.0f }, { "att", 20.0f }, { "rel", 60.0f }, { "rat", 4.0f }, { "mix", 60.0f } } } }) { followsPeaks = false; }

private:
    static constexpr float threshold = -10.0f;
    void clear() noexcept override { gr = 0.0f; }
    void update() noexcept override
    {
        static constexpr float slopes[] = { 3.0f, 7.0f, 11.0f, 19.0f, 24.0f };
        const int ratio = juce::jlimit (0, 4, (int) get (4));
        slope = slopes[ratio];
        drive = ratio == 4 ? 0.55f : 0.28f;                          // the All setting distorts more
        attack = follow (get (2) * 0.001, fast());
        release = follow (get (3) * (ratio == 4 ? 0.6 : 1.0), fast());
        side.set (get (5), fast());
        inTarget = toGain (get (0));
        outTarget = toGain (get (1));
        mixTarget = get (6) * 0.01f;
    }
    float reduce (float level) noexcept override
    {
        // gr = slope * (level - gr - threshold), smoothed: solved for gr in one go, so it can't ring however fast it is
        const float over = level - threshold;
        const auto solve = [&] (float keep) { return (keep * gr + (1.0f - keep) * slope * over) / (1.0f + (1.0f - keep) * slope); };
        if (over - gr > 0.0f && solve (attack) > gr) gr = solve (attack);
        else                                         gr = juce::jmax (over > 0.0f ? over * slope / (1.0f + slope) : 0.0f, gr * release);
        return gr;
    }
    float colour (float x) const noexcept override { return softClip (x * drive + 0.03f * drive * x * x) / drive; }
    float slope = 3.0f, attack = 0.0f, release = 0.0f, drive = 0.3f, gr = 0.0f;
};

//==============================================================================
/** Slow and smooth. Half of the reduction lets go quickly and the rest takes its time, longer the harder and longer it
    has been working. */
class Opto final : public Character
{
public:
    explicit Opto (const juce::PluginDescription& d)
        : Character (d, { { "red", "Reduction", "Level", 0, 100, 40 }, { "gai", "Gain dB", "Level", 0, 40, 4, 12 }, { "mod", "Mode", "Level", 0, 1, 0, 0, "Compress|Limit" },
                          { "hpf", "Ignore below", "Detector", 20, 500, 20, 100 }, { "war", "Warmth", "Out", 0, 100, 30 }, { "mix", "Mix %", "Out", 0, 100, 100 } },
                     { { "Smooth vocal", { { "red", 45.0f }, { "gai", 6.0f } } },
                       { "Even bass", { { "red", 55.0f }, { "gai", 8.0f }, { "war", 50.0f } } },
                       { "Clean guitar", { { "red", 38.0f }, { "gai", 4.0f }, { "hpf", 90.0f } } },
                       { "Firm hold", { { "red", 60.0f }, { "gai", 9.0f }, { "mod", 1.0f } } } }) {}

private:
    void clear() noexcept override { quick = slow = charge = 0.0f; }
    void update() noexcept override
    {
        threshold = -get (0) * 0.45f;
        slope = get (2) > 0.5f ? 0.9f : 0.67f;                       // 10:1 or 3:1 once past the corner
        attack = follow (10.0, fast());
        quickRelease = follow (60.0, fast());
        charging = follow (3000.0, fast());
        slowRelease = follow (500.0 + 3500.0 * juce::jlimit (0.0f, 1.0f, charge / 10.0f), fast());
        side.set (get (3), fast());
        outTarget = toGain (get (1));
        warmth = 0.05f + 0.006f * get (4);
        mixTarget = get (5) * 0.01f;
    }
    float reduce (float level) noexcept override
    {
        constexpr float knee = 12.0f;
        const float over = level - threshold;
        const float wanted = get (0) <= 0.0f || over <= -knee * 0.5f ? 0.0f : over >= knee * 0.5f ? over * slope : slope * juce::square (over + knee * 0.5f) / (2.0f * knee);
        const auto step = [&] (float& cell, float letGo) { cell = wanted > cell ? wanted + (cell - wanted) * attack : juce::jmax (wanted, cell * letGo); };
        step (quick, quickRelease);
        step (slow, slowRelease);
        const float gr = 0.5f * (quick + slow);
        charge = gr + (charge - gr) * charging;
        return gr;
    }
    float colour (float x) const noexcept override
    {
        const float d = warmth;
        return softClip (x * d + 0.25f * d * x * x * d) / d;         // mostly second harmonic
    }
    float threshold = -20.0f, slope = 0.67f, attack = 0, quickRelease = 0, slowRelease = 0, charging = 0, warmth = 0.2f, quick = 0, slow = 0, charge = 0;
};

//==============================================================================
/** Clean, with stepped controls, for holding a whole mix or drum bus together. */
class Bus final : public Character
{
public:
    explicit Bus (const juce::PluginDescription& d)
        : Character (d, { { "thr", "Threshold", "Level", -40, 0, -16 }, { "rat", "Ratio", "Level", 0, 3, 1, 0, "1.5:1|2:1|4:1|10:1" },
                          { "att", "Attack ms", "Timing", 0, 5, 4, 0, "0.1|0.3|1|3|10|30" }, { "rel", "Release s", "Timing", 0, 4, 4, 0, "0.1|0.3|0.6|1.2|Auto" },
                          { "hpf", "Ignore below", "Detector", 20, 500, 20, 100 }, { "gai", "Make-up", "Out", 0, 20, 0 }, { "mix", "Mix %", "Out", 0, 100, 100 } },
                     { { "Mix glue", { { "thr", -16.0f }, { "att", 5.0f }, { "gai", 1.5f }, { "hpf", 80.0f } } },
                       { "Drum bus", { { "thr", -20.0f }, { "rat", 2.0f }, { "att", 4.0f }, { "rel", 0.0f }, { "gai", 4.0f } } },
                       { "Metal drums, parallel", { { "thr", -34.0f }, { "rat", 3.0f }, { "att", 1.0f }, { "rel", 0.0f }, { "gai", 12.0f }, { "mix", 40.0f } } },
                       { "Guitar bus", { { "thr", -18.0f }, { "rat", 1.0f }, { "att", 5.0f }, { "rel", 1.0f }, { "hpf", 110.0f }, { "gai", 1.5f } } } }) {}

private:
    void clear() noexcept override { quick = slow = 0.0f; }
    void update() noexcept override
    {
        static constexpr float ratios[] = { 1.5f, 2.0f, 4.0f, 10.0f }, attacks[] = { 0.1f, 0.3f, 1.0f, 3.0f, 10.0f, 30.0f }, releases[] = { 100.0f, 300.0f, 600.0f, 1200.0f };
        threshold = get (0);
        slope = 1.0f - 1.0f / ratios[juce::jlimit (0, 3, (int) get (1))];
        attack = follow (attacks[juce::jlimit (0, 5, (int) get (2))], fast());
        automatic = (int) get (3) >= 4;
        release = follow (automatic ? 90.0 : releases[juce::jlimit (0, 3, (int) get (3))], fast());
        slowAttack = follow (250.0, fast());
        slowRelease = follow (1500.0, fast());
        side.set (get (4), fast());
        outTarget = toGain (get (5));
        mixTarget = get (6) * 0.01f;
    }
    float reduce (float level) noexcept override
    {
        constexpr float knee = 6.0f;
        const float over = level - threshold;
        const float wanted = over <= -knee * 0.5f ? 0.0f : over >= knee * 0.5f ? over * slope : slope * juce::square (over + knee * 0.5f) / (2.0f * knee);
        quick = wanted > quick ? wanted + (quick - wanted) * attack : juce::jmax (wanted, quick * release);
        // Auto: brief peaks let go at once, while sustained loudness is released slowly.
        slow = quick > slow ? quick + (slow - quick) * slowAttack : slow * slowRelease;
        return automatic ? juce::jmax (quick, slow) : quick;
    }
    float colour (float x) const noexcept override { return x; }
    float threshold = -16, slope = 0.5f, attack = 0, release = 0, slowAttack = 0, slowRelease = 0, quick = 0, slow = 0;
    bool automatic = true;
};
} // namespace

std::unique_ptr<juce::AudioPluginInstance> createCompressor (const juce::PluginDescription& d)
{
    if (d.fileOrIdentifier == "581:fet")     return std::make_unique<Fet> (d);
    if (d.fileOrIdentifier == "581:opto")    return std::make_unique<Opto> (d);
    if (d.fileOrIdentifier == "581:buscomp") return std::make_unique<Bus> (d);
    return {};
}
} // namespace sf::effects
