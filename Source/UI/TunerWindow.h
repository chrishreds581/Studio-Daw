#pragma once
#include "../Guitar/TunerTap.h"
#include "../Guitar/PitchDetector.h"
#include "../Themes/StudioLookAndFeel.h"
#include <juce_data_structures/juce_data_structures.h>

namespace sf
{
/** Listens to one input directly, so nothing has to be armed or set up first. */
class TunerPanel final : public juce::Component, private juce::Timer
{
public:
    /** `rate` gives the sample rate now, or 0 when there is no sound. */
    TunerPanel (TunerTap&, std::function<double()> rate, juce::PropertiesFile&);
    ~TunerPanel() override;
    /** Names by physical channel; empty ones are switched off. `preferred` is used until one is picked by hand. */
    void setInputs (const juce::StringArray&, int preferred);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    TunerTap& tap;
    const std::function<double()> getRate;
    juce::PropertiesFile& settings;
    juce::ComboBox input, tuning;
    juce::Slider reference;
    juce::TextButton mute { "Mute output" };
    juce::StringArray shownInputs;
    bool picked = false;

    std::unique_ptr<PitchDetector> detector;
    double detectorRate = 0.0;
    std::vector<float> recent;
    std::vector<double> readings;             // the last few, for a median
    int silentTicks = 100;
    NoteName note;
    double cents = 0.0, hz = 0.0;             // cents from the target
    int target = -1;                          // string index
};
} // namespace sf
