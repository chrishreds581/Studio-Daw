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

void TrackControls::connect (juce::Slider& s, SessionController& session, const juce::String& id, const juce::String& target)
{
    s.onDragStart = [&session, id, target] { session.beginTouch (id, target); };
    s.onDragEnd = [&session, id, target] { session.endTouch (id, target); };
    s.onValueChange = [&s, &session, id, target]
    {
        const auto v = (float) s.getValue();
        session.setControl (id, target, target == "gain" && v <= -60.0f ? -100.0f : v);
    };
}

void TrackControls::setUpWriteButton (juce::TextButton& b, SessionController& session, const juce::String& id)
{
    b.setClickingTogglesState (true);
    b.setWantsKeyboardFocus (false);
    b.setColour (juce::TextButton::buttonOnColourId, colours::record.darker (0.3f));
    b.setTooltip ("Write automation: moves you make while playing are recorded and played back");
    b.onClick = [&b, &session, id] { session.editTrack (id, [&] (TrackData& t) { t.writeAutomation = b.getToggleState(); }); };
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
    mute.onClick = [this]
    {
        const auto* t = session.getTrack (id);
        if (t == nullptr) return;
        const float to = mute.getToggleState() ? 1.0f : 0.0f;
        if (! t->writeAutomation)
            return session.editTrack (id, [&] (TrackData& d) { d.mute = to > 0.5f; });
        session.beginTouch (id, "mute");
        session.setControl (id, "mute", to);
        session.endTouch (id, "mute");
    };
    setUpWriteButton (write, session, id);
    addChildComponent (write);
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
    connect (gain, session, id, "gain");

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
    connect (pan, session, id, "pan");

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
    const bool plays = ! t->isBus && ! t->isVca;
    input.setVisible (plays && ! t->isInstrument);
    arm.setVisible (plays);
    monitor.setVisible (plays);
    solo.setVisible (! t->isVca);
    meter.setVisible (! t->isVca);
    write.setToggleState (t->writeAutomation, quiet);
    instrument.setVisible (t->isInstrument);
    instrument.setBounds (input.getBounds());
    instrument.setButtonText (t->instrument.name);
    instrument.setColour (juce::TextButton::textColourOffId, t->isInstrument && session.getInstrument (id) == nullptr ? colours::record : colours::text);
    monitor.setTooltip (t->isInstrument ? "Play live from the keyboard" : "Input monitoring. Use headphones to avoid feedback.");
    arm.setToggleState (t->arm, quiet);
    monitor.setToggleState (t->monitor, quiet);
    solo.setToggleState (t->solo, quiet);
    followAutomation();

    locked = recording;
    arm.setEnabled (! recording);
    input.setEnabled (! recording);
    repaint();
}

void TrackControls::followAutomation()
{
    constexpr auto quiet = juce::dontSendNotification;
    mute.setToggleState (session.getLiveValue (id, "mute") >= 0.5f, quiet);
    if (! gain.isMouseButtonDown()) gain.setValue (session.getLiveValue (id, "gain"), quiet);
    if (! pan.isMouseButtonDown())  pan.setValue (session.getLiveValue (id, "pan"), quiet);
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
    if (e.mods.isPopupMenu() && id != "master")
        showMenu();
    return e.mods.isPopupMenu() || e.eventComponent != this;
}

