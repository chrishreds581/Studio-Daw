#include "ArrangeEditor.h"

namespace sf
{
using juce::int64;

juce::Rectangle<float> ArrangeEditor::bounds (const ClipData& c, float rowHeight) const
{
    const double r = rate();
    return { view.toX ((double) c.start / r), 2.0f, juce::jmax (2.0f, (float) ((double) c.length / r * view.pixelsPerSecond)), rowHeight - 5.0f };
}

ArrangeEditor::Hit ArrangeEditor::hitTest (int track, juce::Point<float> p, float rowHeight) const
{
    if (! juce::isPositiveAndBelow (track, (int) tracks().size()))
        return {};

    const auto& clips = tracks()[(size_t) track].clips;
    for (auto c = clips.rbegin(); c != clips.rend(); ++c)
    {
        const auto r = bounds (*c, rowHeight);
        if (! r.contains (p))
            continue;

        const float edge = juce::jmin (7.0f, r.getWidth() * 0.25f), scale = r.getWidth() / (float) juce::jmax ((int64) 1, c->length);
        if (! c->isMidi() && r.getWidth() > 30.0f && p.y < 16.0f)
        {
            if (std::abs (p.x - (r.getX() + (float) c->fadeIn * scale)) < 7.0f)      return { c->id, Zone::fadeIn };
            if (std::abs (p.x - (r.getRight() - (float) c->fadeOut * scale)) < 7.0f) return { c->id, Zone::fadeOut };
        }
        if (p.x < r.getX() + edge)     return { c->id, Zone::start };
        if (p.x > r.getRight() - edge) return { c->id, Zone::end };
        return { c->id, Zone::body };
    }
    return {};
}

juce::MouseCursor ArrangeEditor::cursorFor (Zone z)
{
    using C = juce::MouseCursor;
    switch (z)
    {
        case Zone::start:   return C::LeftEdgeResizeCursor;
        case Zone::end:     return C::RightEdgeResizeCursor;
        case Zone::fadeIn:
        case Zone::fadeOut: return C::LeftRightResizeCursor;
        case Zone::body:    return C::DraggingHandCursor;
        case Zone::none:    break;
    }
    return C::NormalCursor;
}

void ArrangeEditor::mouseDown (int track, juce::Point<float> p, float rowHeight, const juce::ModifierKeys& mods, juce::Component& target)
{
    lastTrack = track;
    preview.reset();
    pending = nullptr;
    grabbed = hitTest (track, p, rowHeight);
    grabbedAt = p;

    if (grabbed.zone == Zone::none)
    {
        if (! mods.isShiftDown() && ! mods.isCommandDown())
            setSelection ({});
        if (mods.isPopupMenu())
            return showMenu (target);
        const auto at = (int64) (juce::jmax (0.0, view.toSeconds (p.x)) * rate());
        return onSeek (mods.isAltDown() ? at : session.getGrid().snap (at));
    }

    const bool already = selection.count (grabbed.clip) != 0;
    if (mods.isShiftDown() || mods.isCommandDown())
    {
        if (already) selection.erase (grabbed.clip);
        else         selection.insert (grabbed.clip);
    }
    else if (! already)
    {
        selection = { grabbed.clip };
    }
    juce::NullCheckedInvocation::invoke (onChange);

    if (mods.isPopupMenu())
    {
        grabbed = {};
        showMenu (target);
    }
}

std::function<void (SessionData&)> ArrangeEditor::currentDrag (juce::Point<float> p, float rowHeight, bool snapping) const
{
    const auto* clip = edit::find (session.getData(), grabbed.clip);
    if (clip == nullptr)
        return {};

    auto grid = session.getGrid();
    if (! snapping)
        grid.division = 0.0;

    const auto raw = (int64) std::llround ((p.x - grabbedAt.x) / view.pixelsPerSecond * grid.rate);
    const auto snapped = [&] (int64 edge) { return grid.snap (juce::jmax ((int64) 0, edge + raw)) - edge; };
    const auto s = selection;

    switch (grabbed.zone)
    {
        case Zone::body:
        {
            const int rows = (int) std::floor (p.y / rowHeight);
            return [s, delta = snapped (clip->start), rows] (SessionData& d) { edit::move (d, s, delta, rows); };
        }
        case Zone::start:   return [s, delta = snapped (clip->start)] (SessionData& d)    { edit::trimStart (d, s, delta); };
        case Zone::end:     return [s, delta = snapped (clip->getEnd())] (SessionData& d) { edit::trimEnd (d, s, delta); };
        case Zone::fadeIn:  return [s, to = clip->fadeIn + raw] (SessionData& d)          { edit::setFades (d, s, to, {}); };
        case Zone::fadeOut: return [s, to = clip->fadeOut - raw] (SessionData& d)         { edit::setFades (d, s, {}, to); };
        case Zone::none:    break;
    }
    return {};
}

void ArrangeEditor::mouseDrag (juce::Point<float> p, float rowHeight, const juce::ModifierKeys& mods)
{
    if (grabbed.zone == Zone::none || session.isRecording() || (preview == nullptr && p.getDistanceFrom (grabbedAt) < 4.0f))
        return;

    pending = currentDrag (p, rowHeight, ! mods.isAltDown());
    if (pending == nullptr)
        return;

    preview = std::make_unique<SessionData> (session.getData());
    pending (*preview);
    juce::NullCheckedInvocation::invoke (onChange);
}

void ArrangeEditor::mouseUp()
{
    if (preview != nullptr && pending != nullptr)
    {
        const char* name = grabbed.zone == Zone::body ? "Move" : grabbed.zone == Zone::start || grabbed.zone == Zone::end ? "Trim" : "Fade";
        preview.reset();
        session.edit (name, std::exchange (pending, nullptr));
    }
    preview.reset();
    grabbed = {};
    juce::NullCheckedInvocation::invoke (onChange);
}

void ArrangeEditor::doubleClick (int track, juce::Point<float> p, float rowHeight)
{
    if (! juce::isPositiveAndBelow (track, (int) tracks().size()) || ! tracks()[(size_t) track].isInstrument)
        return;

    if (const auto hit = hitTest (track, p, rowHeight); hit.zone != Zone::none)
        return onOpenMidi (hit.clip);

    // An empty bar to write in
    const auto grid = session.getGrid();
    const auto bar = grid.map.barAt (juce::jmax (0.0, view.toSeconds (p.x)) * grid.rate);
    ClipData c;
    c.id = juce::Uuid().toString();
    c.start = (int64) std::llround (grid.map.barToSample (bar));
    c.length = (int64) std::llround (grid.map.barToSample (bar + 1)) - c.start;
    c.name = tracks()[(size_t) track].name;
    if (session.edit ("Add Clip", [&] (SessionData& d)
        {
            if (d.sampleRate <= 0.0) d.sampleRate = grid.rate;
            d.tracks[(size_t) track].clips.push_back (c);
        }))
    {
        setSelection ({ c.id });
        onOpenMidi (c.id);
    }
}

void ArrangeEditor::run (const juce::String& name, const std::function<void (SessionData&, edit::Selection&)>& f)
{
    session.edit (name, [&] (SessionData& d) { f (d, selection); });
    juce::NullCheckedInvocation::invoke (onChange);
}

void ArrangeEditor::selectAll()
{
    edit::Selection all;
    for (auto& t : session.getData().tracks)
        for (auto& c : t.clips)
            all.insert (c.id);
    setSelection (std::move (all));
}

Loop ArrangeEditor::getSelectedRange() const
{
    Loop l { std::numeric_limits<int64>::max(), 0 };
    for (auto& id : selection)
        if (const auto* c = edit::find (session.getData(), id))
        {
            l.start = juce::jmin (l.start, c->start);
            l.end = juce::jmax (l.end, c->getEnd());
        }
    return l.isActive() ? l : Loop();
}

bool ArrangeEditor::keyPressed (const juce::KeyPress& k, int64 at)
{
    using K = juce::KeyPress;
    const auto cmd = juce::ModifierKeys::commandModifier;
    const bool any = ! selection.empty();
    const auto step = session.getGrid().stepInSamples (getSelectedRange().start);
    const auto nudge = [&] (int direction)
    {
        const auto by = (int64) std::llround (direction * (step > 0.0 ? step : session.getGrid().rate * 0.01));
        run ("Nudge", [by] (SessionData& d, edit::Selection& s) { edit::move (d, s, by, 0); });
    };

    if (k == K ('a', cmd, 0))                       { selectAll(); return true; }
    if (k == K ('v', cmd, 0) && ! clipboard.empty()) { run ("Paste", [&] (SessionData& d, edit::Selection& s) { edit::paste (d, clipboard, at, lastTrack, s); }); return true; }
    if (k == K ('s') || k == K ('t'))               { run ("Split", [at] (SessionData& d, edit::Selection& s) { edit::split (d, s, at); }); return true; }
    if (! any)
        return false;

    if (k == K ('c', cmd, 0))                       { clipboard = edit::copy (session.getData(), selection); return true; }
    if (k == K ('x', cmd, 0))                       { clipboard = edit::copy (session.getData(), selection); run ("Cut", [] (SessionData& d, edit::Selection& s) { edit::remove (d, s); s.clear(); }); return true; }
    if (k == K ('d', cmd, 0) || k == K ('d'))       { run ("Duplicate", [step] (SessionData& d, edit::Selection& s) { edit::duplicate (d, s, step); }); return true; }
    if (k == K (K::deleteKey) || k == K (K::backspaceKey)) { run ("Delete", [] (SessionData& d, edit::Selection& s) { edit::remove (d, s); s.clear(); }); return true; }
    if (k == K (K::leftKey))                        { nudge (-1); return true; }
    if (k == K (K::rightKey))                       { nudge (1); return true; }
    if (k == K (K::upKey, cmd, 0))                  { run ("Clip Gain", [] (SessionData& d, edit::Selection& s) { edit::changeGain (d, s, 1.0f); }); return true; }
    if (k == K (K::downKey, cmd, 0))                { run ("Clip Gain", [] (SessionData& d, edit::Selection& s) { edit::changeGain (d, s, -1.0f); }); return true; }
    return false;
}

void ArrangeEditor::showMenu (juce::Component& target)
{
    const auto at = playhead;
    const bool free = ! session.isRecording(), any = free && ! selection.empty();
    bool audio = false;
    const ClipData* midi = nullptr;
    for (auto& id : selection)
        if (const auto* c = edit::find (session.getData(), id))
            (c->isMidi() ? (void) (midi = c) : (void) (audio = true));

    const auto key = [this, at] (juce::KeyPress k) { return [this, at, k] { keyPressed (k, at); }; };
    const auto cmd = juce::ModifierKeys::commandModifier;
    juce::PopupMenu m;
    if (midi != nullptr)
    {
        m.addItem ("Edit notes", [this, id = midi->id] { onOpenMidi (id); });
        m.addItem ("Export as MIDI file...", [this, clip = *midi]
        {
            chooser = std::make_unique<juce::FileChooser> ("Export MIDI", session.getFile().getSiblingFile (juce::File::createLegalFileName (clip.name) + ".mid"), "*.mid");
            chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [this, clip] (const auto& c)
            {
                if (c.getResult() != juce::File())
                    onProblem (SessionController::exportMidiFile (clip, session.getGrid().map, c.getResult().withFileExtension ("mid")));
            });
        });
        m.addSeparator();
    }
    if (const auto& all = session.getData().tracks; juce::isPositiveAndBelow (lastTrack, (int) all.size()) && ! all[(size_t) lastTrack].takes.empty())
    {
        m.addItem ("Choose takes...", [this, id = all[(size_t) lastTrack].id] { onOpenTakes (id); });
        m.addSeparator();
    }
    m.addItem ("Split at playhead  (S)", free, false, key (juce::KeyPress ('s')));
    m.addItem ("Duplicate  (D)", any, false, key (juce::KeyPress ('d')));
    m.addSeparator();
    m.addItem ("Cut", any, false, key (juce::KeyPress ('x', cmd, 0)));
    m.addItem ("Copy", any, false, key (juce::KeyPress ('c', cmd, 0)));
    m.addItem ("Paste at playhead", free && ! clipboard.empty(), false, key (juce::KeyPress ('v', cmd, 0)));
    m.addItem ("Delete", any, false, key (juce::KeyPress (juce::KeyPress::deleteKey)));

