#pragma once
#include "../Themes/StudioLookAndFeel.h"
#include <juce_gui_extra/juce_gui_extra.h>

namespace sf
{
/** Chooses a theme and lets every part of it be changed. The whole app is the preview. */
class ThemePanel final : public juce::Component, private juce::ChangeListener
{
public:
    explicit ThemePanel (juce::PropertiesFile&);
    ~ThemePanel() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    std::function<void (const juce::Result&)> onProblem;

    /** The theme and interface size chosen last time. Call once at start-up. */
    static void restore (juce::PropertiesFile&);

private:
    struct Swatch;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    /** Changes the user's own theme, starting it from whatever is showing if need be. */
    void customise (const std::function<void (Theme&)>&);
    void use (const Theme&);
    void refresh();
    void pick (int slot);

    juce::PropertiesFile& settings;
    std::vector<std::unique_ptr<juce::TextButton>> themes;       // the built-in ones, then the user's own
    std::vector<std::unique_ptr<Swatch>> swatches;
    juce::ComboBox surface, caps, knobs, meters, scale;
    juce::ToggleButton wood { "Wooden ends" }, vu { "VU meters" }, inputs { "Inputs" }, effects { "Plugins and sends" }, outputs { "Outputs" };
    juce::Slider width;
    juce::TextButton load { "Open Theme..." }, save { "Save Theme As..." };
    std::unique_ptr<juce::FileChooser> chooser;
};
} // namespace sf
