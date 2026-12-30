#include "EffectBase.h"

namespace sf::effects
{
namespace
{
using Type = Matched::Type;
constexpr int numBands = 8;
enum { bandOn, bandType, bandHz, bandGain, bandQ, bandSlope, bandPlace, bandMove, bandThreshold, perBand };

std::vector<ParamSpec> proSpecs()
{
    // Parameter ids must outlive the specs that point at them.
    static const auto names = []
    {
        std::vector<std::array<std::string, 3>> n;       // id, name, group
        static const char* parts[perBand][2] = { { "on", "On" }, { "ty", "Type" }, { "hz", "Frequency" }, { "db", "Gain" }, { "q", "Q" }, { "sl", "Slope" }, { "ch", "Channel" }, { "dy", "Dynamic range" }, { "th", "Threshold" } };
        for (int b = 1; b <= numBands; ++b)
            for (auto& p : parts)
                n.push_back ({ "b" + std::to_string (b) + p[0], "Band " + std::to_string (b) + " " + p[1], "Band " + std::to_string (b) });
        return n;
    }();
    static constexpr float hz[numBands] = { 40, 100, 250, 600, 1500, 3500, 8000, 16000 };
    static constexpr float types[numBands] = { 3, 1, 0, 0, 0, 0, 2, 4 };

    std::vector<ParamSpec> s;
    for (int b = 0; b < numBands; ++b)
    {
        const auto add = [&] (int part, float low, float high, float value, float centre = 0.0f, const char* choices = nullptr)
        {
            const auto& n = names[(size_t) (b * perBand + part)];
            s.push_back ({ n[0].c_str(), n[1].c_str(), n[2].c_str(), low, high, value, centre, choices });
        };
        add (bandOn, 0, 1, 0, 0, "Off|On");
        add (bandType, 0, 5, types[b], 0, "Bell|Low shelf|High shelf|Low cut|High cut|Notch");
        add (bandHz, 20, 20000, hz[b], 800);
        add (bandGain, -24, 24, 0);
        add (bandQ, 0.1f, 18, 0.71f, 1.4f);
        add (bandSlope, 0, 2, 1, 0, "12 dB/oct|24 dB/oct|48 dB/oct");
        add (bandPlace, 0, 4, 0, 0, "Stereo|Left|Right|Mid|Side");
        add (bandMove, -18, 18, 0);
        add (bandThreshold, -60, 0, -30);
    }
    s.push_back ({ "out", "Output", "Out", -24, 24, 0 });
    return s;
}

/** Everything about one band, in plain units. */
struct Band
{
    bool on = false;
    Type type = Type::bell;
    float hz = 1000, db = 0, q = 0.71f, move = 0, threshold = -30;
    int slope = 1, place = 0;

    bool isCut() const noexcept { return type == Type::lowCut || type == Type::highCut; }
    bool isDynamic() const noexcept { return ! isCut() && type != Type::notch && std::abs (move) > 0.05f; }
    int stages() const noexcept { return isCut() ? 1 << slope : 1; }

    void design (std::array<Matched, 4>& f, double rate, float gain) const noexcept
    {
        // Steep cuts are Butterworth cascades, with Q raising the corner of the last stage.
        static constexpr double cascade[3][4] = { { 0.7071 }, { 0.5412, 1.3066 }, { 0.5098, 0.6013, 0.9000, 2.5629 } };
        for (int i = 0; i < stages(); ++i)
        {
            const double stageQ = isCut() ? cascade[slope][i] * (i + 1 == stages() ? q / 0.71 : 1.0) : q;
            f[(size_t) i].set (type, rate, hz, gain, stageQ);
        }
    }
    double magnitudeAt (double at, double rate, float gain) const
    {
        std::array<Matched, 4> f;
        design (f, rate, gain);
        double m = 1.0;
        for (int i = 0; i < stages(); ++i) m *= f[(size_t) i].magnitudeAt (at, rate);
        return m;
    }
};

//==============================================================================
class ProEq final : public Effect
{
public:
    explicit ProEq (const juce::PluginDescription& d) : Effect (d, proSpecs(), makePresets()) {}
    juce::AudioProcessorEditor* createEditor() override;

