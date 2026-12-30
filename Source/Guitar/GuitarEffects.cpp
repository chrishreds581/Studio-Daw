#include "../Mixer/EffectBase.h"

namespace sf::effects
{
namespace
{
using Type = Matched::Type;

/** Tempo in beats per minute, as the song has it now. */
double currentTempo (juce::AudioPlayHead* head, double last)
{
    if (head != nullptr)
        if (const auto p = head->getPosition())
            if (const auto bpm = p->getBpm())
                return juce::jmax (20.0, *bpm);
    return last;
}

/** Chorus, flanger, phaser, tremolo and vibrato. */
class Modulation final : public Effect
{
public:
    explicit Modulation (const juce::PluginDescription& d)
        : Effect (d, { { "typ", "Effect", "Effect", 0, 4, 0, 0, "Chorus|Flanger|Phaser|Tremolo|Vibrato" }, { "syn", "Speed", "Speed", 0, 6, 0, 0, "Free|1/1|1/2|1/4|1/8|1/8 T|1/16" },
                       { "rat", "Free Hz", "Speed", 0.05f, 12, 0.8f, 1.5f }, { "dep", "Depth %", "Sound", 0, 100, 50 }, { "fbk", "Feedback %", "Sound", -90, 90, 0 },
                       { "wid", "Width %", "Out", 0, 100, 60 }, { "mix", "Mix %", "Out", 0, 100, 50 } },
                  { { "Lush chorus", { { "rat", 0.6f }, { "dep", 55.0f }, { "wid", 100.0f } } },
                    { "Slow flanger", { { "typ", 1.0f }, { "rat", 0.15f }, { "dep", 75.0f }, { "fbk", 55.0f } } },
                    { "Swirling phaser", { { "typ", 2.0f }, { "rat", 0.4f }, { "dep", 80.0f }, { "fbk", 40.0f } } },
                    { "Tremolo in eighths", { { "typ", 3.0f }, { "syn", 4.0f }, { "dep", 70.0f }, { "wid", 0.0f }, { "mix", 100.0f } } },
                    { "Chopper", { { "typ", 3.0f }, { "syn", 6.0f }, { "dep", 100.0f }, { "fbk", 90.0f }, { "wid", 0.0f }, { "mix", 100.0f } } },
                    { "Vibrato", { { "typ", 4.0f }, { "rat", 4.5f }, { "dep", 30.0f }, { "wid", 0.0f }, { "mix", 100.0f } } } }) {}

private:
    void prepareToPlay (double r, int n) override
    {
        for (auto& x : ring) x.assign ((size_t) juce::nextPowerOfTwo ((int) (r * 0.06)), 0.0f);
        BuiltIn::prepareToPlay (r, n);
    }
    void reset() override
    {
        for (auto& x : ring) std::fill (x.begin(), x.end(), 0.0f);
        for (auto& c : pass) c.fill (0.0f);
        last[0] = last[1] = 0.0f;
        phase = 0.0;
        fade = 1.0f;
        type = (int) get (0);
        depthNow = get (3) * 0.01f; feedbackNow = get (4) * 0.01f; widthNow = get (5) * 0.01f; mixNow = get (6) * 0.01f;
        update();
    }
    void update() noexcept override
    {
        static constexpr double quarters[] = { 0, 4, 2, 1, 0.5, 1.0 / 3.0, 0.25 };
        tempo = currentTempo (getPlayHead(), tempo);
        const int sync = juce::jlimit (0, 6, (int) get (1));
        speed = sync == 0 ? (double) get (2) : tempo / (60.0 * quarters[sync]);
        if (const int now = juce::jlimit (0, 4, (int) get (0)); now != type) { type = now; fade = 0.0f; }
        if (sync > 0)                                        // lock the wave to the song, so it is the same every time it plays
            if (auto* head = getPlayHead())
                if (const auto p = head->getPosition(); p && p->getIsPlaying())
                    if (const auto ppq = p->getPpqPosition())
                        phase = *ppq / quarters[sync] - std::floor (*ppq / quarters[sync]);
    }
    float read (int c, float delay) const noexcept
    {
        const auto& d = ring[c];
        const auto mask = d.size() - 1, whole = (size_t) delay;
        const float t = delay - (float) whole;
        const float a = d[(at - whole + 1) & mask], b = d[(at - whole) & mask], e = d[(at - whole - 1) & mask], f = d[(at - whole - 2) & mask];
        const float m0 = 0.5f * (e - a), m1 = 0.5f * (f - b);                                  // a smooth curve through four points
        return ((2.0f * (b - e) + m0 + m1) * t + (3.0f * (e - b) - 2.0f * m0 - m1)) * t * t + m0 * t + b;
    }
    void process (float* l, float* r, int n) noexcept override
    {
        const float ease = 1.0f / (0.02f * (float) rate), wake = 1.0f / (0.012f * (float) rate), ms = (float) rate * 0.001f;
        const float depth = get (3) * 0.01f, feedback = get (4) * 0.01f, width = get (5) * 0.01f, mix = get (6) * 0.01f;
        const double step = speed / rate;
        float* channels[] = { l, r };
        const auto wave = [] (double p) { return (float) std::sin (2.0 * pi * p); };
        for (int i = 0; i < n; ++i, ++at)
        {
            depthNow += (depth - depthNow) * ease;
            feedbackNow += (feedback - feedbackNow) * ease;
            widthNow += (width - widthNow) * ease;
            mixNow += (mix - mixNow) * ease;
            fade = juce::jmin (1.0f, fade + wake);
            for (int c = 0; c < 2; ++c)
            {
                const double p = phase + (c == 1 ? 0.25 * widthNow : 0.0);
                const float x = channels[c][i];
                float wet = x, dry = 1.0f - mixNow, level = mixNow;
                switch (type)
                {
                    case 0:                                  // two voices a third of a turn apart
                        ring[c][at & (ring[c].size() - 1)] = x;
                        wet = 0.7f * (read (c, ms * (11.0f + 5.0f * depthNow * wave (p))) + read (c, ms * (17.0f + 6.0f * depthNow * wave (p + 0.37))));
                        dry = 1.0f - 0.5f * mixNow;
                        break;
                    case 1:
                        wet = read (c, juce::jmax (2.0f, ms * (0.4f + 5.0f * depthNow * (0.5f + 0.5f * wave (p)))));
                        ring[c][at & (ring[c].size() - 1)] = x + wet * feedbackNow;
                        dry = 1.0f - 0.5f * mixNow;
                        break;
                    case 2:
                    {
                        // Six all-pass stages swept over about four octaves
                        const float hz = 280.0f * std::exp2 (4.0f * depthNow * (0.5f + 0.5f * wave (p)));
                        const float k = std::tan ((float) pi * juce::jmin (0.45f, hz / (float) rate)), g = (k - 1.0f) / (k + 1.0f);
                        wet = x + last[c] * feedbackNow;
                        for (auto& z : pass[c]) { const float y = g * wet + z; z = wet - g * y; wet = y; }
                        last[c] = wet;
                        dry = 1.0f - 0.5f * mixNow;
                        level = 0.5f * mixNow;
                        break;
                    }
                    case 3:                                  // Feedback squares the wave off, for a chopped sound
                    {
                        const float hard = 1.0f + 12.0f * std::abs (feedbackNow), s = juce::jlimit (-1.0f, 1.0f, wave (p + 0.25) * hard);
                        wet = x * (1.0f - depthNow * (0.5f - 0.5f * s));
                        break;
                    }
                    default:
                        ring[c][at & (ring[c].size() - 1)] = x;
                        wet = read (c, ms * (5.0f + 4.0f * depthNow * wave (p)));
                        break;
                }
                channels[c][i] = (x * dry + wet * level) * fade;
            }
            phase += step;
            if (phase >= 1.0) phase -= 1.0;
        }
    }

