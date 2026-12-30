#include "BuiltInEffects.h"
#include "../Instruments/BuiltInPlugin.h"
#include <array>
#include <complex>

namespace sf
{
namespace
{
using namespace builtin;
constexpr double pi = juce::MathConstants<double>::pi;
float toDb (float g) { return juce::Decibels::gainToDecibels (g, -120.0f); }
float toGain (float db) { return juce::Decibels::decibelsToGain (db, -120.0f); }

/** An effect only has to supply process(). */
class Effect : public BuiltIn
{
public:
    using BuiltIn::BuiltIn;
    double getTailLengthSeconds() const override { return 0.0; }

    using juce::AudioPluginInstance::processBlock;
    void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) override
    {
        if (b.getNumSamples() == 0)
            return;
        update();
        process (b.getWritePointer (0), b.getWritePointer (1), b.getNumSamples());

        // Bad input can't be allowed to stay in the filters for ever.
        if (! std::isfinite (b.getSample (0, b.getNumSamples() - 1)) || ! std::isfinite (b.getSample (1, b.getNumSamples() - 1)))
        {
            b.clear();
            reset();
        }
    }

    /** Gain reduction in dB for the meter, highest since last asked. */
    float takeReduction() noexcept { return reduction.exchange (0.0f); }

protected:
    virtual void process (float* l, float* r, int n) noexcept = 0;       // in place
    void showReduction (float db) noexcept { if (db > reduction.load (std::memory_order_relaxed)) reduction.store (db, std::memory_order_relaxed); }

private:
    void render (float*, float*, int) noexcept final {}
    void noteOn (int, float) noexcept final {}
    void noteOff (int) noexcept final {}
    void allOff() noexcept final {}
    std::atomic<float> reduction { 0.0f };
};

/** Shows how far the gain is being pulled down. */
class ReductionMeter final : public juce::Component, private juce::Timer
{
public:
    explicit ReductionMeter (Effect& e) : effect (e) { setSize (380, 34); startTimerHz (30); }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds();
        g.setColour (juce::Colours::white.withAlpha (0.65f));
        g.setFont (juce::FontOptions (12.0f));
        g.drawText ("Reduction", r.removeFromLeft (70), juce::Justification::centredLeft);
        g.drawText (juce::String (shown, 1) + " dB", r.removeFromRight (62), juce::Justification::centredRight);
        const auto bar = r.reduced (4, 10).toFloat();
        g.setColour (juce::Colours::black.withAlpha (0.4f));
        g.fillRoundedRectangle (bar, 3.0f);
        g.setColour (juce::Colour (0xfff5cb3a));
        g.fillRoundedRectangle (bar.withLeft (bar.getRight() - bar.getWidth() * juce::jlimit (0.0f, 1.0f, shown / 24.0f)), 3.0f);
    }

private:
    void timerCallback() override
    {
        const float now = juce::jmax (effect.takeReduction(), shown * 0.85f);
        if (std::abs (now - shown) > 0.02f || now > 0.05f) { shown = now < 0.05f ? 0.0f : now; repaint(); }
    }
    Effect& effect;
    float shown = 0.0f;
};

//==============================================================================
/** A second-order filter, from the well-known Audio EQ Cookbook formulas. */
struct Biquad
{
    enum class Type { lowCut, highCut, lowShelf, highShelf, bell };

    void set (Type type, double rate, double hz, double db, double q) noexcept
    {
        const double w = 2.0 * pi * juce::jlimit (5.0, rate * 0.49, hz) / rate, c = std::cos (w), alpha = std::sin (w) / (2.0 * q);
        const double A = std::pow (10.0, db / 40.0), k = 2.0 * std::sqrt (A) * alpha;
        double a0 = 1.0;
        switch (type)
        {
            case Type::lowCut:    b0 = b2 = (1 + c) / 2; b1 = -(1 + c); a0 = 1 + alpha; a1 = -2 * c; a2 = 1 - alpha; break;
            case Type::highCut:   b0 = b2 = (1 - c) / 2; b1 = 1 - c;    a0 = 1 + alpha; a1 = -2 * c; a2 = 1 - alpha; break;
            case Type::bell:      b0 = 1 + alpha * A; b1 = a1 = -2 * c; b2 = 1 - alpha * A; a0 = 1 + alpha / A; a2 = 1 - alpha / A; break;
            case Type::lowShelf:
                b0 = A * ((A + 1) - (A - 1) * c + k); b1 = 2 * A * ((A - 1) - (A + 1) * c); b2 = A * ((A + 1) - (A - 1) * c - k);
                a0 = (A + 1) + (A - 1) * c + k;       a1 = -2 * ((A - 1) + (A + 1) * c);    a2 = (A + 1) + (A - 1) * c - k;
                break;
            case Type::highShelf:
                b0 = A * ((A + 1) + (A - 1) * c + k); b1 = -2 * A * ((A - 1) + (A + 1) * c); b2 = A * ((A + 1) + (A - 1) * c - k);
                a0 = (A + 1) - (A - 1) * c + k;       a1 = 2 * ((A - 1) - (A + 1) * c);      a2 = (A + 1) - (A - 1) * c - k;
                break;
        }
        b0 /= a0; b1 /= a0; b2 /= a0; a1 /= a0; a2 /= a0;
    }
    void setFlat() noexcept { b0 = 1.0; b1 = b2 = a1 = a2 = 0.0; }
    void reset() noexcept { z[0][0] = z[0][1] = z[1][0] = z[1][1] = 0.0; }

