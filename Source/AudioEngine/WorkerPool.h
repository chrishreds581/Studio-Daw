#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <memory>
#include <vector>

namespace sf
{
/** Threads that help the audio thread get through a callback on time.

    run() is called by the audio thread, which works alongside the helpers and returns when everything is done. It
    never locks or allocates. Helpers sleep between callbacks. One that wakes late finds nothing left and does no harm.
*/
class WorkerPool
{
public:
    using Work = void (*) (void* context, int item, int worker) noexcept;
    static constexpr int maxThreads = 7;

    WorkerPool();
    ~WorkerPool();

    /** One fewer than the processor's real cores, since the audio thread has one to itself. */
    static int getRecommendedThreads();

    /** Not while run() might be. `periodMs` is the time between callbacks, or 0 when not working in real time. */
    void start (int threads, double periodMs, const juce::AudioWorkgroup&);
    void stop();
    int getNumThreads() const noexcept { return (int) helpers.size(); }

    /** Does items first to last-1, in any order. `worker` is 0 on the calling thread and up to maxThreads on others. */
    void run (int first, int last, Work, void* context) noexcept;

    /** Called with true before each item a helper does and false after; for tests. */
    static inline std::atomic<void (*) (bool)> probe { nullptr };

private:
    class Helper;
    struct Semaphore;

    /** Takes and does one item. False if none are left. */
    bool doOne (int worker) noexcept;

    std::vector<std::unique_ptr<Helper>> helpers;
    std::unique_ptr<Semaphore> wake;

    // Written by the caller of run() only while nothing is outstanding, and read only after taking an item
    Work work = nullptr;
    void* context = nullptr;

    alignas (64) std::atomic<juce::uint32> range { 0 };          // end in the high half, next in the low half
    alignas (64) std::atomic<int> outstanding { 0 };

    JUCE_DECLARE_NON_COPYABLE (WorkerPool)
};
} // namespace sf
