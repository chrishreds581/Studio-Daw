#include "MasteringView.h"
#include "../Mixer/BuiltInEffects.h"

namespace sf
{
struct LoudnessTarget { const char* name; float loudness, peak; };
static constexpr LoudnessTarget targets[] = { { "Streaming (-14 LUFS)", -14.0f, -1.0f }, { "Apple Music (-16 LUFS)", -16.0f, -1.0f }, { "Loud rock and metal (-9 LUFS)", -9.0f, -0.5f },
                                              { "Broadcast, EBU (-23 LUFS)", -23.0f, -1.0f }, { "Broadcast, US (-24 LUFS)", -24.0f, -2.0f } };

/** Imports and measures a song in the background. */
class MasteringView::Loader final : private juce::Thread
{
public:
    using Done = std::function<void (std::shared_ptr<const ReferenceTrack>, juce::String file, juce::String name, juce::Result)>;
    Loader (juce::File f, juce::File audioFolder, double r, bool importFirst, Done d)
        : juce::Thread ("581 reference"), source (std::move (f)), folder (std::move (audioFolder)), rate (r), import (importFirst), done (std::move (d))
    {
        startThread();
    }
    ~Loader() override { stopThread (20000); }

private:
    void run() override
    {
        auto file = source;
        auto result = juce::Result::ok();
        if (import)
        {
            ImportedAudio one;
            result = importAudioFile (source, folder, rate, one, [this] (double) { return ! threadShouldExit(); });
            file = folder.getChildFile (one.file);
        }
        std::shared_ptr<const ReferenceTrack> track;
        if (result.wasOk())
        {
            track = ReferenceTrack::load (file, [this] { return threadShouldExit(); });
            if (track == nullptr)
                result = juce::Result::fail (source.getFileName() + " can't be used as a reference. It may be missing, damaged, or longer than 20 minutes.");
        }
        if (! threadShouldExit())
            juce::MessageManager::callAsync ([d = done, track, name = file.getFileName(), title = source.getFileNameWithoutExtension(), result] { d (track, name, title, result); });
    }
    const juce::File source, folder;
    const double rate;
    const bool import;
    const Done done;
};

MasteringView::MasteringView (PluginUi& p, AudioEngine& e, MasterMonitor& m, juce::PropertiesFile& s)
    : session (p.session), engine (e), monitor (m), settings (s), rack (p, "master")
{
    const auto button = [this] (juce::TextButton& b, const char* tip, std::function<void()> action)
    {
        b.setWantsKeyboardFocus (false);
        b.setTooltip (tip);
        b.onClick = std::move (action);
        addAndMakeVisible (b);
    };
    button (chain, "Puts an EQ, bus compressor, multiband, imager and maximizer on the master, ready to adjust", [this] { addChain(); });
    button (before, "Hear the mix without the master's plugins", [this] { engine.referenceOn.store (false); session.setMasterBypassed (true); refresh(); });
    button (after, "Hear the finished master", [this] { stopComparing(); refresh(); });
    button (reference, "Hear the reference song", [this] { engine.referenceOn.store (true); refresh(); });
    button (match, "Play all three equally loud, so louder doesn't win just by being louder", [this] { settings.setValue ("matchLoudness", match.getToggleState()); });
    button (load, "A finished song to compare with. You can also drop a file here.", [this] { chooseReference(); });
    button (remove, "Forget this reference", [this] { song = nullptr; loadedFile.clear(); session.setReference (nullptr); session.setReferenceFile ({}, {}); engine.referenceOn.store (false); refresh(); });
    button (resetButton, "Start measuring again", [this] { monitor.reset(); });
    button (exportButton, "Export the finished song", [this] { onExport(); });
    for (auto* b : { &before, &after, &reference })
        b->setColour (juce::TextButton::buttonOnColourId, colours::accent);
    match.setClickingTogglesState (true);
    match.setToggleState (settings.getBoolValue ("matchLoudness", true), juce::dontSendNotification);
    match.setColour (juce::TextButton::buttonOnColourId, colours::accent.darker (0.5f));

    int id = 1;
    for (auto& t : targets) target.addItem (t.name, id++);
    target.setSelectedId (juce::jlimit (1, (int) std::size (targets), settings.getIntValue ("loudnessTarget", 1)), juce::dontSendNotification);
    target.onChange = [this] { settings.setValue ("loudnessTarget", target.getSelectedId()); repaint(); };
    target.setTooltip ("What the numbers are judged against");
    target.setWantsKeyboardFocus (false);

    TrackControls::setUpFader (fader, juce::Slider::LinearVertical);
    TrackControls::connect (fader, session, "master", "gain");
    fader.setColour (juce::Slider::trackColourId, colours::accent);
    fader.setTooltip ("Master level. It comes after the plugins, so leave it at 0 dB to keep the maximizer's ceiling.");
    for (juce::Component* c : std::initializer_list<juce::Component*> { &rack, &target, &fader, &meter })
        addAndMakeVisible (c);
    chain.toFront (false);                       // it sits in the empty part of the rack
}

MasteringView::~MasteringView() { stopComparing(); }

void MasteringView::stopComparing()
{
    engine.referenceOn.store (false);
    engine.compareGain.store (1.0f);
    if (session.isMasterBypassed())
        session.setMasterBypassed (false);
}

void MasteringView::addChain()
{
    const auto add = [this] (const char* name, const char* preset)
    {
        for (auto& d : getBuiltInEffects())
            if (d.name == name)
            {
                if (const auto r = session.addPlugin ("master", d); r.failed())
                    return onProblem (r);
                auto& p = session.getSlot ("master", (int) session.getData().master.inserts.size() - 1)->getPlugin();
                for (int i = 0; i < p.getNumPrograms(); ++i)
                    if (p.getProgramName (i) == preset)
                        p.setCurrentProgram (i);
            }
    };
    if (session.getData().master.inserts.size() + 5 > (size_t) SessionController::maxInserts)
        return onProblem (juce::Result::fail ("There isn't room for five more plugins on the master. Remove some first."));
    add ("581 Pro EQ", "Flat");
    add ("581 Bus Compressor", "Mix glue");
    add ("581 Multiband", "Gentle master");
    add ("581 Imager", "Mono lows, open highs");
    add ("581 Maximizer", "Streaming");
}

//==============================================================================
void MasteringView::chooseReference()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose a finished song to compare with", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const auto& c)
    {
        if (c.getResult() != juce::File())
            loadReference (c.getResult(), true);
    });
}

