#include "RigEditor.h"

namespace sf::amps
{
namespace
{
constexpr int tileWidth = 104, tileHeight = 74, gap = 18;

juce::PropertiesFile::Options settingsOptions()
{
    juce::PropertiesFile::Options o;
    o.applicationName = "581 Amps settings";                 // apart from the file the app keeps its audio device in
    o.folderName = "581";
    o.filenameSuffix = "xml";
    o.osxLibrarySubFolder = "Application Support";
    return o;
}

juce::Colour colourFor (const juce::String& category)
{
    if (category.contains ("Guitar") && category.contains ("Modulation")) return juce::Colour (0xff8a63d8);
    if (category.contains ("Guitar") || category.contains ("Bass"))       return juce::Colour (0xffe0523f);
    if (category.contains ("Delay"))                                      return juce::Colour (0xff2fa8d8);
    if (category.contains ("Reverb"))                                     return juce::Colour (0xff2f7be0);
    if (category.contains ("EQ"))                                         return juce::Colour (0xff3fae6a);
    if (category.contains ("Dynamics"))                                   return juce::Colour (0xffe0a030);
    return juce::Colour (0xff8a9098);
}

juce::String groupFor (const juce::PluginDescription& d)
{
    if (d.category.contains ("Mastering"))                                  return "Mastering";
    if (d.category.contains ("Guitar") || d.category.contains ("Bass"))
        return d.name.contains ("Amp") || d.name.contains ("Rig") || d.name.contains ("Cabinet") ? "Amps and cabinets" : "Pedals";
    if (d.category.contains ("EQ"))                                         return "EQ";
    if (d.category.contains ("Dynamics"))                                   return "Compressors and gates";
    return "Delay and reverb";
}
} // namespace

Shared::Shared() : settings (settingsOptions()) {}
Shared::~Shared() { settings.saveIfNeeded(); look::release(); }

//==============================================================================
ChainView::ChainView (RigProcessor& r) : rig (r)
{
    setWantsKeyboardFocus (true);
    setTitle ("Signal chain");
}

juce::Rectangle<float> ChainView::tile (int i) const
{
    return { 16.0f + (float) (i * (tileWidth + gap)), 12.0f, i == (int) rig.getBlocks().size() ? 44.0f : (float) tileWidth, (float) tileHeight };
}

int ChainView::indexAt (juce::Point<float> p) const
{
    const int count = (int) rig.getBlocks().size();
    for (int i = 0; i <= (count < RigProcessor::most ? count : count - 1); ++i)
        if (tile (i).contains (p)) return i;
    return -1;
}

void ChainView::select (int i)
{
    selected = juce::jlimit (-1, (int) rig.getBlocks().size() - 1, i);
    if (onSelect != nullptr) onSelect (selected);
    repaint();
}

void ChainView::paint (juce::Graphics& g)
{
    const auto& blocks = rig.getBlocks();
    const int count = (int) blocks.size();
    const float middle = tile (0).getCentreY();
    g.setColour (colours::dimText.withAlpha (0.55f));
    g.fillRect (0.0f, middle - 1.0f, tile (count).getX(), 2.0f);

    const auto draw = [&] (int i, juce::Rectangle<float> r, float alpha)
    {
        const auto& b = blocks[(size_t) i];
        const bool on = rig.isOn (i);
        const auto tint = colourFor (b.category);
        g.setColour (colours::panelLight.withAlpha (alpha));
        g.fillRoundedRectangle (r, 6.0f);
        {
            const juce::Graphics::ScopedSaveState state (g);
            juce::Path top;
            top.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), 22.0f, 6.0f, 6.0f, true, true, false, false);
            g.setColour ((on ? tint : colours::control).withAlpha (alpha));
            g.fillPath (top);
        }
        g.setColour (i == selected ? colours::accent : colours::outline.withAlpha (alpha));
        g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, i == selected ? 2.4f : 1.0f);
        const auto lamp = r.withHeight (22.0f).removeFromRight (24.0f).withSizeKeepingCentre (10.0f, 10.0f);
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.fillEllipse (lamp.expanded (2.0f));
        g.setColour (on ? juce::Colour (0xffa8ff9a) : juce::Colour (0xff3a3d42));
        g.fillEllipse (lamp);
        g.setColour (on ? colours::text : colours::dimText);
        g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
        g.drawFittedText (b.name, r.withTrimmedTop (24.0f).reduced (6.0f, 2.0f).toNearestInt(), juce::Justification::centred, 2, 0.8f);
    };

    for (int i = 0; i < count; ++i)
        if (i != dragging || ! moved) draw (i, tile (i), 1.0f);
    if (dragging >= 0 && moved)
    {
        const float x = tile (target).getX() + (target > dragging ? (float) tileWidth + (float) gap * 0.5f : -(float) gap * 0.5f);
        g.setColour (colours::accent);
        g.fillRoundedRectangle (x - 2.0f, tile (0).getY() - 4.0f, 4.0f, (float) tileHeight + 8.0f, 2.0f);
        draw (dragging, tile (dragging).withX (dragX - grabbed), 0.75f);
    }

    if (count < RigProcessor::most)
    {
        const auto r = tile (count);
        g.setColour (colours::control);
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (colours::text);
        g.setFont (juce::FontOptions (26.0f));
        g.drawText ("+", r, juce::Justification::centred);
        if (count == 0)
        {
            g.setColour (colours::dimText);
            g.setFont (juce::FontOptions (14.0f));
            g.drawText ("Add an amp or effect", r.translated (56.0f, 0.0f).withWidth (260.0f), juce::Justification::centredLeft);
        }
    }
}

