#include "PianoRoll.h"

namespace sf
{
static bool isBlack (int key) { const int k = key % 12; return k == 1 || k == 3 || k == 6 || k == 8 || k == 10; }

PianoRoll::PianoRoll (SessionController& s, MidiInputQueue& q) : session (s), input (q)
{
    setWantsKeyboardFocus (true);
    title.setFont (juce::FontOptions (13.5f, juce::Font::bold));
    hint.setText ("Click to add  |  Drag to move  |  Right edge: length  |  Right-click: delete  |  Shift-drag: select  |  Up/Down: transpose", juce::dontSendNotification);
    hint.setFont (juce::FontOptions (11.5f));
    look::follow (hint, juce::Label::textColourId, [] { return colours::dimText; });
    hint.setMinimumHorizontalScale (0.75f);
    quantizeButton.onClick = [this] { quantize(); };
    closeButton.onClick = [this] { juce::NullCheckedInvocation::invoke (onClose); };
    const auto zoom = [this] (double by)
    {
        pixelsPerQuarter = juce::jlimit (8.0, 600.0, pixelsPerQuarter * by);
        updateScroll();
        repaint();
    };
    zoomIn.onClick = [zoom] { zoom (1.4); };
    zoomOut.onClick = [zoom] { zoom (1.0 / 1.4); };
    for (auto* b : { &quantizeButton, &zoomOut, &zoomIn, &closeButton })
        b->setWantsKeyboardFocus (false);
    vertical.addListener (this);
    horizontal.addListener (this);
    vertical.setAutoHide (false);
    horizontal.setAutoHide (false);
    for (juce::Component* c : std::initializer_list<juce::Component*> { &title, &hint, &quantizeButton, &zoomOut, &zoomIn, &closeButton, &vertical, &horizontal })
        addAndMakeVisible (c);
}

PianoRoll::~PianoRoll() { sound (-1); }

void PianoRoll::open (const juce::String& id)
{
    clipId = id;
    selected.clear();
    mode = Mode::none;
    const auto* c = clip();
    if (c == nullptr)
        return;

    int track = 0;
    edit::find (session.getData(), id, &track);
    const auto& t = session.getData().tracks[(size_t) track];
    drums = t.instrument.name.containsIgnoreCase ("drum") || t.instrument.plugin.containsIgnoreCase ("|Drum");
    session.setPreviewTrack (t.id);
    refresh();

    // Show where the notes are
    int low = 127, high = 0;
    for (auto& n : notes) { low = juce::jmin (low, n.key); high = juce::jmax (high, n.key); }
    const int middle = notes.empty() ? (drums ? 42 : 60) : (low + high) / 2;
    scrollY = (127 - middle) * rowHeight - gridArea().getHeight() / 2;
    const auto grid = session.getGrid();
    viewStart = juce::jmax (0.0, (double) c->start / grid.tempo.samplesPerQuarter (grid.rate) - 0.25);
    pixelsPerQuarter = juce::jlimit (12.0, 160.0, (double) gridArea().getWidth() / juce::jmax (1.0, (double) c->length / grid.tempo.samplesPerQuarter (grid.rate) + 0.5));
    updateScroll();
    repaint();
}

void PianoRoll::refresh()
{
    if (clipId.isEmpty())
        return;
    const auto* c = clip();
    if (c == nullptr)
    {
        clipId.clear();
        juce::NullCheckedInvocation::invoke (onClose);
        return;
    }
    if (mode == Mode::none)
    {
        if (c->notes.size() != notes.size())
            selected.clear();
        notes = c->notes;
    }
    title.setText ("Notes: " + c->name, juce::dontSendNotification);
    updateScroll();
    repaint();
}

double PianoRoll::origin() const
{
    const auto grid = session.getGrid();
    const auto* c = clip();
    return c != nullptr ? (double) (c->start - c->sourceOffset) / grid.tempo.samplesPerQuarter (grid.rate) : 0.0;
}

double PianoRoll::step() const
{
    const auto grid = session.getGrid();
    return grid.division < 0.0 ? grid.tempo.beats * 4.0 / grid.tempo.unit : grid.division;
}

juce::Rectangle<int> PianoRoll::gridArea() const
{
    return getLocalBounds().withTrimmedTop (barHeight + rulerHeight).withTrimmedBottom (velocityHeight + 12).withTrimmedLeft (keyWidth).withTrimmedRight (12);
}

juce::Rectangle<float> PianoRoll::noteBounds (const NoteData& n) const
{
    return { toX (n.start), toY (n.key) + 0.5f, juce::jmax (4.0f, (float) (n.length * pixelsPerQuarter) - 1.0f), (float) rowHeight - 1.0f };
}

int PianoRoll::noteAt (juce::Point<float> p) const
{
    for (int i = (int) notes.size(); --i >= 0;)
        if (noteBounds (notes[(size_t) i]).contains (p))
            return i;
    return -1;
}

void PianoRoll::sound (int key)
{
    if (key == soundingKey)
        return;
    if (soundingKey >= 0)
        input.push (juce::MidiMessage::noteOff (1, soundingKey));
    soundingKey = key;
    if (key >= 0)
        input.push (juce::MidiMessage::noteOn (1, key, (juce::uint8) 100));
}

void PianoRoll::commit (const juce::String& name)
{
    session.edit (name, [this] (SessionData& d)
    {
        auto* c = edit::find (d, clipId);
        if (c == nullptr)
            return;
        c->notes = notes;

        // Writing past the end makes the clip longer, in whole bars.
        const auto grid = session.getGrid();
        const double quarter = grid.tempo.samplesPerQuarter (grid.rate), bar = grid.tempo.samplesPerBar (grid.rate);
        double end = 0.0;
        for (auto& n : notes)
            end = juce::jmax (end, n.start + 1.0e-3);
        const double endOnTimeline = (double) (c->start - c->sourceOffset) + end * quarter;
        if (endOnTimeline > (double) c->getEnd())
            c->length = (juce::int64) std::llround (std::ceil (endOnTimeline / bar) * bar) - c->start;
    });
}

void PianoRoll::quantize()
{
    const double s = step();
    if (s <= 0.0 || notes.empty())
        return;
    for (int i = 0; i < (int) notes.size(); ++i)
        if (selected.empty() || selected.count (i) != 0)
            notes[(size_t) i].start = juce::jmax (0.0, std::round ((notes[(size_t) i].start + origin()) / s) * s - origin());
    commit ("Quantize");
}

void PianoRoll::removeSelected()
{
    std::vector<NoteData> kept;
    for (int i = 0; i < (int) notes.size(); ++i)
        if (selected.count (i) == 0)
            kept.push_back (notes[(size_t) i]);
    notes = std::move (kept);
    selected.clear();
    commit ("Delete Notes");
}

void PianoRoll::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    grabbedAt = e.position;
    before = notes;
    const auto grid = gridArea();

