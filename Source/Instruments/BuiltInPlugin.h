#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>

/** What 581's own instruments and effects have in common. */
namespace sf::builtin
{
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

/** Parameters, presets, saving and sample-accurate MIDI splitting shared by every built-in instrument and effect. */
class BuiltIn : public juce::AudioPluginInstance
{
public:
    BuiltIn (const juce::PluginDescription& d, std::vector<ParamSpec> s, std::vector<Preset> p, bool canListen = false)
        : AudioPluginInstance (d.isInstrument ? BusesProperties().withOutput ("Out", juce::AudioChannelSet::stereo())
                                              : canListen ? BusesProperties().withInput ("In", juce::AudioChannelSet::stereo()).withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)
                                                                             .withOutput ("Out", juce::AudioChannelSet::stereo())
                                              : BusesProperties().withInput ("In", juce::AudioChannelSet::stereo()).withOutput ("Out", juce::AudioChannelSet::stereo())),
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
    bool isBusesLayoutSupported (const BusesLayout& l) const override 
    {
        return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo() && (description.isInstrument || l.getMainInputChannelSet() == juce::AudioChannelSet::stereo())
            && (l.inputBuses.size() < 2 || l.inputBuses[1].isDisabled() || l.inputBuses[1] == juce::AudioChannelSet::stereo());
    }
    double getTailLengthSeconds() const override               { return 2.0; }
    bool acceptsMidi() const override                          { return description.isInstrument; }
    bool producesMidi() const override                         { return false; }
    bool hasEditor() const override                            { return true; }
    juce::AudioProcessorEditor* createEditor() override;
    /** Something to show under the knobs, at the height it comes with. May be null. */
    virtual std::unique_ptr<juce::Component> createDisplay()   { return {}; }
    /** Whether that belongs above the knobs instead. */
    virtual bool showsDisplayFirst() const                     { return false; }
    void moveTo (int index, float value) { setPlain (index, value); }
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
/** Knobs in labelled groups, a preset menu, and whatever display the plugin has. */
class BuiltInEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit BuiltInEditor (BuiltIn& i) : AudioProcessorEditor (i), instrument (i), display (i.createDisplay())
    {
        for (int n = 0; n < i.getNumPrograms() && ! i.presets.empty(); ++n)
            presets.addItem (i.getProgramName (n), n + 1);
        presets.onChange = [this] { if (presets.getSelectedId() > 0) instrument.setCurrentProgram (presets.getSelectedId() - 1); };
        addChildComponent (presets);
        presets.setVisible (! i.presets.empty());

        if (display != nullptr)
            addAndMakeVisible (*display);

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
        setSize (juce::jmax (380, columns * 72 + 24), 52 + rows * 112 + (display != nullptr ? display->getHeight() + 12 : 0));
        timerCallback();
        startTimer (50);
    }

    ~BuiltInEditor() override { instrument.editorBeingDeleted (this); }

    void paint (juce::Graphics& g) override
    {
        const auto panel = getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId);
        g.fillAll (panel);
        g.setColour (findColour (juce::Label::textColourId));
        g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
        g.drawText (instrument.getName(), 14, 10, 220, 28, juce::Justification::centredLeft);
        for (auto& [name, area] : boxes)
        {
            g.setColour (juce::Colours::black.withAlpha (0.14f));
            g.fillRoundedRectangle (area.toFloat(), 5.0f);
            g.setColour (findColour (juce::Label::textColourId).withAlpha (0.75f));
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            g.drawText (name, area.reduced (8, 4).removeFromTop (14), juce::Justification::centredLeft);
        }
    }

    void resized() override
    {
        presets.setBounds (getWidth() - 194, 12, 180, 24);
        if (display != nullptr)
            display->setBounds (instrument.showsDisplayFirst() ? getLocalBounds().withTrimmedTop (48).removeFromTop (display->getHeight()).reduced (12, 0)
                                                               : getLocalBounds().removeFromBottom (display->getHeight() + 10).reduced (12, 0).withTrimmedBottom (10));
        boxes.clear();
        int x = 0, y = 48 + (display != nullptr && instrument.showsDisplayFirst() ? display->getHeight() + 6 : 0);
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

        for (int n = 0; n < (int) controls.size(); ++n)      // automation moves settings without telling anyone
            if (auto& c = *controls[(size_t) n]; c.knobLink != nullptr && ! c.knob.isMouseButtonDown())
                c.knob.setValue (instrument.get (n), juce::dontSendNotification);
    }

    BuiltIn& instrument;
    const std::unique_ptr<juce::Component> display;
    juce::ComboBox presets;
    std::vector<std::unique_ptr<Control>> controls;
    std::vector<std::pair<juce::String, int>> groups;
    std::vector<std::pair<juce::String, juce::Rectangle<int>>> boxes;
    int columns = 0;
};

inline juce::AudioProcessorEditor* BuiltIn::createEditor() { return new BuiltInEditor (*this); }
} // namespace sf::builtin
