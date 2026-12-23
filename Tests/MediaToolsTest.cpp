#include "MediaTools/FfmpegProcess.h"
#include "MediaTools/LinkImporter.h"
#include "MediaTools/Mp3Converter.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <thread>

using namespace nbridge;

namespace
{
bool check (bool condition, const char* message)
{
    if (! condition)
        std::cout << "FAIL: " << message << "\n";
    return condition;
}

bool waitIdle (Mp3Converter& converter, int timeoutMs)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds (timeoutMs);
    while (converter.isBusy() && std::chrono::steady_clock::now() < end)
        std::this_thread::sleep_for (std::chrono::milliseconds (50));
    return ! converter.isBusy();
}

bool waitImport (LinkImporter& importer, int timeoutMs)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds (timeoutMs);
    while (importer.isBusy() && std::chrono::steady_clock::now() < end)
        std::this_thread::sleep_for (std::chrono::milliseconds (50));
    return ! importer.isBusy();
}

// Minimal one-shot HTTP server so the download path is tested without relying
// on a third-party host. The body is sent in small chunks so cancellation can
// be exercised in the middle of a transfer.
class TestHttpServer
{
public:
    TestHttpServer (size_t size, int delayMs) : delay (delayMs)
    {
        payload.setSize (size);
        for (int candidate = 46000; candidate < 46100 && port == 0; ++candidate)
            if (listener.createListener (candidate, "127.0.0.1"))
                port = candidate;

        if (port > 0)
        {
            worker = std::thread ([this] { serve(); });
            // Give the worker time to reach waitForNextConnection()/listen().
            std::this_thread::sleep_for (std::chrono::milliseconds (20));
        }
    }

    ~TestHttpServer()
    {
        stop.store (true);
        listener.close();
        if (worker.joinable())
            worker.join();
    }

    bool isOk() const noexcept { return port > 0; }
    int64_t getPayloadSize() const noexcept { return static_cast<int64_t> (payload.getSize()); }
    juce::String url (const juce::String& name) const
    {
        return "http://127.0.0.1:" + juce::String (port) + "/" + name;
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
                          + juce::String (getPayloadSize()) + "\r\nConnection: close\r\n\r\n";
        if (! writeAll (*client, header.toRawUTF8(), header.getNumBytesAsUTF8()))
            return;

        const auto* data = static_cast<const char*> (payload.getData());
        constexpr size_t chunk = 16 * 1024;
        for (size_t offset = 0; offset < payload.getSize() && ! stop.load(); offset += chunk)
        {
            const auto count = static_cast<int> (juce::jmin (chunk, payload.getSize() - offset));
            if (! writeAll (*client, data + offset, count))
                break;
            if (delay > 0)
                std::this_thread::sleep_for (std::chrono::milliseconds (delay));
        }

        // Keep the connection open briefly so the client reads the whole body
        // instead of seeing a reset when the socket is destroyed.
        std::this_thread::sleep_for (std::chrono::milliseconds (500));
    }

    juce::StreamingSocket listener;
    juce::MemoryBlock payload;
    int delay = 0;
    int port = 0;
    std::atomic<bool> stop { false };
    std::thread worker;
};
} // namespace

