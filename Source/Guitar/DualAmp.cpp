#include "Glide.h"
#include "NamModel.h"
#include "Response.h"

namespace sf::effects
{
namespace
{
using Type = Matched::Type;

/** Two captured amps side by side. Each has its own Neural Amp Modeler file, tone controls, impulse response, level and
    place in the stereo picture. Everything loaded is kept inside the session. */
class DualAmp final : public Effect
{
    enum { inputLevel, gate, feed, delayB, flipB, lowCut, highCut, output, first };
    enum { gain, bass, middle, treble, pan, level, useCab, perSide };
    static constexpr int count = first + 2 * perSide;
    static constexpr int in (int side, int which) { return first + side * perSide + which; }

public:
    explicit DualAmp (const juce::PluginDescription& d)
        : Effect (d, { { "inp", "Input", "Input", -18, 18, 0 }, { "gat", "Gate", "Input", -90, -20, -90 }, { "fed", "Guitar", "Input", 0, 1, 0, 0, "To both|L to A" },
                       { "dly", "B late ms", "Stereo", 0, 30, 0, 8 }, { "pol", "B polarity", "Stereo", 0, 1, 0, 0, "Normal|Flipped" },
                       { "lc", "Low cut", "Out", 20, 400, 20, 90 }, { "hc", "High cut", "Out", 2000, 20000, 20000, 8000 }, { "out", "Output", "Out", -24, 12, 0 },
                       { "agn", "Drive", "Amp A", -18, 18, 0 }, { "abs", "Bass", "Amp A", 0, 10, 5 }, { "amd", "Middle", "Amp A", 0, 10, 5 }, { "atr", "Treble", "Amp A", 0, 10, 5 },
                       { "apn", "Pan", "Amp A", -100, 100, -100 }, { "alv", "Level", "Amp A", -40, 12, 0, -8 }, { "acb", "Cabinet", "Amp A", 0, 1, 1, 0, "Off|On" },
                       { "bgn", "Drive", "Amp B", -18, 18, 0 }, { "bbs", "Bass", "Amp B", 0, 10, 5 }, { "bmd", "Middle", "Amp B", 0, 10, 5 }, { "btr", "Treble", "Amp B", 0, 10, 5 },
                       { "bpn", "Pan", "Amp B", -100, 100, 100 }, { "blv", "Level", "Amp B", -40, 12, 0, -8 }, { "bcb", "Cabinet", "Amp B", 0, 1, 1, 0, "Off|On" } },
                  { { "Wide stereo", {} },
                    { "Both in the middle", { { "apn", 0.0f }, { "bpn", 0.0f }, { "alv", -3.0f }, { "blv", -3.0f } } },
                    { "Half wide", { { "apn", -50.0f }, { "bpn", 50.0f }, { "alv", -2.0f }, { "blv", -2.0f } } },
                    { "Double tracked", { { "dly", 14.0f } } },
                    { "Tight rhythm", { { "gat", -55.0f }, { "lc", 80.0f }, { "hc", 9000.0f }, { "abs", 4.5f }, { "bbs", 4.5f } } } }) {}

    ~DualAmp() override
    {
        for (auto& s : sides) { delete s.live; delete s.next.load(); delete s.old.load(); }
    }

    //==============================================================================
    // Message thread
    juce::Result load (int side, const juce::File& file)
    {
        auto& s = sides[side];
        if (! file.hasFileExtension ("nam"))
        {
            Response r;
            if (const auto result = r.read (file); result.failed()) return result;
            use (s, std::move (r));
            s.cabFile = file;
            changed();
            return juce::Result::ok();
        }
        if (file.getSize() > biggest)
            return juce::Result::fail (file.getFileName() + " is too big.");
        const auto text = file.loadFileAsString();
        std::string error;
        auto model = guitar::NamModel::create (text.toStdString(), error);
        if (model == nullptr)
            return juce::Result::fail (file.getFileName() + " " + juce::String (error));
        use (s, std::move (model), pack (text), file.getFileNameWithoutExtension());
        s.ampFile = file;
        changed();
        return juce::Result::ok();
    }
    void clear (int side, bool amp)
    {
        auto& s = sides[side];
        if (amp) use (s, {}, {}, {});
        else     { s.response = {}; s.hasCab.store (false); }
        changed();
    }
    struct Status { juce::String amp, cab; bool ampIncludesCab; juce::File ampFile, cabFile; };
    Status getStatus (int side) const { auto& s = sides[side]; return { s.ampName, s.response.name, s.ampIncludesCab, s.ampFile, s.cabFile }; }
    const Response& getResponse (int side) const noexcept { return sides[side].response; }
    /** Throws away amps the audio thread has finished with. */
    void tidy() { for (auto& s : sides) delete s.old.exchange (nullptr); }

