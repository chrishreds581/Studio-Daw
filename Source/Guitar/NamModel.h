#pragma once
#include <memory>
#include <string>
#include <vector>

namespace nam { class DSP; }

namespace sf::guitar
{
/** Changes the sample rate of a stream a few samples at a time. Sample k going out is the sound at k / to seconds. */
class RateChanger
{
public:
    void set (double from, double to);
    void reset() noexcept;
    /** Takes n samples and writes however many are ready by now. `out` needs room for n * to / from + 2. */
    int process (const float* in, int n, float* out) noexcept;
    /** How far ahead of the sample being made it needs to see, in input samples. */
    double getReach() const noexcept { return reach; }

private:
    static constexpr int crossings = 32, phases = 512, ringSize = 4096;
    double step = 1.0, reach = 0.0;
    int half = 0;                                            // whole samples each side
    std::vector<float> table;                                // (phases + 1) rows of 2 * half
    std::vector<float> ring;                                 // every sample twice, so any stretch can be read in one go
    long long received = 0, made = 0;
};

/** One amp captured with Neural Amp Modeler, running at whatever rate the session uses. */
class NamModel
{
public:
    /** Reads the text of a .nam file. Null, with the reason, if it can't be used. Slow: not for the audio thread. */
    static std::unique_ptr<NamModel> create (const std::string& text, std::string& error);
    ~NamModel();

    /** Allocates and settles the network. Not for the audio thread. */
    void prepare (double sessionRate);
    /** Session samples between something going in and coming out. */
    int getDelay() const noexcept { return delay; }
    void process (const float* in, float* out, int n) noexcept;

    const std::string& getName() const noexcept { return name; }       // may be empty
    bool includesCabinet() const noexcept       { return cabinet; }

private:
    NamModel();
    void run (float* in, float* out, int n) noexcept;

    static constexpr int block = 256, most = 2048;
    std::unique_ptr<nam::DSP> network;
    std::string name;
    double modelRate = 48000.0;
    float level = 1.0f;                                      // brings every capture to about the same loudness
    bool cabinet = false, converting = false;
    int delay = 0;
    RateChanger up, down;
    std::vector<float> scratch, answer, waiting;             // the last is a ring of finished samples
    long long finished = 0, sent = 0;
};
} // namespace sf::guitar
