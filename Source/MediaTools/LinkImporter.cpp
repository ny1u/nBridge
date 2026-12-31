#include "LinkImporter.h"

#include "FfmpegProcess.h"
#include "MediaTaskGate.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace nbridge
{
namespace
{
bool hostMatches (const juce::String& host, const juce::String& domain)
{
    return host == domain || host.endsWith ("." + domain);
}

bool isMediaFileName (const juce::String& name)
{
    static const juce::StringArray extensions { ".mp3", ".wav", ".flac", ".ogg", ".opus", ".m4a", ".aac",
                                                ".mp4", ".m4v", ".mov", ".webm", ".mkv" };
    return extensions.contains (juce::File::createFileWithoutCheckingPath (name).getFileExtension().toLowerCase());
}

bool httpGetBytes (const juce::String& address, juce::MemoryBlock& data,
                   const std::atomic<bool>& cancel, int* returnedStatus = nullptr)
{
    const juce::URL url (address);
    int status = 0;
    auto stream = url.createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                             .withConnectionTimeoutMs (12000)
                                             .withNumRedirectsToFollow (4)
                                             .withStatusCode (&status));
    if (returnedStatus != nullptr)
        *returnedStatus = status;

    if (stream == nullptr || status >= 400)
        return false;

    char buffer[16384];
    for (;;)
    {
        if (cancel.load (std::memory_order_acquire) || data.getSize() > 8 * 1024 * 1024)
            return false;

        const auto got = stream->read (buffer, static_cast<int> (sizeof (buffer)));
        if (got < 0)
            return false;
        if (got == 0)
            break;

        data.append (buffer, static_cast<size_t> (got));
    }

    return data.getSize() > 0;
}

juce::File uniqueTarget (const juce::File& folder, const juce::String& rawBase, const juce::String& rawExtension)
{
    auto base = juce::File::createLegalFileName (rawBase).trim();
    if (base.isEmpty())
        base = "download";

    auto extension = rawExtension.trim();
    if (extension.isNotEmpty() && ! extension.startsWithChar ('.'))
        extension = "." + extension;

    auto target = folder.getChildFile (base + extension);
    for (int index = 1; target.exists() && index < 10000; ++index)
        target = folder.getChildFile (base + " (" + juce::String (index) + ")" + extension);

    return target;
}

juce::String nameWithoutExtension (const juce::String& fileName)
{
    const auto extension = juce::File::createFileWithoutCheckingPath (fileName).getFileExtension();
    return extension.isEmpty() ? fileName : fileName.dropLastCharacters (extension.length());
}

juce::File spotifyCacheFolder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("nBridge")
        .getChildFile ("cache")
        .getChildFile ("spotify");
}

juce::String cacheKeyFor (const juce::String& text)
{
    // Stable FNV-1a hash: no extra cryptography module, deterministic across
    // runs, and compact enough for a file name.
    juce::uint64 hash = 1469598103934665603ULL;
    const auto normalised = text.trim().toLowerCase();
    const auto utf8 = normalised.toUTF8();
    for (const char* p = utf8.getAddress(); p != nullptr && *p != 0; ++p)
    {
        hash ^= static_cast<juce::uint64> (static_cast<unsigned char> (*p));
        hash *= 1099511628211ULL;
    }

    return juce::String::toHexString (static_cast<juce::int64> (hash));
}

bool cacheIsFresh (const juce::File& file, int days = 14)
{
    if (! file.existsAsFile())
        return false;

    const auto age = juce::Time::getCurrentTime().toMilliseconds()
                   - file.getLastModificationTime().toMilliseconds();
    return age >= 0 && age < static_cast<juce::int64> (days) * 24 * 60 * 60 * 1000;
}

juce::var spotifySongsFrom (const juce::File& file)
{
    if (! file.existsAsFile())
        return {};

    const auto root = juce::JSON::parse (file);
    const auto songs = root.isArray() ? root : root.getProperty ("songs", {});
    return songs.isArray() && songs.size() > 0 ? songs : juce::var();
}

juce::String cleanSpotdlLine (const juce::String& raw)
{
    juce::String out;
    bool ansi = false;
    for (int i = 0; i < raw.length(); ++i)
    {
        const auto c = raw[i];
        if (c == 0x1b)
        {
            ansi = true;
            continue;
        }
        if (ansi)
        {
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))
                ansi = false;
            continue;
        }
        out += c;
    }
    return out.trim();
}

juce::StringArray wordsOf (const juce::String& text)
{
    juce::StringArray words;
    juce::String current;
    for (auto c : text)
    {
        if (juce::CharacterFunctions::isLetterOrDigit (c))
        {
            current += juce::CharacterFunctions::toLowerCase (c);
        }
        else if (current.isNotEmpty())
        {
            words.add (current);
            current.clear();
        }
    }
    if (current.isNotEmpty())
        words.add (current);
    return words;
}

bool isNoiseWord (const juce::String& word)
{
    static const juce::StringArray noise {
        "official", "video", "music", "audio", "lyric", "lyrics", "visualizer",
        "visualiser", "topic", "explicit", "hd", "hq", "4k", "8k", "mv",
        "remaster", "remastered", "deluxe", "edition", "version", "from",
        "provided", "autogenerated", "auto"
    };
    if (noise.contains (word))
        return true;

    // Release years in brackets only add noise ("Song (Remastered 2011)").
    if (word.length() == 4 && word.containsOnly ("0123456789"))
    {
        const auto year = word.getIntValue();
        if (year >= 1900 && year <= 2100)
            return true;
    }
    return false;
}

juce::StringArray significantWords (const juce::String& text)
{
    auto words = wordsOf (text);
    juce::StringArray out;
    for (const auto& word : words)
        if (word.length() > 1 && ! isNoiseWord (word))
            out.add (word);
    return out;
}

juce::String compactWords (const juce::StringArray& words)
{
    juce::String out;
    for (const auto& word : words)
        out += word;
    return out;
}

double editSimilarity (const juce::String& a, const juce::String& b)
{
    if (a == b)
        return 1.0;
    if (a.isEmpty() || b.isEmpty())
        return 0.0;

    const auto length = juce::jmax (a.length(), b.length());
    if (length > 64)
        return 0.0;

    std::vector<int> previous (static_cast<size_t> (b.length() + 1));
    std::vector<int> current (previous.size());
    for (int j = 0; j <= b.length(); ++j)
        previous[static_cast<size_t> (j)] = j;

    for (int i = 1; i <= a.length(); ++i)
    {
        current[0] = i;
        for (int j = 1; j <= b.length(); ++j)
            current[static_cast<size_t> (j)] = juce::jmin (
                juce::jmin (current[static_cast<size_t> (j - 1)] + 1,
                            previous[static_cast<size_t> (j)] + 1),
                previous[static_cast<size_t> (j - 1)]
                    + (a[i - 1] == b[j - 1] ? 0 : 1));
        std::swap (previous, current);
    }

    return 1.0 - static_cast<double> (previous[static_cast<size_t> (b.length())])
                     / static_cast<double> (length);
}

bool similarWord (const juce::String& a, const juce::String& b)
{
    if (a == b)
        return true;
    const auto shortest = juce::jmin (a.length(), b.length());
    if (shortest < 4)
        return false;
    return editSimilarity (a, b) >= (shortest <= 6 ? 0.8 : 0.78);
}

double wordListSimilarity (const juce::StringArray& wanted,
                           const juce::StringArray& candidate)
{
    if (wanted.isEmpty())
        return 0.0;

    double score = 0.0;
    for (const auto& word : wanted)
    {
        double best = 0.0;
        for (const auto& other : candidate)
            if (similarWord (word, other))
            {
                best = word == other ? 1.0 : editSimilarity (word, other);
                break;
            }
        score += best;
    }
    return score / static_cast<double> (wanted.size());
}

bool hasUnwantedVersion (const juce::StringArray& candidateWords,
                         const juce::StringArray& spotifyWords)
{
    static const juce::StringArray markers {
        "remix", "remixed", "bootleg", "cover", "covered", "live", "concert",
        "acoustic", "instrumental", "karaoke", "nightcore", "slowed", "sped",
        "reverb", "mashup", "medley", "parody", "tribute", "reaction", "boosted",
        "remake", "remade", "flip", "snippet", "edit"
    };

    for (const auto& marker : markers)
    {
        if (! candidateWords.contains (marker) || spotifyWords.contains (marker))
            continue;
        if (marker == "boosted" && ! candidateWords.contains ("bass"))
            continue;
        return true;
    }

    // "speed up" and similar two-word markers.
    if (candidateWords.contains ("speed") && candidateWords.contains ("up")
        && ! spotifyWords.contains ("speed") && ! spotifyWords.contains ("up"))
        return true;

    if (candidateWords.contains ("type") && candidateWords.contains ("beat")
        && ! spotifyWords.contains ("type") && ! spotifyWords.contains ("beat"))
        return true;

    return false;
}

