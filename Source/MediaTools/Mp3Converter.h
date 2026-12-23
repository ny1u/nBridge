#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace nbridge
{
enum class JobStatus { Queued, Running, Done, Failed, Cancelled };

struct Mp3Job
{
    int id = 0;
    juce::File input;
    juce::File output;
    int64_t sizeBytes = 0;
    JobStatus status = JobStatus::Queued;
    double progress = 0.0;      // 0..1
    juce::String message;       // result / error text
};

// Sequential MP4 (or other video/audio container) -> MP3 batch converter.
// Runs FFmpeg as a separate low-priority process on a worker thread that only
// exists while a batch is running. All public functions are UI-thread calls.
class Mp3Converter
{
public:
    Mp3Converter() = default;
    ~Mp3Converter();

    static bool isSupportedInput (const juce::File& file);

    // Returns the number of files that were actually added (duplicates and
    // unsupported files are skipped).
    int addFiles (const juce::Array<juce::File>& files);

    // Starts converting every queued job. Returns an error text, or an empty
    // string when the batch started.
    juce::String start (const juce::File& outputFolder, int bitrateKbps);

    void cancel();
    void clearFinished();

    // Removes one job in any state from the list. Nothing on disk is deleted
    // except the unfinished temporary file of a conversion that is stopped:
    //  - waiting job:     simply leaves the queue;
    //  - converting job:  its FFmpeg process is stopped, the partial file is
    //                     removed, and the worker moves on to the next job;
    //  - finished/failed: only the list entry goes away (the MP3 stays on disk).
    bool removeJob (int jobId);

    // Removes every job (all states) from the list. A running conversion is
    // stopped; finished MP3 files stay on disk.
    void clearAll();

    // Re-adds finished outputs (e.g. after the host was restarted) as
    // already-converted entries. Missing files are skipped.
    void restoreFinished (const juce::Array<juce::File>& outputs);
    bool isBusy() const noexcept { return running.load (std::memory_order_acquire); }

    std::vector<Mp3Job> snapshot() const;
    int countQueued() const;

    // The output of the most recent job that actually finished and was saved.
    // Additive read-only state for the draggable "last converted file" row.
    juce::File getLastSuccessfulOutput() const;
    void setSuccessfulConversionCallback (std::function<void (const juce::File&)> callback);

    static juce::File findFfmpeg();

private:
    void workerMain (juce::File ffmpeg, juce::File outputFolder, int bitrate);
    void update (int jobId, JobStatus status, double progress, const juce::String& message,
                 const juce::File& output = {});
    bool jobExists (int jobId) const;

    mutable std::mutex mutex;
    std::vector<Mp3Job> jobs;
    juce::File lastSuccessfulOutput;
    std::function<void (const juce::File&)> successfulConversionCallback;
    int nextId = 1;

    std::thread worker;
    std::atomic<bool> running { false };
    std::atomic<bool> cancelRequested { false };
    // Stops only the job that is converting right now (used when it is removed).
    std::atomic<bool> jobCancel { false };
};
} // namespace nbridge
