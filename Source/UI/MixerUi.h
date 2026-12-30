#pragma once
#include "PluginUi.h"

namespace sf
{
/** Automation targets as the user sees them. */
namespace lanes
{
    juce::String nameOf (const SessionController&, const juce::String& trackId, const juce::String& target);
    juce::String textFor (const SessionController&, const juce::String& trackId, const juce::String& target, float value);
    /** Height on the lane, 0 at the bottom to 1 at the top, and back. */
    float toHeight (const juce::String& target, float value);
    float fromHeight (const juce::String& target, float height);
    /** What can be automated on this track. */
    juce::PopupMenu menu (SessionController&, const juce::String& trackId, const juce::String& current, std::function<void (juce::String)> chosen);
}

/** Buses this track can feed; `chosen` gets a bus id. Includes making a new one. */
void addBusItems (juce::PopupMenu&, SessionController&, const juce::String& trackId, const juce::String& ticked, std::function<void (juce::String)> chosen);

/** The + Bus menu. */
juce::PopupMenu newBusMenu (PluginUi&);

/** A track's sends: a light to switch each one on, its name, and a bar to drag for the level. In a small space it is a
    single button that opens the full list. */
class SendRack final : public juce::Component, public juce::SettableTooltipClient, private juce::ChangeListener
{
public:
    static constexpr int rowHeight = 20;
    SendRack (PluginUi&, juce::String trackId);
    ~SendRack() override { ui.session.removeChangeListener (this); }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    const TrackData* track() const { return ui.session.getTrack (id); }
    bool isCompact() const { return getHeight() < 2 * rowHeight; }
    void changeListenerCallback (juce::ChangeBroadcaster*) override { repaint(); }
    void showMenu (const SendData&);
    void addSend();
    PluginUi& ui;
    const juce::String id;
    juce::String dragging;              // automation target of the send being moved
    float startHeight = 0.0f;
};
} // namespace sf
