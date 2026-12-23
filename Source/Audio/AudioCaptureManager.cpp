#include "Audio/AudioCaptureManager.h"

#if JUCE_WINDOWS
#include "AudioFormatConverter.h"
#include "AudioResampler.h"
#include "ProcessLoopback.h"
#include "WasapiLoopback.h"
#include "Windows/ApplicationEnumerator.h"
#include "Windows/AudioDeviceManager.h"
#include "Utils/Logger.h"

#include "Windows/WinHeaders.h"
#include <avrt.h>
#include <audioclient.h>

#else
#include "Utils/Logger.h"
#endif
#include <algorithm>
#include <chrono>
#include <memory>

namespace nbridge
{
#if JUCE_WINDOWS
namespace
{
void nameCaptureThread()
{
    using SetThreadDescriptionFn = HRESULT (WINAPI*) (HANDLE, PCWSTR);
    const auto kernel = GetModuleHandleW (L"kernel32.dll");
    if (kernel == nullptr)
        return;

    const auto setDescription = reinterpret_cast<SetThreadDescriptionFn> (
        GetProcAddress (kernel, "SetThreadDescription"));

    if (setDescription != nullptr)
        setDescription (GetCurrentThread(), L"nBridge WASAPI Capture");
}

juce::String sourceFormatDescription (const CaptureFormatInfo& format)
{
    return juce::String (format.channels) + " ch, "
         + juce::String (format.sampleRate) + " Hz, "
         + (format.isFloat ? "float " : "PCM ") + juce::String (format.bitsPerSample) + "-bit";
}
} // namespace

AudioCaptureManager::AudioCaptureManager()
{
    stopEvent = CreateEventW (nullptr, TRUE, FALSE, nullptr);
}

AudioCaptureManager::~AudioCaptureManager()
{
    stop();

    if (stopEvent != nullptr)
    {
        CloseHandle (stopEvent);
        stopEvent = nullptr;
    }
}

bool AudioCaptureManager::isApplicationCaptureSupported() noexcept
{
    return ProcessLoopback::isSupported();
}

#else
AudioCaptureManager::AudioCaptureManager() = default;
AudioCaptureManager::~AudioCaptureManager() { stop(); }
bool AudioCaptureManager::isApplicationCaptureSupported() noexcept { return true; }

#endif
void AudioCaptureManager::setAutoReconnect (bool enabled) noexcept
{
    autoReconnect.store (enabled, std::memory_order_relaxed);
}

void AudioCaptureManager::setBufferMilliseconds (int milliseconds) noexcept
{
    const auto clamped = juce::jlimit (20, 250, milliseconds);
    bufferMilliseconds.store (clamped, std::memory_order_relaxed);

    // Apply a new prefill target immediately when capture is already running.
    const auto rate = outputSampleRate.load (std::memory_order_relaxed);
    if (rate > 0)
    {
        const auto frames = static_cast<uint32_t> (
            std::max<int64_t> (64, static_cast<int64_t> (rate) * clamped / 1000));
        targetFrames.store (frames, std::memory_order_release);
    }
}

CaptureState AudioCaptureManager::getState() const noexcept
{
    return state.load (std::memory_order_acquire);
}

bool AudioCaptureManager::isCapturing() const noexcept
{
    return getState() == CaptureState::Capturing;
}

bool AudioCaptureManager::isActive() const noexcept
{
    const auto current = getState();
    return current == CaptureState::Starting
        || current == CaptureState::Capturing
        || current == CaptureState::Reconnecting;
}

uint64_t AudioCaptureManager::getSessionEpoch() const noexcept
{
    return sessionEpoch.load (std::memory_order_acquire);
}

uint32_t AudioCaptureManager::getTargetFrames() const noexcept
{
    return targetFrames.load (std::memory_order_acquire);
}

void AudioCaptureManager::reportUnderrun() noexcept
{
    underruns.fetch_add (1, std::memory_order_relaxed);
}

void AudioCaptureManager::reportOverrun (uint32_t droppedFrameCount) noexcept
{
    overruns.fetch_add (1, std::memory_order_relaxed);
    if (droppedFrameCount > 0)
        droppedFrames.fetch_add (droppedFrameCount, std::memory_order_relaxed);
}

CaptureStatus AudioCaptureManager::getStatus() const
{
    const std::lock_guard<std::mutex> lock (statusMutex);
    return status;
}

CaptureStatistics AudioCaptureManager::getStatistics() const
{
    CaptureStatistics result;
    result.underruns = underruns.load (std::memory_order_relaxed);
    result.overruns = overruns.load (std::memory_order_relaxed);
    result.droppedFrames = droppedFrames.load (std::memory_order_relaxed);
    result.fifoFrames = fifo.getAvailableFrames();
    result.captureSampleRate = captureSampleRate.load (std::memory_order_relaxed);
    result.outputSampleRate = outputSampleRate.load (std::memory_order_relaxed);

    {
        const std::lock_guard<std::mutex> lock (formatMutex);
        result.captureFormat = captureFormat;
    }

    return result;
}

void AudioCaptureManager::updateStatus (CaptureState newState,
                                        juce::String message,
                                        juce::String detail)
{
    state.store (newState, std::memory_order_release);

    {
        const std::lock_guard<std::mutex> lock (statusMutex);
        status.state = newState;
        status.message = std::move (message);
        status.detail = std::move (detail);
    }

    if (newState == CaptureState::Error || newState == CaptureState::Unsupported)
    {
        const auto current = getStatus();
        AppLogger::write ("[" + captureStateName (newState) + "] " + current.message
                          + (current.detail.isNotEmpty() ? " | " + current.detail : juce::String()));
    }
}

void AudioCaptureManager::updateFormatDescription (const juce::String& description)
{
    const std::lock_guard<std::mutex> lock (formatMutex);
    captureFormat = description;
}

void AudioCaptureManager::updateTargetFrames (const CaptureConfig& config) noexcept
{
    const auto rate = config.destinationSampleRate > 0 ? config.destinationSampleRate : 48000;
    const auto milliseconds = juce::jlimit (20, 250, config.bufferMilliseconds);
    const auto frames = static_cast<uint32_t> (
        std::max<int64_t> (64, static_cast<int64_t> (rate) * milliseconds / 1000));
    targetFrames.store (frames, std::memory_order_release);
    outputSampleRate.store (rate, std::memory_order_relaxed);
}

#if JUCE_WINDOWS
bool AudioCaptureManager::waitForStop (int milliseconds) noexcept
{
    return stopEvent != nullptr
        && WaitForSingleObject (stopEvent, static_cast<DWORD> (std::max (0, milliseconds))) == WAIT_OBJECT_0;
}

bool AudioCaptureManager::resolveApplicationProcess (CaptureConfig& config)
{
    if (config.source != CaptureSource::Application)
        return true;

    if (config.processId != 0 && ProcessLoopback::isProcessAlive (config.processId))
        return true;

    if (config.executablePath.isNotEmpty())
    {
        const auto pid = ApplicationEnumerator::findProcessIdByExecutablePath (config.executablePath);
        if (pid != 0)
        {
            config.processId = pid;
            return true;
        }
    }

    return false;
}

#endif
bool AudioCaptureManager::start (const CaptureConfig& config)
{
    std::lock_guard<std::mutex> lock (controlMutex);
    stopLocked();

#if JUCE_WINDOWS
    if (config.source == CaptureSource::Application && ! ProcessLoopback::isSupported())
    {
        updateStatus (CaptureState::Unsupported,
                      "Application capture is not supported on this Windows build",
                      ProcessLoopback::getUnsupportedMessage()
                          + " System Audio capture remains available.");
        return false;
    }

#endif
    auto normalized = config;
    normalized.destinationSampleRate = normalized.destinationSampleRate > 0
        ? normalized.destinationSampleRate : 48000;
    normalized.requestedCaptureSampleRate = normalized.requestedCaptureSampleRate > 0
        ? normalized.requestedCaptureSampleRate : normalized.destinationSampleRate;
    normalized.bufferMilliseconds = juce::jlimit (20, 250, normalized.bufferMilliseconds);

    setAutoReconnect (normalized.autoReconnect);
    setBufferMilliseconds (normalized.bufferMilliseconds);
    updateTargetFrames (normalized);

    underruns.store (0, std::memory_order_relaxed);
    overruns.store (0, std::memory_order_relaxed);
    droppedFrames.store (0, std::memory_order_relaxed);
    captureSampleRate.store (0, std::memory_order_relaxed);
    updateFormatDescription ({});
    sessionEpoch.fetch_add (1, std::memory_order_acq_rel);

    stopRequested.store (false, std::memory_order_release);
#if JUCE_WINDOWS
    ResetEvent (stopEvent);
    updateStatus (CaptureState::Starting, "Starting capture",
                  normalized.source == CaptureSource::SystemAudio
                      ? "Opening Windows system audio"
                      : "Opening application audio");

#else
    updateStatus (CaptureState::Starting, "Starting capture", "Opening macOS audio");
#endif
    worker = std::thread ([this, normalized]
    {
        workerMain (normalized);
    });

    return true;
}

void AudioCaptureManager::stopLocked()
{
    stopRequested.store (true, std::memory_order_release);

#if JUCE_WINDOWS
    if (stopEvent != nullptr)
        SetEvent (stopEvent);

#endif
    if (worker.joinable())
        worker.join();

    targetFrames.store (0, std::memory_order_release);
    sessionEpoch.fetch_add (1, std::memory_order_acq_rel);
    updateStatus (CaptureState::Idle, "Ready", {});
}

void AudioCaptureManager::stop()
{
    std::lock_guard<std::mutex> lock (controlMutex);
    stopLocked();
}

#if JUCE_WINDOWS
void AudioCaptureManager::workerMain (CaptureConfig config)
{
    nameCaptureThread();

    const auto comResult = CoInitializeEx (nullptr, COINIT_MULTITHREADED);
    const auto shouldUninitialiseCom = SUCCEEDED (comResult);

    DWORD mmcssTask = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW (L"Pro Audio", &mmcssTask);
    if (mmcss == nullptr)
        mmcss = AvSetMmThreadCharacteristicsW (L"Audio", &mmcssTask);

    int retryDelay = 250;

    // The selected playback device is remembered: when it is unplugged the
    // capture falls back to the default device and returns to the selected
    // one as soon as it is available again.
    const auto preferredDeviceId = config.deviceId;
    const auto preferredDeviceName = config.deviceName;
    bool usingFallbackDevice = false;

    while (! stopRequested.load (std::memory_order_acquire))
    {
        if (usingFallbackDevice && AudioDeviceManager::deviceExists (preferredDeviceId))
        {
            config.deviceId = preferredDeviceId;
            config.deviceName = preferredDeviceName;
            usingFallbackDevice = false;
        }

        if (! resolveApplicationProcess (config))
        {
            const auto appName = config.applicationName.isNotEmpty()
                ? config.applicationName : "the selected application";

            if (! autoReconnect.load (std::memory_order_relaxed))
            {
                updateStatus (CaptureState::Error,
                              "Application is not running",
                              "Start " + appName + " and press Start Capture again.");
                break;
            }

            updateStatus (CaptureState::Reconnecting,
                          "Waiting for " + appName,
                          "The application is closed. Capture will resume when it starts.");
            if (waitForStop (retryDelay))
                break;
            retryDelay = std::min (retryDelay * 2, 5000);
            if (! autoReconnect.load (std::memory_order_relaxed))
            {
                updateStatus (CaptureState::Error, "Capture stopped",
                              "Automatic reconnection is off. Press Start Capture to try again.");
                break;
            }
            continue;
        }

        if (config.source == CaptureSource::SystemAudio
            && config.deviceId.isNotEmpty()
            && ! AudioDeviceManager::deviceExists (config.deviceId))
        {
            if (! autoReconnect.load (std::memory_order_relaxed))
            {
                updateStatus (CaptureState::Error,
                              "Playback device unavailable",
                              "Select another playback device and start capture again.");
                break;
            }

            config.deviceId.clear();
            config.deviceName = "Default Windows audio device";
            usingFallbackDevice = true;
            updateStatus (CaptureState::Reconnecting,
                          "Switching to the default device",
                          "The selected playback device is unavailable.");
        }

        std::unique_ptr<IWasapiCaptureSource> source;
        if (config.source == CaptureSource::SystemAudio)
            source = std::make_unique<WasapiLoopback>();
        else
            source = std::make_unique<ProcessLoopback>();

        CaptureOpenRequest request;
        request.deviceId = config.deviceId;
        request.processId = config.processId;
        request.requestedSampleRate = config.requestedCaptureSampleRate;

        juce::String error;
        auto result = source->open (request, stopEvent, error);

        if (FAILED (result))
        {
            if (stopRequested.load (std::memory_order_acquire))
                break;

            if (config.source == CaptureSource::Application
                && ProcessLoopback::isApiUnavailableError (result))
            {
                // The API is missing on this Windows build: retrying cannot help.
                updateStatus (CaptureState::Unsupported,
                              "Application capture is unavailable on this Windows build",
                              error);
                break;
            }

            if (! autoReconnect.load (std::memory_order_relaxed))
            {
                updateStatus (CaptureState::Error, "Unable to start capture", error);
                break;
            }

            updateStatus (CaptureState::Reconnecting,
                          "Capture interrupted",
                          error + ". Retrying in " + juce::String (retryDelay / 1000.0, 1) + " s.");
            if (waitForStop (retryDelay))
                break;
            retryDelay = std::min (retryDelay * 2, 5000);
            if (! autoReconnect.load (std::memory_order_relaxed))
            {
                updateStatus (CaptureState::Error, "Capture stopped",
                              "Automatic reconnection is off. Press Start Capture to try again.");
                break;
            }
            continue;
        }

        const auto* nativeFormat = source->getFormat();
        AudioFormatConverter converter;
        if (nativeFormat == nullptr || ! converter.configure (nativeFormat))
        {
            updateStatus (CaptureState::Error,
                          "Unsupported audio format",
                          "The selected source uses an audio format nBridge cannot convert.");
            break;
        }

        const auto formatInfo = source->getFormatInfo();
        AudioResampler resampler;
        if (! resampler.configure (static_cast<double> (formatInfo.sampleRate),
                                   static_cast<double> (config.destinationSampleRate)))
        {
            updateStatus (CaptureState::Error,
                          "Unsupported sample rate",
                          "The capture or project sample rate is not valid.");
            break;
        }

        captureSampleRate.store (formatInfo.sampleRate, std::memory_order_relaxed);
        updateFormatDescription (sourceFormatDescription (formatInfo)
                               + (resampler.isBypass() ? " (native)" : " (resampled)"));

        result = source->start();
        if (FAILED (result))
        {
            const auto message = WasapiCaptureBase::describeHresult (result);
            if (! autoReconnect.load (std::memory_order_relaxed))
            {
                updateStatus (CaptureState::Error, "Unable to start capture", message);
                break;
            }

            updateStatus (CaptureState::Reconnecting, "Capture interrupted",
                          message + ". Retrying.");
            if (waitForStop (retryDelay))
                break;
            retryDelay = std::min (retryDelay * 2, 5000);
            if (! autoReconnect.load (std::memory_order_relaxed))
            {
                updateStatus (CaptureState::Error, "Capture stopped",
                              "Automatic reconnection is off. Press Start Capture to try again.");
                break;
            }
            continue;
        }

        retryDelay = 250;
        updateStatus (CaptureState::Capturing,
                      config.source == CaptureSource::SystemAudio
                          ? "Capturing system audio" : "Capturing application audio",
                      sourceFormatDescription (formatInfo));

        juce::String failure;
        auto nextProcessCheck = std::chrono::steady_clock::now()
                              + std::chrono::milliseconds (500);

        while (! stopRequested.load (std::memory_order_acquire))
        {
            HANDLE handles[2] { source->eventHandle(), stopEvent };
            if (source->eventHandle() == nullptr)
            {
                failure = "The WASAPI capture event is unavailable";
                break;
            }

            const auto waitResult = WaitForMultipleObjects (2, handles, FALSE, 100);
            if (waitResult == WAIT_OBJECT_0 + 1)
                break;

            if (waitResult == WAIT_FAILED)
            {
                failure = "Waiting for the audio engine failed: "
                        + WasapiCaptureBase::describeHresult (HRESULT_FROM_WIN32 (GetLastError()));
                break;
            }

            bool shouldStop = false;
            while (! stopRequested.load (std::memory_order_acquire))
            {
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                const auto packetResult = source->getNextPacket (data, frames, flags);

                if (packetResult == S_FALSE)
                    break;

                if (FAILED (packetResult))
                {
                    failure = WasapiCaptureBase::describeHresult (packetResult);
                    shouldStop = true;
                    break;
                }

                const auto* stereo = converter.convert (
                    (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 ? nullptr : data, frames);

                uint32_t convertedFrames = 0;
                const auto* resampled = resampler.process (stereo,
                                                           converter.getLastOutputFrames(),
                                                           convertedFrames);

                if (convertedFrames > 0 && resampled != nullptr)
                {
                    const auto written = fifo.write (resampled, convertedFrames);
                    if (written < convertedFrames)
                        reportOverrun (convertedFrames - written);
                }

                const auto releaseResult = source->releasePacket (frames);
                if (FAILED (releaseResult))
                {
                    failure = WasapiCaptureBase::describeHresult (releaseResult);
                    shouldStop = true;
                    break;
                }
            }

            if (shouldStop)
                break;

            const auto now = std::chrono::steady_clock::now();
            if (now >= nextProcessCheck)
            {
                nextProcessCheck = now + std::chrono::milliseconds (500);
                if (usingFallbackDevice && preferredDeviceId.isNotEmpty()
                    && autoReconnect.load (std::memory_order_relaxed)
                    && AudioDeviceManager::deviceExists (preferredDeviceId))
                {
                    failure = "The selected playback device is available again";
                    break;
                }

                if (! source->isSourceAlive())
                {
                    failure = config.source == CaptureSource::Application
                        ? "The selected application closed"
                        : "The playback device was disconnected or the default device changed";
                    break;
                }
            }
        }

        source->stop();

        if (stopRequested.load (std::memory_order_acquire))
            break;

        if (failure.isEmpty())
            failure = "The audio source stopped unexpectedly";

        if (! autoReconnect.load (std::memory_order_relaxed))
        {
            updateStatus (CaptureState::Error, "Capture stopped", failure);
            break;
        }

        updateStatus (CaptureState::Reconnecting, "Reconnecting", failure);
        if (waitForStop (retryDelay))
            break;
        retryDelay = std::min (retryDelay * 2, 5000);

        if (! autoReconnect.load (std::memory_order_relaxed))
        {
            updateStatus (CaptureState::Error, "Capture stopped",
                          "Automatic reconnection is off. Press Start Capture to try again.");
            break;
        }
    }

    if (mmcss != nullptr)
        AvRevertMmThreadCharacteristics (mmcss);

    if (shouldUninitialiseCom)
        CoUninitialize();

    if (stopRequested.load (std::memory_order_acquire))
        updateStatus (CaptureState::Idle, "Ready", {});
}
#endif
} // namespace nbridge
