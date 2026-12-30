#include "ThemePanel.h"

namespace sf
{
static constexpr int scales[] = { 80, 90, 100, 110, 125, 150, 175, 200 };

/** The largest size, in percent, at which the main window still fits on the screen. */
static int largestScale()
{
    const auto& desktop = juce::Desktop::getInstance();
    const auto* display = desktop.getDisplays().getPrimaryDisplay();
    if (display == nullptr) return 200;
    const auto area = display->userBounds * desktop.getGlobalScaleFactor();
    return juce::jlimit (100, 200, (int) (100.0f * juce::jmin (area.getWidth() / 1160.0f, area.getHeight() / 680.0f)));
}

/** Changes the size of everything. Open windows grow or shrink with what is in them. */
static void setScale (int percent)
{
    auto& desktop = juce::Desktop::getInstance();
    const float next = (float) juce::jlimit (80, largestScale(), percent) * 0.01f;
    std::vector<std::pair<juce::Component::SafePointer<juce::TopLevelWindow>, juce::Rectangle<int>>> windows;
    for (int i = 0; i < juce::TopLevelWindow::getNumTopLevelWindows(); ++i)
        if (auto* w = juce::TopLevelWindow::getTopLevelWindow (i)) windows.push_back ({ w, w->getBounds() });
    desktop.setGlobalScaleFactor (next);
    const auto* display = desktop.getDisplays().getPrimaryDisplay();
    for (auto& [w, before] : windows)
        if (w != nullptr && display != nullptr)
            if (const auto* full = dynamic_cast<juce::ResizableWindow*> (w.getComponent()); full == nullptr || ! full->isFullScreen())
                w->setBounds (before.withPosition (w->getPosition()).constrainedWithin (display->userBounds.toNearestInt()));
}
static constexpr const char* ownName = "My Theme";

struct ThemePanel::Swatch final : public juce::Component, public juce::SettableTooltipClient, private juce::ChangeListener
{
    Swatch (ThemePanel& p, int i) : panel (p), slot (i) { setTooltip ("Click to change this colour"); }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds();
        const auto box = r.removeFromLeft (26).toFloat().reduced (1.0f, 2.0f);
        g.setColour (*Theme::getSlots()[(size_t) slot].live);
        g.fillRoundedRectangle (box, 3.0f);
        g.setColour (colours::dimText);
        g.drawRoundedRectangle (box, 3.0f, 1.0f);
        g.setColour (colours::text);
        g.setFont (juce::FontOptions (12.5f));
        g.drawText (Theme::getSlots()[(size_t) slot].name, r.withTrimmedLeft (7), juce::Justification::centredLeft);
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! contains (e.getPosition())) return;
        auto s = std::make_unique<juce::ColourSelector> (juce::ColourSelector::showColourAtTop | juce::ColourSelector::editableColour | juce::ColourSelector::showSliders | juce::ColourSelector::showColourspace);
        s->setCurrentColour (*Theme::getSlots()[(size_t) slot].live);
        s->setSize (260, 300);
        s->addChangeListener (this);
        juce::CallOutBox::launchAsynchronously (std::move (s), getScreenBounds().removeFromLeft (26), nullptr);
    }
    void changeListenerCallback (juce::ChangeBroadcaster* source) override
    {
        if (auto* s = dynamic_cast<juce::ColourSelector*> (source))
            panel.customise ([&] (Theme& t) { t.colour[(size_t) slot] = s->getCurrentColour().withAlpha (1.0f).getARGB(); });
    }
    ThemePanel& panel;
    const int slot;
};

