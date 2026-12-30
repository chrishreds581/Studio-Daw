#include "TunerWindow.h"

namespace sf
{
static const juce::Colour inTune { 0xff3fd07f };

TunerPanel::TunerPanel (AudioEngine& e, juce::PropertiesFile& s) : engine (e), settings (s)
{
    input.setTooltip ("The input to listen to");
    input.setTextWhenNothingSelected ("No input");
    input.onChange = [this] { picked = true; engine.tuner.channel.store (input.getSelectedId() - 1); };
    int id = 1;
    for (auto& t : getTunings()) tuning.addItem (t.name, id++);
    tuning.setTooltip ("Pick a tuning to be shown each string's target");
    tuning.setSelectedId (juce::jlimit (1, id - 1, settings.getIntValue ("tuning", 1)), juce::dontSendNotification);
    tuning.onChange = [this] { settings.setValue ("tuning", tuning.getSelectedId()); repaint(); };
    reference.setSliderStyle (juce::Slider::IncDecButtons);
    reference.setRange (415.0, 466.0, 0.5);
    reference.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 84, 24);
    reference.setTextValueSuffix (" Hz");
    reference.setTooltip ("The pitch of A. 440 unless you're matching a recording.");
    reference.setValue (settings.getDoubleValue ("tunerReference", 440.0), juce::dontSendNotification);
    reference.onValueChange = [this] { settings.setValue ("tunerReference", reference.getValue()); };
    reference.setDoubleClickReturnValue (true, 440.0);
    mute.setClickingTogglesState (true);
    look::follow (mute, juce::TextButton::buttonOnColourId, [] { return colours::mute; });
    mute.setTooltip ("Silences everything 581 plays while you tune");
    mute.onClick = [this] { engine.tuner.muteOutput.store (mute.getToggleState()); };
    for (juce::Component* c : std::initializer_list<juce::Component*> { &input, &tuning, &reference, &mute })
        addAndMakeVisible (c);
    setSize (460, 330);
    startTimerHz (25);
}

TunerPanel::~TunerPanel()
{
    engine.tuner.channel.store (-1);
    engine.tuner.muteOutput.store (false);
}

void TunerPanel::setInputs (const juce::StringArray& names, int preferred)
{
    if (names == shownInputs && input.getSelectedId() > 0)
        return;
    shownInputs = names;
    const int before = picked ? input.getSelectedId() : 0;
    input.clear (juce::dontSendNotification);
    int first = 0;
    for (int i = 0; i < names.size(); ++i)
        if (names[i].isNotEmpty())
        {
            input.addItem (names[i], i + 1);
            if (first == 0) first = i + 1;
        }
    const auto usable = [&] (int id) { return id > 0 && names[id - 1].isNotEmpty(); };
    const int use = usable (before) ? before : usable (preferred + 1) ? preferred + 1 : first;
    input.setSelectedId (use, juce::dontSendNotification);
    engine.tuner.channel.store (use - 1);
}

void TunerPanel::timerCallback()
{
    const double rate = engine.getSampleRate();
    if (rate <= 0.0)
        return;
    if (! juce::approximatelyEqual (rate, detectorRate))
    {
        detectorRate = rate;
        detector = std::make_unique<PitchDetector> (rate);
        recent.assign ((size_t) detector->getWindow(), 0.0f);
    }

    const bool fresh = engine.tuner.readLatest (recent);
    const auto found = fresh ? detector->analyse (recent.data()) : PitchDetector::Result();
    if (found.hz > 0.0)
    {
        // A jump to another note starts afresh; otherwise the median of a few ignores stray readings.
        if (! readings.empty() && std::abs (std::log2 (found.hz / readings.back())) > 0.04 && silentTicks == 0)
            readings.clear();
        readings.push_back (found.hz);
        if (readings.size() > 5) readings.erase (readings.begin());
        auto sorted = readings;
        std::sort (sorted.begin(), sorted.end());
        hz = sorted[sorted.size() / 2];
        silentTicks = 0;

        const double a4 = reference.getValue();
        note = NoteName::from (hz, a4);
        target = -1;
        double off = note.cents;
        const auto& keys = getTunings()[(size_t) juce::jmax (0, tuning.getSelectedId() - 1)].keys;
        double nearest = 1.0e9;
        for (int i = 0; i < (int) keys.size(); ++i)
            if (const double c = 1200.0 * std::log2 (hz / NoteName::toHz (keys[(size_t) i], a4)); std::abs (c) < nearest)
            {
                nearest = std::abs (c);
                off = c;
                target = i;
            }
        cents = readings.size() < 3 ? off : cents + (off - cents) * 0.4;
        repaint();
    }
    else if (++silentTicks == 25)
    {
        readings.clear();
        repaint();
    }
}

