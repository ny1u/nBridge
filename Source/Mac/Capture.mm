#include "Audio/AudioCaptureManager.h"
#include "Audio/AudioResampler.h"
#include "Windows/ApplicationEnumerator.h"
#include "Windows/AudioDeviceManager.h"

#import <AppKit/AppKit.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#import <CoreMedia/CoreMedia.h>
#import <AudioToolbox/AudioToolbox.h>
#include <unistd.h>
#include <algorithm>
#include <array>
#include <functional>

// The stream and its completion handlers never own a processor. Only this
// serial queue can call the writer, which is detached before the worker exits.
@interface NBridgeStreamSink : NSObject <SCStreamOutput, SCStreamDelegate>
{
@public
    std::function<void (const float*, uint32_t, int)> writer;
    std::atomic<int> state;
    std::array<float, 4096> stereo;
}
@end

@implementation NBridgeStreamSink
- (void)stream:(SCStream*)stream didStopWithError:(NSError*)error
{
    state.store (error.code == SCStreamErrorUserDeclined ? -2 : -1);
}

- (void)stream:(SCStream*)stream didOutputSampleBuffer:(CMSampleBufferRef)sample
        ofType:(SCStreamOutputType)type
{
    if (! writer || type != SCStreamOutputTypeAudio || ! CMSampleBufferDataIsReady (sample)) return;
    auto desc = CMSampleBufferGetFormatDescription (sample);
    const auto* fmt = desc ? CMAudioFormatDescriptionGetStreamBasicDescription (desc) : nullptr;
    if (! fmt || fmt->mFormatID != kAudioFormatLinearPCM || fmt->mBitsPerChannel != 32
        || ! (fmt->mFormatFlags & kAudioFormatFlagIsFloat) || fmt->mChannelsPerFrame != 2)
    {
        state.store (-3);
        return;
    }
    alignas (AudioBufferList) unsigned char storage[sizeof (AudioBufferList) + sizeof (AudioBuffer)] {};
    auto* list = reinterpret_cast<AudioBufferList*> (storage);
    CMBlockBufferRef retained = nullptr;
    if (CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer (sample, nullptr, list, sizeof storage,
            nullptr, nullptr, 0, &retained) != noErr) return;
    const auto count = CMSampleBufferGetNumSamples (sample);
    const auto rate = static_cast<int> (fmt->mSampleRate);
    auto& left = list->mBuffers[0];
    if (count > 0 && list->mNumberBuffers == 1 && left.mData
        && left.mDataByteSize / 8 >= count)
        writer (static_cast<const float*> (left.mData), static_cast<uint32_t> (count), rate);
    else if (count > 0 && list->mNumberBuffers == 2 && left.mData && list->mBuffers[1].mData
             && left.mDataByteSize / 4 >= count && list->mBuffers[1].mDataByteSize / 4 >= count)
    {
        const auto* a = static_cast<const float*> (left.mData);
        const auto* b = static_cast<const float*> (list->mBuffers[1].mData);
        for (CMItemCount i = 0; i < count;)
        {
            uint32_t n = 0;
            while (i < count && n < stereo.size() / 2)
            {
                stereo[2*n] = a[i];
                stereo[2*n+1] = b[i];
                ++n;
                ++i;
            }
            writer (stereo.data(), n, rate);
        }
    }
    if (retained) CFRelease (retained);
}
@end

