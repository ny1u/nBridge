#include "AudioBufferFIFO.h"

#include <algorithm>
#include <cassert>
#include <cstring>

namespace nbridge
{
namespace
{
void copyToRing (float* ring,
                 const float* source,
                 uint32_t startFrame,
                 uint32_t frames,
                 uint32_t capacity) noexcept
{
    const auto first = std::min (frames, capacity - startFrame);
    std::memcpy (ring + static_cast<size_t> (startFrame) * 2,
                 source,
                 static_cast<size_t> (first) * 2 * sizeof (float));

    if (frames > first)
        std::memcpy (ring,
                     source + static_cast<size_t> (first) * 2,
                     static_cast<size_t> (frames - first) * 2 * sizeof (float));
}

void copyFromRing (float* destination,
                   const float* ring,
                   uint32_t startFrame,
                   uint32_t frames,
                   uint32_t capacity) noexcept
{
    const auto first = std::min (frames, capacity - startFrame);
    std::memcpy (destination,
                 ring + static_cast<size_t> (startFrame) * 2,
                 static_cast<size_t> (first) * 2 * sizeof (float));

    if (frames > first)
        std::memcpy (destination + static_cast<size_t> (first) * 2,
                     ring,
                     static_cast<size_t> (frames - first) * 2 * sizeof (float));
}
} // namespace

AudioBufferFIFO::AudioBufferFIFO (uint32_t capacityInFrames)
    : storage (static_cast<size_t> (capacityInFrames) * 2, 0.0f),
      capacity (capacityInFrames),
      mask (capacityInFrames - 1)
{
    assert (isPowerOfTwo (capacityInFrames));
    assert (capacityInFrames >= 1024);
}

bool AudioBufferFIFO::isPowerOfTwo (uint32_t value) noexcept
{
    return value != 0 && (value & (value - 1)) == 0;
}

uint32_t AudioBufferFIFO::getAvailableFrames() const noexcept
{
    const auto write = writePosition.load (std::memory_order_acquire);
    const auto read = readPosition.load (std::memory_order_acquire);
    return static_cast<uint32_t> (write - read);
}

uint32_t AudioBufferFIFO::write (const float* interleavedStereo, uint32_t frames) noexcept
{
    if (interleavedStereo == nullptr || frames == 0)
        return 0;

    const auto write = writePosition.load (std::memory_order_relaxed);
    const auto read = readPosition.load (std::memory_order_acquire);
    const auto used = static_cast<uint32_t> (write - read);
    const auto count = std::min (frames, capacity - used);

    if (count == 0)
        return 0;

    const auto start = static_cast<uint32_t> (write & mask);
    copyToRing (storage.data(), interleavedStereo, start, count, capacity);
    writePosition.store (write + count, std::memory_order_release);
    return count;
}

uint32_t AudioBufferFIFO::read (float* interleavedStereo, uint32_t frames) noexcept
{
    if (interleavedStereo == nullptr || frames == 0)
        return 0;

    const auto read = readPosition.load (std::memory_order_relaxed);
    const auto write = writePosition.load (std::memory_order_acquire);
    const auto available = static_cast<uint32_t> (write - read);
    const auto count = std::min (frames, available);

    if (count == 0)
        return 0;

    const auto start = static_cast<uint32_t> (read & mask);
    copyFromRing (interleavedStereo, storage.data(), start, count, capacity);
    readPosition.store (read + count, std::memory_order_release);
    return count;
}

void AudioBufferFIFO::discardOldest (uint32_t frames) noexcept
{
    const auto read = readPosition.load (std::memory_order_relaxed);
    const auto write = writePosition.load (std::memory_order_acquire);
    const auto available = static_cast<uint32_t> (write - read);
    readPosition.store (read + std::min (frames, available), std::memory_order_release);
}

void AudioBufferFIFO::snapToWriter() noexcept
{
    const auto write = writePosition.load (std::memory_order_acquire);
    readPosition.store (write, std::memory_order_release);
}
} // namespace nbridge
