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
juce::int64 TimeRuler::at (const juce::MouseEvent& e) const
{
    const auto grid = session.getGrid();
    const auto position = (juce::int64) (juce::jmax (0.0, view.toSeconds (e.position.x)) * grid.rate);
    return e.mods.isAltDown() ? position : grid.snap (position);
}

void TimeRuler::mouseDown (const juce::MouseEvent& e)
{
    const auto grid = session.getGrid();
    if (e.mods.isPopupMenu())
        return showTempoMenu (grid.map.barAt ((double) at (e)));
    settingLoop = e.y < loopHeight && ! session.isRecording();
    loopFrom = at (e);
    dragged = {};
    if (! settingLoop)
        onSeek (loopFrom);
}

void TimeRuler::mouseDrag (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        return;
    if (! settingLoop)
        return onSeek (at (e));
    const auto to = at (e);
    dragged = { juce::jmin (loopFrom, to), juce::jmax (loopFrom, to) };
    repaint();
}

juce::String TimeRuler::describe (const Tempo& t)
{
    return juce::String (t.bpm, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + "  " + juce::String (t.beats) + "/" + juce::String (t.unit);
}

void TimeRuler::showTempoMenu (juce::int64 bar)
{
    if (session.isRecording())
        return;
    const auto& changes = session.getData().tempoChanges;
    const bool here = bar == 0 || std::any_of (changes.begin(), changes.end(), [bar] (auto& c) { return c.bar == bar; });
    juce::PopupMenu m;
    m.addItem ((here ? "Change tempo at bar " : "New tempo from bar ") + juce::String (bar + 1) + "...", [this, bar] { editTempo (bar); });
    if (here && bar > 0)
        m.addItem ("Remove tempo change", [this, bar] { session.edit ("Remove Tempo Change", [bar] (SessionData& d) { edit::putTempoChange (d, (int) bar, {}); }); });
    m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
}

void TimeRuler::changeTempo (const juce::String& name, const std::function<void (SessionData&)>& change, bool audioFollows)
{
    auto after = session.getData();
    change (after);
    auto requests = audioFollows ? edit::followTempo (session.getData(), after) : std::vector<StretchRequest>();
    if (requests.empty())
        session.edit (name, change);
    else
        onStretch (std::move (requests), name, change);
}

void TimeRuler::editTempo (juce::int64 bar)
{
    const auto now = session.getGrid().map.atBar (bar).tempo;
    auto* w = new juce::AlertWindow ("Tempo from bar " + juce::String (bar + 1), "Notes and the loop stay in their bars.", juce::MessageBoxIconType::NoIcon, getTopLevelComponent());
    w->addTextEditor ("bpm", juce::String (now.bpm, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd ("."), "Beats per minute (20 to 400)");
    juce::StringArray names;
    int index = 0;
    for (auto [beats, unit] : signatures)
    {
        if (beats == now.beats && unit == now.unit) index = names.size();
        names.add (juce::String (beats) + "/" + juce::String (unit));
    }
    w->addComboBox ("signature", names, "Time signature");
    w->getComboBoxComponent ("signature")->setSelectedItemIndex (index);
    w->addComboBox ("audio", { "Stay as they are", "Stretch to follow, if their tempo is known" }, "Recordings");
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<TimeRuler> (this), w, bar] (int result)
    {
        const double bpm = w->getTextEditorContents ("bpm").getDoubleValue();
        if (safe == nullptr || result != 1 || bpm < 20.0 || bpm > 400.0)
            return;
        const auto [beats, unit] = signatures[(size_t) juce::jmax (0, w->getComboBoxComponent ("signature")->getSelectedItemIndex())];
        safe->changeTempo ("Tempo Change", [bar, t = Tempo { bpm, beats, unit }] (SessionData& d) { edit::putTempoChange (d, (int) bar, t); },
                           w->getComboBoxComponent ("audio")->getSelectedItemIndex() == 1);
    }), true);
    // The new window takes the keyboard a moment after it opens, so hand it to the box after that.
    for (int delay : { 0, 60, 200 })
        juce::Timer::callAfterDelay (delay, [box = juce::Component::SafePointer<juce::TextEditor> (w->getTextEditor ("bpm"))]
        {
            if (box != nullptr && ! box->hasKeyboardFocus (true)) { box->grabKeyboardFocus(); box->selectAll(); }
        });
}