juce::String ChainView::getTooltip()
{
    const auto p = getMouseXYRelative().toFloat();
    const int i = indexAt (p), count = (int) rig.getBlocks().size();
    if (i < 0 || dragging >= 0) return {};
    if (i == count) return "Add an amp or effect";
    return light (i).contains (p) ? (rig.isOn (i) ? "Switch off" : "Switch on") : "Click to open, drag to move, right-click for more";
}

void ChainView::mouseMove (const juce::MouseEvent& e) { setMouseCursor (indexAt (e.position) >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor); }

void ChainView::mouseDown (const juce::MouseEvent& e)
{
    const int i = indexAt (e.position), count = (int) rig.getBlocks().size();
    moved = false;
    dragging = -1;
    if (i < 0) return;
    if (i == count) return showAddMenu (count, localAreaToGlobal (tile (i).toNearestInt()));
    if (e.mods.isPopupMenu()) { select (i); return showBlockMenu (i); }
    if (light (i).contains (e.position)) { rig.setOn (i, ! rig.isOn (i)); return repaint(); }
    select (i);
    dragging = target = i;
    grabbed = e.position.x - tile (i).getX();
}

void ChainView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging < 0 || (! moved && e.getDistanceFromDragStart() < 6)) return;
    moved = true;
    dragX = e.position.x;
    target = juce::jlimit (0, (int) rig.getBlocks().size() - 1, (int) std::floor ((e.position.x - grabbed + (float) (tileWidth + gap) * 0.5f - 16.0f) / (float) (tileWidth + gap)));
    repaint();
}

void ChainView::mouseUp (const juce::MouseEvent&)
{
    const int from = std::exchange (dragging, -1);
    if (from >= 0 && moved && target != from)
    {
        rig.move (from, target);
        select (target);
    }
    moved = false;
    repaint();
}