bool MasteringView::isInterestedInFileDrag (const juce::StringArray& f) { return f.size() == 1 && juce::File (f[0]).hasFileExtension ("wav;aif;aiff;flac;mp3;ogg"); }
void MasteringView::filesDropped (const juce::StringArray& f, int, int) { loadReference (juce::File (f[0]), true); }

void MasteringView::loadReference (const juce::File& source, bool import)
{
    if (session.isRecording())
        return onProblem (juce::Result::fail ("Stop recording first."));
    load.setButtonText ("Loading...");
    load.setEnabled (false);
    const juce::Component::SafePointer<MasteringView> safe (this);
    loader = std::make_unique<Loader> (source, session.getAudioFolder(), session.getGrid().rate, import,
                                       [safe, import, folder = session.getAudioFolder()] (auto track, const juce::String& file, const juce::String& name, const juce::Result& r)
    {
        if (safe == nullptr || safe->session.getAudioFolder() != folder)
            return;                                 // another session was opened meanwhile
        safe->load.setButtonText ("Load a song...");
        safe->load.setEnabled (true);
        if (r.failed())
            return safe->onProblem (r);
        safe->song = track;
        safe->loadedFile = file;
        safe->engine.referenceOffset.store (0);
        safe->session.setReference (track);
        if (import)
            safe->session.setReferenceFile (file, name);
        safe->refresh();
    });
}

void MasteringView::refresh()
{
    const auto& d = session.getData();
    if (d.referenceFile != loadedFile)              // another session, or an undo
    {
        song = nullptr;
        session.setReference (nullptr);
        engine.referenceOn.store (false);
        loadedFile = d.referenceFile;
        if (loadedFile.isNotEmpty())
            loadReference (session.getAudioFolder().getChildFile (loadedFile), false);
    }
    const bool ref = engine.referenceOn.load(), dry = session.isMasterBypassed();
    before.setToggleState (dry && ! ref, juce::dontSendNotification);
    after.setToggleState (! dry && ! ref, juce::dontSendNotification);
    reference.setToggleState (ref, juce::dontSendNotification);
    reference.setEnabled (song != nullptr);
    remove.setVisible (song != nullptr);
    chain.setVisible (d.master.inserts.empty());
    rack.repaint();
    repaint();
}

