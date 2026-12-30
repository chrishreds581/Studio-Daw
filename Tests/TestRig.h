#pragma once
#include "../Source/ProjectManager/SessionController.h"

/** Set while a simulated callback runs, so allocations inside it are counted. */
extern thread_local bool insideCallback;
extern std::atomic<int> callbackAllocations;

using namespace sf;
using juce::int64;
using State = AudioEngine::State;

//==============================================================================
/** An audio device driven by the test, optionally wired output -> input with a real delay. */
class FakeDevice : public juce::AudioIODevice
{
public:
    explicit FakeDevice (double r = 48000.0, int ins = 2, int latencyIn = 0, int latencyOut = 0)
        : AudioIODevice ("Fake", "Fake"), rate (r), inputs (ins), inLatency (latencyIn), outLatency (latencyOut) {}

    juce::StringArray getOutputChannelNames() override      { return { "L", "R" }; }
    juce::StringArray getInputChannelNames() override       { juce::StringArray s; for (int i = 0; i < inputs; ++i) s.add ("In " + juce::String (i + 1)); return s; }
    juce::Array<double> getAvailableSampleRates() override  { return { 44100.0, 48000.0, 96000.0, 192000.0 }; }
    juce::Array<int> getAvailableBufferSizes() override     { return { 64, 128, 256, 512, 1024 }; }
    int getDefaultBufferSize() override                     { return 256; }
    juce::String open (const juce::BigInteger&, const juce::BigInteger&, double r, int) override { if (r > 0) rate = r; opened = true; return {}; }
    void close() override                                   { stop(); opened = false; }
    bool isOpen() override                                  { return opened; }
    void start (juce::AudioIODeviceCallback* c) override    { callback = c; if (c != nullptr) c->audioDeviceAboutToStart (this); }
    void stop() override                                    { if (auto* c = std::exchange (callback, nullptr)) c->audioDeviceStopped(); }
    bool isPlaying() override                               { return callback != nullptr; }
    juce::String getLastError() override                    { return {}; }
    int getCurrentBufferSizeSamples() override              { return 256; }
    double getCurrentSampleRate() override                  { return rate; }
    int getCurrentBitDepth() override                       { return 32; }
    juce::BigInteger getActiveOutputChannels() const override { juce::BigInteger b; b.setRange (0, 2, true); return b; }
    juce::BigInteger getActiveInputChannels() const override  { juce::BigInteger b = activeInputs; if (b.isZero()) b.setRange (0, inputs, true); return b; }
    int getOutputLatencyInSamples() override                { return outLatency; }
    int getInputLatencyInSamples() override                 { return inLatency; }

    /** Runs one callback. */
    void process (const juce::AudioBuffer<float>& in, juce::AudioBuffer<float>& out)
    {
        const juce::ScopedValueSetter<bool> guard (insideCallback, std::exchange (warmedUp, true) || ! allowWarmUp);
        callback->audioDeviceIOCallbackWithContext (in.getArrayOfReadPointers(), in.getNumChannels(),
                                                    out.getArrayOfWritePointers(), out.getNumChannels(), out.getNumSamples(), {});
    }

    juce::BigInteger activeInputs;

protected:
    /** juce::AudioDeviceManager sizes a mix buffer in the first callback after a device opens, before our
        engine can be playing. Devices opened through the manager exclude that one block from the check. */
    bool allowWarmUp = false, warmedUp = false;
    double rate;
    const int inputs, inLatency, outLatency;
    bool opened = false;
    juce::AudioIODeviceCallback* callback = nullptr;
};

/** A repeatable test signal: every sample is different, so any slip or drop is visible. */
inline float signalAt (int64 n, int channel = 0)
{
    const auto x = (juce::uint32) (n + 1) * 2654435761u + (juce::uint32) channel * 40503u;
    return ((float) (x >> 8) / 16777216.0f - 0.5f) * 1.6f;
}