double artistSimilarity (const juce::StringArray& artists,
                         const juce::StringArray& basisWords)
{
    const auto basis = compactWords (basisWords);
    double best = 0.0;
    for (const auto& artist : artists)
    {
        auto artistWords = wordsOf (artist);
        for (int i = artistWords.size(); --i >= 0;)
            if (artistWords[i] == "the")
                artistWords.remove (i);

        if (artistWords.isEmpty())
            continue;

        const auto compactArtist = compactWords (artistWords);
        if (compactArtist.length() >= 2 && basis.contains (compactArtist))
            return 1.0;

        const auto compactBasis = compactWords (basisWords);
        if (compactArtist.length() >= 4 && compactBasis.length() >= 4)
            best = juce::jmax (best, editSimilarity (compactArtist, compactBasis));
        best = juce::jmax (best, wordListSimilarity (artistWords, basisWords));
    }

    return best;
}

struct YouTubeCandidate
{
    juce::String url;
    juce::String title;
    juce::String channel;
    juce::String album;
    int durationSeconds = 0;
};

std::vector<YouTubeCandidate> searchYouTubeCandidates (const juce::File& ytDlp,
                                                       const juce::String& query,
                                                       const std::atomic<bool>& cancel,
                                                       juce::String& lastError,
                                                       int resultLimit = 8)
{
    std::vector<YouTubeCandidate> results;
    juce::StringArray arguments {
        "ytsearch" + juce::String (juce::jlimit (4, 16, resultLimit)) + ":" + query,
        "--flat-playlist", "--dump-json", "--no-warnings", "--ignore-errors",
        "--skip-download"
    };

    const auto onLine = [&] (const juce::String& rawLine)
    {
        const auto line = rawLine.trim();
        if (line.isEmpty())
            return;
        if (! line.startsWithChar ('{'))
        {
            if (line.containsIgnoreCase ("error") || line.containsIgnoreCase ("failed"))
                lastError = line.substring (0, 400);
            return;
        }

        const auto entry = juce::JSON::parse (line);
        if (! entry.isObject())
            return;

        const auto id = entry.getProperty ("id", {}).toString();
        auto url = entry.getProperty ("webpage_url", {}).toString();
        if (url.isEmpty() && id.isNotEmpty())
            url = "https://www.youtube.com/watch?v=" + id;
        if (url.isEmpty())
            return;

        YouTubeCandidate candidate;
        candidate.url = url;
        candidate.title = entry.getProperty ("title", {}).toString();
        candidate.channel = entry.getProperty ("channel", {}).toString();
        if (candidate.channel.isEmpty())
            candidate.channel = entry.getProperty ("uploader", {}).toString();
        candidate.album = entry.getProperty ("album", {}).toString();
        candidate.durationSeconds = static_cast<int> (entry.getProperty ("duration", 0.0));
        if (candidate.title.isNotEmpty())
            results.push_back (std::move (candidate));
    };

    const auto process = FfmpegProcess::run (ytDlp, arguments, onLine, cancel, 60000);
    if (process.cancelled || process.timedOut || ! process.started)
        results.clear();

    return results;
}

juce::String songKeyFor (const juce::var& song)
{
    auto key = song.getProperty ("url", {}).toString();
    if (key.isEmpty())
        key = song.getProperty ("song_id", {}).toString();
    if (key.isEmpty())
        key = song.getProperty ("name", {}).toString();
    return key;
}

juce::StringArray artistsFor (const juce::var& song)
{
    juce::StringArray artists;
    const auto list = song.getProperty ("artists", {});
    if (list.isArray())
        for (int i = 0; i < list.size(); ++i)
        {
            const auto name = list[i].toString().trim();
            if (name.isNotEmpty())
                artists.addIfNotAlreadyThere (name);
        }

    if (artists.isEmpty())
    {
        auto single = song.getProperty ("artist", {}).toString().trim();
        if (single.isEmpty())
            single = song.getProperty ("album_artist", {}).toString().trim();
        if (single.isNotEmpty())
            artists.add (single);
    }
    return artists;
}

juce::String spotifyIdFromUri (const juce::String& uri)
{
    return uri.fromLastOccurrenceOf (":", false, false);
}

juce::String spotifyImageUrl (const juce::var& entity)
{
    const auto sources = entity.getProperty ("coverArt", {}).getProperty ("sources", {});
    if (sources.isArray() && sources.size() > 0)
    {
        const auto url = sources[0].getProperty ("url", {}).toString();
        if (url.isNotEmpty())
            return url;
    }

    const auto images = entity.getProperty ("visualIdentity", {}).getProperty ("image", {});
    juce::String best;
    int bestArea = 0;
    if (images.isArray())
        for (int i = 0; i < images.size(); ++i)
        {
            const auto area = static_cast<int> (images[i].getProperty ("maxWidth", 0))
                            * static_cast<int> (images[i].getProperty ("maxHeight", 0));
            if (area >= bestArea)
            {
                bestArea = area;
                best = images[i].getProperty ("url", {}).toString();
            }
        }
    return best;
}

juce::StringArray spotifyEmbedArtists (const juce::var& entity)
{
    juce::StringArray artists;
    const auto list = entity.getProperty ("artists", {});
    if (list.isArray())
        for (int i = 0; i < list.size(); ++i)
        {
            const auto name = list[i].getProperty ("name", {}).toString().trim();
            if (name.isNotEmpty())
                artists.addIfNotAlreadyThere (name);
        }

    if (artists.isEmpty())
    {
        auto names = juce::StringArray::fromTokens (
            entity.getProperty ("subtitle", {}).toString(), ",", "");
        for (auto& name : names)
            name = name.trim();
        names.removeEmptyStrings();
        artists = names;
    }
    return artists;
}

juce::var makeSpotifyEmbedSong (const juce::var& entity, const juce::var& container,
                                const juce::String& coverUrl, int index, int count)
{
    auto title = entity.getProperty ("name", {}).toString().trim();
    if (title.isEmpty())
        title = entity.getProperty ("title", {}).toString().trim();

    const auto artists = spotifyEmbedArtists (entity);
    const auto uri = entity.getProperty ("uri", {}).toString();
    const auto id = spotifyIdFromUri (uri);
    if (title.isEmpty() || artists.isEmpty() || id.isEmpty())
        return {};

    const auto containerType = container.getProperty ("type", {}).toString();
    const auto isAlbum = containerType == "album";
    auto date = entity.getProperty ("releaseDate", {}).getProperty ("isoString", {}).toString();
    if (date.isEmpty())
        date = container.getProperty ("releaseDate", {}).getProperty ("isoString", {}).toString();
    date = date.substring (0, 10);

    juce::DynamicObject::Ptr song (new juce::DynamicObject());
    song->setProperty ("name", title);
    song->setProperty ("artists", artists);
    song->setProperty ("artist", artists.joinIntoString (", "));
    song->setProperty ("genres", juce::StringArray());
    song->setProperty ("disc_number", 1);
    song->setProperty ("disc_count", 1);
    song->setProperty ("album_name", isAlbum ? container.getProperty ("name", {}).toString()
                                             : juce::String());
    song->setProperty ("album_artist", isAlbum
        ? container.getProperty ("subtitle", artists.joinIntoString (", ")).toString()
        : artists.joinIntoString (", "));
    song->setProperty ("duration", static_cast<int> (entity.getProperty ("duration", 0.0)) / 1000);
    song->setProperty ("year", date.substring (0, 4).getIntValue());
    song->setProperty ("date", date);
    song->setProperty ("track_number", index + 1);
    song->setProperty ("tracks_count", count);
    song->setProperty ("song_id", id);
    song->setProperty ("explicit", static_cast<bool> (entity.getProperty ("isExplicit", false)));
    song->setProperty ("publisher", "");
    song->setProperty ("url", "https://open.spotify.com/track/" + id);
    song->setProperty ("isrc", "");
    song->setProperty ("cover_url", coverUrl);
    song->setProperty ("copyright_text", "");
    song->setProperty ("lyrics", juce::var());
    song->setProperty ("album_id", isAlbum ? container.getProperty ("id", {}).toString()
                                           : juce::String());
    song->setProperty ("album_type", isAlbum ? juce::String ("album") : juce::String());

    const auto artistList = entity.getProperty ("artists", {});
    song->setProperty ("artist_id", artistList.isArray() && artistList.size() > 0
        ? spotifyIdFromUri (artistList[0].getProperty ("uri", {}).toString()) : juce::String());
    return juce::var (song.get());
}

struct SpotifyEmbedMetadata
{
    juce::var songs;
    juce::String title;
    juce::String author;
    juce::String coverUrl;
};

