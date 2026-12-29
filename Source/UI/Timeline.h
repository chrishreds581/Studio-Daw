#pragma once
#include "TrackControls.h"

namespace sf
{
/** What part of the timeline is visible; shared by the ruler and every lane. */
struct TimelineView
{
    double start = 0.0, pixelsPerSecond = 60.0;     // seconds
    double toSeconds (float x) const { return start + x / pixelsPerSecond; }
    float  toX (double seconds) const { return (float) ((seconds - start) * pixelsPerSecond); }
};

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

class TimeRuler final : public juce::Component
{
public:
    explicit TimeRuler (const TimelineView& v) : view (v) {}
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent& e) override { seek (e); }
    void mouseDrag (const juce::MouseEvent& e) override { seek (e); }
    std::function<void (double)> onSeek;
    double playhead = 0.0;

private:
    void seek (const juce::MouseEvent& e) { onSeek (juce::jmax (0.0, view.toSeconds (e.position.x))); }
    const TimelineView& view;
};

/** One track in the arrangement: controls on the left, clips on the right. */
class TrackRow final : public TrackControls
{
public:
    static constexpr int headerWidth = 288, height = 72;

    TrackRow (PluginUi&, juce::String trackId, int index, const TimelineView&, WaveformCache&);

    void refresh (const juce::StringArray& inputNames, bool recording) override;
    void tick (double playhead);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

    int selectedClip = -1;
    std::function<void (TrackRow*, int clip)> onSelect;
    std::function<void (double)> onSeek;

private:
    juce::Rectangle<int> laneBounds() const { return getLocalBounds().withTrimmedLeft (headerWidth); }
    juce::Rectangle<float> clipBounds (juce::int64 start, juce::int64 length, double rate) const;

    const TimelineView& view;
    WaveformCache& waveforms;
    juce::TextButton plugins { "FX" };
    double lastPlayhead = 0.0;
};
} // namespace sf