    if (e.x < keyWidth && e.y >= grid.getY() && e.y < grid.getBottom())
    {
        mode = Mode::keys;
        return sound (toKey (e.position.y));
    }
    if (e.y >= grid.getBottom() && e.y < grid.getBottom() + velocityHeight && e.x >= keyWidth)
    {
        mode = Mode::velocity;
        return mouseDrag (e);
    }
    if (! grid.contains (e.getPosition()) || session.isRecording())
        return;

    const int hit = noteAt (e.position);

    if (e.mods.isPopupMenu())
    {
        if (hit >= 0)
        {
            if (selected.count (hit) == 0)
                selected = { hit };
            removeSelected();
        }
        return;
    }

    if (hit < 0 && e.mods.isShiftDown())
    {
        mode = Mode::marquee;
        marquee = {};
        return;
    }

    if (hit < 0)
    {
        const double s = step(), at = toQuarter (e.position.x) + origin();
        NoteData n;
        n.start = juce::jmax (0.0, (s > 0.0 && ! e.mods.isAltDown() ? std::floor (at / s) * s : at) - origin());
        n.key = toKey (e.position.y);
        n.length = lastLength > 0.0 ? lastLength : s > 0.0 ? juce::jmin (1.0, s) : 1.0;
        notes.push_back (n);
        selected = { (int) notes.size() - 1 };
        before = notes;
        mode = Mode::resize;
        sound (n.key);
    }
    else
    {
        if (e.mods.isShiftDown() || e.mods.isCommandDown())
            selected.count (hit) != 0 ? (void) selected.erase (hit) : (void) selected.insert (hit);
        else if (selected.count (hit) == 0)
            selected = { hit };
        const auto r = noteBounds (notes[(size_t) hit]);
        mode = e.position.x > r.getRight() - juce::jmin (7.0f, r.getWidth() * 0.4f) ? Mode::resize : Mode::move;
        sound (notes[(size_t) hit].key);
    }
    repaint();
}

