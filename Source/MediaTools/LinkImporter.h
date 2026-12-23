#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>
#include <mutex>
#include <thread>

namespace nbridge
{
enum class LinkPlatform { Unknown, YouTube, SoundCloud, Spotify, DirectFile };

struct LinkInfo
{
    LinkPlatform platform = LinkPlatform::Unknown;
    juce::String url;
    juce::String platformName;
    juce::String capability;   // short human-readable hint, e.g. "audio download"
    juce::String spotifyType;  // track, album, playlist (or link for short URLs)
    juce::String spotifyId;
};

enum class ImportState { Idle, Working, Info, Downloaded, Failed, Cancelled, NeedsConfirmation };

struct ImportSnapshot
{
    ImportState state = ImportState::Idle;
    double progress = -1.0;    // -1 = indeterminate
    juce::String title;
    juce::String author;
    juce::String message;
    juce::String openUrl;      // official page to open (info results)
    juce::File file;           // saved file (downloads)
    int durationSeconds = 0;
    int trackCount = 0;
    juce::String artworkUrl;
    juce::MemoryBlock artwork;
    bool metadataFromCache = false; // Spotify metadata/search was reused
};

// A candidate audio result offered by YouTube search.
struct SpotifyCandidateInfo
{
    juce::String title;
    juce::String channel;
    juce::String album;        // optional; often absent in YouTube results
    int durationSeconds = 0;
};

// Result of comparing a candidate with the original Spotify metadata.
struct SpotifyMatchResult
{
    bool accepted = false;   // safe to download without asking
    bool uncertain = false;  // close, but needs explicit confirmation
    double score = 0.0;
    juce::String reason;     // short explanation when not accepted
};

// Handles pasted links:
//  - YouTube / SoundCloud: downloads the best public audio stream with the
//    bundled yt-dlp and converts it to MP3 with the bundled FFmpeg.
//  - Spotify: spotDL reads track/album/playlist metadata; nBridge then finds
//    and verifies a matching public YouTube audio source. No audio is
//    downloaded or decrypted from Spotify.
//  - Direct links to audio/video files: plain HTTP(S) download.
class LinkImporter
{
public:
    LinkImporter() = default;
    ~LinkImporter();

    static LinkInfo classify (const juce::String& text);

    // Conservative match check: title, artist, album, duration and version markers.
    // Public so the rules can be tested without network access.
    static SpotifyMatchResult evaluateSpotifyCandidate (const juce::String& title,
                                                        const juce::StringArray& artists,
                                                        const juce::String& album,
                                                        int durationSeconds,
                                                        const SpotifyCandidateInfo& candidate);

    // Starts the work on a short-lived thread. Returns an error text when it
    // can't start, otherwise an empty string.
    juce::String begin (const juce::String& text, const juce::File& saveFolder);
    void cancel();
    bool isBusy() const noexcept { return busy.load (std::memory_order_acquire); }
    ImportSnapshot snapshot() const;

    // The most recent file that actually finished downloading. Unlike
    // snapshot(), this survives reset() and a later failed/cancelled import,
    // so a recreated editor can still offer the last usable file.
    juce::File getLastSuccessfulDownload() const;
    void setSuccessfulDownloadCallback (std::function<void (const juce::File&)> callback);

    void reset();

    // A close-but-unverified Spotify track waits here instead of downloading
    // automatically. Confirmation saves the chosen candidate; cancelling
    // discards all of them.
    bool hasPendingConfirmation() const;
    std::vector<SpotifyCandidateInfo> getPendingCandidates() const;
    bool confirmPendingMatch (int candidateIndex = 0);
    void skipPendingMatch();

private:
    void workerMain (LinkInfo info, juce::File folder);
    void downloadFromPlatform (const LinkInfo& info, const juce::File& folder);
    void downloadSpotify (const LinkInfo& info, const juce::File& folder);
    void downloadSpotifyFiles (const LinkInfo& info, const juce::File& folder,
                               const juce::var& songs,
                               const juce::File& enrichedCache,
                               bool metadataFromCache,
                               const juce::String& skippedSummary);
    void downloadDirect (const LinkInfo& info, const juce::File& folder);
    bool downloadUrl (const juce::String& address, const juce::File& target,
                      const juce::String& label, ImportSnapshot& result);
    void set (const ImportSnapshot& value);

    mutable std::mutex mutex;
    ImportSnapshot current;
    juce::File lastSuccessfulDownload;
    std::function<void (const juce::File&)> successfulDownloadCallback;
    std::thread worker;
    std::atomic<bool> busy { false };
    std::atomic<bool> cancelRequested { false };
    bool holdsGate = false;

    // Pending single-track confirmation (protected by mutex).
    bool hasPending = false;
    LinkInfo pendingInfo;
    juce::File pendingFolder;
    juce::var pendingSongs;
    std::vector<SpotifyCandidateInfo> pendingCandidates;
    juce::File pendingEnrichedCache;
    juce::String pendingSkippedSummary;
    bool pendingMetadataFromCache = false;
};
} // namespace nbridge