    double getTailLengthSeconds() const override { return juce::jmax (sides[0].response.getSeconds(), sides[1].response.getSeconds()) + 0.2; }
    std::unique_ptr<juce::Component> createDisplay() override;
    bool showsDisplayFirst() const override { return true; }

private:
    static constexpr juce::int64 biggest = 20 * 1024 * 1024;
    static constexpr int ringSize = 1 << 14;                 // holds 30 ms at 384 kHz

    /** What the message thread hands over. The model may be null: that is how an amp is taken out. */
    struct Loaded { std::unique_ptr<guitar::NamModel> model; };
    struct Side
    {
        std::atomic<Loaded*> next { nullptr }, old { nullptr };
        Loaded* live = nullptr;                              // audio thread
        std::atomic<bool> hasCab { false };
        juce::dsp::Convolution engine { juce::dsp::Convolution::Latency { 0 } };
        std::array<Matched, 3> tone;
        std::vector<float> feed, wet, ring;
        float swapping = 1.0f, cab = 0.0f, left = 0.0f, right = 0.0f;

        Response response;                                   // the rest belong to the message thread
        juce::String ampName, packed;
        juce::File ampFile, cabFile;
        bool ampIncludesCab = false;
        int delay = 0;
    };

    void changed() { updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true)); }

    static juce::String pack (const juce::String& text)
    {
        juce::MemoryOutputStream m;
        {
            juce::GZIPCompressorOutputStream z (m, 6);
            z << text;
        }
        return juce::Base64::toBase64 (m.getData(), m.getDataSize());
    }
    static juce::String unpack (const juce::String& packed)
    {
        juce::MemoryOutputStream m;
        if (! juce::Base64::convertFromBase64 (m, packed)) return {};
        juce::MemoryInputStream in (m.getData(), m.getDataSize(), false);
        juce::GZIPDecompressorInputStream z (in);
        juce::MemoryOutputStream text;
        text.writeFromInputStream (z, biggest + 1);
        return text.getDataSize() <= (size_t) biggest ? text.toString() : juce::String();
    }

    void use (Side& s, std::unique_ptr<guitar::NamModel> model, const juce::String& packed, const juce::String& name)
    {
        tidy();
        if (model != nullptr) model->prepare (rate);
        s.delay = model != nullptr ? model->getDelay() : 0;
        s.ampIncludesCab = model != nullptr && model->includesCabinet();
        s.ampName = name;
        s.packed = packed;
        s.ampFile = juce::File();
        delete s.next.exchange (new Loaded { std::move (model) });      // one that was never picked up can go
        settleDelay();
    }
    void use (Side& s, Response r)
    {
        s.response = std::move (r);
        s.cabFile = juce::File();
        s.engine.loadImpulseResponse (juce::AudioBuffer<float> (s.response.samples), s.response.rate, juce::dsp::Convolution::Stereo::no,
                                      juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::no);
        s.hasCab.store (true);
    }
    void settleDelay()
    {
        const int most = juce::jmax (sides[0].delay, sides[1].delay);
        wholeDelay.store (most);
        if (most != getLatencySamples()) setLatencySamples (most);
    }

    void saveExtra (juce::XmlElement& xml) override
    {
        for (auto& s : sides)
        {
            auto* e = xml.createNewChildElement ("SIDE");
            s.response.save (*e);
            if (s.packed.isEmpty()) continue;
            auto* m = e->createNewChildElement ("AMP");
            m->setAttribute ("name", s.ampName);
            m->addTextElement (s.packed);
        }
    }
    void loadExtra (const juce::XmlElement& xml) override
    {
        for (int i = 0; i < 2; ++i)
        {
            auto& s = sides[i];
            const auto* e = xml.getChildElement (i);
            if (e == nullptr || ! e->hasTagName ("SIDE")) continue;
            if (Response r; r.restore (*e)) use (s, std::move (r));
            else { s.response = {}; s.hasCab.store (false); }

            const auto* m = e->getChildByName ("AMP");
            const auto packed = m != nullptr ? m->getAllSubText() : juce::String();
            if (packed == s.packed) continue;                // undoing a knob needn't load the amp again
            std::string error;
            auto model = packed.isNotEmpty() ? guitar::NamModel::create (unpack (packed).toStdString(), error) : nullptr;
            const bool good = model != nullptr;
            use (s, std::move (model), good ? packed : juce::String(), good ? m->getStringAttribute ("name") : juce::String());
        }
    }

