#include "AudioExport.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <lame.h>

namespace sf
{
juce::String ExportFormat::getExtension() const
{
    switch (type) { case Type::wav: return ".wav"; case Type::aiff: return ".aiff"; case Type::flac: return ".flac"; case Type::mp3: return ".mp3"; }
    return {};
}

juce::String ExportFormat::getName() const
{
    if (type == Type::mp3) return "MP3 " + juce::String (quality) + " kbps";
    const auto kind = type == Type::wav ? "WAV " : type == Type::aiff ? "AIFF " : "FLAC ";
    return kind + juce::String (quality) + (quality == 32 ? "-bit float" : "-bit");
}

const std::vector<ExportFormat>& ExportFormat::getAll()
{
    static const std::vector<ExportFormat> all { { Type::wav, 24 }, { Type::wav, 16 }, { Type::wav, 32 }, { Type::aiff, 24 }, { Type::aiff, 16 },
                                                 { Type::flac, 24 }, { Type::flac, 16 }, { Type::mp3, 320 }, { Type::mp3, 192 } };
    return all;
}

namespace
{
/** One file being written. */
struct Sink
{
    explicit Sink (const juce::File& f) : temp (f) {}
    virtual ~Sink() = default;
    virtual bool write (const float* l, const float* r, int n) = 0;
    virtual bool finish() = 0;
    juce::TemporaryFile temp;
};

struct PcmSink final : Sink
{
    PcmSink (const juce::File& f, ExportFormat format, double rate) : Sink (f), step (format.quality == 32 ? 0.0f : 1.0f / (float) (1 << (format.quality - 1)))
    {
        std::unique_ptr<juce::AudioFormat> codec;
        if (format.type == ExportFormat::Type::wav)       codec = std::make_unique<juce::WavAudioFormat>();
        else if (format.type == ExportFormat::Type::aiff) codec = std::make_unique<juce::AiffAudioFormat>();
        else                                              codec = std::make_unique<juce::FlacAudioFormat>();
        using Options = juce::AudioFormatWriterOptions;
        std::unique_ptr<juce::OutputStream> stream = temp.getFile().createOutputStream();
        if (stream != nullptr)
            writer = codec->createWriterFor (stream, Options{}.withSampleRate (rate).withNumChannels (2).withBitsPerSample (format.quality)
                                                              .withSampleFormat (format.quality == 32 ? Options::SampleFormat::floatingPoint : Options::SampleFormat::integral));
    }
    bool write (const float* l, const float* r, int n) override
    {
        const float* source[] = { l, r };
        if (step > 0.0f)
            for (int c = 0; c < 2; ++c)
            {
                dithered[c].resize ((size_t) n);
                for (int i = 0; i < n; ++i) dithered[c][(size_t) i] = source[c][i] + step * (random.nextFloat() - random.nextFloat());
                source[c] = dithered[c].data();
            }
        return writer != nullptr && writer->writeFromFloatArrays (source, 2, n);
    }
    bool finish() override { writer.reset(); return true; }
    const float step;
    juce::Random random;
    std::vector<float> dithered[2];
    std::unique_ptr<juce::AudioFormatWriter> writer;
};

struct Mp3Sink final : Sink
{
    Mp3Sink (const juce::File& f, int kbps, double rate, const juce::String& title) : Sink (f), stream (temp.getFile().createOutputStream()), encoder (lame_init())
    {
        // MP3 stops at 48 kHz; the encoder converts anything higher.
        const int source = juce::roundToInt (rate);
        lame_set_in_samplerate (encoder, source);
        lame_set_out_samplerate (encoder, source <= 48000 ? source : source % 44100 == 0 ? 44100 : 48000);
        lame_set_num_channels (encoder, 2);
        lame_set_mode (encoder, JOINT_STEREO);
        lame_set_brate (encoder, kbps);
        lame_set_quality (encoder, 2);
        lame_set_bWriteVbrTag (encoder, 1);
        id3tag_init (encoder);
        id3tag_set_title (encoder, title.toRawUTF8());
        good = stream != nullptr && lame_init_params (encoder) >= 0;
    }
    ~Mp3Sink() override { lame_close (encoder); }
    bool write (const float* l, const float* r, int n) override
    {
        buffer.resize ((size_t) (n * 5 / 4 + 7200));
        const int bytes = good ? lame_encode_buffer_ieee_float (encoder, l, r, n, buffer.data(), (int) buffer.size()) : -1;
        return bytes >= 0 && (bytes == 0 || stream->write (buffer.data(), (size_t) bytes));
    }
    bool finish() override
    {
        buffer.resize (16384);
        const int bytes = lame_encode_flush (encoder, buffer.data(), (int) buffer.size());
        if (! good || bytes < 0 || ! stream->write (buffer.data(), (size_t) bytes))
            return false;
        // The first frame holds the exact length, so players can skip the padding MP3 adds at each end.
        const auto size = lame_get_lametag_frame (encoder, buffer.data(), buffer.size());
        const auto start = lame_get_id3v2_tag (encoder, nullptr, 0);
        if (size > 0 && size <= buffer.size() && stream->setPosition ((juce::int64) start))
            stream->write (buffer.data(), size);
        stream.reset();
        return true;
    }
    std::unique_ptr<juce::FileOutputStream> stream;
    lame_global_flags* const encoder;
    std::vector<unsigned char> buffer;
    bool good = false;
};
} // namespace

juce::Result renderToFiles (AudioEngine& engine, juce::int64 length, const std::vector<std::pair<juce::File, ExportFormat>>& targets,
                            const juce::String& title, ExportReport* report, const std::function<bool (double)>& progress)
{
    const double rate = engine.getSampleRate();
    if (length <= 0)
        return juce::Result::fail ("There is no audio to export.");

    std::vector<std::unique_ptr<Sink>> sinks;
    for (auto& [file, format] : targets)
    {
        if (auto r = file.getParentDirectory().createDirectory(); r.failed())
            return r;
        if (format.type == ExportFormat::Type::mp3) sinks.push_back (std::make_unique<Mp3Sink> (file, format.quality, rate, title));
        else                                        sinks.push_back (std::make_unique<PcmSink> (file, format, rate));
    }

    constexpr int block = AudioChunk::capacity;
    float left[block], right[block];
    float* const outputs[] = { left, right };
    LoudnessMeter meter;
    meter.prepare (rate);

    engine.play (0);
    while (! engine.isReadyToRoll())
    {
        engine.audioDeviceIOCallbackWithContext (nullptr, 0, outputs, 2, 0, {});       // lets go of what an earlier pass left
        juce::Thread::sleep (1);
    }

    for (juce::int64 pos = -engine.getLeadIn(), n64 = 0; pos < length; pos += n64)
    {
        // Run through the lead-in first, and begin writing exactly at zero.
        const int n = (int) (n64 = juce::jmin ((juce::int64) block, (pos < 0 ? 0 : length) - pos));
        while (! engine.isDiskAhead (n))
            juce::Thread::sleep (1);
        engine.audioDeviceIOCallbackWithContext (nullptr, 0, outputs, 2, n, {});

        if (pos < 0)
            continue;

        meter.process (left, right, n);
        for (auto& s : sinks)
            if (! s->write (left, right, n))
                return juce::Result::fail ("Writing " + s->temp.getTargetFile().getFileName() + " failed. The disk may be full, or the format may not support this sample rate.");

        if (progress != nullptr && ! progress ((double) (pos + n) / (double) length))
            return juce::Result::fail ("Export cancelled.");
    }

    for (auto& s : sinks)
        if (! s->finish())
            return juce::Result::fail ("Writing " + s->temp.getTargetFile().getFileName() + " failed. The disk may be full.");
    for (auto& s : sinks)
        if (! s->temp.overwriteTargetFileWithTemporary())
            return juce::Result::fail ("Can't replace " + s->temp.getTargetFile().getFullPathName());

    if (report != nullptr)
        *report = { title, meter.getIntegrated(), meter.getTruePeakDb(), meter.getRange() };
    return juce::Result::ok();
}

void settle (AudioEngine& engine, double seconds)
{
    float left[AudioChunk::capacity], right[AudioChunk::capacity];
    float* const outputs[] = { left, right };
    engine.stop();
    for (auto left_ = (juce::int64) (seconds * engine.getSampleRate()); left_ > 0 || engine.getState() != AudioEngine::State::stopped; left_ -= AudioChunk::capacity)
        engine.audioDeviceIOCallbackWithContext (nullptr, 0, outputs, 2, AudioChunk::capacity, {});
}
} // namespace sf
