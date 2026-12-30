#include "OfflineRenderer.h"
#include "TrackRuntime.h"

namespace sf
{
juce::Result renderMixToWav (std::vector<OfflineTrack>& tracks, Tempo tempo, float masterGain, juce::int64 length,
                             double sampleRate, int bitDepth, const juce::File& destination,
                             const std::function<bool (double)>& progress)
{
    if (length <= 0)
        return juce::Result::fail ("There is no audio to export.");

    juce::TemporaryFile temp (destination);     // the old file survives a cancelled or failed export
    std::unique_ptr<juce::OutputStream> stream = temp.getFile().createOutputStream();
    if (stream == nullptr)
        return juce::Result::fail ("Can't write to " + destination.getFullPathName());

    using Options = juce::AudioFormatWriterOptions;
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream, Options{}.withSampleRate (sampleRate).withNumChannels (2)
                                                        .withBitsPerSample (bitDepth)
                                                        .withSampleFormat (bitDepth == 32 ? Options::SampleFormat::floatingPoint
                                                                                          : Options::SampleFormat::integral));
    if (writer == nullptr)
        return juce::Result::fail ("Unsupported export format.");

    constexpr int block = AudioChunk::capacity;
    static_assert (block <= PluginSlot::maxBlock);

    struct PlayHead final : juce::AudioPlayHead
    {
        juce::Optional<PositionInfo> getPosition() const override { return info; }
        PositionInfo info;
    } playHead;
    playHead.info.setIsPlaying (true);
    playHead.info.setBpm (tempo.bpm);
    playHead.info.setTimeSignature (juce::AudioPlayHead::TimeSignature { tempo.beats, tempo.unit });

    int leadIn = 0;
    double tail = 0.0;
    for (auto& t : tracks)
        if (t.instrument != nullptr)
            tail = 2.0;                   // room for the last notes to ring out
    for (auto& t : tracks)
    {
        leadIn = juce::jmax (leadIn, t.getLatency());
        auto all = t.inserts.slots;
        if (t.instrument != nullptr)
            all.push_back (t.instrument);
        for (auto& p : all)
        {
            p->getPlugin().setNonRealtime (true);
            p->getPlugin().setPlayHead (&playHead);
            const auto seconds = p->getPlugin().getTailLengthSeconds();
            if (seconds > 0.0 && ! p->bypassed.load())
                tail = juce::jmax (tail, juce::jmin (10.0, seconds));
        }
    }
    const juce::ScopeGuard detach { [&] { for (auto& t : tracks) for (auto& p : t.inserts.slots) p->getPlugin().setPlayHead (nullptr);
                                           for (auto& t : tracks) if (t.instrument != nullptr) t.instrument->getPlugin().setPlayHead (nullptr); } };
    juce::MidiBuffer events;
    length += (juce::int64) (tail * sampleRate);

    float left[block], right[block], mixL[block], mixR[block];
    juce::Random random;
    const float lsb = bitDepth == 32 ? 0.0f : 1.0f / (float) (1 << (bitDepth - 1));

    for (juce::int64 pos = -leadIn, n64 = 0; pos < length; pos += n64)
    {
        // As in the engine: read early by each track's latency, and begin writing exactly at zero.
        const int n = (int) (n64 = juce::jmin ((juce::int64) block, (pos < 0 ? 0 : length) - pos));
        playHead.info.setTimeInSamples (juce::jmax ((juce::int64) 0, pos));
        playHead.info.setTimeInSeconds ((double) juce::jmax ((juce::int64) 0, pos) / sampleRate);
        playHead.info.setPpqPosition ((double) juce::jmax ((juce::int64) 0, pos) / tempo.samplesPerQuarter (sampleRate));
        juce::FloatVectorOperations::clear (mixL, n);
        juce::FloatVectorOperations::clear (mixR, n);

        for (auto& t : tracks)
        {
            const auto g = panGains (t.gain, t.pan, t.stereo);
            const auto from = pos + t.getLatency();
            renderClips (t.clips, from, n, left, right);
            if (t.instrument != nullptr)
            {
                events.clear();
                if (t.midi != nullptr)
                    for (auto it = std::lower_bound (t.midi->events.begin(), t.midi->events.end(), from, [] (auto& e, juce::int64 p) { return e.position < p; });
                         it != t.midi->events.end() && it->position < from + n; ++it)
                        events.addEvent (it->data, it->size, (int) (it->position - from));
                t.instrument->process (left, right, n, &events);
            }
            t.inserts.process (left, right, n);
            juce::FloatVectorOperations::multiply (left, g.left, n);
            juce::FloatVectorOperations::multiply (right, g.right, n);
            juce::FloatVectorOperations::add (mixL, left, n);
            juce::FloatVectorOperations::add (mixR, right, n);
        }

        if (pos < 0)
            continue;

        for (int i = 0; i < n; ++i)
        {
            mixL[i] *= masterGain;
            mixR[i] *= masterGain;

            if (lsb > 0.0f)
            {
                mixL[i] += lsb * (random.nextFloat() - random.nextFloat());
                mixR[i] += lsb * (random.nextFloat() - random.nextFloat());
            }
        }

        const float* data[] = { mixL, mixR };
        if (! writer->writeFromFloatArrays (data, 2, n))
            return juce::Result::fail ("Writing failed. The disk may be full.");

        if (progress != nullptr && ! progress ((double) (pos + n) / (double) length))
            return juce::Result::fail ("Export cancelled.");
    }

    writer.reset();
    return temp.overwriteTargetFileWithTemporary() ? juce::Result::ok()
                                                   : juce::Result::fail ("Can't replace " + destination.getFullPathName());
}
} // namespace sf
