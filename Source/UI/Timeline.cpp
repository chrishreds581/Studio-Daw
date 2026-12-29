#include "Timeline.h"

namespace sf
{
juce::AudioThumbnail& WaveformCache::get (const juce::File& f)
{
    auto& t = thumbnails[f.getFullPathName()];
    if (t == nullptr)
    {
        t = std::make_unique<juce::AudioThumbnail> (256, formats, cache);
        t->addChangeListener (this);
        t->setSource (new juce::FileInputSource (f));
    }
    return *t;
}

//==============================================================================
static double gridStep (double pixelsPerSecond)
{
    for (double s : { 0.01, 0.05, 0.1, 0.5, 1.0, 5.0, 10.0, 30.0, 60.0, 300.0, 600.0 })
        if (s * pixelsPerSecond >= 70.0)
            return s;
    return 1800.0;
}

void TimeRuler::paint (juce::Graphics& g)
{
    g.fillAll (colours::panel);
    g.setFont (juce::FontOptions (12.0f));
    const double step = gridStep (view.pixelsPerSecond);

    for (auto i = (juce::int64) (view.start / step); view.toX ((double) i * step) < (float) getWidth(); ++i)
    {
        const double t = (double) i * step;
        const float x = view.toX (t);
        g.setColour (colours::dimText);
        g.fillRect (x, (float) getHeight() - 8.0f, 1.0f, 8.0f);
        const int minutes = (int) (t / 60.0);
        const auto secs = juce::String (t - minutes * 60.0, step < 1.0 ? 2 : 0);
        g.drawText (juce::String (minutes) + ":" + secs.paddedLeft ('0', step < 1.0 ? 5 : 2),
                    juce::Rectangle<float> (x + 4, 0, 70, (float) getHeight() - 4), juce::Justification::centredLeft);
    }

    const float x = view.toX (playhead);
    juce::Path marker;
    marker.addTriangle (x - 6, (float) getHeight() - 9, x + 6, (float) getHeight() - 9, x, (float) getHeight());
    g.setColour (colours::accent);
    g.fillPath (marker);
}

//==============================================================================
TrackRow::TrackRow (SessionController& s, juce::String trackId, const TimelineView& v, WaveformCache& w)
    : session (s), id (std::move (trackId)), view (v), waveforms (w)
{
    name.setEditable (false, true);
    name.setTooltip ("Double-click to rename");
    name.setFont (juce::FontOptions (15.0f, juce::Font::bold));
    name.onTextChange = [this] { session.editTrack (id, [this] (TrackData& t) { t.name = name.getText(); }); };

    const auto toggle = [this] (juce::TextButton& b, juce::Colour on, const char* tip, bool TrackData::* member)
    {
        b.setClickingTogglesState (true);
        b.setColour (juce::TextButton::buttonOnColourId, on);
        b.setTooltip (tip);
        b.onClick = [this, &b, member] { session.editTrack (id, [&] (TrackData& t) { t.*member = b.getToggleState(); }); };
        addAndMakeVisible (b);
    };

    toggle (arm,     colours::record,  "Record arm", &TrackData::arm);
    toggle (monitor, colours::monitor, "Input monitoring. Use headphones to avoid feedback.", &TrackData::monitor);
    toggle (mute,    colours::mute,    "Mute", &TrackData::mute);
    toggle (solo,    colours::solo,    "Solo", &TrackData::solo);

    menu.setTooltip ("Track options");
    menu.onClick = [this] { showMenu(); };

    input.setTooltip ("Recording input");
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

    gain.setRange (-60.0, 10.0, 0.1);
    gain.setSkewFactorFromMidPoint (-12.0);
    gain.setSliderStyle (juce::Slider::LinearHorizontal);
    gain.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 20);
    gain.setDoubleClickReturnValue (true, 0.0);
    gain.setTooltip ("Track level. Double-click for 0 dB; hold Ctrl/Cmd for fine control.");
    gain.textFromValueFunction = [] (double d) { return d <= -60.0 ? juce::String ("-inf") : juce::String (d, 1) + " dB"; };
    gain.valueFromTextFunction = [] (const juce::String& t) { return t.contains ("inf") ? -60.0 : t.getDoubleValue(); };
    gain.updateText();
    gain.onValueChange = [this]
    {
        session.editTrack (id, [this] (TrackData& t) { t.gainDb = gain.getValue() <= -60.0 ? -100.0f : (float) gain.getValue(); });
    };

