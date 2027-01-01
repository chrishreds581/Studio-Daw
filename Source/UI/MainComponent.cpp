#include "MainComponent.h"

namespace sf
{
static constexpr auto sessionPattern = "*.sforge";

/** In quarter notes, in the order of the snap menu. */
static constexpr double snapValues[] = { 0.0, -1.0, 2.0, 1.0, 0.5, 0.25, 0.125, 2.0 / 3.0, 1.0 / 3.0, 1.0 / 6.0 };

static void setIcon (juce::DrawableButton& b, const juce::Path& path, juce::Colour normal, juce::Colour on)
{
    juce::DrawablePath off, active;
    off.setPath (path);
    off.setFill (normal);
    active.setPath (path);
    active.setFill (on);
    b.setImages (&off, nullptr, nullptr, nullptr, &active);
    b.setEdgeIndent (9);
}

//==============================================================================
/** Audio device choice plus the recording options that belong with it. */
class AudioSettingsPanel final : public juce::Component
{
public:
    AudioSettingsPanel (DeviceController& d, SessionController& s, AudioEngine& e, juce::PropertiesFile& settings)
        : selector (d.getManager(), 0, 64, 1, 2, true, false, true, false)
    {
        depthLabel.setText ("Record as", juce::dontSendNotification);
        depth.addItem ("16-bit WAV", 16);
        depth.addItem ("24-bit WAV", 24);
        depth.addItem ("32-bit float WAV", 32);
        depth.setSelectedId (s.getData().bitDepth, juce::dontSendNotification);
        depth.onChange = [&s, this] { s.setBitDepth (depth.getSelectedId()); };

        offsetLabel.setText ("Recording offset", juce::dontSendNotification);
        offset.setRange (-5000, 5000, 1);
        offset.setSliderStyle (juce::Slider::IncDecButtons);
        offset.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 110, 24);
        offset.setTextValueSuffix (" samples");
        offset.setValue (s.getData().recordOffset, juce::dontSendNotification);
        offset.setTooltip ("Corrects interfaces that report the wrong latency. Raise it if new takes sound late.");
        offset.onValueChange = [&s, this] { s.setRecordOffset ((int) offset.getValue()); };

        cores.setButtonText ("Share plugins between processor cores");
        cores.setTooltip ("Lets heavy songs run without dropouts. Turn it off only if a plugin misbehaves.");
        cores.setToggleState (e.useAllCores.load(), juce::dontSendNotification);
        cores.onClick = [&e, &settings, this]
        {
            e.useAllCores.store (cores.getToggleState());
            settings.setValue ("useAllCores", cores.getToggleState());
        };

        version.setText ("581 version " JUCE_APPLICATION_VERSION_STRING, juce::dontSendNotification);
        version.setJustificationType (juce::Justification::centredRight);
        look::follow (version, juce::Label::textColourId, [] { return colours::dimText; });

        depth.setEnabled (! s.isRecording());
        offset.setEnabled (! s.isRecording());

        for (juce::Component* c : std::initializer_list<juce::Component*> { &selector, &depthLabel, &depth, &offsetLabel, &offset, &cores, &version })
            addAndMakeVisible (c);
        setSize (560, 610);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        auto last = r.removeFromBottom (30);
        version.setBounds (last.removeFromRight (150));
        cores.setBounds (last);
        auto row = r.removeFromBottom (30);
        offsetLabel.setBounds (row.removeFromLeft (190));
        offset.setBounds (row.removeFromLeft (220).reduced (0, 2));
        row = r.removeFromBottom (30);
        depthLabel.setBounds (row.removeFromLeft (190));
        depth.setBounds (row.removeFromLeft (220).reduced (0, 2));
        selector.setBounds (r);
    }

private:
    juce::AudioDeviceSelectorComponent selector;
    juce::Label depthLabel, offsetLabel;
    juce::ComboBox depth;
    juce::Slider offset;
    juce::ToggleButton cores;
    juce::Label version;
    juce::TooltipWindow tooltips { this };
};

/** Runs an export with a progress window; deletes itself when done. */
class ExportTask final : public juce::ThreadWithProgressWindow
{
public:
    ExportTask (SessionController::ExportJob j, std::function<void (juce::Result)> done)
        : ThreadWithProgressWindow ("Exporting", true, true), job (std::move (j)), onDone (std::move (done)) {}

    void run() override
    {
        result = job ([this] (double p) { setProgress (p); return ! threadShouldExit(); });
    }

    void threadComplete (bool cancelled) override
    {
        if (! cancelled)
            onDone (result);
        delete this;
    }

private:
    SessionController::ExportJob job;
    std::function<void (juce::Result)> onDone;
    juce::Result result = juce::Result::ok();
};