    //==============================================================================
    void prepareToPlay (double r, int n) override
    {
        rate = r;
        for (auto& s : sides)
        {
            // Nothing is playing, so take anything new straight away.
            if (auto* fresh = s.next.exchange (nullptr)) { delete s.live; s.live = fresh; }
            if (s.live != nullptr && s.live->model != nullptr) { s.live->model->prepare (r); s.delay = s.live->model->getDelay(); }
            s.engine.prepare ({ r, 1024, 1 });
            s.feed.assign (1024, 0.0f);
            s.wet.assign (1024, 0.0f);
            s.ring.assign (ringSize, 0.0f);
        }
        tidy();
        settleDelay();
        BuiltIn::prepareToPlay (r, n);
    }
    void update() noexcept override {}
    void reset() override
    {
        knob.jump (*this);
        for (auto& s : sides)
        {
            s.engine.reset();
            for (auto& f : s.tone) f.reset();
            std::fill (s.ring.begin(), s.ring.end(), 0.0f);
            s.swapping = 1.0f;
        }
        for (auto& f : cuts) f.reset();
        aim();
        for (auto& s : sides) { s.left = s.wantLeft; s.right = s.wantRight; s.cab = s.wantCab; }
        through = wantThrough;
        lag = knob.now[delayB] * 0.001f * (float) rate;
        envelope = 0.0f;
        open = 1.0f;
        holdLeft = 0;
        at = 0;
        design();
    }

    void design() noexcept
    {
        const auto& k = knob.now;
        for (int i = 0; i < 2; ++i)
        {
            auto& t = sides[i].tone;
            const auto db = [&] (int which) { return (k[(size_t) in (i, which)] - 5.0) * 2.4; };
            t[0].set (Type::lowShelf, rate, 160, db (bass), 0.6);
            t[1].set (Type::bell, rate, 700, db (middle), 0.55);
            t[2].set (Type::highShelf, rate, 2600, db (treble), 0.6);
        }
        k[lowCut] > 20.5f ? cuts[0].set (Type::lowCut, rate, k[lowCut], 0, 0.7071) : cuts[0].setFlat();
        k[highCut] < 19900.0f ? cuts[1].set (Type::highCut, rate, k[highCut], 0, 0.7071) : cuts[1].setFlat();
    }

    /** Works out where each side should end up. One amp by itself plays in the middle, whatever its pan says, and with
        nothing loaded at all the guitar goes straight through. */
    void aim() noexcept
    {
        bool busy[2];
        for (int i = 0; i < 2; ++i)
        {
            auto& s = sides[i];
            s.wantCab = s.hasCab.load (std::memory_order_relaxed) && get (in (i, useCab)) > 0.5f ? 1.0f : 0.0f;
            busy[i] = (s.live != nullptr && s.live->model != nullptr) || s.wantCab > 0.5f;
        }
        for (int i = 0; i < 2; ++i)
        {
            auto& s = sides[i];
            const float p = busy[0] && busy[1] ? get (in (i, pan)) * 0.01f : 0.0f;
            const float g = busy[i] ? toGain (get (in (i, level))) * (i == 1 && get (flipB) > 0.5f ? -1.0f : 1.0f) : 0.0f;
            s.wantLeft = g * juce::jmin (1.0f, 1.0f - p);
            s.wantRight = g * juce::jmin (1.0f, 1.0f + p);
        }
        wantThrough = busy[0] || busy[1] ? 0.0f : 1.0f;
    }

    /** Fades out, changes the amp, and lets the next blocks fade in. */
    void pickUp (Side& s, int n) noexcept
    {
        const bool waiting = s.next.load (std::memory_order_acquire) != nullptr && s.old.load (std::memory_order_relaxed) == nullptr;
        if (waiting && s.swapping <= 0.0f)
        {
            s.old.store (s.live, std::memory_order_release);
            s.live = s.next.exchange (nullptr, std::memory_order_acquire);
            for (auto& f : s.tone) f.reset();
        }
        else
        {
            const float move = (float) n / (0.015f * (float) rate);
            s.swapping = juce::jlimit (0.0f, 1.0f, s.swapping + (waiting ? -move : move));
        }
    }

