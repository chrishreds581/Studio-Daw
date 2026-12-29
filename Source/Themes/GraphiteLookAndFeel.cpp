#include "GraphiteLookAndFeel.h"

namespace sf
{
GraphiteLookAndFeel::GraphiteLookAndFeel()
    : LookAndFeel_V4 ({ colours::background, colours::panel, colours::panel, colours::outline, colours::text,
                        colours::panelLight, colours::text, colours::accent, colours::text })
{
    setColour (juce::TextButton::buttonColourId, colours::panelLight);
    setColour (juce::TextButton::textColourOffId, colours::text);
    setColour (juce::TextButton::textColourOnId, colours::outline);
    setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff1c1e22));
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::ScrollBar::thumbColourId, colours::panelLight.brighter (0.2f));
}

void GraphiteLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& base, bool over, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (1.0f);
    auto c = base;
    if (down)      c = c.darker (0.25f);
    else if (over) c = c.brighter (0.08f);

    g.setGradientFill ({ c.brighter (0.12f), 0, r.getY(), c.darker (0.18f), 0, r.getBottom(), false });
    g.fillRoundedRectangle (r, 3.5f);
    g.setColour (juce::Colours::white.withAlpha (0.10f));
    g.drawLine (r.getX() + 3, r.getY() + 1, r.getRight() - 3, r.getY() + 1);
    g.setColour (colours::outline);
    g.drawRoundedRectangle (r, 3.5f, 1.0f);

    if (b.hasKeyboardFocus (false))
    {
        g.setColour (colours::accent);
        g.drawRoundedRectangle (r.reduced (1.0f), 3.0f, 1.0f);
    }
}

void GraphiteLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float min, float max,
                                            juce::Slider::SliderStyle style, juce::Slider& s)
{
    if (style != juce::Slider::LinearHorizontal)
    {
        LookAndFeel_V4::drawLinearSlider (g, x, y, w, h, pos, min, max, style, s);
        return;
    }

    const float cy = (float) y + (float) h * 0.5f;
    juce::Rectangle<float> slot ((float) x, cy - 2.5f, (float) w, 5.0f);
    g.setColour (colours::outline);
    g.fillRoundedRectangle (slot, 2.5f);
    g.setColour (colours::accent.withAlpha (0.55f));
    g.fillRoundedRectangle (slot.withRight (pos).reduced (0, 1.2f), 1.3f);

    // Unity mark
    if (s.getMinimum() < 0.0 && s.getMaximum() > 0.0)
    {
        const float zero = (float) x + (float) s.valueToProportionOfLength (0.0) * (float) w;
        g.setColour (colours::dimText);
        g.fillRect (zero - 0.5f, cy - 8.0f, 1.0f, 4.0f);
    }

    // Brushed-metal cap
    juce::Rectangle<float> cap (pos - 10.0f, cy - 7.0f, 20.0f, 14.0f);
    g.setColour (juce::Colours::black.withAlpha (0.45f));
    g.fillRoundedRectangle (cap.translated (0, 1.5f), 2.5f);
    juce::ColourGradient metal (juce::Colour (0xff8b9099), cap.getX(), 0, juce::Colour (0xff8b9099), cap.getRight(), 0, false);
    metal.addColour (0.42, juce::Colour (0xffd9dce0));
    metal.addColour (0.5,  juce::Colour (0xff6d727a));
    metal.addColour (0.58, juce::Colour (0xffd9dce0));
    g.setGradientFill (metal);
    g.fillRoundedRectangle (cap, 2.5f);
    g.setColour (colours::outline);
    g.drawRoundedRectangle (cap, 2.5f, 1.0f);
    g.fillRect (pos - 0.75f, cap.getY() + 1, 1.5f, cap.getHeight() - 2);
}

void GraphiteLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&)
{
    const auto area = juce::Rectangle<int> (x, y, w, h).toFloat();
    const float size = juce::jmin (area.getWidth(), area.getHeight()) - 4.0f;
    const auto r = area.withSizeKeepingCentre (size, size);
    const auto c = r.getCentre();
    const float angle = start + pos * (end - start), centre = (start + end) * 0.5f;

    juce::Path arc;
    arc.addCentredArc (c.x, c.y, size * 0.5f, size * 0.5f, 0, juce::jmin (centre, angle), juce::jmax (centre, angle), true);
    g.setColour (colours::accent);
    g.strokePath (arc, juce::PathStrokeType (2.0f));

    const auto knob = r.reduced (3.5f);
    g.setGradientFill ({ juce::Colour (0xff5b616a), knob.getX(), knob.getY(), juce::Colour (0xff272a2f), knob.getRight(), knob.getBottom(), false });
    g.fillEllipse (knob);
    g.setColour (colours::outline);
    g.drawEllipse (knob, 1.0f);

    juce::Path pointer;
    pointer.addRoundedRectangle (-1.0f, -knob.getHeight() * 0.5f + 1.0f, 2.0f, knob.getHeight() * 0.35f, 1.0f);
    g.setColour (colours::text);
    g.fillPath (pointer, juce::AffineTransform::rotation (angle).translated (c));
}
} // namespace sf
