#include "Audio/AudioCaptureManager.h"
#include "Audio/ProcessLoopback.h"
#include "Windows/ApplicationEnumerator.h"
#include "Windows/AudioDeviceManager.h"
#include "Windows/WinHeaders.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <vector>

namespace
{
bool waitForState (nbridge::AudioCaptureManager& manager,
                   nbridge::CaptureState target,
                   int timeoutMilliseconds)
{
    const auto start = juce::Time::currentTimeMillis();

    while (juce::Time::currentTimeMillis() - start < timeoutMilliseconds)
    {
        const auto state = manager.getState();
        if (state == target)
            return true;

        if (state == nbridge::CaptureState::Error
            || state == nbridge::CaptureState::Unsupported)
            return false;

        juce::Thread::sleep (20);
    }

    return false;
}

void printStatus (nbridge::AudioCaptureManager& manager, const char* prefix)
{
    const auto status = manager.getStatus();
    const auto stats = manager.getStatistics();

    std::cout << prefix << ": " << nbridge::captureStateName (status.state)
              << " | " << status.message;
    if (status.detail.isNotEmpty())
        std::cout << " (" << status.detail << ")";
    std::cout << " | format: " << (stats.captureFormat.isEmpty() ? "none" : stats.captureFormat)
              << " | fifo: " << stats.fifoFrames
              << " | underruns: " << stats.underruns
              << " | overruns: " << stats.overruns << "\n";
}
} // namespace

