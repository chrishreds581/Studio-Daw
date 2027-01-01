#pragma once
#include "ArrangeEditor.h"
#include "TrackControls.h"

namespace sf
{
/** Builds waveform overviews in the background, one per audio file. */
class WaveformCache final : private juce::ChangeListener
{
public:
    WaveformCache() { formats.registerBasicFormats(); }
    juce::AudioThumbnail& get (const juce::File&);
    std::function<void()> onUpdate;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override { juce::NullCheckedInvocation::invoke (onUpdate); }
    juce::AudioFormatManager formats;
    juce::AudioThumbnailCache cache { 256 };
    std::map<juce::String, std::unique_ptr<juce::AudioThumbnail>> thumbnails;
};

/** Bars along the top. Click the lower part to move the playhead; drag along the upper part to set the loop. */
class TimeRuler final : public juce::Component, public juce::SettableTooltipClient
{
public:
    TimeRuler (SessionController& s, const TimelineView& v) : session (s), view (v)
    {
        setTooltip ("Click to move the playhead. Drag along the top edge to set a loop. Right-click to change the tempo from a bar.");
    }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    /** The time signatures on offer. */
    static constexpr std::pair<int, int> signatures[] { { 4, 4 }, { 3, 4 }, { 2, 4 }, { 5, 4 }, { 6, 4 }, { 7, 4 }, { 6, 8 }, { 7, 8 }, { 9, 8 }, { 12, 8 } };
    std::function<void (juce::int64)> onSeek;
    /** See ArrangeEditor::onStretch. */
    std::function<void (std::vector<StretchRequest>, const juce::String&, std::function<void (SessionData&)>)> onStretch;
    double playhead = 0.0;

private:
    static constexpr int loopHeight = 10;
    juce::int64 at (const juce::MouseEvent&) const;
    static juce::String describe (const Tempo&);
    void showTempoMenu (juce::int64 bar);
    void editTempo (juce::int64 bar);
    void changeTempo (const juce::String& name, const std::function<void (SessionData&)>&, bool audioFollows);
    SessionController& session;
    const TimelineView& view;
    bool settingLoop = false;
    juce::int64 loopFrom = 0;
    Loop dragged;
};

/** One track in the arrangement: controls on the left, clips on the right. */
class TrackRow final : public TrackControls
{
public:
    static constexpr int headerWidth = 288, shortest = 72, tallest = 240;
    /** Dragging the lower edge of any header changes the height of every track; double-click resets it. */
    std::function<void (int)> heightChosen;
    /** A click on a header that selects, and a header being dragged to a new place (`dropped` on letting go). */
    std::function<void (const juce::ModifierKeys&, bool released)> headerClicked;
    std::function<void (int yInList, bool dropped)> headerDragged;

    TrackRow (PluginUi&, ArrangeEditor&, juce::String trackId, int index, const TimelineView&, WaveformCache&);

    void refresh (const juce::StringArray& inputNames, bool recording) override;
    void tick (double playhead);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    juce::Rectangle<int> laneBounds() const { return getLocalBounds().withTrimmedLeft (headerWidth); }
    static juce::Point<float> inLane (const juce::MouseEvent& e) { return e.position.translated (-(float) headerWidth, 0.0f); }
    juce::Rectangle<int> selectionArea() const override { return getLocalBounds().removeFromLeft (headerWidth).withTrimmedBottom (1); }
    void paintClip (juce::Graphics&, const TrackData&, const ClipData&);

    // Drawing automation over the clips
    const juce::String& shownLane() const;
    std::vector<AutomationPoint> shownPoints() const;
    float heightOf (float value) const;                          // y of a value on this lane
    int pointAt (juce::Point<float>) const;
    void paintAutomation (juce::Graphics&);
    void automationMouseDown (const juce::MouseEvent&);
    void automationMouseDrag (const juce::MouseEvent&);
    void showLaneMenu();

    ArrangeEditor& editor;
    bool editing = false, onHeader = false, reordering = false;
    bool onLowerEdge (const juce::MouseEvent& e) const { return e.eventComponent == this && e.x < headerWidth && e.y >= getHeight() - 7; }
    int heightAtStart = 0, edgesAbove = 0;          // while the edge is being dragged

    const TimelineView& view;
    WaveformCache& waveforms;
    juce::TextButton plugins { "FX" }, automation { "A" }, laneChooser, takes;
    std::vector<AutomationPoint> draft;       // while a point is held
    int held = -1;
    double lastPlayhead = 0.0;
};
} // namespace sf