//==============================================================================
MainComponent::MainComponent (juce::PropertiesFile& p) : settings (p), pluginHost (p.getFile().getParentDirectory())
{
    setWantsKeyboardFocus (true);

    const auto button = [this] (juce::Button& b, const char* tip, std::function<void()> action)
    {
        b.setTooltip (tip);
        b.onClick = std::move (action);
        b.setWantsKeyboardFocus (false);      // so Space always means play/stop
        addAndMakeVisible (b);
    };

    button (newButton,      "New session", [this] { newSession(); });
    button (openButton,     "Open a session, a recent one, or an earlier version of this one", [this] { showOpenMenu(); });
    button (saveButton,     "Save (Ctrl/Cmd+S)", [this] { save(); });
    button (saveAsButton,   "Save a copy with its audio in a new folder", [this] { saveAs(); });
    button (exportButton,   "Export the song or its stems as WAV, AIFF, FLAC or MP3", [this] { exportMix(); });
    button (audioButton,    "Choose the audio interface, sample rate and buffer size", [this] { showAudioSettings(); });
    button (lookButton,     "Themes, colours and interface size", [this] { showThemes(); });
    button (pluginsButton,  "Find VST3 plugins and see any that failed", [this] { pluginUi.showScanPanel (this); });
    button (consoleButton,  "Show or hide the console", [this]
    {
        settings.setValue ("showConsole", consoleButton.getToggleState());
        resized();
    });
    trackHeight = juce::jlimit (TrackRow::shortest, TrackRow::tallest, settings.getIntValue ("trackHeight", TrackRow::shortest));
    consoleHeight = juce::jlimit (200, 2000, settings.getIntValue ("consoleHeight", normalConsoleHeight));
    console.setChosenWidths (settings.getIntValue ("stripWidthDocked", 0), settings.getIntValue ("stripWidthMix", 0));
    console.widthsChanged = [this] (int docked, int mix)
    {
        settings.setValue ("stripWidthDocked", docked);
        settings.setValue ("stripWidthMix", mix);
    };
    consoleGrip.setTooltip ("Drag to make the console taller or shorter. Double-click for the normal height.");
    consoleGrip.started = [this] { consoleHeightAtStart = console.getHeight() + 3; };
    consoleGrip.dragged = [this] (int distance)
    {
        consoleHeight = juce::jlimit (200, juce::jmax (200, getHeight() - 270), consoleHeightAtStart - distance);
        settings.setValue ("consoleHeight", consoleHeight);
        resized();
    };
    consoleGrip.reset = [this]
    {
        consoleHeight = normalConsoleHeight;
        settings.setValue ("consoleHeight", consoleHeight);
        resized();
    };
    consoleButton.setClickingTogglesState (true);
    consoleButton.setToggleState (settings.getBoolValue ("showConsole", true), juce::dontSendNotification);
    button (arrangeTab, "Tracks and clips (F2)", [this] { setPage (Page::arrange); });
    button (mixTab,     "Full-window mixer (F3)", [this] { setPage (Page::mix); });
    button (masterTab,  "Finish the song: loudness, reference and export (F4)", [this] { setPage (Page::master); });
    arrangeTab.setConnectedEdges (juce::Button::ConnectedOnRight);
    mixTab.setConnectedEdges (juce::Button::ConnectedOnLeft | juce::Button::ConnectedOnRight);
    masterTab.setConnectedEdges (juce::Button::ConnectedOnLeft);
    mastering.onExport = [this] { exportMix(); };
    mastering.onProblem = [this] (const juce::Result& r) { report (r); };
    addChildComponent (mastering);
    button (moveButton, "Move the transport to the top or bottom", [this] { moveTransport(); });
    button (addTrackButton, "Add an audio track", [this] { session.addTrack(); });
    button (addInstrumentButton, "Add a virtual instrument", [this] { pluginUi.showInstrumentPicker ({}, addInstrumentButton); });
    button (addBusButton, "Add a bus, an effect bus or a VCA fader", [this] { newBusMenu (pluginUi).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (addBusButton)); });
    button (undoButton, "Undo (Ctrl/Cmd+Z)", [this] { session.undo(); });
    button (redoButton, "Redo (Ctrl/Cmd+Shift+Z)", [this] { session.redo(); });
    button (importButton, "Import audio or MIDI. You can also drop files onto the tracks.", [this] { showImportDialog(); });
    button (keysButton, "On-screen keyboard, for instrument tracks that are armed (R) or live (I)", [this] { showKeyboard(); });
    button (tunerButton, "Tuner (T)", [this] { showTuner(); });
    button (clickButton, "Metronome (C)", [this] { session.setMetronome (clickButton.getToggleState()); });
    button (countButton, "Count in one bar before recording", [this] { session.setCountIn (countButton.getToggleState() ? 1 : 0); });
    button (loopButton, "Loop (L). Drag along the top of the ruler to choose the section.", [this] { toggleLoop(); });
    clickButton.setClickingTogglesState (true);
    countButton.setClickingTogglesState (true);

    snapBox.setTooltip ("Snap to");
    for (auto [id, text] : { std::pair (1, "Snap off"), std::pair (2, "Bar"), std::pair (3, "1/2"), std::pair (4, "1/4"), std::pair (5, "1/8"), std::pair (6, "1/16"),
                             std::pair (7, "1/32"), std::pair (8, "1/4 T"), std::pair (9, "1/8 T"), std::pair (10, "1/16 T") })
        snapBox.addItem (text, id);
    snapBox.onChange = [this] { if (const int i = snapBox.getSelectedId(); i > 0) session.setSnap (snapValues[i - 1]); };

    tempo.setEditable (true);
    tempo.setTooltip ("Tempo where the playhead is, in beats per minute. Click to change. Right-click the ruler to start a new tempo.");
    tempo.setJustificationType (juce::Justification::centred);
    tempo.setFont (juce::FontOptions (16.0f, juce::Font::bold));
    look::follow (tempo, juce::Label::backgroundColourId, [] { return colours::field; });
    tempo.onTextChange = [this]
    {
        const auto map = session.getGrid().map;
        const auto bar = map.barAt ((double) engine.getPosition());
        auto t = map.atBar (bar).tempo;
        const double bpm = tempo.getText().getDoubleValue();
        if (bpm >= 20.0 && bpm <= 400.0 && ! juce::approximatelyEqual (bpm, t.bpm))
        {
            t.bpm = bpm;
            session.edit ("Tempo", [t, bar] (SessionData& d) { edit::setTempoAt (d, bar, t); });
        }
        changeListenerCallback (nullptr);
    };
    signature.setTooltip ("Time signature");
    for (auto [beats, unit] : TimeRuler::signatures)
        signature.addItem (juce::String (beats) + "/" + juce::String (unit), beats * 100 + unit);
    signature.onChange = [this]
    {
        const int id = signature.getSelectedId();
        if (id <= 0) return;
        const auto map = session.getGrid().map;
        const auto bar = map.barAt ((double) engine.getPosition());
        auto t = map.atBar (bar).tempo;
        t.beats = id / 100;
        t.unit = id % 100;
        session.edit ("Time Signature", [t, bar] (SessionData& d) { edit::setTempoAt (d, bar, t); });
    };
    for (juce::Component* c : std::initializer_list<juce::Component*> { &snapBox, &tempo, &signature })
    {
        c->setWantsKeyboardFocus (false);
        addAndMakeVisible (c);
    }

    editor.onChange = [this] { rowHolder.repaint(); };
    editor.onSeek = [this] (juce::int64 position) { seek (position); };
    editor.onOpenMidi = [this] (const juce::String& id) { openNotes (id); };
    editor.onProblem = [this] (const juce::Result& r) { report (r); };
    pianoRoll.onClose = [this] { openNotes ({}); };
    addChildComponent (pianoRoll);
    takesEditor.onClose = [this] { openTakes ({}); };
    takesEditor.onSeek = [this] (juce::int64 position) { seek (position); };
    editor.onStretch = [this] (auto r, auto& undoName, auto also) { stretch (std::move (r), undoName, std::move (also)); };
    ruler.onStretch = editor.onStretch;
    editor.onOpenTakes = [this] (const juce::String& id) { openTakes (id); };
    addChildComponent (takesEditor);
    button (zoomOut,        "Zoom out", [this] { zoom (0.7, getPlayheadSeconds()); });
    button (zoomIn,         "Zoom in", [this] { zoom (1.0 / 0.7, getPlayheadSeconds()); });
    button (rewind,         "Return to start (Enter)", [this] { seek (0); });
    button (stopButton,     "Stop (Space)", [this] { session.stop(); });
    button (playButton,     "Play (Space)", [this] { togglePlay(); });
    button (recordButton,   "Record onto armed tracks (R)", [this] { toggleRecord(); });

    updateIcons();
    look::broadcaster().addChangeListener (this);
    look::follow (recordButton, juce::TextButton::buttonOnColourId, [] { return colours::record; });
    for (auto* b : { &rewind, &stopButton, &playButton, &recordButton, &moveButton })
        look::follow (*b, juce::TextButton::buttonColourId, [] { return colours::lane; });
    look::follow (playButton, juce::TextButton::buttonOnColourId, [] { return colours::accent.darker (1.6f); });

    clock.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 19.0f, juce::Font::bold));
    look::follow (clock, juce::Label::textColourId, [] { return colours::text; });
    look::follow (clock, juce::Label::backgroundColourId, [] { return colours::field; });
    clock.setJustificationType (juce::Justification::centred);
    for (auto* l : { &deviceLabel, &statsLabel })
    {
        l->setFont (juce::FontOptions (11.5f));
        look::follow (*l, juce::Label::textColourId, [] { return colours::dimText; });
        l->setMinimumHorizontalScale (0.8f);
    }
    titleLabel.setFont (juce::FontOptions (13.5f, juce::Font::bold));
    titleLabel.setJustificationType (juce::Justification::centred);
    emptyLabel.setText ("Click + Audio to record a guitar or microphone, or + Instrument to play a synth or drums. You can also drop audio and MIDI files here.", juce::dontSendNotification);
    look::follow (emptyLabel, juce::Label::textColourId, [] { return colours::dimText; });
    emptyLabel.setJustificationType (juce::Justification::centred);

    ruler.onSeek = [this] (juce::int64 position) { seek (position); };
    viewport.setViewedComponent (&rowHolder, false);
    viewport.setScrollBarsShown (true, false);
    scroll.addListener (this);
    scroll.setAutoHide (false);
    waveforms.onUpdate = [this] { rowHolder.repaint(); };

    for (juce::Component* c : std::initializer_list<juce::Component*> { &clock, &titleLabel, &deviceLabel, &statsLabel,
                                                                         &masterMeter, &ruler, &viewport, &scroll, &emptyLabel, &console, &consoleGrip })
        addAndMakeVisible (c);

    pluginUi.onProblem = [this] (const juce::Result& r) { report (r); };
    pluginUi.onKey = [this] (const juce::KeyPress& k) { return keyPressed (k); };
    pluginHost.startScan (false);        // picks up anything installed since last time

    engine.useAllCores.store (settings.getBoolValue ("useAllCores", true));
    session.addChangeListener (this);
    devices.addChangeListener (this);

    const juce::File last (settings.getValue ("lastSession"));
    if (settings.getValue ("lastSession").isNotEmpty() && last.getSiblingFile (".recording.json").existsAsFile())
        openSession (last);        // the last run ended mid-recording: bring that take back
    else
        session.createNew (makeUntitledFile());
    if (settings.getValue ("lastSession").isNotEmpty() && SessionController::hasUnsavedWork (last))
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MainComponent> (this), last] { if (safe != nullptr) safe->openSession (last); });

    page = (Page) juce::jlimit (0, 2, settings.getIntValue ("page", 0));
    setSize (1280, 760);
    startTimerHz (meterRate);

    juce::RuntimePermissions::request (juce::RuntimePermissions::recordAudio, [safe = juce::Component::SafePointer<MainComponent> (this)] (bool)
    {
        if (safe != nullptr)
        {
            const auto state = safe->settings.getXmlValue ("audioDevice");
            safe->devices.open (state.get());
            safe->devices.getManager().addMidiInputDeviceCallback ({}, &safe->engine.getMidiInput());
            safe->enableNewMidiInputs();
        }
    });
}