    static int param (int band, int part) { return band * perBand + part; }
    Band getBand (int i) const noexcept
    {
        const int p = i * perBand;
        Band b;
        b.on = get (p + bandOn) > 0.5f;
        b.type = (Type) juce::jlimit (0, 5, (int) get (p + bandType));
        b.hz = get (p + bandHz); b.db = get (p + bandGain); b.q = get (p + bandQ);
        b.slope = juce::jlimit (0, 2, (int) get (p + bandSlope));
        b.place = juce::jlimit (0, 4, (int) get (p + bandPlace));
        b.move = get (p + bandMove); b.threshold = get (p + bandThreshold);
        return b;
    }
    /** How far a dynamic band has moved, in dB. */
    float getMovement (int band) const noexcept { return movement[(size_t) band].load (std::memory_order_relaxed); }
    double sampleRate() const noexcept { return getSampleRate() > 0.0 ? getSampleRate() : 48000.0; }

    // The spectrum, collected only while a window is open. One reader at a time.
    static constexpr int spectrumSize = 4096;
    std::atomic<int> watchers { 0 };
    bool readSpectrum (float* dest)
    {
        if (fifo.getNumReady() == 0) return false;
        fifo.read (fifo.getNumReady()).forEach ([this] (int i) { recent[recentAt++ % spectrumSize] = tap[(size_t) i]; });
        for (size_t i = 0; i < spectrumSize; ++i) dest[i] = recent[(recentAt + i) % spectrumSize];
        return true;
    }

private:
    static std::vector<Preset> makePresets()
    {
        return { { "Flat", {} },
                 { "Metal rhythm guitar", { { "b1on", 1.0f }, { "b1hz", 85.0f }, { "b3on", 1.0f }, { "b3hz", 290.0f }, { "b3db", -2.5f }, { "b3q", 1.1f }, { "b6on", 1.0f }, { "b6hz", 4200.0f }, { "b6db", -1.0f }, { "b6q", 3.0f }, { "b6dy", -4.0f }, { "b6th", -34.0f }, { "b8on", 1.0f }, { "b8hz", 10500.0f } } },
                 { "Kick click and weight", { { "b1on", 1.0f }, { "b1hz", 32.0f }, { "b2on", 1.0f }, { "b2ty", 0.0f }, { "b2hz", 62.0f }, { "b2db", 4.0f }, { "b2q", 1.4f }, { "b4on", 1.0f }, { "b4hz", 420.0f }, { "b4db", -6.0f }, { "b4q", 1.0f }, { "b6on", 1.0f }, { "b6hz", 4500.0f }, { "b6db", 5.0f }, { "b6q", 1.2f } } },
                 { "Vocal, tamed", { { "b1on", 1.0f }, { "b1hz", 90.0f }, { "b3on", 1.0f }, { "b3hz", 280.0f }, { "b3dy", -5.0f }, { "b3th", -32.0f }, { "b6on", 1.0f }, { "b6hz", 3200.0f }, { "b6db", 2.0f }, { "b7on", 1.0f }, { "b7ty", 0.0f }, { "b7hz", 7200.0f }, { "b7q", 2.0f }, { "b7dy", -8.0f }, { "b7th", -38.0f } } },
                 { "Bass, tight low end", { { "b1on", 1.0f }, { "b1hz", 35.0f }, { "b2on", 1.0f }, { "b2ty", 0.0f }, { "b2hz", 90.0f }, { "b2q", 1.0f }, { "b2dy", -6.0f }, { "b2th", -24.0f }, { "b3on", 1.0f }, { "b3hz", 240.0f }, { "b3db", -3.0f }, { "b5on", 1.0f }, { "b5hz", 1400.0f }, { "b5db", 2.0f } } },
                 { "Mix: width above, mono below", { { "b1on", 1.0f }, { "b1hz", 110.0f }, { "b1ch", 4.0f }, { "b1sl", 0.0f }, { "b7on", 1.0f }, { "b7ch", 4.0f }, { "b7db", 2.0f } } } };
    }

    struct Running
    {
        std::array<Matched, 4> filters;
        Matched listener;                              // what a dynamic band hears
        Band now;                                      // gliding
        float envelope = 0.0f, moved = 0.0f, wet = 0.0f;
    };

    void update() noexcept override
    {
        for (int i = 0; i < numBands; ++i) wanted[(size_t) i] = getBand (i);
        level = toGain (get (numBands * perBand));
    }
    void reset() override
    {
        update();
        for (size_t i = 0; i < numBands; ++i)
        {
            auto& r = bands[i];
            for (auto& f : r.filters) f.reset();
            r.listener.reset();
            r.envelope = r.moved = 0.0f;
            r.now = wanted[i];
            r.wet = r.now.on ? 1.0f : 0.0f;
            redesign (r);
            movement[i].store (0.0f);
        }
        levelNow = level;
    }
    void redesign (Running& r) noexcept
    {
        r.now.design (r.filters, rate, r.now.db + r.moved);
        if (r.now.isDynamic())
        {
            // A band-pass is a low and a high cut at the same place
            const double w = 2.0 * pi * juce::jmin ((double) r.now.hz, rate * 0.45) / rate, q = juce::jlimit (0.4, 4.0, (double) r.now.q), alpha = std::sin (w) / (2 * q);
            r.listener.b0 = alpha / (1 + alpha); r.listener.b1 = 0; r.listener.b2 = -r.listener.b0;
            r.listener.a1 = -2 * std::cos (w) / (1 + alpha); r.listener.a2 = (1 - alpha) / (1 + alpha);
        }
    }