    std::vector<float> ring[2];
    std::array<float, 6> pass[2] {};
    float last[2] {};
    size_t at = 0;
    double phase = 0.0, speed = 1.0, tempo = 120.0;
    float depthNow = 0.5f, feedbackNow = 0, widthNow = 0.5f, mixNow = 0.5f, fade = 1.0f;
    int type = 0;
};

//==============================================================================
/** A resonant peak that moves with a pedal, which can be automated, or with how hard you play. */
class Wah final : public Effect
{
public:
    explicit Wah (const juce::PluginDescription& d)
        : Effect (d, { { "mod", "Moves with", "Wah", 0, 1, 1, 0, "Pedal|Playing" }, { "pos", "Pedal", "Wah", 0, 100, 40 }, { "sen", "Sensitivity", "Playing", 0, 40, 20 }, { "spd", "Falls in ms", "Playing", 20, 800, 180, 180 },
                       { "bot", "Heel Hz", "Range", 200, 800, 380, 400 }, { "top", "Toe Hz", "Range", 1000, 4000, 2100, 2000 }, { "q", "Peak", "Range", 1, 10, 4 }, { "mix", "Mix %", "Out", 0, 100, 100 } },
                  { { "Funk touch", {} },
                    { "Pedal", { { "mod", 0.0f } } },
                    { "Lead, half open", { { "mod", 0.0f }, { "pos", 55.0f }, { "q", 3.0f }, { "mix", 80.0f } } },
                    { "Slow quack", { { "sen", 26.0f }, { "spd", 420.0f }, { "q", 6.0f } } } }) {}

private:
    void update() noexcept override {}
    void reset() override { for (auto& z : state) z[0] = z[1] = 0.0f; follower = 0.0f; place = get (1) * 0.01f; mixNow = get (7) * 0.01f; }
    void process (float* l, float* r, int n) noexcept override
    {
        const bool plays = get (0) > 0.5f;
        const float pedal = get (1) * 0.01f, gain = toGain (get (2)), falls = std::exp (-1.0f / (0.001f * get (3) * (float) rate)), rises = 1.0f - std::exp (-1.0f / (0.004f * (float) rate));
        const float low = get (4), octaves = std::log2 (get (5) / get (4)), damping = 1.0f / get (6), ease = 1.0f - std::exp (-1.0f / (0.008f * (float) rate)), mix = get (7) * 0.01f;
        float* channels[] = { l, r };
        for (int i = 0; i < n; ++i)
        {
            const float loud = juce::jmax (std::abs (l[i]), std::abs (r[i])) * gain * 0.35f;
            follower = loud > follower ? follower + (loud - follower) * rises : follower * falls;
            place += ((plays ? juce::jmin (1.0f, follower) : pedal) - place) * ease;
            mixNow += (mix - mixNow) * ease;
            // A state-variable filter solved without a delay in the loop, so it can be swept as fast as you like.
            const float g = std::tan ((float) pi * juce::jmin (0.45f, low * std::exp2 (octaves * place) / (float) rate)), a1 = 1.0f / (1.0f + g * (g + damping)), a2 = g * a1, a3 = g * a2;
            for (int c = 0; c < 2; ++c)
            {
                auto& z = state[c];
                const float x = channels[c][i], v3 = x - z[1], band = a1 * z[0] + a2 * v3, down = z[1] + a2 * z[0] + a3 * v3;
                z[0] = 2.0f * band - z[0];
                z[1] = 2.0f * down - z[1];
                const float wet = 1.6f * band + 0.35f * down;
                channels[c][i] = x + (wet - x) * mixNow;
            }
        }
    }
    float state[2][2] {}, follower = 0.0f, place = 0.0f, mixNow = 1.0f;
};

//==============================================================================
/** Plays a guitar through any speaker cabinet somebody has measured: load an impulse response from a WAV or AIFF file.
    It is kept inside the session, so nothing goes missing when the session moves to another computer. */
class Cabinet final : public Effect
{
public:
    explicit Cabinet (const juce::PluginDescription& d)
        : Effect (d, { { "lc", "Low cut", "Shape", 20, 400, 20, 90 }, { "hc", "High cut", "Shape", 2000, 20000, 20000, 8000 }, { "lev", "Level", "Out", -24, 24, 0 }, { "mix", "Mix %", "Out", 0, 100, 100 } },
                  { { "As measured", {} }, { "Trimmed for a mix", { { "lc", 80.0f }, { "hc", 8500.0f } } } }) {}