MainComponent::~MainComponent()
{
    stopTimer();
    keyboardWindow.reset();
    tunerWindow.reset();
    themeWindow.reset();
    look::broadcaster().removeChangeListener (this);
    devices.getManager().removeMidiInputDeviceCallback ({}, &engine.getMidiInput());
    session.removeChangeListener (this);
    devices.removeChangeListener (this);
}

juce::File MainComponent::makeUntitledFile()
{
    const auto name = "Untitled " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S");
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
             .getChildFile ("581").getChildFile (name).getChildFile (name + ".sforge");
}

double MainComponent::getRate() const
{
    if (session.getData().hasAudio() || session.isRecording())
        return session.getData().sampleRate;
    return engine.getSampleRate() > 0.0 ? engine.getSampleRate() : 48000.0;
}

//==============================================================================
void MainComponent::showMessage (const juce::String& title, const juce::String& text)
{
    juce::AlertWindow::showAsync (juce::MessageBoxOptions::makeOptionsOk (juce::MessageBoxIconType::NoIcon, title, text, "OK", this), nullptr);
}

void MainComponent::report (const juce::Result& r)
{
    if (r.failed())
        showMessage ("581", r.getErrorMessage());
}

void MainComponent::confirmClose (std::function<void()> proceed)
{
    if (session.isRecording())
        return showMessage ("Recording in progress", "Stop recording first.");

    if (! session.isDirty() || session.getData().tracks.empty())
    {
        if (session.isDirty())
            SessionController::discardUnsavedWork (session.getFile());
        return proceed();
    }

    using Button = juce::MessageBoxButtonOptions;
    const auto options = juce::MessageBoxOptions()
        .withIconType (juce::MessageBoxIconType::NoIcon)
        .withTitle ("Save changes?")
        .withMessage ("\"" + session.getFile().getFileNameWithoutExtension() + "\" has unsaved changes.")
        .withButton (Button ("Save", 1).withPreferredAction())
        .withButton (Button ("Don't Save", 2))
        .withButton (Button ("Cancel", 0).withRole (juce::MessageBoxButtonRole::cancel))
        .withAssociatedComponent (this);

    juce::AlertWindow::showAsync (options, [safe = juce::Component::SafePointer<MainComponent> (this), proceed] (int choice)
    {
        if (safe == nullptr || choice == 0)
            return;
        if (choice == 1)
            if (auto r = safe->session.save(); r.failed())
                return safe->report (r);
        if (choice == 2)
            SessionController::discardUnsavedWork (safe->session.getFile());
        proceed();
    });
}

void MainComponent::newSession()
{
    confirmClose ([this] { session.stop(); session.createNew (makeUntitledFile()); });
}

void MainComponent::showOpenDialog()
{
    confirmClose ([this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Open session", session.getFile().getParentDirectory().getParentDirectory(), sessionPattern);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const auto& c)
        {
            if (c.getResult() != juce::File())
                openSession (c.getResult());
        });
    });
}

void MainComponent::showOpenMenu()
{
    juce::PopupMenu m, backups;
    m.addItem ("Open...", [this] { showOpenDialog(); });
    m.addSeparator();
    m.addSectionHeader ("Recent");
    bool any = false;
    for (auto& path : juce::StringArray::fromLines (settings.getValue ("recentSessions")))
        if (const juce::File f (path); path.isNotEmpty() && f.existsAsFile() && f != session.getFile())
        {
            m.addItem (f.getFileNameWithoutExtension(), [this, f] { confirmClose ([this, f] { openSession (f); }); });
            any = true;
        }
    if (! any)
        m.addItem ("Nothing yet", false, false, nullptr);
    for (auto& b : session.getBackups())
        backups.addItem (b.getLastModificationTime().formatted ("%d %b %Y, %H:%M"), [this, b] { confirmClose ([this, b]
        {
            session.stop();
            report (session.openBackup (b));
        }); });
    m.addSeparator();
    m.addSubMenu ("Earlier versions of this session", backups, backups.getNumItems() > 0);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (openButton));
}

void MainComponent::rememberSession (const juce::File& f)
{
    settings.setValue ("lastSession", f.getFullPathName());
    auto recent = juce::StringArray::fromLines (settings.getValue ("recentSessions"));
    recent.removeEmptyStrings();
    recent.removeString (f.getFullPathName());
    recent.insert (0, f.getFullPathName());
    recent.removeRange (10, recent.size());
    settings.setValue ("recentSessions", recent.joinIntoString ("\n"));
}

void MainComponent::autosave()
{
    // Reading every plugin's settings can take a moment, so wait for a pause in playing if one comes soon.
    const auto waited = juce::Time::getMillisecondCounter() - lastAutosave;
    if (waited < 60000 || (waited < 300000 && engine.getState() != AudioEngine::State::stopped) || juce::Component::isMouseButtonDownAnywhere())
        return;
    lastAutosave = juce::Time::getMillisecondCounter();
    if (! session.needsAutosave())
        return;
    if (session.autosave().wasOk())
    {
        settings.setValue ("lastSession", session.getFile().getFullPathName());
        settings.saveIfNeeded();                // needed to find it again after a crash
    }
}

void MainComponent::openSession (const juce::File& f)
{
    if (SessionController::hasUnsavedWork (f))
    {
        using Button = juce::MessageBoxButtonOptions;
        const auto options = juce::MessageBoxOptions()
        .withIconType (juce::MessageBoxIconType::NoIcon)
            .withTitle ("Restore unsaved changes?")
            .withMessage ("581 closed unexpectedly while \"" + f.getFileNameWithoutExtension() + "\" had changes that weren't saved. They were kept.")
            .withButton (Button ("Restore", 1).withPreferredAction())
            .withButton (Button (f.existsAsFile() ? "Open Last Save" : "Discard", 2))
            .withAssociatedComponent (this);
        return juce::AlertWindow::showAsync (options, [safe = juce::Component::SafePointer<MainComponent> (this), f] (int choice)
        {
            if (safe == nullptr)
                return;
            if (choice == 2)
            {
                SessionController::discardUnsavedWork (f);
                if (f.existsAsFile())
                    safe->finishOpening (f, false);
            }
            else if (choice == 1)
                safe->finishOpening (f, true);
        });
    }
    finishOpening (f, false);
}