void MasteringView::updateGains()
{
    // Everything is brought to the loudness of the finished master.
    const float now = monitor.output.getIntegrated(), in = monitor.input.getIntegrated();
    float mix = 0.0f, ref = 0.0f;
    if (match.getToggleState())
    {
        if (! session.isMasterBypassed() && now > -70.0f && in > -70.0f)
            chainGain = now - in;
        if (session.isMasterBypassed())
            mix = chainGain;
        if (song != nullptr && in > -70.0f)
            ref = in + chainGain - song->loudness;
    }
    engine.compareGain.store (juce::Decibels::decibelsToGain (juce::jlimit (-24.0f, 24.0f, mix)));
    engine.referenceGain.store (juce::Decibels::decibelsToGain (juce::jlimit (-24.0f, 12.0f, ref)));
}

void MasteringView::tick (Peaks master)
{
    updateGains();
    meter.update (master);
    if (! fader.isMouseButtonDown())
        fader.setValue (session.getLiveValue ("master", "gain"), juce::dontSendNotification);
    repaint();
}

//==============================================================================
void MasteringView::resized()
{
    auto r = getLocalBounds().reduced (10);
    songArea = r.removeFromBottom (124);
    r.removeFromBottom (10);

    chainArea = r.removeFromLeft (190);
    r.removeFromLeft (10);
    auto c = chainArea.reduced (10).withTrimmedTop (22);
    auto foot = c.removeFromBottom (juce::jmin (230, c.getHeight() / 2));
    rack.setBounds (c.removeFromTop (juce::jmin (c.getHeight(), SessionController::maxInserts * InsertRack::rowHeight)));
    chain.setBounds (chainArea.reduced (10).withTrimmedTop (22 + InsertRack::rowHeight + 6).withHeight (26));
    meter.setBounds (foot.removeFromRight (22).withTrimmedBottom (20));
    fader.setBounds (foot.withTrimmedLeft (20).withTrimmedRight (30));

    numbersArea = r.removeFromRight (236);
    r.removeFromRight (10);
    auto n = numbersArea.reduced (12);
    exportButton.setBounds (n.removeFromBottom (30));
    n.removeFromBottom (6);
    resetButton.setBounds (n.removeFromBottom (24));
    n.removeFromBottom (8);
    target.setBounds (n.removeFromBottom (26));

    auto lower = r.removeFromBottom (juce::jlimit (110, 190, r.getHeight() * 2 / 5));
    r.removeFromBottom (10);
    spectrumArea = r;
    stereoArea = lower.removeFromLeft (juce::jmin (lower.getHeight() + 20, lower.getWidth() / 3));
    lower.removeFromLeft (10);
    historyArea = lower;

    auto s = songArea.reduced (10);
    auto row = s.removeFromTop (28);
    for (auto [b, w] : { std::pair (&before, 80), std::pair (&after, 80), std::pair (&reference, 90) }) { b->setBounds (row.removeFromLeft (w)); row.removeFromLeft (3); }
    row.removeFromLeft (8);
    match.setBounds (row.removeFromLeft (120));
    load.setBounds (row.removeFromRight (120));
    row.removeFromRight (6);
    remove.setBounds (row.removeFromRight (74));
    s.removeFromTop (22);
    waveArea = s;
}

static void panel (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& title)
{
    g.setColour (colours::panel);
    g.fillRoundedRectangle (r.toFloat(), 5.0f);
    g.setColour (colours::dimText);
    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    g.drawText (title, r.reduced (10, 7).removeFromTop (16), juce::Justification::centredLeft);
}