    static constexpr double longest = 0.5;                   // seconds

    juce::Result load (const juce::File& file)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr || reader->lengthInSamples < 8 || reader->sampleRate <= 0.0)
            return juce::Result::fail (file.getFileName() + " isn't an audio file 581 can read.");
        juce::AudioBuffer<float> b (juce::jlimit (1, 2, (int) reader->numChannels), (int) juce::jmin (reader->lengthInSamples, (juce::int64) (reader->sampleRate * 10.0)));
        reader->read (&b, 0, b.getNumSamples(), 0, true, true);

        // Leave out the silence before the sound arrives, and anything after half a second.
        const float top = b.getMagnitude (0, b.getNumSamples());
        if (! std::isfinite (top) || top < 1.0e-6f)
            return juce::Result::fail (file.getFileName() + " is silent.");
        int start = 0;
        while (b.getMagnitude (start, 1) < top * 0.003f) ++start;
        start = juce::jmax (0, start - 4);
        const int length = juce::jmin (b.getNumSamples() - start, (int) (reader->sampleRate * longest));
        if (b.getNumSamples() > start + length && (double) b.getNumSamples() / reader->sampleRate > 5.0)
            return juce::Result::fail (file.getFileName() + " is " + juce::String ((double) reader->lengthInSamples / reader->sampleRate, 1) + " seconds long. That looks like a recording, not an impulse response.");
        juce::AudioBuffer<float> trimmed (b.getNumChannels(), length);
        for (int c = 0; c < b.getNumChannels(); ++c) trimmed.copyFrom (c, 0, b, c, start, length);
        const int tail = juce::jmin (length / 4, (int) (reader->sampleRate * 0.01));
        trimmed.applyGainRamp (length - tail, tail, 1.0f, 0.0f);
        use (std::move (trimmed), reader->sampleRate, file.getFileNameWithoutExtension());
        updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
        return juce::Result::ok();
    }
    const juce::String& getResponseName() const noexcept          { return title; }
    const juce::AudioBuffer<float>& getResponse() const noexcept  { return response; }
    double getTailLengthSeconds() const override                  { return response.getNumSamples() > 0 ? response.getNumSamples() / responseRate : 0.0; }
    std::unique_ptr<juce::Component> createDisplay() override;

private:
    void use (juce::AudioBuffer<float> b, double r, const juce::String& name)
    {
        // Every cabinet ends up about as loud: level the middle of the range, where a guitar lives.
        double sum = 0.0;
        int count = 0;
        for (double hz = 150.0; hz < 4000.0; hz *= 1.06, ++count)
        {
            double re = 0, im = 0;
            for (int i = 0; i < b.getNumSamples(); ++i) { const double a = 2.0 * pi * hz * i / r; re += b.getSample (0, i) * std::cos (a); im += b.getSample (0, i) * std::sin (a); }
            sum += 10.0 * std::log10 (juce::jmax (1.0e-12, re * re + im * im));
        }
        b.applyGain ((float) std::pow (10.0, -sum / count / 20.0));
        response = b;
        responseRate = r;
        title = name;
        engine.loadImpulseResponse (std::move (b), r, response.getNumChannels() > 1 ? juce::dsp::Convolution::Stereo::yes : juce::dsp::Convolution::Stereo::no,
                                    juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::no);
        loaded.store (true);
    }
    void saveExtra (juce::XmlElement& xml) override
    {
        if (response.getNumSamples() == 0) return;
        juce::MemoryOutputStream m;
        for (int c = 0; c < response.getNumChannels(); ++c)
            for (int i = 0; i < response.getNumSamples(); ++i) m.writeFloat (response.getSample (c, i));
        auto* e = xml.createNewChildElement ("RESPONSE");
        e->setAttribute ("name", title);
        e->setAttribute ("rate", responseRate);
        e->setAttribute ("channels", response.getNumChannels());
        e->addTextElement (juce::Base64::toBase64 (m.getData(), m.getDataSize()));
    }
    void loadExtra (const juce::XmlElement& xml) override
    {
        const auto* e = xml.getChildByName ("RESPONSE");
        if (e == nullptr) return;
        juce::MemoryOutputStream m;
        const int channels = juce::jlimit (1, 2, e->getIntAttribute ("channels", 1));
        const double r = e->getDoubleAttribute ("rate");
        if (! juce::Base64::convertFromBase64 (m, e->getAllSubText()) || r < 8000.0 || r > 400000.0) return;
        const int length = (int) (m.getDataSize() / sizeof (float)) / channels;
        if (length < 8 || length > (int) (r * longest) + 1) return;
        juce::MemoryInputStream in (m.getData(), m.getDataSize(), false);
        juce::AudioBuffer<float> b (channels, length);
        for (int c = 0; c < channels; ++c)
            for (int i = 0; i < length; ++i)
            {
                const float v = in.readFloat();
                if (! std::isfinite (v)) return;
                b.setSample (c, i, v);
            }
        if (b.getMagnitude (0, length) < 1.0e-9f) return;
        use (std::move (b), r, e->getStringAttribute ("name"));
    }

