#include "StudioLookAndFeel.h"

namespace sf
{
juce::Colour colours::forTrack (int index)
{
    static const juce::uint32 palette[numTrackColours] = { 0xffe8384f, 0xffdd4a9c, 0xff9a55e0, 0xff5b6cf0, 0xff2f93ea, 0xff17a9b8,
                                                           0xff1fae7c, 0xff6cc04a, 0xffd9b92e, 0xffee8a2f, 0xffe0603a, 0xff8d97a3 };
    return juce::Colour (palette[(size_t) juce::jmax (0, index) % std::size (palette)]);
}

const std::array<Theme::ColourSlot, Theme::numColours>& Theme::getSlots()
{
    using namespace colours;
    static const std::array<ColourSlot, numColours> slots { { { "background", "Background", &background }, { "lane", "Track lanes", &lane }, { "laneAlt", "Every other lane", &laneAlt },
        { "panel", "Panels and channels", &panel }, { "panelLight", "Transport and master", &panelLight }, { "control", "Buttons", &control }, { "field", "Boxes and displays", &field },
        { "outline", "Edges and gaps", &outline }, { "text", "Text", &text }, { "dimText", "Quiet text", &dimText }, { "accent", "Highlight", &accent }, { "record", "Record", &record },
        { "solo", "Solo", &solo }, { "mute", "Mute", &mute }, { "monitor", "Input monitor", &monitor }, { "meterLow", "Meter, normal", &meterLow }, { "meterMid", "Meter, hot", &meterMid },
        { "meterHigh", "Meter, too loud", &meterHigh }, { "meterBack", "Meter, unlit", &meterBack } } };
    return slots;
}

const std::vector<Theme>& Theme::getBuiltIn()
{
    using S = Surface; using M = Material;
    //                                                 background  lane        laneAlt     panel       panelLight  control     field       outline     text        dimText     accent      record      solo        mute        monitor     low         mid         high        back
    static const std::vector<Theme> all {
        { "Modern Graphite Studio", { 0xff121315, 0xff18191c, 0xff1d1f22, 0xff282a2e, 0xff31343a, 0xff41454c, 0xff0e0f11, 0xff08090a, 0xffeceef0, 0xff969ba2, 0xff2f93ea, 0xfff23b45, 0xfff5cb3a, 0xfff0803a, 0xff2fb4e4, 0xff3fd07f, 0xfff5cb3a, 0xfff23b45, 0xff0b0c0d }, S::brushed, M::silver, M::black, Meter::segments, false, true },
        { "Classic Analog Console", { 0xff1b1c1d, 0xff212324, 0xff272a2b, 0xff474c50, 0xff51575b, 0xff686f74, 0xff17191a, 0xff0f1011, 0xfff4f1e6, 0xffbdbfba, 0xffe59a2f, 0xffe23a32, 0xffecc531, 0xffe0702a, 0xff58b3c4, 0xff52c46a, 0xffecc531, 0xffe23a32, 0xff101211 }, S::painted, M::track, M::track, Meter::segments, true, true },
        { "Black and Blue Studio", { 0xff05070b, 0xff090d14, 0xff0d131c, 0xff10161f, 0xff151e2a, 0xff223044, 0xff04060a, 0xff010203, 0xffe4eefb, 0xff7e93ad, 0xff1f8bff, 0xffff3150, 0xffffd23e, 0xffff7a3a, 0xff27d3ff, 0xff1f9dff, 0xff6ae4ff, 0xffff3150, 0xff03060b }, S::smooth, M::black, M::black, Meter::smooth, false, true },
        { "Vintage Recording Desk", { 0xff1c1612, 0xff241d18, 0xff2a221c, 0xff4a4038, 0xff574b40, 0xff6b5c4e, 0xff18120e, 0xff0f0b08, 0xfff6e9cf, 0xffc3ae90, 0xffd98a32, 0xffcf3b2b, 0xffe3b93a, 0xffc9672c, 0xff86b09a, 0xff9cbf4f, 0xffe3b93a, 0xffcf3b2b, 0xff140f0b }, S::leather, M::ivory, M::ivory, Meter::segments, true, true },
        { "Professional Light Studio", { 0xffc3c8ce, 0xffdadee2, 0xffd2d6db, 0xffe6e9ec, 0xffeff1f3, 0xffc5cbd2, 0xfff9fafb, 0xff8b939c, 0xff1b1f24, 0xff5a636d, 0xff1878d2, 0xffd92c3a, 0xffe6b21e, 0xffe26c22, 0xff1d9ccc, 0xff24b466, 0xfff0b91f, 0xffd92c3a, 0xff23272c }, S::painted, M::silver, M::silver, Meter::segments, false, true }
    };
    return all;
}

bool Theme::operator== (const Theme& o) const
{
    return name == o.name && colour == o.colour && surface == o.surface && caps == o.caps && knobs == o.knobs && meters == o.meters && wood == o.wood && vu == o.vu
        && stripWidth == o.stripWidth && showInputs == o.showInputs && showEffects == o.showEffects && showOutputs == o.showOutputs;
}

juce::String Theme::toJson() const
{
    auto* o = new juce::DynamicObject();
    const juce::var result (o);
    o->setProperty ("format", "581 theme");
    o->setProperty ("name", name);
    for (size_t i = 0; i < colour.size(); ++i)
        o->setProperty (getSlots()[i].id, juce::Colour (colour[i]).toDisplayString (false));
    o->setProperty ("surface", (int) surface);
    o->setProperty ("caps", (int) caps);
    o->setProperty ("knobs", (int) knobs);
    o->setProperty ("meters", (int) meters);
    o->setProperty ("wood", wood);
    o->setProperty ("vu", vu);
    o->setProperty ("stripWidth", stripWidth);
    o->setProperty ("showInputs", showInputs);
    o->setProperty ("showEffects", showEffects);
    o->setProperty ("showOutputs", showOutputs);
    return juce::JSON::toString (result);
}

juce::Result Theme::fromJson (const juce::String& text, Theme& out)
{
    const auto v = juce::JSON::parse (text);
    if (v["format"].toString() != "581 theme")
        return juce::Result::fail ("That isn't a 581 theme file.");

    auto t = getBuiltIn().front();
    if (v["name"].toString().isNotEmpty())
        t.name = v["name"].toString().substring (0, 60);
    for (size_t i = 0; i < t.colour.size(); ++i)
        if (const auto hex = v[getSlots()[i].id].toString(); hex.length() == 6 && hex.containsOnly ("0123456789abcdefABCDEF"))
            t.colour[i] = 0xff000000u | (juce::uint32) hex.getHexValue32();
    const auto choice = [&] (const char* id, auto& value, int count)
    {
        if (v.hasProperty (id)) value = (std::decay_t<decltype (value)>) juce::jlimit (0, count - 1, (int) v[id]);
    };
    choice ("surface", t.surface, 4);
    choice ("caps", t.caps, 4);
    choice ("knobs", t.knobs, 4);
    choice ("meters", t.meters, 2);
    for (auto [id, value] : { std::pair ("wood", &t.wood), std::pair ("vu", &t.vu), std::pair ("showInputs", &t.showInputs), std::pair ("showEffects", &t.showEffects), std::pair ("showOutputs", &t.showOutputs) })
        if (v.hasProperty (id)) *value = (bool) v[id];
    if (v.hasProperty ("stripWidth")) t.stripWidth = juce::jlimit (90, 180, (int) v["stripWidth"]);
    out = std::move (t);
    return juce::Result::ok();
}

//==============================================================================
namespace look
{
namespace
{
struct Follower { juce::Component::SafePointer<juce::Component> component; int id; Pick pick; };

struct State
{
    Theme theme = Theme::getBuiltIn().front();
    std::vector<Follower> followers;
    size_t pruneAt = 256;
    juce::Image surface, wood;
};
State& state() { static State s; return s; }

/** Materials are made here at twice their drawn size, so they stay sharp on Retina and 4K screens. */
juce::Image makeSurface (Theme::Surface kind)
{
    if (kind == Theme::Surface::smooth)
        return {};
    constexpr int size = 256;
    juce::Image image (juce::Image::ARGB, size, size, true);
    juce::Random random (581);
    std::vector<float> v ((size_t) (size * size));
    for (auto& x : v) x = random.nextFloat() * 2.0f - 1.0f;

    const auto blur = [&] (int dx, int dy, int radius)          // wraps, so the tile has no seams
    {
        auto out = v;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
            {
                float sum = 0.0f;
                for (int k = -radius; k <= radius; ++k) sum += v[(size_t) (((y + dy * k) & (size - 1)) * size + ((x + dx * k) & (size - 1)))];
                out[(size_t) (y * size + x)] = sum / std::sqrt ((float) (2 * radius + 1));
            }
        v.swap (out);
    };
    float strength = 0.035f;
    if (kind == Theme::Surface::brushed) { blur (1, 0, 40); strength = 0.030f; }
    if (kind == Theme::Surface::painted) { blur (1, 0, 1); blur (0, 1, 1); strength = 0.028f; }
    if (kind == Theme::Surface::leather)
    {
        blur (1, 0, 2); blur (0, 1, 2); blur (1, 1, 1);
        auto lit = v;                                            // light it from above
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                lit[(size_t) (y * size + x)] = (v[(size_t) (y * size + x)] - v[(size_t) (((y + 2) & (size - 1)) * size + x)]) * 1.1f;
        v.swap (lit);
        strength = 0.055f;
    }
    const juce::Image::BitmapData data (image, juce::Image::BitmapData::writeOnly);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x)
        {
            const float a = juce::jlimit (-0.25f, 0.25f, v[(size_t) (y * size + x)] * strength);
            data.setPixelColour (x, y, (a > 0 ? juce::Colours::white : juce::Colours::black).withAlpha (std::abs (a)));
        }
    return image;
}

juce::Image makeWood()
{
    constexpr int width = 96, height = 1024;
    juce::Image image (juce::Image::RGB, width, height, false);
    juce::Random random (7);
    float phases[6];
    for (auto& p : phases) p = random.nextFloat() * 6.28f;
    const juce::Image::BitmapData data (image, juce::Image::BitmapData::writeOnly);
    std::vector<float> streak ((size_t) width);
    for (auto& s : streak) s = random.nextFloat();
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
        {
            const float t = (float) y / (float) height * 6.2832f, u = (float) x / (float) width;
            const float bend = 0.09f * std::sin (t + phases[0]) + 0.05f * std::sin (2.0f * t + phases[1]) + 0.02f * std::sin (5.0f * t + phases[2]);
            const float ring = 0.5f + 0.5f * std::sin ((u + bend) * 34.0f + 1.6f * std::sin (t + phases[3] + u * 3.0f));
            const float fine = streak[(size_t) (((int) ((u + bend) * width * 1.7f) % width + width) % width)];
            const float shade = 0.20f + 0.26f * ring * ring + 0.10f * fine + 0.02f * random.nextFloat();
            data.setPixelColour (x, y, juce::Colour::fromFloatRGBA (0.30f + shade * 0.75f, 0.13f + shade * 0.48f, 0.05f + shade * 0.24f, 1.0f).darker (0.35f));
        }
    return image;
}
} // namespace

const Theme& current() { return state().theme; }
void release()
{
    state().followers.clear();
    state().surface = {};
    state().wood = {};
}

juce::ChangeBroadcaster& broadcaster() { static juce::ChangeBroadcaster b; return b; }

void follow (juce::Component& c, int id, Pick pick)
{
    c.setColour (id, pick());
    auto& s = state();
    if (s.followers.size() >= s.pruneAt)
    {
        s.followers.erase (std::remove_if (s.followers.begin(), s.followers.end(), [] (auto& f) { return f.component == nullptr; }), s.followers.end());
        s.pruneAt = juce::jmax ((size_t) 256, s.followers.size() * 2);
    }
    s.followers.push_back ({ &c, id, pick });
}

void apply (const Theme& t)
{
    auto& s = state();
    if (! s.surface.isValid() || t.surface != s.theme.surface)
        s.surface = makeSurface (t.surface);
    if (t.wood && ! s.wood.isValid())
        s.wood = makeWood();
    s.theme = t;
    for (size_t i = 0; i < t.colour.size(); ++i)
        *Theme::getSlots()[i].live = juce::Colour (t.colour[i]);

    if (auto* l = dynamic_cast<StudioLookAndFeel*> (&juce::LookAndFeel::getDefaultLookAndFeel()))
        l->takeColours();
    for (auto& f : s.followers)
        if (f.component != nullptr)
            f.component->setColour (f.id, f.pick());
    auto& desktop = juce::Desktop::getInstance();
    for (int i = desktop.getNumComponents(); --i >= 0;)
    {
        if (auto* w = dynamic_cast<juce::ResizableWindow*> (desktop.getComponent (i)))
            w->setBackgroundColour (colours::panel);
        desktop.getComponent (i)->sendLookAndFeelChange();
    }
    broadcaster().sendSynchronousChangeMessage();
}

//==============================================================================
void drawPanel (juce::Graphics& g, juce::Rectangle<int> area, juce::Colour c, bool raised)
{
    const auto r = area.toFloat();
    g.setGradientFill ({ c.brighter (0.07f), 0.0f, r.getY(), c.darker (0.10f), 0.0f, r.getBottom(), false });
    g.fillRect (r);
    if (const auto& tile = state().surface; tile.isValid())
    {
        g.setFillType (juce::FillType (tile, juce::AffineTransform::scale (0.5f)));
        g.fillRect (r);
    }
    if (raised)
    {
        g.setColour (juce::Colours::white.withAlpha (0.10f));
        g.fillRect (r.withWidth (1.0f));
        g.fillRect (r.withHeight (1.0f));
        g.setColour (juce::Colours::black.withAlpha (0.30f));
        g.fillRect (r.withLeft (r.getRight() - 1.0f));
        g.fillRect (r.withTop (r.getBottom() - 1.0f));
    }
}

void drawWood (juce::Graphics& g, juce::Rectangle<int> area)
{
    const auto& w = state().wood;
    if (! w.isValid())
        return;
    const auto r = area.toFloat();
    g.drawImage (w, r, juce::RectanglePlacement::stretchToFit);
    // Rounded over towards the outside, and shaded where it meets the metal
    juce::ColourGradient shade (juce::Colours::black.withAlpha (0.45f), r.getX(), 0, juce::Colours::black.withAlpha (0.45f), r.getRight(), 0, false);
    shade.addColour (0.35, juce::Colours::white.withAlpha (0.10f));
    shade.addColour (0.65, juce::Colours::transparentBlack);
    g.setGradientFill (shade);
    g.fillRect (r);
}

void drawWell (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c, float corner)
{
    g.setColour (c);
    g.fillRoundedRectangle (r, corner);
    g.setGradientFill ({ juce::Colours::black.withAlpha (c.getPerceivedBrightness() > 0.5f ? 0.14f : 0.45f), 0, r.getY(), juce::Colours::transparentBlack, 0, r.getY() + juce::jmin (5.0f, r.getHeight() * 0.5f), false });
    g.fillRoundedRectangle (r, corner);
    g.setColour (juce::Colours::white.withAlpha (0.07f));
    g.fillRect (r.getX() + corner, r.getBottom(), r.getWidth() - 2.0f * corner, 1.0f);
}

void drawScrew (juce::Graphics& g, juce::Point<float> c, float turn)
{
    const auto r = juce::Rectangle<float> (7.0f, 7.0f).withCentre (c);
    g.setColour (juce::Colours::black.withAlpha (0.45f));
    g.fillEllipse (r.expanded (0.8f).translated (0, 0.6f));
    g.setGradientFill ({ juce::Colour (0xffb9bdc1), r.getX(), r.getY(), juce::Colour (0xff5b5f64), r.getRight(), r.getBottom(), false });
    g.fillEllipse (r);
    g.setColour (juce::Colours::black.withAlpha (0.65f));
    for (float a : { turn, turn + juce::MathConstants<float>::halfPi })
        g.drawLine (juce::Line<float> (c.getPointOnCircumference (2.4f, a), c.getPointOnCircumference (2.4f, a + juce::MathConstants<float>::pi)), 1.0f);
}

juce::Colour materialColour (Theme::Material m, juce::Colour track)
{
    switch (m)
    {
        case Theme::Material::silver: return juce::Colour (0xffa4a8ad);
        case Theme::Material::black:  return juce::Colour (0xff3a3d42);
        case Theme::Material::ivory:  return juce::Colour (0xffe2d6b8);
        case Theme::Material::track:  return track.withMultipliedSaturation (0.85f).withMultipliedBrightness (0.92f);
    }
    return {};
}
} // namespace look
} // namespace sf