    float process (int channel, float in) noexcept
    {
        auto& s = z[channel];
        const double x = in, y = b0 * x + s[0];
        s[0] = b1 * x - a1 * y + s[1];
        s[1] = b2 * x - a2 * y;
        return (float) y;
    }
    double magnitudeAt (double hz, double rate) const
    {
        const auto e = std::polar (1.0, -2.0 * pi * hz / rate);
        return std::abs ((b0 + b1 * e + b2 * e * e) / (1.0 + a1 * e + a2 * e * e));
    }

    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0, z[2][2] {};
};

class Equaliser final : public Effect
{
public:
    explicit Equaliser (const juce::PluginDescription& d)
        : Effect (d, { { "lcf", "Low cut", "Cuts", 10, 1000, 10, 100 }, { "hcf", "High cut", "Cuts", 1000, 22000, 22000, 8000 },
                       { "lsf", "Freq", "Low shelf", 30, 600, 120, 150 }, { "lsg", "Gain", "Low shelf", -18, 18, 0 },
                       { "p1f", "Freq", "Low mid", 60, 4000, 400, 500 }, { "p1g", "Gain", "Low mid", -18, 18, 0 }, { "p1q", "Width Q", "Low mid", 0.3f, 10, 1, 1.5f },
                       { "p2f", "Freq", "High mid", 300, 12000, 2500, 2500 }, { "p2g", "Gain", "High mid", -18, 18, 0 }, { "p2q", "Width Q", "High mid", 0.3f, 10, 1, 1.5f },
                       { "hsf", "Freq", "High shelf", 1500, 16000, 8000, 6000 }, { "hsg", "Gain", "High shelf", -18, 18, 0 },
                       { "out", "Output", "Out", -18, 18, 0 } },
                  { { "Flat", {} },
                    { "Tight metal rhythm", { { "lcf", 90.0f }, { "hcf", 10500.0f }, { "p1f", 320.0f }, { "p1g", -3.0f }, { "p1q", 1.2f }, { "p2f", 3800.0f }, { "p2g", 2.0f } } },
                    { "Lead cut-through", { { "lcf", 120.0f }, { "p2f", 1800.0f }, { "p2g", 3.5f }, { "p2q", 0.8f }, { "hcf", 9000.0f } } },
                    { "Vocal air", { { "lcf", 90.0f }, { "p1f", 300.0f }, { "p1g", -2.5f }, { "hsf", 10000.0f }, { "hsg", 3.0f } } },
                    { "Bass weight", { { "lsf", 90.0f }, { "lsg", 3.0f }, { "p1f", 350.0f }, { "p1g", -3.0f }, { "hcf", 7000.0f } } } }) {}

    std::unique_ptr<juce::Component> createDisplay() override;

