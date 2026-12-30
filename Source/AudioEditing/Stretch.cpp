#include "Stretch.h"
#include "AudioImport.h"
#include "ClipEditing.h"
#include <signalsmith-stretch/signalsmith-stretch.h>

namespace sf
{
using juce::int64;

/** The closest fraction with a denominator of at most 1000: within a few thousandths of a cent of any interval. */
static std::pair<int, int> asFraction (double x)
{
    int bestTop = juce::roundToInt (x), bestBottom = 1;
    for (int bottom = 2; bottom <= 1000; ++bottom)
        if (const int top = juce::roundToInt (x * bottom); std::abs ((double) top / bottom - x) < std::abs ((double) bestTop / bestBottom - x) - 1.0e-12)
        {
            bestTop = top;
            bestBottom = bottom;
        }
    return { juce::jmax (1, bestTop), bestBottom };
}

juce::Result stretchFile (const juce::File& source, const juce::File& dest, double stretch, double semitones, const std::function<bool (double)>& progress)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (source));
    if (reader == nullptr || reader->lengthInSamples <= 0)
        return juce::Result::fail ("Can't read " + source.getFileName());

    // Written under another name until complete, so that an interrupted job can't be mistaken for a finished one.
    juce::TemporaryFile temp (dest);
    const int channels = juce::jlimit (1, 2, (int) reader->numChannels);
    {
        std::unique_ptr<juce::OutputStream> stream = temp.getFile().createOutputStream();
        if (stream == nullptr)
            return juce::Result::fail ("Can't write to " + dest.getParentDirectory().getFullPathName());
        using Options = juce::AudioFormatWriterOptions;
        auto writer = juce::WavAudioFormat().createWriterFor (stream, Options{}.withSampleRate (reader->sampleRate).withNumChannels (channels)
                                                                          .withBitsPerSample (32).withSampleFormat (Options::SampleFormat::floatingPoint));
        if (writer == nullptr)
            return juce::Result::fail ("Can't write to " + dest.getParentDirectory().getFullPathName());

        // The library's own pitch shifting puts low notes up to 17 cents out, which matters on a bass. Its stretching is
        // exact, so pitch is changed by stretching further and then playing the result faster or slower.
        const auto [top, bottom] = asFraction (std::pow (2.0, semitones / 12.0));
        const Resampler resampler (top, bottom);
        const bool shifts = top != bottom;
        const double inner = stretch * top / bottom;

        signalsmith::stretch::SignalsmithStretch<float> engine;
        engine.presetDefault (channels, (float) reader->sampleRate);
        const auto total = juce::jmax ((int64) 1, (int64) std::llround ((double) reader->lengthInSamples * stretch));
        const int ahead = engine.inputLatency(), behind = engine.outputLatency();
        constexpr int block = 2048;
        juce::AudioBuffer<float> in (channels, juce::jmax (ahead, (int) (block / inner) + 8)), out (channels, block);
        int64 taken = 0, made = -behind;                          // counted from the start of the recording, before and after
        // Outside the recording there is only silence.
        const auto take = [&] (int count)
        {
            in.clear();
            const int n = (int) juce::jlimit ((int64) 0, (int64) count, reader->lengthInSamples - taken);
            if (n > 0)
                reader->read (&in, 0, n, taken, true, channels > 1);
            taken += count;
        };
        take (ahead);
        engine.seek (in.getArrayOfReadPointers(), ahead, 1.0 / inner);

        std::vector<float> stretched[2];                          // from `held` onwards
        int64 held = -4096;
        for (auto& s : stretched) s.assign (4096, 0.0f);
        const auto stretchTo = [&] (int64 end)
        {
            while (made < end)
            {
                const int need = (int) (std::llround ((double) (made + behind + block) / inner) + ahead - taken);
                take (need);
                engine.process (in.getArrayOfReadPointers(), need, out.getArrayOfWritePointers(), block);
                for (int ch = 0; ch < channels; ++ch)
                    if (const int skip = (int) juce::jlimit ((int64) 0, (int64) block, -made); skip < block)
                        stretched[ch].insert (stretched[ch].end(), out.getReadPointer (ch, skip), out.getReadPointer (ch) + block);
                made += block;
            }
        };

        for (int64 written = 0; written < total; written += block)
        {
            const int count = (int) juce::jmin ((int64) block, total - written);
            int64 first = written;
            int needed = count;
            if (shifts)
                resampler.inputRange (written, count, first, needed);
            stretchTo (first + needed);
            if (const auto old = (std::ptrdiff_t) (first - held); old > 0)
            {
                for (int ch = 0; ch < channels; ++ch) stretched[ch].erase (stretched[ch].begin(), stretched[ch].begin() + old);
                held = first;
            }
            for (int ch = 0; ch < channels; ++ch)
            {
                const float* from = stretched[ch].data() + (first - held);
                if (shifts) resampler.process (from, first, written, out.getWritePointer (ch), count);
                else        out.copyFrom (ch, 0, from, count);
            }
            const bool ok = writer->writeFromAudioSampleBuffer (out, 0, count);
            if (! ok || (progress != nullptr && ! progress ((double) (written + count) / (double) total)))
                return juce::Result::fail (ok ? "Cancelled." : "Writing failed. The disk may be full.");
        }
    }
    return temp.overwriteTargetFileWithTemporary() ? juce::Result::ok() : juce::Result::fail ("Can't write " + dest.getFullPathName());
}

