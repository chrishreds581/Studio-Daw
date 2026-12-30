#include "MidiEngine.h"

namespace sf
{
std::shared_ptr<const MidiSequence> MidiSequence::build (const TrackData& t, const TempoMap& map)
{
    auto s = std::make_shared<MidiSequence>();
    const auto nearly = (juce::int64) (map.getRate() * 0.0005);

    for (auto& c : t.clips)
    {
        const double origin = map.toQuarter ((double) (c.start - c.sourceOffset));
        for (auto& n : c.notes)
        {
            // Rounding must not drop a note on the clip's edge, or let one in from just past its end.
            auto on = map.toWholeSample (origin + n.start);
            if (on < c.start && on >= c.start - nearly)
                on = c.start;
            const auto off = juce::jmin (c.getEnd(), map.toWholeSample (origin + n.start + n.length));
            if (on < c.start || on >= c.getEnd() - nearly || off <= on)
                continue;
            s->events.push_back ({ on,  { 0x90, (juce::uint8) n.key, (juce::uint8) n.velocity }, 3 });
            s->events.push_back ({ off, { 0x80, (juce::uint8) n.key, 0 }, 3 });
        }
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

std::vector<MidiTake::Note> MidiTake::getNotes() const
{
    std::vector<Note> notes;
    std::array<int, 128> held;
    held.fill (-1);
    const auto release = [&] (int key, juce::int64 at)
    {
        if (held[(size_t) key] >= 0)
        {
            auto& n = notes[(size_t) std::exchange (held[(size_t) key], -1)];
            n.off = juce::jmax (n.on + 240, at);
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
            notes.push_back ({ e.position, e.position, key, e.data[2] });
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
