#include "DeviceController.h"

namespace sf
{
static constexpr int maxChannels = 64;

DeviceController::DeviceController (AudioEngine& e) : engine (e)
{
    manager.addAudioCallback (&engine);
    manager.addChangeListener (this);
    startTimer (500);
}

DeviceController::~DeviceController()
{
    stopTimer();
    manager.removeChangeListener (this);
    manager.removeAudioCallback (&engine);
    manager.closeAudioDevice();
}

juce::String DeviceController::open (const juce::XmlElement* savedState)
{
    const juce::ScopedValueSetter<bool> guard (busy, true);
    const auto error = manager.initialise (maxChannels, 2, savedState, true);
    rememberPreferred();
    setStatus (manager.getCurrentAudioDevice() != nullptr ? Status::running : Status::noDevice);
    return error;
}

void DeviceController::rememberPreferred()
{
    if (manager.getCurrentAudioDevice() == nullptr)
        return;

    preferred = manager.getAudioDeviceSetup();
    preferredType = manager.getCurrentAudioDeviceType();
}

bool DeviceController::ensureSampleRate (double rate)
{
    auto* device = manager.getCurrentAudioDevice();
    if (device == nullptr)
        return false;

    if (juce::approximatelyEqual (device->getCurrentSampleRate(), rate))
        return true;

    if (! device->getAvailableSampleRates().contains (rate))
        return false;

    const juce::ScopedValueSetter<bool> guard (busy, true);
    auto setup = manager.getAudioDeviceSetup();
    setup.sampleRate = rate;
    manager.setAudioDeviceSetup (setup, true);

    if (status == Status::running)
        rememberPreferred();

    device = manager.getCurrentAudioDevice();
    return device != nullptr && juce::approximatelyEqual (device->getCurrentSampleRate(), rate);
}

juce::String DeviceController::getDescription() const
{
    if (auto* d = manager.getCurrentAudioDevice())
    {
        const auto rate = d->getCurrentSampleRate();
        const auto latency = d->getInputLatencyInSamples() + d->getOutputLatencyInSamples();
        return d->getName() + "  |  " + juce::String (rate / 1000.0, 1) + " kHz  |  "
             + juce::String (d->getCurrentBufferSizeSamples()) + " samples  |  "
             + juce::String (1000.0 * latency / juce::jmax (1.0, rate), 1) + " ms round trip";
    }

    return "No audio device";
}

bool DeviceController::isPreferredPresent() const
{
    for (auto* type : const_cast<juce::AudioDeviceManager&> (manager).getAvailableDeviceTypes())
    {
        if (type->getTypeName() != preferredType)
            continue;

        const auto has = [type] (const juce::String& name, bool input)
        {
            return name.isEmpty() || type->getDeviceNames (input).contains (name);
        };

        return (preferred.inputDeviceName.isNotEmpty() || preferred.outputDeviceName.isNotEmpty())
               && has (preferred.inputDeviceName, true) && has (preferred.outputDeviceName, false);
    }

    return false;
}

bool DeviceController::openPreferred()
{
    if (manager.getCurrentAudioDeviceType() != preferredType)
        manager.setCurrentAudioDeviceType (preferredType, true);

    return manager.setAudioDeviceSetup (preferred, true).isEmpty()
           && manager.getCurrentAudioDevice() != nullptr;
}

void DeviceController::poll()
{
    if (busy)
        return;

    const juce::ScopedValueSetter<bool> guard (busy, true);

    auto* device = manager.getCurrentAudioDevice();
    const auto count = engine.getCallbackCount();
    const bool advancing = count != lastCallbackCount;
    lastCallbackCount = count;

    stalledPolls = device != nullptr && device->isPlaying() && advancing ? 0 : stalledPolls + 1;
    ++pollsSinceScan;

    const auto rescan = [this]
    {
        pollsSinceScan = 0;
        for (auto* type : manager.getAvailableDeviceTypes())
            type->scanForDevices();
    };

    if (stalledPolls == 0)
    {
        if (status == Status::fallback)
        {
            // Rescanning can interrupt some drivers, so only do it while nothing is playing.
            if (pollsSinceScan >= 4 && engine.getState() == AudioEngine::State::stopped)
            {
                rescan();
                if (isPreferredPresent() && openPreferred())
                    setStatus (Status::running);
            }
        }
        else
        {
            setStatus (Status::running);
        }
        return;
    }

    if (stalledPolls < 3)
        return;                     // tolerate a brief hiccup, e.g. a buffer-size change

    if (status != Status::noDevice)
        setStatus (Status::recovering);

    if (pollsSinceScan < 4 && stalledPolls > 3)
        return;                     // retry every two seconds, not every poll

    manager.closeAudioDevice();     // also makes the engine close any take in progress
    rescan();

    if (isPreferredPresent() && openPreferred())
    {
        setStatus (Status::running);
    }
    else
    {
        manager.initialiseWithDefaultDevices (maxChannels, 2);
        setStatus (manager.getCurrentAudioDevice() != nullptr ? Status::fallback : Status::noDevice);
    }

    stalledPolls = manager.getCurrentAudioDevice() != nullptr ? 0 : 3;
}

void DeviceController::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // JUCE itself may already have moved to another device after an unplug. That is a fallback,
    // not the user's choice, so only adopt the new setup if the preferred device still exists.
    if (! busy && manager.getCurrentAudioDevice() != nullptr)
    {
        if (preferredType.isEmpty() || isPreferredPresent())
        {
            rememberPreferred();
            setStatus (Status::running);
        }
        else
        {
            setStatus (Status::fallback);
        }
    }

    sendChangeMessage();
}

void DeviceController::setStatus (Status s)
{
    if (std::exchange (status, s) != s)
        sendChangeMessage();
}
} // namespace sf