void TimeRuler::mouseUp (const juce::MouseEvent&)
{
    if (std::exchange (settingLoop, false))
    {
        // A drag sets the loop and turns it on; a plain click on it switches it on or off.
        if (dragged.isActive())                        session.setLoop (true, dragged);
        else if (session.getData().loop.isActive())    session.setLoop (! session.getData().loopOn, session.getData().loop);
    }
    repaint();
}

void TimeRuler::paint (juce::Graphics& g)
{
    g.fillAll (colours::panel);
    const auto& d = session.getData();
    const auto grid = session.getGrid();
    const auto loop = settingLoop && dragged.isActive() ? dragged : d.loop;

    g.setColour (colours::outline);
    g.fillRect (0, 0, getWidth(), loopHeight);
    if (loop.isActive())
    {
        const float x = view.toX ((double) loop.start / grid.rate), end = view.toX ((double) loop.end / grid.rate);
        g.setColour (d.loopOn || settingLoop ? colours::accent : colours::control);
        g.fillRoundedRectangle (x, 1.0f, juce::jmax (2.0f, end - x), (float) loopHeight - 2.0f, 2.0f);
    }

    g.setFont (juce::FontOptions (11.5f));
    forEachGridLine (view, grid, (float) getWidth(), [&] (float x, juce::int64 bar, int beat, bool label)
    {
        g.setColour (beat == 0 ? colours::dimText : colours::control);
        g.fillRect (x, (float) getHeight() - (beat == 0 ? 9.0f : 5.0f), 1.0f, 9.0f);
        if (label)
        {
            g.setColour (beat == 0 ? colours::text : colours::dimText);
            g.drawText (beat == 0 ? juce::String (bar + 1) : juce::String (bar + 1) + "." + juce::String (beat + 1),
                        juce::Rectangle<float> (x + 4.0f, (float) loopHeight, 60.0f, (float) getHeight() - loopHeight - 2.0f), juce::Justification::centredLeft);
        }
    });

    g.setFont (juce::FontOptions (10.5f, juce::Font::bold));
    for (auto& s : grid.map.getSegments())
        if (const float at = view.toX (s.sample / grid.rate); s.bar > 0 && at > -120.0f && at < (float) getWidth())
        {
            const auto text = describe (s.tempo);
            const auto r = juce::Rectangle<float> (at + 24.0f, (float) loopHeight + 1.0f, juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text) + 10.0f, (float) getHeight() - loopHeight - 4.0f);
            g.setColour (colours::accent.withAlpha (0.85f));
            g.fillRoundedRectangle (r, 3.0f);
            g.fillRect (at, (float) loopHeight, 2.0f, (float) getHeight());
            g.setColour (colours::accent.contrasting (0.95f));
            g.drawText (text, r, juce::Justification::centred);
        }

    const float x = view.toX (playhead);
    juce::Path marker;
    marker.addTriangle (x - 6, (float) getHeight() - 9, x + 6, (float) getHeight() - 9, x, (float) getHeight());
    g.setColour (colours::text);
    g.fillPath (marker);
}