void MainComponent::finishOpening (const juce::File& f, bool unsavedWork)
{
    session.stop();
    if (auto r = unsavedWork ? session.openUnsavedWork (f) : session.open (f); r.failed())
    {
        if (session.getFile() == juce::File())
            session.createNew (makeUntitledFile());
        return report (r);
    }

    rememberSession (f);
    if (session.getData().hasAudio())
        devices.ensureSampleRate (session.getData().sampleRate);

    if (const int n = session.getNumRecoveredTakes(); n > 0)
        showMessage ("Recording recovered", juce::String (n) + (n == 1 ? " take was" : " takes were")
                     + " still being recorded when 581 last closed. The audio has been restored.");
    else if (! session.getPluginProblems().isEmpty())
        showMessage ("Some plugins didn't load", session.getPluginProblems().joinIntoString ("\n")
                     + "\n\nThe session is fine without them, and their settings are kept.");
    else if (! session.getMissingFiles().isEmpty())
        showMessage ("Missing audio", "These files weren't found in the session's Audio folder:\n\n"
                     + session.getMissingFiles().joinIntoString ("\n"));
}

void MainComponent::save()
{
    if (session.isRecording())
        return;     // saved automatically when the take ends

    const auto r = session.save();
    if (r.wasOk())
        rememberSession (session.getFile());
    report (r);
}

void MainComponent::saveAs()
{
    chooser = std::make_unique<juce::FileChooser> ("Save session as", session.getFile().getParentDirectory(), sessionPattern);
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [this] (const auto& c)
    {
        auto f = c.getResult();
        if (f == juce::File())
            return;

        // Each session gets its own folder, so two sessions never share an Audio folder.
        const auto name = f.getFileNameWithoutExtension();
        if (f.getParentDirectory().getFileName() != name)
            f = f.getSiblingFile (name).getChildFile (name + ".sforge");
        const auto r = session.saveCopyTo (f.withFileExtension ("sforge"));
        if (r.wasOk())
            rememberSession (session.getFile());
        report (r);
    });
}

void MainComponent::exportMix()
{
    if (session.isRecording() || ! session.getData().hasAudio())
        return showMessage ("Nothing to export", "Record something first.");

    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new ExportPanel (session, settings, [this] (const SessionController::ExportRequest& r) { startExport (r); }));
    o.dialogTitle = "Export";
    o.dialogBackgroundColour = colours::panel;
    o.componentToCentreAround = this;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

void MainComponent::startExport (const SessionController::ExportRequest& request)
{
    const juce::Component::SafePointer<MainComponent> safe (this);
    const auto reports = std::make_shared<std::vector<ExportReport>>();
    auto* task = new ExportTask (session.makeExportJob (request, reports), [safe, reports, request] (juce::Result r)
    {
        if (safe == nullptr)
            return;
        if (r.failed())
            return safe->report (r);
        juce::String text = "Saved in " + request.folder.getFullPathName();
        if (request.mix && ! reports->empty())
        {
            const auto& m = reports->front();
            text << "\n\nLoudness " << juce::String (m.loudness, 1) << " LUFS, true peak " << juce::String (m.truePeak, 1) << " dBTP, range " << juce::String (m.range, 1) << " LU.";
            if (m.truePeak > 0.0f)
                text << "\n\nThe song goes over full scale, so it will distort. Put 581 Maximizer last on the master.";
        }
        safe->showMessage ("Export finished", text);
    });
    task->launchThread();       // deletes itself when it finishes
}

void MainComponent::showAudioSettings()
{
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new AudioSettingsPanel (devices, session, engine, settings));
    o.dialogTitle = "Audio Settings";
    o.dialogBackgroundColour = colours::panel;
    o.componentToCentreAround = this;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

//==============================================================================
void MainComponent::togglePlay()
{
    if (engine.getState() == AudioEngine::State::stopped)
        report (session.play (engine.getPosition()));
    else
        session.stop();
}

void MainComponent::toggleRecord()
{
    if (session.isRecording())
        return session.stop();

    if (engine.getState() != AudioEngine::State::stopped)
        return report (juce::Result::fail ("Stop playback first, then press record."));

    const auto r = session.record (engine.getPosition());
    if (r.wasOk())
    {
        settings.setValue ("lastSession", session.getFile().getFullPathName());
        settings.saveIfNeeded();        // needed to find the take again after a crash
    }
    report (r);
}

void MainComponent::seek (juce::int64 pos)
{
    if (session.isRecording())
        return;

    if (engine.getState() == AudioEngine::State::stopped)
        engine.locate (pos);
    else
        report (session.play (pos));
}

void MainComponent::showTempo()
{
    if (tempo.isBeingEdited() || signature.isPopupActive())
        return;
    const auto t = session.getGrid().map.atSample ((double) engine.getPosition()).tempo;
    tempo.setText (juce::String (t.bpm, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd ("."), juce::dontSendNotification);
    signature.setSelectedId (t.beats * 100 + t.unit, juce::dontSendNotification);
}

void MainComponent::toggleLoop()
{
    const auto& d = session.getData();
    auto loop = d.loop;
    if (! d.loopOn)
    {
        // Loop what is selected; failing that the last loop, or the first four bars.
        if (const auto s = editor.getSelectedRange(); s.isActive())
            loop = s;
        else if (! loop.isActive())
            loop = { 0, (juce::int64) std::llround (session.getGrid().map.barToSample (4)) };
    }
    session.setLoop (! d.loopOn, loop);
}

void MainComponent::openTakes (const juce::String& id)
{
    const bool show = id.isNotEmpty() && ! (takesEditor.isVisible() && takesEditor.getTrackId() == id);
    if (show)
    {
        openNotes ({});
        setPage (Page::arrange);
        takesEditor.open (id);
    }
    takesEditor.setVisible (show);
    resized();
    repaint();
}

void MainComponent::openNotes (const juce::String& id)
{
    if (id.isNotEmpty())
        takesEditor.setVisible (false);
    if (id.isEmpty())
    {
        session.setPreviewTrack ({});
        pianoRoll.setVisible (false);
        resized();
        repaint();
        grabKeyboardFocus();
        return;
    }
    setPage (Page::arrange);
    pianoRoll.setVisible (true);
    resized();
    pianoRoll.open (id);
    pianoRoll.grabKeyboardFocus();
}

//==============================================================================
/** Converts audio files on a background thread; deletes itself when done. */
class ImportTask final : public juce::ThreadWithProgressWindow
{
public:
    ImportTask (juce::Array<juce::File> f, juce::File to, double r, std::function<void (std::vector<ImportedAudio>, juce::Result)> done)
        : ThreadWithProgressWindow ("Importing audio", true, true), files (std::move (f)), folder (std::move (to)), rate (r), onDone (std::move (done)) {}

    void run() override
    {
        for (int i = 0; i < files.size() && ! threadShouldExit(); ++i)
        {
            ImportedAudio one;
            const auto r = importAudioFile (files[i], folder, rate, one, [&] (double p) { setProgress ((i + p) / files.size()); return ! threadShouldExit(); });
            if (r.wasOk()) imported.push_back (one);
            else           result = r;
        }
    }
    void threadComplete (bool cancelled) override
    {
        if (! cancelled)
            onDone (std::move (imported), result);
        delete this;
    }

private:
    const juce::Array<juce::File> files;
    const juce::File folder;
    const double rate;
    std::vector<ImportedAudio> imported;
    juce::Result result = juce::Result::ok();
    std::function<void (std::vector<ImportedAudio>, juce::Result)> onDone;
};

/** Makes stretched files, several clips of one recording sharing one. */
class StretchTask final : public juce::ThreadWithProgressWindow
{
public:
    StretchTask (std::vector<std::pair<ClipData, StretchRequest>> j, juce::File audio, std::function<void (std::vector<StretchResult>, juce::Result)> done)
        : ThreadWithProgressWindow ("Changing speed and pitch", true, true), jobs (std::move (j)), folder (std::move (audio)), onDone (std::move (done)) {}

    void run() override
    {
        for (size_t i = 0; i < jobs.size() && ! threadShouldExit() && result.wasOk(); ++i)
        {
            StretchResult one;
            result = prepareStretch (jobs[i].first, folder, jobs[i].second, one, [&] (double p) { setProgress (((double) i + p) / (double) jobs.size()); return ! threadShouldExit(); });
            results.push_back (std::move (one));
        }
    }
    void threadComplete (bool cancelled) override
    {
        if (! cancelled)
            onDone (std::move (results), result);
        delete this;
    }

private:
    const std::vector<std::pair<ClipData, StretchRequest>> jobs;
    const juce::File folder;
    std::vector<StretchResult> results;
    juce::Result result = juce::Result::ok();
    std::function<void (std::vector<StretchResult>, juce::Result)> onDone;
};

void MainComponent::stretch (std::vector<StretchRequest> requests, const juce::String& undoName, std::function<void (SessionData&)> also)
{
    if (session.isRecording())
        return report (juce::Result::fail ("Stop recording first."));
    std::vector<std::pair<ClipData, StretchRequest>> jobs;
    for (auto& r : requests)
        if (const auto* c = edit::find (session.getData(), r.clip))
            jobs.push_back ({ *c, r });

    const juce::Component::SafePointer<MainComponent> safe (this);
    auto* task = new StretchTask (std::move (jobs), session.getAudioFolder(), [safe, undoName, also, file = session.getFile()] (std::vector<StretchResult> results, juce::Result r)
    {
        if (safe == nullptr || safe->session.getFile() != file)
            return;
        if (r.wasOk())
            safe->session.applyStretches (results, undoName, also);
        safe->report (r);
    });
    task->launchThread();
}

static constexpr auto importPattern = "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg;*.mid;*.midi";

void MainComponent::showImportDialog()
{
    chooser = std::make_unique<juce::FileChooser> ("Import audio or MIDI", juce::File(), importPattern);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
                          [this] (const auto& c) { importFiles (c.getResults(), {}, engine.getPosition()); });
}

