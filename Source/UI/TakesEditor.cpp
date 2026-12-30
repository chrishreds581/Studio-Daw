#include "TakesEditor.h"

namespace sf
{
using juce::int64;
static constexpr auto everything = std::numeric_limits<int64>::max() / 4;

TakesEditor::Lane::Lane (TakesEditor& o, const TakeData& take) : owner (o), id (take.id)
{
    name.setText (take.name, juce::dontSendNotification);
    name.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    name.setEditable (false, true);
    look::follow (name, juce::Label::textColourId, [] { return colours::text; });
    name.onTextChange = [this] { owner.edit ("Rename Take", [this, to = name.getText()] (TrackData& t) { for (auto& k : t.takes) if (k.id == id) k.name = to; }); };
    use.setTooltip ("Hear all of this take");
    use.onClick = [this] { owner.choose (id, 0, everything); };
    remove.setTooltip ("Forget this take. Parts you have chosen stay, and so does the recording on disk.");
    remove.onClick = [this]
    {
        // This lane goes with it, so wait until the click is over.
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<TakesEditor> (&owner), take = id]
        {
            if (safe != nullptr)
                safe->edit ("Forget Take", [take] (TrackData& t) { t.takes.erase (std::remove_if (t.takes.begin(), t.takes.end(), [&] (auto& k) { return k.id == take; }), t.takes.end()); });
        });
    };
    for (auto* b : { &use, &remove })
    {
        b->setWantsKeyboardFocus (false);
        addAndMakeVisible (b);
    }
    addAndMakeVisible (name);
    setMouseCursor (juce::MouseCursor::IBeamCursor);
}

void TakesEditor::Lane::resized()
{
    auto r = getLocalBounds().removeFromLeft (TrackRow::headerWidth).reduced (10, 15);
    remove.setBounds (r.removeFromRight (24));
    r.removeFromRight (4);
    use.setBounds (r.removeFromRight (44));
    r.removeFromRight (6);
    name.setBounds (r);
}

int64 TakesEditor::Lane::at (const juce::MouseEvent& e) const
{
    return (int64) (juce::jmax (0.0, owner.view.toSeconds (e.position.x - (float) TrackRow::headerWidth)) * owner.session.getGrid().rate);
}

void TakesEditor::Lane::mouseDown (const juce::MouseEvent& e)
{
    dragging = false;
    from = to = at (e);
}

void TakesEditor::Lane::mouseDrag (const juce::MouseEvent& e)
{
    if (e.getMouseDownX() < TrackRow::headerWidth || owner.session.isRecording())
        return;
    dragging = dragging || std::abs (e.getDistanceFromDragStartX()) > 3;
    to = at (e);
    repaint();
}

void TakesEditor::Lane::mouseUp (const juce::MouseEvent& e)
{
    if (std::exchange (dragging, false))
        owner.choose (id, juce::jmin (from, to), juce::jmax (from, to));
    else if (e.getMouseDownX() >= TrackRow::headerWidth && e.getNumberOfClicks() == 1)
        juce::NullCheckedInvocation::invoke (owner.onSeek, from);
    repaint();
}

void TakesEditor::Lane::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.getMouseDownX() >= TrackRow::headerWidth)
        owner.choose (id, 0, everything);
}

void TakesEditor::Lane::paint (juce::Graphics& g)
{
    const auto* t = owner.session.getTrack (owner.trackId);
    const auto* take = owner.find (id);
    if (t == nullptr || take == nullptr)
        return;

    auto area = getLocalBounds().withTrimmedBottom (1);
    look::drawPanel (g, area.removeFromLeft (TrackRow::headerWidth), colours::panel);
    g.setColour (colours::lane);
    g.fillRect (area);
    g.reduceClipRegion (area);

    const auto grid = owner.session.getGrid();
    const auto x = [&] (int64 p) { return (float) area.getX() + owner.view.toX ((double) p / grid.rate); };
    forEachGridLine (owner.view, grid, (float) area.getWidth(), [&] (float at, int64, int beat, bool)
    {
        g.setColour (colours::text.withAlpha (beat == 0 ? 0.09f : 0.035f));
        g.fillRect ((float) area.getX() + at, 0.0f, 1.0f, (float) getHeight());
    });

    const auto colour = t->colour != 0 ? juce::Colour (t->colour) : colours::forTrack (mix::indexOf (owner.session.getData(), owner.trackId));
    const auto chosen = edit::getChosenParts (*t, *take);
    for (auto& c : take->clips)
    {
        const auto r = juce::Rectangle<float>::leftTopRightBottom (x (c.start), 3.0f, x (c.getEnd()), (float) getHeight() - 4.0f);
        const auto visible = r.getIntersection (area.toFloat());
        if (visible.isEmpty())
            continue;

        const auto draw = [&] (juce::Rectangle<float> part, bool on)
        {
            part = part.getIntersection (visible);
            if (part.isEmpty())
                return;
            juce::Graphics::ScopedSaveState saved (g);
            g.reduceClipRegion (part.getSmallestIntegerContainer());
            g.setColour (on ? colour.withMultipliedBrightness (0.5f) : colours::control);
            g.fillRoundedRectangle (r, 3.0f);
            g.setColour (on ? colour.brighter (1.0f) : colours::dimText.withAlpha (0.65f));
            const double start = (double) c.sourceOffset / grid.rate + (visible.getX() - r.getX()) / owner.view.pixelsPerSecond;
            owner.waveforms.get (owner.session.getAudioFolder().getChildFile (c.file))
                .drawChannels (g, visible.toNearestInt(), start, start + visible.getWidth() / owner.view.pixelsPerSecond, 1.0f);
        };
        draw (visible, false);
        for (auto& part : chosen)
            draw (juce::Rectangle<float>::leftTopRightBottom (x (part.start), r.getY(), x (part.end), r.getBottom()), true);
        g.setColour (colours::outline);
        g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
    }

    if (dragging)
    {
        const auto r = juce::Rectangle<float>::leftTopRightBottom (x (juce::jmin (from, to)), 1.0f, x (juce::jmax (from, to)), (float) getHeight() - 2.0f);
        g.setColour (colours::text.withAlpha (0.22f));
        g.fillRect (r);
        g.setColour (colours::text);
        g.drawRect (r, 1.0f);
    }
    g.setColour (colours::text);
    g.fillRect ((float) area.getX() + owner.view.toX (owner.playhead) - 0.5f, 0.0f, 1.0f, (float) getHeight());
}