//==============================================================================
TrackRow::TrackRow (PluginUi& p, ArrangeEditor& e, juce::String trackId, int index, const TimelineView& v, WaveformCache& w)
    : TrackControls (p, std::move (trackId), index, juce::Slider::LinearHorizontal), editor (e), view (v), waveforms (w)
{
    name.setFont (juce::FontOptions (14.0f, juce::Font::bold));
    plugins.setWantsKeyboardFocus (false);
    look::follow (plugins, juce::TextButton::buttonOnColourId, [] { return colours::accent; });
    plugins.setTooltip ("Plugins on this track");
    plugins.onClick = [this] { pluginUi.showTrackMenu (id, plugins); };
    addAndMakeVisible (plugins);
    automation.setClickingTogglesState (true);
    automation.setWantsKeyboardFocus (false);
    look::follow (automation, juce::TextButton::buttonOnColourId, [] { return colours::accent; });
    automation.setTooltip ("Show automation. Click the line to add a point, drag to move it, right-click to remove it.");
    automation.onClick = [this] { session.editTrack (id, [this] (TrackData& t) { t.shownLane = automation.getToggleState() ? "gain" : ""; }); };
    addAndMakeVisible (automation);
    takes.setWantsKeyboardFocus (false);
    takes.setTooltip ("Takes recorded on this track. Click to choose the best parts.");
    takes.onClick = [this] { juce::NullCheckedInvocation::invoke (editor.onOpenTakes, id); };
    addChildComponent (takes);
    laneChooser.setWantsKeyboardFocus (false);
    laneChooser.setTooltip ("What the line controls");
    look::follow (laneChooser, juce::TextButton::buttonColourId, [] { return colours::field; });
    laneChooser.onClick = [this]
    {
        lanes::menu (session, id, shownLane(), [&s = session, track = id] (const juce::String& target) { s.editTrack (track, [&] (TrackData& t) { t.shownLane = target; }); })
            .showMenuAsync (juce::PopupMenu::Options().withTargetComponent (laneChooser));
    };
    addChildComponent (laneChooser);
}