void TunerPanel::paint (juce::Graphics& g)
{
    g.fillAll (colours::panel);
    auto r = getLocalBounds().reduced (16).withTrimmedBottom (72);
    const bool live = silentTicks < 25;
    const bool good = live && std::abs (cents) < 2.0;
    const auto ink = ! live ? colours::dimText : good ? inTune : colours::text;
    const double a4 = reference.getValue();
    const auto& keys = getTunings()[(size_t) juce::jmax (0, tuning.getSelectedId() - 1)].keys;

    auto top = r.removeFromTop (96);
    g.setColour (ink);
    g.setFont (juce::FontOptions (78.0f, juce::Font::bold));
    juce::String shown = "-";
    if (live)
        shown = target >= 0 ? NoteName::from (NoteName::toHz (keys[(size_t) target], a4), a4).name : note.name;
    g.drawText (shown, top, juce::Justification::centred);
    g.setFont (juce::FontOptions (13.0f));
    g.setColour (colours::dimText);
    if (live)
    {
        g.drawText (juce::String (hz, 2) + " Hz", top, juce::Justification::bottomRight);
        g.drawText (good ? "In tune" : juce::String (std::abs (cents), 1) + " cents " + (cents < 0 ? "flat: tune up" : "sharp: tune down"), top, juce::Justification::bottomLeft);
    }

    r.removeFromTop (10);
    const auto bar = r.removeFromTop (46).toFloat();
    g.setColour (colours::field);
    g.fillRoundedRectangle (bar, 4.0f);
    const auto xFor = [&] (double c) { return bar.getCentreX() + (float) (juce::jlimit (-50.0, 50.0, c) / 50.0) * (bar.getWidth() * 0.5f - 10.0f); };
    g.setColour (inTune.withAlpha (good ? 0.55f : 0.18f));
    g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xFor (-2.0), bar.getY(), xFor (2.0), bar.getBottom()));
    for (int c = -50; c <= 50; c += 10)
    {
        const float h = c == 0 ? bar.getHeight() : c % 50 == 0 ? 22.0f : 12.0f;
        g.setColour (colours::dimText.withAlpha (0.6f));
        g.fillRect (xFor (c) - 0.5f, bar.getBottom() - h, 1.0f, h);
    }
    if (live)
    {
        g.setColour (good ? inTune : colours::solo);
        g.fillRoundedRectangle (juce::Rectangle<float> (6.0f, bar.getHeight() - 4.0f).withCentre ({ xFor (cents), bar.getCentreY() }), 3.0f);
    }

    r.removeFromTop (14);
    if (! keys.empty())
    {
        const float w = (float) r.getWidth() / (float) keys.size();
        for (int i = 0; i < (int) keys.size(); ++i)
        {
            const auto cell = juce::Rectangle<float> ((float) r.getX() + w * (float) i, (float) r.getY(), w, 40.0f).reduced (3.0f, 0.0f);
            const bool on = live && i == target;
            g.setColour (on ? (good ? inTune : colours::accent) : colours::control);
            g.fillRoundedRectangle (cell, 4.0f);
            const auto n = NoteName::from (NoteName::toHz (keys[(size_t) i], a4), a4);
            g.setColour (on ? colours::outline : colours::text);
            g.setFont (juce::FontOptions (15.0f, juce::Font::bold));
            g.drawText (n.name + juce::String (n.octave), cell, juce::Justification::centred);
        }
    }
}

void TunerPanel::resized()
{
    auto r = getLocalBounds().reduced (16).removeFromBottom (62);
    auto row = r.removeFromTop (28);
    input.setBounds (row.removeFromLeft (row.getWidth() / 2 - 4));
    row.removeFromLeft (8);
    tuning.setBounds (row);
    r.removeFromTop (6);
    reference.setBounds (r.removeFromLeft (r.getWidth() / 2 - 4));
    r.removeFromLeft (8);
    mute.setBounds (r);
}
} // namespace sf
