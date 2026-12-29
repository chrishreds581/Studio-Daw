#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace sf
{
namespace colours
{
    const juce::Colour background { 0xff17191c }, panel { 0xff24272c }, panelLight { 0xff31353b },
                       outline { 0xff0d0e10 }, text { 0xffe6e8eb }, dimText { 0xff9aa1ab },
                       accent { 0xffe0913a }, record { 0xffe5484d }, solo { 0xffe8c547 },
                       mute { 0xff5aa9e6 }, monitor { 0xff57c785 }, clip { 0xff3d5a73 }, wave { 0xffa9cdec };
}

/** "Modern Graphite Studio", the first of the planned themes. */
class GraphiteLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    GraphiteLookAndFeel();
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float min, float max,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end,
                           juce::Slider&) override;
    int getSliderThumbRadius (juce::Slider&) override { return 11; }
};
} // namespace sf