/** Engine + session + device, pumped as fast as the disk thread allows. */
struct Rig
{
    explicit Rig (double rate = 48000.0, int inputs = 2, int latIn = 0, int latOut = 0, PluginHost* host = nullptr)
        : folder (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("sf-" + juce::Uuid().toString())),
          device (rate, inputs, latIn, latOut), session (engine, host)
    {
        engine.helperThreads = 3;               // so that every test also exercises sharing work between cores
        engine.sharingThreshold = 0.0f;
        device.open ({}, {}, rate, 256);
        device.start (&engine);
        session.createNew (folder.getChildFile ("Test.sforge"));
    }

    ~Rig()
    {
        device.stop();
        session.poll();
        folder.deleteRecursively();
    }

    /** Runs one block. Input is generated from the device clock; output is appended to `captured`. */
    void block (int n)
    {
        while (! engine.isDiskAhead (n))
            juce::Thread::sleep (1);

        juce::AudioBuffer<float> in (device.getActiveInputChannels().countNumberOfSetBits(), n), out (2, n);
        for (int ch = 0; ch < in.getNumChannels(); ++ch)
            for (int i = 0; i < n; ++i)
                in.setSample (ch, i, inputFor (ch, clock + i));

        const auto before = engine.getPosition();
        device.process (in, out);

        if (rollClock < 0 && engine.getPosition() > before && engine.getState() == State::playing)
            rollClock = clock;                 // device time at which the transport started
        clock += n;

        for (int ch = 0; ch < 2; ++ch)
            captured[ch].insert (captured[ch].end(), out.getReadPointer (ch), out.getReadPointer (ch) + n);
    }

    void waitUntilPlaying (int n = 256)
    {
        rollClock = -1;
        for (int i = 0; i < 20000 && rollClock < 0; ++i)
        {
            block (n);
            juce::Thread::sleep (rollClock < 0 ? 1 : 0);
        }
        jassert (rollClock >= 0);
    }

    void stopAndSettle (int n = 256)
    {
        session.stop();
        for (int i = 0; i < 5000 && (engine.getState() != State::stopped || session.isRecording()); ++i)
        {
            block (n);
            session.poll();
            if (engine.getState() == State::stopped)
                juce::Thread::sleep (1);
        }
    }

    juce::AudioBuffer<float> readFile (const juce::String& name)
    {
        juce::AudioFormatManager f;
        f.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (f.createReaderFor (session.getAudioFolder().getChildFile (name)));
        if (r == nullptr) return {};
        juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
        r->read (&b, 0, b.getNumSamples(), 0, true, true);
        return b;
    }

    /** Puts a known file on a new track. */
    juce::String addTrackWithSignal (int length, int channel = 0, int64 start = 0)
    {
        const auto id = session.addTrack();
        const auto name = "signal" + juce::String (channel) + ".wav";
        juce::String error;
        auto take = RecordingTake::create (session.getAudioFolder().getChildFile (name), engine.getSampleRate(), 1, 32, error);
        std::vector<float> data ((size_t) length);
        for (int i = 0; i < length; ++i) data[(size_t) i] = signalAt (i, channel);
        for (int i = 0; i < length; i += 1024)
        {
            take->push (i, data.data() + i, data.data() + i, juce::jmin (1024, length - i));
            take->drain();
        }
        take->finish();
        take->drain();

        // Go through the document format, as a real session would.
        auto d = session.getData();
        d.sampleRate = engine.getSampleRate();
        d.tracks.back().clips.push_back ({ name, start, 0, length });
        d.save (session.getFile());
        session.open (session.getFile());
        return id;
    }

    juce::File folder;
    AudioEngine engine;
    FakeDevice device;
    SessionController session;
    std::function<float (int, int64)> inputFor = [] (int ch, int64 n) { return signalAt (n, ch); };
    int64 clock = 0, rollClock = -1;
    std::vector<float> captured[2];
};