    pan.setRange (-1.0, 1.0, 0.01);
    pan.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    pan.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    pan.setDoubleClickReturnValue (true, 0.0);
    pan.setPopupDisplayEnabled (true, true, nullptr);
    pan.textFromValueFunction = [] (double p)
    {
        const int percent = juce::roundToInt (std::abs (p) * 100.0);
        return percent == 0 ? juce::String ("Centre") : juce::String (percent) + (p < 0 ? "% left" : "% right");
    };
    pan.setTooltip ("Pan. Double-click to centre.");
    pan.onValueChange = [this] { session.editTrack (id, [this] (TrackData& t) { t.pan = (float) pan.getValue(); }); };

    for (juce::Component* c : std::initializer_list<juce::Component*> { &name, &menu, &input, &gain, &pan, &meter })
        addAndMakeVisible (c);
}

void TrackRow::refresh (const juce::StringArray& inputs, bool recording)
{
    const auto* t = session.getTrack (id);
    if (t == nullptr)
        return;

    constexpr auto quiet = juce::dontSendNotification;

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
    input.setTextWhenNothingSelected (inputs.isEmpty() ? "No input available" : "Choose an input");
    arm.setToggleState (t->arm, quiet);
    monitor.setToggleState (t->monitor, quiet);
    mute.setToggleState (t->mute, quiet);
    solo.setToggleState (t->solo, quiet);
    gain.setValue (t->gainDb, quiet);
    pan.setValue (t->pan, quiet);

    arm.setEnabled (! recording);
    input.setEnabled (! recording);
    menu.setEnabled (! recording);
    repaint();
}

void TrackRow::tick (double playhead)
{
    if (auto* r = session.getRuntime (id))
    {
        // Show what will be recorded while armed, otherwise what is heard.
        const auto* t = session.getTrack (id);
        const bool showInput = t != nullptr && t->arm;
        meter.update (showInput ? &r->inputMeter : &r->outputMeter);
        auto& other = showInput ? r->outputMeter : r->inputMeter;
        other.takePeak (0);
        other.takePeak (1);
    }

    if (session.getTake (id) != nullptr)
        repaint (laneBounds());
    else if (! juce::exactlyEqual (playhead, lastPlayhead))
        for (double s : { lastPlayhead, playhead })
            repaint (headerWidth + (int) view.toX (s) - 2, 0, 5, getHeight());

    lastPlayhead = playhead;
}

juce::Rectangle<float> TrackRow::clipBounds (juce::int64 start, juce::int64 length, double rate) const
{
    const float x = view.toX ((double) start / rate);
    return { (float) headerWidth + x, 4.0f, juce::jmax (2.0f, (float) ((double) length / rate * view.pixelsPerSecond)), (float) getHeight() - 9.0f };
}