int main (int argc, char** argv)
{
    bool online = false;
    bool downloads = false;
    juce::String locateSuffix;
    juce::String spotifyProbe;

    for (int i = 1; i < argc; ++i)
    {
        const juce::String arg (argv[i]);
        if (arg == "--online")
            online = true;
        else if (arg == "--downloads")
            downloads = true;
        else if (arg == "--locate" && i + 1 < argc)
            locateSuffix = juce::String::fromUTF8 (argv[++i]);
        else if (arg == "--spotify-metadata" && i + 1 < argc)
            spotifyProbe = juce::String::fromUTF8 (argv[++i]);
    }

    if (locateSuffix.isNotEmpty())
    {
        // Used to verify FfmpegProcess::locate() from the real VST3 layout: the
        // executable is copied into nBridge.vst3/Contents/x86_64-win and must
        // find ..\Resources\ffmpeg.exe.
        const auto located = FfmpegProcess::locate();
        std::cout << "FFmpeg located at: " << located.getFullPathName() << "\n";

        const auto normalised = located.getFullPathName().replaceCharacter ('/', '\\');
        if (! located.existsAsFile()
            || ! normalised.endsWithIgnoreCase (locateSuffix.replaceCharacter ('/', '\\')))
        {
            std::cout << "FAIL: expected a path ending with " << locateSuffix << "\n";
            return 1;
        }

        std::cout << "Locate test passed\n";
        return 0;
    }

    // Link classification (no network).
    if (! check (LinkImporter::classify ("https://www.youtube.com/watch?v=x").platform == LinkPlatform::YouTube, "YouTube link")
        || ! check (LinkImporter::classify ("https://youtu.be/x").platform == LinkPlatform::YouTube, "youtu.be link")
        || ! check (LinkImporter::classify ("https://soundcloud.com/ny1u/track").platform == LinkPlatform::SoundCloud, "SoundCloud link")
        || ! check (LinkImporter::classify ("https://open.spotify.com/track/abc").spotifyType == "track", "Spotify track link")
        || ! check (LinkImporter::classify ("https://open.spotify.com/album/abc").spotifyType == "album", "Spotify album link")
        || ! check (LinkImporter::classify ("https://open.spotify.com/playlist/abc").spotifyType == "playlist", "Spotify playlist link")
        || ! check (LinkImporter::classify ("https://example.com/a/b.mp3").platform == LinkPlatform::DirectFile, "direct mp3 link")
        || ! check (LinkImporter::classify ("https://example.com/page.html").platform == LinkPlatform::Unknown, "web page is unsupported")
        || ! check (LinkImporter::classify ("ftp://example.com/a.mp3").platform == LinkPlatform::Unknown, "non-http scheme is unsupported")
        || ! check (LinkImporter::classify ("notyoutube.com/x").platform == LinkPlatform::Unknown, "look-alike host is unsupported"))
        return 1;

    // Spotify candidates are accepted only when the original version is
    // unambiguous. These rules run without network access.
    {
        const juce::StringArray artists { "Rick Astley" };
        const juce::String album ("Whenever You Need Somebody");
        SpotifyCandidateInfo candidate;
        candidate.title = "Rick Astley - Never Gonna Give You Up (Official Music Video)";
        candidate.channel = "Rick Astley";
        candidate.durationSeconds = 214;

        if (! check (LinkImporter::evaluateSpotifyCandidate (
                         "Never Gonna Give You Up", artists, album, 213, candidate).accepted,
                     "an exact title/artist/duration match was not accepted"))
            return 1;

        const juce::String alteredVersions[] {
            "Never Gonna Give You Up (Remix)",
            "Never Gonna Give You Up (Cover)",
            "Never Gonna Give You Up (Live)",
            "Never Gonna Give You Up (Sped Up)",
            "Never Gonna Give You Up (Slowed + Reverb)",
            "Never Gonna Give You Up (Mashup)"
        };
        for (const auto& title : alteredVersions)
        {
            auto altered = candidate;
            altered.title = "Rick Astley - " + title;
            const auto match = LinkImporter::evaluateSpotifyCandidate (
                "Never Gonna Give You Up", artists, album, 213, altered);
            if (! check (! match.accepted && ! match.uncertain,
                         "an altered Spotify version was not rejected"))
                return 1;
        }

        auto wrongArtist = candidate;
        wrongArtist.title = "Never Gonna Give You Up";
        wrongArtist.channel = "Another Artist";
        if (! check (! LinkImporter::evaluateSpotifyCandidate (
                         "Never Gonna Give You Up", artists, album, 213, wrongArtist).accepted,
                     "a result with the wrong artist was accepted"))
            return 1;

        auto wrongDuration = candidate;
        wrongDuration.durationSeconds = 300;
        if (! check (! LinkImporter::evaluateSpotifyCandidate (
                         "Never Gonna Give You Up", artists, album, 213, wrongDuration).accepted,
                     "a result with a large duration difference was accepted"))
            return 1;

        auto unknownDuration = candidate;
        unknownDuration.durationSeconds = 0;
        const auto uncertain = LinkImporter::evaluateSpotifyCandidate (
            "Never Gonna Give You Up", artists, album, 213, unknownDuration);
        if (! check (uncertain.uncertain && ! uncertain.accepted,
                     "an unverifiable match must require confirmation"))
            return 1;

        auto wrongAlbum = candidate;
        wrongAlbum.album = "Greatest Hits";
        if (! check (! LinkImporter::evaluateSpotifyCandidate (
                         "Never Gonna Give You Up", artists, album, 213, wrongAlbum).accepted,
                     "a result from a different album was accepted"))
            return 1;

        auto matchingAlbum = candidate;
        matchingAlbum.album = album;
        if (! check (LinkImporter::evaluateSpotifyCandidate (
                         "Never Gonna Give You Up", artists, album, 213, matchingAlbum).accepted,
                     "a matching album was rejected"))
            return 1;

        SpotifyCandidateInfo shortArtist;
        shortArtist.title = "U2 - With or Without You";
        shortArtist.channel = "U2";
        shortArtist.durationSeconds = 296;
        if (! check (LinkImporter::evaluateSpotifyCandidate (
                         "With or Without You", { "U2" }, "The Joshua Tree", 295, shortArtist).accepted,
                     "a two-character artist name was rejected"))
            return 1;

        SpotifyCandidateInfo warhorse;
        warhorse.title = "2hollis - Warhorse (Audio Visual)";
        warhorse.channel = "2hollis";
        warhorse.durationSeconds = 240;
        if (! check (LinkImporter::evaluateSpotifyCandidate (
                         "Warhorse", { "2hollis" }, "Warhorse", 240, warhorse).accepted,
                     "the original Warhorse audio visual was rejected"))
            return 1;

        auto warhorseRemix = warhorse;
        warhorseRemix.title = "2hollis - Warhorse (cross rebirth Remix) [Live]";
        warhorseRemix.durationSeconds = 258;
        const auto rejectedRemix = LinkImporter::evaluateSpotifyCandidate (
            "Warhorse", { "2hollis" }, "Warhorse", 240, warhorseRemix);
        if (! check (! rejectedRemix.accepted && ! rejectedRemix.uncertain,
                     "a Warhorse remix/live version was not rejected"))
            return 1;

        auto relaxedMetadata = candidate;
        relaxedMetadata.title = "2 Hollis - WARHORSE!!!";
        relaxedMetadata.channel = "2 Hollis";
        relaxedMetadata.durationSeconds = 249;
        if (! check (LinkImporter::evaluateSpotifyCandidate (
                         "Warhorse", { "2hollis" }, "Warhorse", 240, relaxedMetadata).accepted,
                     "normalised artist/title and a small duration difference were rejected"))
            return 1;
    }

    const auto ffmpeg = FfmpegProcess::locate();
    if (! ffmpeg.existsAsFile())
    {
        std::cout << "SKIP: ffmpeg.exe not found - converter tests not run\n";
        std::cout << "Media tools tests passed (classification only)\n";
        return 0;
    }

    const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("nBridgeMediaTest");
    temp.deleteRecursively();
    temp.createDirectory();

    if (spotifyProbe.isNotEmpty())
    {
        const auto folder = temp.getChildFile ("spotify metadata probe");
        folder.createDirectory();
        LinkImporter importer;
        const auto error = importer.begin (spotifyProbe, folder);
        if (! check (error.isEmpty(), error.toRawUTF8()))
            return 1;

        const auto deadline = juce::Time::currentTimeMillis() + 60000;
        auto snapshot = importer.snapshot();
        while (importer.isBusy() && snapshot.trackCount == 0
               && juce::Time::currentTimeMillis() < deadline)
        {
            juce::Thread::sleep (25);
            snapshot = importer.snapshot();
        }

        const auto loaded = snapshot.trackCount > 0;
        std::cout << "Spotify metadata: " << snapshot.title
                  << " | tracks: " << snapshot.trackCount
                  << " | message: " << snapshot.message << "\n";
        if (importer.isBusy())
        {
            importer.cancel();
            waitImport (importer, 20000);
        }

        temp.deleteRecursively();
        return check (loaded, "Spotify metadata did not load") ? 0 : 1;
    }

    const auto video = temp.getChildFile ("with audio.mp4");
    const auto silentVideo = temp.getChildFile ("no audio.mp4");
    const auto outDir = temp.getChildFile ("out");

    std::atomic<bool> noCancel { false };
    const auto runFfmpeg = [&] (const juce::StringArray& args)
    {
        return FfmpegProcess::run (ffmpeg, args, nullptr, noCancel);
    };

    juce::StringArray a;
    for (auto item : { "-y", "-loglevel", "error", "-f", "lavfi", "-i", "sine=frequency=440:duration=3",
                       "-f", "lavfi", "-i", "color=c=black:s=64x64:d=3", "-shortest",
                       "-c:v", "mpeg4", "-c:a", "aac",
                       "-metadata", "title=Test Track", "-metadata", "artist=nBridge",
                       video.getFullPathName().toRawUTF8() })
        a.add (item);

    juce::StringArray b;
    for (auto item : { "-y", "-loglevel", "error", "-f", "lavfi", "-i", "color=c=black:s=64x64:d=1",
                       "-c:v", "mpeg4", silentVideo.getFullPathName().toRawUTF8() })
        b.add (item);

    if (! check (runFfmpeg (a).exitCode == 0 && video.existsAsFile(), "could not create the test video")
        || ! check (runFfmpeg (b).exitCode == 0 && silentVideo.existsAsFile(), "could not create the silent test video"))
        return 1;

    for (auto extension : { "mov", "mkv", "webm" })
    {
        const auto input = video.withFileExtension (extension);
        juce::StringArray args { "-y", "-loglevel", "error", "-i", video.getFullPathName() };
        if (juce::String (extension) == "webm")
            args.addArray (juce::StringArray { "-vn", "-c:a", "libopus" });
        else
            args.addArray (juce::StringArray { "-c", "copy" });
        args.add (input.getFullPathName());
        Mp3Converter probe;
        if (! check (runFfmpeg (args).exitCode == 0 && input.existsAsFile(), "container fixture failed")
            || ! check (probe.addFiles ({ input }) == 1 && probe.start (outDir, 192).isEmpty()
                        && waitIdle (probe, 30000) && probe.snapshot().size() == 1
                        && probe.snapshot().front().status == JobStatus::Done, "container conversion failed"))
            return 1;
    }

    Mp3Converter converter;
    juce::Array<juce::File> files;
    files.add (video);
    files.add (silentVideo);
    files.add (temp.getChildFile ("notes.txt")); // unsupported, must be ignored

    if (! check (converter.addFiles (files) == 2, "only the two videos should be queued")
        || ! check (converter.addFiles (files) == 0, "duplicates must not be queued twice"))
        return 1;

    juce::File conversionCallbackFile;
    int conversionCallbacks = 0;
    converter.setSuccessfulConversionCallback ([&] (const juce::File& file)
    {
        ++conversionCallbacks;
        conversionCallbackFile = file;
    });

    const auto error = converter.start (outDir, 192);
    if (! check (error.isEmpty(), error.toRawUTF8()) || ! check (waitIdle (converter, 60000), "conversion timed out"))
        return 1;

    const auto jobs = converter.snapshot();
    if (! check (jobs.size() == 2, "expected two jobs")
        || ! check (jobs[0].status == JobStatus::Done && jobs[0].output.existsAsFile() && jobs[0].output.getSize() > 1000,
                    "the MP4 with audio was not converted to an MP3")
        || ! check (jobs[1].status == JobStatus::Failed, "a file without audio must fail with a clear message")
        || ! check (outDir.findChildFiles (juce::File::findFiles, false, "*.part").isEmpty(), "temporary .part files were left behind")
        || ! check (conversionCallbacks == 1 && conversionCallbackFile == jobs[0].output,
                    "only the successful MP3 must reach the completion callback")
        || ! check (converter.getLastSuccessfulOutput() == jobs[0].output,
                    "the last converted file is not the successful MP3"))
        return 1;

    converter.setSuccessfulConversionCallback (nullptr);

    // Duration and tags survive the conversion.
    const auto probeText = [&] (const juce::File& file)
    {
        juce::StringArray args { "-hide_banner", "-nostdin", "-i", file.getFullPathName() };
        juce::StringArray lines;
        FfmpegProcess::run (ffmpeg, args, [&lines] (const juce::String& line) { lines.add (line); }, noCancel);
        return lines.joinIntoString ("\n");
    };

    const auto outputText = probeText (jobs[0].output);
    if (! check (outputText.contains ("Duration: 00:00:03"), "the MP3 duration is wrong")
        || ! check (outputText.contains ("Audio: mp3"), "the output is not MP3")
        || ! check (outputText.contains ("Test Track"), "the title tag was not preserved"))
        return 1;

    // Every supported bitrate.
    for (const int kbps : { 128, 256, 320 })
    {
        converter.clearFinished();
        converter.addFiles ({ video });
        const auto folder = temp.getChildFile ("out " + juce::String (kbps));
        if (! check (converter.start (folder, kbps).isEmpty(), "bitrate batch did not start")
            || ! check (waitIdle (converter, 60000), "bitrate conversion timed out"))
            return 1;

        const auto bitrateJobs = converter.snapshot();
        if (! check (bitrateJobs.size() == 1 && bitrateJobs[0].status == JobStatus::Done
                         && bitrateJobs[0].output.existsAsFile() && bitrateJobs[0].output.getSize() > 1000,
                     "conversion at a requested bitrate failed"))
            return 1;
    }

    // Batch of two valid files.
    converter.clearFinished();
    const auto secondVideo = temp.getChildFile ("second.mp4");
    if (! check (video.copyFileTo (secondVideo), "could not copy the second test video"))
        return 1;

    juce::Array<juce::File> batch;
    batch.add (video);
    batch.add (secondVideo);
    if (! check (converter.addFiles (batch) == 2, "batch files were not queued")
        || ! check (converter.start (temp.getChildFile ("batch"), 128).isEmpty(), "batch did not start")
        || ! check (waitIdle (converter, 60000), "batch conversion timed out"))
        return 1;

    const auto batchJobs = converter.snapshot();
    if (! check (batchJobs.size() == 2, "expected two batch jobs")
        || ! check (batchJobs[0].status == JobStatus::Done && batchJobs[1].status == JobStatus::Done,
                    "not all batch files were converted")
        || ! check (batchJobs[0].output != batchJobs[1].output, "batch outputs must not overwrite each other"))
        return 1;

    // Non-ASCII names with spaces and parentheses.
    converter.clearFinished();
    const auto weird = temp.getChildFile (juce::String::fromUTF8 ("Тест (демо) [1].mp4"));
    if (! check (video.copyFileTo (weird), "could not create the non-ASCII test video")
        || ! check (converter.addFiles ({ weird }) == 1, "the non-ASCII file was not queued")
        || ! check (converter.start (temp.getChildFile ("names"), 320).isEmpty(), "non-ASCII batch did not start")
        || ! check (waitIdle (converter, 60000), "non-ASCII conversion timed out"))
        return 1;

    const auto nameJobs = converter.snapshot();
    if (! check (nameJobs.size() == 1 && nameJobs[0].status == JobStatus::Done
                     && nameJobs[0].output.existsAsFile(), "the non-ASCII file was not converted")
        || ! check (nameJobs[0].output.getFileName().contains ("Тест"), "the non-ASCII name was not kept"))
        return 1;

    // Per-file queue removal keeps the remaining order and never deletes the
    // active job.
    converter.clearFinished();
    if (! check (converter.addFiles ({ video, secondVideo }) == 2,
                 "queue removal test files were not queued"))
        return 1;

    const auto queued = converter.snapshot();
    if (! check (queued.size() == 2, "expected two queued removal jobs")
        || ! check (converter.removeJob (queued[0].id), "a queued job was not removed")
        || ! check (! converter.removeJob (queued[0].id), "a removed job could be removed twice"))
        return 1;

    const auto remaining = converter.snapshot();
    if (! check (remaining.size() == 1 && remaining[0].id == queued[1].id,
                 "removing a queued job reordered the rest"))
        return 1;
    converter.removeJob (remaining[0].id);

    // A path that cannot be used as a folder must be rejected up front.
    converter.clearFinished();
    converter.addFiles ({ video });
    const auto blocker = temp.getChildFile ("not a folder.txt");
    blocker.replaceWithText ("x");
    if (! check (converter.start (blocker.getChildFile ("out"), 192).isNotEmpty(),
                 "an unwritable output folder was accepted"))
        return 1;

    // Removing a converting job stops only that job: its partial file is deleted,
    // the entry never comes back, and the next waiting file still converts.
    {
        const auto removalLong = temp.getChildFile ("removal-long.mp4");
        juce::StringArray removalArgs { "-y", "-loglevel", "error", "-f", "lavfi", "-i", "sine=frequency=330:duration=300",
                                        "-c:a", "aac", removalLong.getFullPathName() };
        if (! check (runFfmpeg (removalArgs).exitCode == 0 && removalLong.existsAsFile(),
                     "could not create the removal test file"))
            return 1;

        Mp3Converter removalConverter;
        const auto removalFolder = temp.getChildFile ("removal");
        if (! check (removalConverter.addFiles ({ removalLong, video }) == 2, "removal test files were not queued")
            || ! check (removalConverter.start (removalFolder, 320).isEmpty(), "the removal batch did not start"))
            return 1;

        std::this_thread::sleep_for (std::chrono::milliseconds (600));
        const auto before = removalConverter.snapshot();
        if (! check (before.size() == 2 && before[0].status == JobStatus::Running
                         && before[1].status == JobStatus::Queued, "unexpected queue state before removal"))
            return 1;

        if (! check (removalConverter.removeJob (before[0].id), "the converting job could not be removed")
            || ! check (removalConverter.snapshot().size() == 1, "the removed job is still listed"))
            return 1;

        if (! check (waitIdle (removalConverter, 60000), "the queue did not continue after a removal"))
            return 1;

        const auto after = removalConverter.snapshot();
        if (! check (after.size() == 1 && after[0].status == JobStatus::Done && after[0].input == video
                         && after[0].output.existsAsFile(),
                     "the next file was not converted after removing the running one")
            || ! check (removalFolder.findChildFiles (juce::File::findFiles, false, "*.part").isEmpty(),
                        "a removed conversion left a .part file")
            || ! check (removalFolder.findChildFiles (juce::File::findFiles, false, "*.mp3").size() == 1,
                        "the removed job produced an MP3 anyway"))
            return 1;

        // Removing a finished entry only drops the list entry.
        if (! check (removalConverter.removeJob (after[0].id) && after[0].output.existsAsFile(),
                     "removing a converted entry deleted the MP3"))
            return 1;

        // Clear (all states) stops a running conversion and empties the queue.
        if (! check (removalConverter.addFiles ({ removalLong }) == 1, "clear test file was not queued")
            || ! check (removalConverter.start (removalFolder, 320).isEmpty(), "the clear batch did not start"))
            return 1;
        std::this_thread::sleep_for (std::chrono::milliseconds (600));
        removalConverter.clearAll();
        if (! check (removalConverter.snapshot().empty(), "clearAll left entries in the queue")
            || ! check (waitIdle (removalConverter, 20000), "clearAll did not stop the worker")
            || ! check (removalConverter.snapshot().empty(), "an entry came back after clearAll")
            || ! check (removalFolder.findChildFiles (juce::File::findFiles, false, "*.part").isEmpty(),
                        "clearAll left a .part file"))
            return 1;
    }

    // Cancel while FFmpeg is actually converting a long file.
    const auto longVideo = temp.getChildFile ("long.mp4");
    juce::StringArray longArgs { "-y", "-loglevel", "error", "-f", "lavfi", "-i", "sine=frequency=330:duration=300",
                                 "-c:a", "aac", longVideo.getFullPathName() };
    if (! check (runFfmpeg (longArgs).exitCode == 0 && longVideo.existsAsFile(), "could not create the long test file"))
        return 1;

    Mp3Converter cancelConverter;
    const auto cancelFolder = temp.getChildFile ("cancel");
    if (! check (cancelConverter.addFiles ({ longVideo }) == 1, "the long file was not queued")
        || ! check (cancelConverter.start (cancelFolder, 320).isEmpty(), "the cancel batch did not start"))
        return 1;

    std::this_thread::sleep_for (std::chrono::milliseconds (600));
    if (! check (cancelConverter.isBusy(), "the cancel test finished before it could be cancelled"))
        return 1;

    const auto runningJobs = cancelConverter.snapshot();
    if (! check (runningJobs.size() == 1 && runningJobs[0].status == JobStatus::Running,
                 "the long job is not running before the cancel test"))
        return 1;

    cancelConverter.cancel();
    if (! check (waitIdle (cancelConverter, 20000), "cancel did not stop the worker")
        || ! check (cancelFolder.findChildFiles (juce::File::findFiles, false, "*.part").isEmpty(),
                    "cancel left a .part file"))
        return 1;

    const auto cancelled = cancelConverter.snapshot();
    if (! check (cancelled.size() == 1 && cancelled[0].status == JobStatus::Cancelled,
                 "the running job was not marked as cancelled")
        || ! check (cancelConverter.getLastSuccessfulOutput() == juce::File(),
                    "a cancelled conversion must not become the last finished file"))
        return 1;

    // Destroying the converter (processor/service teardown) must stop
    // FFmpeg and remove its temporary file.
    {
        const auto folder = temp.getChildFile ("close");
        {
            Mp3Converter closing;
            if (! check (closing.addFiles ({ longVideo }) == 1, "the close test file was not queued")
                || ! check (closing.start (folder, 320).isEmpty(), "the close test did not start"))
                return 1;

            std::this_thread::sleep_for (std::chrono::milliseconds (400));
            if (! check (closing.isBusy(), "the close test finished before it could be interrupted"))
                return 1;
        }

        if (! check (folder.findChildFiles (juce::File::findFiles, false, "*.part").isEmpty(),
                     "closing the converter left a .part file"))
            return 1;
    }

    // Direct HTTP download: success, cancellation and an unreachable server.
    {
        TestHttpServer server (300 * 1024, 0);
        if (! check (server.isOk(), "could not start the local HTTP server"))
            return 1;

        const auto folder = temp.getChildFile ("downloads");
        folder.createDirectory();
        LinkImporter importer;
        juce::File downloadCallbackFile;
        importer.setSuccessfulDownloadCallback ([&] (const juce::File& file)
        {
            downloadCallbackFile = file;
        });
        if (! check (importer.begin (server.url ("track.mp3"), folder).isEmpty(), "download did not start")
            || ! check (waitImport (importer, 30000), "download timed out"))
            return 1;

        const auto result = importer.snapshot();
        if (! check (result.state == ImportState::Downloaded, "direct download did not finish"))
        {
            std::cout << "Download state " << static_cast<int> (result.state)
                      << ": " << result.message << "\n";
            return 1;
        }

        if (! check (result.file.existsAsFile() && result.file.getSize() == server.getPayloadSize(),
                     "downloaded file is incomplete")
            || ! check (downloadCallbackFile == result.file
                        && importer.getLastSuccessfulDownload() == result.file,
                        "the successful download was not remembered"))
            return 1;

        importer.reset();
        if (! check (importer.getLastSuccessfulDownload() == result.file,
                     "reset must not discard the last successfully downloaded file"))
            return 1;
    }

    {
        TestHttpServer server (8 * 1024 * 1024, 25);
        if (! check (server.isOk(), "could not start the slow HTTP server"))
            return 1;

        const auto folder = temp.getChildFile ("cancel download");
        folder.createDirectory();
        LinkImporter importer;
        if (! check (importer.begin (server.url ("slow.mp3"), folder).isEmpty(), "slow download did not start"))
            return 1;

        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds (5);
        while (importer.isBusy() && importer.snapshot().progress <= 0.0
               && std::chrono::steady_clock::now() < end)
            std::this_thread::sleep_for (std::chrono::milliseconds (20));

        if (! check (importer.isBusy(), "the slow download ended before it could be cancelled"))
            return 1;

        importer.cancel();
        if (! check (waitImport (importer, 20000), "cancel did not stop the download")
            || ! check (importer.snapshot().state == ImportState::Cancelled,
                        "the download was not marked as cancelled")
            || ! check (folder.findChildFiles (juce::File::findFiles, false, "*.part").isEmpty(),
                        "cancel left a .part file")
            || ! check (importer.getLastSuccessfulDownload() == juce::File(),
                        "a cancelled download must not become the last finished file"))
            return 1;
    }

    {
        const auto folder = temp.getChildFile ("offline");
        folder.createDirectory();
        LinkImporter importer;
        if (! check (importer.begin ("http://127.0.0.1:1/offline.mp3", folder).isEmpty(),
                     "the offline download did not start")
            || ! check (waitImport (importer, 20000), "the offline download did not stop"))
            return 1;

        const auto result = importer.snapshot();
        if (! check (result.state == ImportState::Failed, "an unreachable server must fail")
            || ! check (result.message.containsIgnoreCase ("connect"), "the failure message is unclear")
            || ! check (folder.findChildFiles (juce::File::findFiles, false, "*.part").isEmpty(),
                        "the failed download left a .part file")
            || ! check (importer.getLastSuccessfulDownload() == juce::File(),
                        "a failed download must not become the last finished file"))
            return 1;
    }

    if (online || downloads)
    {
        const struct { const char* url; const char* name; } cases[] {
            { "https://www.youtube.com/watch?v=jNQXAC9IVRw", "YouTube" },
            { "https://soundcloud.com/forss/flickermood", "SoundCloud" },
            { "https://open.spotify.com/track/4cOdK2wGLETKBW3PvgPWqT", "Spotify" }
        };

        for (const auto& item : cases)
        {
            const auto folder = temp.getChildFile ("platform downloads").getChildFile (item.name);
            folder.createDirectory();

            LinkImporter importer;
            if (! check (importer.begin (item.url, folder).isEmpty(), "the platform download did not start")
                || ! check (waitImport (importer, 300000), "the platform download timed out"))
                return 1;

            const auto result = importer.snapshot();
            std::cout << item.name << " download: " << result.message << "\n";

            if (! check (result.state == ImportState::Downloaded, "the platform download failed")
                || ! check (result.file.existsAsFile() && result.file.getSize() > 1000,
                            "the saved file is missing or empty")
                || ! check (folder.findChildFiles (juce::File::findFiles, false, "*.part").isEmpty(),
                            "the platform download left a .part file"))
                return 1;

            if (juce::String (item.name) == "Spotify"
                && (! check (result.title.containsIgnoreCase ("Never Gonna Give You Up"),
                             "spotDL did not return the Spotify title")
                    || ! check (result.author.containsIgnoreCase ("Rick Astley"),
                                "spotDL did not return the Spotify artist")
                    || ! check (result.durationSeconds > 200 && result.durationSeconds < 220,
                                "spotDL did not return the Spotify duration")
                    || ! check (result.artwork.getSize() > 1000,
                                "spotDL artwork was not downloaded")
                    || ! check (result.message.containsIgnoreCase ("Saved to"),
                                "spotDL did not report the saved file path")))
                return 1;

            if (juce::String (item.name) == "Spotify")
            {
                // A second import of the same link must reuse the cached
                // metadata/search result instead of fetching it again.
                const auto cachedFolder = temp.getChildFile ("platform downloads")
                                              .getChildFile ("Spotify cached");
                cachedFolder.createDirectory();

                LinkImporter cachedImporter;
                bool sawCacheStage = false;

                if (! check (cachedImporter.begin (item.url, cachedFolder).isEmpty(),
                             "the cached Spotify import did not start"))
                    return 1;

                const auto deadline = juce::Time::currentTimeMillis() + 300000;
                while (cachedImporter.isBusy()
                       && juce::Time::currentTimeMillis() < deadline)
                {
                    if (cachedImporter.snapshot().message.containsIgnoreCase ("metadata from cache"))
                        sawCacheStage = true;

                    juce::Thread::sleep (50);
                }

                const auto cachedResult = cachedImporter.snapshot();
                std::cout << "Spotify cached download: " << cachedResult.message << "\n";

                if (! check (! cachedImporter.isBusy(), "the cached Spotify import timed out")
                    || ! check (sawCacheStage || cachedResult.metadataFromCache,
                                "the cached Spotify metadata was not reused")
                    || ! check (cachedResult.state == ImportState::Downloaded,
                                "the cached Spotify import failed")
                    || ! check (cachedResult.file.existsAsFile() && cachedResult.file.getSize() > 1000,
                                "the cached Spotify import saved no file"))
                    return 1;
            }
        }
    }

    temp.deleteRecursively();
    std::cout << "Media tools tests passed\n";
    return 0;
}
