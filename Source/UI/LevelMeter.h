#pragma once
#include "../AudioEngine/TrackRuntime.h"
#include "../Themes/StudioLookAndFeel.h"

namespace sf
{
/** The highest level since the last look, and the average power now. Several meters can show the same reading. */
struct Peaks
{
    float left = 0.0f, right = 0.0f, powerLeft = 0.0f, powerRight = 0.0f;
    static Peaks take (PeakMeter& m) { return { m.takePeak (0), m.takePeak (1), m.getPower (0), m.getPower (1) }; }
};

/** Meters are shown at this many frames a second. */
constexpr int meterRate = 60;

/** Stereo LED meter, -60 to +3 dBFS, that holds each peak for a second. The clip light stays on until clicked. */
class LevelMeter final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit LevelMeter (bool isVertical) : vertical (isVertical)
    {
        setTooltip ("Peak level. Click to clear the clip light.");
        setOpaque (true);
    }

    void update (Peaks p)
    {
        for (int ch = 0; ch < 2; ++ch)
        {
            const float peak = ch == 0 ? p.left : p.right;
            if (peak > 1.0f && ! clipped) { clipped = true; repaint(); }
            const float db = juce::Decibels::gainToDecibels (peak, -100.0f);
            const float next = juce::jmax (-100.0f, db, level[ch] - 28.0f / meterRate);
            float top = held[ch];
            if (next >= top)               { top = next; wait[ch] = meterRate; }
            else if (--wait[ch] < 0)       top = juce::jmax (next, top - 40.0f / meterRate);
            if (step (next) != step (level[ch]) || step (top) != step (held[ch]))
                repaint();
            level[ch] = next;
            held[ch] = top;
        }
    }

    void mouseDown (const juce::MouseEvent&) override { clipped = false; repaint(); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::meterBack);
        auto area = getLocalBounds().toFloat().reduced (1.0f);
        const auto light = vertical ? area.removeFromTop (5) : area.removeFromRight (5);
        vertical ? area.removeFromTop (2) : area.removeFromRight (2);
        g.setColour (clipped ? colours::meterHigh : colours::meterHigh.withAlpha (0.22f));
        g.fillRect (light);

        const bool segments = look::current().meters == Theme::Meter::segments;
        const int count = getSteps();
        const float length = vertical ? area.getHeight() : area.getWidth(), pitch = length / (float) count;
        for (int ch = 0; ch < 2; ++ch)
        {
            const float size = ((vertical ? area.getWidth() : area.getHeight()) - 1.5f) * 0.5f;
            const auto lane = vertical ? area.withWidth (size).translated ((float) ch * (size + 1.5f), 0)
                                       : area.withHeight (size).translated (0, (float) ch * (size + 1.5f));
            const int lit = step (level[ch]), top = step (held[ch]);
            if (segments)
                for (int i = 0; i < count; ++i)
                {
                    const auto c = colourAt (((float) i + 0.5f) / (float) count);
                    const bool on = i < lit || (i == top - 1 && top > 1);
                    const float from = (float) i * pitch, thick = juce::jmax (1.0f, pitch - 1.0f);
                    g.setColour (on ? c : c.withAlpha (0.13f));
                    g.fillRect (vertical ? lane.withTop (lane.getBottom() - from - thick).withHeight (thick) : lane.withLeft (lane.getX() + from).withWidth (thick));
                }
            else
            {
                juce::ColourGradient fill (colours::meterLow.darker (0.5f), area.getX(), area.getBottom(), colours::meterHigh, vertical ? area.getX() : area.getRight(), vertical ? area.getY() : area.getBottom(), false);
                fill.addColour (proportion (-20.0f), colours::meterLow);
                fill.addColour (proportion (-6.0f), colours::meterMid);
                fill.addColour (proportion (-1.0f), colours::meterHigh);
                const float reach = (float) lit * pitch, mark = (float) top * pitch;
                g.setGradientFill (fill);
                g.fillRect (vertical ? lane.withTop (lane.getBottom() - reach) : lane.withWidth (reach));
                if (top > 1)
                    g.fillRect (vertical ? lane.withTop (lane.getBottom() - mark).withHeight (1.5f) : lane.withLeft (lane.getX() + mark - 1.5f).withWidth (1.5f));
            }
        }
    }