    void process (float* l, float* r, int n) noexcept override
    {
        constexpr int piece = 16;
        const float ease = 1.0f - std::exp (-(float) piece / (0.012f * (float) rate)), wetStep = 1.0f / (0.01f * (float) rate);
        const float rise = std::exp (-1.0f / (0.008f * (float) rate)), fall = std::exp (-1.0f / (0.12f * (float) rate));

        for (int done = 0; done < n;)
        {
            const int run = juce::jmin (piece, n - done);
            float* x = l + done;
            float* y = r + done;

            for (size_t b = 0; b < numBands; ++b)
            {
                auto& band = bands[b];
                const auto& to = wanted[b];
                if (! to.on && band.wet <= 0.0f)
                    continue;

                // A new kind of filter can't be glided to, so fade out of the old one and into it.
                const bool same = band.now.type == to.type && band.now.slope == to.slope && band.now.place == to.place;
                if (! same && band.wet <= 0.0f)
                {
                    for (auto& f : band.filters) f.reset();
                    band.listener.reset();
                    band.now = to;
                    redesign (band);
                }
                const float wetTo = to.on && same ? 1.0f : 0.0f;

                bool moving = false;
                const auto glide = [&] (float& v, float target, bool logarithmic)
                {
                    if (juce::exactlyEqual (v, target)) return;
                    v = logarithmic ? v * std::pow (target / v, ease) : v + (target - v) * ease;
                    if (std::abs (v - target) < 1.0e-4f * juce::jmax (1.0f, std::abs (target))) v = target;
                    moving = true;
                };
                if (same)
                {
                    glide (band.now.hz, to.hz, true);
                    glide (band.now.q, to.q, true);
                    glide (band.now.db, to.db, false);
                    glide (band.now.move, to.move, false);
                    band.now.threshold = to.threshold;
                }

                float a[piece], c[piece];                 // the pair of signals this band works on
                const int place = band.now.place;
                for (int i = 0; i < run; ++i)
                {
                    a[i] = place >= 3 ? 0.5f * (x[i] + y[i]) : x[i];
                    c[i] = place >= 3 ? 0.5f * (x[i] - y[i]) : y[i];
                }
                const bool first = place != 2 && place != 4, second = place == 0 || place == 2 || place == 4;

                if (band.now.isDynamic())
                {
                    for (int i = 0; i < run; ++i)
                    {
                        const float p = first ? (float) std::abs (band.listener.process (0, a[i])) : 0.0f, q = second ? (float) std::abs (band.listener.process (1, c[i])) : 0.0f;
                        const float peak = juce::jmax (p, q);
                        band.envelope = peak + (band.envelope - peak) * (peak > band.envelope ? rise : fall);
                    }
                    // Fully moved 12 dB above the threshold
                    const float moved = band.now.move * juce::jlimit (0.0f, 1.0f, (toDb (band.envelope) - band.now.threshold) / 12.0f);
                    if (std::abs (moved - band.moved) > 0.01f) { band.moved = moved; moving = true; }
                }
                else if (! juce::exactlyEqual (band.moved, 0.0f)) { band.moved = 0.0f; moving = true; }
                movement[b].store (band.moved, std::memory_order_relaxed);
                if (moving) redesign (band);

                const int stages = band.now.stages();
                for (int i = 0; i < run; ++i)
                {
                    double p = a[i], q = c[i];
                    for (int s = 0; s < stages; ++s)
                    {
                        if (first)  p = band.filters[(size_t) s].process (0, p);
                        if (second) q = band.filters[(size_t) s].process (1, q);
                    }
                    band.wet = wetTo > band.wet ? juce::jmin (wetTo, band.wet + wetStep) : juce::jmax (wetTo, band.wet - wetStep);
                    const float u = a[i] + ((float) p - a[i]) * band.wet, v = c[i] + ((float) q - c[i]) * band.wet;
                    x[i] = place >= 3 ? u + v : u;
                    y[i] = place >= 3 ? u - v : v;
                }
            }

            for (int i = 0; i < run; ++i)
            {
                levelNow += (level - levelNow) * wetStep;
                x[i] *= levelNow;
                y[i] *= levelNow;
            }
            done += run;
        }

        if (watchers.load (std::memory_order_relaxed) > 0)
        {
            int i = 0;
            fifo.write (juce::jmin (n, fifo.getFreeSpace())).forEach ([&] (int at) { tap[(size_t) at] = 0.5f * (l[i] + r[i]); ++i; });
        }
    }

