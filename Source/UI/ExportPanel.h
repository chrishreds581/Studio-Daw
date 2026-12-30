#pragma once
#include "../ProjectManager/SessionController.h"
#include "../Themes/StudioLookAndFeel.h"

namespace sf
{
/** What to export and in which formats; as many as you like in one go. */
class ExportPanel final : public juce::Component
{
public:
    ExportPanel (SessionController&, juce::PropertiesFile&, std::function<void (SessionController::ExportRequest)> start);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void updateButton();
    SessionController& session;
    juce::PropertiesFile& settings;
    std::function<void (SessionController::ExportRequest)> onStart;
    juce::Label name;
    juce::ToggleButton mix { "The whole song" }, tracks { "A stem for every track" }, groups { "A stem for every bus and unrouted track" }, through { "Run stems through the master's plugins" };
    std::vector<std::unique_ptr<juce::ToggleButton>> formats;
    juce::TextButton go { "Choose Folder and Export..." };
    std::unique_ptr<juce::FileChooser> chooser;
};
} // namespace sf
