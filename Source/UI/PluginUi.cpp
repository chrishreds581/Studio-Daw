#include "PluginUi.h"

namespace sf
{
//==============================================================================
class PluginUi::Window final : public juce::DocumentWindow
{
public:
    Window (PluginUi& u, std::shared_ptr<PluginSlot> s, const juce::String& title)
        : DocumentWindow (title, colours::panel, closeButton), slot (std::move (s)), ui (u)
    {
        auto& plugin = slot->getPlugin();
        juce::AudioProcessorEditor* editor = plugin.hasEditor() ? plugin.createEditorAndMakeActive() : nullptr;
        if (editor == nullptr)
            editor = new juce::GenericAudioProcessorEditor (plugin);     // plain sliders for plugins without a window

        setUsingNativeTitleBar (true);
        setContentOwned (editor, true);
        setResizable (editor->isResizable(), false);
        centreWithSize (getWidth(), getHeight());
        setAlwaysOnTop (true);
        setVisible (true);
    }

    ~Window() override { clearContentComponent(); }      // the editor must go before the plugin

    void closeButtonPressed() override
    {
        closed = true;
        setVisible (false);
    }
    bool keyPressed (const juce::KeyPress& k) override { return ui.onKey != nullptr && ui.onKey (k); }

    const std::shared_ptr<PluginSlot> slot;
    bool closed = false;

private:
    PluginUi& ui;
};

//==============================================================================
/** Search box, category filter and list; choosing a plugin adds it to the track. */
class PluginPicker final : public juce::Component, private juce::ListBoxModel, private juce::ChangeListener, private juce::Timer
{
public:
    PluginPicker (PluginUi& u, juce::String trackId, PluginUi::Purpose p) : ui (u), id (std::move (trackId)), purpose (p)
    {
        search.setTextToShowWhenEmpty ("Search plugins", colours::dimText);
        search.onTextChange = [this] { filter(); };
        search.onReturnKey = [this] { choose (juce::jmax (0, list.getSelectedRow())); };
        category.onChange = [this] { filter(); };
        manage.setButtonText ("Manage...");
        manage.onClick = [this] { ui.showScanPanel (nullptr); };
        list.setModel (this);
        list.setRowHeight (24);
        look::follow (list, juce::ListBox::backgroundColourId, [] { return colours::field; });
        status.setFont (juce::FontOptions (12.0f));
        look::follow (status, juce::Label::textColourId, [] { return colours::dimText; });

        for (juce::Component* c : std::initializer_list<juce::Component*> { &search, &category, &manage, &list, &status })
            addAndMakeVisible (c);

        ui.host.addChangeListener (this);
        setSize (400, 460);
        reload();
        startTimer (300);
    }

    ~PluginPicker() override { ui.host.removeChangeListener (this); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8);
        auto top = r.removeFromTop (26);
        category.setBounds (top.removeFromRight (130));
        top.removeFromRight (6);
        search.setBounds (top);
        r.removeFromTop (6);
        auto bottom = r.removeFromBottom (26);
        manage.setBounds (bottom.removeFromRight (84));
        status.setBounds (bottom);
        r.removeFromBottom (6);
        list.setBounds (r);
    }

    void parentHierarchyChanged() override { if (isShowing()) search.grabKeyboardFocus(); }

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override { reload(); }
    void timerCallback() override
    {
        status.setText (ui.host.isScanning() ? "Looking for plugins... " + juce::String (juce::roundToInt (ui.host.getScanProgress() * 100.0f)) + "%"
                        : all.empty()        ? juce::String ("No effects found yet. Try Manage.")
                                             : juce::String (all.size()) + (purpose == PluginUi::Purpose::effect ? " effects" : " instruments"),
                        juce::dontSendNotification);
    }

