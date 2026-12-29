#pragma once
#include "../AudioEngine/TrackRuntime.h"
#include "../Themes/StudioLookAndFeel.h"

namespace sf
{
/** The highest level since the last look. Several meters can show the same reading. */
struct Peaks
{
    float left = 0.0f, right = 0.0f;
    static Peaks take (PeakMeter& m) { return { m.takePeak (0), m.takePeak (1) }; }
};

/** Stereo peak meter, -60 to +3 dBFS, with a clip light that stays on until clicked. */
class LevelMeter final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit LevelMeter (bool isVertical) : vertical (isVertical) { setTooltip ("Peak level. Click to clear the clip light."); }

    void update (Peaks p)
    {
        for (int ch = 0; ch < 2; ++ch)
        {
            const float peak = ch == 0 ? p.left : p.right;
            clipped = clipped || peak > 1.0f;
            const float db = juce::Decibels::gainToDecibels (peak, -100.0f);
            const float next = juce::jmax (-100.0f, db, level[ch] - 1.0f);     // about 30 dB per second release
            if (std::abs (next - level[ch]) > 0.05f)
                repaint();
            level[ch] = next;
        }
    }

    void mouseDown (const juce::MouseEvent&) override { clipped = false; repaint(); }

    void paint (juce::Graphics& g) override
    {
        auto area = getLocalBounds().toFloat();
        auto light = vertical ? area.removeFromTop (4) : area.removeFromRight (4);
        vertical ? area.removeFromTop (1) : area.removeFromRight (1);
        g.setColour (clipped ? colours::record : colours::field);
        g.fillRect (light);

        juce::ColourGradient fill (colours::meterLow, area.getX(), area.getBottom(), colours::record,
                                   vertical ? area.getX() : area.getRight(), vertical ? area.getY() : area.getBottom(), false);
        fill.addColour (proportion (-18.0f), colours::meterLow);
        fill.addColour (proportion (-6.0f), colours::solo);

        for (int ch = 0; ch < 2; ++ch)
        {
            const float size = ((vertical ? area.getWidth() : area.getHeight()) - 1.0f) * 0.5f;
            const auto lane = vertical ? area.withWidth (size).translated ((float) ch * (size + 1.0f), 0)
                                       : area.withHeight (size).translated (0, (float) ch * (size + 1.0f));
            g.setColour (colours::field);
            g.fillRect (lane);
            const float p = proportion (level[ch]);
            g.setGradientFill (fill);
            g.fillRect (vertical ? lane.withTop (lane.getBottom() - p * lane.getHeight()) : lane.withWidth (p * lane.getWidth()));
        }
    }

private:
    static float proportion (float db) { return juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 63.0f); }
    const bool vertical;
    float level[2] { -100.0f, -100.0f };
    bool clipped = false;
};
} // namespace sf
