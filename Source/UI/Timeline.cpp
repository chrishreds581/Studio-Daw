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
    g.setColour (colours::text);
    g.fillPath (marker);
}

//==============================================================================
TrackRow::TrackRow (PluginUi& p, juce::String trackId, int index, const TimelineView& v, WaveformCache& w)
    : TrackControls (p, std::move (trackId), index, juce::Slider::LinearHorizontal), view (v), waveforms (w)
{
    name.setFont (juce::FontOptions (14.0f, juce::Font::bold));
    plugins.setWantsKeyboardFocus (false);
    plugins.setColour (juce::TextButton::buttonOnColourId, colours::accent);
    plugins.setTooltip ("Plugins on this track");
    plugins.onClick = [this] { pluginUi.showTrackMenu (id, plugins); };
    addAndMakeVisible (plugins);
}

void TrackRow::refresh (const juce::StringArray& inputs, bool recording)
{
    TrackControls::refresh (inputs, recording);
    if (const auto* t = session.getTrack (id))
        plugins.setToggleState (! t->inserts.empty(), juce::dontSendNotification);
}

void TrackRow::tick (double playhead)
{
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
    return { (float) headerWidth + x, 2.0f, juce::jmax (2.0f, (float) ((double) length / rate * view.pixelsPerSecond)), (float) getHeight() - 5.0f };
}

void TrackRow::paint (juce::Graphics& g)
{
    const auto* t = session.getTrack (id);
    if (t == nullptr)
        return;

    auto header = getLocalBounds().removeFromLeft (headerWidth).withTrimmedBottom (1);
    g.setColour (t->arm ? colours::panelLight : colours::panel);
    g.fillRect (header);
    auto tab = header.removeFromLeft (26);
    g.setColour (colour);
    g.fillRect (tab);
    g.setColour (colour.contrasting (0.95f));
    g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    g.drawText (juce::String (number), tab, juce::Justification::centred);

    const auto lane = laneBounds();
    g.setColour (number % 2 == 0 ? colours::laneAlt : colours::lane);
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
            const auto base = missing ? juce::Colour (0xff6a3a3d) : t->mute ? colour.withMultipliedSaturation (0.15f).darker (0.5f) : colour;
            const bool selected = i == selectedClip;
            g.setColour (base.withMultipliedBrightness (0.62f));
            g.fillRoundedRectangle (r, 3.0f);
            {
                juce::Graphics::ScopedSaveState header2 (g);
                g.reduceClipRegion (r.withHeight (15.0f).getSmallestIntegerContainer());
                g.setColour (selected ? base.brighter (0.4f) : base);
                g.fillRoundedRectangle (r, 3.0f);
            }

            const auto visible = r.withTrimmedTop (16.0f).withTrimmedBottom (1.0f).getIntersection (lane.toFloat());
            if (missing)
            {
                g.setColour (colours::text);
                g.drawText ("Missing: " + c.file, visible, juce::Justification::centred);
            }
            else
            {
                auto& thumb = waveforms.get (file);
                const double from = (double) c.sourceOffset / rate + (visible.getX() - r.getX()) / view.pixelsPerSecond;
                g.setColour (base.brighter (0.75f));
                thumb.drawChannels (g, visible.toNearestInt(), from, from + visible.getWidth() / view.pixelsPerSecond, 1.0f);
            }

            g.setColour (base.contrasting (0.95f));
            g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
            g.drawText (file.getFileNameWithoutExtension(), r.withHeight (15.0f).reduced (6, 0), juce::Justification::centredLeft);
            if (selected)
            {
                g.setColour (colours::text);
                g.drawRoundedRectangle (r.reduced (0.75f), 3.0f, 1.5f);
            }
        }

        if (auto take = session.getTake (id); take != nullptr && take->getStartPosition() >= 0 && rate > 0.0)
        {
            const auto peaks = take->copyPeaks();
            const auto r = clipBounds (take->getStartPosition(), (juce::int64) peaks.size() * AudioChunk::capacity, rate);
            g.setColour (colours::record.withMultipliedBrightness (0.5f));
            g.fillRoundedRectangle (r, 3.0f);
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

        g.setColour (colours::text);
        g.fillRect ((float) headerWidth + view.toX (lastPlayhead) - 0.5f, 0.0f, 1.0f, (float) getHeight());
    }

    g.setColour (colours::outline);
    g.fillRect (0, getHeight() - 1, getWidth(), 1);
}

void TrackRow::resized()
{
    auto r = getLocalBounds().removeFromLeft (headerWidth).withTrimmedLeft (30).withTrimmedBottom (1);
    meter.setBounds (r.removeFromRight (16).reduced (3, 5));
    r = r.reduced (4, 9);

    auto top = r.removeFromTop (24);
    for (auto* b : { &monitor, &arm, &solo, &mute })
        b->setBounds (top.removeFromRight (25));
    name.setBounds (top);

    r.removeFromTop (6);
    plugins.setBounds (r.removeFromLeft (30));
    r.removeFromLeft (4);
    input.setBounds (r.removeFromLeft (r.getWidth() / 2 - 4));
    r.removeFromLeft (6);
    gain.setBounds (r);
}

void TrackRow::mouseDown (const juce::MouseEvent& e)
{
    if (e.eventComponent != this || e.x < headerWidth)
    {
        if (! handledByMenu (e) && e.x < 26)        // the coloured number tab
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
} // namespace sf
