#include "Mp3Converter.h"

#include "FfmpegProcess.h"
#include "MediaTaskGate.h"

#include <algorithm>
#include <initializer_list>
#include <regex>

namespace nbridge
{
namespace
{
juce::StringArray toArgs (std::initializer_list<juce::String> items)
{
    juce::StringArray result;
    for (const auto& item : items)
        result.add (item);
    return result;
}

struct ProbeInfo
{
    double durationSeconds = 0.0;
    bool hasAudio = false;
    juce::String codec;
    int bitrateKbps = 0;
};

ProbeInfo probe (const juce::File& ffmpeg, const juce::File& input, const std::atomic<bool>& cancel)
{
    ProbeInfo info;

    // `ffmpeg -i file` with no output prints the stream list and exits with
    // an error code; the information is all we need.
    juce::StringArray lines;
    FfmpegProcess::run (ffmpeg,
                        toArgs ({ "-hide_banner", "-nostdin", "-i", input.getFullPathName() }),
                        [&lines] (const juce::String& line) { lines.add (line); },
                        cancel);

    static const std::regex durationRegex (R"(Duration:\s*(\d+):(\d+):(\d+(?:\.\d+)?))");
    static const std::regex audioRegex (R"(Audio:\s*([A-Za-z0-9_]+))");
    static const std::regex bitrateRegex (R"((\d+)\s*kb/s)");

    for (const auto& line : lines)
    {
        const std::string text = line.toStdString();
        std::smatch match;

        if (info.durationSeconds <= 0.0 && std::regex_search (text, match, durationRegex))
        {
            info.durationSeconds = std::stod (match[1].str()) * 3600.0
                                 + std::stod (match[2].str()) * 60.0
                                 + std::stod (match[3].str());
        }

        if (! info.hasAudio && line.contains ("Stream #") && std::regex_search (text, match, audioRegex))
        {
            info.hasAudio = true;
            info.codec = juce::String (match[1].str());

            std::smatch rate;
            const auto tail = text.substr (static_cast<size_t> (match.position (0)));
            if (std::regex_search (tail, rate, bitrateRegex))
                info.bitrateKbps = std::stoi (rate[1].str());
        }
    }

    return info;
}

juce::File uniqueOutput (const juce::File& folder, const juce::String& baseName)
{
    const auto safeName = juce::File::createLegalFileName (baseName);
    auto candidate = folder.getChildFile (safeName + ".mp3");

    for (int index = 1; candidate.exists() && index < 1000; ++index)
        candidate = folder.getChildFile (safeName + " (" + juce::String (index) + ").mp3");

    return candidate;
}

bool startsWithKnownProgressKey (const juce::String& line)
{
    static const char* keys[] { "frame=", "fps=", "stream_", "bitrate=", "total_size=", "out_time",
                                "dup_frames=", "drop_frames=", "speed=", "progress=" };
    for (const auto* key : keys)
        if (line.startsWith (key))
            return true;

    return false;
}
} // namespace

Mp3Converter::~Mp3Converter()
{
    cancelRequested.store (true, std::memory_order_release);
    jobCancel.store (true, std::memory_order_release);
    if (worker.joinable())
        worker.join();
}

juce::File Mp3Converter::findFfmpeg()
{
    return FfmpegProcess::locate();
}

bool Mp3Converter::isSupportedInput (const juce::File& file)
{
    static const juce::StringArray extensions { ".mp4", ".m4v", ".mov", ".mkv", ".webm", ".avi" };
    return file.existsAsFile() && extensions.contains (file.getFileExtension().toLowerCase());
}

int Mp3Converter::addFiles (const juce::Array<juce::File>& files)
{
    const std::lock_guard<std::mutex> lock (mutex);
    int added = 0;

    for (const auto& file : files)
    {
        if (! isSupportedInput (file))
            continue;

        const auto duplicate = std::any_of (jobs.begin(), jobs.end(), [&file] (const Mp3Job& job)
        {
            return job.input == file
                && (job.status == JobStatus::Queued || job.status == JobStatus::Running);
        });

        if (duplicate)
            continue;

        Mp3Job job;
        job.id = nextId++;
        job.input = file;
        job.sizeBytes = file.getSize();
        jobs.push_back (std::move (job));
        ++added;
    }

    return added;
}

int Mp3Converter::countQueued() const
{
    const std::lock_guard<std::mutex> lock (mutex);
    return static_cast<int> (std::count_if (jobs.begin(), jobs.end(), [] (const Mp3Job& job)
    {
        return job.status == JobStatus::Queued;
    }));
}

std::vector<Mp3Job> Mp3Converter::snapshot() const
{
    const std::lock_guard<std::mutex> lock (mutex);
    return jobs;
}

void Mp3Converter::clearFinished()
{
    const std::lock_guard<std::mutex> lock (mutex);
    jobs.erase (std::remove_if (jobs.begin(), jobs.end(), [] (const Mp3Job& job)
    {
        return job.status != JobStatus::Queued && job.status != JobStatus::Running;
    }), jobs.end());
}

bool Mp3Converter::removeJob (int jobId)
{
    const std::lock_guard<std::mutex> lock (mutex);
    const auto found = std::find_if (jobs.begin(), jobs.end(), [jobId] (const Mp3Job& job)
    {
        return job.id == jobId;
    });

    if (found == jobs.end())
        return false;

    // The job leaves the list immediately; a running FFmpeg process is
    // stopped so the entry can never come back when the conversion ends.
    if (found->status == JobStatus::Running)
        jobCancel.store (true, std::memory_order_release);

    jobs.erase (found);
    return true;
}

void Mp3Converter::clearAll()
{
    const std::lock_guard<std::mutex> lock (mutex);
    if (running.load (std::memory_order_acquire))
    {
        cancelRequested.store (true, std::memory_order_release);
        jobCancel.store (true, std::memory_order_release);
    }

    jobs.clear();
}

void Mp3Converter::restoreFinished (const juce::Array<juce::File>& outputs)
{
    const std::lock_guard<std::mutex> lock (mutex);
    for (const auto& file : outputs)
    {
        if (! file.existsAsFile())
            continue;

        const auto duplicate = std::any_of (jobs.begin(), jobs.end(), [&file] (const Mp3Job& job)
        {
            return job.status == JobStatus::Done && job.output == file;
        });

        if (duplicate)
            continue;

        Mp3Job job;
        job.id = nextId++;
        job.input = file;
        job.output = file;
        job.sizeBytes = file.getSize();
        job.status = JobStatus::Done;
        job.progress = 1.0;
        job.message = "Converted";
        jobs.push_back (std::move (job));
    }
}

bool Mp3Converter::jobExists (int jobId) const
{
    const std::lock_guard<std::mutex> lock (mutex);
    return std::any_of (jobs.begin(), jobs.end(), [jobId] (const Mp3Job& job)
    {
        return job.id == jobId;
    });
}

void Mp3Converter::update (int jobId, JobStatus status, double progress,
                           const juce::String& message, const juce::File& output)
{
    std::function<void (const juce::File&)> completionCallback;
    {
        const std::lock_guard<std::mutex> lock (mutex);
        for (auto& job : jobs)
        {
            if (job.id != jobId)
                continue;

            job.status = status;
            job.progress = juce::jlimit (0.0, 1.0, progress);
            job.message = message;
            if (output != juce::File())
            {
                job.output = output;
                job.sizeBytes = output.getSize();
            }

            if (status == JobStatus::Done && output != juce::File() && output.existsAsFile())
            {
                lastSuccessfulOutput = output;
                completionCallback = successfulConversionCallback;
            }

            break;
        }
    }

    if (completionCallback != nullptr)
        completionCallback (output);
}

juce::File Mp3Converter::getLastSuccessfulOutput() const
{
    const std::lock_guard<std::mutex> lock (mutex);
    return lastSuccessfulOutput;
}

void Mp3Converter::setSuccessfulConversionCallback (std::function<void (const juce::File&)> callback)
{
    const std::lock_guard<std::mutex> lock (mutex);
    successfulConversionCallback = std::move (callback);
}

juce::String Mp3Converter::start (const juce::File& outputFolder, int bitrateKbps)
{
    if (isBusy())
        return "A conversion is already running.";

    if (worker.joinable())
        worker.join();

    if (countQueued() == 0)
        return "Add at least one MP4 file first.";

    if (! outputFolder.exists() && ! outputFolder.createDirectory().wasOk())
        return "The output folder can't be created.";

    if (! outputFolder.hasWriteAccess())
        return "The output folder isn't writable. Choose another folder.";

    const auto ffmpeg = findFfmpeg();
    if (! ffmpeg.existsAsFile())
        return "FFmpeg was not found. Put ffmpeg.exe next to nBridge.vst3 (or add it to PATH).";

    if (! MediaTaskGate::tryAcquire())
        return "Another Media Tools task is running. Wait until it finishes.";

    cancelRequested.store (false, std::memory_order_release);
    running.store (true, std::memory_order_release);

    const auto bitrate = juce::jlimit (96, 320, bitrateKbps);
    worker = std::thread ([this, ffmpeg, outputFolder, bitrate]
    {
        workerMain (ffmpeg, outputFolder, bitrate);
    });

    return {};
}

void Mp3Converter::cancel()
{
    cancelRequested.store (true, std::memory_order_release);
    jobCancel.store (true, std::memory_order_release);

    // Jobs that never started are cancelled immediately; the running job is
    // updated by the worker once FFmpeg has been stopped.
    const std::lock_guard<std::mutex> lock (mutex);
    for (auto& job : jobs)
        if (job.status == JobStatus::Queued && running.load (std::memory_order_acquire))
        {
            job.status = JobStatus::Cancelled;
            job.message = "Cancelled";
        }
}

void Mp3Converter::workerMain (juce::File ffmpeg, juce::File outputFolder, int bitrate)
{
    for (;;)
    {
        Mp3Job job;
        bool found = false;
        {
            const std::lock_guard<std::mutex> lock (mutex);
            for (auto& candidate : jobs)
            {
                if (candidate.status == JobStatus::Queued)
                {
                    candidate.status = JobStatus::Running;
                    candidate.progress = 0.0;
                    candidate.message = "Analysing";
                    job = candidate;
                    found = true;
                    jobCancel.store (false, std::memory_order_release);
                    break;
                }
            }
        }

        if (! found || cancelRequested.load (std::memory_order_acquire))
        {
            if (found)
                update (job.id, JobStatus::Cancelled, 0.0, "Cancelled");
            break;
        }

        if (! job.input.existsAsFile())
        {
            update (job.id, JobStatus::Failed, 0.0, "The file no longer exists");
            continue;
        }

        const auto info = probe (ffmpeg, job.input, jobCancel);
        if (cancelRequested.load (std::memory_order_acquire))
        {
            update (job.id, JobStatus::Cancelled, 0.0, "Cancelled");
            break;
        }

        // The entry was removed while it was being analysed.
        if (jobCancel.load (std::memory_order_acquire) || ! jobExists (job.id))
            continue;

        if (! info.hasAudio)
        {
            update (job.id, JobStatus::Failed, 0.0, "This file has no audio track");
            continue;
        }

        const auto finalFile = uniqueOutput (outputFolder, job.input.getFileNameWithoutExtension());
        const auto partFile = finalFile.withFileExtension ("mp3.part");

        // Keep the original stream untouched when it already is MP3 at or
        // below the requested bitrate; otherwise encode with LAME.
        const auto canCopy = info.codec.equalsIgnoreCase ("mp3")
                          && info.bitrateKbps > 0 && info.bitrateKbps <= bitrate;

        auto args = toArgs ({ "-hide_banner", "-nostdin", "-loglevel", "error",
                              "-i", job.input.getFullPathName(),
                              "-vn", "-sn", "-dn", "-map", "0:a:0", "-map_metadata", "0" });
        if (canCopy)
        {
            args.add ("-c:a");
            args.add ("copy");
        }
        else
        {
            args.add ("-c:a");
            args.add ("libmp3lame");
            args.add ("-b:a");
            args.add (juce::String (bitrate) + "k");
        }

        for (const auto& item : toArgs ({ "-id3v2_version", "3", "-f", "mp3", "-progress", "pipe:1",
                                          "-nostats", "-y", partFile.getFullPathName() }))
            args.add (item);

        update (job.id, JobStatus::Running, 0.0, canCopy ? "Copying audio stream" : "Converting");

        juce::StringArray errors;
        const auto result = FfmpegProcess::run (ffmpeg, args,
            [&] (const juce::String& line)
            {
                if (line.startsWith ("out_time_us=") || line.startsWith ("out_time_ms="))
                {
                    const auto microseconds = line.fromFirstOccurrenceOf ("=", false, false).getDoubleValue();
                    if (info.durationSeconds > 0.0)
                        update (job.id, JobStatus::Running, microseconds / 1.0e6 / info.durationSeconds,
                                canCopy ? "Copying audio stream" : "Converting");
                }
                else if (! startsWithKnownProgressKey (line))
                {
                    errors.add (line);
                    if (errors.size() > 4)
                        errors.remove (0);
                }
            },
            jobCancel);

        if (result.cancelled)
        {
            partFile.deleteFile();
            if (cancelRequested.load (std::memory_order_acquire))
            {
                update (job.id, JobStatus::Cancelled, 0.0, "Cancelled");
                break;
            }

            // Only this entry was removed: carry on with the rest of the queue.
            continue;
        }

        if (! result.started)
        {
            update (job.id, JobStatus::Failed, 0.0, "FFmpeg could not be started");
            continue;
        }

        if (result.exitCode != 0 || ! partFile.existsAsFile())
        {
            partFile.deleteFile();
            update (job.id, JobStatus::Failed, 0.0,
                    errors.isEmpty() ? "FFmpeg failed (code " + juce::String (static_cast<int> (result.exitCode)) + ")"
                                     : errors[errors.size() - 1]);
            continue;
        }

        if (! jobExists (job.id))
        {
            // Removed at the very end of the conversion: it must not come back.
            partFile.deleteFile();
            continue;
        }

        if (! partFile.moveFileTo (finalFile))
        {
            partFile.deleteFile();
            update (job.id, JobStatus::Failed, 0.0, "The MP3 could not be saved to the output folder");
            continue;
        }

        update (job.id, JobStatus::Done, 1.0,
                canCopy ? "Converted (stream copied, no re-encoding)" : "Converted " + juce::String (bitrate) + " kbps",
                finalFile);
    }

    running.store (false, std::memory_order_release);
    MediaTaskGate::release();
}
} // namespace nbridge