void TrackRow::refresh (const juce::StringArray& inputs, bool recording)
{
    TrackControls::refresh (inputs, recording);
    if (const auto* t = session.getTrack (id))
    {
        plugins.setToggleState (! t->inserts.empty(), juce::dontSendNotification);
        plugins.setVisible (! t->isVca);
        takes.setVisible (! t->takes.empty());
        takes.setButtonText ("T" + juce::String (t->takes.size()));
        const bool lane = t->shownLane.isNotEmpty();
        automation.setToggleState (lane, juce::dontSendNotification);
        write.setVisible (lane);
        laneChooser.setVisible (lane);
        laneChooser.setButtonText (lane ? lanes::nameOf (session, id, t->shownLane) : juce::String());
        if (lane)
        {
            input.setVisible (false);
            instrument.setVisible (false);
        }
        if (t->id == "master")
            for (juce::Component* c : std::initializer_list<juce::Component*> { &arm, &monitor, &solo, &mute, &input, &meter })
                c->setVisible (false);
        resized();
    }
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

void TrackRow::paintClip (juce::Graphics& g, const TrackData& t, const ClipData& c)
{
    const auto lane = laneBounds().toFloat();
    const auto r = editor.bounds (c, (float) getHeight()).translated ((float) headerWidth, 0.0f);
    if (! r.intersects (lane))
        return;

    const bool missing = ! c.isMidi() && session.getMissingFiles().contains (c.file), selected = editor.getSelection().count (c.id) != 0;
    const auto base = missing ? juce::Colour (0xff6a3a3d) : t.mute ? colour.withMultipliedSaturation (0.15f).darker (0.5f) : colour;
    g.setGradientFill ({ base.withMultipliedBrightness (0.58f), 0, r.getY(), base.withMultipliedBrightness (0.40f), 0, r.getBottom(), false });
    g.fillRoundedRectangle (r, 3.0f);
    {
        juce::Graphics::ScopedSaveState title (g);
        g.reduceClipRegion (r.withHeight (15.0f).getSmallestIntegerContainer());
        g.setColour (selected ? base.brighter (0.4f) : base);
        g.fillRoundedRectangle (r, 3.0f);
    }

    const auto body = r.withTrimmedTop (16.0f).withTrimmedBottom (1.0f), visible = body.getIntersection (lane);
    const double rate = editor.rate(), pixels = view.pixelsPerSecond;

    if (missing)
    {
        g.setColour (colours::text);
        g.drawText ("Missing: " + c.file, visible, juce::Justification::centred);
    }
    else if (c.isMidi())
    {
        int low = 127, high = 0;
        for (auto& n : c.notes) { low = juce::jmin (low, n.key); high = juce::jmax (high, n.key); }
        const float rows = (float) juce::jmax (12, high - low + 1), h = juce::jmax (1.5f, (body.getHeight() - 4.0f) / rows);
        const float middle = (float) (low + high) * 0.5f;
        const auto map = session.getGrid().map;
        const double origin = map.toQuarter ((double) (c.start - c.sourceOffset));
        juce::Graphics::ScopedSaveState notes (g);
        g.reduceClipRegion (body.getSmallestIntegerContainer());
        g.setColour (base.brighter (0.9f));
        for (auto& n : c.notes)
        {
            const double on = map.toSample (origin + n.start), off = map.toSample (origin + n.start + n.length);
            g.fillRect (r.getX() + (float) ((on - (double) c.start) / rate * pixels), body.getCentreY() - ((float) n.key - middle) * h - h * 0.5f,
                        juce::jmax (2.0f, (float) ((off - on) / rate * pixels) - 1.0f), juce::jmax (1.0f, h - 0.5f));
        }
    }
    else if (! visible.isEmpty())
    {
        auto& thumb = waveforms.get (session.getAudioFolder().getChildFile (c.file));
        juce::Graphics::ScopedSaveState wave (g);
        g.reduceClipRegion (visible.getSmallestIntegerContainer());
        double from = (double) c.sourceOffset / rate + (visible.getX() - r.getX()) / pixels;
        if (c.reversed)
        {
            // Draw the same audio mirrored about the middle of what can be seen.
            from = (double) (c.sourceOffset + c.length) / rate - (visible.getRight() - r.getX()) / pixels;
            g.addTransform (juce::AffineTransform::scale (-1.0f, 1.0f, visible.getCentreX(), 0.0f));
        }
        // Brightest at the peaks
        juce::ColourGradient ink (base.brighter (1.3f), 0, visible.getY(), base.brighter (1.3f), 0, visible.getBottom(), false);
        ink.addColour (0.5, base.brighter (0.45f));
        g.setGradientFill (ink);
        thumb.drawChannels (g, visible.toNearestInt(), from, from + visible.getWidth() / pixels, juce::Decibels::decibelsToGain (c.gainDb));
    }

    if (! c.isMidi())
    {
        const float in = (float) ((double) c.fadeIn / rate * pixels), out = (float) ((double) c.fadeOut / rate * pixels);
        juce::Path shade;
        if (c.fadeIn > 0)  shade.addTriangle (r.getX(), body.getY(), r.getX() + in, body.getY(), r.getX(), body.getBottom());
        if (c.fadeOut > 0) shade.addTriangle (r.getRight(), body.getY(), r.getRight() - out, body.getY(), r.getRight(), body.getBottom());
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.fillPath (shade);
        g.setColour (colours::text.withAlpha (0.8f));
        if (c.fadeIn > 0)  g.drawLine (r.getX(), body.getBottom(), r.getX() + in, body.getY(), 1.0f);
        if (c.fadeOut > 0) g.drawLine (r.getRight() - out, body.getY(), r.getRight(), body.getBottom(), 1.0f);
        if (selected && r.getWidth() > 30.0f)
        {
            g.setColour (colours::text);
            for (float x : { r.getX() + in, r.getRight() - out })
                g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ juce::jlimit (r.getX() + 4.0f, r.getRight() - 4.0f, x), body.getY() }));
        }
    }

    juce::String label = c.name.isNotEmpty() ? c.name : juce::File::createFileWithoutCheckingPath (c.file).getFileNameWithoutExtension();
    if (c.original.isNotEmpty())
        label = juce::File::createFileWithoutCheckingPath (c.original).getFileNameWithoutExtension() + "  " + juce::String (juce::roundToInt (100.0 / c.stretch)) + "%"
              + (std::abs (c.semitones) < 0.005 ? juce::String() : (c.semitones > 0 ? " +" : " ") + juce::String (c.semitones, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " st");
    if (c.reversed)                              label = "< " + label;
    if (! juce::exactlyEqual (c.gainDb, 0.0f))   label << "  " << (c.gainDb > 0 ? "+" : "") << juce::String (c.gainDb, 1) << " dB";
    g.setColour (base.contrasting (0.95f));
    g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
    g.drawText (label, r.withHeight (15.0f).getIntersection (lane).reduced (6, 0), juce::Justification::centredLeft);
    g.setColour (selected ? colours::text : colours::outline);
    g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, selected ? 1.5f : 1.0f);
}