    void process (float* l, float* r, int n) noexcept override
    {
        if (knob.step (*this, n, rate, { feed, flipB, (size_t) in (0, useCab), (size_t) in (1, useCab) }, unused))
            design();
        const auto& k = knob.now;
        const auto& was = knob.before;
        const float fs = (float) rate, ease = 1.0f - std::exp (-(float) n / (0.02f * fs));

        // Input level and gate, then on to the two sides
        const float in0 = toGain (was[inputLevel]), in1 = toGain (k[inputLevel]), shut = toGain (k[gate]), drop = std::exp (-1.0f / (0.010f * fs));
        const float opening = 1.0f - std::exp (-1.0f / (0.0008f * fs)), closing = 1.0f - std::exp (-1.0f / (0.035f * fs));
        const float a0 = toGain (was[(size_t) in (0, gain)]), a1 = toGain (k[(size_t) in (0, gain)]), b0 = toGain (was[(size_t) in (1, gain)]), b1 = toGain (k[(size_t) in (1, gain)]);
        const bool split = k[feed] > 0.5f;
        for (int i = 0; i < n; ++i)
        {
            const float along = (float) (i + 1) / (float) n, g = in0 + (in1 - in0) * along;
            const float x = l[i] * g, y = r[i] * g;
            envelope = juce::jmax (std::abs (x), std::abs (y), envelope * drop);
            if (envelope >= shut || k[gate] <= -89.5f) { holdLeft = (int) (0.03f * fs); open += (1.0f - open) * opening; }
            else if (--holdLeft < 0)                   open -= open * closing;
            const float both = 0.5f * (x + y);
            sides[0].feed[(size_t) i] = (split ? x : both) * open * (a0 + (a1 - a0) * along);
            sides[1].feed[(size_t) i] = (split ? y : both) * open * (b0 + (b1 - b0) * along);
        }

        const float through0 = through;
        for (auto& s : sides) { s.before = s.swapping; pickUp (s, n); }
        aim();
        through += (wantThrough - through) * ease;
        if (std::abs (wantThrough - through) < 1.0e-4f) through = wantThrough;
        for (int i = 0; i < n; ++i)
        {
            const float g = through0 + (through - through0) * (float) (i + 1) / (float) n;
            l[i] *= g;
            r[i] *= g;
        }

        const int whole = wholeDelay.load (std::memory_order_relaxed);
        for (int side = 0; side < 2; ++side)
        {
            auto& s = sides[side];
            float* x = s.feed.data();
            auto* model = s.live != nullptr ? s.live->model.get() : nullptr;
            if (model != nullptr)
                model->process (x, x, n);
            for (int i = 0; i < n; ++i)
            {
                double v = x[i];
                for (auto& f : s.tone) v = f.process (0, v);
                x[i] = (float) v;
            }

            const float cab0 = s.cab;
            s.cab += (s.wantCab - s.cab) * ease;
            if (std::abs (s.wantCab - s.cab) < 1.0e-4f) s.cab = s.wantCab;
            if (s.hasCab.load (std::memory_order_relaxed) || cab0 > 0.0f)
            {
                std::copy (x, x + n, s.wet.begin());
                float* channel[] = { s.wet.data() };
                juce::dsp::AudioBlock<float> block (channel, 1, (size_t) n);
                s.engine.process (juce::dsp::ProcessContextReplacing<float> (block));
                for (int i = 0; i < n; ++i) x[i] += (s.wet[(size_t) i] - x[i]) * (cab0 + (s.cab - cab0) * (float) (i + 1) / (float) n);
            }

            // Both sides leave together, except for the lateness asked of B.
            const float pad = (float) juce::jmax (0, whole - (model != nullptr ? model->getDelay() : 0));
            const float lag0 = lag, wanted = std::round (k[delayB] * 0.001f * fs);
            if (side == 1) { lag += (wanted - lag) * ease; if (std::abs (wanted - lag) < 0.01f) lag = wanted; }
            const float left0 = s.left, right0 = s.right;
            s.left += (s.wantLeft - s.left) * ease;
            s.right += (s.wantRight - s.right) * ease;
            if (std::abs (s.wantLeft - s.left) < 1.0e-5f) s.left = s.wantLeft;
            if (std::abs (s.wantRight - s.right) < 1.0e-5f) s.right = s.wantRight;
            for (int i = 0; i < n; ++i)
            {
                const float along = (float) (i + 1) / (float) n;
                const int now = (at + i) & (ringSize - 1);
                s.ring[(size_t) now] = x[i];
                const float back = pad + (side == 1 ? lag0 + (lag - lag0) * along : 0.0f);
                const int steps = (int) back;
                const float part = back - (float) steps, v0 = s.ring[(size_t) ((now - steps) & (ringSize - 1))], v1 = s.ring[(size_t) ((now - steps - 1) & (ringSize - 1))];
                const float v = (v0 + (v1 - v0) * part) * (s.before + (s.swapping - s.before) * along);
                l[i] += v * (left0 + (s.left - left0) * along);
                r[i] += v * (right0 + (s.right - right0) * along);
            }
        }
        at = (at + n) & (ringSize - 1);

        const float out0 = toGain (was[output]), out1 = toGain (k[output]);
        float* channels[] = { l, r };
        for (int i = 0; i < n; ++i)
        {
            const float g = out0 + (out1 - out0) * (float) (i + 1) / (float) n;
            for (int c = 0; c < 2; ++c) channels[c][i] = (float) cuts[1].process (c, cuts[0].process (c, channels[c][i])) * g;
        }
    }

