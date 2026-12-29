#pragma once
#include "../AudioEngine/TrackRuntime.h"
#include "../Themes/GraphiteLookAndFeel.h"

namespace sf
{
/** Stereo LED-style peak meter, -60 to +3 dBFS, with a clip light that stays on until clicked. */
class LevelMeter final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit LevelMeter (bool isVertical) : vertical (isVertical) { setTooltip ("Peak level. Click to clear the clip light."); }

    void update (PeakMeter* meter)
    {
        for (int ch = 0; ch < 2; ++ch)
        {
            const float peak = meter != nullptr ? meter->takePeak (ch) : 0.0f;
            clipped = clipped || peak > 1.0f;
            const float db = juce::Decibels::gainToDecibels (peak, -100.0f);
            const float next = juce::jmax (db, level[ch] - 1.0f);     // about 30 dB per second release
            if (std::abs (next - level[ch]) > 0.05f)
                repaint();
            level[ch] = juce::jmax (-100.0f, next);
        }
    }

    void mouseDown (const juce::MouseEvent&) override { clipped = false; repaint(); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::outline);
        auto area = getLocalBounds().reduced (1);
        auto light = vertical ? area.removeFromTop (6) : area.removeFromRight (6);
        g.setColour (clipped ? colours::record : juce::Colour (0xff3a2022));
        g.fillRect (light.reduced (vertical ? 0 : 1, vertical ? 1 : 0));

        constexpr float lo = -60.0f, hi = 3.0f;
        const int length = vertical ? area.getHeight() : area.getWidth();
        const int segments = length / 4;

        for (int ch = 0; ch < 2; ++ch)
        {
            const auto lane = vertical ? area.withWidth (area.getWidth() / 2).withX (area.getX() + ch * (area.getWidth() / 2))
                                       : area.withHeight (area.getHeight() / 2).withY (area.getY() + ch * (area.getHeight() / 2));
            for (int i = 0; i < segments; ++i)
            {
                const float db = lo + (hi - lo) * ((float) i + 0.5f) / (float) segments;
                const auto c = db > -1.0f ? colours::record : db > -12.0f ? colours::solo : colours::monitor;
                g.setColour (level[ch] >= db ? c : c.withMultipliedBrightness (0.22f));
                if (vertical) g.fillRect (lane.getX() + 1, area.getBottom() - (i + 1) * 4 + 1, lane.getWidth() - 1, 3);
                else          g.fillRect (area.getX() + i * 4, lane.getY() + 1, 3, lane.getHeight() - 1);
            }
        }
    }

private:
    const bool vertical;
    float level[2] { -100.0f, -100.0f };
    bool clipped = false;
};
} // namespace sf
