#include "StudioLookAndFeel.h"

namespace sf
{
void StudioLookAndFeel::takeColours()
{
    const auto onAccent = colours::accent.contrasting (0.95f);
    setColourScheme ({ colours::panel, colours::panel, colours::panel, colours::outline, colours::text,
                       colours::control, onAccent, colours::accent, colours::text });
    setColour (juce::TextButton::buttonColourId, colours::control);
    setColour (juce::TextButton::buttonOnColourId, colours::accent);
    setColour (juce::TextButton::textColourOffId, colours::text);
    setColour (juce::TextButton::textColourOnId, juce::Colour (0xff101214));
    setColour (juce::ComboBox::backgroundColourId, colours::field);
    setColour (juce::ComboBox::textColourId, colours::text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxTextColourId, colours::text);
    setColour (juce::ScrollBar::thumbColourId, colours::control);
    setColour (juce::ToggleButton::textColourId, colours::text);
    setColour (juce::ToggleButton::tickColourId, colours::text);
    setColour (juce::Label::textColourId, colours::text);
    setColour (juce::TextEditor::backgroundColourId, colours::field);
    setColour (juce::TextEditor::textColourId, colours::text);
}

juce::Font StudioLookAndFeel::getTextButtonFont (juce::TextButton& b, int height)
{
    const bool single = b.getButtonText().length() == 1;
    return juce::Font (juce::FontOptions (juce::jmin (13.0f, (float) height * 0.62f), single ? juce::Font::bold : juce::Font::plain));
}

void StudioLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& base, bool over, bool down)
{
    const auto r = b.getLocalBounds().toFloat().reduced (1.0f);
    const bool lit = b.getToggleState();
    const float strength = b.isEnabled() || lit ? 1.0f : 0.5f;
    auto c = base;
    if (over && ! down) c = c.brighter (0.10f);

    // A recess, then a cap that sits up out of it, or down in it while pressed
    g.setColour (juce::Colours::black.withAlpha (0.38f * strength));
    g.fillRoundedRectangle (r.expanded (0.5f).translated (0, down ? 0.0f : 0.8f), 3.5f);
    const auto cap = down ? r.translated (0, 0.5f) : r.withTrimmedBottom (0.5f);
    const auto top = down ? c.darker (0.25f) : c.brighter (lit ? 0.25f : 0.16f), bottom = down ? c.darker (0.05f) : c.darker (lit ? 0.08f : 0.18f);
    g.setGradientFill ({ top.withMultipliedAlpha (strength), 0, cap.getY(), bottom.withMultipliedAlpha (strength), 0, cap.getBottom(), false });
    g.fillRoundedRectangle (cap, 3.0f);
    if (lit)
    {
        // Lit from inside
        const auto centre = cap.getCentre();
        juce::ColourGradient glow (juce::Colours::white.withAlpha (0.38f), centre.x, centre.y, juce::Colours::transparentWhite, centre.x, cap.getY() - cap.getWidth() * 0.35f, true);
        g.setGradientFill (glow);
        g.fillRoundedRectangle (cap, 3.0f);
    }
    if (! down)
    {
        g.setColour (juce::Colours::white.withAlpha ((c.getPerceivedBrightness() > 0.6f ? 0.45f : 0.14f) * strength));
        g.fillRect (cap.getX() + 2.5f, cap.getY(), cap.getWidth() - 5.0f, 1.0f);
    }
    if (b.hasKeyboardFocus (false))
    {
        g.setColour (colours::accent);
        g.drawRoundedRectangle (r, 3.0f, 1.0f);
    }
}

