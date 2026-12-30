#include "TrackControls.h"

namespace sf
{
void TrackControls::setUpFader (juce::Slider& s, juce::Slider::SliderStyle style)
{
    s.setRange (-60.0, 10.0, 0.1);
    s.setSkewFactorFromMidPoint (-12.0);
    s.setSliderStyle (style);
    if (style == juce::Slider::LinearVertical)
        s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 64, 18);
    else
        s.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    s.setDoubleClickReturnValue (true, 0.0);
    s.textFromValueFunction = [] (double d) { return d <= -60.0 ? juce::String ("-inf") : juce::String (d, 1) + " dB"; };
    s.valueFromTextFunction = [] (const juce::String& t) { return t.contains ("inf") ? -60.0 : t.getDoubleValue(); };
    s.updateText();
}

TrackControls::TrackControls (PluginUi& ui, juce::String trackId, int index, juce::Slider::SliderStyle faderStyle)
    : pluginUi (ui), session (ui.session), id (std::move (trackId)), number (index + 1), colour (colours::forTrack (index))
{
    name.setEditable (false, true);
    name.setTooltip ("Double-click to rename. Right-click for colour and more.");
    name.setMinimumHorizontalScale (0.8f);
    name.addMouseListener (this, false);
    name.onTextChange = [this] { session.editTrack (id, [this] (TrackData& t) { t.name = name.getText(); }, "Rename"); };

    const auto toggle = [this] (juce::TextButton& b, juce::Colour on, const char* tip, bool TrackData::* member)
    {
        b.setClickingTogglesState (true);
        b.setWantsKeyboardFocus (false);
        b.setColour (juce::TextButton::buttonOnColourId, on);
        b.setTooltip (tip);
        b.onClick = [this, &b, member] { session.editTrack (id, [&] (TrackData& t) { t.*member = b.getToggleState(); }); };
        addAndMakeVisible (b);
    };

    toggle (mute,    colours::mute,    "Mute", &TrackData::mute);
    toggle (solo,    colours::solo,    "Solo", &TrackData::solo);
    toggle (arm,     colours::record,  "Record arm", &TrackData::arm);
    toggle (monitor, colours::monitor, "Input monitoring. Use headphones to avoid feedback.", &TrackData::monitor);

    input.setTooltip ("Recording input");
    input.setWantsKeyboardFocus (false);
    input.onChange = [this]
    {
        const int chosen = input.getSelectedId();
        if (chosen > 0)
            session.editTrack (id, [=] (TrackData& t)
            {
                t.stereo = chosen >= 1000;
                t.inputChannel = chosen >= 1000 ? chosen - 1000 : chosen - 1;
            });
    };

    setUpFader (gain, faderStyle);
    gain.setColour (juce::Slider::trackColourId, colour);
    gain.setTooltip ("Track level. Double-click for 0 dB; hold Ctrl/Cmd for fine control.");
    gain.onValueChange = [this]
    {
        session.editTrack (id, [this] (TrackData& t) { t.gainDb = gain.getValue() <= -60.0 ? -100.0f : (float) gain.getValue(); }, "Level");
    };

    pan.setRange (-1.0, 1.0, 0.01);
    pan.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    pan.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    pan.setDoubleClickReturnValue (true, 0.0);
    pan.setPopupDisplayEnabled (true, true, nullptr);
    pan.setColour (juce::Slider::trackColourId, colour);
    pan.textFromValueFunction = [] (double p)
    {
        const int percent = juce::roundToInt (std::abs (p) * 100.0);
        return percent == 0 ? juce::String ("Centre") : juce::String (percent) + (p < 0 ? "% left" : "% right");
    };
    pan.setTooltip ("Pan. Double-click to centre.");
    pan.onValueChange = [this] { session.editTrack (id, [this] (TrackData& t) { t.pan = (float) pan.getValue(); }, "Pan"); };

    for (juce::Component* c : std::initializer_list<juce::Component*> { &name, &input, &gain, &meter })
        addAndMakeVisible (c);
    instrument.setWantsKeyboardFocus (false);
    instrument.setColour (juce::TextButton::buttonColourId, colours::field);
    instrument.setTooltip ("Open the instrument");
    instrument.onClick = [this] { pluginUi.openInstrument (id); };
    addChildComponent (instrument);
    addChildComponent (pan);        // shown by the console only
}

