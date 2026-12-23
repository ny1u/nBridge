#pragma once

#include "AudioBufferFIFO.h"
#include "CaptureTypes.h"

#include <juce_core/juce_core.h>

#if JUCE_WINDOWS
#include "Windows/WinHeaders.h"

#endif
#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>

namespace nbridge
{
/**
    Owns the WASAPI capture thread and the lock-free FIFO consumed by the host
    audio callback.

    start()/stop() are control-thread operations and may join the capture
    thread. The audio callback only touches atomics and the FIFO.
*/
class AudioCaptureManager
{
public:
    AudioCaptureManager();
    ~AudioCaptureManager();

    bool start (const CaptureConfig& config);
    void stop();

    void setAutoReconnect (bool enabled) noexcept;
    void setBufferMilliseconds (int milliseconds) noexcept;

    CaptureStatus getStatus() const;
    CaptureStatistics getStatistics() const;

    CaptureState getState() const noexcept;
    bool isCapturing() const noexcept;
    bool isActive() const noexcept;

    uint64_t getSessionEpoch() const noexcept;
    uint32_t getTargetFrames() const noexcept;

    AudioBufferFIFO& getFifo() noexcept { return fifo; }
    const AudioBufferFIFO& getFifo() const noexcept { return fifo; }

    void reportUnderrun() noexcept;
    void reportOverrun (uint32_t droppedFrameCount = 0) noexcept;

    static bool isApplicationCaptureSupported() noexcept;

private:
    void stopLocked();
    void workerMain (CaptureConfig config);
    void updateStatus (CaptureState state, juce::String message, juce::String detail = {});
    void updateFormatDescription (const juce::String& description);
    bool waitForStop (int milliseconds) noexcept;
    bool resolveApplicationProcess (CaptureConfig& config);
    void updateTargetFrames (const CaptureConfig& config) noexcept;

    AudioBufferFIFO fifo { 1u << 18 };

    mutable std::mutex controlMutex;
    std::thread worker;
#if JUCE_WINDOWS
    HANDLE stopEvent = nullptr;
#endif
    std::atomic<bool> stopRequested { false };

    std::atomic<CaptureState> state { CaptureState::Idle };
    mutable std::mutex statusMutex;
    CaptureStatus status;

    std::atomic<bool> autoReconnect { true };
    std::atomic<int> bufferMilliseconds { 60 };
    std::atomic<uint32_t> targetFrames { 0 };
    std::atomic<uint64_t> sessionEpoch { 0 };

    std::atomic<uint64_t> underruns { 0 };
    std::atomic<uint64_t> overruns { 0 };
    std::atomic<uint64_t> droppedFrames { 0 };
    std::atomic<int> captureSampleRate { 0 };
    std::atomic<int> outputSampleRate { 0 };

    mutable std::mutex formatMutex;
    juce::String captureFormat;
};
} // namespace nbridge
