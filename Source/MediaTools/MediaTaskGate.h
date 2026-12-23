#pragma once

#include <atomic>

namespace nbridge
{
// Only one heavy Media Tools operation (conversion or download) may run at a
// time, so these tools can never compete with the audio engine for CPU/IO.
class MediaTaskGate
{
public:
    static bool tryAcquire() noexcept { return ! busy().exchange (true, std::memory_order_acq_rel); }
    static void release() noexcept { busy().store (false, std::memory_order_release); }
    static bool isBusy() noexcept { return busy().load (std::memory_order_acquire); }

private:
    static std::atomic<bool>& busy() noexcept
    {
        static std::atomic<bool> flag { false };
        return flag;
    }
};
} // namespace nbridge
