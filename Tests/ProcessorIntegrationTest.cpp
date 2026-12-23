#include "PluginProcessor.h"
#include "MediaTools/MediaJobService.h"
#include "PluginEditor.h"
#include "Windows/ApplicationEnumerator.h"
#include "UI/Theme.h"
#include "UserSettings.h"

#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <memory>
#include <thread>

namespace
{
bool waitForCapturing (nbridge::NBridgeAudioProcessor& processor, int timeoutMilliseconds)
{
    const auto deadline = juce::Time::currentTimeMillis() + timeoutMilliseconds;

    while (juce::Time::currentTimeMillis() < deadline)
    {
        const auto state = processor.getCaptureState();

        if (state == nbridge::CaptureState::Capturing)
            return true;

        if (state == nbridge::CaptureState::Error
            || state == nbridge::CaptureState::Unsupported)
            return false;

        juce::Thread::sleep (20);
    }

    return false;
}

bool blockIsFinite (const juce::AudioBuffer<float>& buffer)
{
    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
            if (! std::isfinite (buffer.getSample (channel, sample)))
                return false;

    return true;
}

bool blockIsSilent (const juce::AudioBuffer<float>& buffer)
{
    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
            if (buffer.getSample (channel, sample) != 0.0f)
                return false;

    return true;
}

juce::Component* findComponentByID (juce::Component* root, const juce::String& id)
{
    if (root == nullptr)
        return nullptr;

    if (root->getComponentID() == id)
        return root;

    for (auto* child : root->getChildren())
        if (auto* found = findComponentByID (child, id))
            return found;

    return nullptr;
}

juce::MouseEvent makeClick (juce::Component* component, juce::Point<float> position,
                            juce::ModifierKeys modifiers = {})
{
    const auto now = juce::Time::getCurrentTime();
    return { juce::Desktop::getInstance().getMainMouseSource(), position, modifiers,
             1.0f, 0.0f, 0.0f, 0.0f, 0.0f, component, component,
             now, position, now, 1, false };
}

juce::uint64 imageHash (const juce::Image& image)
{
    if (! image.isValid())
        return 0;

    const juce::Image::BitmapData data (image, 0, 0, image.getWidth(), image.getHeight());
    juce::uint64 hash = 1469598103934665603ULL;
    for (int y = 0; y < image.getHeight(); ++y)
        for (int x = 0; x < image.getWidth(); ++x)
        {
            hash ^= static_cast<juce::uint64> (data.getPixelColour (x, y).getARGB());
            hash *= 1099511628211ULL;
        }
    return hash;
}

bool saveEditorSnapshot (juce::AudioProcessorEditor& editor, const juce::String& filename)
{
    const auto image = editor.createComponentSnapshot (editor.getLocalBounds(), true, 2.0f);
    if (! image.isValid())
        return false;

    const auto output = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                            .getParentDirectory().getChildFile (filename);
    output.deleteFile();
    juce::PNGImageFormat png;
    const auto stream = output.createOutputStream();
    if (stream == nullptr)
        return false;

    const auto written = png.writeImageToStream (image, *stream);
    stream->flush();
    std::cout << "Editor snapshot: " << output.getFullPathName() << "\n";
    return written;
}
// Local chunked response used to prove that a processor-owned download keeps
// running after its editor has been destroyed.
class EditorDownloadServer
{
public:
    EditorDownloadServer()
    {
        payload.setSize (2 * 1024 * 1024);
        for (int candidate = 46100; candidate < 46200 && port == 0; ++candidate)
            if (listener.createListener (candidate, "127.0.0.1"))
                port = candidate;

        if (port > 0)
        {
            worker = std::thread ([this] { serve(); });
            std::this_thread::sleep_for (std::chrono::milliseconds (20));
        }
    }

    ~EditorDownloadServer()
    {
        stop.store (true);
        listener.close();
        if (worker.joinable())
            worker.join();
    }

    bool isOk() const noexcept { return port > 0; }
    juce::String url() const
    {
        return "http://127.0.0.1:" + juce::String (port) + "/background.mp3";
    }

    static bool writeAll (juce::StreamingSocket& socket, const char* data, int size)
    {
        int sent = 0;
        while (sent < size)
        {
            const auto written = socket.write (data + sent, size - sent);
            if (written < 0)
                return false;
            if (written == 0)
            {
                if (! socket.waitUntilReady (false, 2000))
                    return false;
                continue;
            }
            sent += written;
        }
        return true;
    }

    void serve()
    {
        std::unique_ptr<juce::StreamingSocket> client (listener.waitForNextConnection());
        if (client == nullptr)
            return;

        const auto header = "HTTP/1.1 200 OK\r\nContent-Type: audio/mpeg\r\nContent-Length: "
                          + juce::String (static_cast<juce::int64> (payload.getSize()))
                          + "\r\nConnection: close\r\n\r\n";
        if (! writeAll (*client, header.toRawUTF8(), header.getNumBytesAsUTF8()))
            return;

        const auto* data = static_cast<const char*> (payload.getData());
        constexpr size_t chunk = 16 * 1024;
        for (size_t offset = 0; offset < payload.getSize() && ! stop.load(); offset += chunk)
        {
            const auto count = static_cast<int> (juce::jmin (chunk, payload.getSize() - offset));
            if (! writeAll (*client, data + offset, count))
                break;
            std::this_thread::sleep_for (std::chrono::milliseconds (25));
        }
        std::this_thread::sleep_for (std::chrono::milliseconds (500));
    }

private:
    juce::StreamingSocket listener;
    juce::MemoryBlock payload;
    int port = 0;
    std::atomic<bool> stop { false };
    std::thread worker;
};
} // namespace

