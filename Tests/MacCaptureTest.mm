#include "Audio/AudioCaptureManager.h"
#include "Windows/ApplicationEnumerator.h"
#import <CoreGraphics/CoreGraphics.h>
#include <juce_events/juce_events.h>
#include <iostream>
#include <cmath>
#include <unistd.h>
#include "MacSignalProbe.h"

int main (int argc, char** argv)
{
    @autoreleasepool
    {
        juce::ScopedJuceInitialiser_GUI gui;
        nbridge::AudioCaptureManager engine;
        const auto apps = nbridge::ApplicationEnumerator::enumerateAudioApplications();
        for (const auto& app : apps)
            if (app.pid == static_cast<uint32_t> (getpid())) return 1;

        // Never prompt on a shared runner or save audio to disk.
        if (! CGPreflightScreenCaptureAccess())
        {
            std::cout << "SKIP: the runner does not have Screen Recording permission.\n";
            return argc == 1 ? 0 : 5;
        }
        if (argc > 1) return nbridge_test::probe (engine, argc, argv);
        nbridge::CaptureConfig config;
        config.autoReconnect = false;
        for (int attempt = 0; attempt < 2; ++attempt)
        {
            if (! engine.start (config)) return 2;
            float data[1024] {};
            uint32_t frames = 0;
            for (int i = 0; i < 500 && frames < 4800 && engine.isActive(); ++i)
            {
                juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
                const auto n = engine.getFifo().read (data, 512);
                for (uint32_t j = 0; j < n * 2; ++j)
                    if (! std::isfinite (data[j])) return 3;
                frames += n;
            }
            engine.stop();
            engine.getFifo().snapToWriter();
            if (engine.isActive() || frames < 4800) return 4;
        }
        std::cout << "ScreenCaptureKit returned finite frames on two starts. Signal not verified.\n";
    }
    return 0;
}