private:
    static float proportion (float db) { return juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 63.0f); }
    static juce::Colour colourAt (float p) { return p < proportion (-12.0f) ? colours::meterLow : p < proportion (-3.0f) ? colours::meterMid : colours::meterHigh; }
    int getSteps() const
    {
        const int length = juce::jmax (1, (vertical ? getHeight() : getWidth()) - 9);
        return look::current().meters == Theme::Meter::segments ? juce::jmax (8, length / 4) : length * 2;
    }
    int step (float db) const { return juce::roundToInt (proportion (db) * (float) getSteps()); }

    const bool vertical;
    float level[2] { -100.0f, -100.0f }, held[2] { -100.0f, -100.0f };
    int wait[2] {};
    bool clipped = false;
};

/** The swing of a VU needle: 99% of the way in 0.3 s, with a hair of overshoot, as the standard asks. */
struct VuNeedle
{
    /** 0 VU, for a steady tone at -18 dBFS. */
    static constexpr float reference = 18.0f;
    float position = 0.0f, speed = 0.0f;            // position 1 is 0 VU

    void advance (float power, float seconds) noexcept
    {
        const float target = std::sqrt (2.0f * juce::jmax (0.0f, power)) * juce::Decibels::decibelsToGain (reference);
        constexpr float stiffness = 14.0f, damping = 0.82f;
        for (float left = seconds; left > 0.0f; left -= 0.002f)
        {
            const float dt = juce::jmin (0.002f, left);
            speed += (stiffness * stiffness * (target - position) - 2.0f * damping * stiffness * speed) * dt;
            position = juce::jlimit (0.0f, 1.55f, position + speed * dt);
            if (position <= 0.0f || position >= 1.55f) speed = 0.0f;
        }
    }
    float getVu() const noexcept { return juce::Decibels::gainToDecibels (position, -40.0f); }
};

/** An analogue VU meter: a needle over a lit card. */
class VuMeter final : public juce::Component, public juce::SettableTooltipClient
{
public:
    VuMeter()
    {
        setTooltip ("VU meter: average level, close to how loud it sounds. 0 VU is -18 dBFS.");
        setOpaque (true);
    }
    void update (float power, bool over)
    {
        const float before = needle.position;
        needle.advance (power, 1.0f / meterRate);
        const int lamp = over ? meterRate / 2 : juce::jmax (0, hot - 1);
        if (std::abs (needle.position - before) > 0.0008f || (lamp > 0) != (hot > 0))
            repaint();
        hot = lamp;
    }
    void lookAndFeelChanged() override { face = {}; }
    void resized() override { face = {}; }

    void paint (juce::Graphics& g) override
    {
        // The card only changes with the theme and size, so it is drawn once.
        const float scale = juce::jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
        if (! face.isValid() || ! juce::approximatelyEqual (scale, faceScale))
        {
            faceScale = scale;
            face = juce::Image (juce::Image::RGB, juce::jmax (1, juce::roundToInt ((float) getWidth() * scale)), juce::jmax (1, juce::roundToInt ((float) getHeight() * scale)), false);
            juce::Graphics f (face);
            f.addTransform (juce::AffineTransform::scale (scale));
            paintFace (f);
        }
        g.drawImage (face, getLocalBounds().toFloat());

        const auto card = getLocalBounds().toFloat().reduced (3.0f);
        {
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (card.toNearestInt());
            const float a = angleOf (needle.position);
            const auto tip = pivot().getPointOnCircumference (radius() + 3.0f, a), foot = pivot().getPointOnCircumference (radius() * 0.25f, a);
            g.setColour (juce::Colours::black.withAlpha (0.25f));
            g.drawLine ({ foot.translated (1.5f, 1.5f), tip.translated (1.5f, 1.5f) }, 1.6f);
            g.setColour (juce::Colour (0xff15120e));
            g.drawLine ({ foot, tip }, 1.3f);
            // Glass
            g.setGradientFill ({ juce::Colours::white.withAlpha (0.22f), card.getX(), card.getY(), juce::Colours::transparentWhite, card.getX() + card.getWidth() * 0.5f, card.getBottom(), false });
            g.fillRect (card);
        }
        const auto lamp = juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ card.getRight() - 6.0f, card.getBottom() - 6.0f });
        g.setColour (hot > 0 ? colours::meterHigh : juce::Colour (0xff5a2a22));
        g.fillEllipse (lamp);
        if (hot > 0) { g.setColour (colours::meterHigh.withAlpha (0.35f)); g.fillEllipse (lamp.expanded (2.5f)); }
    }