    void prepareToPlay (double r, int n) override
    {
        engine.prepare ({ r, 1024, 2 });                     // anything loaded so far is ready when this returns
        for (auto& c : dry) c.assign (1024, 0.0f);
        BuiltIn::prepareToPlay (r, n);
    }
    void update() noexcept override {}
    void reset() override
    {
        engine.reset();
        for (auto& f : filters) f.reset();
        low = get (0); high = get (1); level = toGain (get (2)); mix = get (3) * 0.01f;
        design();
    }
    void design() noexcept
    {
        low > 20.5f ? filters[0].set (Type::lowCut, rate, low, 0, 0.7071) : filters[0].setFlat();
        high < 19900.0f ? filters[1].set (Type::highCut, rate, high, 0, 0.7071) : filters[1].setFlat();
    }
    void process (float* l, float* r, int n) noexcept override
    {
        const float ease = 1.0f - std::exp (-(float) n / (0.02f * (float) rate));
        bool moved = false;
        for (auto [now, target] : { std::pair (&low, get (0)), std::pair (&high, get (1)) })
            if (! juce::exactlyEqual (*now, target)) { *now = std::abs (target - *now) < 0.5f ? target : *now + (target - *now) * ease; moved = true; }
        if (moved) design();
        std::copy (l, l + n, dry[0].begin());
        std::copy (r, r + n, dry[1].begin());
        float* channels[] = { l, r };
        if (loaded.load (std::memory_order_relaxed))
        {
            juce::dsp::AudioBlock<float> block (channels, 2, (size_t) n);
            engine.process (juce::dsp::ProcessContextReplacing<float> (block));
        }
        const float level0 = level, mix0 = mix;
        level += (toGain (get (2)) - level) * ease;
        mix += (get (3) * 0.01f - mix) * ease;
        for (int i = 0; i < n; ++i)
        {
            const float along = (float) (i + 1) / (float) n, g = level0 + (level - level0) * along, m = mix0 + (mix - mix0) * along;
            for (int c = 0; c < 2; ++c)
            {
                const float wet = (float) filters[1].process (c, filters[0].process (c, channels[c][i]));
                channels[c][i] = (dry[c][(size_t) i] + (wet - dry[c][(size_t) i]) * m) * g;
            }
        }
    }

