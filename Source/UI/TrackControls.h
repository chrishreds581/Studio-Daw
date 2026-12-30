#pragma once
#include "LevelMeter.h"
#include "PluginUi.h"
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
    void showLevels (Peaks p) { meter.update (p); }
    const juce::String& getTrackId() const { return id; }

    ~TrackControls() override;

    static void setUpFader (juce::Slider&, juce::Slider::SliderStyle);

protected:
    void showMenu();
    /** Opens the menu for a right-click anywhere on the controls, including the name. Returns true if handled. */
    bool handledByMenu (const juce::MouseEvent&);

    PluginUi& pluginUi;
    SessionController& session;
    const juce::String id;
    const int number;
    juce::Colour colour;

    juce::Label name;
    juce::TextButton arm { "R" }, monitor { "I" }, mute { "M" }, solo { "S" };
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

/** One vertical strip in the console. */
class ChannelStrip final : public TrackControls
{
public:
    ChannelStrip (PluginUi&, juce::String trackId, int index);
    void refresh (const juce::StringArray& inputNames, bool recording) override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent& e) override { handledByMenu (e); }

private:
    InsertRack rack;
};

/** The console: a strip per track, and the master fader on the right. */
class Console final : public juce::Component
{
public:
    explicit Console (PluginUi&);
    void rebuild();
    /** Wider strips, for the full-window Mix view. */
    void setLarge (bool);
    void refresh (const juce::StringArray& inputNames, bool recording);
    void showLevels (const std::vector<Peaks>& tracks, Peaks master);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    static constexpr int masterWidth = 112;
    int stripWidth = 96;
    PluginUi& pluginUi;
    SessionController& session;
    juce::Viewport viewport;
    juce::Component holder;
    std::vector<std::unique_ptr<ChannelStrip>> strips;
    juce::Slider master;
    LevelMeter masterMeter { true };
};
} // namespace sf
