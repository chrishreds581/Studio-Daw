#include "StudioLookAndFeel.h"

namespace sf
{
juce::Colour colours::forTrack (int index)
{
    static const juce::uint32 palette[numTrackColours] = { 0xffe8384f, 0xffdd4a9c, 0xff9a55e0, 0xff5b6cf0, 0xff2f93ea, 0xff17a9b8,
                                                           0xff1fae7c, 0xff6cc04a, 0xffd9b92e, 0xffee8a2f, 0xffe0603a, 0xff8d97a3 };
    return juce::Colour (palette[(size_t) juce::jmax (0, index) % std::size (palette)]);
}

StudioLookAndFeel::StudioLookAndFeel()
    : LookAndFeel_V4 ({ colours::background, colours::panel, colours::panel, colours::outline, colours::text,
                        colours::control, colours::outline, colours::accent, colours::text })
{
    setColour (juce::TextButton::buttonColourId, colours::control);
    setColour (juce::TextButton::buttonOnColourId, colours::accent);
    setColour (juce::TextButton::textColourOffId, colours::text);
    setColour (juce::TextButton::textColourOnId, colours::outline);
    setColour (juce::ComboBox::backgroundColourId, colours::field);
    setColour (juce::ComboBox::textColourId, colours::text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxTextColourId, colours::text);
    setColour (juce::ScrollBar::thumbColourId, colours::control);
}

juce::Font StudioLookAndFeel::getTextButtonFont (juce::TextButton& b, int height)
{
    const bool single = b.getButtonText().length() == 1;
    return juce::Font (juce::FontOptions (juce::jmin (13.0f, (float) height * 0.62f), single ? juce::Font::bold : juce::Font::plain));
}

void StudioLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& base, bool over, bool down)
{
    const auto r = b.getLocalBounds().toFloat().reduced (1.0f);
    auto c = base.withMultipliedAlpha (b.isEnabled() || b.getToggleState() ? 1.0f : 0.5f);
    if (down)      c = c.darker (0.2f);
    else if (over) c = c.brighter (0.12f);

    g.setColour (c);
    g.fillRoundedRectangle (r, 3.0f);

    if (b.hasKeyboardFocus (false))
    {
        g.setColour (colours::accent);
        g.drawRoundedRectangle (r, 3.0f, 1.0f);
    }
}

void StudioLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float min, float max,
                                          juce::Slider::SliderStyle style, juce::Slider& s)
{
    if (style == juce::Slider::LinearHorizontal)
    {
        const float cy = (float) y + (float) h * 0.5f;
        const juce::Rectangle<float> slot ((float) x, cy - 2.0f, (float) w, 4.0f);
        g.setColour (colours::field);
        g.fillRoundedRectangle (slot, 2.0f);
        g.setColour (s.findColour (juce::Slider::trackColourId));
        g.fillRoundedRectangle (slot.withRight (pos), 2.0f);
        g.setColour (colours::text);
        g.fillRoundedRectangle (pos - 3.0f, cy - 6.0f, 6.0f, 12.0f, 2.0f);
        return;
    }

    if (style != juce::Slider::LinearVertical)
        return LookAndFeel_V4::drawLinearSlider (g, x, y, w, h, pos, min, max, style, s);

    // Fader slot and dB scale
    const float cx = (float) x + (float) w * 0.5f;
    g.setFont (juce::FontOptions (9.0f));

    for (int db : { 10, 5, 0, -5, -10, -20, -30, -40, -60 })
    {
        const float ty = (float) y + (1.0f - (float) s.valueToProportionOfLength (db)) * (float) h;
        g.setColour (db == 0 ? colours::text : colours::dimText.withAlpha (0.55f));
        g.fillRect (cx - 12.0f, ty - 0.5f, 24.0f, 1.0f);
        g.drawText (db == -60 ? juce::String ("inf") : juce::String (std::abs (db)),
                    juce::Rectangle<float> (cx - 34.0f, ty - 6.0f, 18.0f, 12.0f), juce::Justification::centredRight);
    }

    g.setColour (colours::field);
    g.fillRoundedRectangle (cx - 2.5f, (float) y - 4.0f, 5.0f, (float) h + 8.0f, 2.5f);

    // Cap: soft shadow, bevelled body, finger groove, coloured pointer line
    const juce::Rectangle<float> cap (cx - 12.0f, pos - 16.0f, 24.0f, 32.0f);
    for (int i = 4; --i >= 0;)
    {
        g.setColour (juce::Colours::black.withAlpha (0.12f));
        g.fillRoundedRectangle (cap.expanded ((float) i * 0.8f).translated (0, 2.0f + (float) i * 0.5f), 4.0f);
    }
    juce::ColourGradient body (juce::Colour (0xff9a9ea4), 0, cap.getY(), juce::Colour (0xff54585e), 0, cap.getBottom(), false);
    body.addColour (0.40, juce::Colour (0xff777b81));
    body.addColour (0.50, juce::Colour (0xff3c3f44));
    body.addColour (0.60, juce::Colour (0xff82868c));
    g.setGradientFill (body);
    g.fillRoundedRectangle (cap, 3.0f);
    g.setColour (juce::Colours::white.withAlpha (0.25f));
    g.fillRect (cap.getX() + 2.0f, cap.getY() + 1.0f, cap.getWidth() - 4.0f, 1.0f);
    g.setColour (s.findColour (juce::Slider::trackColourId).brighter (0.3f));
    g.fillRect (cap.getX() + 2.0f, pos - 1.0f, cap.getWidth() - 4.0f, 2.0f);
}

void StudioLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end, juce::Slider& s)
{
    const auto area = juce::Rectangle<int> (x, y, w, h).toFloat();
    const float size = juce::jmin (area.getWidth(), area.getHeight()) - 4.0f;
    const auto r = area.withSizeKeepingCentre (size, size);
    const auto c = r.getCentre();
    const float angle = start + pos * (end - start), centre = (start + end) * 0.5f;

    const auto arc = [&] (float from, float to, juce::Colour colour)
    {
        juce::Path p;
        p.addCentredArc (c.x, c.y, size * 0.5f, size * 0.5f, 0, from, to, true);
        g.setColour (colour);
        g.strokePath (p, juce::PathStrokeType (2.5f));
    };
    arc (start, end, colours::field);
    arc (juce::jmin (centre, angle), juce::jmax (centre, angle), s.findColour (juce::Slider::trackColourId));

    const auto knob = r.reduced (4.0f);
    g.setGradientFill ({ juce::Colour (0xff70747a), 0, knob.getY(), juce::Colour (0xff3c3f44), 0, knob.getBottom(), false });
    g.fillEllipse (knob);

    juce::Path pointer;
    pointer.addRoundedRectangle (-1.0f, -knob.getHeight() * 0.5f + 1.0f, 2.0f, knob.getHeight() * 0.4f, 1.0f);
    g.setColour (colours::text);
    g.fillPath (pointer, juce::AffineTransform::rotation (angle).translated (c));
}

void StudioLookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
    g.fillRoundedRectangle (0, 0, (float) w, (float) h, 3.0f);
    juce::Path arrow;
    const float cx = (float) w - 9.0f, cy = (float) h * 0.5f;
    arrow.addTriangle (cx - 3.5f, cy - 2.0f, cx + 3.5f, cy - 2.0f, cx, cy + 2.5f);
    g.setColour (colours::dimText.withMultipliedAlpha (box.isEnabled() ? 1.0f : 0.4f));
    g.fillPath (arrow);
}

void StudioLookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBounds (1, 1, box.getWidth() - 16, box.getHeight() - 2);
    label.setFont (getComboBoxFont (box));
}

void StudioLookAndFeel::drawScrollbar (juce::Graphics& g, juce::ScrollBar& bar, int x, int y, int w, int h, bool vertical,
                                       int thumbStart, int thumbSize, bool over, bool down)
{
    g.setColour (colours::background);
    g.fillRect (x, y, w, h);
    const auto thumb = vertical ? juce::Rectangle<int> (x, thumbStart, w, thumbSize) : juce::Rectangle<int> (thumbStart, y, thumbSize, h);
    g.setColour (bar.findColour (juce::ScrollBar::thumbColourId).brighter (over || down ? 0.2f : 0.0f));
    g.fillRoundedRectangle (thumb.toFloat().reduced (2.0f), 3.0f);
}
} // namespace sf