    juce::dsp::Convolution engine { juce::dsp::Convolution::Latency { 0 } };
    std::atomic<bool> loaded { false };
    juce::AudioBuffer<float> response;                       // message thread only
    double responseRate = 48000.0;
    juce::String title;
    std::vector<float> dry[2];
    Matched filters[2];
    float low = 20, high = 20000, level = 1, mix = 1;
};

/** The cabinet's name, a button to choose another, and what it does to each frequency. */
class CabinetDisplay final : public juce::Component, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
    explicit CabinetDisplay (Cabinet& c) : cabinet (c)
    {
        choose.onClick = [this]
        {
            chooser = std::make_unique<juce::FileChooser> ("Choose a cabinet impulse response", juce::File(), "*.wav;*.aif;*.aiff;*.flac");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const auto& f) { if (f.getResult() != juce::File()) open (f.getResult()); });
        };
        addAndMakeVisible (choose);
        addAndMakeVisible (label);
        label.setFont (juce::FontOptions (13.0f));
        setSize (380, 178);
        refresh();
        startTimerHz (5);
    }
    void resized() override
    {
        auto top = getLocalBounds().removeFromTop (28);
        choose.setBounds (top.removeFromRight (130).reduced (0, 1));
        label.setBounds (top);
    }
    bool isInterestedInFileDrag (const juce::StringArray& f) override { return f.size() == 1 && juce::File (f[0]).hasFileExtension ("wav;aif;aiff;flac"); }
    void filesDropped (const juce::StringArray& f, int, int) override { open (juce::File (f[0])); }
    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().withTrimmedTop (32).toFloat();
        g.setColour (juce::Colour (0xff101214));
        g.fillRoundedRectangle (r, 4.0f);
        g.setFont (juce::FontOptions (10.5f));
        for (int hz : { 50, 100, 200, 500, 1000, 2000, 5000, 10000 })
        {
            const float x = r.getX() + r.getWidth() * (float) (std::log (hz / 20.0) / std::log (1000.0));
            g.setColour (juce::Colours::white.withAlpha (0.12f));
            g.fillRect (x, r.getY(), 1.0f, r.getHeight());
            g.setColour (juce::Colours::white.withAlpha (0.5f));
            g.drawText (hz >= 1000 ? juce::String (hz / 1000) + "k" : juce::String (hz), juce::Rectangle<float> (x + 3.0f, r.getBottom() - 14.0f, 30.0f, 12.0f), juce::Justification::left);
        }
        if (curve.empty())
        {
            g.setFont (juce::FontOptions (13.0f));
            g.drawText ("Load or drop an impulse response here", r, juce::Justification::centred);
            return;
        }
        juce::Path line;
        for (size_t i = 0; i < curve.size(); ++i)
        {
            const float x = r.getX() + r.getWidth() * (float) i / (float) (curve.size() - 1), y = r.getY() + r.getHeight() * juce::jlimit (0.0f, 1.0f, (15.0f - curve[i]) / 60.0f);
            i == 0 ? line.startNewSubPath (x, y) : line.lineTo (x, y);
        }
        g.reduceClipRegion (r.toNearestInt());
        g.setColour (juce::Colour (0xff2f93ea));
        g.strokePath (line, juce::PathStrokeType (1.8f));
    }