bool ChainView::keyPressed (const juce::KeyPress& k)
{
    const int count = (int) rig.getBlocks().size();
    if (selected < 0 || count == 0) return false;
    if (k == juce::KeyPress::leftKey || k == juce::KeyPress::rightKey) { select (juce::jlimit (0, count - 1, selected + (k == juce::KeyPress::leftKey ? -1 : 1))); return true; }
    if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) { rig.remove (selected); select (juce::jmin (selected, count - 2)); return true; }
    if (k == juce::KeyPress::returnKey) { rig.setOn (selected, ! rig.isOn (selected)); repaint(); return true; }
    return false;
}

void ChainView::showAddMenu (int at, juce::Rectangle<int> area)
{
    juce::PopupMenu m;
    m.setLookAndFeel (&getLookAndFeel());
    for (auto* group : { "Amps and cabinets", "Pedals", "Delay and reverb", "EQ", "Compressors and gates", "Mastering" })
    {
        m.addSectionHeader (group);
        for (auto& d : RigProcessor::getKinds())
            if (groupFor (d) == group)
                m.addItem (d.name.fromFirstOccurrenceOf ("581 ", false, false), [safe = juce::Component::SafePointer<ChainView> (this), at, kind = d.fileOrIdentifier]
                {
                    if (safe != nullptr && safe->rig.add (kind, at)) safe->select (at);
                });
    }
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (area).withMinimumWidth (200).withMinimumNumColumns (2));
}

void ChainView::showBlockMenu (int i)
{
    const int count = (int) rig.getBlocks().size();
    const juce::Component::SafePointer<ChainView> safe (this);
    const auto area = localAreaToGlobal (tile (i).toNearestInt());
    juce::PopupMenu m;
    m.setLookAndFeel (&getLookAndFeel());
    m.addItem (rig.isOn (i) ? "Switch off" : "Switch on", [safe, i] { if (safe != nullptr) { safe->rig.setOn (i, ! safe->rig.isOn (i)); safe->repaint(); } });
    m.addSeparator();
    m.addItem ("Move left", i > 0, false, [safe, i] { if (safe != nullptr) { safe->rig.move (i, i - 1); safe->select (i - 1); } });
    m.addItem ("Move right", i + 1 < count, false, [safe, i] { if (safe != nullptr) { safe->rig.move (i, i + 1); safe->select (i + 1); } });
    m.addSeparator();
    m.addItem ("Add before...", count < RigProcessor::most, false, [safe, i, area] { if (safe != nullptr) safe->showAddMenu (i, area); });
    m.addItem ("Add after...", count < RigProcessor::most, false, [safe, i, area] { if (safe != nullptr) safe->showAddMenu (i + 1, area); });
    m.addSeparator();
    m.addItem ("Remove", [safe, i] { if (safe != nullptr) { safe->rig.remove (i); safe->select (juce::jmin (i, (int) safe->rig.getBlocks().size() - 1)); } });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (area));
}

//==============================================================================
void LevelBar::timerCallback()
{
    bool changed = false;
    for (int c = 0; c < 2; ++c)
    {
        const float peak = rig.takePeak (ofOutput, c), now = juce::jmax (juce::Decibels::gainToDecibels (peak, -60.0f), level[c] - 1.6f, -60.0f);
        if (peak >= 1.0f) clipped = 45;
        changed = changed || std::abs (now - level[c]) > 0.05f;
        level[c] = now;
    }
    if (clipped > 0) { --clipped; changed = true; }
    if (changed) repaint();
}

void LevelBar::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    const auto lamp = r.removeFromRight (10.0f);
    r.removeFromRight (3.0f);
    g.setColour (clipped > 0 ? colours::meterHigh : colours::meterBack);
    g.fillRoundedRectangle (lamp, 2.0f);
    for (int c = 0; c < 2; ++c)
    {
        const auto bar = r.withHeight (r.getHeight() * 0.5f - 1.0f).translated (0.0f, c == 0 ? 0.0f : r.getHeight() * 0.5f + 1.0f);
        g.setColour (colours::meterBack);
        g.fillRoundedRectangle (bar, 1.5f);
        const float part = juce::jlimit (0.0f, 1.0f, (level[c] + 60.0f) / 60.0f);
        juce::ColourGradient fill (colours::meterLow, bar.getX(), 0, colours::meterHigh, bar.getRight(), 0, false);
        fill.addColour (0.70, colours::meterLow);
        fill.addColour (0.88, colours::meterMid);
        g.setGradientFill (fill);
        g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * part), 1.5f);
    }
}

