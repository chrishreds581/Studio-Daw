#if defined (_WIN32)
 #define WIN32_LEAN_AND_MEAN
 #define NOMINMAX
 #include <windows.h>
#elif defined (__APPLE__)
 #include <dispatch/dispatch.h>
#else
 #include <semaphore.h>
#endif

#include "WorkerPool.h"
#include <thread>

#if JUCE_INTEL
 #include <immintrin.h>
#endif

namespace sf
{
/** The operating system's own semaphore: signalling one is safe on the audio thread, unlike a condition variable. */
struct WorkerPool::Semaphore
{
   #if JUCE_WINDOWS
    Semaphore() : handle (CreateSemaphoreW (nullptr, 0, 0x7fffffff, nullptr)) {}
    ~Semaphore()                    { CloseHandle (handle); }
    void signal() noexcept          { ReleaseSemaphore (handle, 1, nullptr); }
    void wait() noexcept            { WaitForSingleObject (handle, INFINITE); }
    HANDLE handle;
   #elif JUCE_MAC
    Semaphore() : handle (dispatch_semaphore_create (0)) {}
    ~Semaphore()                    { dispatch_release (handle); }
    void signal() noexcept          { dispatch_semaphore_signal (handle); }
    void wait() noexcept            { dispatch_semaphore_wait (handle, DISPATCH_TIME_FOREVER); }
    dispatch_semaphore_t handle;
   #else
    Semaphore()                     { sem_init (&handle, 0, 0); }
    ~Semaphore()                    { sem_destroy (&handle); }
    void signal() noexcept          { sem_post (&handle); }
    void wait() noexcept            { while (sem_wait (&handle) != 0) {} }
    sem_t handle;
   #endif

    JUCE_DECLARE_NON_COPYABLE (Semaphore)
};

class WorkerPool::Helper final : public juce::Thread
{
public:
    Helper (WorkerPool& p, int n, double periodMs, const juce::AudioWorkgroup& g) : Thread ("581 audio " + juce::String (n)), pool (p), number (n), group (g)
    {
        // Real-time priority isn't granted everywhere, so fall back to the highest ordinary one.
        if (periodMs <= 0.0)
            startThread (Priority::normal);
        else if (! startRealtimeThread (RealtimeOptions().withPriority (8).withPeriodMs (periodMs).withMaximumProcessingTimeMs (periodMs)))
            startThread (Priority::highest);
    }

    void run() override
    {
        // On Apple Silicon this keeps the thread on fast cores, in step with the audio device.
        juce::WorkgroupToken token;
        group.join (token);

        const juce::ScopedNoDenormals noDenormals;
        for (;;)
        {
            pool.wake->wait();
            if (threadShouldExit())
                return;
            const auto watch = probe.load (std::memory_order_relaxed);
            if (watch != nullptr) watch (true);
            while (pool.doOne (number)) {}
            if (watch != nullptr) watch (false);
        }
    }

private:
    WorkerPool& pool;
    const int number;
    const juce::AudioWorkgroup group;
};

WorkerPool::WorkerPool() : wake (std::make_unique<Semaphore>()) {}
WorkerPool::~WorkerPool() { stop(); }

int WorkerPool::getRecommendedThreads()
{
    const int cores = juce::SystemStats::getNumPhysicalCpus(), logical = juce::SystemStats::getNumCpus();
    return juce::jlimit (0, maxThreads, (cores > 1 ? cores : logical) - 1);
}

void WorkerPool::start (int threads, double periodMs, const juce::AudioWorkgroup& group)
{
    stop();
    for (int i = 0; i < juce::jlimit (0, maxThreads, threads); ++i)
        helpers.push_back (std::make_unique<Helper> (*this, i + 1, periodMs, group));
}

void WorkerPool::stop()
{
    for (auto& h : helpers) h->signalThreadShouldExit();
    for (size_t i = 0; i < helpers.size(); ++i) wake->signal();
    for (auto& h : helpers) h->waitForThreadToExit (-1);
    helpers.clear();
    wake = std::make_unique<Semaphore>();           // forget signals nobody needed
}

bool WorkerPool::doOne (int worker) noexcept
{
    auto r = range.load (std::memory_order_acquire);
    do
    {
        if ((r & 0xffff) >= (r >> 16))
            return false;
    }
    while (! range.compare_exchange_weak (r, r + 1, std::memory_order_acq_rel, std::memory_order_acquire));

    work (context, (int) (r & 0xffff), worker);
    outstanding.fetch_sub (1, std::memory_order_acq_rel);
    return true;
}

void WorkerPool::run (int first, int last, Work w, void* c) noexcept
{
    jassert (first >= 0 && last < 0x10000);
    if (first >= last)
        return;

    work = w;
    context = c;
    outstanding.store (last - first, std::memory_order_relaxed);
    range.store (((juce::uint32) last << 16) | (juce::uint32) first, std::memory_order_release);
    for (int i = juce::jmin (getNumThreads(), last - first - 1); --i >= 0;)
        wake->signal();

    while (doOne (0)) {}

    // Whatever is left is already being worked on, so the wait is short.
    for (int spins = 0; outstanding.load (std::memory_order_acquire) > 0; ++spins)
    {
        if (spins > 4000)
            std::this_thread::yield();
       #if JUCE_INTEL
        else
            _mm_pause();
       #endif
    }
}
} // namespace sf
