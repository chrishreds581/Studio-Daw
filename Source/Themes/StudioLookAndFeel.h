#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace sf
{
namespace colours
{
    const juce::Colour background { 0xff121315 }, lane { 0xff18191c }, laneAlt { 0xff1d1f22 },
                       panel { 0xff26282c }, panelLight { 0xff303338 }, control { 0xff3d4147 },
                       field { 0xff0e0f11 }, outline { 0xff08090a }, text { 0xffeceef0 }, dimText { 0xff969ba2 },
                       accent { 0xff2f93ea }, record { 0xfff23b45 }, solo { 0xfff5cb3a },
                       mute { 0xfff0803a }, monitor { 0xff2fb4e4 }, meterLow { 0xff3fd07f };

    constexpr int numTrackColours = 12;
    /** Tracks cycle through these in order. */
    juce::Colour forTrack (int index);
}

/** The default theme: flat near-black charcoal, with colour reserved for tracks and state. */
class StudioLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    StudioLookAndFeel();
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    juce::Font getTextButtonFont (juce::TextButton&, int height) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float min, float max,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end,
                           juce::Slider&) override;
    int getSliderThumbRadius (juce::Slider& s) override { return s.isVertical() ? 16 : 7; }
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int, int, int, int, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override { return juce::Font (juce::FontOptions (12.0f)); }
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
    void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int x, int y, int w, int h, bool vertical,
                        int thumbStart, int thumbSize, bool over, bool down) override;
};
} // namespace sf
