#pragma once

#include <juce_core/juce_core.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <cstdint>

namespace nbridge
{
enum class CaptureSource
{
    SystemAudio = 0,
    Application = 1
};

enum class CaptureState
{
    Idle,
    Starting,
    Capturing,
    Reconnecting,
    Error,
    Unsupported
};

struct AudioDeviceInfo
{
    juce::String id;
    juce::String name;
    juce::String detail;
    bool isDefault = false;
};

struct ApplicationInfo
{
    uint32_t pid = 0;
    juce::String name;
    juce::String executablePath;
    juce::Image icon;
    bool hasActiveAudio = false;
};

struct CaptureConfig
{
    CaptureSource source = CaptureSource::SystemAudio;
    juce::String deviceId;
    juce::String deviceName;
    uint32_t processId = 0;
    juce::String applicationName;
    juce::String executablePath;
    int destinationSampleRate = 48000;
    int requestedCaptureSampleRate = 0; // 0 follows the destination rate
    int bufferMilliseconds = 60;
    bool autoReconnect = true;
};

struct CaptureStatus
{
    CaptureState state = CaptureState::Idle;
    juce::String message { "Ready" };
    juce::String detail;
};

struct CaptureStatistics
{
    uint64_t underruns = 0;
    uint64_t overruns = 0;
    uint64_t droppedFrames = 0;
    uint32_t fifoFrames = 0;
    int captureSampleRate = 0;
    int outputSampleRate = 0;
    juce::String captureFormat;
};

inline juce::String captureStateName (CaptureState state)
{
    switch (state)
    {
        case CaptureState::Idle:         return "Ready";
        case CaptureState::Starting:     return "Starting";
        case CaptureState::Capturing:    return "Capturing";
        case CaptureState::Reconnecting: return "Reconnecting";
        case CaptureState::Error:        return "Error";
        case CaptureState::Unsupported:  return "Unsupported";
    }

    return "Unknown";
}

inline juce::String sampleRateToString (int sampleRate)
{
    if (sampleRate <= 0)
        return "Unknown";

    const auto khz = static_cast<double> (sampleRate) / 1000.0;
    return juce::String (khz, khz == std::floor (khz) ? 0 : 1) + " kHz";
}
} // namespace nbridge
