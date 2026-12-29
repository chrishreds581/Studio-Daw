#pragma once
#include "LevelMeter.h"
#include "../ProjectManager/SessionController.h"
#include <juce_audio_utils/juce_audio_utils.h>

namespace sf
{
/** The controls a track shows in both the arrangement and the console.
    Each edit goes to the session, which updates every view of the track. */
class TrackControls : public juce::Component
{
public:
    TrackControls (SessionController&, juce::String trackId, int index, juce::Slider::SliderStyle faderStyle);

    virtual void refresh (const juce::StringArray& inputNames, bool recording);
    void showLevels (Peaks p) { meter.update (p); }
    const juce::String& getTrackId() const { return id; }

    static void setUpFader (juce::Slider&, juce::Slider::SliderStyle);

protected:
    void showMenu();

    SessionController& session;
    const juce::String id;
    const int number;
    const juce::Colour colour;

    juce::Label name;
    juce::TextButton arm { "R" }, monitor { "I" }, mute { "M" }, solo { "S" };
    juce::ComboBox input;
    juce::Slider gain, pan;
    LevelMeter meter { true };

private:
    juce::StringArray shownInputs;
    bool locked = false;
};

/** One vertical strip in the console. */
class ChannelStrip final : public TrackControls
{
public:
    static constexpr int width = 96;
    ChannelStrip (SessionController& s, juce::String trackId, int index);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent& e) override { if (e.mods.isPopupMenu()) showMenu(); }
};

/** The console: a strip per track, and the master fader on the right. */
class Console final : public juce::Component
{
public:
    explicit Console (SessionController&);
    void rebuild();
    void refresh (const juce::StringArray& inputNames, bool recording);
    void showLevels (const std::vector<Peaks>& tracks, Peaks master);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    static constexpr int masterWidth = 112;
    SessionController& session;
    juce::Viewport viewport;
    juce::Component holder;
    std::vector<std::unique_ptr<ChannelStrip>> strips;
    juce::Slider master;
    LevelMeter masterMeter { true };
};
} // namespace sf