bool fetchSpotifyEmbedMetadata (const LinkInfo& info, const std::atomic<bool>& cancel,
                                SpotifyEmbedMetadata& result, juce::String& error)
{
    const auto address = "https://open.spotify.com/embed/" + info.spotifyType + "/" + info.spotifyId;
    juce::MemoryBlock bytes;
    int status = 0;
    if (! httpGetBytes (address, bytes, cancel, &status))
    {
        error = status == 404
            ? "Spotify could not find this public track, album or playlist. Check the link and its availability."
            : "Could not read Spotify metadata. Check your connection and try again.";
        return false;
    }

    const auto html = juce::String::fromUTF8 (static_cast<const char*> (bytes.getData()),
                                               static_cast<int> (bytes.getSize()));
    const auto idPosition = html.indexOf ("id=\"__NEXT_DATA__\"");
    const auto jsonStart = idPosition >= 0 ? html.indexOfChar (idPosition, '>') + 1 : 0;
    const auto jsonEnd = jsonStart > 0 ? html.indexOf (jsonStart, "</script>") : -1;
    const auto root = jsonEnd > jsonStart
        ? juce::JSON::parse (html.substring (jsonStart, jsonEnd)) : juce::var();
    const auto entity = root.getProperty ("props", {})
                            .getProperty ("pageProps", {})
                            .getProperty ("state", {})
                            .getProperty ("data", {})
                            .getProperty ("entity", {});

    if (! entity.isObject())
    {
        error = "Spotify returned an unreadable metadata response. The link may be private or no longer available.";
        return false;
    }

    result.title = entity.getProperty ("name", entity.getProperty ("title", "Spotify")).toString();
    result.author = entity.getProperty ("subtitle", {}).toString();
    result.coverUrl = spotifyImageUrl (entity);

    juce::Array<juce::var> songs;
    if (info.spotifyType == "track")
    {
        auto song = makeSpotifyEmbedSong (entity, entity, result.coverUrl, 0, 1);
        if (! song.isVoid())
            songs.add (song);
    }
    else
    {
        const auto tracks = entity.getProperty ("trackList", {});
        if (tracks.isArray())
        {
            const auto count = tracks.size();
            for (int i = 0; i < count; ++i)
            {
                if (cancel.load (std::memory_order_acquire))
                    return false;
                auto song = makeSpotifyEmbedSong (tracks[i], entity, result.coverUrl, i, count);
                if (! song.isVoid())
                    songs.add (song);
            }
        }
    }

    if (songs.isEmpty())
    {
        error = "Spotify returned no readable tracks for this link. Private or unavailable items are not downloaded.";
        return false;
    }

    result.songs = juce::var (songs);
    return true;
}

struct ResolvedChoice
{
    juce::String url;
    juce::String title;
    juce::String channel;
    int durationSeconds = 0;
    double score = 0.0;
};

struct ResolvedSong
{
    juce::var song;
    bool accepted = false;
    bool uncertain = false;
    juce::String candidateUrl;
    juce::String candidateTitle;
    juce::String candidateChannel;
    int candidateDuration = 0;
    juce::String reason;
    double score = 0.0;
    std::vector<ResolvedChoice> choices; // all close candidates, best first
};

// juce::var copies share their DynamicObject, so each candidate needs its own
// object before a different download_url can be attached.
juce::var cloneSongObject (const juce::var& source)
{
    if (auto* object = source.getDynamicObject())
    {
        juce::DynamicObject::Ptr copy (new juce::DynamicObject());
        for (const auto& property : object->getProperties())
            copy->setProperty (property.name, property.value);
        return juce::var (copy.get());
    }

    return source;
}

ResolvedSong resolveSpotifySong (const juce::var& song, const juce::File& ytDlp,
                                 const std::atomic<bool>& cancel, juce::String& lastError)
{
    ResolvedSong resolved;
    resolved.song = song;

    const auto title = song.getProperty ("name", {}).toString().trim();
    const auto artists = artistsFor (song);
    const auto album = song.getProperty ("album_name", {}).toString().trim();
    const auto duration = static_cast<int> (song.getProperty ("duration", 0));

    if (title.isEmpty() || artists.isEmpty())
    {
        resolved.reason = "Spotify metadata is incomplete";
        return resolved;
    }

    ResolvedSong bestAccepted;
    ResolvedSong bestUncertain;
    bestAccepted.score = -1.0;
    bestUncertain.score = -1.0;
    std::vector<ResolvedSong> uncertainMatches;
    juce::StringArray seenUrls;

    const auto consider = [&] (const std::vector<YouTubeCandidate>& candidates)
    {
        for (const auto& candidate : candidates)
        {
            if (seenUrls.contains (candidate.url))
                continue;
            seenUrls.add (candidate.url);

            SpotifyCandidateInfo info;
            info.title = candidate.title;
            info.channel = candidate.channel;
            info.album = candidate.album;
            info.durationSeconds = candidate.durationSeconds;

            const auto match = LinkImporter::evaluateSpotifyCandidate (
                title, artists, album, duration, info);
            if (! match.accepted && ! match.uncertain)
                continue;

            ResolvedSong current;
            current.song = song;
            current.accepted = match.accepted;
            current.uncertain = match.uncertain;
            current.candidateUrl = candidate.url;
            current.candidateTitle = candidate.title;
            current.candidateChannel = candidate.channel;
            current.candidateDuration = candidate.durationSeconds;
            current.reason = match.reason;
            current.score = match.score;

            if (match.accepted && match.score > bestAccepted.score)
                bestAccepted = current;
            else if (! match.accepted && match.uncertain)
            {
                uncertainMatches.push_back (current);
                if (match.score > bestUncertain.score)
                    bestUncertain = current;
            }
        }
    };

    consider (searchYouTubeCandidates (ytDlp, artists[0] + " " + title,
                                       cancel, lastError));
    if (bestAccepted.score >= 0.0)
        return bestAccepted;

    // Search ranking can bury an official upload behind remixes. Try one
    // reversed/normalised query only when the fast first pass was not enough.
    if (! cancel.load (std::memory_order_acquire))
        consider (searchYouTubeCandidates (ytDlp,
                                           title + " " + artists[0] + " official audio",
                                           cancel, lastError, 12));

    if (bestAccepted.score >= 0.0)
        return bestAccepted;
    if (bestUncertain.score >= 0.0)
    {
        std::sort (uncertainMatches.begin(), uncertainMatches.end(),
                   [] (const ResolvedSong& a, const ResolvedSong& b) { return a.score > b.score; });

        if (uncertainMatches.size() > 6)
            uncertainMatches.resize (6);

        bestUncertain.choices.clear();
        for (const auto& match : uncertainMatches)
        {
            ResolvedChoice choice;
            choice.url = match.candidateUrl;
            choice.title = match.candidateTitle;
            choice.channel = match.candidateChannel;
            choice.durationSeconds = match.candidateDuration;
            choice.score = match.score;
            bestUncertain.choices.push_back (choice);
        }

        return bestUncertain;
    }

    resolved.reason = "no close original version was found";
    return resolved;
}
// Both direct platform links and verified Spotify matches use the same binary
// and extraction settings. Only the output template differs.
juce::StringArray mp3Arguments (const juce::File& ffmpeg, const juce::File& output,
                                const juce::String& url)
{
    return { "--no-playlist", "--no-part", "--newline", "--no-warnings",
             "-f", "bestaudio/best", "-x", "--audio-format", "mp3",
             "--audio-quality", "192K", "--ffmpeg-location", ffmpeg.getFullPathName(),
             "-o", output.getFullPathName(), "--print", "after_move:filepath", "--", url };
}

juce::String toolFailure (const juce::String& tool, const ProcessResult& process,
                          const juce::String& reason)
{
    if (! process.started) return tool + " could not start. Check the installation.";
    if (process.timedOut) return tool + " timed out.";
    juce::String summary = tool + " failed";
    if (reason.containsIgnoreCase ("403")) summary = tool + ": access denied (403)";
    else if (reason.containsIgnoreCase ("429")) summary = tool + ": rate limit (429)";
    else if (reason.containsIgnoreCase ("sign in")) summary = tool + ": sign-in required";
    else if (reason.containsIgnoreCase ("unavailable")) summary = tool + ": unavailable source";
    else if (reason.containsIgnoreCase ("permission denied")) summary = tool + ": permission denied";
    else if (reason.containsIgnoreCase ("timed out")) summary = tool + ": connection timeout";
    else if (reason.containsIgnoreCase ("no space")) summary = tool + ": disk full";
    return summary + " (exit " + juce::String ((juce::int64) process.exitCode) + ")"
           + "\n" + (reason.isEmpty() ? "No usable output file." : reason);
}