    void reload()
    {
        all = purpose == PluginUi::Purpose::effect ? ui.host.getEffects() : ui.host.getInstruments();
        juce::StringArray categories;
        for (auto& d : all)
            for (auto& c : juce::StringArray::fromTokens (d.category, "|", {}))
                if (c.isNotEmpty() && c != "Fx" && c != "Instrument")
                    categories.addIfNotAlreadyThere (c);
        categories.sort (true);

        const auto current = category.getText();
        category.clear (juce::dontSendNotification);
        category.addItem ("All", 1);
        category.addItem ("Favourites", 2);
        category.addItemList (categories, 10);
        category.setText (current.isEmpty() ? "All" : current, juce::dontSendNotification);
        if (category.getSelectedId() == 0)
            category.setSelectedId (1, juce::dontSendNotification);
        filter();
        timerCallback();
    }

    void filter()
    {
        const auto words = juce::StringArray::fromTokens (search.getText(), true);
        const int which = category.getSelectedId();
        shown.clear();
        for (auto& d : all)
        {
            const auto text = d.name + " " + d.manufacturerName;
            bool ok = which == 2 ? ui.host.isFavourite (d) : which < 10 || juce::StringArray::fromTokens (d.category, "|", {}).contains (category.getText());
            for (auto& w : words)
                ok = ok && text.containsIgnoreCase (w);
            if (ok)
                shown.push_back (d);
        }
        std::stable_partition (shown.begin(), shown.end(), [this] (auto& d) { return ui.host.isFavourite (d); });
        list.updateContent();
        list.repaint();
    }

    int getNumRows() override { return (int) shown.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, (int) shown.size()))
            return;
        const auto& d = shown[(size_t) row];
        if (selected) g.fillAll (colours::accent.withAlpha (0.35f));

        juce::Path star;
        star.addStar ({ 13.0f, (float) h * 0.5f }, 5, 3.0f, 6.5f);
        g.setColour (ui.host.isFavourite (d) ? colours::solo : colours::control);
        g.fillPath (star);
        g.setColour (colours::text);
        g.setFont (juce::FontOptions (14.0f));
        g.drawText (d.name, 28, 0, w - 160, h, juce::Justification::centredLeft);
        g.setColour (colours::dimText);
        g.setFont (juce::FontOptions (12.0f));
        g.drawText (d.manufacturerName, w - 128, 0, 120, h, juce::Justification::centredRight);
    }

    void listBoxItemClicked (int row, const juce::MouseEvent& e) override
    {
        if (e.x >= 26)
            choose (row);
        else if (juce::isPositiveAndBelow (row, (int) shown.size()))
            ui.host.setFavourite (shown[(size_t) row], ! ui.host.isFavourite (shown[(size_t) row]));
    }
    void returnKeyPressed (int row) override { choose (row); }

    void choose (int row)
    {
        if (! juce::isPositiveAndBelow (row, (int) shown.size()))
            return;

        // Close first: loading can take a moment, and opens a window of its own.
        juce::MessageManager::callAsync ([&u = ui, track = id, d = shown[(size_t) row], what = purpose]
        {
            if (what != PluginUi::Purpose::effect)
            {
                auto target = track;
                const auto done = what == PluginUi::Purpose::newInstrument ? u.session.addInstrumentTrack (d, target) : u.session.setInstrument (target, d);
                if (done.failed()) juce::NullCheckedInvocation::invoke (u.onProblem, done);
                else               u.openInstrument (target);
                return;
            }

            const auto r = u.session.addPlugin (track, d);
            if (r.failed())
                juce::NullCheckedInvocation::invoke (u.onProblem, r);
            else if (auto* t = u.session.getTrack (track))
                u.openEditor (track, (int) t->inserts.size() - 1);
        });
        if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
            box->dismiss();
    }

    PluginUi& ui;
    const juce::String id;
    const PluginUi::Purpose purpose;
    juce::TextEditor search;
    juce::ComboBox category;
    juce::TextButton manage;
    juce::ListBox list;
    juce::Label status;
    std::vector<juce::PluginDescription> all, shown;
};