void TrackControls::refresh (const juce::StringArray& inputs, bool recording)
{
    const auto* t = session.getTrack (id);
    if (t == nullptr)
        return;

    constexpr auto quiet = juce::dontSendNotification;

    colour = t->colour != 0 ? juce::Colour (t->colour) : colours::forTrack (number - 1);
    gain.setColour (juce::Slider::trackColourId, colour);
    pan.setColour (juce::Slider::trackColourId, colour);

    if (inputs != shownInputs)
    {
        shownInputs = inputs;
        input.clear (quiet);
        for (int i = 0; i < inputs.size(); ++i)
            if (inputs[i].isNotEmpty())
                input.addItem (inputs[i], i + 1);
        for (int i = 0; i + 1 < inputs.size(); i += 2)
            if (inputs[i].isNotEmpty() && inputs[i + 1].isNotEmpty())
                input.addItem ("Stereo: " + inputs[i] + " + " + inputs[i + 1], 1000 + i);
    }

    if (! name.isBeingEdited())
        name.setText (t->name, quiet);

    input.setSelectedId (t->stereo ? 1000 + t->inputChannel : t->inputChannel + 1, quiet);
    input.setTextWhenNothingSelected (inputs.isEmpty() ? "No input" : "Choose input");
    input.setVisible (! t->isInstrument);
    instrument.setVisible (t->isInstrument);
    instrument.setBounds (input.getBounds());
    instrument.setButtonText (t->instrument.name);
    instrument.setColour (juce::TextButton::textColourOffId, t->isInstrument && session.getInstrument (id) == nullptr ? colours::record : colours::text);
    monitor.setTooltip (t->isInstrument ? "Play live from the keyboard" : "Input monitoring. Use headphones to avoid feedback.");
    arm.setToggleState (t->arm, quiet);
    monitor.setToggleState (t->monitor, quiet);
    mute.setToggleState (t->mute, quiet);
    solo.setToggleState (t->solo, quiet);
    gain.setValue (t->gainDb, quiet);
    pan.setValue (t->pan, quiet);

    locked = recording;
    arm.setEnabled (! recording);
    input.setEnabled (! recording);
    repaint();
}

TrackControls::~TrackControls()
{
    if (colourPicker != nullptr)
        colourPicker->removeChangeListener (this);
}

void TrackControls::setColourTo (juce::Colour c)
{
    session.editTrack (id, [c] (TrackData& t) { t.colour = c.withAlpha (1.0f).getARGB(); }, "Track Colour");
}

void TrackControls::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (colourPicker != nullptr)
        setColourTo (colourPicker->getCurrentColour());
}

void TrackControls::chooseCustomColour()
{
    using Selector = juce::ColourSelector;
    auto selector = std::make_unique<Selector> (Selector::showColourAtTop | Selector::editableColour | Selector::showSliders | Selector::showColourspace);
    selector->setSize (280, 320);
    selector->setCurrentColour (colour, juce::dontSendNotification);
    selector->addChangeListener (this);
    colourPicker = selector.get();
    juce::CallOutBox::launchAsynchronously (std::move (selector), name.getScreenBounds(), nullptr);
}

bool TrackControls::handledByMenu (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        showMenu();
    return e.mods.isPopupMenu() || e.eventComponent != this;
}

void TrackControls::showMenu()
{
    if (locked)
        return;

    juce::PopupMenu m;
    m.addItem ("Rename", [this] { name.showEditor(); });

    juce::PopupMenu shades;
    static const char* names[] = { "Red", "Pink", "Purple", "Indigo", "Blue", "Teal", "Green", "Lime", "Yellow", "Orange", "Rust", "Grey" };
    static_assert (std::size (names) == colours::numTrackColours);
    for (int i = 0; i < colours::numTrackColours; ++i)
    {
        auto swatch = std::make_unique<juce::DrawableRectangle>();
        swatch->setRectangle (juce::Rectangle<float> (16.0f, 16.0f));
        swatch->setFill (colours::forTrack (i));
        juce::PopupMenu::Item item (names[i]);
        item.setImage (std::move (swatch));
        item.setAction ([this, i] { setColourTo (colours::forTrack (i)); });
        shades.addItem (std::move (item));
    }
    shades.addSeparator();
    shades.addItem ("Custom...", [this] { chooseCustomColour(); });
    m.addSubMenu ("Colour", shades);
    if (const auto* t = session.getTrack (id); t != nullptr && t->isInstrument)
        m.addItem ("Change instrument...", [this] { pluginUi.showInstrumentPicker (id, name); });
    m.addSeparator();
    // Removing the track deletes this component, so run it after the menu has unwound.
    m.addItem ("Remove track (audio files are kept)", [&s = session, trackId = id]
               { juce::MessageManager::callAsync ([&s, trackId] { s.removeTrack (trackId); }); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (name));
}

//==============================================================================
ChannelStrip::ChannelStrip (PluginUi& p, juce::String trackId, int index)
    : TrackControls (p, trackId, index, juce::Slider::LinearVertical), rack (p, trackId)
{
    addAndMakeVisible (rack);
    pan.setVisible (true);
    name.setJustificationType (juce::Justification::centred);
    name.setFont (juce::FontOptions (12.5f, juce::Font::bold));
    name.setColour (juce::Label::textColourId, colours::outline);
}

void ChannelStrip::refresh (const juce::StringArray& inputs, bool recording)
{
    TrackControls::refresh (inputs, recording);
    name.setColour (juce::Label::textColourId, colour.contrasting (0.95f));
}

void ChannelStrip::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().withTrimmedRight (2);
    g.setColour (colours::panel);
    g.fillRect (r);
    g.setColour (colour);
    g.fillRect (r.withTop (r.getBottom() - 24));
    g.fillRect (r.withHeight (3));
    g.setColour (colours::dimText);
    g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
    g.drawText (juce::String (number), 6, 32, 20, 14, juce::Justification::left);
}