juce::String tagSpotifyMp3 (const juce::File& ffmpeg, const juce::File& audio,
                            const juce::File& target, const juce::var& song,
                            const ImportSnapshot& result, const std::atomic<bool>& cancel)
{
    const auto get = [&] (const char* key) { return song.getProperty (key, {}).toString().trim(); };
    const auto cover = audio.getSiblingFile ("cover.jpg");
    const auto url = get ("cover_url");
    juce::MemoryBlock image;
    if (url.isNotEmpty() && url == result.artworkUrl)
        image = result.artwork;
    else if (url.startsWithIgnoreCase ("https://")
             && hostMatches (juce::URL (url).getDomain().toLowerCase(), "scdn.co"))
        if (! httpGetBytes (url, image, cancel)) image.reset();
    const bool artwork = image.getSize() > 0 && cover.replaceWithData (image.getData(), image.getSize());
    const juce::TemporaryFile staged (target);
    // Keep audio bit-identical during tagging. Bad artwork must not lose the track.
    for (int attach = artwork ? 1 : 0; attach >= 0; --attach)
    {
        if (cancel.load()) return "Cancelled";
        juce::StringArray args { "-nostdin", "-y", "-loglevel", "error", "-i", audio.getFullPathName() };
        if (attach) args.addArray (juce::StringArray { "-i", cover.getFullPathName() });
        args.addArray (juce::StringArray { "-map", "0:a:0", "-c:a", "copy", "-id3v2_version", "3" });
        if (attach)
            args.addArray (juce::StringArray { "-map", "1:v:0", "-c:v", "mjpeg",
                                               "-disposition:v:0", "attached_pic",
                                               "-metadata:s:v", "comment=Cover (front)" });
        const auto tag = [&] (juce::String key, juce::String value)
        {
            if (value.isNotEmpty())
            {
                args.add ("-metadata");
                args.add (key + "=" + value.substring (0, 512));
            }
        };
        tag ("title", get ("name"));
        tag ("artist", artistsFor (song).joinIntoString (", "));
        tag ("album", get ("album_name"));
        tag ("album_artist", get ("album_artist"));
        tag ("date", get ("date").isNotEmpty() ? get ("date") : get ("year"));
        tag ("track", get ("track_number"));
        tag ("disc", get ("disc_number"));
        tag ("isrc", get ("isrc"));
        tag ("publisher", get ("publisher"));
        tag ("copyright", get ("copyright_text"));
        tag ("comment", get ("url"));
        args.addArray (juce::StringArray { "-f", "mp3", staged.getFile().getFullPathName() });
        juce::String detail;
        const auto process = FfmpegProcess::run (ffmpeg, args, [&] (const juce::String& line)
        {
            if (detail.length() < 1500) detail += line.substring (0, 500) + "\n";
        }, cancel, 60000);
        if (process.cancelled || cancel.load()) return "Cancelled";
        if (! process.started || process.timedOut || process.exitCode != 0 || staged.getFile().getSize() <= 0)
        {
            if (attach && process.started && ! process.timedOut) continue;
            return toolFailure ("FFmpeg tags", process, detail.trim());
        }
        if (! staged.overwriteTargetFileWithTemporary())
            return "Cannot save MP3. Check folder permissions and free space.";
        return {};
    }
    return "Failed to write MP3 tags.";
}
} // namespace

LinkImporter::~LinkImporter()
{
    cancelRequested.store (true, std::memory_order_release);
    if (worker.joinable())
        worker.join();
}

SpotifyMatchResult LinkImporter::evaluateSpotifyCandidate (const juce::String& title,
                                                           const juce::StringArray& artists,
                                                           const juce::String& album,
                                                           int durationSeconds,
                                                           const SpotifyCandidateInfo& candidate)
{
    SpotifyMatchResult result;

    auto spotifyVersionWords = wordsOf (title);
    spotifyVersionWords.addArray (wordsOf (album));
    const auto spotifySignificant = significantWords (title);
    const auto candidateWords = wordsOf (candidate.title);
    const auto candidateSignificant = significantWords (candidate.title);
    auto basisWords = candidateWords;
    basisWords.addArray (wordsOf (candidate.channel));

    if (spotifySignificant.isEmpty())
    {
        result.reason = "the original title is empty";
        return result;
    }

    if (hasUnwantedVersion (candidateWords, spotifyVersionWords))
    {
        result.reason = "it is a remix, cover, live or altered version";
        return result;
    }

    const auto artistScore = artistSimilarity (artists, basisWords);
    if (artistScore < 0.62)
    {
        result.reason = "the artist does not match";
        return result;
    }

    const auto titleRatio = wordListSimilarity (spotifySignificant, candidateSignificant);
    if (titleRatio < 0.55)
    {
        result.reason = "the title does not match closely enough";
        return result;
    }

    // Album metadata is a hint, not a mandatory exact key: YouTube often
    // omits it or uses a different release of the same original recording.
    const auto spotifyAlbumWords = significantWords (album);
    const auto candidateAlbumWords = significantWords (candidate.album);
    const auto albumKnown = ! spotifyAlbumWords.isEmpty() && ! candidateAlbumWords.isEmpty();
    const auto albumRatio = albumKnown
        ? wordListSimilarity (spotifyAlbumWords, candidateAlbumWords) : 1.0;

    const auto durationDelta = durationSeconds > 0 && candidate.durationSeconds > 0
        ? std::abs (durationSeconds - candidate.durationSeconds) : -1;
    const auto strongTolerance = juce::jmax (8, durationSeconds / 20);  // ~5 %
    const auto weakTolerance = juce::jmax (20, durationSeconds * 3 / 20); // ~15 %

    double durationScore = 0.5;
    if (durationDelta >= 0)
    {
        if (durationDelta <= strongTolerance)
            durationScore = 1.0;
        else if (durationDelta <= weakTolerance)
            durationScore = 0.65;
        else
        {
            result.reason = "the duration differs by " + juce::String (durationDelta) + " s";
            return result;
        }
    }

    result.score = titleRatio * 0.65 + artistScore * 0.2 + durationScore * 0.1
                 + (albumKnown ? albumRatio : 0.5) * 0.05;

    const auto durationKnown = durationDelta >= 0;
    const auto albumMatches = ! albumKnown || albumRatio >= 0.6;
    if (titleRatio >= 0.82 && artistScore >= 0.85 && albumMatches
        && durationKnown && durationDelta <= strongTolerance)
    {
        result.accepted = true;
        result.reason = "title and artist match; duration is close";
    }
    else
    {
        result.uncertain = true;
        result.reason = durationKnown
            ? "title and artist are close; confirm this version"
            : "title and artist are close, but duration could not be verified";
        if (! albumMatches)
            result.reason = "title and artist match, but the album needs confirmation";
    }

    return result;
}

LinkInfo LinkImporter::classify (const juce::String& rawText)
{
    LinkInfo info;
    auto text = rawText.trim();
    if (text.isEmpty())
        return info;

    if (! text.containsIgnoreCase ("://"))
        text = "https://" + text;

    const juce::URL url (text);
    const auto scheme = text.upToFirstOccurrenceOf ("://", false, false).toLowerCase();
    if (scheme != "http" && scheme != "https")
        return info;

    info.url = text;
    auto host = url.getDomain().toLowerCase();
    if (host.startsWith ("www."))
        host = host.substring (4);

    if (hostMatches (host, "youtube.com") || host == "youtu.be")
    {
        info.platform = LinkPlatform::YouTube;
        info.platformName = "YouTube";
        info.capability = "audio download";
    }
    else if (hostMatches (host, "soundcloud.com") || host == "on.soundcloud.com")
    {
        info.platform = LinkPlatform::SoundCloud;
        info.platformName = "SoundCloud";
        info.capability = "audio download";
    }
    else if (hostMatches (host, "spotify.com") || host == "spoti.fi")
    {
        info.platform = LinkPlatform::Spotify;
        info.platformName = "Spotify";
        info.capability = "Spotify " + juce::String::charToString ((juce::juce_wchar) 0x00B7) + " YouTube audio";

        if (host == "spoti.fi")
        {
            info.spotifyType = "link";
        }
        else
        {
            const auto parts = juce::StringArray::fromTokens (url.getSubPath(), "/", "");
            for (int i = 0; i + 1 < parts.size(); ++i)
            {
                const auto part = parts[i].toLowerCase();
                if (part == "track" || part == "album" || part == "playlist")
                {
                    info.spotifyType = part;
                    info.spotifyId = parts[i + 1];
                    break;
                }
            }
        }
    }
    else if (isMediaFileName (url.getFileName()))
    {
        info.platform = LinkPlatform::DirectFile;
        info.platformName = "Direct file";
        info.capability = "download";
    }

    return info;
}

ImportSnapshot LinkImporter::snapshot() const
{
    const std::lock_guard<std::mutex> lock (mutex);
    return current;
}

void LinkImporter::set (const ImportSnapshot& value)
{
    std::function<void (const juce::File&)> completionCallback;
    {
        const std::lock_guard<std::mutex> lock (mutex);
        current = value;

        // Only a completed download with a real output path updates the "last
        // usable file"; progress, cancellation and partial batch failures do not.
        if (value.state == ImportState::Downloaded && value.file != juce::File()
            && value.file.existsAsFile())
        {
            lastSuccessfulDownload = value.file;
            completionCallback = successfulDownloadCallback;
        }
    }

    // The processor-owned service persists the result. Never call back while
    // holding the importer lock: the callback may query this snapshot again.
    if (completionCallback != nullptr)
        completionCallback (value.file);
}

juce::File LinkImporter::getLastSuccessfulDownload() const
{
    const std::lock_guard<std::mutex> lock (mutex);
    return lastSuccessfulDownload;
}

void LinkImporter::setSuccessfulDownloadCallback (std::function<void (const juce::File&)> callback)
{
    const std::lock_guard<std::mutex> lock (mutex);
    successfulDownloadCallback = std::move (callback);
}