//==============================================================================
/** Scanning, extra folders, and the plugins that failed. */
class ScanPanel final : public juce::Component, private juce::Timer
{
public:
    explicit ScanPanel (PluginHost& h) : host (h)
    {
        scanNew.setButtonText ("Find New Plugins");
        scanAll.setButtonText ("Rescan Everything");
        retry.setButtonText ("Retry Failed");
        folder.setButtonText ("Add Folder...");
        scanNew.onClick = [this] { host.isScanning() ? host.stopScan() : host.startScan (false); };
        scanAll.onClick = [this] { host.startScan (true); };
        retry.onClick   = [this] { host.retryFailed(); };
        folder.onClick  = [this]
        {
            chooser = std::make_unique<juce::FileChooser> ("Choose a folder that contains VST3 plugins");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const auto& c)
            {
                if (c.getResult() == juce::File())
                    return;
                auto extra = host.getExtraFolders();
                extra.addIfNotAlreadyThere (c.getResult().getFullPathName());
                host.setExtraFolders (extra);
                host.startScan (false);
            });
        };
        details.setMultiLine (true);
        details.setReadOnly (true);
        look::follow (details, juce::TextEditor::backgroundColourId, [] { return colours::field; });

        for (juce::Component* c : std::initializer_list<juce::Component*> { &status, &bar, &scanNew, &scanAll, &retry, &folder, &details })
            addAndMakeVisible (c);
        setSize (620, 400);
        timerCallback();
        startTimer (250);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        status.setBounds (r.removeFromTop (24));
        bar.setBounds (r.removeFromTop (18));
        r.removeFromTop (10);
        auto buttons = r.removeFromTop (28);
        for (auto* b : { &scanNew, &scanAll, &retry, &folder })
        {
            b->setBounds (buttons.removeFromLeft (140));
            buttons.removeFromLeft (8);
        }
        r.removeFromTop (10);
        details.setBounds (r);
    }

private:
    void timerCallback() override
    {
        const bool busy = host.isScanning();
        progress = busy ? (double) host.getScanProgress() : 0.0;
        bar.setVisible (busy);
        status.setText (busy ? "Checking " + host.getScanningName() : juce::String (host.getEffects().size()) + " effects and "
                                 + juce::String (host.getInstruments().size()) + " instruments ready, including the built-in ones.", juce::dontSendNotification);
        scanNew.setButtonText (busy ? "Stop" : "Find New Plugins");
        const auto failed = host.getFailed();
        scanAll.setEnabled (! busy);
        folder.setEnabled (! busy);
        retry.setEnabled (! busy && ! failed.isEmpty());

        juce::String text = "Folders searched:\n";
        const auto folders = host.getFolders();
        for (int i = 0; i < folders.getNumPaths(); ++i)
            text << "  " << folders[i].getFullPathName() << "\n";
       #if JUCE_MAC
        text << "  Plus the Audio Units installed on this Mac.\n";
       #endif
        if (! failed.isEmpty())
            text << "\nSwitched off because they crashed, froze or couldn't be opened:\n  " << failed.joinIntoString ("\n  ") << "\n";
        if (text != shown)
            details.setText (shown = text, false);
    }

    PluginHost& host;
    juce::Label status;
    double progress = 0.0;
    juce::ProgressBar bar { progress };
    juce::TextButton scanNew, scanAll, retry, folder;
    juce::TextEditor details;
    juce::String shown;
    std::unique_ptr<juce::FileChooser> chooser;
};

//==============================================================================
PluginUi::PluginUi (SessionController& s, PluginHost& h) : session (s), host (h) {}
PluginUi::~PluginUi() = default;

void PluginUi::openEditor (const juce::String& trackId, int index)
{
    if (const auto* t = session.getTrack (trackId))
        openWindow (session.getSlot (trackId, index), t->name);
}

void PluginUi::openInstrument (const juce::String& trackId)
{
    if (const auto* t = session.getTrack (trackId))
        openWindow (session.getInstrument (trackId), t->name);
}

void PluginUi::openWindow (const std::shared_ptr<PluginSlot>& slot, const juce::String& trackName)
{
    if (slot == nullptr)
        return juce::NullCheckedInvocation::invoke (onProblem, juce::Result::fail ("This plugin isn't available on this computer. Its settings are kept in the session."));

    for (auto& w : windows)
        if (w->slot == slot && ! w->closed)
            return w->toFront (true);

    windows.push_back (std::make_unique<Window> (*this, slot, trackName + ": " + slot->getPlugin().getName()));
}

