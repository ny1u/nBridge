#import <AppKit/AppKit.h>
#import <AVFoundation/AVFoundation.h>
#include "TestSignal.h"
#include <unistd.h>

// Each fixture runs in its own regular .app so the production enumerator sees it.
int main (int argc, char** argv)
{
    @autoreleasepool
    {
        if (argc != 3) return 1;
        const int hz = atoi (argv[1]);
        if (hz != 440 && hz != 1000) return 1;
        NSString* ready = [NSString stringWithUTF8String:argv[2]];
        auto* app = NSApplication.sharedApplication;
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        auto* window = [[NSWindow alloc] initWithContentRect:NSMakeRect (hz / 2, 100, 160, 80)
            styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
        window.title = NSProcessInfo.processInfo.processName;
        [app finishLaunching];
        [window orderFrontRegardless];

        auto* engine = [[AVAudioEngine alloc] init];
        auto* player = [[AVAudioPlayerNode alloc] init];
        auto* format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:48000 channels:2];
        auto* buffer = [[AVAudioPCMBuffer alloc] initWithPCMFormat:format frameCapacity:48000];
        buffer.frameLength = 48000;
        const auto tone = nbridge_test::generateSine (48000, 48000, hz);
        for (int i = 0; i < 48000; ++i)
            for (int ch = 0; ch < 2; ++ch)
                buffer.floatChannelData[ch][i] = tone[2 * i + ch] * 0.125f;
        [engine attachNode:player];
        [engine connect:player to:engine.mainMixerNode format:format];
        NSError* error = nil;
        if (! [engine startAndReturnError:&error])
        {
            NSLog (@"No playback: %@", error);
            return 2;
        }
        [player scheduleBuffer:buffer atTime:nil options:AVAudioPlayerNodeBufferLoops completionHandler:nil];
        [player play];
        NSDate* limit = [NSDate dateWithTimeIntervalSinceNow:120];
        bool announced = false;
        while (limit.timeIntervalSinceNow > 0 && engine.isRunning && player.isPlaying)
        {
            @autoreleasepool
            {
                AVAudioTime* render = player.lastRenderTime;
                if (! announced && render && [player playerTimeForNodeTime:render].sampleTime > 4800)
                {
                    announced = [[NSString stringWithFormat:@"%d", getpid()] writeToFile:ready
                        atomically:YES encoding:NSUTF8StringEncoding error:&error];
                }
                if ([NSFileManager.defaultManager fileExistsAtPath:[ready stringByAppendingString:@".stop"]]) break;
                NSEvent* event = [app nextEventMatchingMask:NSEventMaskAny
                    untilDate:[NSDate dateWithTimeIntervalSinceNow:0.02] inMode:NSDefaultRunLoopMode dequeue:YES];
                if (event) [app sendEvent:event];
            }
        }
        [player stop];
        [engine stop];
        return announced ? 0 : 3;
    }
}