void TrackRow::paint (juce::Graphics& g)
{
    const auto* t = session.getTrack (id);
    if (t == nullptr)
        return;

    auto header = getLocalBounds().removeFromLeft (headerWidth).withTrimmedBottom (1);
    look::drawPanel (g, header, t->arm ? colours::panel.interpolatedWith (colours::record, 0.16f) : colours::panel);
    auto tab = header.removeFromLeft (26);
    g.setColour (colour);
    g.fillRect (tab);
    g.setColour (colour.contrasting (0.95f));
    g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    g.drawText (id == "master" ? juce::String ("M") : juce::String (number), tab, juce::Justification::centred);

    const auto lane = laneBounds();
    g.setColour (number % 2 == 0 ? colours::laneAlt : colours::lane);
    g.fillRect (lane);

    forEachGridLine (view, session.getGrid(), (float) lane.getWidth(), [&] (float x, juce::int64, int beat, bool)
    {
        if (x < 0.0f) return;
        g.setColour (colours::text.withAlpha (beat == 0 ? 0.09f : 0.035f));
        g.fillRect ((float) headerWidth + x, 0.0f, 1.0f, (float) getHeight());
    });

    {
        juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (lane);
        const double rate = editor.rate();
        for (auto& shown : editor.tracks())
            if (shown.id == id)
                for (auto& c : shown.clips)
                    paintClip (g, *t, c);

        if (const auto box = editor.getBox(); ! box.isEmpty())
        {
            const auto here = box.translated ((float) headerWidth, -(float) ((number - 1) * getHeight()));
            g.setColour (colours::accent.withAlpha (0.18f));
            g.fillRect (here);
            g.setColour (colours::accent);
            g.drawRect (here, 1.0f);
        }

        if (auto take = session.getTake (id); take != nullptr && take->getStartPosition() >= 0)
        {
            const auto peaks = take->copyPeaks();
            ClipData growing;
            growing.start = take->getStartPosition();
            growing.length = (juce::int64) peaks.size() * AudioChunk::capacity;
            const auto r = editor.bounds (growing, (float) getHeight()).translated ((float) headerWidth, 0.0f);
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

        if (shownLane().isNotEmpty())
            paintAutomation (g);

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
    if (takes.isVisible())
    {
        top.removeFromRight (3);
        takes.setBounds (top.removeFromRight (30));
    }
    name.setBounds (top);

    r.removeFromTop (6);
    r = r.removeFromTop (23);           // the controls keep their size on a tall track
    plugins.setBounds (r.removeFromLeft (30));
    r.removeFromLeft (2);
    automation.setBounds (r.removeFromLeft (24));
    if (write.isVisible())
    {
        r.removeFromLeft (2);
        write.setBounds (r.removeFromLeft (24));
    }
    r.removeFromLeft (4);
    input.setBounds (r.removeFromLeft (r.getWidth() / 2 - 4));
    instrument.setBounds (input.getBounds());
    laneChooser.setBounds (input.getBounds());
    r.removeFromLeft (6);
    gain.setBounds (r);
}

void TrackRow::mouseDown (const juce::MouseEvent& e)
{
    heightAtStart = 0;
    onHeader = reordering = false;
    if (onLowerEdge (e) && ! e.mods.isPopupMenu())
    {
        heightAtStart = getHeight();
        edgesAbove = getY() / juce::jmax (1, getHeight()) + 1;
        return;
    }
    if (e.eventComponent != this || e.x < headerWidth)
    {
        // The header's own space and the name select the track; its buttons don't.
        if ((e.eventComponent == this || e.eventComponent == &name) && id != "master" && headerClicked)
        {
            onHeader = ! e.mods.isPopupMenu();
            headerClicked (e.mods, false);
        }
        if (! handledByMenu (e) && e.x < 26 && id != "master")        // the coloured number tab
            showMenu();
        return;
    }

    if (shownLane().isNotEmpty())
        return automationMouseDown (e);

    if (! pluginUi.selectedTracks.empty())
    {
        pluginUi.selectedTracks.clear();
        if (auto* list = getParentComponent())
            list->repaint();
    }
    editing = true;
    editor.mouseDown (number - 1, inLane (e), (float) getHeight(), e.mods, *this);
}

void TrackRow::mouseDrag (const juce::MouseEvent& e)
{
    if (heightAtStart > 0)
    {
        if (heightChosen)
            heightChosen (heightAtStart + (e.getScreenPosition().y - e.getMouseDownScreenPosition().y) / edgesAbove);
        return;
    }
    if (onHeader && headerDragged && (reordering || std::abs (e.getDistanceFromDragStartY()) > 8))
    {
        reordering = true;
        headerDragged (e.getEventRelativeTo (getParentComponent()).y, false);
        return;
    }
    if (held >= 0)
        automationMouseDrag (e);
    else if (editing)
        editor.mouseDrag (inLane (e), (float) getHeight(), e.mods);
}

void TrackRow::mouseUp (const juce::MouseEvent& e)
{
    if (std::exchange (heightAtStart, 0) > 0)
        return;
    if (std::exchange (onHeader, false))
    {
        if (std::exchange (reordering, false))
            headerDragged (e.getEventRelativeTo (getParentComponent()).y, true);     // may replace this row
        else if (headerClicked)
            headerClicked (e.mods, true);
        return;
    }
    if (std::exchange (editing, false))
        editor.mouseUp();
    if (std::exchange (held, -1) >= 0)
        session.editAutomation (id, shownLane(), [this] (AutomationData& a) { a.points = std::move (draft); a.on = true; }, "Draw Automation");
}

void TrackRow::mouseMove (const juce::MouseEvent& e)
{
    if (onLowerEdge (e))
        return setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    if (e.eventComponent == this && e.x >= headerWidth && shownLane().isNotEmpty())
        return setMouseCursor (pointAt (inLane (e)) >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::CrosshairCursor);
    setMouseCursor (e.eventComponent == this && e.x >= headerWidth ? ArrangeEditor::cursorFor (editor.hitTest (number - 1, inLane (e), (float) getHeight()).zone)
                                                                   : juce::MouseCursor::NormalCursor);
}

void TrackRow::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (onLowerEdge (e) && heightChosen)
        return heightChosen (shortest);
    if (e.eventComponent == this && e.x >= headerWidth && shownLane().isEmpty())
        editor.doubleClick (number - 1, inLane (e), (float) getHeight());
}

//==============================================================================
const juce::String& TrackRow::shownLane() const
{
    static const juce::String none;
    const auto* t = session.getTrack (id);
    return t != nullptr ? t->shownLane : none;
}

std::vector<AutomationPoint> TrackRow::shownPoints() const
{
    if (held >= 0)
        return draft;
    const auto* t = session.getTrack (id);
    const auto* a = t != nullptr ? t->findAutomation (t->shownLane) : nullptr;
    return a != nullptr ? a->points : std::vector<AutomationPoint>();
}

float TrackRow::heightOf (float value) const { return 6.0f + (1.0f - lanes::toHeight (shownLane(), value)) * ((float) getHeight() - 13.0f); }

int TrackRow::pointAt (juce::Point<float> p) const
{
    const auto points = shownPoints();
    int best = -1;
    float nearest = 8.0f;
    for (int i = 0; i < (int) points.size(); ++i)
    {
        const auto& q = points[(size_t) i];
        if (const float d = p.getDistanceFrom ({ view.toX ((double) q.position / editor.rate()), heightOf (q.value) }); d < nearest)
        {
            nearest = d;
            best = i;
        }
    }
    return best;
}

void TrackRow::paintAutomation (juce::Graphics& g)
{
    const auto lane = laneBounds();
    const auto points = shownPoints();
    const auto& target = shownLane();
    const auto* t = session.getTrack (id);
    const auto* data = t != nullptr ? t->findAutomation (target) : nullptr;
    const bool active = held >= 0 || (data != nullptr && data->on && ! points.empty());
    const float still = session.getStaticValue (id, target);
    const double rate = editor.rate();

    g.setColour (juce::Colours::black.withAlpha (0.45f));        // the clips step back
    g.fillRect (lane);

    juce::Path line;
    for (int x = 0; x <= lane.getWidth(); x += 2)
    {
        const auto at = (juce::int64) (view.toSeconds ((float) x) * rate);
        const float y = heightOf (target == "mute" ? mix::heldAt (points, at, still) : mix::valueAt (points, at, still)), px = (float) (headerWidth + x);
        x == 0 ? line.startNewSubPath (px, y) : line.lineTo (px, y);
    }
    const auto ink = active ? colour.brighter (0.5f) : colours::dimText;
    auto under = line;
    under.lineTo ((float) lane.getRight(), (float) getHeight());
    under.lineTo ((float) headerWidth, (float) getHeight());
    under.closeSubPath();
    g.setColour (ink.withAlpha (0.13f));
    g.fillPath (under);
    g.setColour (ink);
    g.strokePath (line, juce::PathStrokeType (1.6f));

    for (int i = 0; i < (int) points.size(); ++i)
    {
        const float x = (float) headerWidth + view.toX ((double) points[(size_t) i].position / rate);
        if (x < (float) headerWidth - 5.0f || x > (float) getWidth() + 5.0f)
            continue;
        const auto dot = juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ x, heightOf (points[(size_t) i].value) });
        g.setColour (i == held ? colours::text : colours::lane);
        g.fillEllipse (dot);
        g.setColour (ink);
        g.drawEllipse (dot, 1.6f);
    }

    if (held >= 0)
    {
        const auto& p = points[(size_t) held];
        const float x = (float) headerWidth + view.toX ((double) p.position / rate), y = heightOf (p.value);
        auto bubble = juce::Rectangle<float> (92.0f, 18.0f).withPosition (x + 10.0f, y < 28.0f ? y + 6.0f : y - 24.0f);
        if (bubble.getRight() > (float) getWidth()) bubble.setX (x - 102.0f);
        g.setColour (colours::outline);
        g.fillRoundedRectangle (bubble, 3.0f);
        g.setColour (colours::text);
        g.setFont (juce::FontOptions (12.0f));
        g.drawText (lanes::textFor (session, id, target, p.value), bubble, juce::Justification::centred);
    }
}