namespace nbridge
{
namespace
{
juce::String stringOf (NSString* value)
{
    return value ? juce::String::fromUTF8 (value.UTF8String) : juce::String();
}

bool eligible (NSRunningApplication* app)
{
    return app && ! app.terminated && app.processIdentifier > 0
        && app.processIdentifier != getpid() && app.executableURL != nil;
}
}

std::vector<AudioDeviceInfo> AudioDeviceManager::enumeratePlaybackDevices()
{
    // ScreenCaptureKit follows the system mix. The picker supplies row zero.
    return {};
}
bool AudioDeviceManager::deviceExists (const juce::String& id) { return id.isEmpty(); }

std::vector<ApplicationInfo> ApplicationEnumerator::enumerateAudioApplications()
{
    std::vector<ApplicationInfo> result;
    @autoreleasepool
    {
        for (NSRunningApplication* app in NSWorkspace.sharedWorkspace.runningApplications)
            if (eligible (app) && app.activationPolicy == NSApplicationActivationPolicyRegular)
                result.push_back ({ static_cast<uint32_t> (app.processIdentifier), stringOf (app.localizedName),
                                    stringOf (app.executableURL.path), {}, false });
    }
    return result;
}

juce::String ApplicationEnumerator::processImagePath (uint32_t pid)
{
    auto* app = [NSRunningApplication runningApplicationWithProcessIdentifier:static_cast<pid_t> (pid)];
    return eligible (app) ? stringOf (app.executableURL.path) : juce::String();
}
uint32_t ApplicationEnumerator::findProcessIdByExecutablePath (const juce::String& path)
{
    for (auto& app : enumerateAudioApplications())
        if (app.executablePath == path) return app.pid;
    return 0;
}
juce::String ApplicationEnumerator::displayNameForImagePath (const juce::String& path)
{
    return juce::File (path).getFileNameWithoutExtension();
}

void AudioCaptureManager::workerMain (CaptureConfig config)
{
    const auto delay = [this] (int ms)
    {
        for (int i = 0; i < ms && ! stopRequested.load(); i += 25)
            juce::Thread::sleep (25);
    };
    const bool single = config.source == CaptureSource::Application;
    int retry = 500;
    while (! stopRequested.load())
    {
        @autoreleasepool
        {
            __block SCShareableContent* content = nil;
            __block NSError* failure = nil;
            auto ready = dispatch_semaphore_create (0);
            [SCShareableContent getShareableContentExcludingDesktopWindows:YES onScreenWindowsOnly:NO
                completionHandler:^(SCShareableContent* value, NSError* error) {
                    content = value;
                    failure = error;
                    dispatch_semaphore_signal (ready);
                }];
            bool finished = false;
            for (int i = 0; i < 600 && ! stopRequested.load(); ++i)
                if (dispatch_semaphore_wait (ready, dispatch_time (DISPATCH_TIME_NOW, 25000000)) == 0)
                {
                    finished = true;
                    break;
                }
            if (stopRequested.load()) return;
            if (! finished || failure || ! content.displays.count)
            {
                updateStatus (CaptureState::Error, "Audio capture unavailable",
                    "Allow Screen & System Audio Recording for your host in System Settings, then retry.");
                return;
            }
            SCDisplay* display = content.displays.firstObject;
            SCRunningApplication* target = nil;
            if (single)
            {
                for (SCRunningApplication* app in content.applications)
                {
                    auto pid = static_cast<uint32_t> (app.processID);
                    auto path = ApplicationEnumerator::processImagePath (pid);
                    if (path.isEmpty()) continue;
                    if (config.executablePath.isNotEmpty() ? path == config.executablePath : pid == config.processId)
                    {
                        target = app;
                        config.processId = pid;
                        config.executablePath = path;
                        break;
                    }
                }
            }
            if (! single || target)
            {
                SCContentFilter* filter = single
                    ? [[SCContentFilter alloc] initWithDisplay:display includingApplications:@[target] exceptingWindows:@[]]
                    : [[SCContentFilter alloc] initWithDisplay:display excludingApplications:@[] exceptingWindows:@[]];
                SCStreamConfiguration* options = [SCStreamConfiguration new];
                options.capturesAudio = YES;
                options.excludesCurrentProcessAudio = YES;
                options.channelCount = 2;
                options.sampleRate = config.requestedCaptureSampleRate == 44100 ? 44100 : 48000;
                options.width = 2;
                options.height = 2;
                options.minimumFrameInterval = CMTimeMake (1, 1);
                auto queue = dispatch_queue_create ("com.nbridge.audio", DISPATCH_QUEUE_SERIAL);
                NBridgeStreamSink* sink = [NBridgeStreamSink new];
                sink->state.store (0);
                AudioResampler converter;
                int currentRate = 0;
                sink->writer = [&] (const float* data, uint32_t frames, int rate)
                {
                    if (stopRequested.load()) return;
                    if (rate != currentRate)
                    {
                        if (! converter.configure (rate, config.destinationSampleRate)) return;
                        currentRate = rate;
                        captureSampleRate.store (rate);
                        updateFormatDescription ("2 ch, " + juce::String (rate) + " Hz, float 32-bit");
                    }
                    uint32_t n = 0;
                    auto* samples = converter.process (data, frames, n);
                    if (samples && n)
                    {
                        const auto written = fifo.write (samples, n);
                        if (written < n) reportOverrun (n - written);
                    }
                };
                SCStream* stream = [[SCStream alloc] initWithFilter:filter configuration:options delegate:sink];
                NSError* error = nil;
                if (! [stream addStreamOutput:sink type:SCStreamOutputTypeAudio sampleHandlerQueue:queue error:&error])
                {
                    sink->writer = {};
                    updateStatus (CaptureState::Error, "Cannot open audio stream", stringOf (error.localizedDescription));
                    return;
                }
                sessionEpoch.fetch_add (1);
                [stream startCaptureWithCompletionHandler:^(NSError* e) {
                    int pending = 0;
                    sink->state.compare_exchange_strong (pending, ! e ? 1 : e.code == SCStreamErrorUserDeclined ? -2 : -1);
                }];
                for (int i = 0; i < 150 && sink->state.load() == 0 && ! stopRequested.load(); ++i) delay (100);
                if (sink->state.load() == 1 && ! stopRequested.load())
                {
                    retry = 500;
                    updateStatus (CaptureState::Capturing, "Capturing", single ? config.applicationName : "System audio");
                    while (sink->state.load() == 1 && ! stopRequested.load())
                    {
                        @autoreleasepool
                        {
                            delay (500);
                            if (single && ApplicationEnumerator::processImagePath (config.processId) != config.executablePath) break;
                        }
                    }
                }
                dispatch_sync (queue, ^{ sink->writer = {}; });
                [stream removeStreamOutput:sink type:SCStreamOutputTypeAudio error:nullptr];
                auto stopped = dispatch_semaphore_create (0);
                [stream stopCaptureWithCompletionHandler:^(NSError*) { dispatch_semaphore_signal (stopped); }];
                dispatch_semaphore_wait (stopped, dispatch_time (DISPATCH_TIME_NOW, 500 * NSEC_PER_MSEC));
                if (stopRequested.load()) return;
                if (sink->state.load() <= -2)
                {
                    updateStatus (CaptureState::Error, "Audio capture stopped",
                        sink->state.load() == -2 ? "Check recording permission for the DAW." : "Unsupported stream format.");
                    return;
                }
            }
            if (! autoReconnect.load())
            {
                updateStatus (CaptureState::Error, "Source unavailable", "Select an available source and retry.");
                return;
            }
            updateStatus (CaptureState::Reconnecting, "Reconnecting", "Waiting for audio source");
            delay (retry);
            retry = std::min (retry * 2, 5000);
        }
    }
}
} // namespace nbridge