void PianoRoll::mouseDrag (const juce::MouseEvent& e)
{
    const double s = e.mods.isAltDown() ? 0.0 : step(), moved = (e.position.x - grabbedAt.x) / pixelsPerQuarter;

    switch (mode)
    {
        case Mode::keys:
            sound (toKey (e.position.y));
            break;

        case Mode::move:
        {
            if (selected.empty() || (e.getDistanceFromDragStart() < 3 && notes.size() == before.size()))
                break;
            const auto& lead = before[(size_t) *selected.begin()];
            double by = moved, earliest = 1.0e9;
            if (s > 0.0)
                by = std::round ((lead.start + origin() + moved) / s) * s - lead.start - origin();
            int keys = toKey (e.position.y) - toKey (grabbedAt.y);
            for (int i : selected)
            {
                earliest = juce::jmin (earliest, before[(size_t) i].start);
                keys = juce::jlimit (-before[(size_t) i].key, 127 - before[(size_t) i].key, keys);
            }
            by = juce::jmax (by, -earliest);
            for (int i : selected)
            {
                notes[(size_t) i].start = before[(size_t) i].start + by;
                notes[(size_t) i].key = before[(size_t) i].key + keys;
            }
            sound (lead.key + keys);
            break;
        }

        case Mode::resize:
            if (e.getDistanceFromDragStart() < 4)
                break;
            for (int i : selected)
            {
                auto& n = notes[(size_t) i];
                const auto& b = before[(size_t) i];
                const double end = b.start + b.length + moved;
                const double snappedEnd = s > 0.0 ? std::round ((end + origin()) / s) * s - origin() : end;
                n.length = juce::jmax (s > 0.0 ? juce::jmin (s, b.length) : 0.03, snappedEnd - b.start);
                lastLength = n.length;
            }
            break;

        case Mode::marquee:
            marquee = juce::Rectangle<float> (grabbedAt, e.position);
            selected.clear();
            for (int i = 0; i < (int) notes.size(); ++i)
                if (noteBounds (notes[(size_t) i]).intersects (marquee))
                    selected.insert (i);
            break;

        case Mode::velocity:
        {
            const auto lane = gridArea().getBottom();
            const int v = juce::jlimit (1, 127, juce::roundToInt (127.0f * (1.0f - (e.position.y - (float) lane - 4.0f) / (float) (velocityHeight - 8))));
            int nearest = -1;
            float best = 9.0f;
            for (int i = 0; i < (int) notes.size(); ++i)
                if (const float d = std::abs (toX (notes[(size_t) i].start) + 2.0f - e.position.x); d < best && (selected.empty() || selected.count (i) != 0))
                {
                    best = d;
                    nearest = i;
                }
            if (nearest >= 0)
                for (int i = 0; i < (int) notes.size(); ++i)          // chords share a start, so change them together
                    if (std::abs (notes[(size_t) i].start - notes[(size_t) nearest].start) < 1.0e-6 && (selected.empty() || selected.count (i) != 0))
                        notes[(size_t) i].velocity = v;
            break;
        }
        case Mode::none: break;
    }
    repaint();
}

