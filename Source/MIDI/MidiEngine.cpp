#include "MidiEngine.h"

namespace sf
{
std::shared_ptr<const MidiSequence> MidiSequence::build (const TrackData& t, Tempo tempo, double rate)
{
    auto s = std::make_shared<MidiSequence>();
    const double quarter = tempo.samplesPerQuarter (rate);

    for (auto& c : t.clips)
        for (auto& n : c.notes)
        {
            const auto origin = c.start - c.sourceOffset;
            const auto on = origin + (juce::int64) std::llround (n.start * quarter);
            const auto off = juce::jmin (c.getEnd(), origin + (juce::int64) std::llround ((n.start + n.length) * quarter));
            if (on < c.start || on >= c.getEnd() || off <= on)
                continue;
            s->events.push_back ({ on,  { 0x90, (juce::uint8) n.key, (juce::uint8) n.velocity }, 3 });
            s->events.push_back ({ off, { 0x80, (juce::uint8) n.key, 0 }, 3 });
        }

    // At the same instant, let notes end before others begin, so repeated notes retrigger.
    std::stable_sort (s->events.begin(), s->events.end(), [] (auto& a, auto& b)
    {
        return a.position != b.position ? a.position < b.position : a.data[0] < b.data[0];
    });
    return s;
}

void MidiInputQueue::push (const juce::MidiMessage& m)
{
    if (m.getRawDataSize() > 3 || m.getRawDataSize() < 1 || m.isActiveSense() || m.isMidiClock())
        return;

    const juce::SpinLock::ScopedLockType lock (writers);
    fifo.write (1).forEach ([&] (int i)
    {
        auto& item = items[(size_t) i];
        item.seconds = juce::Time::getMillisecondCounterHiRes() * 0.001;
        item.size = (juce::uint8) m.getRawDataSize();
        std::copy_n (m.getRawData(), m.getRawDataSize(), item.data);
    });
}

std::vector<NoteData> MidiTake::toNotes (juce::int64 origin, double quarter) const
{
    std::vector<NoteData> notes;
    std::array<int, 128> held;
    held.fill (-1);
    const auto beat = [&] (juce::int64 p) { return juce::jmax (0.0, (double) (p - origin) / quarter); };
    const auto release = [&] (int key, juce::int64 at)
    {
        if (held[(size_t) key] >= 0)
        {
            auto& n = notes[(size_t) std::exchange (held[(size_t) key], -1)];
            n.length = juce::jmax (0.02, beat (at) - n.start);
        }
    };

    for (int i = 0; i < count.load (std::memory_order_acquire); ++i)
    {
        const auto& e = events[(size_t) i];
        const int type = e.data[0] & 0xf0, key = e.data[1] & 0x7f;
        if (type == 0x90 && e.data[2] > 0)
        {
            release (key, e.position);
            held[(size_t) key] = (int) notes.size();
            notes.push_back ({ beat (e.position), 0.25, key, e.data[2] });
        }
        else if (type == 0x80 || type == 0x90)
        {
            release (key, e.position);
        }
    }
    for (int k = 0; k < 128; ++k)
        release (k, endPosition);
    return notes;
}
} // namespace sf
