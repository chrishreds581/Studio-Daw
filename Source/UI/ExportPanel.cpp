#include "ExportPanel.h"

namespace sf
{
ExportPanel::ExportPanel (SessionController& s, juce::PropertiesFile& p, std::function<void (SessionController::ExportRequest)> start)
    : session (s), settings (p), onStart (std::move (start))
{
    name.setText (session.getFile().getFileNameWithoutExtension(), juce::dontSendNotification);
    name.setEditable (true);
    look::follow (name, juce::Label::backgroundColourId, [] { return colours::field; });
    addAndMakeVisible (name);

    const auto chosen = juce::StringArray::fromTokens (settings.getValue ("exportFormats", "WAV 24-bit"), "|", {});
    for (auto& f : ExportFormat::getAll())
    {
        formats.push_back (std::make_unique<juce::ToggleButton> (f.getName()));
        formats.back()->setToggleState (chosen.contains (f.getName()), juce::dontSendNotification);
    }
    mix.setToggleState (settings.getBoolValue ("exportMix", true), juce::dontSendNotification);
    tracks.setTooltip ("Each one includes its share of the reverbs and delays, and they add up to the mix.");
    groups.setTooltip ("Effect buses get stems of their own.");
    through.setTooltip ("Usually off. A compressor or maximizer reacts differently to one stem than to the whole mix.");
    tracks.onClick = [this] { if (tracks.getToggleState()) groups.setToggleState (false, juce::dontSendNotification); updateButton(); };
    groups.onClick = [this] { if (groups.getToggleState()) tracks.setToggleState (false, juce::dontSendNotification); updateButton(); };
    mix.onClick = [this] { updateButton(); };
    for (auto* b : { &mix, &tracks, &groups, &through }) addAndMakeVisible (b);
    for (auto& f : formats) { f->onClick = [this] { updateButton(); }; addAndMakeVisible (*f); }

    look::follow (go, juce::TextButton::buttonColourId, [] { return colours::accent.darker (0.3f); });
    go.onClick = [this]
    {
        juce::StringArray names;
        SessionController::ExportRequest r;
        for (size_t i = 0; i < formats.size(); ++i)
            if (formats[i]->getToggleState())
            {
                r.formats.push_back (ExportFormat::getAll()[i]);
                names.add (formats[i]->getButtonText());
            }
        settings.setValue ("exportFormats", names.joinIntoString ("|"));
        settings.setValue ("exportMix", mix.getToggleState());
        r.name = juce::File::createLegalFileName (name.getText()).trim();
        if (r.name.isEmpty()) r.name = "Song";
        using Stems = SessionController::ExportRequest::Stems;
        r.mix = mix.getToggleState();
        r.stems = tracks.getToggleState() ? Stems::tracks : groups.getToggleState() ? Stems::groups : Stems::none;
        r.stemsThroughMaster = through.getToggleState();

        chooser = std::make_unique<juce::FileChooser> ("Choose a folder for the exported files", juce::File (settings.getValue ("exportFolder", session.getFile().getParentDirectory().getFullPathName())));
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this, r] (const auto& c) mutable
        {
            r.folder = c.getResult();
            if (r.folder == juce::File())
                return;
            settings.setValue ("exportFolder", r.folder.getFullPathName());
            const auto start_ = onStart;
            if (auto* w = findParentComponentOfClass<juce::DialogWindow>())
                w->exitModalState (0);
            juce::MessageManager::callAsync ([start_, r] { start_ (r); });
        });
    };
    addAndMakeVisible (go);
    updateButton();
    setSize (430, 452);
}

void ExportPanel::updateButton()
{
    const bool what = mix.getToggleState() || tracks.getToggleState() || groups.getToggleState();
    go.setEnabled (what && std::any_of (formats.begin(), formats.end(), [] (auto& f) { return f->getToggleState(); }));
    through.setEnabled (tracks.getToggleState() || groups.getToggleState());
}

void ExportPanel::paint (juce::Graphics& g)
{
    g.setColour (colours::dimText);
    g.setFont (juce::FontOptions (12.5f, juce::Font::bold));
    g.drawText ("Name", 16, 12, 200, 18, juce::Justification::left);
    g.drawText ("What", 16, 70, 200, 18, juce::Justification::left);
    g.drawText ("Formats", 16, 206, 200, 18, juce::Justification::left);
    g.setFont (juce::FontOptions (12.0f));
    g.drawText ("Files are " + juce::String (session.getGrid().rate / 1000.0) + " kHz, like the session. Existing files with the same name are replaced.", 16, 376, getWidth() - 32, 18, juce::Justification::left);
}

void ExportPanel::resized()
{
    name.setBounds (16, 32, getWidth() - 32, 26);
    int y = 90;
    for (auto* b : { &mix, &tracks, &groups, &through }) { b->setBounds (b == &through ? 40 : 16, y, getWidth() - 60, 26); y += 27; }
    for (int i = 0; i < (int) formats.size(); ++i)
        formats[(size_t) i]->setBounds (16 + (i % 2) * 200, 228 + (i / 2) * 28, 190, 26);
    go.setBounds (getLocalBounds().removeFromBottom (54).reduced (16, 10));
}
} // namespace sf
