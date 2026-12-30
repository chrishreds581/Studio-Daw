#pragma once
#include "BuiltInEffects.h"
#include "../Instruments/BuiltInPlugin.h"
#include <juce_dsp/juce_dsp.h>
#include <array>

/** Shared by 581's own effects. */
namespace sf::effects
{
using namespace builtin;
inline constexpr double pi = juce::MathConstants<double>::pi;
inline float toDb (float g) { return juce::Decibels::gainToDecibels (g, -120.0f); }
inline float toGain (float db) { return juce::Decibels::decibelsToGain (db, -120.0f); }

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
        const bool listening = getBusCount (true) > 1 && getChannelCountOfBus (true, 1) == 2 && b.getNumChannels() >= 4;
        key[0] = listening ? b.getReadPointer (2) : nullptr;
        key[1] = listening ? b.getReadPointer (3) : nullptr;
        process (b.getWritePointer (0), b.getWritePointer (1), b.getNumSamples());
        if (const float p = juce::jmax (b.getMagnitude (0, 0, b.getNumSamples()), b.getMagnitude (1, 0, b.getNumSamples())); p > loudest.load (std::memory_order_relaxed))
            loudest.store (p, std::memory_order_relaxed);

        // Bad input can't be allowed to stay in the filters for ever.
        if (! std::isfinite (b.getSample (0, b.getNumSamples() - 1)) || ! std::isfinite (b.getSample (1, b.getNumSamples() - 1)))
        {
            b.clear();
            reset();
        }
    }

    /** Gain reduction in dB for the meter, highest since last asked. */
    float takeReduction() noexcept { return reduction.exchange (0.0f); }
    /** Highest output level since last asked, for displays. */
    float takePeak() noexcept { return loudest.exchange (0.0f); }

protected:
    virtual void process (float* l, float* r, int n) noexcept = 0;       // in place
    /** What another track is sending to this plugin's sidechain, or null when it should listen to its own input. */
    const float* key[2] {};
    void showReduction (float db) noexcept { if (db > reduction.load (std::memory_order_relaxed)) reduction.store (db, std::memory_order_relaxed); }

private:
    void render (float*, float*, int) noexcept final {}
    void noteOn (int, float) noexcept final {}
    void noteOff (int) noexcept final {}
    void allOff() noexcept final {}
    std::atomic<float> reduction { 0.0f }, loudest { 0.0f };
};

/** Shows how far the gain is being pulled down. */
class ReductionMeter final : public juce::Component, private juce::Timer
{
public:
    explicit ReductionMeter (Effect& e) : effect (e) { setSize (380, 34); startTimerHz (30); }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds();
        g.setColour (findColour (juce::Label::textColourId).withAlpha (0.75f));
        g.setFont (juce::FontOptions (12.0f));
        g.drawText ("Reduction", r.removeFromLeft (70), juce::Justification::centredLeft);
        g.drawText (juce::String (shown, 1) + " dB", r.removeFromRight (62), juce::Justification::centredRight);
        const auto bar = r.reduced (4, 10).toFloat();
        g.setColour (juce::Colour (0xff101214));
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
/** Second-order filters that keep their analogue shape right up to the top of the spectrum. The poles are mapped
    exactly, and the zeros are then solved so that the response meets the analogue one at chosen points: usually 0 Hz,
    the filter's own frequency and half the sample rate. Ordinary digital filters squash everything above about 10 kHz. */
struct Matched
{
    enum class Type { bell, lowShelf, highShelf, lowCut, highCut, notch };

    void set (Type, double rate, double hz, double db, double q) noexcept;
    void setFlat() noexcept { b0 = 1.0; b1 = b2 = a1 = a2 = 0.0; }
    void reset() noexcept { for (auto& c : z) c[0] = c[1] = 0.0; }
    double process (int channel, double x) noexcept
    {
        auto& s = z[channel];
        const double y = b0 * x + s[0];
        s[0] = b1 * x - a1 * y + s[1];
        s[1] = b2 * x - a2 * y;
        return y;
    }
    double magnitudeAt (double hz, double rate) const;
    /** The analogue response being aimed for; x is frequency relative to the filter's. */
    static double analogue (Type, double x, double db, double q);

    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0, z[2][2] {};
};

/** Runs a distorting stage at a multiple of the sample rate so that harmonics above the limit don't fold back. */
class Oversampler
{
public:
    /** 2 to the power `stages` times the rate. */
    void prepare (int stages, int maxBlock);
    void reset() noexcept                         { if (engine != nullptr) engine->reset(); }
    int getLatency() const                        { return engine != nullptr ? juce::roundToInt (engine->getLatencyInSamples()) : 0; }

    template <typename Function>                  // f (float* left, float* right, int frames), at the higher rate
    void process (float* l, float* r, int n, Function&& f) noexcept
    {
        float* channels[] = { l, r };
        juce::dsp::AudioBlock<float> block (channels, 2, (size_t) n);
        auto up = engine->processSamplesUp (block);
        f (up.getChannelPointer (0), up.getChannelPointer (1), (int) up.getNumSamples());
        engine->processSamplesDown (block);
    }

private:
    std::unique_ptr<juce::dsp::Oversampling<float>> engine;
};

/** A smooth limiter curve, close to tanh and much quicker. */
inline float softClip (float x) noexcept
{
    x = juce::jlimit (-3.0f, 3.0f, x);
    return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}

/** A whole-sample delay for keeping a clean path beside a processed one. */
struct FixedDelay
{
    void prepare (int frames) { for (auto& d : data) d.assign ((size_t) juce::jmax (1, frames), 0.0f); length = frames; at = 0; }
    void reset() noexcept { for (auto& d : data) std::fill (d.begin(), d.end(), 0.0f); }
    void process (float* l, float* r, int n) noexcept
    {
        if (length == 0) return;
        for (int i = 0; i < n; ++i)
        {
            std::swap (l[i], data[0][at]);
            std::swap (r[i], data[1][at]);
            if (++at == data[0].size()) at = 0;
        }
    }
    std::vector<float> data[2];
    size_t at = 0;
    int length = 0;
};

/** The last few seconds of a compressor at work: level filled in, reduction hanging from the top. */
class HistoryDisplay final : public juce::Component, private juce::Timer
{
public:
    explicit HistoryDisplay (Effect& e) : effect (e) { history.fill ({ -120.0f, 0.0f }); setSize (380, 110); startTimerHz (40); }
    void paint (juce::Graphics&) override;
private:
    void timerCallback() override;
    Effect& effect;
    std::array<std::pair<float, float>, 200> history {};       // output peak and reduction, dB
    size_t at = 0;
    float shown = 0.0f;
};

std::unique_ptr<juce::AudioPluginInstance> createCompressor (const juce::PluginDescription&);
std::unique_ptr<juce::AudioPluginInstance> createEqualiser (const juce::PluginDescription&);
std::unique_ptr<juce::AudioPluginInstance> createMasteringEffect (const juce::PluginDescription&);
std::unique_ptr<juce::AudioPluginInstance> createBassRig (const juce::PluginDescription&);
std::unique_ptr<juce::AudioPluginInstance> createGuitarAmp (const juce::PluginDescription&);
std::unique_ptr<juce::AudioPluginInstance> createGuitarEffect (const juce::PluginDescription&);
/** Loads an impulse response into a "581 Cabinet". Message thread. */
juce::Result loadCabinet (juce::AudioProcessor&, const juce::File&);
std::unique_ptr<juce::AudioPluginInstance> createDualAmp (const juce::PluginDescription&);
} // namespace sf::effects