int main (int argc, char** argv)
{
    // Optional controlled application probe:
    // nBridgeCaptureTest.exe <pid> <executable-path> <duration-seconds>
    const auto manualPid = argc > 1 ? static_cast<uint32_t> (std::strtoul (argv[1], nullptr, 10)) : 0u;
    const auto manualPath = argc > 2 ? juce::String::fromUTF8 (argv[2]) : juce::String();
    const auto manualSeconds = argc > 3 ? std::max (1, std::atoi (argv[3])) : (manualPid != 0 ? 10 : 0);
    const auto manualApplication = manualPid != 0;

    std::cout << "Windows build: " << nbridge::ProcessLoopback::getWindowsBuildNumber()
              << ", application capture: "
              << (nbridge::ProcessLoopback::isDocumentedSupported() ? "documented"
                  : nbridge::AudioCaptureManager::isApplicationCaptureSupported() ? "experimental attempt"
                                                                                 : "unsupported")
              << "\n";

    const auto devices = nbridge::AudioDeviceManager::enumeratePlaybackDevices();
    std::cout << "Playback devices: " << devices.size() << "\n";

    for (const auto& device : devices)
    {
        std::cout << "  - " << device.name
                  << (device.isDefault ? " [default]" : "")
                  << " | " << device.detail << "\n";
    }

    if (devices.empty())
    {
        std::cout << "SKIP: no active Windows playback device is available\n";
        return 2;
    }

    // Application loopback is only expected to fail on builds below 19041 (attempted from 19041, documented from 20348).
    if (! nbridge::AudioCaptureManager::isApplicationCaptureSupported())
    {
        nbridge::AudioCaptureManager applicationManager;
        nbridge::CaptureConfig config;
        config.source = nbridge::CaptureSource::Application;
        config.processId = static_cast<uint32_t> (GetCurrentProcessId());
        config.destinationSampleRate = 48000;
        config.requestedCaptureSampleRate = 48000;

        const auto started = applicationManager.start (config);
        if (started || applicationManager.getState() != nbridge::CaptureState::Unsupported)
        {
            printStatus (applicationManager, "FAIL: application capture on an unsupported build");
            applicationManager.stop();
            return 1;
        }

        printStatus (applicationManager, "Application capture correctly reports unsupported");
    }
    else
    {
        std::vector<nbridge::ApplicationInfo> applications;
        if (! manualApplication)
        {
            applications = nbridge::ApplicationEnumerator::enumerateAudioApplications();
            std::cout << "Applications with audio sessions: " << applications.size() << "\n";
        }

        nbridge::ApplicationInfo application;
        if (manualApplication)
        {
            application.pid = manualPid;
            application.name = "Controlled tone helper";
            application.executablePath = manualPath;
        }
        else if (! applications.empty())
        {
            application = applications.front();
        }

        if (application.pid == 0)
        {
            std::cout << "SKIP: no separate application is available for the loopback probe\n";
        }
        else
        {
            std::cout << "Application probe: " << application.name
                      << " (PID " << application.pid << ")\n";

            nbridge::AudioCaptureManager applicationManager;
            nbridge::CaptureConfig config;
            config.source = nbridge::CaptureSource::Application;
            config.processId = application.pid;
            config.applicationName = application.name;
            config.executablePath = application.executablePath;
            config.destinationSampleRate = 48000;
            config.requestedCaptureSampleRate = 48000;
            config.autoReconnect = manualApplication;

            const auto started = applicationManager.start (config);
            if (started && waitForState (applicationManager, nbridge::CaptureState::Capturing, 20000))
            {
                uint64_t received = 0;
                float peak = 0.0f;
                std::vector<float> packet (1024 * 2);
                const auto durationMs = manualApplication ? manualSeconds * 1000 : 5000;
                const auto deadline = juce::Time::currentTimeMillis() + durationMs;
                auto shownState = applicationManager.getState();

                while (juce::Time::currentTimeMillis() < deadline
                       && (manualApplication || received < 4800))
                {
                    const auto currentState = applicationManager.getState();
                    if (currentState != shownState)
                    {
                        shownState = currentState;
                        printStatus (applicationManager, "Application state");
                    }

                    const auto got = applicationManager.getFifo().read (packet.data(), 1024);
                    received += got;
                    for (uint32_t i = 0; i < got * 2; ++i)
                        peak = std::max (peak, std::abs (packet[i]));
                    if (got == 0)
                        juce::Thread::sleep (5);
                }

                printStatus (applicationManager, "Application capture");
                const auto finalState = applicationManager.getState();
                std::cout << "  received " << received << " frames, peak " << peak << "\n";
                applicationManager.stop();
                if (received < 4800 || (manualApplication && finalState != nbridge::CaptureState::Capturing))
                {
                    std::cout << "FAIL: application capture did not deliver frames or reconnect\n";
                    return 1;
                }
            }
            else
            {
                printStatus (applicationManager, "Application capture probe");
                const auto resultState = applicationManager.getState();
                applicationManager.stop();

                // Builds before 20348 are explicitly experimental: an API-missing
                // result must be clean Unsupported, never an endless retry loop.
                if (manualApplication || nbridge::ProcessLoopback::isDocumentedSupported()
                    || resultState != nbridge::CaptureState::Unsupported)
                {
                    std::cout << "FAIL: application capture probe did not start or fail cleanly\n";
                    return 1;
                }

                std::cout << "Experimental application capture is unavailable on this build; continuing\n";
            }
        }
    }

    for (const int rate : { 48000, 44100 })
    {
        nbridge::AudioCaptureManager manager;

        nbridge::CaptureConfig config;
        config.source = nbridge::CaptureSource::SystemAudio;
        config.destinationSampleRate = rate;
        config.requestedCaptureSampleRate = rate;
        config.bufferMilliseconds = 60;
        config.autoReconnect = true;

        if (! manager.start (config))
        {
            printStatus (manager, "FAIL: capture did not start");
            return 1;
        }

        if (! waitForState (manager, nbridge::CaptureState::Capturing, 10000))
        {
            printStatus (manager, "FAIL: capture did not reach the Capturing state");
            manager.stop();
            return 1;
        }

        const auto requiredFrames = static_cast<uint64_t> (rate / 10); // 100 ms
        uint64_t received = 0;
        std::vector<float> packet (1024 * 2);
        const auto deadline = juce::Time::currentTimeMillis() + 5000;

        while (received < requiredFrames && juce::Time::currentTimeMillis() < deadline)
        {
            const auto got = manager.getFifo().read (packet.data(), 1024);
            received += got;

            if (got == 0)
                juce::Thread::sleep (5);
        }

        printStatus (manager, "Capture");
        std::cout << "  received " << received << " frames at " << rate << " Hz\n";

        manager.stop();

        if (manager.getState() != nbridge::CaptureState::Idle)
        {
            printStatus (manager, "FAIL: capture did not stop cleanly");
            return 1;
        }

        if (received < requiredFrames)
        {
            std::cout << "FAIL: expected at least " << requiredFrames
                      << " frames, received " << received << "\n";
            return 1;
        }
    }

    std::cout << "All nBridge live capture tests passed\n";
    return 0;
}