    std::array<Running, numBands> bands;
    std::array<Band, numBands> wanted;
    std::array<std::atomic<float>, numBands> movement {};
    float level = 1.0f, levelNow = 1.0f;
    juce::AbstractFifo fifo { 16384 };
    std::vector<float> tap = std::vector<float> (16384), recent = std::vector<float> (spectrumSize);
    size_t recentAt = 0;
};

//==============================================================================
/** The graph is the control: double-click to add a band, drag it to move it, and use the wheel for its width. */
class ProEqEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit ProEqEditor (ProEq& e) : AudioProcessorEditor (e), eq (e)
    {
        ++eq.watchers;
        for (int i = 0; i < eq.getNumPrograms(); ++i)
            presets.addItem (eq.getProgramName (i), i + 1);
        presets.setTextWhenNothingSelected ("Presets");
        presets.onChange = [this] { if (presets.getSelectedId() > 0) { eq.setCurrentProgram (presets.getSelectedId() - 1); presets.setSelectedId (0, juce::dontSendNotification); } };
        addAndMakeVisible (presets);

        outputLink = std::make_unique<juce::SliderParameterAttachment> (*parameter (numBands * perBand), output);
        setUp (output, 0.0);
        output.setTooltip ("Output level");

        for (int b = 0; b < numBands; ++b)
        {
            auto& t = tabs[(size_t) b];
            t.setButtonText (juce::String (b + 1));
            t.setTooltip ("Choose band " + juce::String (b + 1) + ". Click again to switch it on or off.");
            t.onClick = [this, b] { if (selected == b) toggle (b); else select (b); };
            addAndMakeVisible (t);
        }
        for (auto* c : { &type, &slope, &place })
            addAndMakeVisible (*c);
        type.addItemList ({ "Bell", "Low shelf", "High shelf", "Low cut", "High cut", "Notch" }, 1);
        slope.addItemList ({ "12 dB/oct", "24 dB/oct", "48 dB/oct" }, 1);
        place.addItemList ({ "Stereo", "Left", "Right", "Mid", "Side" }, 1);
        static const char* labels[] = { "Freq", "Gain", "Q", "Dynamic", "Threshold" };
        for (size_t i = 0; i < knobs.size(); ++i)
        {
            setUp (knobs[i], 0.0);
            captions[i].setText (labels[i], juce::dontSendNotification);
            captions[i].setFont (juce::FontOptions (12.0f));
            captions[i].setJustificationType (juce::Justification::centred);
            addAndMakeVisible (captions[i]);
        }
        knobs[3].setTooltip ("How far this band moves when the sound in it gets loud. Down to tame, up to bring out.");
        select (0);
        for (int b = numBands; --b >= 0;)
            if (eq.getBand (b).on) select (b);
        setSize (760, 470);
        startTimerHz (30);
    }
    ~ProEqEditor() override { --eq.watchers; eq.editorBeingDeleted (this); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId));
        g.setColour (findColour (juce::Label::textColourId));
        g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
        g.drawText (eq.getName(), 14, 8, 200, 28, juce::Justification::centredLeft);

        const auto r = graph();
        g.setColour (juce::Colour (0xff101214));
        g.fillRoundedRectangle (r, 4.0f);
        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (r.toNearestInt());
        g.setFont (juce::FontOptions (10.5f));
        for (int db = -18; db <= 18; db += 6)
        {
            g.setColour (juce::Colours::white.withAlpha (db == 0 ? 0.28f : 0.08f));
            g.fillRect (r.getX(), yFor ((float) db), r.getWidth(), 1.0f);
            g.setColour (juce::Colours::white.withAlpha (0.45f));
            g.drawText ((db > 0 ? "+" : "") + juce::String (db), juce::Rectangle<float> (r.getX() + 4, yFor ((float) db) - 13, 30, 12), juce::Justification::left);
        }
        for (int hz : { 30, 50, 100, 200, 300, 500, 1000, 2000, 3000, 5000, 10000, 20000 })
        {
            const float x = xFor ((float) hz);
            g.setColour (juce::Colours::white.withAlpha (0.08f));
            g.fillRect (x, r.getY(), 1.0f, r.getHeight());
            g.setColour (juce::Colours::white.withAlpha (0.45f));
            g.drawText (hz >= 1000 ? juce::String (hz / 1000) + "k" : juce::String (hz), juce::Rectangle<float> (x + 3, r.getBottom() - 14, 30, 12), juce::Justification::left);
        }