/** A long-throw fader cap: machined body, ribbed ends, dished middle and a pointer line. */
static void drawFaderCap (juce::Graphics& g, float cx, float cy, juce::Colour track, bool held)
{
    const auto c = look::materialColour (look::current().caps, track);
    const bool pale = c.getPerceivedBrightness() > 0.5f;
    const juce::Rectangle<float> cap (cx - 13.0f, cy - 19.0f, 26.0f, 38.0f);

    for (int i = 6; --i >= 0;)
    {
        g.setColour (juce::Colours::black.withAlpha (0.085f));
        g.fillRoundedRectangle (cap.expanded ((float) i * 0.9f, (float) i * 0.7f).translated (0, 3.0f + (float) i * 0.6f), 4.5f);
    }

    // The sides, seen just past the top
    g.setGradientFill ({ c.darker (0.5f), cap.getX(), 0, c.darker (0.9f), cap.getRight(), 0, false });
    g.fillRoundedRectangle (cap, 3.5f);
    const auto top = cap.reduced (1.6f, 1.0f);
    juce::ColourGradient body (c.brighter (0.55f), 0, top.getY(), c.darker (0.45f), 0, top.getBottom(), false);
    body.addColour (0.10, c.brighter (0.22f));
    body.addColour (0.30, c.darker (0.05f));
    body.addColour (0.47, c.darker (0.55f));                     // the finger dish
    body.addColour (0.53, c.darker (0.30f));
    body.addColour (0.68, c.brighter (0.28f));
    body.addColour (0.90, c.darker (0.12f));
    g.setGradientFill (body);
    g.fillRoundedRectangle (top, 2.8f);

    // A soft vertical sheen, as on turned metal or plastic
    juce::ColourGradient sheen (juce::Colours::transparentWhite, top.getX(), 0, juce::Colours::transparentBlack, top.getRight(), 0, false);
    sheen.addColour (0.25, juce::Colours::white.withAlpha (pale ? 0.20f : 0.10f));
    sheen.addColour (0.55, juce::Colours::transparentWhite);
    sheen.addColour (0.95, juce::Colours::black.withAlpha (0.18f));
    g.setGradientFill (sheen);
    g.fillRoundedRectangle (top, 2.8f);

    for (int side : { -1, 1 })
        for (int i = 0; i < 3; ++i)
        {
            const float y = cy + (float) side * (9.0f + (float) i * 3.0f);
            g.setColour (juce::Colours::black.withAlpha (0.35f));
            g.fillRect (top.getX() + 2.0f, y, top.getWidth() - 4.0f, 1.0f);
            g.setColour (juce::Colours::white.withAlpha (pale ? 0.35f : 0.13f));
            g.fillRect (top.getX() + 2.0f, y + 1.0f, top.getWidth() - 4.0f, 0.7f);
        }

    const bool own = look::current().caps == Theme::Material::track;
    const auto line = own ? juce::Colours::white : pale && track.getPerceivedBrightness() > 0.75f ? track.darker (0.6f) : track.brighter (0.25f);
    g.setColour (juce::Colours::black.withAlpha (0.55f));
    g.fillRect (top.getX(), cy - 2.0f, top.getWidth(), 4.0f);
    if (held)
    {
        g.setColour (line.withAlpha (0.30f));
        g.fillRect (top.getX(), cy - 4.0f, top.getWidth(), 8.0f);
    }
    g.setColour (line);
    g.fillRect (top.getX() + 0.5f, cy - 1.0f, top.getWidth() - 1.0f, 2.0f);
}

void StudioLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float min, float max,
                                          juce::Slider::SliderStyle style, juce::Slider& s)
{
    if (style == juce::Slider::LinearHorizontal)
    {
        const float cy = (float) y + (float) h * 0.5f;
        const juce::Rectangle<float> slot ((float) x, cy - 2.0f, (float) w, 4.0f);
        look::drawWell (g, slot, colours::field, 2.0f);
        g.setColour (s.findColour (juce::Slider::trackColourId));
        g.fillRoundedRectangle (slot.withRight (pos).reduced (0, 0.5f), 1.5f);

        const auto c = look::materialColour (look::current().caps, s.findColour (juce::Slider::trackColourId));
        const juce::Rectangle<float> cap (pos - 5.0f, cy - 7.5f, 10.0f, 15.0f);
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillRoundedRectangle (cap.expanded (1.0f).translated (0, 1.0f), 3.0f);
        juce::ColourGradient body (c.brighter (0.4f), cap.getX(), 0, c.darker (0.3f), cap.getRight(), 0, false);
        body.addColour (0.5, c.darker (0.35f));
        g.setGradientFill (body);
        g.fillRoundedRectangle (cap, 2.0f);
        g.setColour (c.getPerceivedBrightness() > 0.5f ? juce::Colour (0xff202326) : juce::Colours::white);
        g.fillRect (pos - 0.75f, cap.getY() + 1.0f, 1.5f, cap.getHeight() - 2.0f);
        return;
    }

    if (style != juce::Slider::LinearVertical)
        return LookAndFeel_V4::drawLinearSlider (g, x, y, w, h, pos, min, max, style, s);

    // Engraved scale
    const float cx = (float) x + (float) w * 0.5f;
    g.setFont (juce::FontOptions (9.0f, juce::Font::bold));
    for (int db : { 10, 5, 0, -5, -10, -15, -20, -30, -40, -60 })
    {
        const float ty = (float) y + (1.0f - (float) s.valueToProportionOfLength (db)) * (float) h;
        const bool zero = db == 0;
        g.setColour (zero ? colours::text : colours::dimText.withAlpha (0.65f));
        for (float side : { -1.0f, 1.0f })
            g.fillRect (juce::Rectangle<float> (zero ? 9.0f : 6.0f, zero ? 1.5f : 1.0f).withCentre ({ cx + side * 10.5f, ty }));
        if (db != -15)
            g.drawText (db == -60 ? juce::String ("inf") : juce::String (std::abs (db)), juce::Rectangle<float> (cx - 36.0f, ty - 6.0f, 18.0f, 12.0f), juce::Justification::centredRight);
    }

    // Slot
    const juce::Rectangle<float> slot (cx - 2.5f, (float) y - 8.0f, 5.0f, (float) h + 16.0f);
    g.setColour (juce::Colours::white.withAlpha (0.10f));
    g.fillRoundedRectangle (slot.expanded (1.0f).translated (0.6f, 0.6f), 3.5f);
    g.setGradientFill ({ juce::Colours::black, slot.getX(), 0, juce::Colour (0xff1c1e21), slot.getRight(), 0, false });
    g.fillRoundedRectangle (slot, 2.5f);

    drawFaderCap (g, cx, pos, s.findColour (juce::Slider::trackColourId), s.isMouseButtonDown());
}

void StudioLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end, juce::Slider& s)
{
    const auto area = juce::Rectangle<int> (x, y, w, h).toFloat();
    const float size = juce::jmin (area.getWidth(), area.getHeight()) - 3.0f;
    const auto r = area.withSizeKeepingCentre (size, size);
    const auto c = r.getCentre();
    const float angle = start + pos * (end - start);
    const auto track = s.findColour (juce::Slider::trackColourId).withMultipliedAlpha (s.isEnabled() ? 1.0f : 0.35f);
    // Two-sided controls light up from the middle.
    const float home = s.getMinimum() < 0.0 && s.getMaximum() > 0.0 ? start + (float) s.valueToProportionOfLength (0.0) * (end - start) : start;

    // A ring of lights around the edge
    const auto arc = [&] (float from, float to, juce::Colour colour, float width)
    {
        juce::Path p;
        p.addCentredArc (c.x, c.y, size * 0.5f - 1.0f, size * 0.5f - 1.0f, 0, from, to, true);
        g.setColour (colour);
        g.strokePath (p, juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
    };
    arc (start, end, colours::meterBack, 2.6f);
    if (std::abs (angle - home) > 0.01f)
    {
        arc (juce::jmin (home, angle), juce::jmax (home, angle), track.withMultipliedAlpha (0.25f), 5.0f);
        arc (juce::jmin (home, angle), juce::jmax (home, angle), track, 2.4f);
    }

    const auto base = look::materialColour (look::current().knobs, track).withMultipliedAlpha (s.isEnabled() ? 1.0f : 0.55f);
    const bool pale = base.getPerceivedBrightness() > 0.5f;
    const auto skirt = r.reduced (size * 0.13f);
    const float shadow = juce::jmax (1.5f, size * 0.05f);
    for (int i = 4; --i >= 0;)
    {
        g.setColour (juce::Colours::black.withAlpha (0.12f));
        g.fillEllipse (skirt.expanded ((float) i * 0.6f).translated (0, shadow + (float) i * 0.5f));
    }

    // Ribbed skirt that turns with the knob
    const float radius = skirt.getWidth() * 0.5f;
    const int ribs = size > 50.0f ? 32 : 22;
    juce::Path edge;
    for (int i = 0; i <= ribs * 2; ++i)
    {
        const auto p = c.getPointOnCircumference (radius * (i % 2 == 0 ? 1.0f : 0.945f), angle + (float) i * juce::MathConstants<float>::pi / (float) ribs);
        i == 0 ? edge.startNewSubPath (p) : edge.lineTo (p);
    }
    edge.closeSubPath();
    g.setGradientFill ({ base.brighter (0.25f), c.x, skirt.getY(), base.darker (0.95f), c.x, skirt.getBottom(), false });
    g.fillPath (edge);

    // Cap, with the light wrapping round its rim
    const auto cap = skirt.reduced (radius * 0.20f);
    g.setGradientFill ({ base.brighter (0.75f), c.x - radius * 0.4f, cap.getY(), base.darker (0.75f), c.x + radius * 0.4f, cap.getBottom(), false });
    g.fillEllipse (cap);
    const auto face = cap.reduced (juce::jmax (0.8f, radius * 0.06f));
    juce::ColourGradient dish (base.darker (0.22f), c.x, face.getY(), base.brighter (0.28f), c.x, face.getBottom(), false);
    g.setGradientFill (dish);
    g.fillEllipse (face);
    if (look::current().knobs == Theme::Material::silver && size > 26.0f)
    {
        // Spun metal: fixed highlights, whatever way the knob is turned
        juce::Graphics::ScopedSaveState clip (g);
        juce::Path round;
        round.addEllipse (face);
        g.reduceClipRegion (round);
        for (float a : { 0.7f, 0.7f + juce::MathConstants<float>::pi })
            for (int i = 0; i < 5; ++i)
            {
                juce::Path wedge;
                wedge.addPieSegment (face, a - 0.42f + (float) i * 0.07f, a + 0.42f - (float) i * 0.07f, 0.0f);
                g.setColour (juce::Colours::white.withAlpha (0.055f));
                g.fillPath (wedge);
            }
    }

    const auto ink = pale ? juce::Colour (0xff17191c) : juce::Colours::white;
    juce::Path pointer;
    const float reach = radius * 0.97f, width = juce::jmax (1.8f, size * 0.05f);
    pointer.addRoundedRectangle (-width * 0.5f, -reach, width, reach * 0.55f, width * 0.5f);
    g.setColour (ink.withMultipliedAlpha (s.isEnabled() ? 1.0f : 0.5f));
    g.fillPath (pointer, juce::AffineTransform::rotation (angle).translated (c));
}

void StudioLookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    look::drawWell (g, juce::Rectangle<int> (w, h).toFloat().withTrimmedBottom (1.0f), box.findColour (juce::ComboBox::backgroundColourId));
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
