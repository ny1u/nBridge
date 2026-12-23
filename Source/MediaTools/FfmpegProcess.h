#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>

namespace nbridge
{
struct ProcessResult
{
    bool started = false;
    bool cancelled = false;
    bool timedOut = false;
    unsigned long exitCode = 0;
};

// Runs an external command-line tool (FFmpeg) hidden, at below-normal
// priority, streaming its output line by line. The process lives in a job
// object, so it is terminated if the host unloads the plugin.
class FfmpegProcess
{
public:
    // Looks for ffmpeg.exe: next to the plugin binary, in the bundle's
    // Resources folder, %LOCALAPPDATA%\nBridge, then PATH.
    static juce::File locate();

    // Same lookup for another bundled tool (for example yt-dlp.exe).
    static juce::File locateTool (const juce::String& executableName);

    // Blocks the calling (worker) thread until the process exits, `cancel`
    // becomes true, or the optional timeout expires. `onLine` is called on the
    // same thread for each output line. A timeout of 0 means no time limit.
    static ProcessResult run (const juce::File& executable,
                              const juce::StringArray& arguments,
                              const std::function<void (const juce::String&)>& onLine,
                              const std::atomic<bool>& cancel,
                              int timeoutMs = 0);
};
} // namespace nbridge