void PluginUi::update()
{
    const auto stillUsed = [this] (const std::shared_ptr<PluginSlot>& slot)
    {
        const auto on = [&] (const TrackData& t)
        {
            if (session.getInstrument (t.id) == slot)
                return true;
            for (int i = 0; i < (int) t.inserts.size(); ++i)
                if (session.getSlot (t.id, i) == slot)
                    return true;
            return false;
        };
        const auto& d = session.getData();
        return on (d.master) || std::any_of (d.tracks.begin(), d.tracks.end(), on);
    };

    windows.erase (std::remove_if (windows.begin(), windows.end(), [&] (auto& w) { return w->closed || ! stillUsed (w->slot); }), windows.end());

    // Float above our own window, but not above other applications.
    if (const bool front = juce::Process::isForegroundProcess(); std::exchange (inFront, front) != front)
        for (auto& w : windows)
            w->setAlwaysOnTop (front);
}

juce::PopupMenu PluginUi::slotMenu (const juce::String& id, int i)
{
    juce::PopupMenu m;
    const auto* t = session.getTrack (id);
    if (t == nullptr || ! juce::isPositiveAndBelow (i, (int) t->inserts.size()))
        return m;

    const bool free = ! session.isRecording(), off = t->inserts[(size_t) i].bypassed;
    m.addItem ("Open", [this, id, i] { openEditor (id, i); });
    m.addItem ("Bypass", true, off, [this, id, i, off] { session.setPluginBypassed (id, i, ! off); });
    if (const auto slot = session.getSlot (id, i); slot != nullptr && slot->canSidechain())
    {
        const auto& now = t->inserts[(size_t) i].sidechain;
        const auto pick = [this, id, i] (const juce::String& from) { return [this, id, i, from] { onProblem (session.setSidechain (id, i, from)); }; };
        juce::PopupMenu from;
        from.addItem ("This track", true, now.isEmpty(), pick ({}));
        from.addSeparator();
        for (auto& other : session.getData().tracks)
            if (other.id == now || mix::canSidechain (session.getData(), other.id, id))
                from.addItem (other.name, true, other.id == now, pick (other.id));
        m.addSubMenu ("Sidechain: listen to", from, free, nullptr, now.isNotEmpty());
    }
    m.addSeparator();
    m.addItem ("Move up", free && i > 0, false, [this, id, i] { session.movePlugin (id, i, i - 1); });
    m.addItem ("Move down", free && i + 1 < (int) t->inserts.size(), false, [this, id, i] { session.movePlugin (id, i, i + 1); });
    m.addItem ("Remove", free, false, [this, id, i] { session.removePlugin (id, i); });
    return m;
}

void PluginUi::showSlotMenu (const juce::String& id, int index, juce::Component& target)
{
    slotMenu (id, index).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target).withMousePosition());
}

void PluginUi::showTrackMenu (const juce::String& id, juce::Component& target)
{
    const auto* t = session.getTrack (id);
    if (t == nullptr)
        return;

    if (t->inserts.empty())
        return showPicker (id, target);

    juce::PopupMenu m;
    m.addSectionHeader ("Plugins on " + t->name);
    for (int i = 0; i < (int) t->inserts.size(); ++i)
    {
        const auto& insert = t->inserts[(size_t) i];
        m.addSubMenu (juce::String (i + 1) + ". " + insert.name + (insert.bypassed ? " (bypassed)" : ""), slotMenu (id, i), true, nullptr, false,
                      0);
    }
    m.addSeparator();
    m.addItem ("Add plugin...", ! session.isRecording(), false,
               [this, id, safe = juce::Component::SafePointer<juce::Component> (&target)] { if (safe != nullptr) showPicker (id, *safe); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target));
}

void PluginUi::showPicker (const juce::String& id, juce::Component& target)
{
    if (session.isRecording())
        return juce::NullCheckedInvocation::invoke (onProblem, juce::Result::fail ("Stop recording before adding a plugin."));
    juce::CallOutBox::launchAsynchronously (std::make_unique<PluginPicker> (*this, id, Purpose::effect), target.getScreenBounds(), nullptr);
}