void TrackRow::paint (juce::Graphics& g)
{
    const auto* t = session.getTrack (id);
    if (t == nullptr)
        return;

    auto header = getLocalBounds().removeFromLeft (headerWidth);
    g.setGradientFill ({ colours::panelLight.darker (0.1f), 0, 0, colours::panel, 0, (float) getHeight(), false });
    g.fillRect (header);
    g.setColour (t->arm ? colours::record : colours::accent);
    g.fillRect (header.removeFromLeft (4));

    const auto lane = laneBounds();
    g.reduceClipRegion (lane.getUnion (getLocalBounds().withTop (getHeight() - 1)));
    g.setColour (colours::background);
    g.fillRect (lane);

    const double step = gridStep (view.pixelsPerSecond);
    g.setColour (juce::Colours::white.withAlpha (0.05f));
    for (auto i = (juce::int64) (view.start / step); view.toX ((double) i * step) < (float) lane.getWidth(); ++i)
        g.fillRect ((float) headerWidth + view.toX ((double) i * step), 0.0f, 1.0f, (float) getHeight());

    {
        juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (lane);
        const double rate = session.getData().sampleRate;

        for (int i = 0; rate > 0.0 && i < (int) t->clips.size(); ++i)
        {
            const auto& c = t->clips[(size_t) i];
            const auto r = clipBounds (c.start, c.length, rate);
            if (! r.intersects (lane.toFloat()))
                continue;

            const auto file = session.getAudioFolder().getChildFile (c.file);
            const bool missing = session.getMissingFiles().contains (c.file);
            g.setColour (missing ? juce::Colour (0xff5a3436) : colours::clip.withMultipliedAlpha (t->mute ? 0.4f : 1.0f));
            g.fillRoundedRectangle (r, 4.0f);

            const auto visible = r.getIntersection (lane.toFloat()).reduced (0, 16.0f).withTrimmedBottom (-14.0f);
            if (missing)
            {
                g.setColour (colours::text);
                g.drawText ("Missing: " + c.file, visible, juce::Justification::centred);
            }
            else
            {
                auto& thumb = waveforms.get (file);
                const double from = (double) c.sourceOffset / rate + (visible.getX() - r.getX()) / view.pixelsPerSecond;
                g.setColour (colours::wave.withMultipliedAlpha (t->mute ? 0.4f : 1.0f));
                thumb.drawChannels (g, visible.toNearestInt(), from, from + visible.getWidth() / view.pixelsPerSecond, 1.0f);
            }

            g.setColour (colours::text.withAlpha (0.85f));
            g.setFont (juce::FontOptions (11.5f));
            g.drawText (juce::File (file).getFileNameWithoutExtension(), r.withHeight (16).reduced (6, 0), juce::Justification::centredLeft);
            g.setColour (i == selectedClip ? colours::accent : colours::outline);
            g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, i == selectedClip ? 2.0f : 1.0f);
        }

        if (auto take = session.getTake (id); take != nullptr && take->getStartPosition() >= 0 && rate > 0.0)
        {
            const auto peaks = take->copyPeaks();
            const auto r = clipBounds (take->getStartPosition(), (juce::int64) peaks.size() * AudioChunk::capacity, rate);
            g.setColour (colours::record.withAlpha (0.35f));
            g.fillRoundedRectangle (r, 4.0f);
            g.setColour (colours::record.brighter (0.4f));
            const double chunkWidth = AudioChunk::capacity / rate * view.pixelsPerSecond;

            for (float x = juce::jmax (r.getX(), (float) headerWidth); x < juce::jmin (r.getRight(), (float) getWidth()); x += 1.0f)
            {
                const auto first = (size_t) ((x - r.getX()) / chunkWidth);
                const auto last = juce::jmin (peaks.size(), juce::jmax (first + 1, (size_t) ((x + 1 - r.getX()) / chunkWidth)));
                float peak = 0.0f;
                for (auto i = first; i < last; ++i)
                    peak = juce::jmax (peak, peaks[i]);
                const float h = juce::jmax (1.0f, juce::jmin (1.0f, peak) * (r.getHeight() - 8.0f));
                g.fillRect (x, r.getCentreY() - h * 0.5f, 1.0f, h);
            }
        }

        g.setColour (colours::accent);
        g.fillRect ((float) headerWidth + view.toX (lastPlayhead) - 0.5f, 0.0f, 1.5f, (float) getHeight());
    }

    g.setColour (colours::outline);
    g.fillRect (0, getHeight() - 1, getWidth(), 1);
}

void TrackRow::resized()
{
    auto r = getLocalBounds().removeFromLeft (headerWidth).withTrimmedLeft (12).reduced (0, 8);
    meter.setBounds (r.removeFromRight (30).withTrimmedRight (10));
    r.removeFromRight (8);

    auto top = r.removeFromTop (26);
    menu.setBounds (top.removeFromRight (30));
    for (auto* b : { &solo, &mute, &monitor, &arm })
        b->setBounds (top.removeFromRight (28));
    name.setBounds (top);

    r.removeFromTop (6);
    auto bottom = r.removeFromBottom (28);
    pan.setBounds (bottom.removeFromRight (34).expanded (0, 2));
    gain.setBounds (bottom);
    input.setBounds (r.withSizeKeepingCentre (r.getWidth(), 22));
}

void TrackRow::mouseDown (const juce::MouseEvent& e)
{
    if (e.x < headerWidth)
    {
        if (e.mods.isPopupMenu())
            showMenu();
        return;
    }

    if (const auto* t = session.getTrack (id))
    {
        const double rate = session.getData().sampleRate;
        for (int i = (int) t->clips.size(); --i >= 0 && rate > 0.0;)
        {
            const auto& c = t->clips[(size_t) i];
            if (clipBounds (c.start, c.length, rate).contains (e.position))
            {
                onSelect (this, i);
                return;
            }
        }
    }

    onSelect (nullptr, -1);
    onSeek (juce::jmax (0.0, view.toSeconds (e.position.x - (float) headerWidth)));
}

void TrackRow::showMenu()
{
    if (! menu.isEnabled())
        return;

    juce::PopupMenu m;
    m.addItem ("Rename", [this] { name.showEditor(); });
    m.addSeparator();
    // Removing the track deletes this component, so run it after the menu has unwound.
    m.addItem ("Remove track (audio files are kept)", [&s = session, trackId = id]
               { juce::MessageManager::callAsync ([&s, trackId] { s.removeTrack (trackId); }); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (menu));
}
} // namespace sf