        g.setColour (juce::Colours::white.withAlpha (0.13f));
        g.fillPath (spectrum);

        const double rate = eq.sampleRate();
        juce::Path total, still;
        for (float x = r.getX(); x <= r.getRight(); x += 2.0f)
        {
            const double hz = juce::jmin (rate * 0.49, (double) hzFor (x));
            double now = 1.0, set = 1.0;
            for (int b = 0; b < numBands; ++b)
                if (const auto band = eq.getBand (b); band.on)
                {
                    set *= band.magnitudeAt (hz, rate, band.db);
                    now *= band.magnitudeAt (hz, rate, band.db + eq.getMovement (b));
                }
            const auto add = [&] (juce::Path& p, double m)
            {
                const float y = juce::jlimit (r.getY() - 5, r.getBottom() + 5, yFor (toDb ((float) m)));
                x <= r.getX() ? p.startNewSubPath (x, y) : p.lineTo (x, y);
            };
            add (total, now);
            add (still, set);
        }
        g.setColour (juce::Colours::white.withAlpha (0.25f));
        g.strokePath (still, juce::PathStrokeType (1.0f));
        g.setColour (accent);
        g.strokePath (total, juce::PathStrokeType (2.2f));

        for (int b = 0; b < numBands; ++b)
        {
            const auto band = eq.getBand (b);
            if (! band.on && b != selected) continue;
            const auto dot = juce::Rectangle<float> (18, 18).withCentre (nodeFor (band));
            g.setColour (band.on ? tint (b) : juce::Colours::grey);
            g.fillEllipse (dot);
            if (b == selected)
            {
                g.setColour (juce::Colours::white);
                g.drawEllipse (dot.expanded (2), 1.6f);
            }
            g.setColour (juce::Colours::black);
            g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
            g.drawText (juce::String (b + 1), dot, juce::Justification::centred);
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        auto top = r.removeFromTop (28);
        output.setBounds (top.removeFromRight (34).withSizeKeepingCentre (34, 34));
        top.removeFromRight (8);
        presets.setBounds (top.removeFromRight (190).withSizeKeepingCentre (190, 24));
        auto controls = r.removeFromBottom (118);
        auto row = controls.removeFromTop (26);
        for (auto& t : tabs) { t.setBounds (row.removeFromLeft (32)); row.removeFromLeft (3); }
        row.removeFromLeft (12);
        type.setBounds (row.removeFromLeft (120)); row.removeFromLeft (6);
        slope.setBounds (row.removeFromLeft (110)); row.removeFromLeft (6);
        place.setBounds (row.removeFromLeft (100));
        controls.removeFromTop (8);
        const int w = controls.getWidth() / (int) knobs.size();
        for (size_t i = 0; i < knobs.size(); ++i)
        {
            auto cell = controls.removeFromLeft (w);
            captions[i].setBounds (cell.removeFromBottom (18));
            knobs[i].setBounds (cell.withSizeKeepingCentre (62, 62));
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragging = nodeAt (e.position);
        if (dragging < 0) return;
        select (dragging);
        if (e.mods.isPopupMenu()) { toggle (dragging); dragging = -1; return; }
        for (int part : { bandHz, bandGain }) parameter (ProEq::param (dragging, part))->beginChangeGesture();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragging < 0) return;
        const auto r = graph();
        eq.moveTo (ProEq::param (dragging, bandHz), juce::jlimit (20.0f, 20000.0f, hzFor (e.position.x)));
        const auto band = eq.getBand (dragging);
        if (! band.isCut() && band.type != Type::notch)
            eq.moveTo (ProEq::param (dragging, bandGain), juce::jlimit (-24.0f, 24.0f, (r.getCentreY() - e.position.y) / (r.getHeight() * 0.5f) * span));
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragging >= 0)
            for (int part : { bandHz, bandGain }) parameter (ProEq::param (dragging, part))->endChangeGesture();
        dragging = -1;
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (! graph().contains (e.position)) return;
        if (const int hit = nodeAt (e.position); hit >= 0)
            return eq.moveTo (ProEq::param (hit, bandGain), 0.0f);
        for (int b = 0; b < numBands; ++b)
            if (! eq.getBand (b).on)
            {
                const float hz = juce::jlimit (20.0f, 20000.0f, hzFor (e.position.x));
                eq.moveTo (ProEq::param (b, bandType), hz < 45.0f ? 3.0f : hz > 14000.0f ? 4.0f : 0.0f);
                eq.moveTo (ProEq::param (b, bandHz), hz);
                eq.moveTo (ProEq::param (b, bandGain), juce::jlimit (-24.0f, 24.0f, (graph().getCentreY() - e.position.y) / (graph().getHeight() * 0.5f) * span));
                eq.moveTo (ProEq::param (b, bandQ), hz < 45.0f || hz > 14000.0f ? 0.71f : 1.0f);
                eq.moveTo (ProEq::param (b, bandMove), 0.0f);
                eq.moveTo (ProEq::param (b, bandPlace), 0.0f);
                eq.moveTo (ProEq::param (b, bandOn), 1.0f);
                return select (b);
            }
    }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        const int b = nodeAt (e.position) >= 0 ? nodeAt (e.position) : selected;
        if (graph().contains (e.position))
            eq.moveTo (ProEq::param (b, bandQ), juce::jlimit (0.1f, 18.0f, eq.getBand (b).q * std::pow (2.0f, w.deltaY * 1.5f)));
    }

