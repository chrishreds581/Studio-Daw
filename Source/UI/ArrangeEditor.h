#pragma once
#include "TimelineView.h"
#include "../ProjectManager/SessionController.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace sf
{
/** Selecting and editing clips with the mouse and keyboard. Tracks draw from tracks(), which includes an edit in
    progress, so what you see while dragging is exactly what you get on letting go. */
class ArrangeEditor final
{
public:
    enum class Zone { none, body, start, end, fadeIn, fadeOut };
    struct Hit { juce::String clip; Zone zone = Zone::none; };

    ArrangeEditor (SessionController& s, const TimelineView& v) : session (s), view (v) {}

    const std::vector<TrackData>& tracks() const  { return preview != nullptr ? preview->tracks : session.getData().tracks; }
    double rate() const                           { return session.getGrid().rate; }
    juce::Rectangle<float> bounds (const ClipData&, float rowHeight) const;      // relative to the lane
    Hit hitTest (int track, juce::Point<float>, float rowHeight) const;
    static juce::MouseCursor cursorFor (Zone);

    void mouseDown (int track, juce::Point<float>, float rowHeight, const juce::ModifierKeys&, juce::Component&);
    void mouseDrag (juce::Point<float>, float rowHeight, const juce::ModifierKeys&);
    void mouseUp();
    void doubleClick (int track, juce::Point<float>, float rowHeight);
    bool keyPressed (const juce::KeyPress&, juce::int64 playhead);

    void selectAll();
    void setSelection (edit::Selection s)         { selection = std::move (s); juce::NullCheckedInvocation::invoke (onChange); }
    const edit::Selection& getSelection() const   { return selection; }
    /** The box being dragged over clips: across in lane pixels, down from the top of the first track. */
    juce::Rectangle<float> getBox() const         { return box; }
    /** The selection's extent, or an inactive loop if nothing is selected. */
    Loop getSelectedRange() const;

    std::function<void()> onChange;
    std::function<void (juce::int64)> onSeek;
    std::function<void (const juce::String& clipId)> onOpenMidi;
    std::function<void (const juce::String& trackId)> onOpenTakes;
    /** Makes the files, showing progress, then changes the clips together with `also`. */
    std::function<void (std::vector<StretchRequest>, const juce::String& undoName, std::function<void (SessionData&)> also)> onStretch;
    std::function<void (const juce::Result&)> onProblem;
    juce::int64 playhead = 0;

private:
    void run (const juce::String& name, const std::function<void (SessionData&, edit::Selection&)>&);
    void showMenu (juce::Component&);
    juce::PopupMenu speedMenu (juce::Component&);
    /** One request for each selected recording. */
    void stretchSelected (const std::function<std::optional<StretchRequest> (const ClipData&)>&);
    void askSpeed (juce::Component&);
    void askTempo (juce::Component&);
    std::function<void (SessionData&)> currentDrag (juce::Point<float>, float rowHeight, bool snapping) const;

    SessionController& session;
    const TimelineView& view;
    edit::Selection selection;
    edit::Clipboard clipboard;
    int lastTrack = 0;
    bool boxing = false;
    juce::Point<float> boxStart;
    juce::Rectangle<float> box;
    edit::Selection boxKeeps;       // what was selected before, when adding with Shift or Cmd

    Hit grabbed;
    juce::Point<float> grabbedAt;
    std::unique_ptr<SessionData> preview;
    std::function<void (SessionData&)> pending;
    std::unique_ptr<juce::FileChooser> chooser;
};
} // namespace sf