void MasteringView::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
    panel (g, chainArea, "Master chain");
    panel (g, spectrumArea, "Spectrum");
    panel (g, stereoArea, "Stereo");
    panel (g, historyArea, "Loudness over time");
    panel (g, numbersArea, "Loudness");
    panel (g, songArea, {});
    paintSpectrum (g, spectrumArea.reduced (10).withTrimmedTop (20).toFloat());
    paintStereo (g, stereoArea.reduced (10).withTrimmedTop (20).toFloat());
    paintHistory (g, historyArea.reduced (10).withTrimmedTop (20).toFloat());
    paintNumbers (g, numbersArea.reduced (12).withTrimmedTop (22));
    paintReference (g, songArea.reduced (10));
}

void MasteringView::paintSpectrum (juce::Graphics& g, juce::Rectangle<float> r)
{
    juce::Graphics::ScopedSaveState clip (g);
    g.setColour (colours::field);
    g.fillRoundedRectangle (r, 3.0f);
    g.reduceClipRegion (r.toNearestInt());
    const auto xFor = [&] (float hz) { return r.getX() + r.getWidth() * std::log (hz / 20.0f) / std::log (1000.0f); };
    const auto yFor = [&] (double power, float hz, float shift) { const float db = (float) (10.0 * std::log10 (juce::jmax (1.0e-14, power))) + shift + 3.0f * std::log2 (hz / 1000.0f); return r.getBottom() - r.getHeight() * juce::jlimit (0.0f, 1.0f, (db + 72.0f) / 66.0f); };
    g.setFont (juce::FontOptions (10.5f));
    for (int hz : { 30, 50, 100, 200, 500, 1000, 2000, 5000, 10000 })
    {
        g.setColour (juce::Colours::white.withAlpha (0.07f));
        g.fillRect (xFor ((float) hz), r.getY(), 1.0f, r.getHeight());
        g.setColour (colours::dimText.withAlpha (0.8f));
        g.drawText (hz >= 1000 ? juce::String (hz / 1000) + "k" : juce::String (hz), juce::Rectangle<float> (xFor ((float) hz) + 3.0f, r.getBottom() - 14.0f, 30.0f, 12.0f), juce::Justification::left);
    }
    const auto trace = [&] (SpectrumBands::Levels levels, double divide, float shift, int smoothing = 0)
    {
        // Averages are for judging the overall balance, so single notes are blurred out of them.
        for (; smoothing > 0; --smoothing)
        {
            const auto old = levels;
            for (size_t i = 0; i < levels.size(); ++i) levels[i] = 0.25 * old[i == 0 ? 0 : i - 1] + 0.5 * old[i] + 0.25 * old[juce::jmin (i + 1, old.size() - 1)];
        }
        juce::Path p;
        for (int b = 0; b < SpectrumBands::count; ++b)
        {
            const float hz = SpectrumBands::frequencyOf (b), x = xFor (hz), y = yFor (levels[(size_t) b] / divide, hz, shift);
            b == 0 ? p.startNewSubPath (x, y) : p.lineTo (x, y);
        }
        return p;
    };
    auto live = trace (monitor.live, 1.0, 0.0f);
    live.lineTo (r.getRight(), r.getBottom());
    live.lineTo (r.getX(), r.getBottom());
    live.closeSubPath();
    g.setColour (colours::accent.withAlpha (0.28f));
    g.fillPath (live);
    const float loudness = monitor.output.getIntegrated();
    if (song != nullptr)
    {
        g.setColour (colours::solo.withAlpha (0.9f));
        g.strokePath (trace (song->spectrum, 1.0, loudness > -70.0f ? loudness - song->loudness : 0.0f, 12), juce::PathStrokeType (1.6f));
    }
    if (monitor.averaged > 4)
    {
        g.setColour (colours::text);
        g.strokePath (trace (monitor.average, monitor.averaged, 0.0f, 12), juce::PathStrokeType (1.6f));
    }
    auto key = r.reduced (8.0f, 6.0f).removeFromTop (14.0f);
    for (auto [text, c] : { std::pair ("Reference average", colours::solo), std::pair ("Your average", colours::text), std::pair ("Now", colours::accent) })
    {
        if (song == nullptr && c == colours::solo) continue;
        auto cell = key.removeFromRight (text[0] == 'N' ? 36.0f : 112.0f);
        g.setColour (c);
        g.fillRect (cell.removeFromLeft (10.0f).withSizeKeepingCentre (10.0f, 2.0f));
        g.setColour (colours::dimText);
        g.drawText (text, cell.withTrimmedLeft (5.0f), juce::Justification::centredLeft);
    }
}