private:
    static constexpr float span = 24.0f;
    const juce::Colour accent { 0xff2f93ea };
    static juce::Colour tint (int b) { return juce::Colour::fromHSV ((float) b / (float) numBands, 0.55f, 0.95f, 1.0f); }
    juce::RangedAudioParameter* parameter (int i) const { return static_cast<juce::RangedAudioParameter*> (eq.getParameters()[i]); }
    juce::Rectangle<float> graph() const { return getLocalBounds().reduced (12).withTrimmedTop (36).withTrimmedBottom (128).toFloat(); }
    float yFor (float db) const { const auto r = graph(); return r.getCentreY() - db / span * r.getHeight() * 0.5f; }
    float xFor (float hz) const { const auto r = graph(); return r.getX() + r.getWidth() * std::log (hz / 20.0f) / std::log (1100.0f); }
    float hzFor (float x) const { const auto r = graph(); return 20.0f * std::pow (1100.0f, (x - r.getX()) / r.getWidth()); }
    juce::Point<float> nodeFor (const Band& b) const { return { xFor (b.hz), yFor (b.isCut() || b.type == Type::notch ? 0.0f : b.db) }; }
    int nodeAt (juce::Point<float> p) const
    {
        for (int b = numBands; --b >= 0;)
            if (const auto band = eq.getBand (b); (band.on || b == selected) && nodeFor (band).getDistanceFrom (p) < 12.0f) return b;
        return -1;
    }

    void setUp (juce::Slider& s, double reset)
    {
        s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
        s.setPopupDisplayEnabled (true, true, this);
        s.setDoubleClickReturnValue (true, reset);
        addAndMakeVisible (s);
    }
    void toggle (int b) { eq.moveTo (ProEq::param (b, bandOn), eq.getBand (b).on ? 0.0f : 1.0f); }
    void select (int b)
    {
        selected = b;
        static constexpr int parts[] = { bandHz, bandGain, bandQ, bandMove, bandThreshold };
        for (size_t i = 0; i < knobs.size(); ++i)
        {
            links[i].reset();
            links[i] = std::make_unique<juce::SliderParameterAttachment> (*parameter (ProEq::param (b, parts[i])), knobs[i]);
            knobs[i].setNumDecimalPlacesToDisplay (parts[i] == bandHz ? 0 : parts[i] == bandQ ? 2 : 1);
        }
        for (auto& c : choices) c.reset();
        choices[0] = std::make_unique<juce::ComboBoxParameterAttachment> (*parameter (ProEq::param (b, bandType)), type);
        choices[1] = std::make_unique<juce::ComboBoxParameterAttachment> (*parameter (ProEq::param (b, bandSlope)), slope);
        choices[2] = std::make_unique<juce::ComboBoxParameterAttachment> (*parameter (ProEq::param (b, bandPlace)), place);
        repaint();
    }

    void timerCallback() override
    {
        const auto now = eq.getBand (selected);
        slope.setEnabled (now.isCut());
        knobs[1].setEnabled (! now.isCut() && now.type != Type::notch);
        knobs[3].setEnabled (knobs[1].isEnabled());
        knobs[4].setEnabled (knobs[1].isEnabled());
        for (int b = 0; b < numBands; ++b)
        {
            auto& t = tabs[(size_t) b];
            t.setColour (juce::TextButton::buttonColourId, eq.getBand (b).on ? tint (b).withMultipliedBrightness (b == selected ? 0.75f : 0.45f) : findColour (juce::TextButton::buttonColourId).brighter (b == selected ? 0.25f : 0.0f));
        }

        if (eq.readSpectrum (work.data()))
        {
            window.multiplyWithWindowingTable (work.data(), ProEq::spectrumSize);
            std::fill (work.begin() + ProEq::spectrumSize, work.end(), 0.0f);
            fft.performFrequencyOnlyForwardTransform (work.data());
            const auto r = graph();
            spectrum.clear();
            spectrum.startNewSubPath (r.getX(), r.getBottom());
            const float binWidth = (float) eq.sampleRate() / (float) ProEq::spectrumSize;
            size_t point = 0;
            for (float x = r.getX(); x <= r.getRight() && point < smoothed.size(); x += 3.0f, ++point)
            {
                const float low = hzFor (x) / binWidth, high = juce::jmax (low + 1.0f, hzFor (x + 3.0f) / binWidth);
                float most = 0.0f;
                for (int i = (int) low; i < (int) high && i < ProEq::spectrumSize / 2; ++i) most = juce::jmax (most, work[(size_t) i]);
                // 4.5 dB per octave of tilt, so a balanced mix looks level
                const float db = toDb (most * 4.0f / (float) ProEq::spectrumSize) + 4.5f * std::log2 (hzFor (x) / 1000.0f);
                smoothed[point] = juce::jmax (db, smoothed[point] - 1.6f);
                spectrum.lineTo (x, r.getBottom() - r.getHeight() * juce::jlimit (0.0f, 1.0f, (smoothed[point] + 84.0f) / 84.0f));
            }
            spectrum.lineTo (r.getRight(), r.getBottom());
            spectrum.closeSubPath();
        }
        repaint();
    }

    ProEq& eq;
    int selected = 0, dragging = -1;
    juce::ComboBox presets, type, slope, place;
    juce::Slider output;
    std::array<juce::Slider, 5> knobs;
    std::array<juce::Label, 5> captions;
    std::array<juce::TextButton, numBands> tabs;
    std::array<std::unique_ptr<juce::SliderParameterAttachment>, 5> links;
    std::array<std::unique_ptr<juce::ComboBoxParameterAttachment>, 3> choices;
    std::unique_ptr<juce::SliderParameterAttachment> outputLink;
    juce::dsp::FFT fft { 12 };
    juce::dsp::WindowingFunction<float> window { (size_t) ProEq::spectrumSize, juce::dsp::WindowingFunction<float>::hann, false };
    std::vector<float> work = std::vector<float> (2 * ProEq::spectrumSize), smoothed = std::vector<float> (400, -120.0f);
    juce::Path spectrum;
};
juce::AudioProcessorEditor* ProEq::createEditor() { return new ProEqEditor (*this); }