void TrackRow::automationMouseDown (const juce::MouseEvent& e)
{
    if (session.isRecording())
        return;
    const auto p = inLane (e);
    const auto target = shownLane();
    const int hit = pointAt (p);

    if (e.mods.isPopupMenu())
    {
        if (hit < 0)
            return showLaneMenu();
        return session.editAutomation (id, target, [hit] (AutomationData& a) { a.points.erase (a.points.begin() + hit); }, "Remove Point");
    }

    draft = shownPoints();
    held = hit;
    if (hit < 0)
    {
        const auto raw = (juce::int64) (juce::jmax (0.0, view.toSeconds (p.x)) * editor.rate());
        AutomationPoint made { e.mods.isAltDown() ? raw : session.getGrid().snap (raw), 0.0f };
        const auto place = std::upper_bound (draft.begin(), draft.end(), made.position, [] (juce::int64 x, auto& q) { return x < q.position; });
        held = (int) (place - draft.begin());
        draft.insert (place, made);
    }
    automationMouseDrag (e);
}

void TrackRow::automationMouseDrag (const juce::MouseEvent& e)
{
    const auto p = inLane (e);
    auto& point = draft[(size_t) held];
    if (e.mouseWasDraggedSinceMouseDown())
    {
        const auto raw = (juce::int64) (juce::jmax (0.0, view.toSeconds (p.x)) * editor.rate());
        const auto low = held > 0 ? draft[(size_t) held - 1].position : 0;
        const auto high = held + 1 < (int) draft.size() ? draft[(size_t) held + 1].position : std::numeric_limits<juce::int64>::max();
        point.position = juce::jlimit (low, high, e.mods.isAltDown() ? raw : session.getGrid().snap (raw));
    }
    point.value = lanes::fromHeight (shownLane(), 1.0f - (p.y - 6.0f) / ((float) getHeight() - 13.0f));
    repaint();
}

void TrackRow::showLaneMenu()
{
    const auto target = shownLane();
    const auto* a = session.getTrack (id)->findAutomation (target);
    const bool any = a != nullptr && ! a->points.empty();
    juce::PopupMenu m;
    m.addItem ("Use this automation", any, any && a->on, [&s = session, trackId = id, target] { s.editAutomation (trackId, target, [] (AutomationData& d) { d.on = ! d.on; }, "Switch Automation"); });
    m.addItem ("Clear", any, false, [&s = session, trackId = id, target] { s.editAutomation (trackId, target, [] (AutomationData& d) { d.points.clear(); }, "Clear Automation"); });
    m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
}
} // namespace sf