//==============================================================================
RigEditor::RigEditor (RigProcessor& r) : AudioProcessorEditor (r), rig (r), inMeter (r, false), outMeter (r, true), chain (r)
{
    setLookAndFeel (&shared->style);
    const auto put = [this] (juce::Component& c, const char* tip = nullptr)
    {
        addAndMakeVisible (c);
        if (auto* t = dynamic_cast<juce::SettableTooltipClient*> (&c); t != nullptr && tip != nullptr) t->setTooltip (tip);
    };
    put (rigs, "Choose a whole rig");
    put (previous, "Previous rig");
    put (next, "Next rig");
    put (saveButton, "Save everything here as one file, with its amps and cabinets inside it");
    put (openButton, "Open a rig somebody sent you");
    put (tunerButton, "Tune up. The sound is muted if you choose Mute output.");
    put (source, "Which input your guitar is plugged into");
    put (input, "Turn up until hard picking nearly reaches the top");
    put (output);
    put (tempo, "For delays and modulation when no DAW is setting the tempo");
    put (tapButton, "Tap in time");
    put (inMeter);
    put (outMeter);
    put (message);
    for (auto* l : { &inputLabel, &outputLabel, &tempoLabel })
    {
        put (*l);
        l->setFont (juce::FontOptions (12.0f));
        l->setJustificationType (juce::Justification::centredRight);
    }
    message.setFont (juce::FontOptions (13.0f));
    message.setJustificationType (juce::Justification::centred);
    message.setInterceptsMouseClicks (false, false);

    source.addItemList (rig.source->choices, 1);
    for (auto [slider, parameter, suffix] : { std::tuple (&input, rig.input, " dB"), std::tuple (&output, rig.output, " dB"), std::tuple (&tempo, rig.tempo, " bpm") })
    {
        slider->setSliderStyle (juce::Slider::LinearHorizontal);
        slider->setTextBoxStyle (juce::Slider::TextBoxRight, false, 66, 20);
        slider->setDoubleClickReturnValue (true, parameter->convertFrom0to1 (static_cast<juce::AudioProcessorParameter*> (parameter)->getDefaultValue()));
        auto link = std::make_unique<juce::SliderParameterAttachment> (*parameter, *slider);
        slider->textFromValueFunction = [unit = juce::String (suffix)] (double v) { return juce::String (v, 1) + unit; };
        slider->valueFromTextFunction = [] (const juce::String& s) { return s.getDoubleValue(); };
        slider->updateText();
        (slider == &input ? inputLink : slider == &output ? outputLink : tempoLink) = std::move (link);
    }
    sourceLink = std::make_unique<juce::ComboBoxParameterAttachment> (*rig.source, source);

    rigs.onChange = [this] { pickRig(); };
    previous.onClick = [this] { stepRig (-1); };
    next.onClick = [this] { stepRig (1); };
    saveButton.onClick = [this] { save(); };
    openButton.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Open a rig", RigProcessor::getRigFolder(), juce::String ("*") + RigProcessor::rigExtension);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const auto& f) { if (f.getResult() != juce::File()) open (f.getResult()); });
    };
    tunerButton.setClickingTogglesState (true);
    tunerButton.onClick = [this] { showTuner (tunerButton.getToggleState()); };
    tapButton.setTriggeredOnMouseDown (true);
    tapButton.onClick = [this] { tap(); };

    chain.onSelect = [this] (int i) { openBlock (i); };
    chainPort.setViewedComponent (&chain, false);
    chainPort.setScrollBarsShown (false, true);
    chainPort.setScrollBarThickness (10);
    blockPort.setViewedComponent (&holder, false);
    blockPort.setScrollBarThickness (12);
    put (chainPort);
    put (blockPort);

    refreshRigs();
    setResizable (true, true);
    setResizeLimits (820, 480, 2400, 1600);
    setSize (juce::jlimit (820, 2400, shared->settings.getIntValue ("width", 980)), juce::jlimit (480, 1600, shared->settings.getIntValue ("height", 740)));
    // Open on the amp, which is what people reach for first.
    int amp = 0;
    const auto& blocks = rig.getBlocks();
    for (int i = (int) blocks.size(); --i >= 0;)
        if (blocks[(size_t) i].kind == "581:amp" || blocks[(size_t) i].kind == "581:dualamp" || blocks[(size_t) i].kind == "581:bass") amp = i;
    seen = rig.getVersion();
    chain.select (amp);
    resized();
    startTimerHz (15);
}

