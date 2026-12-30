#include "PluginSlot.h"

namespace sf
{
PluginSlot::PluginSlot (std::unique_ptr<juce::AudioPluginInstance> p) : plugin (std::move (p)) {}

std::shared_ptr<PluginSlot> PluginSlot::create (std::unique_ptr<juce::AudioPluginInstance> instance, double rate, bool asInstrument, juce::String& error, bool withSidechain)
{
    using Set = juce::AudioChannelSet;

    if (instance == nullptr)
        return {};

    if (instance->getBusCount (false) == 0)
    {
        error = instance->getName() + " has no audio output.";
        return {};
    }

    if (! asInstrument && instance->getBusCount (true) == 0)
    {
        error = instance->getName() + " is an instrument, not an effect. Add it with + Instrument instead.";
        return {};
    }

    if (withSidechain && instance->getBusCount (true) < 2)
    {
        error = instance->getName() + " has no sidechain input.";
        return {};
    }

    // Prefer stereo, then a mono input (common for amps), then plain mono. Extra outputs stay off.
    bool accepted = false;
    for (const auto& side : { Set::stereo(), Set::mono() })
      for (auto [in, out] : { std::pair (Set::stereo(), Set::stereo()), std::pair (Set::mono(), Set::stereo()), std::pair (Set::mono(), Set::mono()) })
    {
        if (asInstrument)
            in = Set::disabled();

        auto layout = instance->getBusesLayout();
        for (int i = 0; i < layout.inputBuses.size(); ++i)
            layout.inputBuses.getReference (i) = i == 0 ? in : i == 1 && withSidechain ? side : Set::disabled();
        for (int i = 0; i < layout.outputBuses.size(); ++i)
            layout.outputBuses.getReference (i) = i == 0 ? out : Set::disabled();

        if (accepted || (accepted = instance->setBusesLayout (layout)))
            break;
    }

    // Some plugins refuse to switch extra buses off; accept them as they are if the main buses fit.
    if (! accepted)
    {
        const int in = instance->getMainBusNumInputChannels(), out = instance->getMainBusNumOutputChannels();
        accepted = (asInstrument || (in >= 1 && in <= 2)) && out >= 1 && out <= 2 && (! withSidechain || instance->getChannelCountOfBus (true, 1) > 0);
    }

    if (! accepted)
    {
        error = instance->getName() + " doesn't support mono or stereo tracks.";
        return {};
    }

    std::shared_ptr<PluginSlot> slot (new PluginSlot (std::move (instance)));
    slot->keyed = withSidechain;
    slot->prepare (rate);
    slot->plugin->addListener (slot.get());
    return slot;
}

PluginSlot::~PluginSlot()
{
    plugin->removeListener (this);
    plugin->releaseResources();
}

int PluginSlot::clampLatency (int frames) const noexcept
{
    return juce::jlimit (0, (int) dry[0].size() - maxBlock, frames);
}

void PluginSlot::prepare (double rate)
{
    if (preparedRate > 0.0)
        plugin->releaseResources();

    preparedRate = rate;
    plugin->setRateAndBufferSizeDetails (rate, maxBlock);
    plugin->prepareToPlay (rate, maxBlock);

    work.setSize (juce::jmax (2, plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels()), maxBlock);
    midi.ensureSize (16384);
    for (auto& d : dry)
        d.assign ((size_t) juce::nextPowerOfTwo ((int) rate + maxBlock), 0.0f);      // up to a second of latency
    for (auto& k : key)
        k.assign (maxBlock, 0.0f);
    dryWrite = 0;
    wet = bypassed.load() ? 0.0f : 1.0f;
    wetStep = (float) (1.0 / (0.01 * rate));
    latency.store (clampLatency (plugin->getLatencySamples()));
}

bool PluginSlot::refreshLatency()
{
    const int now = clampLatency (plugin->getLatencySamples());
    return latency.exchange (now) != now;
}

void PluginSlot::setParameter (int index, float value) noexcept
{
    const auto& all = plugin->getParameters();
    if (juce::isPositiveAndBelow (index, all.size()))
        if (auto* p = all.getUnchecked (index); std::abs (p->getValue() - value) > 1.0e-5f)
            p->setValue (value);
}

void PluginSlot::process (float* left, float* right, int n, const juce::MidiBuffer* events) noexcept
{
    const auto mask = dry[0].size() - 1;
    for (int i = 0; i < n; ++i)
    {
        dry[0][(dryWrite + (size_t) i) & mask] = left[i];
        dry[1][(dryWrite + (size_t) i) & mask] = right[i];
    }

    const int ins = plugin->getMainBusNumInputChannels(), outs = plugin->getMainBusNumOutputChannels();
    juce::AudioBuffer<float> view (work.getArrayOfWritePointers(), work.getNumChannels(), n);
    view.clear();

    if (ins == 0)
    {
        // an instrument: nothing to feed it
    }
    else if (ins == 1)
    {
        view.addFrom (0, 0, left, n, 0.5f);
        view.addFrom (0, 0, right, n, 0.5f);
    }
    else
    {
        view.copyFrom (0, 0, left, n);
        view.copyFrom (1, 0, right, n);
    }

    if (keyed)
    {
        const int channels = plugin->getChannelCountOfBus (true, 1);
        for (int ch = 0; ch < 2; ++ch)
        {
            if (channels > 0)
                view.addFrom (plugin->getChannelIndexInProcessBlockBuffer (true, 1, juce::jmin (ch, channels - 1)), 0, key[ch].data(), n, channels == 1 ? 0.5f : 1.0f);
            juce::FloatVectorOperations::clear (key[ch].data(), n);
        }
    }

    bool ran = false;
    {
        // Never wait for a plugin that is busy being changed on another thread.
        const juce::ScopedTryLock lock (plugin->getCallbackLock());
        if (lock.isLocked() && ! plugin->isSuspended())
        {
            midi.clear();
            if (events != nullptr)
                midi.addEvents (*events, 0, n, 0);
            plugin->processBlock (view, midi);
            ran = true;
        }
    }

    const float* wetL = view.getReadPointer (0);
    const float* wetR = view.getReadPointer (outs > 1 ? 1 : 0);

    // A misbehaving plugin must not poison the mix.
    if (ran)
    {
        float sum = 0.0f;
        for (int i = 0; i < n; ++i)
            sum += wetL[i] * 0.0f + wetR[i] * 0.0f;      // becomes NaN if anything is infinite or NaN
        ran = std::isfinite (sum);
    }

    const float target = bypassed.load (std::memory_order_relaxed) ? 0.0f : 1.0f;
    const auto delay = (size_t) latency.load (std::memory_order_relaxed);

    for (int i = 0; i < n; ++i)
    {
        wet = target > wet ? juce::jmin (target, wet + wetStep) : juce::jmax (target, wet - wetStep);
        const auto at = (dryWrite + (size_t) i - delay) & mask;
        const float l = ran ? wetL[i] : 0.0f, r = ran ? wetR[i] : 0.0f;
        left[i]  = l * wet + dry[0][at] * (1.0f - wet);
        right[i] = r * wet + dry[1][at] * (1.0f - wet);
    }

    dryWrite += (size_t) n;
}
} // namespace sf