    struct Aimed : Side { float wantLeft = 0, wantRight = 0, wantCab = 0, before = 1; };
    Aimed sides[2];
    Glide<count> knob;
    Matched cuts[2];
    std::atomic<int> wholeDelay { 0 };
    float envelope = 0, open = 1, through = 1, wantThrough = 1, lag = 0, unused = 1;
    int holdLeft = 0, at = 0;
};

//==============================================================================
/** One file: its name, a way to step through the others in its folder, and buttons to choose or remove it. */
class FileSlot final : public juce::Component
{
public:
    FileSlot (const juce::String& what, const juce::String& pattern) : wildcard (pattern)
    {
        label.setFont (juce::FontOptions (13.0f));
        label.setMinimumHorizontalScale (0.8f);
        choose.setButtonText ("Load " + what + "...");
        previous.setTooltip ("The file before this one in the same folder");
        next.setTooltip ("The next file in the same folder");
        remove.setTooltip ("Take this " + what + " out");
        choose.onClick = [this]
        {
            chooser = std::make_unique<juce::FileChooser> ("Choose a file", current.exists() ? current : lastFolder(), wildcard);
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const auto& f) { if (f.getResult() != juce::File()) onLoad (f.getResult()); });
        };
        previous.onClick = [this] { step (-1); };
        next.onClick = [this] { step (1); };
        remove.onClick = [this] { onClear(); };
        for (auto* c : std::initializer_list<juce::Component*> { &label, &choose, &previous, &next, &remove }) addAndMakeVisible (c);
    }
    void show (const juce::String& text, bool loaded, const juce::File& file)
    {
        label.setText (text, juce::dontSendNotification);
        label.setTooltip (text);
        current = file;
        if (file.exists()) lastFolder() = file.getParentDirectory();
        remove.setEnabled (loaded);
        previous.setEnabled (file.exists());
        next.setEnabled (file.exists());
    }
    void resized() override
    {
        auto r = getLocalBounds();
        remove.setBounds (r.removeFromRight (24).reduced (1));
        next.setBounds (r.removeFromRight (24).reduced (1));
        previous.setBounds (r.removeFromRight (24).reduced (1));
        choose.setBounds (r.removeFromRight (82).reduced (1));
        label.setBounds (r);
    }
    std::function<void (const juce::File&)> onLoad;
    std::function<void()> onClear;

private:
    juce::File& lastFolder()
    {
        static std::map<juce::String, juce::File> folders;
        return folders[wildcard];
    }
    void step (int by)
    {
        auto files = current.getParentDirectory().findChildFiles (juce::File::findFiles, false, wildcard);
        std::sort (files.begin(), files.end(), [] (auto& a, auto& b) { return a.getFileName().compareNatural (b.getFileName()) < 0; });
        if (const int i = files.indexOf (current); i >= 0 && files.size() > 1)
            onLoad (files[(i + by + files.size()) % files.size()]);
    }
    const juce::String wildcard;
    juce::Label label;
    juce::TextButton choose, previous { "<" }, next { ">" }, remove { "x" };
    juce::File current;
    std::unique_ptr<juce::FileChooser> chooser;
};