void MainComponent::importFiles (const juce::Array<juce::File>& files, const juce::String& trackId, juce::int64 position)
{
    if (files.isEmpty())
        return;
    if (session.isRecording())
        return report (juce::Result::fail ("Stop recording before importing."));

    juce::Array<juce::File> audio;
    for (auto& f : files)
    {
        if (! f.hasFileExtension ("mid;midi"))
        {
            audio.add (f);
            continue;
        }
        const auto result = session.importMidiFile (f, position, trackId);
        report (result);
        // Several files dropped on one instrument track follow one another.
        if (const auto* t = session.getTrack (trackId); result.wasOk() && t != nullptr && t->isInstrument && ! t->clips.empty())
            position = t->clips.back().getEnd();
    }
    if (audio.isEmpty())
        return;

    const juce::Component::SafePointer<MainComponent> safe (this);
    auto* task = new ImportTask (audio, session.getAudioFolder(), session.getGrid().rate, [safe, trackId, position] (std::vector<ImportedAudio> done, juce::Result r)
    {
        if (safe == nullptr)
            return;
        safe->session.addImportedAudio (done, trackId, position);
        safe->report (r);
    });
    task->launchThread();
}

bool MainComponent::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;mp3;ogg;mid;midi"))
            return true;
    return false;
}

void MainComponent::filesDropped (const juce::StringArray& names, int x, int y)
{
    juce::Array<juce::File> files;
    for (auto& n : names)
        files.add (juce::File (n));

    juce::String track;
    juce::int64 position = engine.getPosition();
    const auto inRows = rowHolder.getLocalPoint (this, juce::Point<int> (x, y));
    if (page == Page::arrange && viewport.getBounds().contains (x, y))
    {
        const auto grid = session.getGrid();
        if (inRows.x >= TrackRow::headerWidth)          // on a track's name panel, the playhead stays
            position = grid.snap ((juce::int64) (juce::jmax (0.0, view.toSeconds ((float) (inRows.x - TrackRow::headerWidth))) * grid.rate));
        if (const int row = inRows.y / trackHeight; juce::isPositiveAndBelow (row, (int) rows.size()))
            track = rows[(size_t) row]->getTrackId();
    }
    importFiles (files, track, position);
}

//==============================================================================
/** A piano on the screen, playable with the mouse or the computer's keys. */
class KeyboardWindow final : public juce::DocumentWindow, private juce::MidiKeyboardState::Listener
{
public:
    explicit KeyboardWindow (MidiInputQueue& q) : DocumentWindow ("Keyboard", colours::panel, closeButton), input (q)
    {
        state.addListener (this);
        keys.setAvailableRange (24, 108);
        keys.setLowestVisibleKey (48);
        keys.setVelocity (0.8f, true);
        keys.setSize (720, 90);
        setUsingNativeTitleBar (true);
        setContentNonOwned (&keys, true);
        setAlwaysOnTop (true);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
        keys.grabKeyboardFocus();
    }
    ~KeyboardWindow() override { state.allNotesOff (0); state.removeListener (this); clearContentComponent(); }
    void closeButtonPressed() override { state.allNotesOff (0); setVisible (false); }

private:
    void handleNoteOn (juce::MidiKeyboardState*, int channel, int note, float velocity) override { input.push (juce::MidiMessage::noteOn (channel, note, velocity)); }
    void handleNoteOff (juce::MidiKeyboardState*, int channel, int note, float) override         { input.push (juce::MidiMessage::noteOff (channel, note)); }
    MidiInputQueue& input;
    juce::MidiKeyboardState state;
    juce::MidiKeyboardComponent keys { state, juce::MidiKeyboardComponent::horizontalKeyboard };
};

void MainComponent::showKeyboard()
{
    if (keyboardWindow == nullptr)
        keyboardWindow = std::make_unique<KeyboardWindow> (engine.getMidiInput());
    keyboardWindow->setVisible (true);
    keyboardWindow->toFront (true);
}

void MainComponent::updateIcons()
{
    juce::Path path;
    path.addRectangle (0, 0, 3, 20);
    path.addTriangle (20, 0, 20, 20, 4, 10);
    const auto symbol = colours::text.darker (0.25f);
    setIcon (rewind, path, symbol, symbol);
    path.clear();
    path.addRectangle (0, 0, 20, 20);
    setIcon (stopButton, path, symbol, symbol);
    path.clear();
    path.addTriangle (0, 0, 0, 20, 18, 10);
    setIcon (playButton, path, symbol, colours::accent.brighter (0.5f));
    path.clear();
    path.addEllipse (0, 0, 20, 20);
    setIcon (recordButton, path, colours::record, colours::text);
}

void MainComponent::showThemes()
{
    class Window final : public juce::DocumentWindow
    {
    public:
        explicit Window (MainComponent& m) : DocumentWindow ("Look", colours::panel, closeButton), main (m)
        {
            setUsingNativeTitleBar (true);
            auto* panel = new ThemePanel (m.settings);
            panel->onProblem = [&m] (const juce::Result& r) { m.report (r); };
            setContentOwned (panel, true);
            centreAroundComponent (&m, getWidth(), getHeight());
            setAlwaysOnTop (true);
        }
        void closeButtonPressed() override { juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MainComponent> (&main)] { if (safe != nullptr) safe->themeWindow.reset(); }); }
        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k != juce::KeyPress::escapeKey) return main.keyPressed (k);
            closeButtonPressed();
            return true;
        }
    private:
        MainComponent& main;
    };
    if (themeWindow != nullptr)
        return themeWindow.reset();
    themeWindow = std::make_unique<Window> (*this);
    themeWindow->setVisible (true);
}