RigEditor::~RigEditor()
{
    tunerPanel.reset();
    controls.reset();
    setLookAndFeel (nullptr);
    rig.editorBeingDeleted (this);
}

void RigEditor::say (const juce::String& text)
{
    message.setText (text, juce::dontSendNotification);
    messageTicks = 90;
}

void RigEditor::timerCallback()
{
    if (messageTicks > 0 && --messageTicks == 0) message.setText ({}, juce::dontSendNotification);
    if (seen != rig.getVersion())                            // the DAW loaded something, or blocks moved
    {
        seen = rig.getVersion();
        refreshRigs();
        const auto& blocks = rig.getBlocks();
        int at = juce::jmin (chain.getSelected(), (int) blocks.size() - 1);
        for (int i = 0; i < (int) blocks.size(); ++i)
            if (blocks[(size_t) i].slot == opened) at = i;
        chain.select (at < 0 && ! blocks.empty() ? 0 : at);
        resized();
    }
    chain.repaint();
}

void RigEditor::openBlock (int i)
{
    const auto& blocks = rig.getBlocks();
    const auto wanted = juce::isPositiveAndBelow (i, (int) blocks.size()) ? blocks[(size_t) i].slot : nullptr;
    if (wanted != opened || (wanted != nullptr && controls == nullptr))
    {
        controls.reset();
        opened = wanted;
        if (opened != nullptr)
        {
            controls.reset (opened->getPlugin().createEditorAndMakeActive());
            if (controls != nullptr) holder.addAndMakeVisible (*controls);
        }
        resized();
    }
    if (juce::isPositiveAndBelow (i, (int) blocks.size()))
    {
        const auto t = chain.tile (i).toNearestInt();
        const int x = chainPort.getViewPositionX(), w = chainPort.getMaximumVisibleWidth();
        if (t.getX() - 16 < x) chainPort.setViewPosition (t.getX() - 16, 0);
        else if (t.getRight() + 64 > x + w) chainPort.setViewPosition (t.getRight() + 64 - w, 0);
    }
}

void RigEditor::refreshRigs()
{
    files.clear();
    for (auto& f : RigProcessor::getRigFolder().findChildFiles (juce::File::findFiles, false, juce::String ("*") + RigProcessor::rigExtension)) files.push_back (f);
    std::sort (files.begin(), files.end(), [] (auto& a, auto& b) { return a.getFileName().compareNatural (b.getFileName()) < 0; });
    rigs.clear (juce::dontSendNotification);
    int id = 1, chosen = 0;
    if (! files.empty())
    {
        rigs.addSectionHeading ("Your rigs");
        for (int i = 0; i < (int) files.size(); ++i)
        {
            const auto name = files[(size_t) i].getFileNameWithoutExtension();
            rigs.addItem (name, 1000 + i);
            if (chosen == 0 && name == rig.getRigName()) chosen = 1000 + i;
        }
    }
    rigs.addSectionHeading ("581 rigs");
    for (auto& name : RigProcessor::getFactoryRigs())
    {
        if (chosen == 0 && name == rig.getRigName()) chosen = id;
        rigs.addItem (name, id++);
    }
    rigs.setSelectedId (chosen, juce::dontSendNotification);
    if (chosen == 0) rigs.setText (rig.getRigName(), juce::dontSendNotification);
}

