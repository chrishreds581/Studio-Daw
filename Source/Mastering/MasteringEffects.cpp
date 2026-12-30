#include "../Mixer/EffectBase.h"
#include "Loudness.h"

namespace sf::effects
{
namespace
{
float follow (double ms, double rate) noexcept { return (float) std::exp (-1.0 / (0.001 * juce::jmax (1.0e-3, ms) * rate)); }

/** Splits into four bands that add back up to a flat response. */
class FourBands
{
public:
    void set (double rate, const std::array<float, 3>& hz) noexcept
    {
        for (int s = 0; s < 3; ++s)
        {
            const double w = 2.0 * pi * juce::jmin ((double) hz[(size_t) s], rate * 0.45) / rate, c = std::cos (w), alpha = std::sin (w) * 0.70710678118654752, a0 = 1 + alpha;
            for (auto* f : { &low[s][0], &low[s][1] })   { f->b1 = (1 - c) / a0;  f->b0 = f->b2 = 0.5 * f->b1; }
            for (auto* f : { &high[s][0], &high[s][1] }) { f->b1 = -(1 + c) / a0; f->b0 = f->b2 = -0.5 * f->b1; }
            // What a low and high pair add up to: all-pass. The other branch needs the same turn.
            turn[s].b0 = (1 - alpha) / a0; turn[s].b1 = -2 * c / a0; turn[s].b2 = 1.0;
            for (auto* f : { &low[s][0], &low[s][1], &high[s][0], &high[s][1], &turn[s] }) { f->a1 = -2 * c / a0; f->a2 = (1 - alpha) / a0; }
        }
    }
    void reset() noexcept { for (int s = 0; s < 3; ++s) { turn[s].reset(); for (int i = 0; i < 2; ++i) { low[s][i].reset(); high[s][i].reset(); } } }
    std::array<double, 4> split (int ch, double x) noexcept
    {
        const double under = turn[2].process (ch, low[1][1].process (ch, low[1][0].process (ch, x)));
        const double above = turn[0].process (ch, high[1][1].process (ch, high[1][0].process (ch, x)));
        return { low[0][1].process (ch, low[0][0].process (ch, under)), high[0][1].process (ch, high[0][0].process (ch, under)),
                 low[2][1].process (ch, low[2][0].process (ch, above)), high[2][1].process (ch, high[2][0].process (ch, above)) };
    }

private:
    Matched low[3][2], high[3][2], turn[3];
};

/** Keeps the crossover points in order and moves them smoothly. */
struct Crossovers
{
    std::array<float, 3> now {}, target {};
    void aim (float a, float b, float c) noexcept { target = { a, juce::jmax (b, a * 1.5f), juce::jmax (c, juce::jmax (b, a * 1.5f) * 1.5f) }; }
    bool glide (float ease) noexcept
    {
        bool moving = false;
        for (size_t i = 0; i < 3; ++i)
            if (! juce::exactlyEqual (now[i], target[i]))
            {
                now[i] *= std::pow (target[i] / now[i], ease);
                if (std::abs (now[i] - target[i]) < 0.05f) now[i] = target[i];
                moving = true;
            }
        return moving;
    }
};

//==============================================================================
class Multiband final : public Effect
{
public:
    explicit Multiband (const juce::PluginDescription& d)
        : Effect (d, { { "x1", "Low split", "Splits", 40, 400, 120, 130 }, { "x2", "Mid split", "Splits", 200, 4000, 900, 900 }, { "x3", "High split", "Splits", 2000, 14000, 5000, 5000 },
                       { "mix", "Mix %", "Splits", 0, 100, 100 }, { "out", "Output", "Splits", -12, 12, 0 },
                       { "t1", "Threshold", "Low", -60, 0, -22 }, { "r1", "Ratio", "Low", 1, 10, 2, 3 }, { "a1", "Attack", "Low", 0.5f, 200, 30, 25 }, { "e1", "Release", "Low", 20, 1500, 180, 200 }, { "g1", "Gain", "Low", -12, 12, 0 }, { "s1", "Listen", "Low", 0, 1, 0, 0, "All|Solo" },
                       { "t2", "Threshold", "Low mid", -60, 0, -24 }, { "r2", "Ratio", "Low mid", 1, 10, 2, 3 }, { "a2", "Attack", "Low mid", 0.5f, 200, 20, 25 }, { "e2", "Release", "Low mid", 20, 1500, 140, 200 }, { "g2", "Gain", "Low mid", -12, 12, 0 }, { "s2", "Listen", "Low mid", 0, 1, 0, 0, "All|Solo" },
                       { "t3", "Threshold", "High mid", -60, 0, -26 }, { "r3", "Ratio", "High mid", 1, 10, 2, 3 }, { "a3", "Attack", "High mid", 0.5f, 200, 10, 25 }, { "e3", "Release", "High mid", 20, 1500, 100, 200 }, { "g3", "Gain", "High mid", -12, 12, 0 }, { "s3", "Listen", "High mid", 0, 1, 0, 0, "All|Solo" },
                       { "t4", "Threshold", "High", -60, 0, -30 }, { "r4", "Ratio", "High", 1, 10, 2, 3 }, { "a4", "Attack", "High", 0.5f, 200, 5, 25 }, { "e4", "Release", "High", 20, 1500, 80, 200 }, { "g4", "Gain", "High", -12, 12, 0 }, { "s4", "Listen", "High", 0, 1, 0, 0, "All|Solo" } },
                  { { "Gentle master", {} },
                    { "Tighten the low end", { { "x1", 110.0f }, { "t1", -28.0f }, { "r1", 4.0f }, { "g1", 1.5f }, { "r2", 1.5f }, { "r3", 1.2f }, { "r4", 1.2f } } },
                    { "Dense metal", { { "t1", -26.0f }, { "r1", 3.5f }, { "g1", 1.5f }, { "t2", -28.0f }, { "r2", 2.5f }, { "t3", -30.0f }, { "r3", 2.5f }, { "g3", 1.0f }, { "t4", -34.0f }, { "r4", 2.5f }, { "g4", 1.5f } } },
                    { "Tame harsh highs", { { "x3", 3500.0f }, { "r1", 1.0f }, { "r2", 1.0f }, { "t3", -26.0f }, { "r3", 1.6f }, { "t4", -34.0f }, { "r4", 4.0f }, { "a4", 2.0f } } } }) {}
    std::unique_ptr<juce::Component> createDisplay() override;
    float takeBand (int b) noexcept { return meters[(size_t) b].exchange (0.0f); }

private:
    static constexpr int perBand = 6, firstBand = 5;
    struct Band { float threshold = -20, slope = 0.5f, attack = 0, release = 0, gain = 1, gainNow = 1, peak = 0, reduction = 0; bool solo = false; };
    void update() noexcept override
    {
        crossovers.aim (get (0), get (1), get (2));
        for (int b = 0; b < 4; ++b)
        {
            const int p = firstBand + b * perBand;
            auto& x = bands[(size_t) b];
            x.threshold = get (p); x.slope = 1.0f - 1.0f / get (p + 1);
            x.attack = follow (get (p + 2), rate); x.release = follow (get (p + 3), rate);
            x.solo = get (p + 5) > 0.5f;
            x.gain = toGain (get (p + 4));
        }
        bool any = false;
        for (auto& x : bands) any = any || x.solo;
        for (auto& x : bands) if (any && ! x.solo) x.gain = 0.0f;
    }
    void reset() override
    {
        update();
        crossovers.now = crossovers.target;
        splitter.reset();
        dry.reset();
        splitter.set (rate, crossovers.now);
        dry.set (rate, crossovers.now);
        for (auto& b : bands) { b.gainNow = b.gain; b.peak = b.reduction = 0.0f; }
        mixNow = get (3) * 0.01f;
        outNow = toGain (get (4));
    }
    void process (float* l, float* r, int n) noexcept override
    {
        const float mix = get (3) * 0.01f, out = toGain (get (4)), ease = 1.0f / (0.01f * (float) rate);
        const float droops[] = { follow (60.0, rate), follow (25.0, rate), follow (12.0, rate), follow (8.0, rate) };      // slower than one cycle of the lowest note in each
        std::array<float, 4> most {};
        for (int i = 0; i < n; ++i)
        {
            if ((i & 31) == 0 && crossovers.glide (0.08f)) { splitter.set (rate, crossovers.now); dry.set (rate, crossovers.now); }
            const auto a = splitter.split (0, l[i]), b = splitter.split (1, r[i]);
            double x = 0, y = 0;
            for (size_t k = 0; k < 4; ++k)
            {
                auto& band = bands[k];
                const float level = (float) juce::jmax (std::abs (a[k]), std::abs (b[k]));
                band.peak = level > band.peak ? level : level + (band.peak - level) * droops[k];
                constexpr float knee = 6.0f;
                const float over = toDb (band.peak) - band.threshold;
                const float wanted = over <= -knee * 0.5f ? 0.0f : over >= knee * 0.5f ? over * band.slope : band.slope * juce::square (over + knee * 0.5f) / (2.0f * knee);
                band.reduction = wanted + (band.reduction - wanted) * (wanted > band.reduction ? band.attack : band.release);
                most[k] = juce::jmax (most[k], band.reduction);
                band.gainNow += (band.gain - band.gainNow) * ease;
                const double g = toGain (-band.reduction) * band.gainNow;
                x += a[k] * g;
                y += b[k] * g;
            }
            mixNow += (mix - mixNow) * ease;
            outNow += (out - outNow) * ease;
            // The dry side takes the same turns through the filters, so the two can be mixed without a hollow sound.
            const auto da = dry.split (0, l[i]), db = dry.split (1, r[i]);
            const double u = da[0] + da[1] + da[2] + da[3], v = db[0] + db[1] + db[2] + db[3];
            l[i] = (float) (u + (x - u) * mixNow) * outNow;
            r[i] = (float) (v + (y - v) * mixNow) * outNow;
        }
        for (size_t k = 0; k < 4; ++k)
            if (most[k] > meters[k].load (std::memory_order_relaxed)) meters[k].store (most[k], std::memory_order_relaxed);
    }
    Crossovers crossovers;
    FourBands splitter, dry;
    std::array<Band, 4> bands;
    std::array<std::atomic<float>, 4> meters {};
    float mixNow = 1, outNow = 1;
};

/** Reduction in each band, side by side. */
class BandMeters final : public juce::Component, private juce::Timer
{
public:
    explicit BandMeters (Multiband& m) : effect (m) { setSize (380, 96); startTimerHz (30); }
    void paint (juce::Graphics& g) override
    {
        static const char* names[] = { "Low", "Low mid", "High mid", "High" };
        g.setFont (juce::FontOptions (12.0f));
        for (int b = 0; b < 4; ++b)
        {
            auto row = getLocalBounds().withHeight (24).translated (0, b * 24);
            g.setColour (findColour (juce::Label::textColourId).withAlpha (0.75f));
            g.drawText (names[b], row.removeFromLeft (70), juce::Justification::centredLeft);
            g.drawText (juce::String (shown[(size_t) b], 1) + " dB", row.removeFromRight (62), juce::Justification::centredRight);
            const auto bar = row.reduced (4, 7).toFloat();
            g.setColour (juce::Colour (0xff101214));
            g.fillRoundedRectangle (bar, 3.0f);
            g.setColour (juce::Colour (0xfff5cb3a));
            g.fillRoundedRectangle (bar.withLeft (bar.getRight() - bar.getWidth() * juce::jlimit (0.0f, 1.0f, shown[(size_t) b] / 18.0f)), 3.0f);
        }
    }
private:
    void timerCallback() override { for (int b = 0; b < 4; ++b) shown[(size_t) b] = juce::jmax (effect.takeBand (b), shown[(size_t) b] * 0.85f); repaint(); }
    Multiband& effect;
    std::array<float, 4> shown {};
};
std::unique_ptr<juce::Component> Multiband::createDisplay() { return std::make_unique<BandMeters> (*this); }

//==============================================================================
/** Width for each part of the spectrum, with the bottom kept in the middle. */
class Imager final : public Effect
{
public:
    explicit Imager (const juce::PluginDescription& d)
        : Effect (d, { { "x1", "Low split", "Splits", 40, 400, 120, 130 }, { "x2", "Mid split", "Splits", 200, 4000, 700, 900 }, { "x3", "High split", "Splits", 2000, 14000, 5000, 5000 },
                       { "w1", "Low %", "Width", 0, 200, 0 }, { "w2", "Low mid %", "Width", 0, 200, 100 }, { "w3", "High mid %", "Width", 0, 200, 110 }, { "w4", "High %", "Width", 0, 200, 120 },
                       { "bal", "Balance", "Out", -100, 100, 0 }, { "mon", "Check in mono", "Out", 0, 1, 0, 0, "Stereo|Mono" } },
                  { { "Mono lows, open highs", {} },
                    { "Untouched", { { "w1", 100.0f }, { "w3", 100.0f }, { "w4", 100.0f } } },
                    { "Wide guitars", { { "w2", 115.0f }, { "w3", 145.0f }, { "w4", 135.0f } } },
                    { "Narrow and solid", { { "w2", 80.0f }, { "w3", 85.0f }, { "w4", 90.0f } } } }) {}
    std::unique_ptr<juce::Component> createDisplay() override;
    float getCorrelation() const noexcept { return correlation.load(); }

private:
    void update() noexcept override
    {
        crossovers.aim (get (0), get (1), get (2));
        const bool mono = get (8) > 0.5f;
        for (int b = 0; b < 4; ++b) width[(size_t) b] = mono ? 0.0f : get (3 + b) * 0.01f;
        const float balance = get (7) * 0.01f;
        left = juce::jmin (1.0f, 1.0f - balance);
        right = juce::jmin (1.0f, 1.0f + balance);
    }
    void reset() override
    {
        update();
        crossovers.now = crossovers.target;
        splitter.reset();
        splitter.set (rate, crossovers.now);
        now = width;
        leftNow = left; rightNow = right;
        lr = ll = rr = 0.0;
    }
    void process (float* l, float* r, int n) noexcept override
    {
        const float ease = 1.0f / (0.02f * (float) rate);
        const double forget = 1.0 / (0.3 * rate);
        for (int i = 0; i < n; ++i)
        {
            if ((i & 31) == 0 && crossovers.glide (0.08f)) splitter.set (rate, crossovers.now);
            // Only the sides are scaled, so the mono sum never changes.
            const auto m = splitter.split (0, 0.5 * (l[i] + r[i])), s = splitter.split (1, 0.5 * (l[i] - r[i]));
            double middle = 0, side = 0;
            for (size_t k = 0; k < 4; ++k)
            {
                now[k] += (width[k] - now[k]) * ease;
                middle += m[k];
                side += s[k] * now[k];
            }
            leftNow += (left - leftNow) * ease;
            rightNow += (right - rightNow) * ease;
            const double a = (middle + side) * leftNow, b = (middle - side) * rightNow;
            lr += (a * b - lr) * forget;
            ll += (a * a - ll) * forget;
            rr += (b * b - rr) * forget;
            l[i] = (float) a;
            r[i] = (float) b;
        }
        const double power = std::sqrt (ll * rr);
        correlation.store (power > 1.0e-9 ? (float) (lr / power) : 0.0f, std::memory_order_relaxed);
    }
    Crossovers crossovers;
    FourBands splitter;
    std::array<float, 4> width {}, now {};
    float left = 1, right = 1, leftNow = 1, rightNow = 1;
    double lr = 0, ll = 0, rr = 0;
    std::atomic<float> correlation { 0.0f };
};

/** +1 is mono, 0 is wide, and below 0 sounds will vanish on a mono speaker. */
class CorrelationMeter final : public juce::Component, private juce::Timer
{
public:
    explicit CorrelationMeter (Imager& i) : effect (i) { setSize (380, 34); startTimerHz (30); }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds();
        g.setColour (findColour (juce::Label::textColourId).withAlpha (0.75f));
        g.setFont (juce::FontOptions (12.0f));
        g.drawText ("Correlation", r.removeFromLeft (76), juce::Justification::centredLeft);
        g.drawText (juce::String (shown, 2), r.removeFromRight (46), juce::Justification::centredRight);
        const auto bar = r.reduced (4, 11).toFloat();
        g.setColour (juce::Colour (0xff101214));
        g.fillRoundedRectangle (bar, 3.0f);
        g.setColour (shown < 0.0f ? juce::Colour (0xfff23b45) : juce::Colour (0xff3fd07f));
        const float middle = bar.getCentreX(), end = middle + shown * bar.getWidth() * 0.5f;
        g.fillRect (juce::Rectangle<float>::leftTopRightBottom (juce::jmin (middle, end), bar.getY(), juce::jmax (middle, end) + 1.0f, bar.getBottom()));
    }
private:
    void timerCallback() override { shown += (effect.getCorrelation() - shown) * 0.3f; repaint(); }
    Imager& effect;
    float shown = 0.0f;
};
std::unique_ptr<juce::Component> Imager::createDisplay() { return std::make_unique<CorrelationMeter> (*this); }

//==============================================================================
/** The last thing on a master. Turns the level up while keeping even the peaks between samples under the ceiling. */
class Maximizer final : public Effect
{
public:
    explicit Maximizer (const juce::PluginDescription& d)
        : Effect (d, { { "drv", "Loudness dB", "Level", 0, 24, 3 }, { "cei", "Ceiling dBTP", "Level", -6, 0, -1 }, { "rel", "Release", "Level", 0, 3, 0, 0, "Auto|Fast|Medium|Slow" }, { "lnk", "Stereo link %", "Level", 0, 100, 100 } },
                  { { "Streaming", {} }, { "Loud rock", { { "drv", 6.0f }, { "cei", -0.8f } } }, { "Loud metal", { { "drv", 9.0f }, { "cei", -0.5f }, { "lnk", 70.0f } } }, { "Safety only", { { "drv", 0.0f } } } }) {}
    std::unique_ptr<juce::Component> createDisplay() override { return std::make_unique<HistoryDisplay> (*this); }

private:
    /** A look-ahead limiter to a ceiling of 1. */
    struct Stage
    {
        struct Channel
        {
            TruePeakFollower peak;
            std::vector<float> waiting, average;
            std::vector<std::pair<juce::int64, float>> lowest;        // smallest gain wanted by anything still waiting
            size_t head = 0, count = 0;
            double sum = 0;
            float gain = 1, slow = 1, before = 0;
        };
        void prepare (int frames)
        {
            ahead = frames;
            for (auto& c : channels)
            {
                c.waiting.assign ((size_t) getLatency(), 0.0f);
                c.average.assign ((size_t) ahead, 1.0f);
                c.lowest.assign ((size_t) ahead + 3, {});
            }
        }
        int getLatency() const noexcept { return ahead + TruePeakFollower::latency + 1; }
        void reset() noexcept
        {
            for (auto& c : channels)
            {
                c.peak.reset();
                std::fill (c.waiting.begin(), c.waiting.end(), 0.0f);
                std::fill (c.average.begin(), c.average.end(), 1.0f);
                c.sum = (double) c.average.size();
                c.head = c.count = 0;
                c.gain = c.slow = 1;
                c.before = 0;
            }
            time = 0;
            slot = oldest = 0;
        }
        /** Replaces x with the limited signal from getLatency() ago, and returns the lower of the two gains. */
        float process (float (&x)[2], float link, float recover, float sink, float rise, bool automatic) noexcept
        {
            const int hold = ahead + 2;
            float wanted[2], least = 1.0f;
            for (int c = 0; c < 2; ++c)
            {
                const float peak = channels[c].peak.push (x[c]), most = juce::jmax (peak, channels[c].before);        // the points on both sides of the sample
                channels[c].before = peak;
                wanted[c] = most > 1.0f ? 1.0f / most : 1.0f;
            }
            const float both = juce::jmin (wanted[0], wanted[1]);
            for (int c = 0; c < 2; ++c)
            {
                auto& s = channels[c];
                const float want = wanted[c] + (both - wanted[c]) * link;
                const auto size = s.lowest.size();
                while (s.count > 0 && s.lowest[(s.head + s.count - 1) % size].second >= want) --s.count;
                s.lowest[(s.head + s.count++) % size] = { time, want };
                if (s.lowest[s.head].first + hold <= time) { s.head = (s.head + 1) % size; --s.count; }

                s.gain = juce::jmin (s.lowest[s.head].second, s.gain + (1.0f - s.gain) * recover);
                // Auto: after steady limiting the gain comes back slowly, so it doesn't pump; a lone peak recovers at once.
                s.slow += (s.gain - s.slow) * (s.gain < s.slow ? sink : rise);
                const float use = automatic ? juce::jmin (s.gain, s.slow) : s.gain;
                s.sum += (double) use - s.average[oldest];
                s.average[oldest] = use;
                const float g = (float) (s.sum / (double) s.average.size());
                least = juce::jmin (least, g);
                x[c] = std::exchange (s.waiting[slot], x[c]) * g;
            }
            ++time;
            slot = (slot + 1) % channels[0].waiting.size();
            oldest = (oldest + 1) % channels[0].average.size();
            return least;
        }
        Channel channels[2];
        int ahead = 120;
        size_t slot = 0, oldest = 0;
        juce::int64 time = 0;
    };

