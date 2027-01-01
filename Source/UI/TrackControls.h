#pragma once
#include "LevelMeter.h"
#include "MixerUi.h"
#include <juce_audio_utils/juce_audio_utils.h>

namespace sf
{
/** The controls a track shows in both the arrangement and the console.
    Each edit goes to the session, which updates every view of the track. */
class TrackControls : public juce::Component, private juce::ChangeListener
{
public:
    TrackControls (PluginUi&, juce::String trackId, int index, juce::Slider::SliderStyle faderStyle);

    virtual void refresh (const juce::StringArray& inputNames, bool recording);
    virtual void showLevels (Peaks p) { meter.update (p); }
    /** Moves the controls along with their automation. Call regularly. */
    virtual void followAutomation();
    const juce::String& getTrackId() const { return id; }
    /** Outlines the tracks that are selected. */
    void paintOverChildren (juce::Graphics&) override;
    bool isSelected() const { return pluginUi.selectedTracks.count (id) != 0; }

    ~TrackControls() override;

    static void setUpFader (juce::Slider&, juce::Slider::SliderStyle);
    /** Connects a slider to a track's level or pan, including automation. */
    static void connect (juce::Slider&, SessionController&, const juce::String& trackId, const juce::String& target);
    static void setUpWriteButton (juce::TextButton&, SessionController&, const juce::String& trackId);

protected:
    /** This track, or every selected track if this is one of them. */
    std::vector<juce::String> together() const;
    virtual juce::Rectangle<int> selectionArea() const { return getLocalBounds(); }
    void showMenu();
    /** Opens the menu for a right-click anywhere on the controls, including the name. Returns true if handled. */
    bool handledByMenu (const juce::MouseEvent&);

    PluginUi& pluginUi;
    SessionController& session;
    const juce::String id;
    const int number;
    juce::Colour colour;

    juce::Label name;
    juce::TextButton arm { "R" }, monitor { "I" }, mute { "M" }, solo { "S" }, write { "W" };
    juce::ComboBox input;
    juce::TextButton instrument;       // takes the input's place on instrument tracks
    juce::Slider gain, pan;
    LevelMeter meter { true };

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void chooseCustomColour();
    void setColourTo (juce::Colour);
    juce::StringArray shownInputs;
    juce::Component::SafePointer<juce::ColourSelector> colourPicker;
    bool locked = false;
};

/** A thin edge to drag to make things bigger or smaller. Double-click goes back to the normal size. */
class ResizeGrip final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit ResizeGrip (bool sideways) : horizontal (sideways)
    {
        setMouseCursor (sideways ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::UpDownResizeCursor);
    }
    std::function<void()> started, reset;
    std::function<void (int)> dragged;          // distance from where the drag began
    void mouseDown (const juce::MouseEvent&) override { if (started) started(); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto moved = e.getScreenPosition() - e.getMouseDownScreenPosition();
        if (dragged) dragged (horizontal ? moved.x : moved.y);
    }
    void mouseDoubleClick (const juce::MouseEvent&) override { if (reset) reset(); }
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void paint (juce::Graphics& g) override
    {
        if (! isMouseOverOrDragging()) return;
        g.setColour (colours::accent.withAlpha (0.8f));
        g.fillRect (horizontal ? getLocalBounds().withSizeKeepingCentre (2, getHeight()) : getLocalBounds().withSizeKeepingCentre (getWidth(), 2));
    }

private:
    const bool horizontal;
};

/** One vertical strip in the console. */
class ChannelStrip final : public TrackControls
{
public:
    ChannelStrip (PluginUi&, juce::String trackId, int index);
    void refresh (const juce::StringArray& inputNames, bool recording) override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void followAutomation() override;
    void mouseDown (const juce::MouseEvent& e) override { handledByMenu (e); }
    /** Tracks first, then buses, then VCAs. */
    int getGroup() const { return isVca ? 2 : isBus ? 1 : 0; }
    void showLevels (Peaks) override;
    /** On the Mix page there is room for a VU meter, and the theme's choice of sections applies. */
    void setLarge (bool);
    void lookAndFeelChanged() override { arrangeParts(); }

private:
    void arrangeParts();
    InsertRack rack;
    SendRack sends;
    VuMeter vu;
    bool large = false;
    juce::TextButton output, polarity { juce::String::fromUTF8 ("\xc3\x98") };
    bool isBus = false, isVca = false;
};

/** The console: a strip per track, bus and VCA, and the master on the right. */
class Console final : public juce::Component
{
public:
    explicit Console (PluginUi&);
    void rebuild();
    /** Wider strips, for the full-window Mix view. */
    void setLarge (bool);
    void refresh (const juce::StringArray& inputNames, bool recording);
    void showLevels (const std::map<juce::String, Peaks>& byTrack, Peaks master);
    void followAutomation();
    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;
    /** Widths the user has dragged the strips to, for the docked console and the Mix page; 0 means the normal width. */
    void setChosenWidths (int docked, int mix);
    std::function<void (int docked, int mix)> widthsChanged;
    static constexpr int narrowest = 80, widest = 260;

private:
    static constexpr int masterWidth = 124;
    int getStripWidth() const;
    void layStripsOut();
    void chooseWidth (int);
    int dockedWidth = 0, mixWidth = 0, themeWidth = 0, widthAtStart = 0;
    std::vector<std::unique_ptr<ResizeGrip>> grips;
    bool large = false;
    PluginUi& pluginUi;
    SessionController& session;
    juce::Viewport viewport;
    juce::Component holder;
    std::vector<std::unique_ptr<ChannelStrip>> strips;
    juce::Slider master;
    InsertRack masterRack;
    juce::TextButton masterWrite { "W" }, masterLane { "A" };
    LevelMeter masterMeter { true };
    VuMeter vuLeft, vuRight;
};
} // namespace sf