    /** The filters for a set of values. Cuts at the end of their range are off. */
    static void design (std::array<Biquad, 8>& f, const std::array<float, 13>& v, double fs) noexcept
    {
        using T = Biquad::Type;
        // Two stages each, tuned for a flat 24 dB per octave response
        const bool low = v[0] > 10.5f, high = v[1] < 21900.0f;
        for (int i = 0; i < 2; ++i)
        {
            const double q = i == 0 ? 0.541196 : 1.306563;
            if (low)  f[(size_t) i].set (T::lowCut, fs, v[0], 0.0, q);       else f[(size_t) i].setFlat();
            if (high) f[(size_t) i + 2].set (T::highCut, fs, v[1], 0.0, q);  else f[(size_t) i + 2].setFlat();
        }
        f[4].set (T::lowShelf, fs, v[2], v[3], 0.7071);
        f[5].set (T::bell, fs, v[4], v[5], v[6]);
        f[6].set (T::bell, fs, v[7], v[8], v[9]);
        f[7].set (T::highShelf, fs, v[10], v[11], 0.7071);
    }

private:
    static bool isLogarithmic (size_t i) { return i <= 2 || i == 4 || i == 6 || i == 7 || i == 9 || i == 10; }
    void update() noexcept override { for (size_t i = 0; i < target.size(); ++i) target[i] = get ((int) i); }
    void reset() override
    {
        update();
        now = target;
        for (auto& f : filters) f.reset();
        design (filters, now, rate);
    }
    void process (float* l, float* r, int n) noexcept override
    {
        for (int done = 0; done < n;)
        {
            const int run = juce::jmin (32, n - done);
            const float from = toGain (now[12]);
            bool moved = false;
            const float ease = 1.0f - std::exp (-(float) run / (0.01f * (float) rate));
            for (size_t i = 0; i < now.size(); ++i)
                if (! juce::exactlyEqual (now[i], target[i]))
                {
                    const float next = isLogarithmic (i) ? now[i] * std::pow (target[i] / now[i], ease) : now[i] + (target[i] - now[i]) * ease;
                    now[i] = std::abs (next - target[i]) < 1.0e-4f * juce::jmax (1.0f, std::abs (target[i])) ? target[i] : next;
                    moved = true;
                }
            if (moved)
                design (filters, now, rate);
            const float step = (toGain (now[12]) - from) / (float) run;
            for (int i = 0; i < run; ++i)
            {
                float a = l[done + i], b = r[done + i];
                for (auto& f : filters) { a = f.process (0, a); b = f.process (1, b); }
                const float g = from + step * (float) (i + 1);
                l[done + i] = a * g;
                r[done + i] = b * g;
            }
            done += run;
        }
    }
    std::array<Biquad, 8> filters;
    std::array<float, 13> now {}, target {};
};

/** What the equaliser does to each frequency. */
class ResponseGraph final : public juce::Component, private juce::Timer
{
public:
    explicit ResponseGraph (Equaliser& e) : eq (e) { setSize (380, 150); startTimerHz (20); }
    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        g.setColour (juce::Colours::black.withAlpha (0.4f));
        g.fillRoundedRectangle (r, 4.0f);
        g.setFont (juce::FontOptions (10.5f));
        const auto yFor = [&] (double db) { return r.getCentreY() - (float) db / 21.0f * r.getHeight() * 0.5f; };
        for (int db : { -12, 0, 12 })
        {
            g.setColour (juce::Colours::white.withAlpha (db == 0 ? 0.3f : 0.12f));
            g.fillRect (r.getX(), yFor (db), r.getWidth(), 1.0f);
            g.setColour (juce::Colours::white.withAlpha (0.5f));
            g.drawText (juce::String (db), juce::Rectangle<float> (4.0f, yFor (db) - 13.0f, 30.0f, 12.0f), juce::Justification::left);
        }
        for (int hz : { 50, 100, 200, 500, 1000, 2000, 5000, 10000 })
        {
            const float x = r.getWidth() * (float) (std::log (hz / 20.0) / std::log (1000.0));
            g.setColour (juce::Colours::white.withAlpha (0.12f));
            g.fillRect (x, r.getY(), 1.0f, r.getHeight());
            g.setColour (juce::Colours::white.withAlpha (0.5f));
            g.drawText (hz >= 1000 ? juce::String (hz / 1000) + "k" : juce::String (hz), juce::Rectangle<float> (x + 3.0f, r.getBottom() - 14.0f, 30.0f, 12.0f), juce::Justification::left);
        }
        const double rate = eq.getSampleRate() > 0.0 ? eq.getSampleRate() : 48000.0;
        std::array<Biquad, 8> f;
        Equaliser::design (f, values, rate);
        juce::Path line;
        for (int x = 0; x <= getWidth(); x += 2)
        {
            const double hz = juce::jmin (rate * 0.49, 20.0 * std::pow (1000.0, (double) x / getWidth()));
            double m = 1.0;
            for (auto& b : f) m *= b.magnitudeAt (hz, rate);
            const float y = juce::jlimit (r.getY() - 4.0f, r.getBottom() + 4.0f, yFor (20.0 * std::log10 (juce::jmax (1.0e-6, m)) + values[12]));
            if (x == 0) line.startNewSubPath (0.0f, y); else line.lineTo ((float) x, y);
        }
        g.reduceClipRegion (getLocalBounds());
        g.setColour (juce::Colour (0xff2f93ea));
        g.strokePath (line, juce::PathStrokeType (2.0f));
    }

private:
    void timerCallback() override
    {
        std::array<float, 13> v;
        for (size_t i = 0; i < v.size(); ++i) v[i] = eq.get ((int) i);
        if (v != values) { values = v; repaint(); }
    }
    Equaliser& eq;
    std::array<float, 13> values {};
};
std::unique_ptr<juce::Component> Equaliser::createDisplay() { return std::make_unique<ResponseGraph> (*this); }

