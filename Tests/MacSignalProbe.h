#pragma once
#include <algorithm>
#include <complex>
#include <iomanip>
#include <numbers>
#include <vector>

namespace nbridge_test
{
constexpr int block = 4800; // 100 ms at 48 kHz, whole cycles at both test frequencies.

inline double amplitude (const float* stereo, int channel, int hz)
{
    std::complex<double> sum {};
    for (int i = 0; i < block; ++i)
    {
        const double phase = 2.0 * std::numbers::pi * i / block;
        const double taper = 1.0 - std::cos (phase);
        sum += stereo[2 * i + channel] * taper * std::polar (1.0, -phase * hz / 10.0);
    }
    return 2.0 * std::abs (sum) / block;
}

inline double db (double value) { return 20.0 * std::log10 (std::max (value, 1.0e-6)); }

inline bool measure (nbridge::AudioCaptureManager& engine, const char* label,
                     unsigned expected, const nbridge::ApplicationInfo* app = nullptr)
{
    nbridge::CaptureConfig cfg;
    cfg.autoReconnect = false;
    cfg.requestedCaptureSampleRate = cfg.destinationSampleRate = 48000;
    if (app)
    {
        cfg.source = nbridge::CaptureSource::Application;
        cfg.processId = app->pid;
        cfg.executablePath = app->executablePath;
        cfg.applicationName = app->name;
    }
    if (! engine.start (cfg)) return false;
    constexpr int frames = 15 * block;
    std::vector<float> data (frames * 2);
    int read = 0;
    const auto until = juce::Time::getMillisecondCounterHiRes() + 12000;
    while (engine.isActive() && read < frames && juce::Time::getMillisecondCounterHiRes() < until)
    {
        juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
        read += static_cast<int> (engine.getFifo().read (data.data() + 2 * read, frames - read));
    }
    const auto status = engine.getStatus();
    const auto stats = engine.getStatistics();
    engine.stop();
    engine.getFifo().snapToWriter();
    std::cout << label << " frames=" << read << " rate=" << stats.captureSampleRate
              << " dropped=" << stats.droppedFrames << " status=" << status.message << std::endl;
    if (read != frames || engine.isActive() || stats.droppedFrames != 0
        || ! std::all_of (data.begin(), data.end(), [] (float v) { return std::isfinite (v); }))
        return false;

    bool passed = true;
    for (int ch = 0; ch < 2; ++ch)
    {
        int good = 0;
        double a[10], b[10];
        for (int i = 0; i < 10; ++i)
        {
            const auto* samples = data.data() + (5 + i) * block * 2;
            a[i] = db (amplitude (samples, ch, 440));
            b[i] = db (amplitude (samples, ch, 1000));
            if (expected == 0) good += a[i] < -65 && b[i] < -65;
            if (expected == 1) good += a[i] > -50 && b[i] < a[i] - 40;
            if (expected == 2) good += b[i] > -50 && a[i] < b[i] - 40;
            if (expected == 3) good += a[i] > -50 && b[i] > -50;
        }
        std::sort (a, a + 10);
        std::sort (b, b + 10);
        std::cout << label << (ch ? " R" : " L") << std::fixed << std::setprecision (1)
                  << " 440Hz=" << (a[4] + a[5]) * 0.5 << " 1000Hz=" << (b[4] + b[5]) * 0.5
                  << " dBFS good=" << good << "/10" << std::endl;
        passed &= good >= 9;
    }
    return passed;
}

inline int probe (nbridge::AudioCaptureManager& engine, int argc, char** argv)
{
    if (argc == 2 && juce::String (argv[1]) == "--quiet")
        return measure (engine, "Stopped", 0) ? 0 : 6;
    if (argc != 4 || juce::String (argv[1]) != "--signals") return 7;
    const auto idA = static_cast<uint32_t> (std::atoi (argv[2]));
    const auto idB = static_cast<uint32_t> (std::atoi (argv[3]));
    nbridge::ApplicationInfo a, b;
    for (int i = 0; i < 50 && (! a.pid || ! b.pid); ++i)
    {
        juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
        for (const auto& app : nbridge::ApplicationEnumerator::enumerateAudioApplications())
        {
            if (app.pid == idA) a = app;
            if (app.pid == idB) b = app;
        }
    }
    bool ok = measure (engine, "System", 3);
    if (! a.pid || ! b.pid || a.executablePath == b.executablePath)
    {
        std::cerr << "Test apps not independently selectable: " << a.pid << ", " << b.pid << std::endl;
        return 8;
    }
    ok &= measure (engine, "Only440", 1, &a);
    ok &= measure (engine, "Only1000", 2, &b);
    ok &= measure (engine, "SystemAgain", 3);
    return ok ? 0 : 9;
}
}