    void prepareToPlay (double r, int n) override
    {
        main.prepare (juce::jmax (16, (int) (r * 0.0025)));
        last.prepare (juce::jmax (16, (int) (r * 0.0007)));
        setLatencySamples (main.getLatency() + last.getLatency());
        BuiltIn::prepareToPlay (r, n);
    }
    void reset() override
    {
        main.reset();
        last.reset();
        drive = toGain (get (0));
        ceiling = toGain (get (1) - margin);
    }
    void update() noexcept override {}
    void process (float* l, float* r, int n) noexcept override
    {
        const float driveTo = toGain (get (0)), ceilingTo = toGain (get (1) - margin), ease = 1.0f / (0.02f * (float) rate), link = get (3) * 0.01f;
        const int mode = juce::jlimit (0, 3, (int) get (2));
        static constexpr double releases[] = { 60, 40, 160, 600 };
        const float recover = 1.0f - follow (releases[mode], rate), sink = 1.0f - follow (180.0, rate), rise = 1.0f - follow (900.0, rate), quick = 1.0f - follow (30.0, rate);
        float least = 1.0f;
        for (int i = 0; i < n; ++i)
        {
            drive = std::abs (driveTo - drive) < 1.0e-5f ? driveTo : drive + (driveTo - drive) * ease;
            ceiling = std::abs (ceilingTo - ceiling) < 1.0e-5f ? ceilingTo : ceiling + (ceilingTo - ceiling) * ease;
            float x[2] = { l[i] * drive / ceiling, r[i] * drive / ceiling };
            least = juce::jmin (least, main.process (x, link, recover, sink, rise, mode == 0));
            // The moving gain itself makes small new peaks between samples; a second, gentle pass catches them.
            last.process (x, 0.0f, quick, 0.0f, 0.0f, false);
            l[i] = juce::jlimit (-1.0f, 1.0f, x[0]) * ceiling;
            r[i] = juce::jlimit (-1.0f, 1.0f, x[1]) * ceiling;
        }
        showReduction (-toDb (least));
    }
    static constexpr float margin = 0.05f;           // dB
    Stage main, last;
    float drive = 1, ceiling = 1;
};
} // namespace

std::unique_ptr<juce::AudioPluginInstance> createMasteringEffect (const juce::PluginDescription& d)
{
    if (d.fileOrIdentifier == "581:multiband") return std::make_unique<Multiband> (d);
    if (d.fileOrIdentifier == "581:imager")    return std::make_unique<Imager> (d);
    if (d.fileOrIdentifier == "581:maximizer") return std::make_unique<Maximizer> (d);
    return {};
}
} // namespace sf::effects