//==============================================================================
class Compressor final : public Effect
{
public:
    explicit Compressor (const juce::PluginDescription& d)
        : Effect (d, { { "thr", "Threshold", "Level", -60, 0, -18 }, { "rat", "Ratio", "Level", 1, 20, 3, 4 }, { "kne", "Knee", "Level", 0, 24, 6 },
                       { "att", "Attack ms", "Timing", 0.1f, 200, 10, 15 }, { "rel", "Release ms", "Timing", 10, 2000, 120, 150 },
                       { "hpf", "Ignore below", "Detector", 10, 500, 10, 80 },
                       { "gai", "Make-up", "Out", 0, 24, 0 }, { "mix", "Mix %", "Out", 0, 100, 100 } },
                  { { "Gentle", { { "thr", -20.0f }, { "rat", 2.0f }, { "att", 20.0f }, { "rel", 200.0f }, { "gai", 2.0f } } },
                    { "Vocal", { { "thr", -22.0f }, { "rat", 3.5f }, { "att", 6.0f }, { "rel", 120.0f }, { "gai", 4.0f } } },
                    { "Drum punch", { { "thr", -18.0f }, { "rat", 4.0f }, { "att", 25.0f }, { "rel", 80.0f }, { "gai", 3.0f } } },
                    { "Bus glue", { { "thr", -14.0f }, { "rat", 2.0f }, { "att", 30.0f }, { "rel", 250.0f }, { "hpf", 90.0f }, { "kne", 10.0f } } },
                    { "Parallel smash", { { "thr", -35.0f }, { "rat", 12.0f }, { "att", 1.0f }, { "rel", 60.0f }, { "gai", 12.0f }, { "mix", 35.0f } } } }) {}
    std::unique_ptr<juce::Component> createDisplay() override { return std::make_unique<ReductionMeter> (*this); }

    /** Reduction in dB for a steady level, with a soft corner. */
    static float curve (float level, float threshold, float ratio, float knee) noexcept
    {
        const float over = level - threshold, slope = 1.0f - 1.0f / ratio;
        if (over <= -knee * 0.5f) return 0.0f;
        if (over >= knee * 0.5f || knee <= 0.0f) return over * slope;
        const float x = over + knee * 0.5f;
        return slope * x * x / (2.0f * knee);
    }

private:
    void update() noexcept override
    {
        attack = coefficient (get (3));
        release = coefficient (get (4));
        side.set (Biquad::Type::lowCut, rate, get (5), 0.0, 0.7071);
    }
    float coefficient (float ms) const noexcept { return std::exp (-1.0f / (0.001f * ms * (float) rate)); }
    void reset() override { side.reset(); held = smooth = 0.0f; gainNow = toGain (get (6)); mixNow = get (7) * 0.01f; }
    void process (float* l, float* r, int n) noexcept override
    {
        const float threshold = get (0), ratio = get (1), knee = get (2), ease = 1.0f / (0.01f * (float) rate);
        const float gainTarget = toGain (get (6)), mixTarget = get (7) * 0.01f;
        const bool filtered = get (5) > 10.5f;
        float most = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float a = filtered ? side.process (0, l[i]) : l[i], b = filtered ? side.process (1, r[i]) : r[i];
            const float wanted = curve (toDb (juce::jmax (std::abs (a), std::abs (b))), threshold, ratio, knee);
            held = juce::jmax (wanted, release * held + (1.0f - release) * wanted);       // falls slowly...
            smooth = attack * smooth + (1.0f - attack) * held;                            // ...and rises at the attack time
            most = juce::jmax (most, smooth);
            gainNow += (gainTarget - gainNow) * ease;
            mixNow += (mixTarget - mixNow) * ease;
            const float g = 1.0f - mixNow + mixNow * gainNow * toGain (-smooth);
            l[i] *= g;
            r[i] *= g;
        }
        showReduction (most);
    }
    Biquad side;
    float attack = 0, release = 0, held = 0, smooth = 0, gainNow = 1, mixNow = 1;
};