void MasteringView::paintStereo (juce::Graphics& g, juce::Rectangle<float> r)
{
    auto foot = r.removeFromBottom (18.0f);
    const float size = juce::jmin (r.getWidth(), r.getHeight());
    const auto square = r.withSizeKeepingCentre (size, size);
    g.setColour (colours::field);
    g.fillEllipse (square);
    const auto c = square.getCentre();
    g.setColour (juce::Colours::white.withAlpha (0.08f));
    for (float a : { -0.785398f, 0.785398f, 0.0f })
        g.drawLine (juce::Line<float> (c.getPointOnCircumference (size * 0.5f, a), c.getPointOnCircumference (size * 0.5f, a + juce::MathConstants<float>::pi)), 1.0f);
    float loudest = 0.05f;
    for (auto& p : monitor.recent) loudest = juce::jmax (loudest, std::abs (p.x), std::abs (p.y));
    g.setColour (colours::meterLow.withAlpha (0.7f));
    for (auto& p : monitor.recent)
    {
        // Turned so that mono is a vertical line
        const float side = (p.x - p.y) * 0.5f / loudest, mid = (p.x + p.y) * 0.5f / loudest;
        g.fillRect (c.x - side * size * 0.48f, c.y - mid * size * 0.48f, 1.5f, 1.5f);
    }
    g.setColour (monitor.correlation < 0.0f ? colours::record : colours::dimText);
    g.setFont (juce::FontOptions (11.5f));
    g.drawText ("Correlation " + juce::String (monitor.correlation, 2), foot, juce::Justification::centred);
}

void MasteringView::paintHistory (juce::Graphics& g, juce::Rectangle<float> r)
{
    juce::Graphics::ScopedSaveState clip (g);
    g.setColour (colours::field);
    g.fillRoundedRectangle (r, 3.0f);
    g.reduceClipRegion (r.toNearestInt());
    const auto yFor = [&] (float lufs) { return r.getY() + r.getHeight() * juce::jlimit (0.0f, 1.0f, -lufs / 42.0f); };
    g.setFont (juce::FontOptions (10.5f));
    for (int v : { -6, -14, -23, -32 })
    {
        g.setColour (juce::Colours::white.withAlpha (0.07f));
        g.fillRect (r.getX(), yFor ((float) v), r.getWidth(), 1.0f);
        g.setColour (colours::dimText.withAlpha (0.8f));
        g.drawText (juce::String (v), juce::Rectangle<float> (r.getX() + 3.0f, yFor ((float) v) - 12.0f, 30.0f, 12.0f), juce::Justification::left);
    }
    const auto& goal = targets[(size_t) (target.getSelectedId() - 1)];
    g.setColour (colours::meterLow.withAlpha (0.55f));
    g.fillRect (r.getX(), yFor (goal.loudness), r.getWidth(), 1.0f);
    const auto& h = monitor.history;
    if (h.size() < 2) return;
    juce::Path p;
    const float last = (float) juce::jmax ((size_t) 300, h.size());
    const size_t step = juce::jmax ((size_t) 1, h.size() / 800);
    bool begun = false;
    for (size_t i = 29; i < h.size(); i += step)            // the first three seconds aren't a full measurement yet
    {
        const float x = r.getX() + r.getWidth() * (float) i / last, y = yFor (h[i]);
        begun ? p.lineTo (x, y) : p.startNewSubPath (x, y);
        begun = true;
    }
    g.setColour (colours::accent);
    g.strokePath (p, juce::PathStrokeType (1.6f));
}