void LinkImporter::reset()
{
    if (isBusy())
        return;

    {
        const std::lock_guard<std::mutex> lock (mutex);
        hasPending = false;
        pendingSongs = juce::var();
        pendingCandidates.clear();
    }

    set ({});
}

bool LinkImporter::hasPendingConfirmation() const
{
    const std::lock_guard<std::mutex> lock (mutex);
    return hasPending;
}

std::vector<SpotifyCandidateInfo> LinkImporter::getPendingCandidates() const
{
    const std::lock_guard<std::mutex> lock (mutex);
    return pendingCandidates;
}

bool LinkImporter::confirmPendingMatch (int candidateIndex)
{
    LinkInfo info;
    juce::File folder;
    juce::var songs;
    juce::File enrichedCache;
    bool metadataFromCache = false;
    juce::String skippedSummary;

    {
        const std::lock_guard<std::mutex> lock (mutex);
        if (! hasPending)
            return false;

        info = pendingInfo;
        folder = pendingFolder;
        songs = pendingSongs;
        enrichedCache = pendingEnrichedCache;
        metadataFromCache = pendingMetadataFromCache;
        skippedSummary = pendingSkippedSummary;
        hasPending = false;
    }

    // Keep only the candidate the user picked; each entry already carries its
    // own download_url and is a deep copy of the Spotify song metadata.
    juce::var chosenSongs = songs;
    if (auto* array = songs.getArray())
    {
        const auto index = juce::jlimit (0, juce::jmax (0, array->size() - 1), candidateIndex);
        juce::Array<juce::var> chosen;
        if (! array->isEmpty())
            chosen.add ((*array)[index]);
        chosenSongs = juce::var (chosen);
    }

    if (! MediaTaskGate::tryAcquire())
    {
        ImportSnapshot failed = snapshot();
        failed.state = ImportState::Failed;
        failed.progress = -1.0;
        failed.message = "Another Media Tools task is running. Wait until it finishes and try again.";
        set (failed);
        return false;
    }

    holdsGate = true;
    if (worker.joinable())
        worker.join();

    cancelRequested.store (false, std::memory_order_release);
    busy.store (true, std::memory_order_release);

    ImportSnapshot starting = snapshot();
    starting.state = ImportState::Working;
    starting.progress = -1.0;
    starting.message = "Stage 3/3: saving the confirmed match";
    set (starting);

    worker = std::thread ([this, info, folder, chosenSongs, enrichedCache, metadataFromCache, skippedSummary]
    {
        downloadSpotifyFiles (info, folder, chosenSongs, enrichedCache, metadataFromCache, skippedSummary);

        if (holdsGate)
        {
            holdsGate = false;
            MediaTaskGate::release();
        }

        busy.store (false, std::memory_order_release);
    });

    return true;
}

void LinkImporter::skipPendingMatch()
{
    const std::lock_guard<std::mutex> lock (mutex);
    if (! hasPending)
        return;

    hasPending = false;
    pendingSongs = juce::var();
    pendingCandidates.clear();
    current.state = ImportState::Cancelled;
    current.progress = -1.0;
    current.message = "Cancelled";
}

void LinkImporter::cancel()
{
    cancelRequested.store (true, std::memory_order_release);

    const std::lock_guard<std::mutex> lock (mutex);
    if (! busy.load (std::memory_order_acquire) && hasPending)
    {
        hasPending = false;
        pendingSongs = juce::var();
        pendingCandidates.clear();
        current.state = ImportState::Cancelled;
        current.progress = -1.0;
        current.message = "Cancelled";
    }
}

juce::String LinkImporter::begin (const juce::String& text, const juce::File& saveFolder)
{
    if (isBusy())
        return "An import is already running.";

    const auto info = classify (text);
    if (info.platform == LinkPlatform::Unknown)
        return "Unsupported link. Paste a YouTube, SoundCloud or Spotify link, or a direct link to an audio/video file.";

    if (! saveFolder.exists() && ! saveFolder.createDirectory().wasOk())
        return "The save folder can't be created.";

    if (! saveFolder.hasWriteAccess())
        return "The save folder isn't writable. Choose another folder.";

    if (info.platform == LinkPlatform::YouTube || info.platform == LinkPlatform::SoundCloud)
    {
        if (! FfmpegProcess::locateTool ("yt-dlp.exe").existsAsFile())
            return "The bundled audio downloader (yt-dlp.exe) is missing. Reinstall nBridge.";

        if (! FfmpegProcess::locate().existsAsFile())
            return "FFmpeg was not found. Reinstall nBridge or add ffmpeg.exe to PATH.";
    }

    if (info.platform == LinkPlatform::Spotify)
    {
        if (info.spotifyType.isEmpty())
            return "Unsupported Spotify link. Use a track, album or playlist URL.";

        if (info.spotifyType == "link" && ! FfmpegProcess::locateTool ("spotdl.exe").existsAsFile())
            return "spotDL was not found. Reinstall nBridge or install spotdl and add it to PATH.";

        if (! FfmpegProcess::locateTool ("yt-dlp.exe").existsAsFile())
            return "The bundled audio downloader (yt-dlp.exe) is missing. Reinstall nBridge.";

        if (! FfmpegProcess::locate().existsAsFile())
            return "FFmpeg was not found. Reinstall nBridge or add ffmpeg.exe to PATH.";
    }

    if (! MediaTaskGate::tryAcquire())
        return "Another Media Tools task is running. Wait until it finishes.";

    holdsGate = true;

    {
        const std::lock_guard<std::mutex> lock (mutex);
        hasPending = false;
        pendingSongs = juce::var();
    }

    if (worker.joinable())
        worker.join();

    cancelRequested.store (false, std::memory_order_release);
    busy.store (true, std::memory_order_release);

    ImportSnapshot starting;
    starting.state = ImportState::Working;
    starting.message = "Preparing download";
    set (starting);

    worker = std::thread ([this, info, saveFolder] { workerMain (info, saveFolder); });
    return {};
}

void LinkImporter::workerMain (LinkInfo info, juce::File folder)
{
    switch (info.platform)
    {
        case LinkPlatform::DirectFile:   downloadDirect (info, folder); break;
        case LinkPlatform::YouTube:
        case LinkPlatform::SoundCloud:   downloadFromPlatform (info, folder); break;
        case LinkPlatform::Spotify:      downloadSpotify (info, folder); break;
        case LinkPlatform::Unknown:      break;
    }

    if (holdsGate)
    {
        holdsGate = false;
        MediaTaskGate::release();
    }

    busy.store (false, std::memory_order_release);
}

bool LinkImporter::downloadUrl (const juce::String& address, const juce::File& target,
                                const juce::String& label, ImportSnapshot& result)
{
    const juce::URL url (address);
    int status = 0;
    juce::StringPairArray headers;
    auto stream = url.createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                             .withConnectionTimeoutMs (15000)
                                             .withNumRedirectsToFollow (5)
                                             .withStatusCode (&status)
                                             .withResponseHeaders (&headers));

    if (stream == nullptr)
    {
        result.state = ImportState::Failed;
        result.message = status > 0 ? "The server answered with HTTP " + juce::String (status) + "."
                                    : "Couldn't connect. Check the link and your internet connection.";
        return false;
    }

    if (status >= 400)
    {
        result.state = ImportState::Failed;
        result.message = "The server answered with HTTP " + juce::String (status)
                       + ". The file may need a login or no longer exists.";
        return false;
    }

    const auto contentType = headers.getValue ("Content-Type", {}).toLowerCase();
    if (contentType.startsWith ("text/"))
    {
        result.state = ImportState::Failed;
        result.message = "The link opens a web page, not a media file.";
        return false;
    }

    const auto totalBytes = stream->getTotalLength();
    const auto part = target.withFileExtension (target.getFileExtension().substring (1) + ".part");
    int64_t received = 0;
    bool cancelled = false;
    juce::String writeError;

    {
        juce::FileOutputStream output (part);
        if (output.failedToOpen())
        {
            result.state = ImportState::Failed;
            result.message = "The file can't be created in the save folder.";
            return false;
        }

        output.setPosition (0);
        output.truncate();

        constexpr int blockSize = 64 * 1024;
        juce::HeapBlock<char> block (blockSize);
        int emptyReads = 0;

        for (;;)
        {
            if (cancelRequested.load (std::memory_order_acquire))
            {
                cancelled = true;
                break;
            }

            const auto got = stream->read (block, blockSize);
            if (got < 0)
            {
                writeError = "The download was interrupted.";
                break;
            }

            if (got == 0)
            {
                if (totalBytes > 0 ? received >= totalBytes : stream->isExhausted())
                    break;

                if (++emptyReads > 3000)
                {
                    writeError = "The download stalled.";
                    break;
                }

                juce::Thread::sleep (5);
                continue;
            }

            emptyReads = 0;

            if (! output.write (block, static_cast<size_t> (got)))
            {
                writeError = "Writing to disk failed (disk full?).";
                break;
            }

            received += got;

            ImportSnapshot progress = result;
            progress.state = ImportState::Working;
            progress.progress = totalBytes > 0 ? static_cast<double> (received) / static_cast<double> (totalBytes) : -1.0;
            progress.message = label + " " + juce::File::descriptionOfSizeInBytes (received);
            set (progress);
        }

        output.flush();
    }

    if (cancelled)
    {
        part.deleteFile();
        result.state = ImportState::Cancelled;
        result.message = "Cancelled";
        return false;
    }

    if (writeError.isNotEmpty())
    {
        part.deleteFile();
        result.state = ImportState::Failed;
        result.message = writeError;
        return false;
    }

    if (received == 0 || (totalBytes > 0 && received < totalBytes))
    {
        part.deleteFile();
        result.state = ImportState::Failed;
        result.message = "The download ended early (" + juce::String (received) + " of "
                       + juce::String (totalBytes) + " bytes).";
        return false;
    }

    if (! part.moveFileTo (target))
    {
        part.deleteFile();
        result.state = ImportState::Failed;
        result.message = "The file couldn't be saved.";
        return false;
    }

    result.state = ImportState::Downloaded;
    result.file = target;
    result.title = target.getFileName();
    result.message = "Saved to " + target.getFullPathName();
    return true;
}