//==============================================================================
class Gate final : public Effect
{
public:
    explicit Gate (const juce::PluginDescription& d)
        : Effect (d, { { "thr", "Threshold", "Level", -90, 0, -50 }, { "hys", "Hysteresis", "Level", 0, 20, 6 }, { "rng", "Range", "Level", 0, 90, 80 },
                       { "att", "Attack ms", "Timing", 0.05f, 50, 0.5f, 3 }, { "hld", "Hold ms", "Timing", 0, 500, 30, 60 }, { "rel", "Release ms", "Timing", 5, 1000, 80, 100 } },
                  { { "High-gain guitar", { { "thr", -48.0f }, { "rel", 60.0f }, { "hld", 25.0f } } },
                    { "Tight djent", { { "thr", -38.0f }, { "att", 0.2f }, { "hld", 8.0f }, { "rel", 18.0f }, { "hys", 4.0f } } },
                    { "Snare", { { "thr", -30.0f }, { "att", 0.1f }, { "hld", 60.0f }, { "rel", 120.0f }, { "rng", 30.0f } } },
                    { "Room noise", { { "thr", -55.0f }, { "rng", 15.0f }, { "att", 3.0f }, { "hld", 150.0f }, { "rel", 300.0f } } } }) {}
    std::unique_ptr<juce::Component> createDisplay() override { return std::make_unique<ReductionMeter> (*this); }

private:
    void update() noexcept override {}
    void reset() override { open = false; level = 0.0f; holdLeft = 0; closed = get (2); }
    void process (float* l, float* r, int n) noexcept override
    {
        const float up = toGain (get (0)), down = toGain (get (0) - get (1)), range = get (2);
        const float fall = std::exp (-1.0f / (0.005f * (float) rate));                    // follows peaks between cycles of a low note
        const float opening = 1.0f - std::exp (-1.0f / (0.001f * get (3) * (float) rate)), closing = 1.0f - std::exp (-1.0f / (0.001f * get (5) * (float) rate));
        const int hold = (int) (0.001 * get (4) * rate);
        for (int i = 0; i < n; ++i)
        {
            level = juce::jmax (std::abs (l[i]), std::abs (r[i]), level * fall);
            if (level >= up)                { open = true; holdLeft = hold; }
            else if (open && level >= down) { holdLeft = hold; }
            else if (open && --holdLeft < 0) open = false;

            closed += ((open ? 0.0f : range) - closed) * (open ? opening : closing);
            const float g = closed < 0.001f ? 1.0f : toGain (-closed);
            l[i] *= g;
            r[i] *= g;
        }
        showReduction (closed);
    }
    bool open = false;
    int holdLeft = 0;
    float level = 0.0f, closed = 0.0f;           // reduction in dB
};

//==============================================================================
/** Reads between samples from a power-of-two ring. */
struct Ring
{
    void setSize (int n) { data.assign ((size_t) juce::nextPowerOfTwo (n), 0.0f); }
    void clear() noexcept { std::fill (data.begin(), data.end(), 0.0f); }
    void write (size_t at, float v) noexcept { data[at & (data.size() - 1)] = v; }
    float read (size_t at, float delay) const noexcept
    {
        const auto whole = (size_t) delay;
        const float part = delay - (float) whole;
        const auto mask = data.size() - 1;
        return data[(at - whole) & mask] * (1.0f - part) + data[(at - whole - 1) & mask] * part;
    }
    std::vector<float> data;
};

struct OnePole
{
    void setHz (double hz, double rate) noexcept { k = (float) (1.0 - std::exp (-2.0 * pi * juce::jmin (hz, rate * 0.45) / rate)); }
    float low (float x) noexcept { return z += k * (x - z); }
    float high (float x) noexcept { return x - low (x); }
    float k = 1.0f, z = 0.0f;
};

