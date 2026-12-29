#pragma once
#include "AudioEngine.h"
#include <juce_audio_utils/juce_audio_utils.h>

namespace sf
{
/** Owns the audio device, remembers the user's choice, and recovers when it disappears.

    If the chosen device stops delivering callbacks, the engine finishes any take in
    progress, falls back to a working default device, and returns to the chosen device
    when it comes back and the transport is stopped.
*/
class DeviceController final : public juce::ChangeBroadcaster,
                               private juce::ChangeListener,
                               private juce::Timer
{
public:
    enum class Status { noDevice, running, fallback, recovering };

    explicit DeviceController (AudioEngine&);
    ~DeviceController() override;

    /** Opens the saved device, or the system default. Returns an error message or an empty string. */
    juce::String open (const juce::XmlElement* savedState);
    std::unique_ptr<juce::XmlElement> createState() const { return manager.createStateXml(); }

    /** Switches the device to `rate` if it supports it. */
    bool ensureSampleRate (double rate);

    Status getStatus() const noexcept { return status; }
    juce::String getDescription() const;
    juce::AudioDeviceManager& getManager() noexcept { return manager; }

    /** Health check; runs on a timer, and directly from tests. */
    void poll();

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override { poll(); }
    void rememberPreferred();
    bool isPreferredPresent() const;
    bool openPreferred();
    void setStatus (Status);

    AudioEngine& engine;
    juce::AudioDeviceManager manager;
    juce::AudioDeviceManager::AudioDeviceSetup preferred;
    juce::String preferredType;
    Status status = Status::noDevice;
    juce::uint64 lastCallbackCount = 0;
    int stalledPolls = 0, pollsSinceScan = 0;
    bool busy = false;

    JUCE_DECLARE_NON_COPYABLE (DeviceController)
};
} // namespace sf
