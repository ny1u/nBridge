#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

namespace nbridge
{
/**
    A fixed-capacity single-producer/single-consumer FIFO for interleaved stereo
    float audio. Memory is allocated only in the constructor.

    The producer is the WASAPI capture thread. The consumer is the host audio
    callback. No method takes a lock and no method allocates.
*/
class AudioBufferFIFO
{
public:
    explicit AudioBufferFIFO (uint32_t capacityInFrames);

    uint32_t getAvailableFrames() const noexcept;

    /** Writes as many frames as fit. Returns the number of frames written. */
    uint32_t write (const float* interleavedStereo, uint32_t frames) noexcept;

    /** Reads as many frames as are available, up to frames. Returns frames read. */
    uint32_t read (float* interleavedStereo, uint32_t frames) noexcept;

    /** Consumer-side discard used when the host was not consuming for a while. */
    void discardOldest (uint32_t frames) noexcept;

    /** Consumer-side resynchronisation at the beginning of a capture session. */
    void snapToWriter() noexcept;

private:
    static bool isPowerOfTwo (uint32_t value) noexcept;

    std::vector<float> storage;
    const uint32_t capacity;
    const uint32_t mask;
    std::atomic<uint64_t> writePosition { 0 };
    std::atomic<uint64_t> readPosition { 0 };

    static_assert (std::atomic<uint64_t>::is_always_lock_free,
                   "The FIFO requires lock-free 64-bit atomics");
};
} // namespace nbridge