class Echo final : public Effect
{
public:
    explicit Echo (const juce::PluginDescription& d)
        : Effect (d, { { "syn", "Time", "Time", 0, 9, 4, 0, "Free|1/2|1/4 D|1/4|1/8 D|1/4 T|1/8|1/8 T|1/16" }, { "ms", "Free ms", "Time", 1, 2000, 350, 350 },
                       { "fbk", "Feedback %", "Repeats", 0, 95, 35 }, { "lc", "Low cut", "Repeats", 20, 1000, 120, 200 }, { "hc", "High cut", "Repeats", 500, 18000, 6000, 4000 },
                       { "pp", "Ping-pong %", "Out", 0, 100, 0 }, { "mix", "Mix %", "Out", 0, 100, 25 } },
                  { { "Dotted eighth", {} },
                    { "Lead quarter", { { "syn", 3.0f }, { "fbk", 30.0f }, { "mix", 22.0f }, { "hc", 4500.0f } } },
                    { "Slapback", { { "syn", 0.0f }, { "ms", 110.0f }, { "fbk", 5.0f }, { "mix", 30.0f } } },
                    { "Wide ping-pong", { { "syn", 4.0f }, { "pp", 100.0f }, { "fbk", 45.0f } } },
                    { "On a bus (wet only)", { { "syn", 3.0f }, { "mix", 100.0f } } } }) {}
    double getTailLengthSeconds() const override
    {
        const float f = get (2) * 0.01f;
        return juce::jmin (10.0, seconds.load() * (1.0 + get (5) * 0.01) * (f > 0.01f ? 1.0 + std::log (0.001) / std::log ((double) f) : 1.0));
    }

private:
    void prepareToPlay (double r, int n) override
    {
        for (auto& x : ring) x.setSize ((int) (r * 4.5));
        BuiltIn::prepareToPlay (r, n);
    }
    void reset() override
    {
        for (auto& x : ring) x.clear();
        for (auto& f : lows) f.z = 0.0f;
        for (auto& f : highs) f.z = 0.0f;
        update();
        delayNow = delay;
        mixNow = get (6) * 0.01f;
    }
    void update() noexcept override
    {
        static constexpr double quarters[] = { 0.0, 2.0, 1.5, 1.0, 0.75, 2.0 / 3.0, 0.5, 1.0 / 3.0, 0.25 };
        if (auto* head = getPlayHead())
            if (const auto p = head->getPosition())
                if (const auto bpm = p->getBpm())
                    tempo = *bpm;
        const int sync = juce::jlimit (0, 8, (int) get (0));
        const double s = juce::jlimit (0.001, 4.0, sync == 0 ? get (1) * 0.001 : quarters[sync] * 60.0 / juce::jmax (20.0, tempo));
        seconds.store (s);
        delay = (float) (s * rate);
        for (auto& f : lows) f.setHz (get (4), rate);
        for (auto& f : highs) f.setHz (get (3), rate);
    }
    void process (float* l, float* r, int n) noexcept override
    {
        const float feedback = get (2) * 0.01f, cross = get (5) * 0.01f, mix = get (6) * 0.01f, ease = 1.0f / (0.05f * (float) rate);
        for (int i = 0; i < n; ++i, ++at)
        {
            delayNow = std::abs (delay - delayNow) < 0.01f ? delay : delayNow + (delay - delayNow) * ease;      // glides, like tape
            mixNow += (mix - mixNow) * ease * 5.0f;
            const float a = highs[0].high (lows[0].low (ring[0].read (at, delayNow))), b = highs[1].high (lows[1].low (ring[1].read (at, delayNow)));
            // Ping-pong feeds both inputs to the left and swaps sides on every repeat.
            const float mono = (l[i] + r[i]) * 0.5f;
            ring[0].write (at, l[i] + (mono - l[i]) * cross + feedback * (a + (b - a) * cross) + 1.0e-20f);
            ring[1].write (at, r[i] * (1.0f - cross) + cross * a + feedback * b * (1.0f - cross) + 1.0e-20f);
            l[i] += (a - l[i]) * mixNow;
            r[i] += (b - r[i]) * mixNow;
        }
    }
    Ring ring[2];
    OnePole lows[2], highs[2];
    size_t at = 0;
    double tempo = 120.0;
    float delay = 1000.0f, delayNow = 1000.0f, mixNow = 0.25f;
    std::atomic<double> seconds { 0.35 };
};

//==============================================================================
/** Eight delay lines feeding each other through a loss-free matrix, with damping in the loop. */
class Reverb final : public Effect
{
public:
    explicit Reverb (const juce::PluginDescription& d)
        : Effect (d, { { "dec", "Decay s", "Space", 0.2f, 12, 1.8f, 2.5f }, { "siz", "Size %", "Space", 20, 100, 60 }, { "pre", "Pre-delay ms", "Space", 0, 200, 15, 40 },
                       { "dmp", "Damping", "Tone", 500, 18000, 6500, 5000 }, { "lc", "Low cut", "Tone", 20, 800, 150, 150 },
                       { "wid", "Width %", "Out", 0, 100, 100 }, { "mix", "Mix %", "Out", 0, 100, 20 } },
                  { { "Room", { { "dec", 0.7f }, { "siz", 30.0f }, { "pre", 4.0f }, { "mix", 18.0f } } },
                    { "Hall", { { "dec", 2.6f }, { "siz", 85.0f }, { "pre", 25.0f } } },
                    { "Plate", { { "dec", 1.6f }, { "siz", 45.0f }, { "pre", 8.0f }, { "dmp", 11000.0f }, { "lc", 220.0f } } },
                    { "Ambient lead", { { "dec", 6.0f }, { "siz", 100.0f }, { "pre", 40.0f }, { "dmp", 4500.0f }, { "mix", 35.0f } } },
                    { "On a bus (wet only)", { { "dec", 2.2f }, { "siz", 75.0f }, { "pre", 20.0f }, { "mix", 100.0f } } } }) {}
    double getTailLengthSeconds() const override { return get (0) + 0.2; }

private:
    static constexpr int lines = 8;
    static constexpr float lengths[lines] = { 0.0297f, 0.0371f, 0.0411f, 0.0437f, 0.0533f, 0.0617f, 0.0731f, 0.0797f };       // seconds at full size
    static constexpr float spread[4] = { 0.0047f, 0.0036f, 0.0127f, 0.0093f };

