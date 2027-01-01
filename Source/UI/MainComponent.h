#pragma once
#include "PianoRoll.h"
#include "ExportPanel.h"
#include "MasteringView.h"
#include "ThemePanel.h"
#include "TakesEditor.h"
#include "Timeline.h"
#include "TunerWindow.h"
#include "../AudioEngine/DeviceController.h"

namespace sf
{
class MainComponent final : public juce::Component,
                            private juce::ChangeListener,
                            private juce::Timer,
                            public juce::FileDragAndDropTarget,
                            private juce::ScrollBar::Listener
{
public:
    explicit MainComponent (juce::PropertiesFile&);
    ~MainComponent() override;

    /** Asks about unsaved changes if there are any, then calls `proceed` unless cancelled. */
    void confirmClose (std::function<void()> proceed);
    void openSession (const juce::File&);

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int x, int y) override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void showLevels();
    void scrollBarMoved (juce::ScrollBar*, double newStart) override;

    void newSession();
    void showOpenMenu();
    void rememberSession (const juce::File&);
    void finishOpening (const juce::File&, bool unsavedWork);
    void autosave();
    void showOpenDialog();
    void save();
    void saveAs();
    void exportMix();
    void startExport (const SessionController::ExportRequest&);
    void showAudioSettings();
    void togglePlay();
    void toggleRecord();
    void seek (juce::int64 position);
    void toggleLoop();
    void showTempo();
    void openNotes (const juce::String& clipId);
    void openTakes (const juce::String& trackId);
    void showImportDialog();
    void importFiles (const juce::Array<juce::File>&, const juce::String& trackId, juce::int64 position);
    void stretch (std::vector<StretchRequest>, const juce::String& undoName, std::function<void (SessionData&)> also);
    void showKeyboard();
    void showTuner();
    void showThemes();
    void updateIcons();
    void updateTuner();
    void enableNewMidiInputs();
    void zoom (double factor, double anchorSeconds);
    void viewChanged();
    enum class Page { arrange, mix, master };
    void setPage (Page);
    void moveTransport();
    bool isTransportOnTop() const { return settings.getBoolValue ("transportOnTop", false); }
    void rebuildRows();
    void refreshRows();
    void report (const juce::Result&);
    void showMessage (const juce::String& title, const juce::String& text);
    double getRate() const;
    double getPlayheadSeconds() const { return (double) engine.getPosition() / getRate(); }
    static juce::File makeUntitledFile();
    static constexpr int toolbarHeight = 40, transportHeight = 58, normalConsoleHeight = 314;

    juce::PropertiesFile& settings;
    AudioEngine engine;
    PluginHost pluginHost;
    SessionController session { engine, &pluginHost };
    PluginUi pluginUi { session, pluginHost };
    DeviceController devices { engine };
    WaveformCache waveforms;
    TimelineView view;
    ArrangeEditor editor { session, view };

    juce::TextButton newButton { "New" }, openButton { "Open" }, saveButton { "Save" }, saveAsButton { "Save As" },
                     exportButton { "Export" }, audioButton { "Audio Settings" }, consoleButton { "Console" }, lookButton { "Look" }, pluginsButton { "Plugins" }, arrangeTab { "Arrange" }, mixTab { "Mix" }, masterTab { "Master" }, addTrackButton { "+ Audio" }, addInstrumentButton { "+ Instrument" }, addBusButton { "+ Bus" },
                     undoButton { "Undo" }, redoButton { "Redo" }, importButton { "Import" }, keysButton { "Keys" }, tunerButton { "Tuner" },
                     clickButton { "Click" }, countButton { "Count-in" }, loopButton { "Loop" };
    juce::ComboBox snapBox, signature;
    juce::Label tempo;
    juce::TextButton zoomOut { "-" }, zoomIn { "+" };
    juce::DrawableButton rewind { "Return to start", juce::DrawableButton::ImageOnButtonBackground },
                         moveButton { "Move transport", juce::DrawableButton::ImageOnButtonBackground },
                         stopButton { "Stop", juce::DrawableButton::ImageOnButtonBackground },
                         playButton { "Play", juce::DrawableButton::ImageOnButtonBackground },
                         recordButton { "Record", juce::DrawableButton::ImageOnButtonBackground };
    juce::Label clock, titleLabel, deviceLabel, statsLabel, emptyLabel;
    LevelMeter masterMeter { false };

    TimeRuler ruler { session, view };
    PianoRoll pianoRoll { session, engine.getMidiInput() };
    TakesEditor takesEditor { session, view, waveforms };
    Console console { pluginUi };
    ResizeGrip consoleGrip { false };
    int consoleHeight = normalConsoleHeight, trackHeight = TrackRow::shortest, consoleHeightAtStart = 0;
    void setTrackHeight (int);
    void clickTrack (const juce::String& id, const juce::ModifierKeys&, bool released);
    void dragTracks (int yInList, bool dropped);
    void selectTracks (std::set<juce::String>);
    juce::String trackAnchor, trackClicked;
    struct DropLine final : juce::Component
    {
        void paint (juce::Graphics& g) override { g.fillAll (colours::accent); }
    };
    DropLine dropLine;
    MasteringView mastering { pluginUi, engine, monitor, settings };
    juce::Viewport viewport;
    /** The list of tracks. A box dragged from the empty space under them selects clips too. */
    struct RowHolder final : juce::Component
    {
        RowHolder (ArrangeEditor& e, const int& h) : editor (e), rowHeight (h) {}
        bool below (juce::Point<float> p) const { return p.x >= (float) TrackRow::headerWidth; }
        static juce::Point<float> inLane (juce::Point<float> p) { return p.translated (-(float) TrackRow::headerWidth, 0.0f); }
        void mouseDown (const juce::MouseEvent& e) override
        {
            if ((dragging = below (e.position) && ! e.mods.isPopupMenu()))
                editor.mouseDown (0, inLane (e.position), (float) rowHeight, e.mods, *this);
        }
        void mouseDrag (const juce::MouseEvent& e) override { if (dragging) editor.mouseDrag (inLane (e.position), (float) rowHeight, e.mods); }
        void mouseUp (const juce::MouseEvent&) override     { if (std::exchange (dragging, false)) editor.mouseUp(); }
        void paint (juce::Graphics& g) override             // the part of the box that is below the tracks
        {
            if (const auto box = editor.getBox(); ! box.isEmpty())
            {
                const auto here = box.translated ((float) TrackRow::headerWidth, 0.0f);
                g.setColour (colours::accent.withAlpha (0.18f));
                g.fillRect (here);
                g.setColour (colours::accent);
                g.drawRect (here, 1.0f);
            }
        }
        ArrangeEditor& editor;
        const int& rowHeight;
        bool dragging = false;
    };
    RowHolder rowHolder { editor, trackHeight };
    std::vector<std::unique_ptr<TrackRow>> rows;      // the master's comes last, when its automation is showing
    juce::ScrollBar scroll { false };
    juce::StringArray inputNames;
    juce::TooltipWindow tooltips { this };
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<juce::DocumentWindow> keyboardWindow, tunerWindow, themeWindow;
    juce::StringArray seenMidiInputs;
    int ticks = 0;
    bool frame = false;
    juce::uint32 lastAutosave = juce::Time::getMillisecondCounter();
    Peaks masterLevels;
    Page page = Page::arrange;
    MasterMonitor monitor;
    juce::Rectangle<int> transportArea;
};
} // namespace sf