void MainComponent::showTuner()
{
    /** Closing it stops the listening and lifts the mute. */
    class Window final : public juce::DocumentWindow
    {
    public:
        explicit Window (MainComponent& m) : DocumentWindow ("Tuner", colours::panel, closeButton), main (m)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new TunerPanel (m.engine.tuner, [&e = m.engine] { return e.getSampleRate(); }, m.settings), true);
            centreAroundComponent (&m, getWidth(), getHeight());
            setAlwaysOnTop (true);
        }
        void closeButtonPressed() override { juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MainComponent> (&main)] { if (safe != nullptr) safe->tunerWindow.reset(); }); }
        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k != juce::KeyPress::escapeKey) return main.keyPressed (k);
            closeButtonPressed();
            return true;
        }
    private:
        MainComponent& main;
    };
    if (tunerWindow != nullptr)
        return tunerWindow.reset();
    tunerWindow = std::make_unique<Window> (*this);
    updateTuner();
    tunerWindow->setVisible (true);
}

void MainComponent::updateTuner()
{
    if (tunerWindow == nullptr)
        return;
    int preferred = -1;                      // the input you are about to record, if there is one
    for (auto& t : session.getData().tracks)
        if (preferred < 0 && t.records() && ! t.isInstrument)
            preferred = t.inputChannel;
    if (auto* panel = dynamic_cast<TunerPanel*> (tunerWindow->getContentComponent()))
        panel->setInputs (inputNames, preferred);
}

void MainComponent::enableNewMidiInputs()
{
    // Anything plugged in works straight away. Switching one off in Audio Settings sticks until the app restarts.
    for (auto& d : juce::MidiInput::getAvailableDevices())
        if (! seenMidiInputs.contains (d.identifier))
        {
            seenMidiInputs.add (d.identifier);
            devices.getManager().setMidiInputDeviceEnabled (d.identifier, true);
        }
}

bool MainComponent::keyPressed (const juce::KeyPress& k)
{
    using K = juce::KeyPress;
    if (k == K (K::spaceKey))                                    { togglePlay(); return true; }
    if (k == K (K::F2Key))                                       { setPage (Page::arrange); return true; }
    if (k == K (K::F3Key))                                       { setPage (Page::mix); return true; }
    if (k == K (K::F4Key))                                       { setPage (Page::master); return true; }
    if (k == K (K::returnKey))                                   { seek (0); return true; }
    if (k == K ('r'))                                            { toggleRecord(); return true; }
    if (k == K ('s', juce::ModifierKeys::commandModifier, 0))    { save(); return true; }

    if (k == K ('z', juce::ModifierKeys::commandModifier, 0))    { session.undo(); return true; }
    if (k == K ('z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0) || k == K ('y', juce::ModifierKeys::commandModifier, 0)) { session.redo(); return true; }
    if (k == K ('t'))                                            { showTuner(); return true; }
    if (k == K ('l'))                                            { toggleLoop(); return true; }
    if (k == K ('c'))                                            { session.setMetronome (! session.getData().metronome); return true; }
    if (! pluginUi.selectedTracks.empty())
    {
        if (k == K (K::escapeKey))                               { selectTracks ({}); return true; }
        if (page != Page::master && editor.getSelection().empty() && (k == K (K::deleteKey) || k == K (K::backspaceKey)))
        {
            session.removeTracks (std::set<juce::String> (pluginUi.selectedTracks));
            return true;
        }
    }
    if (page == Page::arrange && editor.keyPressed (k, engine.getPosition())) return true;

    return false;
}

void MainComponent::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (e.mods.isCommandDown())
    {
        const auto x = e.getEventRelativeTo (&ruler).position.x;
        zoom (std::pow (2.0, w.deltaY * 1.5), view.toSeconds (juce::jmax (0.0f, x)));
    }
    else if (std::abs (w.deltaX) > std::abs (w.deltaY) || e.mods.isShiftDown())
    {
        const auto delta = std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY;
        view.start = juce::jmax (0.0, view.start - delta * 400.0 / view.pixelsPerSecond);
        viewChanged();
    }
}

void MainComponent::zoom (double factor, double anchor)
{
    const float x = view.toX (anchor);
    view.pixelsPerSecond = juce::jlimit (0.5, 20000.0, view.pixelsPerSecond * factor);
    view.start = juce::jmax (0.0, anchor - x / view.pixelsPerSecond);
    viewChanged();
}

void MainComponent::scrollBarMoved (juce::ScrollBar*, double newStart)
{
    view.start = juce::jmax (0.0, newStart);
    ruler.repaint();
    rowHolder.repaint();
    if (takesEditor.isVisible())
        takesEditor.repaint();
}

void MainComponent::viewChanged()
{
    const double width = ruler.getWidth() / view.pixelsPerSecond;
    const double length = (double) session.getData().getLength() / getRate();
    scroll.setRangeLimits (0.0, juce::jmax (length, view.start, getPlayheadSeconds()) + width, juce::dontSendNotification);
    scroll.setCurrentRange (view.start, width, juce::dontSendNotification);
    ruler.repaint();
    rowHolder.repaint();
    if (takesEditor.isVisible())
        takesEditor.repaint();
}

void MainComponent::setPage (Page p)
{
    if (p != Page::master)
        mastering.stopComparing();
    page = p;
    settings.setValue ("page", (int) p);
    mastering.refresh();
    resized();
    repaint();
}

void MainComponent::moveTransport()
{
    settings.setValue ("transportOnTop", ! isTransportOnTop());
    resized();
    repaint();
}

//==============================================================================
void MainComponent::changeListenerCallback (juce::ChangeBroadcaster* source)
{
    if (source == &look::broadcaster())
    {
        updateIcons();
        resized();
    }

    if (source == &devices)
    {
        if (devices.getStatus() == DeviceController::Status::running)
            if (const auto xml = devices.createState())
                settings.setValue ("audioDevice", xml.get());

        inputNames.clear();
        if (auto* d = devices.getManager().getCurrentAudioDevice())
        {
            const auto names = d->getInputChannelNames();
            const auto active = d->getActiveInputChannels();
            for (int i = 0; i < names.size(); ++i)
                inputNames.add (active[i] ? names[i] : juce::String());
        }
    }

    updateTuner();

    const auto& d = session.getData();
    undoButton.setEnabled (session.getUndoName().isNotEmpty() && ! session.isRecording());
    redoButton.setEnabled (session.getRedoName().isNotEmpty() && ! session.isRecording());
    undoButton.setTooltip ("Undo " + session.getUndoName() + " (Ctrl/Cmd+Z)");
    redoButton.setTooltip ("Redo " + session.getRedoName() + " (Ctrl/Cmd+Shift+Z)");
    clickButton.setToggleState (d.metronome, juce::dontSendNotification);
    countButton.setToggleState (d.countInBars > 0, juce::dontSendNotification);
    loopButton.setToggleState (d.loopOn, juce::dontSendNotification);
    showTempo();
    for (int i = 0; i < (int) std::size (snapValues); ++i)
        if (juce::approximatelyEqual (snapValues[i], d.snap))
            snapBox.setSelectedId (i + 1, juce::dontSendNotification);

    refreshRows();
    mastering.refresh();
    pianoRoll.refresh();
    if (takesEditor.isVisible())
        takesEditor.refresh();
    viewChanged();
}

void MainComponent::refreshRows()
{
    const auto& tracks = session.getData().tracks;
    const bool master = session.getData().master.shownLane.isNotEmpty();
    bool same = rows.size() == tracks.size() + (master ? 1 : 0);
    for (size_t i = 0; same && i < rows.size(); ++i)
        same = rows[i]->getTrackId() == (i < tracks.size() ? tracks[i].id : juce::String ("master"));

    if (! same)
        rebuildRows();

    for (auto& r : rows)
        r->refresh (inputNames, session.isRecording());
    console.refresh (inputNames, session.isRecording());

    emptyLabel.setVisible (rows.empty() && page == Page::arrange);
}

void MainComponent::selectTracks (std::set<juce::String> chosen)
{
    pluginUi.selectedTracks = std::move (chosen);
    for (auto& r : rows)
        r->repaint();
    console.repaint();
}

void MainComponent::clickTrack (const juce::String& id, const juce::ModifierKeys& mods, bool released)
{
    auto chosen = pluginUi.selectedTracks;
    if (released)
    {
        // A plain click on one of several, without dragging them, picks just that one.
        if (trackClicked == id)
            selectTracks ({ id });
        trackClicked.clear();
        return;
    }

    trackClicked.clear();
    editor.setSelection ({});          // tracks or clips, not both, so Delete is never a surprise
    const auto& tracks = session.getData().tracks;
    const int from = mix::indexOf (session.getData(), trackAnchor), to = mix::indexOf (session.getData(), id);
    if (mods.isShiftDown() && from >= 0 && to >= 0)
    {
        chosen.clear();
        for (int i = juce::jmin (from, to); i <= juce::jmax (from, to); ++i)
            chosen.insert (tracks[(size_t) i].id);
        return selectTracks (std::move (chosen));
    }

    trackAnchor = id;
    if (mods.isCommandDown())
    {
        if (chosen.erase (id) == 0)
            chosen.insert (id);
    }
    else if (chosen.count (id) == 0)
        chosen = { id };
    else if (! mods.isPopupMenu())
        trackClicked = id;
    selectTracks (std::move (chosen));
}

void MainComponent::dragTracks (int y, bool dropped)
{
    const int count = (int) session.getData().tracks.size();
    const int before = juce::jlimit (0, count, (y + trackHeight / 2) / trackHeight);
    trackClicked.clear();
    if (! dropped)
    {
        dropLine.setBounds (0, juce::jmax (0, before * trackHeight - 2), rowHolder.getWidth(), 4);
        rowHolder.addAndMakeVisible (dropLine);
        dropLine.toFront (false);
        return;
    }
    rowHolder.removeChildComponent (&dropLine);
    // Moving rebuilds the rows, including the one the mouse is on, so let its event finish first.
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MainComponent> (this), ids = pluginUi.selectedTracks, before]
    {
        if (safe != nullptr)
            safe->session.moveTracks (ids, before);
    });
}

