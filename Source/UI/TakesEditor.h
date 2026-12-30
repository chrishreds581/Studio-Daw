#pragma once
#include "Timeline.h"

namespace sf
{
/** Every take on one track, lined up with the arrangement above. Drag across a take to hear that part of it. */
class TakesEditor final : public juce::Component
{
public:
    TakesEditor (SessionController&, const TimelineView&, WaveformCache&);

    void open (const juce::String& trackId);
    const juce::String& getTrackId() const          { return trackId; }
    /** Call when the session has changed; closes if there are no takes left. */
    void refresh();
    void setPlayhead (double seconds);
    int getWantedHeight() const                     { return barHeight + (int) lanes.size() * laneHeight + 2; }

    std::function<void()> onClose;
    std::function<void (juce::int64)> onSeek;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    static constexpr int barHeight = 30, laneHeight = 56;

    struct Lane final : public juce::Component
    {
        Lane (TakesEditor&, const TakeData&);
        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        juce::int64 at (const juce::MouseEvent&) const;

        TakesEditor& owner;
        const juce::String id;
        juce::Label name;
        juce::TextButton use { "Use" }, remove { "x" };
        juce::int64 from = 0, to = 0;               // being dragged over
        bool dragging = false;
    };

    const TakeData* find (const juce::String& takeId) const;
    void edit (const juce::String& name, const std::function<void (TrackData&)>&);
    void choose (const juce::String& takeId, juce::int64 from, juce::int64 to);

    SessionController& session;
    const TimelineView& view;
    WaveformCache& waveforms;
    juce::String trackId;
    juce::Label title, hint;
    juce::TextButton forget { "Forget Unused Takes" }, close { "Close" };
    juce::Viewport viewport;
    juce::Component holder;
    std::vector<std::unique_ptr<Lane>> lanes;
    double playhead = 0.0;
};
} // namespace sf