juce::Result prepareStretch (const ClipData& c, const juce::File& folder, const StretchRequest& r, StretchResult& result, const std::function<bool (double)>& progress)
{
    result.request = r;
    result.request.stretch = juce::jlimit (minStretch, maxStretch, r.stretch);
    result.request.semitones = juce::jlimit (-maxSemitones, maxSemitones, r.semitones);
    result.original = c.original.isNotEmpty() ? c.original : c.file;

    const auto source = folder.getChildFile (result.original);
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const auto lengthOf = [&] (const juce::File& f) -> int64
    {
        const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f));
        return reader != nullptr ? reader->lengthInSamples : -1;
    };
    const auto whole = lengthOf (source);
    if (whole <= 0)
        return juce::Result::fail ("Can't read " + result.original);

    const double k = result.request.stretch, pitch = result.request.semitones;
    if (std::abs (k - 1.0) * (double) whole < 0.5 && std::abs (pitch) < 0.005)
    {
        result.request.stretch = 1.0;
        result.request.semitones = 0.0;
        result.file = result.original;
        result.length = whole;
        return juce::Result::ok();
    }

    auto name = juce::File::createFileWithoutCheckingPath (result.original).getFileNameWithoutExtension() + " x" + juce::String (k, 6);
    if (std::abs (pitch) >= 0.005)
        name << (pitch > 0 ? " +" : " ") << juce::String (pitch, 2) << " st";
    const auto dest = folder.getChildFile (name + ".wav");
    result.file = dest.getFileName();
    result.length = juce::jmax ((int64) 1, (int64) std::llround ((double) whole * k));
    if (lengthOf (dest) == result.length)
        return juce::Result::ok();
    return stretchFile (source, dest, k, pitch, progress);
}

namespace edit
{
void applyStretch (ClipData& c, const StretchResult& r)
{
    const double k = r.request.stretch / c.stretch;
    const auto scale = [k] (int64 v) { return (int64) std::llround ((double) v * k); };
    const auto end = scale (c.sourceOffset + c.length);
    c.sourceOffset = juce::jlimit ((int64) 0, juce::jmax ((int64) 0, r.length - 32), scale (c.sourceOffset));
    c.length = juce::jlimit ((int64) 32, juce::jmax ((int64) 32, r.length - c.sourceOffset), end - c.sourceOffset);
    c.fadeIn = juce::jmin (c.length, scale (c.fadeIn));
    c.fadeOut = juce::jmin (c.length - c.fadeIn, scale (c.fadeOut));
    c.fileLength = r.length;
    c.file = r.file;
    c.stretch = r.request.stretch;
    c.semitones = r.request.semitones;
    c.original = r.file == r.original ? juce::String() : r.original;
    if (r.request.bpm)   c.bpm = *r.request.bpm;
    if (r.request.start) c.start = *r.request.start;
}

std::optional<StretchRequest> matchTempo (const ClipData& c, const TempoMap& map)
{
    if (c.isMidi() || c.bpm <= 0.0)
        return {};
    return StretchRequest { c.id, c.bpm / map.atSample ((double) c.start).tempo.bpm, c.semitones };
}

std::vector<StretchRequest> followTempo (const SessionData& before, const SessionData& after)
{
    std::vector<StretchRequest> requests;
    const auto from = before.getTempoMap(), to = after.getTempoMap();
    for (auto& t : before.tracks)
        for (auto& c : t.clips)
        {
            if (c.isMidi() || c.bpm <= 0.0)
                continue;
            auto moved = c;
            moved.start = to.toWholeSample (from.toQuarter ((double) c.start));
            // Only as much as the tempo itself changed, so one already playing at another speed stays that way.
            const double k = c.stretch * from.atSample ((double) c.start).tempo.bpm / to.atSample ((double) moved.start).tempo.bpm;
            if (moved.start != c.start || std::abs (k - c.stretch) > 1.0e-9)
                requests.push_back ({ c.id, k, c.semitones, {}, moved.start });
        }
    return requests;
}
} // namespace edit
} // namespace sf