private:
    void open (const juce::File& f)
    {
        const auto r = cabinet.load (f);
        refresh();
        if (r.failed()) { label.setText (r.getErrorMessage(), juce::dontSendNotification); complaint = 25; }
    }
    void timerCallback() override
    {
        if (complaint > 0 && --complaint > 0) return;
        if (shown != cabinet.getResponseName() || label.getText().isEmpty()) refresh();
    }
    void refresh()
    {
        shown = cabinet.getResponseName();
        label.setText (shown.isEmpty() ? "No cabinet loaded" : shown, juce::dontSendNotification);
        choose.setButtonText (shown.isEmpty() ? "Load cabinet..." : "Change cabinet...");
        curve.clear();
        const auto& b = cabinet.getResponse();
        const double rate = cabinet.getTailLengthSeconds() > 0.0 ? b.getNumSamples() / cabinet.getTailLengthSeconds() : 48000.0;
        for (int i = 0; b.getNumSamples() > 0 && i < 180; ++i)
        {
            const double hz = 20.0 * std::pow (1000.0, i / 179.0);
            double re = 0, im = 0;
            for (int k = 0; k < b.getNumSamples(); ++k) { const double a = 2.0 * pi * hz * k / rate; re += b.getSample (0, k) * std::cos (a); im += b.getSample (0, k) * std::sin (a); }
            curve.push_back ((float) (10.0 * std::log10 (juce::jmax (1.0e-9, re * re + im * im))));
        }
        repaint();
    }

    Cabinet& cabinet;
    juce::TextButton choose;
    juce::Label label;
    juce::String shown;
    std::vector<float> curve;                                // dB
    std::unique_ptr<juce::FileChooser> chooser;
    int complaint = 0;
};
std::unique_ptr<juce::Component> Cabinet::createDisplay() { return std::make_unique<CabinetDisplay> (*this); }
} // namespace

std::unique_ptr<juce::AudioPluginInstance> createGuitarEffect (const juce::PluginDescription& d)
{
    if (d.fileOrIdentifier == "581:mod")     return std::make_unique<Modulation> (d);
    if (d.fileOrIdentifier == "581:wah")     return std::make_unique<Wah> (d);
    if (d.fileOrIdentifier == "581:cabinet") return std::make_unique<Cabinet> (d);
    return {};
}

juce::Result loadCabinet (juce::AudioProcessor& p, const juce::File& f)
{
    auto* c = dynamic_cast<Cabinet*> (&p);
    return c != nullptr ? c->load (f) : juce::Result::fail ("That isn't a cabinet.");
}
} // namespace sf::effects