private:
    juce::Point<float> pivot() const { return { (float) getWidth() * 0.5f, juce::jmax (18.0f, (float) getHeight() * 0.36f) + radius() }; }
    float radius() const { return juce::jmax ((float) getWidth() * 0.52f, (float) getHeight() * 0.80f); }
    static float angleOf (float position) { return juce::jmap (juce::jlimit (0.0f, 1.55f, position), 0.0f, 1.4125f, -0.76f, 0.76f); }      // +3 VU at the right end

    void paintFace (juce::Graphics& g) const
    {
        const auto r = getLocalBounds().toFloat();
        g.fillAll (juce::Colour (0xff0b0b0c));
        const auto card = r.reduced (3.0f);
        juce::ColourGradient lit (juce::Colour (0xfffff3cf), card.getCentreX(), card.getBottom(), juce::Colour (0xffd9b874), card.getX(), card.getY(), true);
        g.setGradientFill (lit);
        g.fillRect (card);
        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (card.toNearestInt());
        const auto p = pivot();
        const float rad = radius();
        const auto arc = [&] (float from, float to, juce::Colour c, float width)
        {
            juce::Path a;
            a.addCentredArc (p.x, p.y, rad, rad, 0, angleOf (from), angleOf (to), true);
            g.setColour (c);
            g.strokePath (a, juce::PathStrokeType (width));
        };
        const juce::Colour ink (0xff1c1712), red (0xffb5241c);
        arc (0.0f, 1.0f, ink, 1.0f);
        arc (1.0f, 1.4125f, red, 2.4f);
        g.setFont (juce::FontOptions (juce::jlimit (6.5f, 10.0f, (float) getHeight() * 0.17f), juce::Font::bold));
        for (int vu : { -20, -10, -7, -5, -3, -2, -1, 0, 1, 2, 3 })
        {
            const float a = angleOf (juce::Decibels::decibelsToGain ((float) vu));
            g.setColour (vu > 0 ? red : ink);
            g.drawLine ({ p.getPointOnCircumference (rad, a), p.getPointOnCircumference (rad + 4.0f, a) }, 1.0f);
            if (vu == -20 || vu == -10 || vu == -5 || vu == 0 || vu == 3)
                g.drawText (juce::String (std::abs (vu)), juce::Rectangle<float> (18.0f, 10.0f).withCentre (p.getPointOnCircumference (rad + 9.5f, a)), juce::Justification::centred);
        }
        g.setColour (ink.withAlpha (0.75f));
        g.drawText ("VU", card.withTrimmedTop (card.getHeight() * 0.58f), juce::Justification::centred);
        g.setGradientFill ({ juce::Colours::black.withAlpha (0.35f), 0, card.getY(), juce::Colours::transparentBlack, 0, card.getY() + 5.0f, false });
        g.fillRect (card);
    }

    VuNeedle needle;
    juce::Image face;
    float faceScale = 0.0f;
    int hot = 0;
};
} // namespace sf
