#pragma once
#include "TimelineView.h"
#include "../ProjectManager/SessionController.h"
#include "../Themes/StudioLookAndFeel.h"
#include <set>

namespace sf
{
/** Edits the notes of one MIDI clip. Click to write, drag to move, drag the right edge to change length,
    right-click to delete, Shift-drag to select several. */
class PianoRoll final : public juce::Component, private juce::ScrollBar::Listener
{
public:
    explicit PianoRoll (SessionController&, MidiInputQueue&);
    ~PianoRoll() override;

    void open (const juce::String& clipId);
    const juce::String& getClipId() const         { return clipId; }
    /** Call when the session has changed; closes if the clip has gone. */
    void refresh();
    void setPlayhead (juce::int64);
    std::function<void()> onClose;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    enum class Mode { none, move, resize, marquee, velocity, keys };
    static constexpr int keyWidth = 76, barHeight = 32, rulerHeight = 18, velocityHeight = 54, rowHeight = 13;

    const ClipData* clip() const                  { return edit::find (session.getData(), clipId); }
    juce::Rectangle<int> gridArea() const;
    double origin() const;                        // quarter notes on the timeline where the content begins
    float toX (double quarter) const              { return (float) (keyWidth + (quarter + origin() - viewStart) * pixelsPerQuarter); }
    double toQuarter (float x) const              { return (x - keyWidth) / pixelsPerQuarter + viewStart - origin(); }
    float toY (int key) const                     { return (float) (gridArea().getY() + (127 - key) * rowHeight - scrollY); }
    int toKey (float y) const                     { return juce::jlimit (0, 127, 127 - (int) std::floor ((y - (float) gridArea().getY() + (float) scrollY) / rowHeight)); }
    juce::Rectangle<float> noteBounds (const NoteData&) const;
    int noteAt (juce::Point<float>) const;
    double step() const;                          // snap in quarter notes, 0 when off
    void commit (const juce::String& name);
    void quantize();
    void removeSelected();
    void sound (int key);                         // plays a key until the next call; -1 for none
    void scrollBarMoved (juce::ScrollBar*, double) override;
    void updateScroll();
    juce::String keyName (int) const;

    SessionController& session;
    MidiInputQueue& input;
    juce::String clipId;
    std::vector<NoteData> notes, before;          // being shown; as they were when the drag began
    std::set<int> selected;
    bool drums = false;
    Mode mode = Mode::none;
    juce::Point<float> grabbedAt;
    juce::Rectangle<float> marquee;
    int soundingKey = -1, scrollY = 0;
    double viewStart = 0.0, pixelsPerQuarter = 80.0, lastLength = 0.0;
    juce::int64 playhead = 0;

    juce::Label title, hint;
    juce::TextButton quantizeButton { "Quantize (Q)" }, zoomOut { "-" }, zoomIn { "+" }, closeButton { "Close" };
    juce::ScrollBar vertical { true }, horizontal { false };
};
} // namespace sf