    if (audio)
    {
        juce::PopupMenu gain;
        for (int db : { 6, 3, 1, -1, -3, -6, -12 })
            gain.addItem ((db > 0 ? "+" : "") + juce::String (db) + " dB", [this, db] { run ("Clip Gain", [db] (SessionData& d, edit::Selection& s) { edit::changeGain (d, s, (float) db); }); });
        gain.addSeparator();
        gain.addItem ("Reset to 0 dB", [this] { run ("Clip Gain", [] (SessionData& d, edit::Selection& s) { for (auto& t : d.tracks) for (auto& c : t.clips) if (s.count (c.id)) c.gainDb = 0.0f; }); });
        m.addSeparator();
        m.addSubMenu ("Clip gain", gain, any);
        m.addItem ("Crossfade with the clip underneath", any, false, [this] { run ("Crossfade", [] (SessionData& d, edit::Selection& s) { edit::crossfade (d, s); }); });
        m.addItem ("Remove fades", any, false, [this] { run ("Remove Fades", [] (SessionData& d, edit::Selection& s) { edit::setFades (d, s, 0, 0); }); });
        m.addItem ("Reverse", any, false, [this] { run ("Reverse", [] (SessionData& d, edit::Selection& s) { edit::reverse (d, s); }); });
    }
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target).withMousePosition());
}
} // namespace sf
