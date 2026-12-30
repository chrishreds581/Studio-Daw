/*  Themes, theme files, meter readings, and how long the screen takes to draw. */
#include "TestRig.h"
#include "../Source/Themes/Theme.h"
#include "../Source/UI/LevelMeter.h"

class ThemeTests final : public juce::UnitTest
{
public:
    ThemeTests() : UnitTest ("Themes", "Themes") {}

    void runTest() override
    {
        testBuiltIn();
        testFiles();
        testApply();
        testNeedle();
        testMeters();
    }

private:
    static float luminance (juce::uint32 argb)
    {
        const juce::Colour c (argb);
        const auto part = [] (float v) { return v <= 0.04045f ? v / 12.92f : std::pow ((v + 0.055f) / 1.055f, 2.4f); };
        return 0.2126f * part (c.getFloatRed()) + 0.7152f * part (c.getFloatGreen()) + 0.0722f * part (c.getFloatBlue());
    }
    static float contrast (juce::uint32 a, juce::uint32 b)
    {
        const float x = luminance (a), y = luminance (b);
        return (juce::jmax (x, y) + 0.05f) / (juce::jmin (x, y) + 0.05f);
    }
    static size_t slot (const char* id)
    {
        const auto& slots = Theme::getSlots();
        for (size_t i = 0; i < slots.size(); ++i)
            if (juce::String (slots[i].id) == id) return i;
        return 0;
    }

    void testBuiltIn()
    {
        beginTest ("Five built-in themes, all easy to read");
        const auto& all = Theme::getBuiltIn();
        expectEquals ((int) all.size(), 5);
        for (const auto& t : all)
        {
            for (auto id : { "background", "lane", "laneAlt", "panel", "panelLight", "control", "field" })
                expectGreaterThan (contrast (t.colour[slot ("text")], t.colour[slot (id)]), 4.5f, t.name + ": text on " + id);
            for (auto id : { "panel", "panelLight", "field" })
                expectGreaterThan (contrast (t.colour[slot ("dimText")], t.colour[slot (id)]), 3.0f, t.name + ": quiet text on " + id);
            for (auto id : { "meterLow", "meterMid", "meterHigh" })
                expectGreaterThan (contrast (t.colour[slot (id)], t.colour[slot ("meterBack")]), 3.0f, t.name + ": " + id);
            for (const auto& other : all)
                expect (&t == &other || t.name != other.name);
        }
    }

    void testFiles()
    {
        beginTest ("Theme files come back as they were saved, and damaged ones are safe");
        auto t = Theme::getBuiltIn()[3];
        t.name = juce::String::fromUTF8 ("Caf\xc3\xa9 \"Blue\"");
        t.colour[4] = 0xff123456;
        t.wood = false;
        t.stripWidth = 151;
        t.showEffects = false;
        Theme back;
        expect (Theme::fromJson (t.toJson(), back).wasOk());
        expect (back == t);
        for (const auto& b : Theme::getBuiltIn())
            expect (Theme::fromJson (b.toJson(), back).wasOk() && back == b);

        back = t;
        for (auto text : { "", "{", "[1,2]", "\"581 theme\"", "{\"format\":\"something else\"}" })
            expect (Theme::fromJson (text, back).failed() && back == t);

        expect (Theme::fromJson (R"({"format":"581 theme","caps":99,"surface":-4,"stripWidth":100000,"text":"oops","panel":"12","accent":"00FF00"})", back).wasOk());
        const auto& first = Theme::getBuiltIn().front();
        expect ((int) back.caps == 3 && (int) back.surface == 0);
        expectEquals (back.stripWidth, 180);
        expect (back.colour[slot ("text")] == first.colour[slot ("text")] && back.colour[slot ("panel")] == first.colour[slot ("panel")]);
        expect (back.colour[slot ("accent")] == 0xff00ff00u);
    }

    void testApply()
    {
        beginTest ("Applying a theme recolours what is on screen, and forgets what has gone");
        auto label = std::make_unique<juce::Label>();
        juce::Label stays;
        look::follow (*label, juce::Label::textColourId, [] { return colours::text; });
        look::follow (stays, juce::Label::textColourId, [] { return colours::accent; });
        label.reset();
        for (const auto& t : Theme::getBuiltIn())
        {
            look::apply (t);
            expect (look::current() == t);
            expect (stays.findColour (juce::Label::textColourId).getARGB() == t.colour[slot ("accent")]);
            for (size_t i = 0; i < t.colour.size(); ++i)
                expect (Theme::getSlots()[i].live->getARGB() == t.colour[i]);

            // Every material covers the area it is given
            juce::Image image (juce::Image::ARGB, 300, 200, true);
            {
                juce::Graphics g (image);
                look::drawPanel (g, image.getBounds(), colours::panel);
            }
            bool solid = true;
            for (int y = 0; y < 200; y += 3)
                for (int x = 0; x < 300; x += 3)
                    solid = solid && image.getPixelAt (x, y).getAlpha() == 255;
            expect (solid, t.name);
        }
        look::apply (Theme::getBuiltIn().front());
    }