class DualAmpDisplay final : public juce::Component, private juce::Timer
{
    struct Panel final : public juce::Component, public juce::FileDragAndDropTarget
    {
        Panel (DualAmp& a, int s) : amp (a), side (s)
        {
            for (auto* f : { &head, &cab })
            {
                addAndMakeVisible (f);
                f->onLoad = [this] (const juce::File& file) { load (file); };
            }
            head.onClear = [this] { amp.clear (side, true); refresh(); };
            cab.onClear = [this] { amp.clear (side, false); refresh(); };
            refresh();
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (6).withTrimmedTop (16);
            head.setBounds (r.removeFromTop (28));
            r.removeFromTop (2);
            cab.setBounds (r.removeFromTop (28));
        }
        void paint (juce::Graphics& g) override
        {
            g.setColour (juce::Colours::black.withAlpha (0.14f));
            g.fillRoundedRectangle (getLocalBounds().toFloat(), 5.0f);
            g.setColour (findColour (juce::Label::textColourId).withAlpha (complaint.isEmpty() ? 0.75f : 1.0f));
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            g.drawFittedText (complaint.isEmpty() ? (side == 0 ? "Amp A" : "Amp B") : complaint, getLocalBounds().reduced (8, 4).removeFromTop (16), juce::Justification::centredLeft, 1, 0.6f);
            Response::paint (g, getLocalBounds().reduced (6).withTrimmedTop (80).toFloat(), curve, "Drop a .nam amp or an impulse response here");
        }
        bool isInterestedInFileDrag (const juce::StringArray& files) override
        {
            for (auto& f : files) if (! juce::File (f).hasFileExtension ("nam;wav;aif;aiff;flac")) return false;
            return files.size() <= 2;
        }
        void filesDropped (const juce::StringArray& files, int, int) override { for (auto& f : files) load (juce::File (f)); }
        void load (const juce::File& f)
        {
            const auto r = amp.load (side, f);
            complaint = r.getErrorMessage();
            refresh();
        }
        void refresh()
        {
            const auto s = amp.getStatus (side);
            head.show (s.amp.isEmpty() ? "No amp" : s.amp + (s.ampIncludesCab ? " (cabinet included)" : ""), s.amp.isNotEmpty(), s.ampFile);
            cab.show (s.cab.isEmpty() ? "No impulse response" : s.cab, s.cab.isNotEmpty(), s.cabFile);
            shown = s.amp + "|" + s.cab;
            curve = amp.getResponse (side).getCurve();
            repaint();
        }
        DualAmp& amp;
        const int side;
        FileSlot head { "amp", "*.nam" }, cab { "IR", Response::wildcard };
        std::vector<float> curve;
        juce::String shown, complaint;
    };

public:
    explicit DualAmpDisplay (DualAmp& a) : amp (a), panels { { a, 0 }, { a, 1 } }
    {
        for (auto& p : panels) addAndMakeVisible (p);
        setSize (576, 160);
        startTimerHz (5);
    }
    void resized() override
    {
        panels[0].setBounds (getLocalBounds().removeFromLeft (getWidth() / 2 - 2));
        panels[1].setBounds (getLocalBounds().removeFromRight (getWidth() / 2 - 2));
    }

private:
    void timerCallback() override
    {
        amp.tidy();
        for (auto& p : panels)
            if (const auto s = amp.getStatus (p.side); p.shown != s.amp + "|" + s.cab) p.refresh();
    }
    DualAmp& amp;
    Panel panels[2];
};
std::unique_ptr<juce::Component> DualAmp::createDisplay() { return std::make_unique<DualAmpDisplay> (*this); }
} // namespace

std::unique_ptr<juce::AudioPluginInstance> createDualAmp (const juce::PluginDescription& d)
{
    if (d.fileOrIdentifier == "581:dualamp") return std::make_unique<DualAmp> (d);
    return {};
}
juce::Result loadDualAmp (juce::AudioProcessor& p, int side, const juce::File& f)
{
    auto* a = dynamic_cast<DualAmp*> (&p);
    return a != nullptr ? a->load (side, f) : juce::Result::fail ("That isn't a dual amp.");
}
void clearDualAmp (juce::AudioProcessor& p, int side, bool amp)
{
    if (auto* a = dynamic_cast<DualAmp*> (&p)) a->clear (side, amp);
}
} // namespace sf::effects