void MainComponent::rebuildRows()
{
    rows.clear();
    // Tracks that have gone are no longer selected.
    for (auto it = pluginUi.selectedTracks.begin(); it != pluginUi.selectedTracks.end();)
        it = session.getTrack (*it) != nullptr ? std::next (it) : pluginUi.selectedTracks.erase (it);
    auto channels = session.getData().tracks;
    if (session.getData().master.shownLane.isNotEmpty())
        channels.push_back (session.getData().master);
    for (auto& t : channels)
    {
        auto row = std::make_unique<TrackRow> (pluginUi, editor, t.id, (int) rows.size(), view, waveforms);
        row->heightChosen = [this] (int height) { setTrackHeight (height); };
        row->headerClicked = [this, id = t.id] (const juce::ModifierKeys& mods, bool released) { clickTrack (id, mods, released); };
        row->headerDragged = [this] (int y, bool dropped) { dragTracks (y, dropped); };
        rowHolder.addAndMakeVisible (*row);
        rows.push_back (std::move (row));
    }
    console.rebuild();
    resized();
}

void MainComponent::showLevels()
{
    std::map<juce::String, Peaks> levels;
    for (auto& t : session.getData().tracks)
        if (auto* runtime = session.getRuntime (t.id))
        {
            // While armed, show what will be recorded; otherwise, what is heard.
            const auto in = Peaks::take (runtime->inputMeter), out = Peaks::take (runtime->outputMeter);
            levels[t.id] = t.records() && ! t.isInstrument ? in : out;
        }
    for (auto& r : rows)
        if (const auto it = levels.find (r->getTrackId()); it != levels.end())
            r->showLevels (it->second);
    masterLevels = Peaks::take (engine.masterMeter);
    masterMeter.update (masterLevels);
    if (console.isVisible())
        console.showLevels (levels, masterLevels);
    if (page == Page::master)
        mastering.showLevel (masterLevels);
}

void MainComponent::timerCallback()
{
    // Meters move every frame; everything else every other one.
    if ((frame = ! frame))
        return showLevels();

    session.poll();
    pluginUi.update();
    if (const auto w = session.takeWarning(); w.isNotEmpty())
        showMessage ("Recording problem", w);

    const auto state = engine.getState();
    const bool rolling = state != AudioEngine::State::stopped;
    const double playhead = getPlayheadSeconds();

    playButton.setToggleState (rolling && ! session.isRecording(), juce::dontSendNotification);
    recordButton.setToggleState (session.isRecording(), juce::dontSendNotification);

    for (auto* b : { &newButton, &openButton, &saveButton, &saveAsButton, &exportButton, &audioButton, &importButton, &addTrackButton, &addInstrumentButton, &addBusButton })
        b->setEnabled (! session.isRecording());
    rewind.setEnabled (! session.isRecording());

    const int minutes = (int) (playhead / 60.0);
    clock.setText (engine.isCountingIn() ? "count-in" : session.getGrid().toText (engine.getPosition()) + "  " + juce::String (minutes) + ":" + juce::String (playhead - minutes * 60.0, 1).paddedLeft ('0', 4),
                   juce::dontSendNotification);
    editor.playhead = engine.getPosition();
    if (pianoRoll.isVisible())
        pianoRoll.setPlayhead (engine.getPosition());
    if (takesEditor.isVisible())
        takesEditor.setPlayhead (getPlayheadSeconds());

    if (rolling)
    {
        const float x = view.toX (playhead);
        if (x < 0.0f || x > (float) ruler.getWidth() * 0.9f)
        {
            view.start = juce::jmax (0.0, playhead - ruler.getWidth() * 0.1 / view.pixelsPerSecond);
            viewChanged();
        }
    }

    if (! juce::exactlyEqual (ruler.playhead, playhead))
    {
        ruler.playhead = playhead;
        ruler.repaint();
    }

    for (auto& r : rows)
    {
        r->followAutomation();
        r->tick (playhead);
    }
    if (console.isVisible())
        console.followAutomation();
    showLevels();
    monitor.update (engine);
    if (page == Page::master)
        mastering.tick();

    if (ticks % 60 == 0)
        enableNewMidiInputs();

    if (++ticks % 10 == 0)
    {
        autosave();
        showTempo();
        using S = DeviceController::Status;
        const auto status = devices.getStatus();
        const auto prefix = status == S::fallback ? "Using a substitute device: " : status == S::recovering ? "Reconnecting: " : "";
        deviceLabel.setText (prefix + devices.getDescription(), juce::dontSendNotification);
        deviceLabel.setColour (juce::Label::textColourId, status == S::running ? colours::dimText : colours::solo);

        const int xruns = juce::jmax (0, devices.getManager().getXRunCount());
        titleLabel.setText (session.getFile().getFileNameWithoutExtension() + (session.isDirty() ? " (unsaved)" : ""),
                            juce::dontSendNotification);
        statsLabel.setText ("CPU " + juce::String (juce::roundToInt (devices.getManager().getCpuUsage() * 100.0)) + "%"
                            + "  |  Dropouts " + juce::String (xruns)
                            + "  |  Late disk reads " + juce::String (engine.getPlaybackDropoutFrames()),
                            juce::dontSendNotification);
    }
}