//==============================================================================
/** Broad, musical curves with a valve stage after them. Boosting and cutting the lows together leaves the bottom full
    and clears the mud just above it. */
class TubeEq final : public Effect
{
public:
    explicit TubeEq (const juce::PluginDescription& d)
        : Effect (d, { { "lf", "Freq", "Low", 0, 3, 2, 0, "20 Hz|30 Hz|60 Hz|100 Hz" }, { "lb", "Boost", "Low", 0, 10, 0 }, { "lc", "Cut", "Low", 0, 10, 0 },
                       { "hf", "Freq", "High boost", 0, 6, 4, 0, "3 kHz|4 kHz|5 kHz|8 kHz|10 kHz|12 kHz|16 kHz" }, { "hb", "Boost", "High boost", 0, 10, 0 }, { "bw", "Width", "High boost", 0, 10, 5 },
                       { "cf", "Freq", "High cut", 0, 2, 1, 0, "5 kHz|10 kHz|20 kHz" }, { "hc", "Cut", "High cut", 0, 10, 0 },
                       { "drv", "Valves", "Out", 0, 10, 2 }, { "out", "Output", "Out", -12, 12, 0 } },
                  { { "Warm and open", { { "lb", 3.0f }, { "lc", 2.0f }, { "hb", 3.0f }, { "bw", 7.0f }, { "hf", 5.0f } } },
                    { "Huge kick", { { "lb", 6.0f }, { "lc", 5.0f }, { "hf", 1.0f }, { "hb", 4.0f }, { "drv", 4.0f } } },
                    { "Bass guitar", { { "lb", 4.0f }, { "lc", 3.0f }, { "lf", 3.0f }, { "hf", 0.0f }, { "hb", 2.5f }, { "drv", 4.0f } } },
                    { "Vocal air", { { "hf", 6.0f }, { "hb", 5.0f }, { "bw", 9.0f }, { "drv", 1.5f } } },
                    { "Dark guitar", { { "cf", 0.0f }, { "hc", 3.0f }, { "lb", 2.0f }, { "drv", 5.0f } } } }) {}

private:
    void prepareToPlay (double r, int n) override
    {
        over.prepare (2, 1024);
        setLatencySamples (over.getLatency());
        BuiltIn::prepareToPlay (r, n);
    }
    std::array<float, 10> read() const noexcept { std::array<float, 10> v; for (size_t i = 0; i < v.size(); ++i) v[i] = get ((int) i); return v; }
    void design() noexcept
    {
        static constexpr double lows[] = { 20, 30, 60, 100 }, highs[] = { 3000, 4000, 5000, 8000, 10000, 12000, 16000 }, cuts[] = { 5000, 10000, 20000 };
        const double lf = lows[juce::jlimit (0, 3, (int) now[0])];
        filters[0].set (Type::lowShelf, rate, lf * 2.0, now[1] * 1.35, 0.6);
        filters[1].set (Type::lowShelf, rate, lf * 5.5, now[2] * -1.6, 0.5);      // sits higher, so the two don't cancel
        filters[2].set (Type::bell, rate, highs[juce::jlimit (0, 6, (int) now[3])], now[4] * 1.7, 2.2 - 0.18 * now[5]);
        filters[3].set (Type::highShelf, rate, cuts[juce::jlimit (0, 2, (int) now[6])], now[7] * -1.6, 0.6);
    }
    void update() noexcept override { target = read(); }
    void reset() override
    {
        over.reset();
        for (auto& f : filters) f.reset();
        now = target = read();
        design();
        blocker[0] = blocker[1] = {};
    }
    void process (float* l, float* r, int n) noexcept override
    {
        for (int done = 0; done < n;)
        {
            const int run = juce::jmin (32, n - done);
            const float ease = 1.0f - std::exp (-(float) run / (0.015f * (float) rate));
            bool moving = false;
            for (size_t i = 0; i < now.size(); ++i)
                if (! juce::exactlyEqual (now[i], target[i]))
                {
                    const bool stepped = i == 0 || i == 3 || i == 6;
                    now[i] = stepped || std::abs (target[i] - now[i]) < 1.0e-3f ? target[i] : now[i] + (target[i] - now[i]) * ease;
                    moving = true;
                }
            if (moving) design();
            for (int i = done; i < done + run; ++i)
            {
                double a = l[i], b = r[i];
                for (auto& f : filters) { a = f.process (0, a); b = f.process (1, b); }
                l[i] = (float) a;
                r[i] = (float) b;
            }
            done += run;
        }

        const float drive = 0.08f + 0.075f * now[8], bias = 0.12f * juce::jmin (1.0f, now[8] * 0.2f), rest = softClip (bias);
        const float slope = 1.0f / ((softClip (bias + 0.01f) - softClip (bias - 0.01f)) * 50.0f * drive);        // unity for quiet signals
        over.process (l, r, n, [&] (float* a, float* b, int frames) noexcept
        {
            for (int i = 0; i < frames; ++i)
            {
                a[i] = (softClip (a[i] * drive + bias) - rest) * slope;
                b[i] = (softClip (b[i] * drive + bias) - rest) * slope;
            }
        });

        const float level = toGain (now[9]), k = 1.0f - (float) (2.0 * pi * 4.0 / rate);
        float* channels[] = { l, r };
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < n; ++i)
            {
                auto& s = blocker[c];
                const float x = channels[c][i], y = x - s.first + k * s.second;      // the bias leaves an offset behind
                s = { x, y };
                channels[c][i] = y * level;
            }
    }
    Oversampler over;
    std::array<Matched, 4> filters;
    std::array<float, 10> now {}, target {};
    std::pair<float, float> blocker[2];
};
} // namespace

std::unique_ptr<juce::AudioPluginInstance> createEqualiser (const juce::PluginDescription& d)
{
    if (d.fileOrIdentifier == "581:proeq")  return std::make_unique<ProEq> (d);
    if (d.fileOrIdentifier == "581:tubeeq") return std::make_unique<TubeEq> (d);
    return {};
}
} // namespace sf::effects