void MasteringView::paintNumbers (juce::Graphics& g, juce::Rectangle<int> r)
{
    const auto& m = monitor.output;
    const auto& goal = targets[(size_t) (target.getSelectedId() - 1)];
    const auto show = [] (float v) { return v < -70.0f ? juce::String ("-") : juce::String (v, 1); };
    const float loud = m.getIntegrated();
    const bool known = loud > -70.0f, onTarget = known && std::abs (loud - goal.loudness) <= 1.0f;

    auto big = r.removeFromTop (58);
    g.setColour (onTarget ? colours::meterLow : colours::text);
    g.setFont (juce::FontOptions (46.0f, juce::Font::bold));
    g.drawText (show (loud), big, juce::Justification::centredLeft);
    g.setColour (colours::dimText);
    g.setFont (juce::FontOptions (12.0f));
    g.drawText ("LUFS", big, juce::Justification::bottomRight);
    g.drawText ("whole song", big, juce::Justification::topRight);
    auto advice = r.removeFromTop (20);
    if (known)
        g.drawText (onTarget ? juce::String ("On target") : juce::String (std::abs (loud - goal.loudness), 1) + (loud < goal.loudness ? " dB quieter than the target" : " dB louder than the target"), advice, juce::Justification::centredLeft);
    r.removeFromTop (6);

    const auto row = [&] (const juce::String& name, const juce::String& value, juce::Colour c = colours::text)
    {
        auto line = r.removeFromTop (22);
        if (line.getBottom() > target.getY() - 4) return;
        g.setColour (colours::dimText);
        g.setFont (juce::FontOptions (13.0f));
        g.drawText (name, line, juce::Justification::centredLeft);
        g.setColour (c);
        g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
        g.drawText (value, line, juce::Justification::centredRight);
    };
    row ("True peak", show (m.getTruePeakDb()) + " dBTP", m.getTruePeakDb() > goal.peak + 0.05f ? colours::record : colours::text);
    row ("Last 3 seconds", show (m.getShortTerm()));
    row ("Now", show (m.getMomentary()));
    row ("Loudest moment", show (m.getMaxMomentary()));
    row ("Range", known ? juce::String (m.getRange(), 1) + " LU" : juce::String ("-"));
    row ("Peak to loudness", known ? juce::String (m.getPeakToLoudness(), 1) + " dB" : juce::String ("-"));
}

void MasteringView::paintReference (juce::Graphics& g, juce::Rectangle<int> r)
{
    r.removeFromTop (30);
    auto info = r.removeFromTop (20);
    g.setFont (juce::FontOptions (12.5f));
    g.setColour (colours::dimText);
    if (song == nullptr)
        g.drawText (load.isEnabled() ? "Load a finished song you like the sound of, then switch between it and your mix while playing." : "Measuring the song...", info, juce::Justification::centredLeft);
    else
        g.drawText (session.getData().referenceName + "   " + juce::String (song->loudness, 1) + " LUFS   " + juce::String (song->truePeak, 1) + " dBTP   range " + juce::String (song->range, 1)
                    + " LU      Click the waveform to jump to a part.", info, juce::Justification::centredLeft);

    const auto w = waveArea.toFloat();
    g.setColour (colours::field);
    g.fillRoundedRectangle (w, 3.0f);
    if (song == nullptr)
        return;
    g.setColour (colours::solo.withAlpha (engine.referenceOn.load() ? 0.9f : 0.45f));
    for (int x = 0; x < waveArea.getWidth(); ++x)
    {
        const float peak = song->outline[(size_t) ((juce::int64) x * (juce::int64) song->outline.size() / waveArea.getWidth())];
        const float h = juce::jmax (1.0f, juce::jmin (1.0f, peak) * (w.getHeight() - 4.0f));
        g.fillRect (w.getX() + (float) x, w.getCentreY() - h * 0.5f, 1.0f, h);
    }
    const auto length = (juce::int64) song->audio.getNumSamples();
    const auto at = ((engine.getPosition() + engine.referenceOffset.load()) % length + length) % length;
    g.setColour (colours::text);
    g.fillRect (w.getX() + w.getWidth() * (float) at / (float) length, w.getY(), 1.5f, w.getHeight());
}

void MasteringView::mouseDown (const juce::MouseEvent& e)
{
    if (song != nullptr && waveArea.contains (e.getPosition()))
        engine.referenceOffset.store ((juce::int64) ((double) (e.x - waveArea.getX()) / waveArea.getWidth() * song->audio.getNumSamples()) - engine.getPosition());
}
} // namespace sf
