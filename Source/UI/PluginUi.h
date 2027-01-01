#pragma once
#include "../ProjectManager/SessionController.h"
#include "../Themes/StudioLookAndFeel.h"

namespace sf
{
/** Everything the interface does with plugins: the menu on a track, the picker, plugin windows and the scan panel. */
class PluginUi final
{
public:
    PluginUi (SessionController&, PluginHost&);
    ~PluginUi();

    void showTrackMenu (const juce::String& trackId, juce::Component& target);
    void showSlotMenu (const juce::String& trackId, int index, juce::Component& target);
    void showPicker (const juce::String& trackId, juce::Component& target);
    /** Chooses an instrument for a new track, or a different one for `trackId`. */
    void showInstrumentPicker (const juce::String& trackId, juce::Component& target);
    void openInstrument (const juce::String& trackId);
    void showScanPanel (juce::Component* centreAround);
    void openEditor (const juce::String& trackId, int index);

    /** Closes windows whose plugin has gone, and keeps the rest above the main window. Call regularly. */
    void update();

    std::function<void (const juce::Result&)> onProblem;
    /** Keys a plugin window doesn't use itself, so Space still plays and stops. */
    std::function<bool (const juce::KeyPress&)> onKey;

    SessionController& session;
    PluginHost& host;

    /** Tracks picked by their names, which are edited together. */
    std::set<juce::String> selectedTracks;

    enum class Purpose { effect, newInstrument, changeInstrument };

private:
    class Window;
    void openWindow (const std::shared_ptr<PluginSlot>&, const juce::String& trackName);
    juce::PopupMenu slotMenu (const juce::String& trackId, int index);
    std::vector<std::unique_ptr<Window>> windows;
    bool inFront = true;
};

/** The plugin slots of one track. Tall enough: one row each. Otherwise a single button with a menu. */
class InsertRack final : public juce::Component, public juce::SettableTooltipClient
{
public:
    static constexpr int rowHeight = 20;
    InsertRack (PluginUi&, juce::String trackId);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    const TrackData* track() const { return ui.session.getTrack (id); }
    bool isCompact() const { return getHeight() < 2 * rowHeight; }
    PluginUi& ui;
    const juce::String id;
};
} // namespace sf
