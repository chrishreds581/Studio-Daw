#pragma once
#include "RigProcessor.h"
#include "../Themes/StudioLookAndFeel.h"
#include "../UI/TunerWindow.h"

namespace sf::amps
{
/** Keeps things that every open window shares. */
struct Shared
{
    Shared();
    ~Shared();
    StudioLookAndFeel style;
    juce::PropertiesFile settings;
};

/** The blocks in order, left to right, as the sound goes. Click to open one, drag to move it. */
class ChainView final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit ChainView (RigProcessor&);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;
    juce::String getTooltip() override;

    std::function<void (int)> onSelect;                      // -1 for none
    void select (int);
    int getSelected() const noexcept { return selected; }
    void showAddMenu (int at, juce::Rectangle<int> screenArea);
    juce::Rectangle<float> tile (int index) const;

private:
    void showBlockMenu (int index);
    juce::Rectangle<float> light (int index) const { return tile (index).removeFromTop (22.0f).removeFromRight (24.0f); }
    int indexAt (juce::Point<float>) const;                  // the count of blocks is the add button, -1 is nothing
    RigProcessor& rig;
    int selected = 0, dragging = -1, target = -1;
    float dragX = 0.0f, grabbed = 0.0f;
    bool moved = false;
};

/** A level meter lying on its side. */
class LevelBar final : public juce::Component, private juce::Timer
{
public:
    LevelBar (RigProcessor& r, bool o) : rig (r), ofOutput (o) { startTimerHz (30); }
    void paint (juce::Graphics&) override;
private:
    void timerCallback() override;
    RigProcessor& rig;
    const bool ofOutput;
    float level[2] {};
    int clipped = 0;
};

class RigEditor final : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
    explicit RigEditor (RigProcessor&);
    ~RigEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    void timerCallback() override;
    void openBlock (int);
    void refreshRigs();
    void pickRig();
    void stepRig (int by);
    void save();
    void open (const juce::File&);
    void say (const juce::String&);
    void showTuner (bool);
    void tap();

    juce::SharedResourcePointer<Shared> shared;
    RigProcessor& rig;
    juce::ComboBox rigs, source;
    juce::TextButton previous { "<" }, next { ">" }, saveButton { "Save rig" }, openButton { "Open..." }, tunerButton { "Tuner" }, tapButton { "Tap" };
    juce::Slider input, output, tempo;
    juce::Label inputLabel { {}, "Input" }, outputLabel { {}, "Output" }, tempoLabel { {}, "Tempo" }, message;
    LevelBar inMeter, outMeter;
    juce::Viewport chainPort, blockPort;
    ChainView chain;
    juce::Component holder;                                  // the open block's own controls, in the middle
    std::shared_ptr<PluginSlot> opened;                      // kept alive for as long as its controls are on screen
    std::unique_ptr<juce::AudioProcessorEditor> controls;
    std::unique_ptr<TunerPanel> tunerPanel;
    std::vector<juce::File> files;
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<juce::SliderParameterAttachment> inputLink, outputLink, tempoLink;
    std::unique_ptr<juce::ComboBoxParameterAttachment> sourceLink;
    std::vector<double> taps;
    juce::TooltipWindow tips { this, 600 };
    int seen = -1, messageTicks = 0;
};
} // namespace sf::amps
