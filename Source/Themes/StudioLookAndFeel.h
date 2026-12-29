#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace sf
{
namespace colours
{
    const juce::Colour background { 0xff161a1f }, lane { 0xff1c2127 }, laneAlt { 0xff20262d },
                       panel { 0xff272e36 }, panelLight { 0xff343d47 }, control { 0xff3f4954 },
                       field { 0xff12161a }, outline { 0xff0c0f12 }, text { 0xffe4e9ee }, dimText { 0xff8f9ba8 },
                       accent { 0xff3fa7f0 }, record { 0xfff0474d }, solo { 0xfff2c53d },
                       mute { 0xfff08a3c }, monitor { 0xff35b8e0 }, meterLow { 0xff3ccf91 };

    /** Tracks cycle through these in order. */
    juce::Colour forTrack (int index);
}

/** The default theme: flat dark slate, with colour reserved for tracks and state. */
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