void PluginUi::showInstrumentPicker (const juce::String& id, juce::Component& target)
{
    if (session.isRecording())
        return juce::NullCheckedInvocation::invoke (onProblem, juce::Result::fail ("Stop recording before adding an instrument."));
    juce::CallOutBox::launchAsynchronously (std::make_unique<PluginPicker> (*this, id, id.isEmpty() ? Purpose::newInstrument : Purpose::changeInstrument),
                                            target.getScreenBounds(), nullptr);
}

void PluginUi::showScanPanel (juce::Component* centreAround)
{
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new ScanPanel (host));
    o.dialogTitle = "Plugins";
    o.dialogBackgroundColour = colours::panel;
    o.componentToCentreAround = centreAround;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

//==============================================================================
InsertRack::InsertRack (PluginUi& u, juce::String trackId) : ui (u), id (std::move (trackId))
{
    setTooltip ("Plugins. Click one to open it, its light to bypass it, or right-click for more.");
}

void InsertRack::paint (juce::Graphics& g)
{
    const auto* t = track();
    if (t == nullptr)
        return;

    const auto drawRow = [&] (juce::Rectangle<int> r, const juce::String& text, juce::Colour textColour, int light)
    {
        r = r.reduced (0, 1);
        g.setColour (light >= 0 ? colours::control : colours::field);
        g.fillRoundedRectangle (r.toFloat(), 3.0f);
        if (light >= 0)
        {
            g.setColour (light > 0 ? colours::accent : colours::field);
            g.fillEllipse (r.removeFromLeft (16).toFloat().withSizeKeepingCentre (7.0f, 7.0f));
        }
        g.setColour (textColour);
        g.setFont (juce::FontOptions (11.0f));
        g.drawFittedText (text, r.reduced (3, 0), light >= 0 ? juce::Justification::centredLeft : juce::Justification::centred, 1, 0.8f);
    };

    const int count = (int) t->inserts.size();

    if (isCompact())
    {
        if (getWidth() < 60)
            drawRow (getLocalBounds(), count == 0 ? juce::String ("FX") : "FX " + juce::String (count), count == 0 ? colours::dimText : colours::text, -1);
        else if (count == 0)
            drawRow (getLocalBounds(), "+ Plugin", colours::dimText, -1);
        else
            drawRow (getLocalBounds(), t->inserts[0].name + (count > 1 ? " +" + juce::String (count - 1) : ""), colours::text, t->inserts[0].bypassed ? 0 : 1);
        return;
    }

    const int visible = getHeight() / rowHeight;
    for (int i = 0; i < juce::jmin (count, visible); ++i)
    {
        const auto& insert = t->inserts[(size_t) i];
        const bool missing = ui.session.getSlot (id, i) == nullptr;
        drawRow ({ 0, i * rowHeight, getWidth(), rowHeight }, insert.sidechain.isNotEmpty() ? "SC: " + insert.name : insert.name, missing ? colours::record : insert.bypassed ? colours::dimText : colours::text,
                 missing || insert.bypassed ? 0 : 1);
    }
    if (count < visible)
        drawRow ({ 0, count * rowHeight, getWidth(), rowHeight }, "+ Plugin", colours::dimText, -1);
}

void InsertRack::mouseDown (const juce::MouseEvent& e)
{
    const auto* t = track();
    if (t == nullptr)
        return;

    if (isCompact())
        return ui.showTrackMenu (id, *this);

    const int row = e.y / rowHeight;
    if (row == (int) t->inserts.size() && (row + 1) * rowHeight <= getHeight())
        ui.showPicker (id, *this);
    else if (row >= (int) t->inserts.size())
        return;
    else if (e.mods.isPopupMenu())
        ui.showSlotMenu (id, row, *this);
    else if (e.x < 16)
        ui.session.setPluginBypassed (id, row, ! t->inserts[(size_t) row].bypassed);
    else
        ui.openEditor (id, row);
}
} // namespace sf