    void prepareToPlay (double r, int n) override
    {
        for (auto& x : loop) x.setSize ((int) (r * 0.1));
        for (auto& c : diffuse) for (auto& x : c) x.setSize ((int) (r * 0.02));
        for (auto& x : pre) x.setSize ((int) (r * 0.25));
        BuiltIn::prepareToPlay (r, n);
    }
    void reset() override
    {
        for (auto& x : loop) x.clear();
        for (auto& c : diffuse) for (auto& x : c) x.clear();
        for (auto& x : pre) x.clear();
        for (auto& f : damp) f.z = 0.0f;
        for (auto& f : cut) f.z = 0.0f;
        update();
        size = get (1) * 0.01f;
        preNow = preTarget;
        mixNow = get (6) * 0.01f;
    }
    void update() noexcept override
    {
        preTarget = 1.0f + get (2) * 0.001f * (float) rate;
        for (auto& f : damp) f.setHz (get (3), rate);
        for (auto& f : cut) f.setHz (get (4), rate);
    }
    void process (float* l, float* r, int n) noexcept override
    {
        const float decay = get (0), sizeTarget = get (1) * 0.01f, width = get (5) * 0.01f, mix = get (6) * 0.01f;
        const float ease = 1.0f / (0.1f * (float) rate);
        for (int k = 0; k < lines; ++k)
            feedback[k] = std::pow (10.0f, -3.0f * lengths[k] * size / decay);            // -60 dB after `decay` seconds
        for (int i = 0; i < n; ++i, ++at)
        {
            size += (sizeTarget - size) * ease;
            preNow += (preTarget - preNow) * ease;
            mixNow += (mix - mixNow) * ease * 10.0f;

            float in[2];
            const float* source[] = { l, r };
            for (int c = 0; c < 2; ++c)
            {
                pre[c].write (at, source[c][i] + 1.0e-20f);
                float x = cut[c].high (pre[c].read (at, preNow));
                for (int k = 0; k < 4; ++k)
                {
                    auto& a = diffuse[c][k];
                    const float old = a.read (at, (spread[k] + (float) c * 0.0003f) * (float) rate), into = x - 0.62f * old;
                    a.write (at, into);
                    x = old + 0.62f * into;
                }
                in[c] = x;
            }

            float out[lines], sum = 0.0f;
            for (int k = 0; k < lines; ++k)
                sum += out[k] = damp[k].low (loop[k].read (at, lengths[k] * size * (float) rate)) * feedback[k];
            for (int k = 0; k < lines; ++k)
                loop[k].write (at, in[k & 1] * 0.5f + out[k] - sum * (2.0f / lines));

            float a = out[0] - out[2] + out[4] - out[6], b = out[1] - out[3] + out[5] - out[7];
            const float mid = (a + b) * 0.5f, across = (a - b) * 0.5f * width;
            a = mid + across;
            b = mid - across;
            l[i] += (a - l[i]) * mixNow;
            r[i] += (b - r[i]) * mixNow;
        }
    }
    Ring loop[lines], diffuse[2][4], pre[2];
    OnePole damp[lines], cut[2];
    float feedback[lines] {};
    size_t at = 0;
    float size = 0.6f, preNow = 1.0f, preTarget = 1.0f, mixNow = 0.2f;
};