void PianoRoll::mouseUp (const juce::MouseEvent&)
{
    sound (-1);
    const auto finished = std::exchange (mode, Mode::none);
    if (finished == Mode::none || finished == Mode::keys || finished == Mode::marquee)
        return repaint();

    const auto* c = clip();
    const auto same = [] (auto& a, auto& b) { return juce::exactlyEqual (a.start, b.start) && juce::exactlyEqual (a.length, b.length) && a.key == b.key && a.velocity == b.velocity; };
    if (c != nullptr && ! std::equal (notes.begin(), notes.end(), c->notes.begin(), c->notes.end(), same))
        commit (finished == Mode::velocity ? "Velocity" : notes.size() > c->notes.size() ? "Add Note" : "Edit Notes");
}

void PianoRoll::mouseMove (const juce::MouseEvent& e)
{
    const int hit = gridArea().contains (e.getPosition()) ? noteAt (e.position) : -1;
    if (hit < 0)
        return setMouseCursor (juce::MouseCursor::NormalCursor);
    const auto r = noteBounds (notes[(size_t) hit]);
    setMouseCursor (e.position.x > r.getRight() - juce::jmin (7.0f, r.getWidth() * 0.4f) ? juce::MouseCursor::RightEdgeResizeCursor : juce::MouseCursor::DraggingHandCursor);
}

bool PianoRoll::keyPressed (const juce::KeyPress& k)
{
    using K = juce::KeyPress;
    const auto shift = [this] (int by)
    {
        for (int i : selected)
            if (! juce::isPositiveAndBelow (notes[(size_t) i].key + by, 128))
                return;
        for (int i : selected)
            notes[(size_t) i].key += by;
        commit ("Transpose");
    };

    if (k == K ('q'))                                                          { quantize(); return true; }
    if (k == K (K::escapeKey))                                                 { juce::NullCheckedInvocation::invoke (onClose); return true; }
    if (k == K ('a', juce::ModifierKeys::commandModifier, 0))
    {
        for (int i = 0; i < (int) notes.size(); ++i) selected.insert (i);
        repaint();
        return true;
    }
    if (selected.empty())
        return false;
    if (k == K (K::deleteKey) || k == K (K::backspaceKey))                     { removeSelected(); return true; }
    if (k == K (K::upKey))                                                     { shift (1); return true; }
    if (k == K (K::downKey))                                                   { shift (-1); return true; }
    if (k == K (K::upKey, juce::ModifierKeys::shiftModifier, 0))               { shift (12); return true; }
    if (k == K (K::downKey, juce::ModifierKeys::shiftModifier, 0))             { shift (-12); return true; }
    return false;
}

void PianoRoll::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (e.mods.isCommandDown())
    {
        const double at = (e.position.x - keyWidth) / pixelsPerQuarter + viewStart;
        pixelsPerQuarter = juce::jlimit (8.0, 600.0, pixelsPerQuarter * std::pow (2.0, w.deltaY * 1.5));
        viewStart = juce::jmax (0.0, at - (e.position.x - keyWidth) / pixelsPerQuarter);
    }
    else
    {
        const bool sideways = e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY);
        if (sideways) viewStart = juce::jmax (0.0, viewStart - (std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY) * 400.0 / pixelsPerQuarter);
        else          scrollY -= juce::roundToInt (w.deltaY * 220.0f);
    }
    updateScroll();
    repaint();
}

void PianoRoll::scrollBarMoved (juce::ScrollBar* bar, double to)
{
    if (bar == &vertical) scrollY = juce::roundToInt (to);
    else                  viewStart = juce::jmax (0.0, to);
    repaint();
}

