#include "MainComponent.h"

class StudioForgeApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override       { return "581"; }
    const juce::String getApplicationVersion() override    { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override             { return sf::PluginHost::isScannerCommandLine (getCommandLineParameterArray()); }

    void initialise (const juce::String& commandLine) override
    {
        sf::PluginHost::runScannerIfRequested (getCommandLineParameterArray());

        juce::PropertiesFile::Options o;
        o.applicationName = "581";
        o.filenameSuffix = ".settings";
        o.folderName = "581";
        o.osxLibrarySubFolder = "Application Support";
        properties.setStorageParameters (o);

        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
        sf::ThemePanel::restore (*properties.getUserSettings());
        window = std::make_unique<Window> (*properties.getUserSettings());
        openFromCommandLine (commandLine);
    }

    void shutdown() override
    {
        window.reset();
        sf::look::release();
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
            : DocumentWindow ("581", sf::colours::background, allButtons),
              content (new sf::MainComponent (settings))
        {
            setUsingNativeTitleBar (true);
            setContentOwned (content, true);
            setResizable (true, true);
            setResizeLimits (1160, 640, 10000, 10000);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
            content->grabKeyboardFocus();
        }

        void closeButtonPressed() override { JUCEApplication::getInstance()->systemRequestedQuit(); }

        sf::MainComponent* content;
    };

    juce::ApplicationProperties properties;
    sf::StudioLookAndFeel lookAndFeel;
    std::unique_ptr<Window> window;
};

#if JUCE_WINDOWS
START_JUCE_APPLICATION (StudioForgeApplication)
#else
// The plugin scanner runs before any application start-up, so it never appears in the Dock or takes focus.
JUCE_CREATE_APPLICATION_DEFINE (StudioForgeApplication)

int main (int argc, char* argv[])
{
    if (const juce::StringArray args (argv + 1, argc - 1); sf::PluginHost::isScannerCommandLine (args))
    {
        const juce::ScopedJuceInitialiser_GUI init;
        sf::PluginHost::runScannerIfRequested (args);
        return 1;
    }

    juce::JUCEApplicationBase::createInstance = &juce_CreateApplication;
    return juce::JUCEApplicationBase::main (argc, (const char**) argv);
}
#endif