void ChannelStrip::resized()
{
    auto r = getLocalBounds().withTrimmedRight (2);
    name.setBounds (r.removeFromBottom (24));
    r = r.withTrimmedTop (3).reduced (5, 4);
    input.setBounds (r.removeFromTop (20));
    r.removeFromTop (3);
    pan.setBounds (r.removeFromTop (34).withSizeKeepingCentre (34, 34));
    r.removeFromTop (3);

    auto buttons = r.removeFromTop (20);
    const int w = buttons.getWidth() / 4;
    for (auto* b : { &mute, &solo, &arm, &monitor })
        b->setBounds (buttons.removeFromLeft (w));

    r.removeFromTop (3);
    const int rackRows = juce::jlimit (1, SessionController::maxInserts, (r.getHeight() - 230) / InsertRack::rowHeight);
    rack.setBounds (r.removeFromTop (rackRows * InsertRack::rowHeight));

    r.removeFromTop (5);
    meter.setBounds (r.removeFromRight (13).withTrimmedBottom (20));
    gain.setBounds (r);
}

//==============================================================================
Console::Console (PluginUi& p) : pluginUi (p), session (p.session)
{
    TrackControls::setUpFader (master, juce::Slider::LinearVertical);
    master.setColour (juce::Slider::trackColourId, colours::accent);
    master.setTooltip ("Master level. Double-click for 0 dB.");
    master.onValueChange = [this] { session.setMasterDb (master.getValue() <= -60.0 ? -100.0f : (float) master.getValue()); };
    viewport.setViewedComponent (&holder, false);
    viewport.setScrollBarsShown (false, true);
    viewport.setScrollBarThickness (10);

    for (juce::Component* c : std::initializer_list<juce::Component*> { &viewport, &master, &masterMeter })
        addAndMakeVisible (c);
}

void Console::rebuild()
{
    strips.clear();
    int index = 0;
    for (auto& t : session.getData().tracks)
    {
        strips.push_back (std::make_unique<ChannelStrip> (pluginUi, t.id, index++));
        holder.addAndMakeVisible (*strips.back());
    }
    resized();
}

void Console::setLarge (bool large)
{
    stripWidth = large ? 120 : 96;
    resized();
}

void Console::refresh (const juce::StringArray& inputs, bool recording)
{
    master.setValue (session.getData().masterDb, juce::dontSendNotification);
    for (auto& s : strips)
        s->refresh (inputs, recording);
}

void Console::showLevels (const std::vector<Peaks>& tracks, Peaks masterPeaks)
{
    for (size_t i = 0; i < juce::jmin (tracks.size(), strips.size()); ++i)
        strips[i]->showLevels (tracks[i]);
    masterMeter.update (masterPeaks);
}

void Console::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
    const auto r = getLocalBounds().removeFromRight (masterWidth);
    g.setColour (colours::panelLight);
    g.fillRect (r);
    g.setColour (colours::accent);
    g.fillRect (r.withHeight (3));
    g.fillRect (r.withTop (r.getBottom() - 24));
    g.setColour (colours::outline);
    g.setFont (juce::FontOptions (12.5f, juce::Font::bold));
    g.drawText ("Master", r.withTop (r.getBottom() - 24), juce::Justification::centred);
}

void Console::resized()
{
    auto r = getLocalBounds();
    auto m = r.removeFromRight (masterWidth).withTrimmedBottom (24).withTrimmedTop (3).reduced (8, 10);
    r.removeFromRight (2);
    masterMeter.setBounds (m.removeFromRight (22).withTrimmedBottom (20));
    master.setBounds (m);

    viewport.setBounds (r);
    const int total = (int) strips.size() * stripWidth;
    holder.setSize (juce::jmax (1, total), r.getHeight() - (total > r.getWidth() ? viewport.getScrollBarThickness() : 0));
    for (size_t i = 0; i < strips.size(); ++i)
        strips[i]->setBounds ((int) i * stripWidth, 0, stripWidth, holder.getHeight());
}
} // namespace sf
