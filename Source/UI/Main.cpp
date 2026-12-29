#include "MainComponent.h"

class StudioForgeApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override       { return "StudioForge Pro"; }
    const juce::String getApplicationVersion() override    { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override             { return false; }

    void initialise (const juce::String& commandLine) override
    {
        juce::PropertiesFile::Options o;
        o.applicationName = "StudioForge Pro";
        o.filenameSuffix = ".settings";
        o.folderName = "StudioForge Pro";
        o.osxLibrarySubFolder = "Application Support";
        properties.setStorageParameters (o);

        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
        window = std::make_unique<Window> (*properties.getUserSettings());
        openFromCommandLine (commandLine);
    }

    void shutdown() override
    {
        window.reset();
        properties.closeFiles();
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

    void systemRequestedQuit() override
    {
        if (window != nullptr)
            window->content->confirmClose ([] { quit(); });
        else
            quit();
    }

    void anotherInstanceStarted (const juce::String& commandLine) override { openFromCommandLine (commandLine); }

private:
    void openFromCommandLine (const juce::String& commandLine)
    {
        const auto path = commandLine.unquoted().trim();
        if (path.endsWith (".sforge") && juce::File::isAbsolutePath (path))
            window->content->confirmClose ([this, path] { window->content->openSession (juce::File (path)); });
    }

    struct Window final : public juce::DocumentWindow
    {
        explicit Window (juce::PropertiesFile& settings)
            : DocumentWindow ("StudioForge Pro", sf::colours::background, allButtons),
              content (new sf::MainComponent (settings))
        {
            setUsingNativeTitleBar (true);
            setContentOwned (content, true);
            setResizable (true, true);
            setResizeLimits (980, 480, 10000, 10000);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
            content->grabKeyboardFocus();
        }

        void closeButtonPressed() override { JUCEApplication::getInstance()->systemRequestedQuit(); }

        sf::MainComponent* content;
    };

    juce::ApplicationProperties properties;
    sf::GraphiteLookAndFeel lookAndFeel;
    std::unique_ptr<Window> window;
};

START_JUCE_APPLICATION (StudioForgeApplication)