void TrackControls::showMenu()
{
    if (locked)
        return;

    juce::PopupMenu m;
    const auto joinVca = [&s = session, trackId = id] (const juce::String& v)
    {
        s.edit ("VCA", [&] (SessionData& d) { if (const int i = mix::indexOf (d, trackId); i >= 0) d.tracks[(size_t) i].vca = v; });
    };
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
    if (const auto* t = session.getTrack (id))
    {
        m.addSeparator();
        const auto change = [&s = session, trackId = id] (const char* what, std::function<void (TrackData&)> f) { s.editTrack (trackId, f, what); };
        if (! t->isVca)
        {
            juce::PopupMenu outputs, vcas;
            outputs.addItem ("Master", true, t->output.isEmpty(), [&s = session, trackId = id] { s.setOutput (trackId, {}); });
            addBusItems (outputs, session, id, t->output, [&u = pluginUi, trackId = id] (const juce::String& bus)
            {
                if (const auto r = u.session.setOutput (trackId, bus); r.failed())
                    juce::NullCheckedInvocation::invoke (u.onProblem, r);
            });
            m.addSubMenu ("Output", outputs);

            vcas.addItem ("None", true, t->vca.isEmpty(), [joinVca] { joinVca ({}); });
            for (auto& v : session.getData().tracks)
                if (v.isVca)
                    vcas.addItem (v.name, true, t->vca == v.id, [joinVca, vca = v.id] { joinVca (vca); });
            vcas.addItem ("New VCA", [&s = session, joinVca] { if (const auto v = s.addVca(); v.isNotEmpty()) joinVca (v); });
            m.addSubMenu ("VCA", vcas);
            m.addItem ("Invert polarity", true, t->invert, [change] { change ("Polarity", [] (TrackData& track) { track.invert = ! track.invert; }); });
        }
        m.addItem ("Write automation", true, t->writeAutomation, [&s = session, trackId = id] { s.editTrack (trackId, [] (TrackData& d) { d.writeAutomation = ! d.writeAutomation; }); });
    }
    m.addSeparator();
    // Removing the track deletes this component, so run it after the menu has unwound.
    m.addItem ("Remove track (audio files are kept)", [&s = session, trackId = id]
               { juce::MessageManager::callAsync ([&s, trackId] { s.removeTrack (trackId); }); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (name));
}

//==============================================================================
ChannelStrip::ChannelStrip (PluginUi& p, juce::String trackId, int index)
    : TrackControls (p, trackId, index, juce::Slider::LinearVertical), rack (p, trackId), sends (p, trackId)
{
    addAndMakeVisible (rack);
    addAndMakeVisible (sends);
    output.setWantsKeyboardFocus (false);
    output.setTooltip ("Where this channel goes");
    output.setColour (juce::TextButton::buttonColourId, colours::field);
    output.onClick = [this]
    {
        const auto* t = session.getTrack (id);
        if (t == nullptr) return;
        juce::PopupMenu m;
        m.addItem ("Master", true, t->output.isEmpty(), [&s = session, trackId = id] { s.setOutput (trackId, {}); });
        addBusItems (m, session, id, t->output, [&u = pluginUi, trackId = id] (const juce::String& bus)
        {
            if (const auto r = u.session.setOutput (trackId, bus); r.failed())
                juce::NullCheckedInvocation::invoke (u.onProblem, r);
        });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (output));
    };
    addAndMakeVisible (output);
    polarity.setClickingTogglesState (true);
    polarity.setWantsKeyboardFocus (false);
    polarity.setTooltip ("Invert polarity");
    polarity.setColour (juce::TextButton::buttonOnColourId, colours::accent);
    polarity.onClick = [this] { session.editTrack (id, [this] (TrackData& t) { t.invert = polarity.getToggleState(); }, "Polarity"); };
    addAndMakeVisible (polarity);
    write.setVisible (true);
    if (const auto* t = session.getTrack (id))
    {
        isBus = t->isBus;
        isVca = t->isVca;
    }
    pan.setVisible (true);
    name.setJustificationType (juce::Justification::centred);
    name.setFont (juce::FontOptions (12.5f, juce::Font::bold));
    name.setColour (juce::Label::textColourId, colours::outline);
}

void ChannelStrip::refresh (const juce::StringArray& inputs, bool recording)
{
    TrackControls::refresh (inputs, recording);
    name.setColour (juce::Label::textColourId, colour.contrasting (0.95f));
    const auto* t = session.getTrack (id);
    if (t == nullptr)
        return;
    const auto* bus = session.getTrack (t->output);
    output.setButtonText (bus != nullptr ? bus->name : "Master");
    output.setEnabled (! recording);
    polarity.setToggleState (t->invert, juce::dontSendNotification);
    for (juce::Component* c : std::initializer_list<juce::Component*> { &rack, &sends, &output, &polarity, &pan })
        c->setVisible (! isVca);
}

void ChannelStrip::followAutomation()
{
    TrackControls::followAutomation();
    if (const auto* t = session.getTrack (id))
        for (auto& send : t->sends)
            if (session.isAutomated (id, "send:" + send.target))
                return sends.repaint();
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
    if (isBus || isVca)
        g.drawText (isBus ? "BUS" : "VCA", 6, 7, getWidth() - 14, 20, juce::Justification::centred);
}