void RigEditor::pickRig()
{
    const int id = rigs.getSelectedId();
    if (id >= 1000 && id - 1000 < (int) files.size()) open (juce::File (files[(size_t) (id - 1000)]));
    else if (id > 0 && id < 1000)                     rig.loadFactoryRig (id - 1);
}

void RigEditor::stepRig (int by)
{
    if (rigs.getNumItems() == 0) return;
    const int now = rigs.getSelectedItemIndex();
    rigs.setSelectedItemIndex (now < 0 ? 0 : (now + by + rigs.getNumItems()) % rigs.getNumItems());
}

void RigEditor::open (const juce::File& f)
{
    if (const auto r = rig.loadRig (f); r.failed()) say (r.getErrorMessage());
    refreshRigs();
}

void RigEditor::save()
{
    const auto folder = RigProcessor::getRigFolder();
    folder.createDirectory();
    chooser = std::make_unique<juce::FileChooser> ("Save this rig", folder.getChildFile (juce::File::createLegalFileName (rig.getRigName().isEmpty() ? "My rig" : rig.getRigName()) + RigProcessor::rigExtension),
                                                   juce::String ("*") + RigProcessor::rigExtension);
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting, [this] (const auto& f)
    {
        if (f.getResult() == juce::File()) return;
        const auto file = f.getResult().withFileExtension (RigProcessor::rigExtension);
        const auto r = rig.saveRig (file);
        say (r.wasOk() ? "Saved " + file.getFileNameWithoutExtension() : r.getErrorMessage());
        refreshRigs();
    });
}

bool RigEditor::isInterestedInFileDrag (const juce::StringArray& f) { return f.size() == 1 && juce::File (f[0]).hasFileExtension (juce::String (RigProcessor::rigExtension) + ";.nam"); }

void RigEditor::filesDropped (const juce::StringArray& f, int, int)
{
    const juce::File file (f[0]);
    if (! file.hasFileExtension ("nam")) return open (file);
    // Dropped anywhere else than on a side: use the first dual amp, adding one if there isn't any.
    const auto find = [this] { const auto& b = rig.getBlocks(); for (int i = 0; i < (int) b.size(); ++i) if (b[(size_t) i].kind == "581:dualamp") return i; return -1; };
    if (find() < 0) rig.add ("581:dualamp", chain.getSelected() + 1);
    if (const int i = find(); i >= 0)
    {
        if (const auto r = effects::loadDualAmp (rig.getBlocks()[(size_t) i].slot->getPlugin(), 0, file); r.failed()) say (r.getErrorMessage());
        chain.select (i);
    }
    else say ("The rig is full. Remove a block to make room.");
}

void RigEditor::showTuner (bool show)
{
    tunerPanel.reset();
    if (show)
    {
        tunerPanel = std::make_unique<TunerPanel> (rig.tuner, [this] { return rig.getSampleRate(); }, shared->settings);
        tunerPanel->setInputs ({ "Guitar" }, 0);
        addAndMakeVisible (*tunerPanel);
    }
    blockPort.setVisible (! show);
    resized();
    repaint();
}

void RigEditor::tap()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (! taps.empty() && now - taps.back() > 2000.0) taps.clear();
    taps.push_back (now);
    if (taps.size() > 6) taps.erase (taps.begin());
    if (taps.size() > 1)
        rig.tempo->setValueNotifyingHost (rig.tempo->convertTo0to1 (juce::jlimit (40.0f, 260.0f, (float) (60000.0 * (double) (taps.size() - 1) / (taps.back() - taps.front())))));
}

