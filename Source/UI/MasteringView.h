#pragma once
#include "TrackControls.h"
#include "../Mastering/MasterMonitor.h"

namespace sf
{
/** The Master page: the master's plugins, what the mix measures, and a finished song to compare it with. */
class MasteringView final : public juce::Component, public juce::FileDragAndDropTarget
{
public:
    MasteringView (PluginUi&, AudioEngine&, MasterMonitor&, juce::PropertiesFile&);
    ~MasteringView() override;

    /** Call regularly while showing. */
    void tick();
    void showLevel (Peaks master) { meter.update (master); }
    void refresh();
    /** Leaving the page always goes back to hearing the real mix. */
    void stopComparing();
    std::function<void()> onExport;
    std::function<void (const juce::Result&)> onProblem;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    class Loader;
    void addChain();
    void chooseReference();
    void loadReference (const juce::File& source, bool import);
    void updateGains();
    void paintSpectrum (juce::Graphics&, juce::Rectangle<float>);
    void paintStereo (juce::Graphics&, juce::Rectangle<float>);
    void paintHistory (juce::Graphics&, juce::Rectangle<float>);
    void paintNumbers (juce::Graphics&, juce::Rectangle<int>);
    void paintReference (juce::Graphics&, juce::Rectangle<int>);

    SessionController& session;
    AudioEngine& engine;
    MasterMonitor& monitor;
    juce::PropertiesFile& settings;

    InsertRack rack;
    juce::TextButton chain { "Add mastering chain" }, before { "Before" }, after { "After" }, reference { "Reference" }, match { "Match loudness" },
                     load { "Load a song..." }, remove { "Remove" }, resetButton { "Reset" }, exportButton { "Export..." };
    juce::ComboBox target;
    juce::Slider fader;
    LevelMeter meter { true };

    std::shared_ptr<const ReferenceTrack> song;
    juce::String loadedFile;
    float chainGain = 0.0f;             // how much louder the master's plugins make the mix, in LU
    std::unique_ptr<Loader> loader;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Rectangle<int> chainArea, spectrumArea, stereoArea, historyArea, numbersArea, songArea, waveArea;
};
} // namespace sf