void LinkImporter::downloadDirect (const LinkInfo& info, const juce::File& folder)
{
    ImportSnapshot result;
    result.openUrl = info.url;

    const juce::URL url (info.url);
    const auto fileName = url.getFileName();
    const auto extension = juce::File::createFileWithoutCheckingPath (fileName).getFileExtension();
    const auto target = uniqueTarget (folder, nameWithoutExtension (fileName), extension);

    downloadUrl (info.url, target, "Downloading", result);
    set (result);
}

void LinkImporter::downloadFromPlatform (const LinkInfo& info, const juce::File& folder)
{
    ImportSnapshot result;
    result.openUrl = info.url;

    const auto fail = [&] (const juce::String& message)
    {
        result.state = ImportState::Failed;
        result.message = message;
        set (result);
    };

    const auto ytDlp = FfmpegProcess::locateTool ("yt-dlp.exe");
    const auto ffmpeg = FfmpegProcess::locate();

    if (! ytDlp.existsAsFile())
        return fail ("The bundled audio downloader (yt-dlp.exe) is missing. Reinstall nBridge.");

    if (! ffmpeg.existsAsFile())
        return fail ("FFmpeg was not found. Reinstall nBridge or add ffmpeg.exe to PATH.");

    const auto temp = folder.getChildFile (".nbridge-download-"
                                           + juce::String (juce::Random::getSystemRandom().nextInt64()));
    if (! temp.createDirectory().wasOk())
        return fail ("The temporary download folder can't be created.");

    const auto cleanup = [&temp] { temp.deleteRecursively(); };

    const auto arguments = mp3Arguments (ffmpeg, temp.getChildFile ("%(title)s.%(ext)s"), info.url);

    juce::String finalPath;
    juce::String lastError;
    const auto tempPath = temp.getFullPathName();

    const auto onLine = [&] (const juce::String& rawLine)
    {
        const auto line = rawLine.trim();
        if (line.isEmpty())
            return;

        if (line.contains ("[download]") && line.containsChar ('%'))
        {
            const auto after = line.fromFirstOccurrenceOf ("[download]", false, false).trim();
            const auto percentText = after.upToFirstOccurrenceOf ("%", false, false).trim();
            const auto percent = juce::jlimit (0.0, 1.0, percentText.getDoubleValue() / 100.0);

            ImportSnapshot progress = result;
            progress.state = ImportState::Working;
            progress.progress = percent;
            progress.message = "Downloading " + juce::String (juce::roundToInt (percent * 100.0)) + "%";
            set (progress);
        }
        else if (line.containsIgnoreCase ("[ExtractAudio]") || line.containsIgnoreCase ("[ffmpeg]"))
        {
            ImportSnapshot progress = result;
            progress.state = ImportState::Working;
            progress.progress = -1.0;
            progress.message = "Converting to MP3";
            set (progress);
        }
        else if (line.startsWithIgnoreCase ("ERROR:"))
        {
            lastError = line;
        }

        if (line.containsIgnoreCase (".mp3") && ! line.containsIgnoreCase ("://")
            && juce::File::isAbsolutePath (line))
            finalPath = line;
    };

    const auto process = FfmpegProcess::run (ytDlp, arguments, onLine, cancelRequested, 1200000);

    if (cancelRequested.load (std::memory_order_acquire) || process.cancelled)
    {
        cleanup();
        result.state = ImportState::Cancelled;
        result.message = "Cancelled";
        set (result);
        return;
    }

    if (process.timedOut)
    {
        cleanup();
        return fail ("The audio download took too long. Check your connection and try again.");
    }

    if (! process.started)
    {
        cleanup();
        return fail ("The audio downloader couldn't be started.");
    }

    if (process.exitCode != 0)
    {
        cleanup();
        return fail (toolFailure ("yt-dlp", process, lastError));
    }

    if (finalPath.isEmpty() || ! juce::File (finalPath).existsAsFile())
    {
        // The printed path can be garbled for non-ASCII titles; trust the
        // file that yt-dlp actually left in the temporary folder instead.
        const auto found = temp.findChildFiles (juce::File::findFiles, true, "*.mp3");
        if (! found.isEmpty())
            finalPath = found.getLast().getFullPathName();
    }

    if (finalPath.isEmpty() || ! juce::File (finalPath).existsAsFile())
    {
        cleanup();
        return fail (lastError.isNotEmpty() ? lastError
                                            : "The download failed. The link may be private, region-locked or unsupported.");
    }

    const juce::File downloaded (finalPath);
    const auto target = uniqueTarget (folder, downloaded.getFileNameWithoutExtension(), ".mp3");

    if (! downloaded.moveFileTo (target))
    {
        if (! downloaded.copyFileTo (target))
        {
            cleanup();
            return fail ("The file couldn't be saved in the chosen folder.");
        }

        downloaded.deleteFile();
    }

    cleanup();
    result.state = ImportState::Downloaded;
    result.file = target;
    result.title = target.getFileName();
    result.message = "Saved to " + target.getFullPathName();
    set (result);
}