int main()
{
    // Keep global preference tests isolated from the real user profile.
    const auto testSettings = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                  .getChildFile ("nBridgeUserSettings-test.xml");
    testSettings.deleteFile();
#ifdef _WIN32
    _putenv_s ("NBRIDGE_USER_SETTINGS_FILE", testSettings.getFullPathName().toRawUTF8());
#else
    setenv ("NBRIDGE_USER_SETTINGS_FILE", testSettings.getFullPathName().toRawUTF8(), 1);
#endif

    juce::ScopedJuceInitialiser_GUI juceInitialiser;

    if (const auto* duration = std::getenv ("NBRIDGE_PROFILE_SECONDS"))
    {
        using Clock = std::chrono::steady_clock;
        const int seconds = std::clamp (std::atoi (duration), 5, 3600);
        std::vector<std::unique_ptr<nbridge::NBridgeAudioProcessor>> processors;
        juce::AudioBuffer<float> audio (2, 512);
        juce::MidiBuffer events;
        auto cpu = [] {
            FILETIME creation{}, end{}, kernel{}, user{};
            GetProcessTimes (GetCurrentProcess(), &creation, &end, &kernel, &user);
            auto ticks = [] (FILETIME t) { return (uint64_t (t.dwHighDateTime) << 32) + t.dwLowDateTime; };
            return (ticks (kernel) + ticks (user)) * 1.0e-7;
        };
        for (int count : { 1, 3 })
        {
            while (int (processors.size()) < count)
            {
                auto& p = processors.emplace_back (std::make_unique<nbridge::NBridgeAudioProcessor>());
                p->prepareToPlay (48000, 512);
                if (! p->startCapture() || ! waitForCapturing (*p, 10000)) return 2;
            }
            for (int phase = 0; phase < 2; ++phase)
            {
                const auto begin = Clock::now();
                const auto initial = cpu();
                double callback = 0;
                int blocks = 0;
                while (Clock::now() - begin < std::chrono::seconds (phase ? seconds : 2))
                {
                    const auto t = Clock::now();
                    for (auto& p : processors) p->processBlock (audio, events);
                    callback += std::chrono::duration<double> (Clock::now() - t).count();
                    std::this_thread::sleep_until (begin + std::chrono::microseconds (++blocks * 512000000LL / 48000));
                }
                if (! phase) continue;
                auto used = cpu() - initial;
                PROCESS_MEMORY_COUNTERS_EX info{};
                if (! GetProcessMemoryInfo (GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*> (&info), sizeof (info))) return 3;
                std::cout << count << " instances: CPU% " << used * 100 / seconds
                          << " private MiB " << info.PrivateUsage / 1048576.0
                          << " working MiB " << info.WorkingSetSize / 1048576.0
                          << " us/callback " << callback * 1e6 / (blocks * count) << std::endl;
                for (auto& p : processors)
                    if (p->getCaptureState() != nbridge::CaptureState::Capturing) return 4;
            }
        }
        for (auto& p : processors) p->stopCapture();
        return 0;
    }

    nbridge::NBridgeAudioProcessor processor;

    if (processor.getTotalNumInputChannels() != 2
        || processor.getTotalNumOutputChannels() != 2)
    {
        std::cout << "FAIL: expected a 2-in/2-out bus layout, got "
                  << processor.getTotalNumInputChannels() << " in / "
                  << processor.getTotalNumOutputChannels() << " out\n";
        return 1;
    }

    if (processor.getBusCount (false) != 1)
    {
        std::cout << "FAIL: the plugin must expose only the main stereo output\n";
        return 1;
    }

    processor.prepareToPlay (48000.0, 512);

    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;

    // Not capturing: host input must never leak through the bridge.
    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
            buffer.setSample (channel, sample, 0.75f);

    processor.processBlock (buffer, midi);

    if (! blockIsFinite (buffer) || ! blockIsSilent (buffer))
    {
        std::cout << "FAIL: idle processing did not replace host input with silence\n";
        return 1;
    }

    if (! processor.startCapture())
    {
        const auto status = processor.getCaptureStatus();
        std::cout << "FAIL: startCapture() returned false: "
                  << status.message << "\n";
        return 1;
    }

    if (! waitForCapturing (processor, 10000))
    {
        const auto status = processor.getCaptureStatus();
        std::cout << "FAIL: capture never reached the Capturing state: "
                  << nbridge::captureStateName (status.state) << " | "
                  << status.message << "\n";
        processor.stopCapture();
        return 1;
    }

    if (! processor.isCaptureActive())
    {
        std::cout << "FAIL: isCaptureActive() is false while Capturing\n";
        processor.stopCapture();
        return 1;
    }

    // Consume at the same rate as a 48 kHz host. Sleeping for an arbitrary
    // fixed interval made this test ask for more than two seconds of audio in
    // less than half a second and reported unavoidable, artificial underruns.
    const auto blockDuration = std::chrono::duration<double> (
        static_cast<double> (buffer.getNumSamples()) / 48000.0);
    auto nextBlock = std::chrono::steady_clock::now();
    float startupPeak = 0.0f;
    int firstNonSilentBlock = -1;

    for (int block = 0; block < 200; ++block)
    {
        buffer.clear();
        midi.clear();
        processor.processBlock (buffer, midi);

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            startupPeak = std::max (startupPeak, buffer.getMagnitude (channel, 0, buffer.getNumSamples()));
        if (startupPeak > 0.0f && firstNonSilentBlock < 0)
            firstNonSilentBlock = block;

        if (! blockIsFinite (buffer))
        {
            std::cout << "FAIL: processBlock produced a non-finite sample at block "
                      << block << "\n";
            processor.stopCapture();
            return 1;
        }

        nextBlock += std::chrono::duration_cast<std::chrono::steady_clock::duration> (blockDuration);
        std::this_thread::sleep_until (nextBlock);
    }

    const auto stats = processor.getCaptureStatistics();
    std::cout << "Capture format: "
              << (stats.captureFormat.isEmpty() ? "none" : stats.captureFormat)
              << ", underruns: " << stats.underruns
              << ", overruns: " << stats.overruns
              << ", startup peak: " << startupPeak
              << ", first non-silent block: " << firstNonSilentBlock << "\n";

    if (stats.underruns > 2 || stats.overruns != 0)
    {
        std::cout << "FAIL: realtime-paced processing was not stream-stable\n";
        processor.stopCapture();
        return 1;
    }

    // FL Studio can change both the project rate and the delivered block size.
    // prepareToPlay must restart an active WASAPI stream at the new rate.
    processor.prepareToPlay (44100.0, 256);
    if (! waitForCapturing (processor, 10000))
    {
        std::cout << "FAIL: capture did not restart after a host sample-rate change\n";
        processor.stopCapture();
        return 1;
    }

    static constexpr int blockSizes[] { 64, 127, 512, 31, 1024, 256, 73, 384 };
    int processedFrames = 0;
    int blockIndex = 0;
    nextBlock = std::chrono::steady_clock::now();

    while (processedFrames < 44100)
    {
        const auto frames = std::min (blockSizes[blockIndex % std::size (blockSizes)],
                                      44100 - processedFrames);
        buffer.setSize (2, frames, false, false, true);
        processor.processBlock (buffer, midi);

        if (! blockIsFinite (buffer))
        {
            std::cout << "FAIL: variable-block processing produced a non-finite sample\n";
            processor.stopCapture();
            return 1;
        }

        processedFrames += frames;
        ++blockIndex;
        nextBlock += std::chrono::duration_cast<std::chrono::steady_clock::duration> (
            std::chrono::duration<double> (static_cast<double> (frames) / 44100.0));
        std::this_thread::sleep_until (nextBlock);
    }

    const auto variableStats = processor.getCaptureStatistics();
    std::cout << "44.1 kHz variable blocks: underruns: " << variableStats.underruns
              << ", overruns: " << variableStats.overruns << "\n";

    if (variableStats.outputSampleRate != 44100
        || variableStats.underruns > 2 || variableStats.overruns != 0)
    {
        std::cout << "FAIL: variable-block/sample-rate processing was not stream-stable\n";
        processor.stopCapture();
        return 1;
    }

    processor.stopCapture();

    if (processor.getCaptureState() != nbridge::CaptureState::Idle)
    {
        std::cout << "FAIL: capture did not stop cleanly\n";
        return 1;
    }

    // Stop -> Start, source switching and gain changes must not depend on one
    // another. Peaks are logged because a live source can legitimately be silent.
    buffer.setSize (2, 512, false, false, true);
    const auto runLiveBlocks = [&] (int blocks, double sampleRate)
    {
        float peak = 0.0f;
        auto next = std::chrono::steady_clock::now();
        for (int block = 0; block < blocks; ++block)
        {
            buffer.clear();
            processor.processBlock (buffer, midi);
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                peak = std::max (peak, buffer.getMagnitude (channel, 0, buffer.getNumSamples()));
            next += std::chrono::duration_cast<std::chrono::steady_clock::duration> (
                std::chrono::duration<double> (buffer.getNumSamples() / sampleRate));
            std::this_thread::sleep_until (next);
        }
        return peak;
    };

    if (! processor.startCapture() || ! waitForCapturing (processor, 10000))
    {
        std::cout << "FAIL: System Audio did not restart without a gain change\n";
        return 1;
    }
    std::cout << "System Audio restart peak (no gain change): "
              << runLiveBlocks (80, 44100.0) << "\n";
    processor.stopCapture();

    // Auto-reconnect OFF must leave a failed capture stopped; switching it ON
    // resumes capture. The saved device here does not exist, so the ON path
    // exercises the default-device fallback as well.
    {
        processor.setSourceMode (nbridge::CaptureSource::SystemAudio);
        processor.setSystemDevice ("{nbridge-test-missing-device}", "Missing device");
        processor.setAutoReconnect (false);
        processor.startCapture();

        bool reachedError = false;
        const auto errorDeadline = juce::Time::currentTimeMillis() + 5000;
        while (juce::Time::currentTimeMillis() < errorDeadline)
        {
            if (processor.getCaptureState() == nbridge::CaptureState::Error)
            {
                reachedError = true;
                break;
            }
            juce::Thread::sleep (20);
        }

        if (! reachedError)
        {
            std::cout << "FAIL: a missing playback device did not stop with reconnect off\n";
            return 1;
        }

        juce::Thread::sleep (600);
        if (processor.getCaptureState() != nbridge::CaptureState::Error)
        {
            std::cout << "FAIL: capture retried while auto-reconnect was off\n";
            return 1;
        }

        processor.setAutoReconnect (true);
        if (! waitForCapturing (processor, 10000))
        {
            std::cout << "FAIL: enabling auto-reconnect did not resume capture from Error\n";
            processor.stopCapture();
            return 1;
        }

        processor.stopCapture();
        processor.setSystemDevice ({}, {});
        processor.setAutoReconnect (true);
    }

    const auto applications = nbridge::ApplicationEnumerator::enumerateAudioApplications();
    const auto selected = std::find_if (applications.begin(), applications.end(),
                                        [] (const nbridge::ApplicationInfo& app)
                                        {
                                            return app.hasActiveAudio && app.pid != 0;
                                        });
    if (selected != applications.end()
        && nbridge::AudioCaptureManager::isApplicationCaptureSupported())
    {
        processor.setApplication (*selected);
        processor.setSourceMode (nbridge::CaptureSource::Application);
        if (! processor.startCapture() || ! waitForCapturing (processor, 10000))
        {
            std::cout << "FAIL: Application capture did not start without a gain change\n";
            return 1;
        }

        const auto applicationPeak = runLiveBlocks (80, 44100.0);
        const auto beforeGain = processor.getCaptureStatistics();
        if (auto* gain = processor.apvts.getParameter ("gain"))
            gain->setValueNotifyingHost (gain->convertTo0to1 (0.5f));
        runLiveBlocks (20, 44100.0);

        const auto afterGain = processor.getCaptureStatistics();
        std::cout << "Application startup peak (no gain change, " << selected->name << "): "
                  << applicationPeak << "\n";
        if (processor.getCaptureState() != nbridge::CaptureState::Capturing
            || afterGain.underruns > beforeGain.underruns + 2
            || afterGain.overruns != 0)
        {
            std::cout << "FAIL: changing gain interrupted Application capture\n";
            processor.stopCapture();
            return 1;
        }
        processor.stopCapture();
    }

    // Settings persistence round trip.
    processor.setSourceMode (nbridge::CaptureSource::SystemAudio);
    processor.setRequestedCaptureSampleRate (48000);
    processor.setBufferMilliseconds (80);
    processor.setAutoReconnect (false);
    processor.setSystemDevice ("", "Default output");

    if (auto* gain = processor.apvts.getParameter ("gain"))
        gain->setValueNotifyingHost (gain->convertTo0to1 (-6.0f));
    if (processor.apvts.getParameter ("mute") != nullptr)
    {
        std::cout << "FAIL: the removed MUTE parameter still exists\n";
        return 1;
    }

    juce::MemoryBlock state;
    processor.getStateInformation (state);

    nbridge::NBridgeAudioProcessor restored;
    restored.setStateInformation (state.getData(), static_cast<int> (state.getSize()));

    if (std::abs (restored.getCurrentGainDb() + 6.0f) > 0.11f)
    {
        std::cout << "FAIL: gain was not restored, got "
                  << restored.getCurrentGainDb() << " dB\n";
        return 1;
    }

    if (restored.getAutoReconnect())
    {
        std::cout << "FAIL: auto-reconnect was not restored\n";
        return 1;
    }

    if (restored.getDeviceName() != "Default output")
    {
        std::cout << "FAIL: device name was not restored\n";
        return 1;
    }

    if (restored.getRequestedCaptureSampleRate() != 48000
        || restored.getBufferMilliseconds() != 80)
    {
        std::cout << "FAIL: capture rate or buffer size was not restored, got "
                  << restored.getRequestedCaptureSampleRate() << " Hz / "
                  << restored.getBufferMilliseconds() << " ms\n";
        return 1;
    }

    // A restored project must also start capturing without touching Gain.
    restored.prepareToPlay (48000.0, 512);
    if (! restored.startCapture() || ! waitForCapturing (restored, 10000))
    {
        std::cout << "FAIL: restored project did not start capture without a gain change\n";
        restored.stopCapture();
        return 1;
    }
    buffer.setSize (2, 512, false, false, true);
    for (int block = 0; block < 30; ++block)
    {
        buffer.clear();
        restored.processBlock (buffer, midi);
        if (! blockIsFinite (buffer))
        {
            std::cout << "FAIL: restored project produced invalid audio\n";
            restored.stopCapture();
            return 1;
        }
        juce::Thread::sleep (10);
    }
    restored.stopCapture();

    restored.apvts.state.setProperty ("uiWidth", 420, nullptr);
    restored.apvts.state.setProperty ("uiHeight", 640, nullptr);
    if (auto* restoredEditor = restored.createEditor())
    {
        const auto restoredSizeIsCorrect = restoredEditor->getWidth() == 420
                                        && restoredEditor->getHeight() == 640;
        delete restoredEditor;
        if (! restoredSizeIsCorrect)
        {
            std::cout << "FAIL: editor size was not restored\n";
            return 1;
        }
    }

    if (! nbridge::theme::hasEmbeddedFont())
    {
        std::cout << "FAIL: embedded Google Sans Flex was not loaded\n";
        return 1;
    }

    const auto regularFont = nbridge::theme::font (16.0f);
    const auto boldFont = nbridge::theme::font (16.0f, true);
    std::cout << "Fonts: " << regularFont.getTypefaceName()
              << " / " << boldFont.getTypefaceName() << "\n";
    if (! regularFont.getTypefaceName().contains ("Google Sans Flex")
        || ! boldFont.getTypefaceName().contains ("Google Sans Flex")
        || juce::GlyphArrangement::getStringWidth (
               regularFont, juce::String ("0.0 dB ")
               + juce::String::charToString ((juce::juce_wchar) 0x00B7)) <= 0.0f)
    {
        std::cout << "FAIL: embedded font metrics or glyphs are invalid\n";
        return 1;
    }

    // Global preferences may carry another size; pin this project's expected
    // size before opening the editor.
    processor.apvts.state.setProperty ("uiWidth", 360, nullptr);
    processor.apvts.state.setProperty ("uiHeight", 640, nullptr);

    if (auto* editor = processor.createEditor())
    {
        if (editor->getWidth() != 360 || editor->getHeight() != 640)
        {
            std::cout << "FAIL: unexpected editor size "
                      << editor->getWidth() << "x" << editor->getHeight() << "\n";
            delete editor;
            return 1;
        }

        if (findComponentByID (editor, "nbridge.mute") != nullptr)
        {
            std::cout << "FAIL: the MUTE control must not exist\n";
            delete editor;
            return 1;
        }

        auto* pages = dynamic_cast<nbridge::PageTabs*> (findComponentByID (editor, "nbridge.pageTabs"));
        auto* media = findComponentByID (editor, "nbridge.mediaTools");
        if (pages == nullptr || media == nullptr || media->isVisible())
        {
            std::cout << "FAIL: page tabs / Media Tools view missing or visible on start\n";
            delete editor;
            return 1;
        }

        pages->setPage (1, juce::sendNotificationSync);
        if (! media->isVisible() || findComponentByID (editor, "nbridge.media.dropZone") == nullptr)
        {
            std::cout << "FAIL: Media Tools page did not open\n";
            delete editor;
            return 1;
        }
        auto* mediaView = dynamic_cast<nbridge::MediaToolsView*> (media);
        auto* emptyDownloadList = dynamic_cast<nbridge::FileListView*> (
            findComponentByID (editor, "nbridge.media.downloadList"));
        auto* emptyQueueList = dynamic_cast<nbridge::FileListView*> (
            findComponentByID (editor, "nbridge.media.queue"));
        if (mediaView == nullptr || emptyDownloadList == nullptr || emptyQueueList == nullptr
            || emptyDownloadList->getEntryCount() != 0 || emptyQueueList->getEntryCount() != 0)
        {
            std::cout << "FAIL: Media Tools lists are missing or not empty on a fresh project\n";
            delete editor;
            return 1;
        }
        if (! saveEditorSnapshot (*editor, "nBridgeEditor-media.png"))
        {
            delete editor;
            return 1;
        }

        // Both Media Tools sections are always open.
        if (! saveEditorSnapshot (*editor, "nBridgeEditor-media-link.png"))
        {
            delete editor;
            return 1;
        }
        pages->setPage (0, juce::sendNotificationSync);

        auto* brand = dynamic_cast<nbridge::BrandPanel*> (
            findComponentByID (editor, "nbridge.brandPanel"));
        if (brand == nullptr)
        {
            std::cout << "FAIL: brand panel was not found\n";
            delete editor;
            return 1;
        }
        auto* mainView = brand->getParentComponent();
        mainView->mouseDown (makeClick (mainView, { 30.0f, 30.0f }));
        if (! brand->isVisible())
        {
            std::cout << "FAIL: logo click did not open the brand panel\n";
            delete editor;
            return 1;
        }
        if (! saveEditorSnapshot (*editor, "nBridgeEditor-brand.png"))
        {
            delete editor;
            return 1;
        }

        const juce::String socialIDs[] { "nbridge.social.telegram", "nbridge.social.youtube",
                                         "nbridge.social.soundcloud", "nbridge.social.github" };
        const juce::String expectedURLs[] { "https://t.me/ny1u2007", "https://youtube.com/@ny1u",
                                            "https://soundcloud.com/ny1u", "https://github.com/ny1u" };
        int openedLinks = 0;
        for (int i = 0; i < 4; ++i)
        {
            auto* button = dynamic_cast<nbridge::SocialButton*> (findComponentByID (editor, socialIDs[i]));
            if (button == nullptr || button->getURL() != expectedURLs[i])
            {
                std::cout << "FAIL: invalid social button or URL at index " << i << "\n";
                delete editor;
                return 1;
            }
            button->onOpen = [&openedLinks, expected = expectedURLs[i]] (const juce::String& url)
            {
                if (url == expected)
                    ++openedLinks;
            };
            button->activate();
        }
        if (openedLinks != 4)
        {
            std::cout << "FAIL: not all social links were activated\n";
            delete editor;
            return 1;
        }
        brand->mouseDown (makeClick (brand, { static_cast<float> (brand->getWidth() - 4),
                                               static_cast<float> (brand->getHeight() - 4) }));
        if (brand->isVisible())
        {
            std::cout << "FAIL: outside click did not close the brand panel\n";
            delete editor;
            return 1;
        }
        mainView->mouseDown (makeClick (mainView, { 30.0f, 30.0f }));
        brand->mouseDown (makeClick (brand, { 30.0f, 30.0f }));
        if (brand->isVisible())
        {
            std::cout << "FAIL: repeated logo click did not close the brand panel\n";
            delete editor;
            return 1;
        }

        const struct { int width, height; const char* name; } sizes[] {
            { 300, 520, "nBridgeEditor-min.png" },
            { 360, 640, "nBridgeEditor-default.png" },
            { 640, 800, "nBridgeEditor-max.png" }
        };

        for (const auto& size : sizes)
        {
            editor->setSize (size.width, size.height);
            if (! saveEditorSnapshot (*editor, size.name))
            {
                std::cout << "FAIL: could not render " << size.name << "\n";
                delete editor;
                return 1;
            }
        }

        // Media Tools at min/default/max with a full queue, then both sections.
        const auto shots = juce::File::getSpecialLocation (juce::File::tempDirectory)
                               .getChildFile ("nBridgeScreens");
        shots.createDirectory();
        juce::StringArray queueFiles;
        for (int i = 1; i <= 4; ++i)
        {
            const auto file = shots.getChildFile ("queue " + juce::String (i) + ".mp4");
            file.replaceWithText ("test");
            queueFiles.add (file.getFullPathName());
        }

        pages->setPage (1, juce::sendNotificationSync);
        if (auto* drop = dynamic_cast<nbridge::DropZone*> (findComponentByID (editor, "nbridge.media.dropZone")))
            drop->filesDropped (queueFiles, 0, 0);
        else
        {
            std::cout << "FAIL: drop zone was not found\n";
            delete editor;
            return 1;
        }

        for (const auto& size : sizes)
        {
            editor->setSize (size.width, size.height);
            const juce::String base (size.name);
            const auto stem = base.upToLastOccurrenceOf (".", false, false);
            if (! saveEditorSnapshot (*editor, stem + "-converter.png"))
            {
                delete editor;
                return 1;
            }

            if (! saveEditorSnapshot (*editor, stem + "-link.png"))
            {
                delete editor;
                return 1;
            }
        }

        // Bitrate hover must tint an unselected option without changing the
        // selected one, and must return to the original pixels on exit.
        if (auto* bitrate = findComponentByID (editor, "nbridge.media.bitrate"))
        {
            const auto before = bitrate->createComponentSnapshot (
                bitrate->getLocalBounds(), true, 1.0f);
            const auto hover = makeClick (bitrate, { static_cast<float> (bitrate->getWidth() / 8), 4.0f });
            bitrate->mouseMove (hover);
            const auto hovered = bitrate->createComponentSnapshot (
                bitrate->getLocalBounds(), true, 1.0f);
            bitrate->mouseExit (hover);
            const auto exited = bitrate->createComponentSnapshot (
                bitrate->getLocalBounds(), true, 1.0f);

            if (imageHash (before) == imageHash (hovered)
                || imageHash (before) != imageHash (exited))
            {
                std::cout << "FAIL: bitrate hover did not paint and clear correctly\n";
                delete editor;
                return 1;
            }
        }

        pages->setPage (0, juce::sendNotificationSync);
        shots.deleteRecursively();

        // Reopening the editor must come back to the last page, not Capture.
        pages->setPage (1, juce::sendNotificationSync);
        if (auto* reopened = processor.createEditor())
        {
            auto* reopenedMedia = findComponentByID (reopened, "nbridge.mediaTools");
            const auto restoredMediaPage = reopenedMedia != nullptr && reopenedMedia->isVisible();
            delete reopened;

            if (! restoredMediaPage)
            {
                std::cout << "FAIL: the last page was not restored on editor reopen\n";
                delete editor;
                return 1;
            }
        }
        else
        {
            std::cout << "FAIL: the processor could not reopen its editor\n";
            delete editor;
            return 1;
        }

        pages->setPage (0, juce::sendNotificationSync);

        // A saved folder that no longer exists must be surfaced without
        // resetting any of the other preferences.
        {
            const auto missing = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                     .getChildFile ("nBridgeMissingFolder-"
                                                    + juce::String (juce::Random::getSystemRandom().nextInt()));
            nbridge::user_settings::setString ("mediaImportDir", missing.getFullPathName());
            nbridge::user_settings::setString ("mediaOutDir", missing.getFullPathName());

            auto* missingEditor = processor.createEditor();
            if (missingEditor == nullptr)
            {
                std::cout << "FAIL: the processor could not open an editor for the missing folder test\n";
                delete editor;
                return 1;
            }

            if (auto* missingPages = dynamic_cast<nbridge::PageTabs*> (
                    findComponentByID (missingEditor, "nbridge.pageTabs")))
                missingPages->setPage (1, juce::sendNotificationSync);

            auto* importLabel = dynamic_cast<nbridge::TextLink*> (
                findComponentByID (missingEditor, "nbridge.media.importFolder"));
            auto* converterLabel = dynamic_cast<nbridge::TextLink*> (
                findComponentByID (missingEditor, "nbridge.media.converterFolder"));

            const auto flagged = importLabel != nullptr
                && importLabel->getText().containsIgnoreCase ("Folder unavailable")
                && converterLabel != nullptr
                && converterLabel->getText().containsIgnoreCase ("Folder unavailable");

            delete missingEditor;

            nbridge::user_settings::setString ("mediaImportDir", {});
            nbridge::user_settings::setString ("mediaOutDir", {});
            pages->setPage (0, juce::sendNotificationSync);

            if (! flagged)
            {
                std::cout << "FAIL: a missing saved folder was not reported\n";
                delete editor;
                return 1;
            }
        }

        editor->setSize (300, 520);
        auto* settings = dynamic_cast<nbridge::SettingsPanel*> (
            findComponentByID (editor, "nbridge.settingsPanel"));
        if (settings == nullptr)
        {
            std::cout << "FAIL: Settings panel was not found\n";
            delete editor;
            return 1;
        }

        settings->refresh();
        settings->setVisible (true);
        if (! saveEditorSnapshot (*editor, "nBridgeEditor-settings-min.png"))
        {
            std::cout << "FAIL: could not render Settings at the minimum size\n";
            delete editor;
            return 1;
        }

        editor->setSize (360, 560);
        if (! saveEditorSnapshot (*editor, "nBridgeEditor-settings-default.png"))
        {
            std::cout << "FAIL: could not render Settings at the default size\n";
            delete editor;
            return 1;
        }
        editor->setSize (300, 520);

        auto* rateBox = dynamic_cast<juce::ComboBox*> (findComponentByID (editor, "nbridge.settings.sampleRate"));
        auto* reconnect = dynamic_cast<juce::ToggleButton*> (findComponentByID (editor, "nbridge.settings.reconnect"));
        if (rateBox == nullptr || reconnect == nullptr)
        {
            std::cout << "FAIL: Settings controls were not found\n";
            delete editor;
            return 1;
        }

        // Optional real-desktop probe (NBRIDGE_UI_HOVER_PROBE=1): show the
        // editor in a window, move the actual cursor over the switch, its label
        // and the combo box, and compare the painted pixels. Gated so headless
        // runs never move the pointer.
        if (std::getenv ("NBRIDGE_UI_HOVER_PROBE") != nullptr)
        {
            POINT savedCursor {};
            GetCursorPos (&savedCursor);

            const auto moveCursor = [] (juce::Point<int> position)
            {
                SetCursorPos (position.x, position.y);
                juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
            };

            moveCursor ({ 4, 4 });

            const auto probeWidth = editor->getWidth();
            const auto probeHeight = editor->getHeight();

            juce::DocumentWindow probeWindow ("nBridge hover probe",
                                              juce::Colour (0xff17121b),
                                              juce::DocumentWindow::closeButton);
            probeWindow.setUsingNativeTitleBar (true);
            probeWindow.setContentNonOwned (editor, false);
            probeWindow.setBounds (140, 140, probeWidth, probeHeight + 30);
            probeWindow.setVisible (true);
            probeWindow.setAlwaysOnTop (true);
            probeWindow.toFront (true);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (400);

            settings->refresh();
            settings->setVisible (true);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (200);
            moveCursor ({ 4, 4 });

            auto* switchToggle = dynamic_cast<nbridge::SwitchToggle*> (reconnect);
            if (switchToggle == nullptr)
            {
                std::cout << "FAIL: hover probe could not find the switch\n";
                SetCursorPos (savedCursor.x, savedCursor.y);
                delete editor;
                return 1;
            }

            const auto plainSwitch = reconnect->createComponentSnapshot (
                reconnect->getLocalBounds());
            const auto plainCombo = rateBox->createComponentSnapshot (
                rateBox->getLocalBounds());

            const auto switchArea = switchToggle->getSwitchBounds();
            const auto switchScreen = reconnect->getScreenBounds();
            moveCursor ({ switchScreen.getX() + switchArea.getCentreX(),
                          switchScreen.getY() + switchArea.getCentreY() });
            const auto hoverSwitch = reconnect->createComponentSnapshot (
                reconnect->getLocalBounds());
            if (imageHash (plainSwitch) == imageHash (hoverSwitch))
            {
                std::cout << "FAIL: hovering the switch did not change its pixels\n";
                SetCursorPos (savedCursor.x, savedCursor.y);
                delete editor;
                return 1;
            }

            moveCursor ({ switchScreen.getX() + 12,
                          switchScreen.getY() + switchScreen.getHeight() / 2 });
            const auto labelSwitch = reconnect->createComponentSnapshot (
                reconnect->getLocalBounds());
            if (imageHash (labelSwitch) != imageHash (plainSwitch))
            {
                std::cout << "FAIL: hovering the switch label highlighted the row\n";
                SetCursorPos (savedCursor.x, savedCursor.y);
                delete editor;
                return 1;
            }

            // Clicking (and the state change it causes) must not leave the
            // outline behind. Two clicks return to the original state, so the
            // clicked snapshot can be compared with the untouched one.
            moveCursor ({ switchScreen.getX() + switchArea.getCentreX(),
                          switchScreen.getY() + switchArea.getCentreY() });
            const auto switchClick = makeClick (reconnect, switchArea.getCentre().toFloat());
            static_cast<juce::Component&> (*reconnect).mouseDown (switchClick);
            static_cast<juce::Component&> (*reconnect).mouseUp (switchClick);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (250);
            static_cast<juce::Component&> (*reconnect).mouseDown (switchClick);
            static_cast<juce::Component&> (*reconnect).mouseUp (switchClick);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (250);
            const auto clickedSwitch = reconnect->createComponentSnapshot (
                reconnect->getLocalBounds());
            if (imageHash (clickedSwitch) == imageHash (hoverSwitch))
            {
                std::cout << "FAIL: the switch kept its outline after a click\n";
                SetCursorPos (savedCursor.x, savedCursor.y);
                delete editor;
                return 1;
            }

            // Keyboard focus must not paint an outline either.
            reconnect->grabKeyboardFocus();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (200);
            const auto focusedSwitch = reconnect->createComponentSnapshot (
                reconnect->getLocalBounds());
            reconnect->giveAwayKeyboardFocus();
            if (imageHash (focusedSwitch) != imageHash (clickedSwitch))
            {
                std::cout << "FAIL: keyboard focus painted a ring around the switch\n";
                SetCursorPos (savedCursor.x, savedCursor.y);
                delete editor;
                return 1;
            }

            // Leaving and re-entering the switch restores the hover outline.
            moveCursor ({ switchScreen.getX() + 12,
                          switchScreen.getY() + switchScreen.getHeight() / 2 });
            moveCursor ({ switchScreen.getX() + switchArea.getCentreX(),
                          switchScreen.getY() + switchArea.getCentreY() });
            const auto rehoverSwitch = reconnect->createComponentSnapshot (
                reconnect->getLocalBounds());
            if (imageHash (rehoverSwitch) != imageHash (hoverSwitch))
            {
                std::cout << "FAIL: the hover outline did not come back after re-entering\n";
                SetCursorPos (savedCursor.x, savedCursor.y);
                delete editor;
                return 1;
            }

            const auto comboBounds = rateBox->getScreenBounds();
            moveCursor (comboBounds.getCentre());
            const auto hoverCombo = rateBox->createComponentSnapshot (
                rateBox->getLocalBounds());
            if (imageHash (plainCombo) == imageHash (hoverCombo))
            {
                std::cout << "FAIL: hovering the combo box did not change its pixels\n";
                SetCursorPos (savedCursor.x, savedCursor.y);
                delete editor;
                return 1;
            }

            // Input Gain: the halo belongs to the thumb only and fades out.
            settings->setVisible (false);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
            moveCursor ({ 4, 4 });

            auto* gainSlider = dynamic_cast<nbridge::GainSlider*> (
                findComponentByID (editor, "nbridge.gain"));
            if (gainSlider == nullptr)
            {
                std::cout << "FAIL: hover probe could not find the gain slider\n";
                SetCursorPos (savedCursor.x, savedCursor.y);
                delete editor;
                return 1;
            }

            const auto plainGain = gainSlider->createComponentSnapshot (
                gainSlider->getLocalBounds());
            const auto gainScreen = gainSlider->getScreenBounds();
            const auto gainLayout = gainSlider->getLookAndFeel().getSliderLayout (*gainSlider);
            const auto thumbX = juce::jlimit (gainLayout.sliderBounds.getX() + 5.0f,
                                              gainLayout.sliderBounds.getRight() - 5.0f,
                                              static_cast<float> (gainSlider->getPositionOfValue (
                                                  gainSlider->getValue())));
            moveCursor ({ gainScreen.getX() + static_cast<int> (thumbX),
                          gainScreen.getY() + static_cast<int> (gainLayout.sliderBounds.getCentreY()) });
            juce::MessageManager::getInstance()->runDispatchLoopUntil (400);
            const auto glowGain = gainSlider->createComponentSnapshot (
                gainSlider->getLocalBounds());
            if (imageHash (plainGain) == imageHash (glowGain))
            {
                std::cout << "FAIL: hovering the gain thumb did not paint the halo\n";
                SetCursorPos (savedCursor.x, savedCursor.y);
                delete editor;
                return 1;
            }

            moveCursor ({ gainScreen.getX() + 5, gainScreen.getY() + 5 });
            juce::MessageManager::getInstance()->runDispatchLoopUntil (600);
            const auto clearedGain = gainSlider->createComponentSnapshot (
                gainSlider->getLocalBounds());
            if (imageHash (clearedGain) != imageHash (plainGain))
            {
                std::cout << "FAIL: the gain halo did not clear outside the thumb\n";
                SetCursorPos (savedCursor.x, savedCursor.y);
                delete editor;
                return 1;
            }

            settings->setVisible (true);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (200);

            SetCursorPos (savedCursor.x, savedCursor.y);
            probeWindow.setContentNonOwned (nullptr, false);
            probeWindow.setVisible (false);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (200);
            std::cout << "UI hover probe passed (switch, label, combo, gain thumb)\n";
        }

        // A mouse-down that comes from a child control (carrying child-relative
        // coordinates) must never be mistaken for a click outside the card.
        settings->mouseDown (makeClick (reconnect, { 3.0f, 3.0f }));
        settings->mouseDown (makeClick (rateBox, { 3.0f, 3.0f }));
        if (! settings->isVisible())
        {
            std::cout << "FAIL: a click on a Settings control closed the panel\n";
            delete editor;
            return 1;
        }

        // The switch is the only interactive/highlighted area, not its label.
        if (reconnect->hitTest (4, reconnect->getHeight() / 2)
            || ! reconnect->hitTest (reconnect->getWidth() - 8, reconnect->getHeight() / 2))
        {
            std::cout << "FAIL: the reconnect toggle hit area is not limited to the switch\n";
            delete editor;
            return 1;
        }

        // The switch really changes the capture setting, and it persists.
        // (Button::triggerClick is queued, so pump the message loop.)
        const auto reconnectBefore = processor.getAutoReconnect();
        reconnect->triggerClick();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        if (processor.getAutoReconnect() == reconnectBefore)
        {
            std::cout << "FAIL: Automatically Reconnect did not change the setting\n";
            delete editor;
            return 1;
        }

        juce::MemoryBlock reconnectState;
        processor.getStateInformation (reconnectState);
        {
            nbridge::NBridgeAudioProcessor reloaded;
            reloaded.setStateInformation (reconnectState.getData(), static_cast<int> (reconnectState.getSize()));
            if (reloaded.getAutoReconnect() != processor.getAutoReconnect())
            {
                std::cout << "FAIL: Automatically Reconnect was not restored from the plugin state\n";
                delete editor;
                return 1;
            }
        }
        reconnect->triggerClick();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);

        // A click on the dimmed backdrop still closes the panel.
        settings->mouseDown (makeClick (settings, { 1.0f, 1.0f }));
        if (settings->isVisible())
        {
            std::cout << "FAIL: a backdrop click did not close the Settings panel\n";
            delete editor;
            return 1;
        }
        settings->setVisible (true);

        // A drop-down must open for its own control, a value choice must apply
        // without closing Settings, and Escape must close the panel.
        auto* bufferBox = dynamic_cast<juce::ComboBox*> (
            findComponentByID (editor, "nbridge.settings.buffer"));
        if (bufferBox == nullptr)
        {
            std::cout << "FAIL: the buffer size control was not found\n";
            delete editor;
            return 1;
        }

        const auto originalRate = processor.getRequestedCaptureSampleRate();
        rateBox->showPopup();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (60);
        if (! rateBox->isPopupActive())
        {
            std::cout << "FAIL: the sample-rate drop-down did not open\n";
            delete editor;
            return 1;
        }
        rateBox->setSelectedId (3, juce::sendNotificationSync);
        if (! settings->isVisible())
        {
            std::cout << "FAIL: choosing a sample rate closed the Settings panel\n";
            delete editor;
            return 1;
        }
        if (processor.getRequestedCaptureSampleRate() != 48000)
        {
            std::cout << "FAIL: the chosen sample rate was not applied\n";
            delete editor;
            return 1;
        }
        rateBox->hidePopup();
        processor.setRequestedCaptureSampleRate (originalRate);

        if (! settings->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)))
        {
            std::cout << "FAIL: Escape was not handled by the Settings panel\n";
            delete editor;
            return 1;
        }
        if (settings->isVisible())
        {
            std::cout << "FAIL: Escape did not close the Settings panel\n";
            delete editor;
            return 1;
        }

        // Repeated open/close cycles with an open drop-down must leave no
        // popup window behind.
        for (int i = 0; i < 3; ++i)
        {
            settings->setVisible (true);
            bufferBox->showPopup();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (60);
            settings->setVisible (false);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (120);
            if (bufferBox->isPopupActive())
            {
                std::cout << "FAIL: a Settings drop-down survived an open/close cycle\n";
                delete editor;
                return 1;
            }
        }

        // Changing page hides Settings instead of leaving it over Media Tools.
        settings->setVisible (true);
        if (auto* tabs = dynamic_cast<nbridge::PageTabs*> (
                findComponentByID (editor, "nbridge.pageTabs")))
        {
            tabs->mouseDown (makeClick (tabs, { static_cast<float> (tabs->getWidth()) * 0.75f,
                                               static_cast<float> (tabs->getHeight()) * 0.5f }));
            juce::MessageManager::getInstance()->runDispatchLoopUntil (120);
            if (settings->isVisible())
            {
                std::cout << "FAIL: changing page did not hide the Settings panel\n";
                delete editor;
                return 1;
            }
            tabs->mouseDown (makeClick (tabs, { 4.0f, static_cast<float> (tabs->getHeight()) * 0.5f }));
            juce::MessageManager::getInstance()->runDispatchLoopUntil (120);
        }
        else
        {
            std::cout << "FAIL: page tabs were not found\n";
            delete editor;
            return 1;
        }

        settings->setVisible (false);

        processor.setSourceMode (nbridge::CaptureSource::Application);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (120);

        if (auto* selector = dynamic_cast<nbridge::SourceSelector*> (
                findComponentByID (editor, "nbridge.sourceSelector")))
        {
            if (selector->onOpenPicker == nullptr)
            {
                std::cout << "FAIL: the source picker is not connected\n";
                delete editor;
                return 1;
            }

            selector->onOpenPicker();
            for (int i = 0; i < 60; ++i)
            {
                auto* list = findComponentByID (editor, "nbridge.sourcePicker.list");
                if (list != nullptr && list->isVisible())
                    break;
                juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
            }

            auto* picker = findComponentByID (editor, "nbridge.sourcePicker");
            if (picker == nullptr || ! picker->isVisible())
            {
                std::cout << "FAIL: the source picker did not open\n";
                delete editor;
                return 1;
            }

            if (! saveEditorSnapshot (*editor, "nBridgeEditor-picker-min.png"))
            {
                std::cout << "FAIL: could not render the source picker at the minimum size\n";
                delete editor;
                return 1;
            }

            // Custom hover painting must change an unselected row and return
            // to exactly the original pixels when the mouse leaves.
            if (auto* pickerList = dynamic_cast<juce::ListBox*> (
                    findComponentByID (editor, "nbridge.sourcePicker.list")))
            {
                if (pickerList->getModel()->getNumRows() > 1)
                {
                    // The design deliberately paints no hover tint on the
                    // selected row, and the selected row depends on the
                    // current Windows default device. Hover an unselected,
                    // fully visible row instead of assuming row 1.
                    const auto numRows = pickerList->getModel()->getNumRows();
                    const auto selectedRow = pickerList->getSelectedRow();
                    int hoverRow = -1;
                    juce::Point<float> hoverPoint;
                    for (int candidate = 0; candidate < numRows; ++candidate)
                    {
                        if (candidate == selectedRow)
                            continue;
                        const auto rowBounds = pickerList->getRowPosition (candidate, true);
                        if (pickerList->getLocalBounds().contains (rowBounds.getCentre()))
                        {
                            hoverRow = candidate;
                            hoverPoint = picker->getLocalPoint (
                                pickerList, rowBounds.getCentre().toFloat());
                            break;
                        }
                    }

                    if (hoverRow >= 0)
                    {
                        const auto hoverEvent = makeClick (picker, hoverPoint);
                        const auto before = pickerList->createComponentSnapshot (
                            pickerList->getLocalBounds(), true, 1.0f);
                        picker->mouseMove (hoverEvent);
                        const auto hovered = pickerList->createComponentSnapshot (
                            pickerList->getLocalBounds(), true, 1.0f);
                        picker->mouseExit (hoverEvent);
                        const auto exited = pickerList->createComponentSnapshot (
                            pickerList->getLocalBounds(), true, 1.0f);

                        if (imageHash (before) == imageHash (hovered)
                            || imageHash (before) != imageHash (exited))
                        {
                            std::cout << "FAIL: source-row hover did not paint and clear correctly\n";
                            delete editor;
                            return 1;
                        }
                    }
                    else
                    {
                        std::cout << "FAIL: no unselected visible source row could be hovered\n";
                        delete editor;
                        return 1;
                    }
                }
            }

            editor->setSize (640, 800);
            if (! saveEditorSnapshot (*editor, "nBridgeEditor-picker-max.png"))
            {
                std::cout << "FAIL: could not render the source picker at the maximum size\n";
                delete editor;
                return 1;
            }

            picker->setVisible (false);
            editor->setSize (300, 520);
        }

        saveEditorSnapshot (*editor, "nBridgeEditor-notice-min.png");
        processor.setSourceMode (nbridge::CaptureSource::SystemAudio);

        // Closing the editor must not cancel a link download. The new editor
        // reads the same processor-owned job, including its URL and result.
        EditorDownloadServer downloadServer;
        auto& importer = processor.getMediaJobs().linkImporter();
        const auto downloadFolder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                        .getChildFile ("nBridgeEditorBackgroundDownload");
        downloadFolder.deleteRecursively();
        downloadFolder.createDirectory();

        const auto downloadUrl = downloadServer.url();
        if (! downloadServer.isOk()
            || ! importer.begin (downloadUrl, downloadFolder).isEmpty())
        {
            std::cout << "FAIL: the editor-lifetime download did not start\n";
            delete editor;
            return 1;
        }

        const auto progressDeadline = juce::Time::currentTimeMillis() + 5000;
        while (juce::Time::currentTimeMillis() < progressDeadline
               && (! importer.isBusy() || importer.snapshot().progress <= 0.0))
            juce::Thread::sleep (20);

        if (! importer.isBusy() || importer.snapshot().openUrl != downloadUrl)
        {
            std::cout << "FAIL: the download did not retain its running state\n";
            importer.cancel();
            delete editor;
            return 1;
        }

        delete editor;
        editor = nullptr;

        if (! importer.isBusy() || importer.snapshot().state == nbridge::ImportState::Cancelled)
        {
            std::cout << "FAIL: destroying the editor cancelled the download\n";
            importer.cancel();
            return 1;
        }

        const auto downloadDeadline = juce::Time::currentTimeMillis() + 30000;
        while (importer.isBusy() && juce::Time::currentTimeMillis() < downloadDeadline)
            juce::Thread::sleep (20);

        const auto downloadResult = importer.snapshot();
        if (downloadResult.state != nbridge::ImportState::Downloaded
            || ! downloadResult.file.existsAsFile()
            || downloadResult.file.getSize() != 2 * 1024 * 1024)
        {
            std::cout << "FAIL: the background download did not finish after editor close\n";
            return 1;
        }

        // Fixtures. The finished download is already in the Link Import list
        // (the importer's success callback put it there); add a second one to
        // prove lists accumulate. The queue gets a finished MP3 and a waiting
        // video. (MediaToolsTest separately proves real conversions.)
        auto& mediaJobs = processor.getMediaJobs();
        // Earlier snapshot fixtures share this processor-owned service. Start
        // this scenario with exactly the two queue entries described below.
        mediaJobs.clearQueue();
        const auto secondFile = downloadFolder.getChildFile ("second track.mp3");
        const auto waitingVideo = downloadFolder.getChildFile ("waiting clip.mp4");
        secondFile.replaceWithText ("second");
        waitingVideo.replaceWithText ("video");
        mediaJobs.rememberDownloadedFile (secondFile);

        juce::Array<juce::File> finishedOutputs;
        finishedOutputs.add (downloadResult.file);
        mediaJobs.mp3Converter().restoreFinished (finishedOutputs);
        juce::Array<juce::File> waitingVideos;
        waitingVideos.add (waitingVideo);
        mediaJobs.mp3Converter().addFiles (waitingVideos);

        const auto pump = [] (int milliseconds)
        {
            juce::MessageManager::getInstance()->runDispatchLoopUntil (milliseconds);
        };
        const auto leftButton = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
        const auto clickRemove = [&] (nbridge::FinishedFileRow* row)
        {
            const auto point = row->getRemoveBounds().getCentre().toFloat();
            row->mouseMove (makeClick (row, point));
            const auto hovered = row->isRemoveHovered();
            row->mouseDown (makeClick (row, point, leftButton));
            row->mouseUp (makeClick (row, point, leftButton));
            pump (200); // removal is deferred out of the row's own mouse handler
            return hovered;
        };

        auto* reopened = processor.createEditor();
        if (reopened == nullptr)
        {
            std::cout << "FAIL: the editor did not reopen after a background download\n";
            return 1;
        }

        const auto fail = [&] (const char* message)
        {
            std::cout << "FAIL: " << message << "\n";
            delete reopened;
            return 1;
        };

        if (auto* reopenedPages = dynamic_cast<nbridge::PageTabs*> (
                findComponentByID (reopened, "nbridge.pageTabs")))
            reopenedPages->setPage (1, juce::sendNotificationSync);

        auto* restoredUrl = dynamic_cast<juce::TextEditor*> (findComponentByID (reopened, "nbridge.media.url"));
        auto* restoredResult = dynamic_cast<juce::Label*> (findComponentByID (reopened, "nbridge.media.result"));
        auto* downloads = dynamic_cast<nbridge::FileListView*> (findComponentByID (reopened, "nbridge.media.downloadList"));
        auto* queue = dynamic_cast<nbridge::FileListView*> (findComponentByID (reopened, "nbridge.media.queue"));
        auto* linkClear = dynamic_cast<nbridge::TextLink*> (findComponentByID (reopened, "nbridge.media.linkClear"));
        auto* queueClear = dynamic_cast<nbridge::TextLink*> (findComponentByID (reopened, "nbridge.media.queueClear"));
        auto* dropZone = findComponentByID (reopened, "nbridge.media.dropZone");
        auto* convertButton = findComponentByID (reopened, "nbridge.media.convert");

        if (restoredUrl == nullptr || restoredResult == nullptr || downloads == nullptr || queue == nullptr
            || linkClear == nullptr || queueClear == nullptr || dropZone == nullptr || convertButton == nullptr)
            return fail ("Media Tools lists / Clear controls were not found");

        if (restoredUrl->getText() != downloadUrl
            || ! restoredResult->getText().contains (downloadResult.file.getFullPathName()))
            return fail ("the new editor did not restore the download URL and success message");

        // Link Import order: URL field -> success message -> file list -> footer
        // with Clear at the section's bottom right. MP4 to MP3 order: drop
        // zone -> message -> queue -> footer (Save to / Show in folder / Clear)
        // -> full-width Convert.
        // All these bounds are relative to MediaToolsView, not the outer editor
        // (which adds its own margins). Compare right edges in that same space.
        if (! (restoredResult->getY() >= restoredUrl->getBottom()
               && downloads->getY() >= restoredResult->getBottom()
               && linkClear->getY() >= downloads->getBottom()
               && linkClear->getRight() >= downloads->getRight()
               && queue->getY() >= dropZone->getBottom()
               && queueClear->getY() >= queue->getBottom()
               && queueClear->getBottom() <= convertButton->getY()
               && convertButton->getWidth() == queue->getWidth()
               && queueClear->getRight() >= queue->getRight()))
            return fail ("Link Import / MP4 to MP3 elements are not in the required order or Clear is not at the bottom right");

        // The bitrate group sits above the footer action row, right-aligned.
        {
            auto* bitrate = findComponentByID (reopened, "nbridge.media.bitrate");
            auto* show = findComponentByID (reopened, "nbridge.media.converterShow");
            auto* folder = dynamic_cast<nbridge::TextLink*> (
                findComponentByID (reopened, "nbridge.media.converterFolder"));
            if (bitrate == nullptr || show == nullptr || folder == nullptr)
                return fail ("the converter bitrate / folder controls were not found");

            if (bitrate->getBottom() > show->getY()
                || bitrate->getRight() != queue->getRight())
                return fail ("the bitrate group is not right-aligned above the converter footer");

            // Both Save to links accept clicks on their text only, not on the
            // empty padding either side of it.
            for (auto* link : { folder,
                                dynamic_cast<nbridge::TextLink*> (
                                    findComponentByID (reopened, "nbridge.media.importFolder")) })
            {
                if (link == nullptr
                    || link->hitTest (2, link->getHeight() / 2)
                    || ! link->hitTest (link->getWidth() - 2, link->getHeight() / 2))
                    return fail ("a Save to link reacts outside its text");
            }
        }

        // Lists accumulate and keep their order.
        if (downloads->getEntryCount() != 2
            || downloads->getEntries()[0].file != downloadResult.file
            || downloads->getEntries()[1].file != secondFile
            || ! downloads->findRow (downloads->getEntries()[0].id)->canStartDrag())
            return fail ("downloaded files did not accumulate in the Link Import list");

        // The queue keeps one row per file, with the right status for each.
        if (queue->getEntryCount() != 2
            || queue->getEntries()[0].kind != nbridge::FileEntry::Kind::finished
            || queue->getEntries()[0].statusLabel != "Converted"
            || queue->getEntries()[0].file != downloadResult.file
            || queue->getEntries()[1].kind != nbridge::FileEntry::Kind::waiting
            || queue->getEntries()[1].name != "waiting clip.mp4"
            || ! queue->findRow (queue->getEntries()[0].id)->canStartDrag()
            || queue->findRow (queue->getEntries()[1].id)->canStartDrag())
        {
            std::cout << "Queue diagnostic: count=" << queue->getEntryCount() << "\n";
            for (const auto& entry : queue->getEntries())
            {
                auto* row = queue->findRow (entry.id);
                std::cout << "  id=" << entry.id << " kind=" << static_cast<int> (entry.kind)
                          << " status=" << entry.statusLabel << " name=" << entry.name
                          << " file=" << entry.file.getFullPathName()
                          << " drag=" << (row != nullptr && row->canStartDrag()) << "\n";
            }
            return fail ("the conversion queue rows/statuses are wrong or an unfinished row is draggable");
        }

        if (! linkClear->isEnabled() || ! queueClear->isEnabled())
            return fail ("a Clear control is disabled although its list has entries");

        // Hover feedback of a finished row is preserved (and clears again).
        {
            auto* row = downloads->findRow (downloads->getEntries()[0].id);
            const auto plain = row->createComponentSnapshot (row->getLocalBounds(), true, 1.0f);
            const auto hoverEvent = makeClick (row, { 24.0f, 10.0f });
            row->mouseEnter (hoverEvent);
            const auto hovered = row->createComponentSnapshot (row->getLocalBounds(), true, 1.0f);
            row->mouseExit (hoverEvent);
            const auto exited = row->createComponentSnapshot (row->getLocalBounds(), true, 1.0f);
            if (imageHash (plain) == imageHash (hovered) || imageHash (plain) != imageHash (exited))
                return fail ("finished-row hover feedback did not paint and clear correctly");
        }

        // Waiting rows tint the row only when the row itself is hovered; their
        // X is a local target. Converted rows tint from the X too.
        {
            const auto rowPixel = [] (juce::Component& row)
            {
                return row.createComponentSnapshot (row.getLocalBounds(), true, 1.0f)
                          .getPixelAt (12, 17);
            };

            auto* waitingRow = queue->findRow (queue->getEntries()[1].id);
            auto* convertedRow = queue->findRow (queue->getEntries()[0].id);
            if (waitingRow == nullptr || convertedRow == nullptr)
                return fail ("queue rows were not available for the hover checks");

            const auto plainWaiting = rowPixel (*waitingRow);
            const auto removeEvent = makeClick (waitingRow,
                                                waitingRow->getRemoveBounds().getCentre().toFloat());
            waitingRow->mouseEnter (removeEvent);
            waitingRow->mouseMove (removeEvent);
            const auto removeHovered = rowPixel (*waitingRow);
            waitingRow->mouseExit (removeEvent);
            const auto removeExited = rowPixel (*waitingRow);

            const auto rowEvent = makeClick (waitingRow, { 40.0f, 10.0f });
            waitingRow->mouseEnter (rowEvent);
            waitingRow->mouseMove (rowEvent);
            const auto rowHovered = rowPixel (*waitingRow);
            waitingRow->mouseExit (rowEvent);

            if (plainWaiting != removeHovered || plainWaiting != removeExited)
                return fail ("hovering X on a waiting row tinted the whole row");
            if (plainWaiting == rowHovered)
                return fail ("hovering a waiting row did not tint the row");

            const auto plainConverted = rowPixel (*convertedRow);
            const auto convertedEvent = makeClick (convertedRow,
                                                   convertedRow->getRemoveBounds().getCentre().toFloat());
            convertedRow->mouseEnter (convertedEvent);
            convertedRow->mouseMove (convertedEvent);
            const auto convertedHovered = rowPixel (*convertedRow);
            convertedRow->mouseExit (convertedEvent);
            if (plainConverted == convertedHovered)
                return fail ("hovering X on a converted row did not tint the row");
        }

        // Long names stay inside the row.
        {
            nbridge::FinishedFileRow longNameRow;
            const auto longName = juce::String ("A very long downloaded track name that must stay inside the Media Tools section")
                                + " - extended remix - final master.mp3";
            nbridge::FileEntry longEntry;
            longEntry.id = 7;
            longEntry.file = downloadFolder.getChildFile (longName);
            longEntry.name = longName;
            longEntry.statusLabel = "Saved";
            longNameRow.setEntry (longEntry);
            longNameRow.setSize (92, 36);
            const auto fitted = longNameRow.getDisplayedName();
            if (fitted.length() >= longName.length()
                || juce::GlyphArrangement::getStringWidthInt (nbridge::theme::font (11.5f, true), fitted)
                       > longNameRow.getWidth() - 21)
                return fail ("a long file name is not truncated inside its row");
        }

        if (! saveEditorSnapshot (*reopened, "nBridgeEditor-media-results.png"))
        {
            delete reopened;
            return 1;
        }

        // X removes exactly one entry; the file on disk and everything else stay.
        {
            const auto firstId = downloads->getEntries()[0].id;
            if (! clickRemove (downloads->findRow (firstId)))
                return fail ("the X of a downloaded file did not show hover feedback");

            if (downloads->getEntryCount() != 1 || downloads->getEntries()[0].file != secondFile
                || ! downloadResult.file.existsAsFile() || queue->getEntryCount() != 2
                || mediaJobs.getDownloadedFiles().size() != 1)
                return fail ("X on one downloaded file removed the wrong entries or deleted a file");

            // A waiting queue entry is removed from the queue without touching the finished one.
            const auto waitingId = queue->getEntries()[1].id;
            clickRemove (queue->findRow (waitingId));
            if (queue->getEntryCount() != 1
                || queue->getEntries()[0].kind != nbridge::FileEntry::Kind::finished
                || mediaJobs.mp3Converter().snapshot().size() != 1
                || ! waitingVideo.existsAsFile())
                return fail ("X on a waiting queue entry did not remove only that entry");

            // A finished entry is removed from the list only.
            clickRemove (queue->findRow (queue->getEntries()[0].id));
            if (queue->getEntryCount() != 0 || ! downloadResult.file.existsAsFile())
                return fail ("X on a converted entry removed the file from disk or failed to remove the entry");
        }

        // Each Clear empties only its own section's list.
        {
            juce::Array<juce::File> again;
            again.add (downloadResult.file);
            mediaJobs.mp3Converter().restoreFinished (again);
            mediaJobs.mp3Converter().addFiles (waitingVideos);
            pump (250);

            // These fixtures mutate the service directly while the UI timer is
            // legitimately idle. Recreate the editor to populate its views from
            // that service instead of waiting for a timer that is not running.
            delete reopened;
            reopened = processor.createEditor();
            if (reopened == nullptr)
                return fail ("the editor did not reopen before the Clear test");
            if (auto* pages = dynamic_cast<nbridge::PageTabs*> (
                    findComponentByID (reopened, "nbridge.pageTabs")))
                pages->setPage (1, juce::sendNotificationSync);
            downloads = dynamic_cast<nbridge::FileListView*> (findComponentByID (reopened, "nbridge.media.downloadList"));
            queue = dynamic_cast<nbridge::FileListView*> (findComponentByID (reopened, "nbridge.media.queue"));
            linkClear = dynamic_cast<nbridge::TextLink*> (findComponentByID (reopened, "nbridge.media.linkClear"));
            queueClear = dynamic_cast<nbridge::TextLink*> (findComponentByID (reopened, "nbridge.media.queueClear"));
            if (downloads == nullptr || queue == nullptr || linkClear == nullptr || queueClear == nullptr)
                return fail ("the lists / Clear controls were not found after editor recreation");

            if (queue->getEntryCount() != 2 || downloads->getEntryCount() != 1)
                return fail ("the lists did not refresh before the Clear test");

            linkClear->onClick();
            if (downloads->getEntryCount() != 0 || linkClear->isEnabled()
                || queue->getEntryCount() != 2
                || ! downloadResult.file.existsAsFile() || ! secondFile.existsAsFile())
                return fail ("Clear in Link Import did not empty only its list (or deleted files)");

            queueClear->onClick();
            if (queue->getEntryCount() != 0 || queueClear->isEnabled()
                || ! mediaJobs.mp3Converter().snapshot().empty()
                || ! downloadResult.file.existsAsFile() || ! waitingVideo.existsAsFile())
                return fail ("Clear in MP4 to MP3 did not empty the whole queue (or deleted files)");
        }

        // Clearing persists across editor recreation.
        delete reopened;
        if (auto* emptyEditor = processor.createEditor())
        {
            if (auto* emptyPages = dynamic_cast<nbridge::PageTabs*> (
                    findComponentByID (emptyEditor, "nbridge.pageTabs")))
                emptyPages->setPage (1, juce::sendNotificationSync);

            auto* emptyDownloads = dynamic_cast<nbridge::FileListView*> (findComponentByID (emptyEditor, "nbridge.media.downloadList"));
            auto* emptyQueue = dynamic_cast<nbridge::FileListView*> (findComponentByID (emptyEditor, "nbridge.media.queue"));
            const auto empty = emptyDownloads != nullptr && emptyQueue != nullptr
                            && emptyDownloads->getEntryCount() == 0 && emptyQueue->getEntryCount() == 0;
            delete emptyEditor;
            if (! empty)
            {
                std::cout << "FAIL: cleared lists came back after the editor was recreated\n";
                return 1;
            }
        }

        // A removed/deleted file stays visible as "missing" and is not draggable.
        mediaJobs.rememberDownloadedFile (downloadResult.file);
        if (! downloadResult.file.deleteFile())
        {
            std::cout << "FAIL: could not prepare the missing-result test\n";
            return 1;
        }

        if (auto* missingEditor = processor.createEditor())
        {
            if (auto* missingPages = dynamic_cast<nbridge::PageTabs*> (
                    findComponentByID (missingEditor, "nbridge.pageTabs")))
                missingPages->setPage (1, juce::sendNotificationSync);

            auto* missingList = dynamic_cast<nbridge::FileListView*> (findComponentByID (missingEditor, "nbridge.media.downloadList"));
            auto* showLink = findComponentByID (missingEditor, "nbridge.media.importShow");
            const auto missingHandled = missingList != nullptr && missingList->getEntryCount() == 1
                                     && ! missingList->findRow (missingList->getEntries()[0].id)->canStartDrag()
                                     && showLink != nullptr && showLink->isVisible();
            delete missingEditor;

            if (! missingHandled)
            {
                std::cout << "FAIL: a deleted result was draggable or hid the folder fallback\n";
                return 1;
            }
        }
        else
        {
            std::cout << "FAIL: could not open the missing-result editor\n";
            return 1;
        }

        // Deterministic list-state snapshots (default and minimum editor size).
        // Entries are set directly on the views so every status can be shown
        // without waiting for real FFmpeg jobs; behaviour of the underlying
        // service is covered by the scenarios above and by MediaToolsTest.
        if (auto* snapshotEditor = processor.createEditor())
        {
            if (auto* snapshotPages = dynamic_cast<nbridge::PageTabs*> (
                    findComponentByID (snapshotEditor, "nbridge.pageTabs")))
                snapshotPages->setPage (1, juce::sendNotificationSync);

            auto* view = dynamic_cast<nbridge::MediaToolsView*> (
                findComponentByID (snapshotEditor, "nbridge.mediaTools"));
            auto* listDownloads = dynamic_cast<nbridge::FileListView*> (
                findComponentByID (snapshotEditor, "nbridge.media.downloadList"));
            auto* listQueue = dynamic_cast<nbridge::FileListView*> (
                findComponentByID (snapshotEditor, "nbridge.media.queue"));
            auto* result = dynamic_cast<juce::Label*> (
                findComponentByID (snapshotEditor, "nbridge.media.result"));
            auto* clearDownloads = findComponentByID (snapshotEditor, "nbridge.media.linkClear");
            auto* clearQueue = findComponentByID (snapshotEditor, "nbridge.media.queueClear");

            if (view == nullptr || listDownloads == nullptr || listQueue == nullptr || result == nullptr
                || clearDownloads == nullptr || clearQueue == nullptr)
            {
                delete snapshotEditor;
                std::cout << "FAIL: snapshot fixtures could not find the Media Tools components\n";
                return 1;
            }

            std::vector<juce::File> downloadFixtures;
            const juce::String longBase = "An extremely long imported track title with artist and remix information "
                                          "that has to stay inside the Media Tools section";
            for (int i = 0; i < 6; ++i)
            {
                auto file = downloadFolder.getChildFile (
                    (i == 2 ? longBase : "snapshot track " + juce::String (i + 1)) + ".mp3");
                file.replaceWithText ("fixture");
                downloadFixtures.push_back (file);
            }

            const auto setDownloads = [&] (int count)
            {
                std::vector<nbridge::FileEntry> entries;
                for (int i = 0; i < count; ++i)
                {
                    nbridge::FileEntry entry;
                    entry.id = 1000 + i;
                    entry.kind = nbridge::FileEntry::Kind::finished;
                    entry.file = downloadFixtures[static_cast<size_t> (i)];
                    entry.name = entry.file.getFileName();
                    entry.statusLabel = "Saved";
                    entries.push_back (std::move (entry));
                }
                listDownloads->setEntries (std::move (entries));
                clearDownloads->setEnabled (count > 0);
            };

            const auto convertedFile = downloadFolder.getChildFile ("snapshot converted output.mp3");
            convertedFile.replaceWithText ("converted");

            const auto setStatuses = [&]
            {
                std::vector<nbridge::FileEntry> entries;
                {
                    nbridge::FileEntry e;
                    e.id = 2001;
                    e.kind = nbridge::FileEntry::Kind::finished;
                    e.file = convertedFile;
                    e.name = convertedFile.getFileName();
                    e.statusLabel = "Converted";
                    entries.push_back (std::move (e));
                }
                {
                    nbridge::FileEntry e;
                    e.id = 2002;
                    e.kind = nbridge::FileEntry::Kind::waiting;
                    e.file = downloadFixtures[0];
                    e.name = "Another long queued clip name that only wraps in the status line.mp4";
                    entries.push_back (std::move (e));
                }
                {
                    nbridge::FileEntry e;
                    e.id = 2003;
                    e.kind = nbridge::FileEntry::Kind::converting;
                    e.file = downloadFixtures[1];
                    e.name = "Converting clip.mp4";
                    e.detail = "Converting";
                    e.progress = 0.42;
                    entries.push_back (std::move (e));
                }
                {
                    nbridge::FileEntry e;
                    e.id = 2004;
                    e.kind = nbridge::FileEntry::Kind::failed;
                    e.file = downloadFixtures[2];
                    e.name = "Broken clip with no audio stream.mp4";
                    e.detail = "No audio stream found";
                    entries.push_back (std::move (e));
                }
                {
                    nbridge::FileEntry e;
                    e.id = 2005;
                    e.kind = nbridge::FileEntry::Kind::cancelled;
                    e.file = downloadFixtures[3];
                    e.name = "Cancelled clip.mp4";
                    entries.push_back (std::move (e));
                }
                listQueue->setEntries (std::move (entries));
                clearQueue->setEnabled (true);
            };

            const auto setEmpty = [&]
            {
                listDownloads->setEntries ({});
                listQueue->setEntries ({});
                clearDownloads->setEnabled (false);
                clearQueue->setEnabled (false);
            };

            const auto scrollQueueUp = [&] (int steps)
            {
                for (int i = 0; i < steps; ++i)
                {
                    juce::MouseWheelDetails wheel;
                    wheel.deltaY = 1.0f;
                    listQueue->mouseWheelMove (makeClick (listQueue, { 4.0f, 4.0f }), wheel);
                }
            };

            const auto scrollQueueDown = [&] (int steps)
            {
                for (int i = 0; i < steps; ++i)
                {
                    juce::MouseWheelDetails wheel;
                    wheel.deltaY = -1.0f;
                    listQueue->mouseWheelMove (makeClick (listQueue, { 4.0f, 4.0f }), wheel);
                }
            };

            const auto longResult = juce::String ("An extremely long track title that has to fit above the list\n")
                                    + "Saved to C:\\Users\\Example\\AppData\\Local\\Temp\\nBridgeEditorBackgroundDownload\\"
                                    + longBase + ".mp3";

            snapshotEditor->setSize (360, 640);
            setEmpty();
            result->setText ({}, juce::dontSendNotification);
            view->resized();
            if (! saveEditorSnapshot (*snapshotEditor, "nBridgeEditor-media-empty-360.png"))
                return fail ("could not save the empty Media Tools snapshot");

            setDownloads (1);
            result->setText (longResult, juce::dontSendNotification);
            view->resized();
            const auto clearWithOne = clearDownloads->getBounds();
            const auto listWithOne = listDownloads->getBounds();
            if (! saveEditorSnapshot (*snapshotEditor, "nBridgeEditor-media-1-360.png"))
                return fail ("could not save the one-file Media Tools snapshot");

            setDownloads (3);
            if (! saveEditorSnapshot (*snapshotEditor, "nBridgeEditor-media-3-360.png"))
                return fail ("could not save the three-file Media Tools snapshot");

            setDownloads (6);
            if (clearDownloads->getBounds() != clearWithOne || listDownloads->getBounds() != listWithOne)
                return fail ("the Link Import Clear control or list moved when the entry count changed");
            if (result->getBottom() > listDownloads->getY())
                return fail ("the Link Import message overlaps the file list");
            if (! saveEditorSnapshot (*snapshotEditor, "nBridgeEditor-media-6-360.png"))
                return fail ("could not save the scrolled Media Tools snapshot");

            for (const auto& entry : listDownloads->getEntries())
                if (auto* row = listDownloads->findRow (entry.id))
                {
                    const auto fitted = row->getDisplayedName();
                    if (juce::GlyphArrangement::getStringWidthInt (
                            nbridge::theme::font (11.5f, true), fitted) > row->getWidth() - 21)
                        return fail ("a long downloaded name is not fitted inside its row");
                }

            setDownloads (0);
            setStatuses();
            const auto queueWithStatuses = listQueue->getBounds();
            const auto queueClearWithStatuses = clearQueue->getBounds();
            setEmpty();
            if (clearQueue->getBounds() != queueClearWithStatuses || listQueue->getBounds() != queueWithStatuses)
                return fail ("the MP4 to MP3 Clear control or queue moved when the entry count changed");
            setStatuses();
            scrollQueueUp (10);
            if (! saveEditorSnapshot (*snapshotEditor, "nBridgeEditor-media-statuses-360.png"))
                return fail ("could not save the status Media Tools snapshot");
            scrollQueueDown (1);
            if (! saveEditorSnapshot (*snapshotEditor, "nBridgeEditor-media-statuses-360-mid.png"))
                return fail ("could not save the scrolled status Media Tools snapshot");

            snapshotEditor->setSize (300, 520);
            if (listQueue->getHeight() < nbridge::FileListView::rowHeight
                || listDownloads->getHeight() < nbridge::FileListView::rowHeight)
                return fail ("the minimum editor size clips the file lists below one full row");
            setEmpty();
            result->setText ({}, juce::dontSendNotification);
            view->resized();
            if (! saveEditorSnapshot (*snapshotEditor, "nBridgeEditor-media-empty-min.png"))
                return fail ("could not save the minimum empty Media Tools snapshot");

            setDownloads (6);
            if (! saveEditorSnapshot (*snapshotEditor, "nBridgeEditor-media-6-min.png"))
                return fail ("could not save the minimum scrolled Media Tools snapshot");

            setDownloads (0);
            setStatuses();
            scrollQueueUp (10);
            if (! saveEditorSnapshot (*snapshotEditor, "nBridgeEditor-media-statuses-min.png"))
                return fail ("could not save the minimum status Media Tools snapshot");
            scrollQueueDown (2);
            if (! saveEditorSnapshot (*snapshotEditor, "nBridgeEditor-media-statuses-min-mid.png"))
                return fail ("could not save the minimum scrolled status Media Tools snapshot");
            scrollQueueDown (1);
            if (! saveEditorSnapshot (*snapshotEditor, "nBridgeEditor-media-statuses-min-error.png"))
                return fail ("could not save the minimum error/cancelled Media Tools snapshot");

            delete snapshotEditor;
        }
        else
        {
            std::cout << "FAIL: could not open the editor for the Media Tools snapshots\n";
            return 1;
        }

        downloadFolder.deleteRecursively();
    }
    else
    {
        std::cout << "FAIL: the processor did not create an editor\n";
        return 1;
    }

    processor.releaseResources();
    restored.releaseResources();

    testSettings.deleteFile();

    std::cout << "Processor capture, settings and editor tests passed\n";
    return 0;
}
