#pragma once
#include <juce_core/juce_core.h>
#include <atomic>
#include <vector>

namespace sf
{
/** Hands one input to the tuner. */
struct TunerTap
{
    std::atomic<int> channel { -1 };             // physical; -1 when nobody is listening
    std::atomic<bool> muteOutput { false };

    void push (const float* data, int n) noexcept                       // audio thread
    {
        int i = 0;
        fifo.write (juce::jmin (n, fifo.getFreeSpace())).forEach ([&] (int at) { buffer[(size_t) at] = data[i++]; });
    }
    /** Scrolls the newest audio into `recent`. False if there was none. */
    bool readLatest (std::vector<float>& recent)                        // message thread
    {
        const int ready = fifo.getNumReady();
        fresh.clear();
        fifo.read (ready).forEach ([&] (int at) { fresh.push_back (buffer[(size_t) at]); });
        const auto count = juce::jmin (fresh.size(), recent.size());
        std::move (recent.begin() + (std::ptrdiff_t) count, recent.end(), recent.begin());
        std::copy (fresh.end() - (std::ptrdiff_t) count, fresh.end(), recent.end() - (std::ptrdiff_t) count);
        return ready > 0;
    }

private:
    juce::AbstractFifo fifo { 65536 };
    std::vector<float> buffer = std::vector<float> (65536), fresh;
};
} // namespace sf