void RigEditor::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
    look::drawPanel (g, getLocalBounds().removeFromTop (50), colours::panel);
    look::drawPanel (g, getLocalBounds().removeFromBottom (44), colours::panel);
    g.setColour (colours::text);
    g.setFont (juce::FontOptions (22.0f, juce::Font::bold));
    g.drawText ("581", 16, 0, 46, 50, juce::Justification::centredLeft);
    g.setColour (colours::accent);
    g.drawText ("AMPS", 60, 0, 80, 50, juce::Justification::centredLeft);
    g.setColour (colours::lane);
    g.fillRect (0, 50, getWidth(), 110);
    if (rig.getBlocks().empty() && tunerPanel == nullptr)
    {
        g.setColour (colours::dimText);
        g.setFont (juce::FontOptions (15.0f));
        g.drawText ("Press + to add an amp or effect, or choose a rig above.", getLocalBounds().withTrimmedTop (160).withTrimmedBottom (44), juce::Justification::centred);
    }
}

void RigEditor::resized()
{
    if (seen >= 0)                                           // once it has settled
    {
        shared->settings.setValue ("width", getWidth());
        shared->settings.setValue ("height", getHeight());
    }
    auto r = getLocalBounds();
    auto top = r.removeFromTop (50).reduced (12, 11);
    top.removeFromLeft (130);
    tunerButton.setBounds (top.removeFromRight (72));
    top.removeFromRight (16);
    tapButton.setBounds (top.removeFromRight (46));
    tempo.setBounds (top.removeFromRight (170));
    tempoLabel.setBounds (top.removeFromRight (52));
    previous.setBounds (top.removeFromLeft (28));
    top.removeFromLeft (4);
    openButton.setBounds (top.removeFromRight (70));
    top.removeFromRight (4);
    saveButton.setBounds (top.removeFromRight (76));
    top.removeFromRight (4);
    next.setBounds (top.removeFromRight (28));
    top.removeFromRight (4);
    rigs.setBounds (top);

    auto bottom = r.removeFromBottom (44).reduced (12, 10);
    auto left = bottom.removeFromLeft (bottom.getWidth() / 2 - 8), right = bottom.withTrimmedLeft (16);
    source.setBounds (left.removeFromLeft (92));
    inputLabel.setBounds (left.removeFromLeft (46));
    inMeter.setBounds (left.removeFromRight (juce::jmax (70, left.getWidth() - 200)).reduced (4, 4));
    input.setBounds (left);
    outMeter.setBounds (right.removeFromRight (juce::jmax (70, right.getWidth() - 260)).reduced (4, 4));
    outputLabel.setBounds (right.removeFromLeft (54));
    output.setBounds (right);

    chainPort.setBounds (r.removeFromTop (110));
    chain.setSize (juce::jmax (chainPort.getWidth(), (int) chain.tile ((int) rig.getBlocks().size()).getRight() + 16), 98);
    message.setBounds (r.withHeight (22));
    if (tunerPanel != nullptr) tunerPanel->setBounds (r.withSizeKeepingCentre (juce::jmin (r.getWidth(), 460), juce::jmin (r.getHeight(), 330)));
    blockPort.setBounds (r);
    if (controls != nullptr)
    {
        const int w = controls->getWidth(), h = controls->getHeight();
        const bool tall = h + 24 > r.getHeight(), wide = w + 24 > r.getWidth();
        holder.setSize (juce::jmax (w + 24, r.getWidth() - (tall ? 12 : 0)), juce::jmax (h + 24, r.getHeight() - (wide ? 12 : 0)));
        controls->setTopLeftPosition ((holder.getWidth() - w) / 2, juce::jmax (12, juce::jmin (24, (holder.getHeight() - h) / 2)));
    }
    else holder.setSize (0, 0);
}
} // namespace sf::amps