void LinkImporter::downloadSpotify (const LinkInfo& info, const juce::File& folder)
{
    ImportSnapshot result;
    result.openUrl = info.url;
    result.state = ImportState::Working;
    result.progress = -1.0;
    result.message = "Stage 1/3: reading Spotify metadata";
    set (result);

    const auto fail = [&] (const juce::String& message)
    {
        result.state = ImportState::Failed;
        result.progress = -1.0;
        result.message = message;
        set (result);
    };

    const auto cancelled = [&]
    {
        result.state = ImportState::Cancelled;
        result.progress = -1.0;
        result.message = "Cancelled";
        set (result);
    };

    const auto spotdl = FfmpegProcess::locateTool ("spotdl.exe");
    const auto ffmpeg = FfmpegProcess::locate();
    if (info.spotifyType == "link" && ! spotdl.existsAsFile())
        return fail ("spotDL was not found. Reinstall nBridge or install spotdl and add it to PATH.");
    if (! ffmpeg.existsAsFile())
        return fail ("FFmpeg was not found. Reinstall nBridge or add ffmpeg.exe to PATH.");

    const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getChildFile (".nbridge-spotdl-"
                                         + juce::String (juce::Random::getSystemRandom().nextInt64()));
    if (! temp.createDirectory().wasOk())
        return fail ("The temporary metadata folder can't be created.");

    const auto cleanup = [&temp] { temp.deleteRecursively(); };

    // Metadata and YouTube matches are cached per link so replaying the same
    // album/playlist does not repeat the slow metadata and search stages.
    const auto cacheFolder = spotifyCacheFolder();
    if (! cacheFolder.isDirectory())
    {
        cacheFolder.createDirectory();
    }
    else
    {
        // Keep the metadata cache bounded; only the last month is useful.
        for (const auto& child : cacheFolder.findChildFiles (juce::File::findFiles, false))
            if (! cacheIsFresh (child, 30))
                child.deleteFile();
    }

    const auto cacheKey = cacheKeyFor (info.url);
    const auto metaCache = cacheFolder.getChildFile (cacheKey + ".meta.spotdl");
    // v2 stores only matches verified by nBridge. Older files may contain a
    // result chosen by title similarity alone, so they are never trusted.
    const auto enrichedCache = cacheFolder.getChildFile (cacheKey + ".v2.enriched.spotdl");
    const auto displayCache = cacheFolder.getChildFile (cacheKey + ".json");
    const auto artCache = cacheFolder.getChildFile (cacheKey + ".art");
    cacheFolder.getChildFile (cacheKey + ".enriched.spotdl").deleteFile();

    juce::var songs;
    juce::String lastError;
    bool fromEnrichedCache = false;
    bool metadataFromCache = false;

    if (cacheIsFresh (enrichedCache))
    {
        songs = spotifySongsFrom (enrichedCache);
        fromEnrichedCache = songs.isArray();
    }

    if (fromEnrichedCache)
    {
        result.metadataFromCache = true;
        result.message = "Stage 1/3: metadata and verified matches from cache";
        set (result);
    }
    else if (cacheIsFresh (metaCache) && spotifySongsFrom (metaCache).isArray())
    {
        songs = spotifySongsFrom (metaCache);
        metadataFromCache = true;
        result.metadataFromCache = true;
        result.message = "Stage 1/3: metadata from cache";
        set (result);
    }
    else
    {
        // Stale or damaged entries are discarded rather than trusted.
        enrichedCache.deleteFile();
        metaCache.deleteFile();

        if (info.spotifyType != "link")
        {
            // spotDL's save command also resolves YouTube URLs and (by default)
            // lyrics. nBridge performs its own verified search, so that work is
            // redundant and can exceed the metadata timeout. Spotify's public
            // embed supplies exactly the metadata needed for the .spotdl file.
            SpotifyEmbedMetadata embed;
            juce::String metadataError;
            const auto loaded = fetchSpotifyEmbedMetadata (info, cancelRequested,
                                                           embed, metadataError);
            if (cancelRequested.load (std::memory_order_acquire))
            {
                cleanup();
                return cancelled();
            }
            if (! loaded)
            {
                cleanup();
                return fail (metadataError);
            }

            songs = embed.songs;
            metaCache.replaceWithText (juce::JSON::toString (songs));

            juce::DynamicObject::Ptr display (new juce::DynamicObject());
            display->setProperty ("title", embed.title);
            display->setProperty ("author_name", embed.author);
            display->setProperty ("thumbnail_url", embed.coverUrl);
            displayCache.replaceWithText (juce::JSON::toString (juce::var (display.get())));
            metadataFromCache = false;
            result.message = "Stage 1/3: Spotify metadata received";
            set (result);
        }
        else
        {
            // Short spoti.fi links need spotDL's redirect resolver. Disable
            // lyrics here as well; they are unrelated to metadata/downloading.
            const auto metadataFile = temp.getChildFile ("metadata.spotdl");
            const auto onLine = [&] (const juce::String& raw)
            {
                const auto line = cleanSpotdlLine (raw);
                if (line.containsIgnoreCase ("error") || line.containsIgnoreCase ("exception")
                    || line.containsIgnoreCase ("failed"))
                    lastError = line.substring (0, 600);
            };

            juce::StringArray saveArguments {
                "save", info.url,
                "--save-file", metadataFile.getFullPathName(),
                "--ffmpeg", ffmpeg.getFullPathName(),
                "--audio", "youtube", "--lyrics",
                "--simple-tui", "--log-level", "INFO", "--print-errors"
            };

            const auto saveProcess = FfmpegProcess::run (spotdl, saveArguments, onLine,
                                                         cancelRequested, 90000);
            if (cancelRequested.load (std::memory_order_acquire) || saveProcess.cancelled)
            {
                cleanup();
                return cancelled();
            }
            if (saveProcess.timedOut)
            {
                cleanup();
                return fail ("Spotify took too long to resolve the short link. Use the full track, album or playlist URL, or try again.");
            }
            if (! saveProcess.started || saveProcess.exitCode != 0 || ! metadataFile.existsAsFile())
            {
                cleanup();
                return fail (lastError.isNotEmpty()
                                 ? "spotDL metadata error: " + lastError
                                 : "spotDL couldn't resolve this Spotify short link. Use the full public URL or try again.");
            }

            songs = spotifySongsFrom (metadataFile);
            if (! songs.isArray())
            {
                cleanup();
                return fail ("Spotify returned no tracks for this short link.");
            }
            metadataFile.copyFileTo (metaCache);
            metadataFromCache = false;
        }
    }

    const auto count = songs.size();
    const auto first = songs[0];
    juce::String artists;
    const auto artistList = first.getProperty ("artists", {});
    if (artistList.isArray())
        for (int i = 0; i < artistList.size(); ++i)
            artists += (artists.isEmpty() ? juce::String() : ", ") + artistList[i].toString();
    if (artists.isEmpty())
        artists = first.getProperty ("artist", {}).toString();

    for (int i = 0; i < count; ++i)
        result.durationSeconds += juce::jmax (0, static_cast<int> (songs[i].getProperty ("duration", 0)));

    result.trackCount = count;
    if (info.spotifyType == "album")
    {
        result.title = first.getProperty ("album_name", "Spotify album").toString();
        result.author = first.getProperty ("album_artist", artists).toString();
    }
    else if (info.spotifyType == "playlist" || count > 1)
    {
        result.title = info.spotifyType == "playlist" ? "Spotify playlist" : "Spotify collection";
    }
    else
    {
        result.title = first.getProperty ("name", "Spotify track").toString();
        result.author = artists;
    }

    // oEmbed supplies the container title and custom playlist artwork. Cache
    // the result so later imports of the same link need no extra request.
    const auto isContainer = info.spotifyType != "track" || count > 1;
    auto coverUrl = first.getProperty ("cover_url", {}).toString();
    juce::var container;

    if (cacheIsFresh (displayCache))
        container = juce::JSON::parse (displayCache);

    if (! container.isObject() && isContainer)
    {
        juce::MemoryBlock containerData;
        if (httpGetBytes ("https://open.spotify.com/oembed?url="
                              + juce::URL::addEscapeChars (info.url, true),
                          containerData, cancelRequested))
        {
            container = juce::JSON::parse (
                juce::String::fromUTF8 (static_cast<const char*> (containerData.getData()),
                                        static_cast<int> (containerData.getSize())));
        }
    }

    if (container.isObject())
    {
        if (isContainer)
        {
            const auto containerTitle = container.getProperty ("title", {}).toString();
            if (containerTitle.isNotEmpty())
                result.title = containerTitle;
        }
        if (result.author.isEmpty())
            result.author = container.getProperty ("author_name", {}).toString();

        const auto thumbnail = container.getProperty ("thumbnail_url", {}).toString();
        if (isContainer && thumbnail.isNotEmpty())
            coverUrl = thumbnail;
    }

    {
        juce::DynamicObject::Ptr display (new juce::DynamicObject());
        display->setProperty ("title", result.title);
        display->setProperty ("author", result.author);
        display->setProperty ("thumbnail", coverUrl);
        display->setProperty ("trackCount", count);
        displayCache.replaceWithText (juce::JSON::toString (juce::var (display.get())));
    }

    result.message = "Stage 2/3: verifying the original version on YouTube";
    result.artworkUrl = coverUrl;
    set (result);

    if (cacheIsFresh (artCache))
    {
        juce::MemoryBlock cachedArtwork;
        if (artCache.loadFileAsData (cachedArtwork) && cachedArtwork.getSize() > 0)
            result.artwork = cachedArtwork;
    }

    if (result.artwork.getSize() == 0 && coverUrl.isNotEmpty())
    {
        juce::MemoryBlock artwork;
        if (httpGetBytes (coverUrl, artwork, cancelRequested))
        {
            result.artwork = artwork;
            artCache.replaceWithData (artwork.getData(), artwork.getSize());
        }
    }

    set (result);

    if (cancelRequested.load (std::memory_order_acquire))
    {
        cleanup();
        return cancelled();
    }

    if (fromEnrichedCache)
    {
        cleanup();
        downloadSpotifyFiles (info, folder, songs, enrichedCache, true, {});
        return;
    }

    // A previous version of the cache could contain a result chosen by title
    // alone. Search every track again and verify title, artist, duration and
    // version markers before anything is saved.
    const auto ytDlp = FfmpegProcess::locateTool ("yt-dlp.exe");
    if (! ytDlp.existsAsFile())
    {
        cleanup();
        return fail ("The bundled audio downloader (yt-dlp.exe) is missing. Reinstall nBridge.");
    }

    std::vector<ResolvedSong> resolved (static_cast<size_t> (count));
    std::atomic<int> nextIndex { 0 };
    std::atomic<int> doneCount { 0 };
    juce::String searchError;
    std::mutex searchErrorMutex;

    const auto searchWorkers = juce::jmin (4, count);
    std::vector<std::thread> searchers;
    searchers.reserve (static_cast<size_t> (searchWorkers));

    for (int workerIndex = 0; workerIndex < searchWorkers; ++workerIndex)
    {
        searchers.emplace_back ([&]
        {
            for (;;)
            {
                const auto index = nextIndex.fetch_add (1);
                if (index >= count || cancelRequested.load (std::memory_order_acquire))
                    break;

                juce::String error;
                auto item = resolveSpotifySong (songs[index], ytDlp, cancelRequested, error);
                resolved[static_cast<size_t> (index)] = std::move (item);

                if (error.isNotEmpty())
                {
                    const std::lock_guard<std::mutex> lock (searchErrorMutex);
                    if (searchError.isEmpty())
                        searchError = error;
                }

                const auto done = doneCount.fetch_add (1) + 1;
                auto progress = result;
                progress.progress = -1.0;
                progress.message = "Stage 2/3: verifying matches "
                                 + juce::String (done) + "/" + juce::String (count);
                set (progress);
            }
        });
    }

    for (auto& searcher : searchers)
        searcher.join();

    if (cancelRequested.load (std::memory_order_acquire))
    {
        cleanup();
        return cancelled();
    }

    juce::Array<juce::var> matchedSongs;
    juce::StringArray skippedTitles;
    ResolvedSong uncertain;
    bool hasUncertain = false;

    for (int index = 0; index < count; ++index)
    {
        auto& item = resolved[static_cast<size_t> (index)];
        const auto name = songs[index].getProperty ("name", "Spotify track").toString();

        if (item.accepted)
        {
            if (auto* object = item.song.getDynamicObject())
                object->setProperty ("download_url", item.candidateUrl);
            matchedSongs.add (item.song);
        }
        else if (item.uncertain)
        {
            if (count == 1 && ! hasUncertain)
            {
                uncertain = item;
                hasUncertain = true;
            }
            else
            {
                skippedTitles.add (name + " (" + item.reason + ")");
            }
        }
        else
        {
            skippedTitles.add (name + " ("
                               + (item.reason.isNotEmpty() ? item.reason
                                                           : juce::String ("no close match"))
                               + ")");
        }
    }

    juce::String skippedSummary;
    for (int index = 0; index < juce::jmin (3, skippedTitles.size()); ++index)
        skippedSummary += (skippedSummary.isEmpty() ? juce::String() : "; ")
                        + skippedTitles[index];
    if (skippedTitles.size() > 3)
        skippedSummary += "; +" + juce::String (skippedTitles.size() - 3) + " more";

    if (count == 1 && hasUncertain && matchedSongs.isEmpty())
    {
        juce::Array<juce::var> pendingArray;
        std::vector<SpotifyCandidateInfo> candidateInfos;

        if (! uncertain.choices.empty())
        {
            for (const auto& choice : uncertain.choices)
            {
                auto candidateSong = cloneSongObject (uncertain.song);
                if (auto* object = candidateSong.getDynamicObject())
                    object->setProperty ("download_url", choice.url);
                pendingArray.add (candidateSong);

                SpotifyCandidateInfo candidateInfo;
                candidateInfo.title = choice.title;
                candidateInfo.channel = choice.channel;
                candidateInfo.durationSeconds = choice.durationSeconds;
                candidateInfos.push_back (candidateInfo);
            }
        }
        else
        {
            if (auto* object = uncertain.song.getDynamicObject())
                object->setProperty ("download_url", uncertain.candidateUrl);
            pendingArray.add (uncertain.song);

            SpotifyCandidateInfo candidateInfo;
            candidateInfo.title = uncertain.candidateTitle;
            candidateInfo.channel = uncertain.candidateChannel;
            candidateInfo.durationSeconds = uncertain.candidateDuration;
            candidateInfos.push_back (candidateInfo);
        }

        {
            const std::lock_guard<std::mutex> lock (mutex);
            hasPending = true;
            pendingInfo = info;
            pendingFolder = folder;
            pendingSongs = juce::var (pendingArray);
            pendingCandidates = candidateInfos;
            pendingEnrichedCache = enrichedCache;
            pendingMetadataFromCache = metadataFromCache;
            pendingSkippedSummary = {};
        }

        result.state = ImportState::NeedsConfirmation;
        result.progress = -1.0;
        result.trackCount = 1;
        result.message = candidateInfos.size() > 1
            ? "Found " + juce::String (static_cast<int> (candidateInfos.size()))
                + " close matches. Pick the original version before saving."
            : "Possible match: " + uncertain.candidateTitle
                + (uncertain.candidateChannel.isNotEmpty()
                       ? " (" + uncertain.candidateChannel + ")" : juce::String())
                + ". It is close, but not exact. Confirm before saving.";
        set (result);
        cleanup();
        return;
    }

    if (matchedSongs.isEmpty())
    {
        cleanup();
        juce::String message = "No close match for the original track was found, so nothing was downloaded.";
        if (skippedSummary.isNotEmpty())
            message += " " + skippedSummary;
        if (searchError.isNotEmpty())
            message += " YouTube search error: " + searchError.substring (0, 300);
        return fail (message);
    }

    result.state = ImportState::Working;
    result.progress = -1.0;
    result.message = "Stage 3/3: saving " + juce::String (matchedSongs.size())
                   + (matchedSongs.size() == 1 ? " verified match" : " verified matches");
    set (result);
    cleanup();

    downloadSpotifyFiles (info, folder, juce::var (matchedSongs), enrichedCache,
                          metadataFromCache, skippedSummary);
}

