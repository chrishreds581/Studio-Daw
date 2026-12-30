#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>

namespace sf
{
/** The colours in use. They change when a theme is applied. Message thread only. */
namespace colours
{
    inline juce::Colour background { 0xff121315 }, lane { 0xff18191c }, laneAlt { 0xff1d1f22 },
                        panel { 0xff26282c }, panelLight { 0xff303338 }, control { 0xff3d4147 },
                        field { 0xff0e0f11 }, outline { 0xff08090a }, text { 0xffeceef0 }, dimText { 0xff969ba2 },
                        accent { 0xff2f93ea }, record { 0xfff23b45 }, solo { 0xfff5cb3a },
                        mute { 0xfff0803a }, monitor { 0xff2fb4e4 },
                        meterLow { 0xff3fd07f }, meterMid { 0xfff5cb3a }, meterHigh { 0xfff23b45 }, meterBack { 0xff0b0c0d };

    constexpr int numTrackColours = 12;
    /** Tracks cycle through these in order. */
    juce::Colour forTrack (int index);
}

/** How the whole app looks. */
struct Theme
{
    enum class Surface { smooth, brushed, painted, leather };
    enum class Material { silver, black, ivory, track };          // `track` takes the channel's own colour
    enum class Meter { segments, smooth };

    static constexpr int numColours = 19;
    struct ColourSlot { const char* id; const char* name; juce::Colour* live; };
    static const std::array<ColourSlot, numColours>& getSlots();

    juce::String name;
    std::array<juce::uint32, numColours> colour {};
    Surface surface = Surface::smooth;
    Material caps = Material::silver, knobs = Material::silver;
    Meter meters = Meter::segments;
    bool wood = false, vu = true;
    // The Mix page
    int stripWidth = 120;
    bool showInputs = true, showEffects = true, showOutputs = true;

    static const std::vector<Theme>& getBuiltIn();
    juce::String toJson() const;
    /** Anything missing or out of range keeps the first built-in theme's value. */
    static juce::Result fromJson (const juce::String&, Theme&);
    bool operator== (const Theme&) const;
};

namespace look
{
    const Theme& current();
    /** Changes everything on screen at once, then tells listeners, who may want to lay themselves out again. */
    void apply (const Theme&);
    juce::ChangeBroadcaster& broadcaster();
    /** Lets go of images before the app shuts down. */
    void release();

    /** Gives a component a colour from the theme, now and whenever the theme changes. */
    using Pick = juce::Colour (*)();
    void follow (juce::Component&, int colourId, Pick);

    /** Fills an area with the theme's panel material, lit from above. */
    void drawPanel (juce::Graphics&, juce::Rectangle<int>, juce::Colour, bool raised = true);
    void drawWood (juce::Graphics&, juce::Rectangle<int>);
    /** A sunken display or slot. */
    void drawWell (juce::Graphics&, juce::Rectangle<float>, juce::Colour, float corner = 3.0f);
    void drawScrew (juce::Graphics&, juce::Point<float>, float turn);
    /** Light to dark for a material, top to bottom. */
    juce::Colour materialColour (Theme::Material, juce::Colour track);
}
} // namespace sf