ThemePanel::ThemePanel (juce::PropertiesFile& s) : settings (s)
{
    const auto add = [this] (const juce::String& name, std::function<void()> action)
    {
        themes.push_back (std::make_unique<juce::TextButton> (name));
        auto& b = *themes.back();
        b.setWantsKeyboardFocus (false);
        b.onClick = std::move (action);
        addAndMakeVisible (b);
    };
    for (auto& t : Theme::getBuiltIn())
        add (t.name, [this, &t] { use (t); });
    add (ownName, [this]
    {
        Theme own;
        if (Theme::fromJson (settings.getValue ("ownTheme"), own).wasOk()) use (own);
        else                                                              customise ([] (Theme&) {});
    });

    for (int i = 0; i < Theme::numColours; ++i)
    {
        swatches.push_back (std::make_unique<Swatch> (*this, i));
        addAndMakeVisible (*swatches.back());
    }

    const auto combo = [this] (juce::ComboBox& c, const juce::StringArray& items, const char* tip, std::function<void (int)> chosen)
    {
        c.addItemList (items, 1);
        c.setTooltip (tip);
        c.setWantsKeyboardFocus (false);
        c.onChange = [&c, chosen] { if (c.getSelectedId() > 0) chosen (c.getSelectedId() - 1); };
        addAndMakeVisible (c);
    };
    const juce::StringArray materials { "Silver", "Black", "Ivory", "Track colour" };
    combo (surface, { "Smooth", "Brushed metal", "Painted metal", "Leather" }, "What panels and channels are made of", [this] (int i) { customise ([i] (Theme& t) { t.surface = (Theme::Surface) i; }); });
    combo (caps, materials, "Fader caps", [this] (int i) { customise ([i] (Theme& t) { t.caps = (Theme::Material) i; }); });
    combo (knobs, materials, "Knobs", [this] (int i) { customise ([i] (Theme& t) { t.knobs = (Theme::Material) i; }); });
    combo (meters, { "LED segments", "Smooth bars" }, "Level meters", [this] (int i) { customise ([i] (Theme& t) { t.meters = (Theme::Meter) i; }); });
    juce::StringArray sizes;
    for (int x : scales) sizes.add (juce::String (x) + "%");
    combo (scale, sizes, "The size of everything, for 4K screens or tired eyes", [this] (int i)
    {
        settings.setValue ("interfaceScale", scales[i]);
        // After this click has finished, since the panel itself is about to change size
        juce::MessageManager::callAsync ([i] { setScale (scales[i]); });
    });

    for (auto [button, member] : { std::pair (&wood, &Theme::wood), std::pair (&vu, &Theme::vu), std::pair (&inputs, &Theme::showInputs), std::pair (&effects, &Theme::showEffects), std::pair (&outputs, &Theme::showOutputs) })
    {
        button->setWantsKeyboardFocus (false);
        button->onClick = [this, b = button, m = member] { const bool on = b->getToggleState(); customise ([on, m] (Theme& t) { t.*m = on; }); };
        addAndMakeVisible (button);
    }
    width.setSliderStyle (juce::Slider::LinearHorizontal);
    width.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    width.setRange (90, 180, 1);
    width.setTooltip ("Channel width on the Mix page");
    width.onValueChange = [this] { const int w = (int) width.getValue(); customise ([w] (Theme& t) { t.stripWidth = w; }); };
    addAndMakeVisible (width);

    load.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Open a 581 theme", juce::File(), "*.581theme");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const auto& c)
        {
            if (c.getResult() == juce::File()) return;
            Theme t;
            if (const auto r = Theme::fromJson (c.getResult().loadFileAsString(), t); r.failed())
                return onProblem (r);
            t.name = ownName;
            settings.setValue ("ownTheme", t.toJson());
            use (t);
        });
    };
    save.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Save this theme", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("My Theme.581theme"), "*.581theme");
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting, [this] (const auto& c)
        {
            if (c.getResult() != juce::File() && ! c.getResult().withFileExtension ("581theme").replaceWithText (look::current().toJson()))
                onProblem (juce::Result::fail ("The theme couldn't be saved there."));
        });
    };
    for (auto* b : { &load, &save })
    {
        b->setWantsKeyboardFocus (false);
        addAndMakeVisible (b);
    }
    look::broadcaster().addChangeListener (this);
    refresh();
    setSize (690, 500);
}

ThemePanel::~ThemePanel() { look::broadcaster().removeChangeListener (this); }
void ThemePanel::changeListenerCallback (juce::ChangeBroadcaster*) { refresh(); }