void LinkImporter::downloadSpotifyFiles (const LinkInfo& info, const juce::File& folder,
                                         const juce::var& songs,
                                         const juce::File& enrichedCache,
                                         bool metadataFromCache,
                                         const juce::String& skippedSummary)
{
    ImportSnapshot result = snapshot();
    result.openUrl = info.url;
    result.state = ImportState::Working;
    result.progress = -1.0;
    result.message = "Stage 3/3: saving verified audio";
    result.metadataFromCache = metadataFromCache || result.metadataFromCache;
    set (result);

    const auto fail = [&] (const juce::String& message)
    {
        result.state = ImportState::Failed;
        result.progress = -1.0;
        result.message = message;
        set (result);
    };

    const auto cancelled = [&]
    {
        result.state = ImportState::Cancelled;
        result.progress = -1.0;
        result.message = "Cancelled";
        set (result);
    };

    const auto ytDlp = FfmpegProcess::locateTool ("yt-dlp.exe");
    const auto ffmpeg = FfmpegProcess::locate();
    if (! ytDlp.existsAsFile()) return fail ("yt-dlp is missing. Reinstall nBridge.");
    if (! ffmpeg.existsAsFile()) return fail ("FFmpeg is missing. Reinstall nBridge.");

    const int count = songs.isArray() ? songs.size() : 0;
    if (count < 1) return fail ("No verified tracks are available to save.");
    juce::Array<juce::File> saved;
    juce::StringArray errors;
    const auto saveTrack = [&] (const juce::var& song, int index) -> juce::String
    {
        const auto address = song.getProperty ("download_url", {}).toString().trim();
        if (! address.startsWithIgnoreCase ("https://") || classify (address).platform != LinkPlatform::YouTube)
            return "Invalid verified source. Retry to repeat the search.";

        const auto temp = folder.getChildFile (".nbridge-download-" + juce::Uuid().toString());
        if (! temp.createDirectory().wasOk()) return "Cannot create a temporary folder at the destination.";
        const juce::ScopeGuard cleanup { [&] { temp.deleteRecursively(); } };
        const auto audio = temp.getChildFile ("audio.mp3");
        const auto args = mp3Arguments (ffmpeg, temp.getChildFile ("audio.%(ext)s"), address);
        juce::String reason;
        const auto onLine = [&] (const juce::String& raw)
        {
            const auto line = raw.trim();
            if (line.isEmpty() || (line.contains (temp.getFullPathName()) && ! line.containsIgnoreCase ("error")))
                return;
            if (line.startsWithIgnoreCase ("ERROR:") || reason.isEmpty())
                reason = line.substring (0, 1200);
        };
        result.message = "Stage 3/3: yt-dlp " + juce::String (index + 1) + "/" + juce::String (count);
        result.progress = count > 1 ? double (index) / count : -1.0;
        set (result);
        const auto process = FfmpegProcess::run (ytDlp, args, onLine, cancelRequested, 1200000);
        if (cancelRequested.load() || process.cancelled) return "Cancelled";
        if (! process.started || process.timedOut || process.exitCode != 0 || audio.getSize() <= 0)
            return toolFailure ("yt-dlp", process, reason);

        auto title = song.getProperty ("name", "Spotify track").toString().trim();
        const auto artists = artistsFor (song).joinIntoString (", ");
        if (artists.isNotEmpty()) title = artists + " - " + title;
        const auto target = uniqueTarget (folder, title.substring (0, 160), ".mp3");
        const auto error = tagSpotifyMp3 (ffmpeg, audio, target, song, result, cancelRequested);
        if (error.isEmpty()) saved.add (target);
        return error;
    };

    for (int i = 0; i < count; ++i)
    {
        if (cancelRequested.load()) return cancelled();
        const auto error = saveTrack (songs[i], i);
        if (cancelRequested.load()) return cancelled();
        if (error.isNotEmpty() && errors.size() < 5)
            errors.add ("Track " + juce::String (i + 1) + ": " + error);
    }
    if (! errors.isEmpty())
    {
        enrichedCache.deleteFile();
        const auto summary = count == 1 ? juce::String() :
            "Saved " + juce::String (saved.size()) + "/" + juce::String (count) + ". ";
        return fail (summary + errors.joinIntoString ("\n"));
    }
    enrichedCache.replaceWithText (juce::JSON::toString (songs));
    result.file = saved.getFirst();
    result.state = ImportState::Downloaded;
    result.progress = 1.0;
    result.trackCount = saved.size();
    result.message = count == 1 ? "Saved to " + result.file.getFullPathName()
                                : "Saved " + juce::String (count) + " MP3 files to " + folder.getFullPathName();
    if (skippedSummary.isNotEmpty()) result.message += ". Skipped: " + skippedSummary;
    set (result);
}
} // namespace nbridge