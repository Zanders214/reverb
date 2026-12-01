#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

/**
    TailScope: the reverb's own sound (mono, before MIX), handed from the audio
    thread to the editor's analyser. Framework-free and lock-free.

    One writer (the audio thread) push()es a sample at a time and publish()es at
    the end of each block; one reader (the editor) asks how many samples have
    been written in all and copies out the latest ones. It holds the last
    `capacity` samples (about 0.7 s at 48 kHz): a reader that falls further
    behind than that just skips ahead. Nothing allocates, locks or waits.
*/
class TailScope
{
public:
    static constexpr std::size_t capacity = 32768;   // a power of two
    static_assert ((capacity & (capacity - 1)) == 0, "capacity must be a power of two");

    // --- Audio thread -----------------------------------------------------------------

    void push (float sample) noexcept
    {
        samples[(std::size_t) (pending & mask)].store (sample, std::memory_order_relaxed);
        ++pending;
    }

    /** Makes everything pushed so far visible to the reader. Once per block. */
    void publish() noexcept { written.store (pending, std::memory_order_release); }

    // --- Reader -------------------------------------------------------------------------

    /** How many samples have been written since the start. */
    std::uint64_t getWritten() const noexcept { return written.load (std::memory_order_acquire); }

    /** Copies the `count` samples that end just before sample number `end` into `dest`
        (count <= capacity). Samples from before the start read as silence. */
    void read (std::uint64_t end, float* dest, std::size_t count) const noexcept
    {
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto back = (std::uint64_t) (count - i);
            dest[i] = back > end ? 0.0f
                                 : samples[(std::size_t) ((end - back) & mask)].load (std::memory_order_relaxed);
        }
    }

private:
    static constexpr std::uint64_t mask = capacity - 1;

    std::array<std::atomic<float>, capacity> samples {};
    std::atomic<std::uint64_t> written { 0 };
    std::uint64_t pending = 0;   // the writer's own count
};