//==============================================================================
void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
    look::drawPanel (g, getLocalBounds().withHeight (toolbarHeight - 2), colours::panel);
    if (page == Page::arrange)
        look::drawPanel (g, { 0, ruler.getY(), TrackRow::headerWidth, 28 }, colours::panel);
    look::drawPanel (g, transportArea, colours::panelLight);
    // The clock is a display let into the panel
    look::drawWell (g, clock.getBounds().toFloat().expanded (2.0f), colours::field, 4.0f);
}

void MainComponent::setTrackHeight (int height)
{
    trackHeight = juce::jlimit (TrackRow::shortest, TrackRow::tallest, height);
    settings.setValue ("trackHeight", trackHeight);
    resized();
}

void MainComponent::resized()
{
    auto r = getLocalBounds();

    // Toolbar
    auto top = r.removeFromTop (toolbarHeight).withTrimmedBottom (2).reduced (8, 6);
    for (auto* b : { &newButton, &openButton, &saveButton, &saveAsButton, &exportButton })
    {
        b->setBounds (top.removeFromLeft (58));
        top.removeFromLeft (2);
    }
    audioButton.setBounds (top.removeFromRight (112));
    top.removeFromRight (3);
    pluginsButton.setBounds (top.removeFromRight (62));
    top.removeFromRight (3);
    lookButton.setBounds (top.removeFromRight (50));
    top.removeFromRight (3);
    if (page == Page::arrange)
        consoleButton.setBounds (top.removeFromRight (76));
    top.removeFromLeft (14);
    arrangeTab.setBounds (top.removeFromLeft (70));
    mixTab.setBounds (top.removeFromLeft (48));
    masterTab.setBounds (top.removeFromLeft (62));
    arrangeTab.setToggleState (page == Page::arrange, juce::dontSendNotification);
    mixTab.setToggleState (page == Page::mix, juce::dontSendNotification);
    masterTab.setToggleState (page == Page::master, juce::dontSendNotification);
    addTrackButton.setVisible (page != Page::master);
    addInstrumentButton.setVisible (page != Page::master);
    addBusButton.setVisible (page != Page::master);
    mastering.setVisible (page == Page::master);
    top.removeFromLeft (14);
    for (auto* b : { &undoButton, &redoButton, &importButton, &keysButton, &tunerButton })
    {
        b->setBounds (top.removeFromLeft (52));
        top.removeFromLeft (2);
    }
    if (page == Page::mix)
    {
        top.removeFromLeft (8);
        addTrackButton.setBounds (top.removeFromLeft (64));
        top.removeFromLeft (2);
        addInstrumentButton.setBounds (top.removeFromLeft (92));
    }
    top.removeFromLeft (page == Page::mix ? 2 : 8);
    addBusButton.setBounds (top.removeFromLeft (54));
    titleLabel.setBounds (top);
    titleLabel.setVisible (top.getWidth() >= 60);          // the window title shows it too

    // Transport, along the top or bottom
    const bool onTop = isTransportOnTop();
    transportArea = onTop ? r.removeFromTop (transportHeight).withTrimmedBottom (2)
                          : r.removeFromBottom (transportHeight).withTrimmedTop (2);
    auto bar = transportArea.reduced (12, 9);
    juce::Path arrow;
    onTop ? arrow.addTriangle (0, 0, 20, 0, 10, 14) : arrow.addTriangle (0, 14, 20, 14, 10, 0);
    setIcon (moveButton, arrow, colours::dimText, colours::dimText);
    moveButton.setBounds (bar.removeFromRight (34).withSizeKeepingCentre (34, 28));
    bar.removeFromRight (8);
    auto centre = bar.withSizeKeepingCentre (4 * 48 + 12 + 190, bar.getHeight());
    auto left = bar.withRight (centre.getX() - 12);
    auto right = bar.withLeft (centre.getRight() + 14);
    for (auto* b : { &rewind, &stopButton, &playButton, &recordButton })
        b->setBounds (centre.removeFromLeft (48).reduced (1, 0));
    centre.removeFromLeft (12);
    clock.setBounds (centre);
    deviceLabel.setBounds (left.removeFromTop (left.getHeight() / 2));
    statsLabel.setBounds (left);
    auto controls = right.withSizeKeepingCentre (right.getWidth(), 28);
    tempo.setBounds (controls.removeFromLeft (56));
    controls.removeFromLeft (4);
    signature.setBounds (controls.removeFromLeft (54));
    controls.removeFromLeft (4);
    for (auto [b, w] : { std::pair (&clickButton, 46), std::pair (&countButton, 62), std::pair (&loopButton, 46) })
    {
        b->setBounds (controls.removeFromLeft (w));
        controls.removeFromLeft (3);
    }
    controls.removeFromLeft (6);
    masterMeter.setBounds (controls.withSizeKeepingCentre (controls.getWidth(), 14));

    consoleButton.setVisible (page == Page::arrange);          // the Mix page always shows it
    console.setVisible (page == Page::mix || (page == Page::arrange && consoleButton.getToggleState()));
    console.setLarge (page == Page::mix);
    for (juce::Component* c : std::initializer_list<juce::Component*> { &viewport, &ruler, &scroll, &zoomIn, &zoomOut, &snapBox })
        c->setVisible (page == Page::arrange);

    emptyLabel.setVisible (rows.empty() && page == Page::arrange);

    consoleGrip.setVisible (false);

    if (page != Page::arrange)
    {
        pianoRoll.setVisible (false);
        takesEditor.setVisible (false);
        if (page == Page::mix) console.setBounds (r);
        else                   mastering.setBounds (r);
        return;
    }

    // The note editor takes the console's place while it is open.
    if (pianoRoll.isVisible())
    {
        console.setVisible (false);
        pianoRoll.setBounds (r.removeFromBottom (juce::jmin (consoleHeight + 40, r.getHeight() - 170)).withTrimmedTop (3));
    }
    else if (takesEditor.isVisible())
    {
        console.setVisible (false);
        takesEditor.setBounds (r.removeFromBottom (juce::jmin (consoleHeight + 40, takesEditor.getWantedHeight(), r.getHeight() - 170)).withTrimmedTop (3));
    }
    else if (console.isVisible())
    {
        console.setBounds (r.removeFromBottom (juce::jmin (consoleHeight, r.getHeight() - 170)).withTrimmedTop (3));
        consoleGrip.setVisible (true);
        consoleGrip.setBounds (console.getX(), console.getY() - 4, console.getWidth(), 8);
        consoleGrip.toFront (false);
    }

    // Arrangement
    auto strip = r.removeFromTop (28);
    auto tools = strip.removeFromLeft (TrackRow::headerWidth).reduced (6, 3);
    addTrackButton.setBounds (tools.removeFromLeft (60));
    tools.removeFromLeft (2);
    addInstrumentButton.setBounds (tools.removeFromLeft (88));
    tools.removeFromLeft (3);
    zoomIn.setBounds (tools.removeFromRight (22));
    zoomOut.setBounds (tools.removeFromRight (22));
    tools.removeFromRight (3);
    snapBox.setBounds (tools);
    scroll.setBounds (r.removeFromBottom (12).withTrimmedLeft (TrackRow::headerWidth));
    viewport.setBounds (r);
    ruler.setBounds (strip.withWidth (viewport.getMaximumVisibleWidth() - TrackRow::headerWidth));
    emptyLabel.setBounds (r);

    rowHolder.setSize (viewport.getMaximumVisibleWidth(), juce::jmax (viewport.getMaximumVisibleHeight(), (int) rows.size() * trackHeight));
    for (size_t i = 0; i < rows.size(); ++i)
        rows[i]->setBounds (0, (int) i * trackHeight, rowHolder.getWidth(), trackHeight);

    viewChanged();
}
} // namespace sf