//==============================================================================
TakesEditor::TakesEditor (SessionController& s, const TimelineView& v, WaveformCache& w) : session (s), view (v), waveforms (w)
{
    title.setFont (juce::FontOptions (14.0f, juce::Font::bold));
    look::follow (title, juce::Label::textColourId, [] { return colours::text; });
    look::follow (hint, juce::Label::textColourId, [] { return colours::dimText; });
    hint.setText ("Drag across a take to hear that part. Double-click to use all of it.", juce::dontSendNotification);
    hint.setFont (juce::FontOptions (12.0f));
    forget.setTooltip ("Keep only takes that something was chosen from");
    forget.onClick = [this]
    {
        edit ("Forget Unused Takes", [] (TrackData& t)
        {
            const auto now = t;
            t.takes.erase (std::remove_if (t.takes.begin(), t.takes.end(), [&] (auto& k) { return edit::getChosenParts (now, k).empty(); }), t.takes.end());
        });
    };
    close.onClick = [this] { juce::NullCheckedInvocation::invoke (onClose); };
    for (auto* b : { &forget, &close })
    {
        b->setWantsKeyboardFocus (false);
        addAndMakeVisible (b);
    }
    addAndMakeVisible (title);
    addAndMakeVisible (hint);
    viewport.setViewedComponent (&holder, false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);
}

const TakeData* TakesEditor::find (const juce::String& takeId) const
{
    if (const auto* t = session.getTrack (trackId))
        for (auto& k : t->takes)
            if (k.id == takeId) return &k;
    return nullptr;
}

void TakesEditor::edit (const juce::String& name, const std::function<void (TrackData&)>& change)
{
    session.edit (name, [&] (SessionData& d) { for (auto& t : d.tracks) if (t.id == trackId) change (t); });
}

void TakesEditor::choose (const juce::String& takeId, int64 from, int64 to)
{
    edit ("Choose Take", [&, half = (int64) (session.getGrid().rate * 0.005)] (TrackData& t) { edit::chooseTake (t, takeId, from, to, half); });
}

void TakesEditor::open (const juce::String& id)
{
    trackId = id;
    lanes.clear();
    refresh();
}

void TakesEditor::refresh()
{
    if (trackId.isEmpty())
        return;
    const auto* t = session.getTrack (trackId);
    if (t == nullptr || t->takes.empty())
    {
        trackId = {};
        lanes.clear();
        return juce::NullCheckedInvocation::invoke (onClose);
    }

    title.setText ("Takes: " + t->name, juce::dontSendNotification);
    bool same = lanes.size() == t->takes.size();
    for (size_t i = 0; same && i < lanes.size(); ++i)
        same = lanes[i]->id == t->takes[i].id;
    if (! same)
    {
        lanes.clear();
        for (auto& k : t->takes)
        {
            lanes.push_back (std::make_unique<Lane> (*this, k));
            holder.addAndMakeVisible (*lanes.back());
        }
        if (getParentComponent() != nullptr)
            getParentComponent()->resized();        // how tall this wants to be has changed
        resized();
    }
    for (size_t i = 0; i < lanes.size(); ++i)
        lanes[i]->name.setText (t->takes[i].name, juce::dontSendNotification);
    repaint();
}

void TakesEditor::setPlayhead (double seconds)
{
    if (juce::exactlyEqual (seconds, playhead))
        return;
    for (double s : { playhead, seconds })
        viewport.repaint (TrackRow::headerWidth + (int) view.toX (s) - 2, 0, 5, viewport.getHeight());
    playhead = seconds;
}

void TakesEditor::resized()
{
    auto r = getLocalBounds();
    auto bar = r.removeFromTop (barHeight).reduced (8, 4);
    close.setBounds (bar.removeFromRight (60));
    bar.removeFromRight (4);
    forget.setBounds (bar.removeFromRight (150));
    title.setBounds (bar.removeFromLeft (TrackRow::headerWidth - 8));
    hint.setBounds (bar);
    viewport.setBounds (r);
    holder.setSize (r.getWidth(), juce::jmax (1, (int) lanes.size() * laneHeight));
    for (size_t i = 0; i < lanes.size(); ++i)
        lanes[i]->setBounds (0, (int) i * laneHeight, holder.getWidth(), laneHeight);
}

void TakesEditor::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
    look::drawPanel (g, getLocalBounds().removeFromTop (barHeight), colours::panelLight);
}
} // namespace sf