void ThemePanel::restore (juce::PropertiesFile& settings)
{
    Theme t;
    look::apply (Theme::fromJson (settings.getValue ("theme"), t).wasOk() ? t : Theme::getBuiltIn().front());
    setScale (settings.getIntValue ("interfaceScale", 100));
}

void ThemePanel::use (const Theme& t)
{
    settings.setValue ("theme", t.toJson());
    look::apply (t);
}

void ThemePanel::customise (const std::function<void (Theme&)>& change)
{
    auto t = look::current();
    t.name = ownName;
    change (t);
    if (t == look::current())
        return;
    settings.setValue ("ownTheme", t.toJson());
    use (t);
}

void ThemePanel::refresh()
{
    const auto& t = look::current();
    constexpr auto quiet = juce::dontSendNotification;
    for (auto& b : themes)
        b->setToggleState (b->getButtonText() == t.name, quiet);
    surface.setSelectedItemIndex ((int) t.surface, quiet);
    caps.setSelectedItemIndex ((int) t.caps, quiet);
    knobs.setSelectedItemIndex ((int) t.knobs, quiet);
    meters.setSelectedItemIndex ((int) t.meters, quiet);
    const auto now = std::find (std::begin (scales), std::end (scales), settings.getIntValue ("interfaceScale", 100));
    for (int i = 0; i < scale.getNumItems(); ++i)
        scale.setItemEnabled (scale.getItemId (i), scales[i] <= largestScale());          // the rest wouldn't fit this screen
    scale.setSelectedItemIndex (now != std::end (scales) ? (int) (now - std::begin (scales)) : 2, quiet);
    wood.setToggleState (t.wood, quiet);
    vu.setToggleState (t.vu, quiet);
    inputs.setToggleState (t.showInputs, quiet);
    effects.setToggleState (t.showEffects, quiet);
    outputs.setToggleState (t.showOutputs, quiet);
    width.setValue (t.stripWidth, quiet);
    repaint();
}

void ThemePanel::paint (juce::Graphics& g)
{
    look::drawPanel (g, getLocalBounds(), colours::panel, false);
    g.setColour (colours::dimText);
    g.setFont (juce::FontOptions (12.5f, juce::Font::bold));
    const auto label = [&] (const juce::String& text, int x, int y, int w = 150) { g.drawText (text, x, y, w, 20, juce::Justification::centredLeft); };
    label ("Themes", 16, 12);
    label ("Colours", 16, 104);
    label ("Hardware", 372, 104);
    label ("Mix page", 372, 290);
    label ("Everywhere", 372, 408);
    g.setFont (juce::FontOptions (12.5f));
    int y = 128;
    for (auto* t : { "Panels", "Fader caps", "Knobs", "Meters" }) { label (t, 372, y + 2); y += 29; }
    label ("Channel width", 372, 312);
    label ("Interface size", 372, 432);
}

void ThemePanel::resized()
{
    for (int i = 0; i < (int) themes.size(); ++i)
        themes[(size_t) i]->setBounds (16 + (i % 3) * 220, 34 + (i / 3) * 33, 214, 29);
    for (int i = 0; i < (int) swatches.size(); ++i)
        swatches[(size_t) i]->setBounds (16 + (i / 10) * 172, 128 + (i % 10) * 27, 166, 25);
    int y = 128;
    for (auto* c : { &surface, &caps, &knobs, &meters }) { c->setBounds (480, y, 194, 24); y += 29; }
    wood.setBounds (372, y + 4, 140, 26);
    vu.setBounds (520, y + 4, 140, 26);
    width.setBounds (480, 312, 194, 22);
    inputs.setBounds (372, 340, 140, 26);
    outputs.setBounds (520, 340, 140, 26);
    effects.setBounds (372, 368, 180, 26);
    scale.setBounds (480, 432, 100, 24);
    load.setBounds (16, getHeight() - 44, 130, 28);
    save.setBounds (152, getHeight() - 44, 140, 28);
}
} // namespace sf