//==============================================================================
/** Looks ahead, so the gain is already down when a peak arrives. No sample leaves above the ceiling. */
class Limiter final : public Effect
{
public:
    explicit Limiter (const juce::PluginDescription& d)
        : Effect (d, { { "inp", "Drive dB", "Level", 0, 24, 0 }, { "cei", "Ceiling dB", "Level", -12, 0, -1 }, { "rel", "Release ms", "Level", 5, 1000, 80, 100 } },
                  { { "Safety", {} }, { "Louder", { { "inp", 4.0f }, { "rel", 60.0f } } }, { "Loud", { { "inp", 8.0f }, { "rel", 40.0f } } } }) {}
    std::unique_ptr<juce::Component> createDisplay() override { return std::make_unique<ReductionMeter> (*this); }

private:
    void prepareToPlay (double r, int n) override
    {
        ahead = juce::jmax (8, (int) (r * 0.002));
        for (auto& x : delayed) x.assign ((size_t) ahead, 0.0f);
        average.assign ((size_t) ahead + 1, 1.0f);
        lowest.assign ((size_t) ahead + 1, {});
        setLatencySamples (ahead);
        BuiltIn::prepareToPlay (r, n);
    }
    void reset() override
    {
        for (auto& x : delayed) std::fill (x.begin(), x.end(), 0.0f);
        std::fill (average.begin(), average.end(), 1.0f);
        sum = (double) average.size();
        head = count = 0;
        time = 0;
        gain = 1.0f;
        drive = toGain (get (0));
        ceiling = toGain (get (1));
        slot = oldest = 0;
    }
    void update() noexcept override {}
    void process (float* l, float* r, int n) noexcept override
    {
        const float driveTo = toGain (get (0)), ceilingTo = toGain (get (1)), ease = 1.0f / (0.02f * (float) rate);
        const float recover = 1.0f - std::exp (-1.0f / (0.001f * get (2) * (float) rate));
        const auto size = lowest.size();
        float least = 1.0f;
        for (int i = 0; i < n; ++i, ++time)
        {
            drive += (driveTo - drive) * ease;
            ceiling = std::abs (ceilingTo - ceiling) < 1.0e-4f ? ceilingTo : ceiling + (ceilingTo - ceiling) * ease;
            // Everything is scaled so that the limit is 1, which keeps a moving ceiling exact.
            const float x = l[i] * drive / ceiling, y = r[i] * drive / ceiling, peak = juce::jmax (std::abs (x), std::abs (y));
            const float wanted = peak > 1.0f ? 1.0f / peak : 1.0f;

            // The smallest gain wanted by any sample still in the delay, kept as an increasing queue
            while (count > 0 && lowest[(head + count - 1) % size].second >= wanted) --count;
            lowest[(head + count++) % size] = { time, wanted };
            if (lowest[head].first + (juce::int64) size <= time) { head = (head + 1) % size; --count; }

            gain = juce::jmin (lowest[head].second, gain + (1.0f - gain) * recover);
            sum += (double) gain - average[oldest];
            average[oldest] = gain;
            oldest = (oldest + 1) % average.size();
            const float g = (float) (sum / (double) average.size());
            least = juce::jmin (least, g);

            l[i] = juce::jlimit (-1.0f, 1.0f, std::exchange (delayed[0][slot], x) * g) * ceiling;
            r[i] = juce::jlimit (-1.0f, 1.0f, std::exchange (delayed[1][slot], y) * g) * ceiling;
            slot = (slot + 1) % delayed[0].size();
        }
        showReduction (-toDb (least));
    }
    int ahead = 96;
    std::vector<float> delayed[2], average;
    std::vector<std::pair<juce::int64, float>> lowest;
    size_t head = 0, count = 0, slot = 0, oldest = 0;
    juce::int64 time = 0;
    double sum = 0.0;
    float gain = 1.0f, drive = 1.0f, ceiling = 1.0f;
};
} // namespace

std::unique_ptr<juce::AudioPluginInstance> createBuiltInEffect (const juce::PluginDescription& d)
{
    if (d.fileOrIdentifier == "581:eq")         return std::make_unique<Equaliser> (d);
    if (d.fileOrIdentifier == "581:compressor") return std::make_unique<Compressor> (d);
    if (d.fileOrIdentifier == "581:gate")       return std::make_unique<Gate> (d);
    if (d.fileOrIdentifier == "581:delay")      return std::make_unique<Echo> (d);
    if (d.fileOrIdentifier == "581:reverb")     return std::make_unique<Reverb> (d);
    if (d.fileOrIdentifier == "581:limiter")    return std::make_unique<Limiter> (d);
    return {};
}

std::vector<juce::PluginDescription> getBuiltInEffects()
{
    std::vector<juce::PluginDescription> list;
    for (auto [id, name, category] : { std::tuple ("581:eq", "581 EQ", "Fx|EQ"), std::tuple ("581:compressor", "581 Compressor", "Fx|Dynamics"),
                                       std::tuple ("581:gate", "581 Gate", "Fx|Dynamics"), std::tuple ("581:delay", "581 Delay", "Fx|Delay"),
                                       std::tuple ("581:reverb", "581 Reverb", "Fx|Reverb"), std::tuple ("581:limiter", "581 Limiter", "Fx|Dynamics") })
    {
        juce::PluginDescription d;
        d.name = d.descriptiveName = name;
        d.pluginFormatName = "581";
        d.category = category;
        d.manufacturerName = "Built in";
        d.version = "1";
        d.fileOrIdentifier = id;
        d.uniqueId = juce::String (id).hashCode();
        d.numInputChannels = d.numOutputChannels = 2;
        list.push_back (d);
    }
    return list;
}
} // namespace sf