void PianoRoll::updateScroll()
{
    const auto grid = gridArea();
    const int height = 128 * rowHeight;
    scrollY = juce::jlimit (0, juce::jmax (0, height - grid.getHeight()), scrollY);
    vertical.setRangeLimits (0.0, height, juce::dontSendNotification);
    vertical.setCurrentRange (scrollY, grid.getHeight(), juce::dontSendNotification);

    const auto* c = clip();
    const auto g = session.getGrid();
    const double visible = grid.getWidth() / pixelsPerQuarter, end = c != nullptr ? (double) c->getEnd() / g.tempo.samplesPerQuarter (g.rate) : 0.0;
    horizontal.setRangeLimits (0.0, juce::jmax (end, viewStart) + visible, juce::dontSendNotification);
    horizontal.setCurrentRange (viewStart, visible, juce::dontSendNotification);
}

void PianoRoll::setPlayhead (juce::int64 p)
{
    if (std::exchange (playhead, p) != p)
        repaint (gridArea().withTop (barHeight).withBottom (getHeight()));
}

juce::String PianoRoll::keyName (int key) const
{
    if (drums)
        if (const auto* name = juce::MidiMessage::getRhythmInstrumentName (key))
            return name;
    return drums ? juce::String() : key % 12 == 0 ? juce::MidiMessage::getMidiNoteName (key, true, true, 3) : juce::String();
}