void ChannelStrip::resized()
{
    auto r = getLocalBounds().withTrimmedRight (2);
    name.setBounds (r.removeFromBottom (24));
    r = r.withTrimmedTop (3).reduced (5, 4);
    input.setBounds (r.removeFromTop (20));
    r.removeFromTop (3);
    auto knobs = r.removeFromTop (34);
    polarity.setBounds (knobs.removeFromLeft (25).withSizeKeepingCentre (25, 20));
    write.setBounds (knobs.removeFromRight (25).withSizeKeepingCentre (25, 20));
    pan.setBounds (knobs.withSizeKeepingCentre (34, 34));
    r.removeFromTop (3);

    // Whatever this kind of channel has shares the width.
    auto buttons = r.removeFromTop (20);
    std::vector<juce::TextButton*> row { &mute };
    if (! isVca) row.push_back (&solo);
    if (! isVca && ! isBus) { row.push_back (&arm); row.push_back (&monitor); }
    const int w = buttons.getWidth() / (int) row.size();
    for (auto* b : row)
        b->setBounds (buttons.removeFromLeft (w));
    r.removeFromTop (3);

    // Room to list plugins and sends one per row, or a button for each side by side
    const int rows = (r.getHeight() - 25 - 210) / InsertRack::rowHeight;
    if (rows >= 5)
    {
        const int forSends = juce::jlimit (2, 5, rows / 3);
        rack.setBounds (r.removeFromTop (juce::jlimit (3, SessionController::maxInserts, rows - forSends) * InsertRack::rowHeight));
        r.removeFromTop (4);
        sends.setBounds (r.removeFromTop (forSends * SendRack::rowHeight));
    }
    else
    {
        auto both = r.removeFromTop (InsertRack::rowHeight);
        rack.setBounds (both.removeFromLeft (both.getWidth() / 2 - 1));
        both.removeFromLeft (2);
        sends.setBounds (both);
    }
    r.removeFromTop (3);
    output.setBounds (r.removeFromTop (20));
    r.removeFromTop (5);
    meter.setBounds (r.removeFromRight (13).withTrimmedBottom (20));
    gain.setBounds (r);
}

//==============================================================================
Console::Console (PluginUi& p) : pluginUi (p), session (p.session), masterRack (p, "master")
{
    TrackControls::setUpFader (master, juce::Slider::LinearVertical);
    master.setColour (juce::Slider::trackColourId, colours::accent);
    master.setTooltip ("Master level. Double-click for 0 dB.");
TrackControls::connect (master, session, "master", "gain");
    TrackControls::setUpWriteButton (masterWrite, session, "master");
    masterLane.setClickingTogglesState (true);
    masterLane.setWantsKeyboardFocus (false);
    masterLane.setColour (juce::TextButton::buttonOnColourId, colours::accent);
    masterLane.setTooltip ("Show the master's automation under the tracks");
    masterLane.onClick = [this] { session.editTrack ("master", [this] (TrackData& t) { t.shownLane = masterLane.getToggleState() ? "gain" : ""; }); };
    viewport.setViewedComponent (&holder, false);
    viewport.setScrollBarsShown (false, true);
    viewport.setScrollBarThickness (10);

    for (juce::Component* c : std::initializer_list<juce::Component*> { &viewport, &master, &masterMeter, &masterRack, &masterWrite, &masterLane })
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
    std::stable_sort (strips.begin(), strips.end(), [] (auto& a, auto& b) { return a->getGroup() < b->getGroup(); });
    resized();
}

void Console::setLarge (bool large)
{
    stripWidth = large ? 120 : 96;
    resized();
}

void Console::refresh (const juce::StringArray& inputs, bool recording)
{
    const auto& m = session.getData().master;
    masterWrite.setToggleState (m.writeAutomation, juce::dontSendNotification);
    masterLane.setToggleState (m.shownLane.isNotEmpty(), juce::dontSendNotification);
    masterRack.repaint();
    followAutomation();
    for (auto& s : strips)
        s->refresh (inputs, recording);
}

void Console::showLevels (const std::map<juce::String, Peaks>& byTrack, Peaks masterPeaks)
{
    for (auto& s : strips)
        if (const auto it = byTrack.find (s->getTrackId()); it != byTrack.end())
            s->showLevels (it->second);
    masterMeter.update (masterPeaks);
}

void Console::followAutomation()
{
    if (! master.isMouseButtonDown())
        master.setValue (session.getLiveValue ("master", "gain"), juce::dontSendNotification);
    for (auto& s : strips)
        s->followAutomation();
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
    auto top = m.removeFromTop (20);
    masterWrite.setBounds (top.removeFromRight (24));
    top.removeFromRight (3);
    masterLane.setBounds (top.removeFromRight (24));
    m.removeFromTop (4);
    const int rows = (m.getHeight() - 210) / InsertRack::rowHeight;
    masterRack.setBounds (m.removeFromTop (juce::jlimit (1, SessionController::maxInserts, rows) * InsertRack::rowHeight));
    m.removeFromTop (6);
    masterMeter.setBounds (m.removeFromRight (22).withTrimmedBottom (20));
    master.setBounds (m);

    viewport.setBounds (r);
    const int total = (int) strips.size() * stripWidth;
    holder.setSize (juce::jmax (1, total), r.getHeight() - (total > r.getWidth() ? viewport.getScrollBarThickness() : 0));
    for (size_t i = 0; i < strips.size(); ++i)
        strips[i]->setBounds ((int) i * stripWidth, 0, stripWidth, holder.getHeight());
}
} // namespace sf