    void testNeedle()
    {
        beginTest ("VU needles read 0 at -18 dBFS and move at the standard speed");
        for (double rate : { 44100.0, 96000.0 })
        {
            for (float vu : { -10.0f, -3.0f, 0.0f, 2.0f })
            {
                PeakMeter meter;
                VuNeedle needle;
                const float gain = juce::Decibels::decibelsToGain (vu - 18.0f);
                std::vector<float> x (512);
                double phase = 0, owed = 0;
                for (int block = 0; block < (int) (2.0 * rate / 512); ++block)
                {
                    for (auto& s : x) { s = gain * (float) std::sin (phase); phase += 6.283185307179586 * 1000.0 / rate; }
                    meter.push (0, x.data(), 512);
                    for (owed += 512 / rate; owed > 1.0 / meterRate; owed -= 1.0 / meterRate)
                        needle.advance (meter.getPower (0), 1.0f / meterRate);
                }
                expectWithinAbsoluteError (needle.getVu(), vu, 0.15f);
            }
        }

        VuNeedle needle;
        const float power = 0.5f * std::pow (10.0f, -1.8f);
        float reached = 0, top = 0;
        for (int i = 1; i <= 1000; ++i)
        {
            needle.advance (power, 0.002f);
            if (reached <= 0 && needle.position >= 0.99f) reached = (float) i * 0.002f;
            top = juce::jmax (top, needle.position);
        }
        expectWithinAbsoluteError (reached, 0.30f, 0.03f);
        expect (top > 1.0f && top < 1.015f, juce::String (top));

        // Far too loud, silent, or stalled for a while: the needle stays on the card
        for (float p : { 100.0f, 0.0f, 100.0f })
        {
            needle.advance (p, 1.5f);
            expect (std::isfinite (needle.position) && needle.position >= 0.0f && needle.position <= 1.55f);
        }
    }

    /** How far up a vertical meter is lit, as a share of its height. */
    static float litShare (LevelMeter& m)
    {
        juce::Image image (juce::Image::ARGB, m.getWidth(), m.getHeight(), true);
        {
            juce::Graphics g (image);
            m.paint (g);
        }
        int count = 0, rows = 0;
        for (int y = 9; y < m.getHeight() - 1; ++y, ++rows)
            count += image.getPixelAt (4, y).getBrightness() > 0.5f ? 1 : 0;
        return (float) count / (float) rows;
    }

    void testMeters()
    {
        beginTest ("Level meters show the level, hold the peak, then let it go");
        for (const auto& t : { Theme::getBuiltIn()[0], Theme::getBuiltIn()[2] })
        {
            look::apply (t);
            LevelMeter m (true);
            m.setSize (20, 209);
            m.update ({ 1.0f, 1.0f, 0, 0 });
            const float full = litShare (m);
            m.update ({ 0.1f, 0.1f, 0, 0 });
            for (int i = 0; i < 2 * meterRate; ++i) m.update ({ 0.1f, 0.1f, 0, 0 });
            const float part = litShare (m);
            for (int i = 0; i < 5 * meterRate; ++i) m.update ({});
            const float none = litShare (m);
            expect (full > part && part > none && none < 0.05f, t.name + juce::String::formatted (": %.2f %.2f %.2f", (double) full, (double) part, (double) none));
        }

        beginTest ("A screen full of meters is cheap to draw");
        look::apply (Theme::getBuiltIn()[1]);
        juce::OwnedArray<LevelMeter> bars;
        juce::OwnedArray<VuMeter> dials;
        for (int i = 0; i < 32; ++i)
        {
            bars.add (new LevelMeter (true))->setSize (18, 220);
            dials.add (new VuMeter())->setSize (110, 54);
        }
        juce::Image image (juce::Image::RGB, 128, 256, false);
        const auto start = juce::Time::getMillisecondCounterHiRes();
        constexpr int frames = 30;
        for (int f = 0; f < frames; ++f)
        {
            juce::Graphics g (image);
            const float level = f % 2 == 0 ? 0.5f : 0.1f;
            for (auto* b : bars)  { b->update ({ level, level, 0, 0 }); b->paint (g); }
            for (auto* d : dials) { d->update (level * level * 0.5f, false); d->paint (g); }
        }
        const double each = (juce::Time::getMillisecondCounterHiRes() - start) / frames;
        logMessage ("32 channels of meters: " + juce::String (each, 2) + " ms a frame");
        expectLessThan (each, 200.0);           // generous: test machines and checked builds are slow
        look::apply (Theme::getBuiltIn().front());
        look::release();
    }
};

static ThemeTests themeTests;