void PianoRoll::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
    g.setColour (colours::panel);
    g.fillRect (0, 0, getWidth(), barHeight);

    const auto grid = gridArea();
    const auto time = session.getGrid();
    const auto* c = clip();
    if (c == nullptr)
        return;

    const double quarter = time.tempo.samplesPerQuarter (time.rate);
    const float clipLeft = toX ((double) c->sourceOffset / quarter), clipRight = toX ((double) (c->sourceOffset + c->length) / quarter);

    {
        juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (grid);

        for (int key = toKey ((float) grid.getY()); key >= toKey ((float) grid.getBottom()); --key)
        {
            const float y = toY (key);
            g.setColour (isBlack (key) && ! drums ? colours::lane : colours::panel);
            g.fillRect ((float) grid.getX(), y, (float) grid.getWidth(), (float) rowHeight);
            g.setColour (colours::outline.withAlpha (key % 12 == 0 ? 0.9f : 0.35f));
            g.fillRect ((float) grid.getX(), y + rowHeight - 1.0f, (float) grid.getWidth(), 1.0f);
        }

        // Grid at the snap setting, never denser than 6 pixels
        double s = step() > 0.0 ? step() : 1.0;
        while (s * pixelsPerQuarter < 6.0) s *= 2.0;
        const double beat = 4.0 / time.tempo.unit, bar = beat * time.tempo.beats;
        for (auto i = (juce::int64) (viewStart / s); toX ((double) i * s - origin()) < (float) grid.getRight(); ++i)
        {
            const double q = (double) i * s;
            const bool onBar = std::abs (q / bar - std::round (q / bar)) < 1.0e-6, onBeat = std::abs (q / beat - std::round (q / beat)) < 1.0e-6;
            g.setColour (colours::text.withAlpha (onBar ? 0.22f : onBeat ? 0.10f : 0.04f));
            g.fillRect (toX (q - origin()), (float) grid.getY(), 1.0f, (float) grid.getHeight());
        }

        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.fillRect ((float) grid.getX(), (float) grid.getY(), clipLeft - (float) grid.getX(), (float) grid.getHeight());
        g.fillRect (clipRight, (float) grid.getY(), (float) grid.getRight() - clipRight, (float) grid.getHeight());

        for (int i = 0; i < (int) notes.size(); ++i)
        {
            const auto& n = notes[(size_t) i];
            const auto r = noteBounds (n);
            const bool on = selected.count (i) != 0;
            g.setColour ((on ? colours::solo : colours::accent).withMultipliedBrightness (0.5f + 0.5f * (float) n.velocity / 127.0f));
            g.fillRoundedRectangle (r, 2.0f);
            g.setColour (on ? juce::Colours::white : colours::outline);
            g.drawRoundedRectangle (r, 2.0f, 1.0f);
        }

        if (mode == Mode::marquee)
        {
            g.setColour (colours::accent.withAlpha (0.2f));
            g.fillRect (marquee);
            g.setColour (colours::accent);
            g.drawRect (marquee);
        }
    }

    // Keys
    {
        juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (0, grid.getY(), keyWidth, grid.getHeight());
        g.setFont (juce::FontOptions (10.0f));
        for (int key = toKey ((float) grid.getY()); key >= toKey ((float) grid.getBottom()); --key)
        {
            const juce::Rectangle<float> r (0, toY (key), (float) keyWidth - 1.0f, (float) rowHeight - 1.0f);
            const bool black = isBlack (key) && ! drums;
            g.setColour (key == soundingKey ? colours::accent : black ? juce::Colour (0xff22252a) : juce::Colour (0xffd5d8dc));
            g.fillRect (r);
            g.setColour (black ? colours::text : colours::outline);
            g.drawFittedText (keyName (key), r.toNearestInt().reduced (4, 0), drums ? juce::Justification::centredLeft : juce::Justification::centredRight, 1, 0.75f);
        }
    }

    // Ruler
    g.setColour (colours::panelLight);
    g.fillRect (0, barHeight, getWidth(), rulerHeight);
    g.setFont (juce::FontOptions (11.0f));
    const TimelineView view { viewStart, pixelsPerQuarter };       // in quarter notes rather than seconds
    TimeGrid inQuarters = time;
    inQuarters.rate = quarter;                                     // makes one "second" equal one quarter note
    inQuarters.tempo.bpm = 60.0;
    forEachGridLine (view, inQuarters, (float) grid.getWidth(), [&] (float x, juce::int64 bar, int beat, bool label)
    {
        if (! label || x < -1.0f) return;
        g.setColour (beat == 0 ? colours::text : colours::dimText);
        g.drawText (beat == 0 ? juce::String (bar + 1) : juce::String (bar + 1) + "." + juce::String (beat + 1),
                    juce::Rectangle<float> ((float) keyWidth + x + 3.0f, (float) barHeight, 50.0f, (float) rulerHeight), juce::Justification::centredLeft);
    });

    // Velocity
    g.setColour (colours::lane);
    g.fillRect (0, grid.getBottom(), getWidth() - 12, velocityHeight);
    g.setColour (colours::dimText);
    g.drawText ("Velocity", 6, grid.getBottom(), keyWidth - 8, velocityHeight, juce::Justification::centredLeft);
    {
        juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (grid.getX(), grid.getBottom(), grid.getWidth(), velocityHeight);
        for (int i = 0; i < (int) notes.size(); ++i)
        {
            const float h = (float) (velocityHeight - 8) * (float) notes[(size_t) i].velocity / 127.0f;
            g.setColour (selected.count (i) != 0 ? colours::solo : colours::accent);
            g.fillRect (toX (notes[(size_t) i].start), (float) (grid.getBottom() + velocityHeight - 4) - h, 4.0f, h);
        }
    }

    const float x = toX ((double) playhead / quarter - origin());
    if (x >= (float) keyWidth && x < (float) grid.getRight())
    {
        g.setColour (colours::text);
        g.fillRect (x, (float) barHeight, 1.0f, (float) (grid.getBottom() + velocityHeight - barHeight));
    }
}

void PianoRoll::resized()
{
    auto top = getLocalBounds().removeFromTop (barHeight).reduced (8, 4);
    closeButton.setBounds (top.removeFromRight (60));
    top.removeFromRight (6);
    zoomIn.setBounds (top.removeFromRight (26));
    zoomOut.setBounds (top.removeFromRight (26));
    top.removeFromRight (6);
    quantizeButton.setBounds (top.removeFromRight (96));
    title.setBounds (top.removeFromLeft (juce::jmin (220, top.getWidth() / 3)));
    hint.setBounds (top);
    const auto grid = gridArea();
    vertical.setBounds (getWidth() - 12, grid.getY(), 12, grid.getHeight());
    horizontal.setBounds (keyWidth, getHeight() - 12, grid.getWidth(), 12);
    updateScroll();
}
} // namespace sf
