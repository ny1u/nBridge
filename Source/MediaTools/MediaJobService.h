#pragma once

#include "LinkImporter.h"
#include "Mp3Converter.h"

#include "UserSettings.h"

#include <algorithm>
#include <mutex>
#include <vector>

namespace nbridge
{
// Owned by the processor, not by the editor. A link download or conversion
// therefore keeps running when the editor is closed, minimised or recreated,
// and the next editor reads the current progress and results from here.
//
// The two result lists (downloaded files for Link Import, the conversion queue
// for MP4 to MP3) are only a view of what was produced. Removing entries or
// clearing a list never deletes audio files from disk.
class MediaJobService
{
public:
    static constexpr int maxRememberedFiles = 40;

    MediaJobService()
    {
        downloaded = readSavedPaths ("mediaDownloadedPaths", "mediaLastDownloadPath");

        // Earlier finished conversions come back as already-converted queue
        // entries (same position order as they were produced).
        juce::Array<juce::File> previousOutputs;
        for (const auto& file : readSavedPaths ("mediaConvertedPaths", "mediaLastConvertPath"))
            previousOutputs.add (file);
        converter.restoreFinished (previousOutputs);

        // Completion is reported by the worker even when no editor exists.
        // Only successful, existing outputs reach these callbacks.
        importer.setSuccessfulDownloadCallback ([this] (const juce::File& file)
        {
            rememberDownloadedFile (file);
        });
        converter.setSuccessfulConversionCallback ([this] (const juce::File& file)
        {
            rememberConvertedFile (file);
        });
    }

    ~MediaJobService() = default;

    LinkImporter& linkImporter() noexcept { return importer; }
    Mp3Converter& mp3Converter() noexcept { return converter; }

    //==========================================================================
    // Link Import: successive downloads are appended, never replace each other.
    void rememberDownloadedFile (const juce::File& file)
    {
        if (file == juce::File())
            return;

        {
            const std::lock_guard<std::mutex> lock (mutex);
            if (std::find (downloaded.begin(), downloaded.end(), file) != downloaded.end())
                return;

            downloaded.push_back (file);
            while (static_cast<int> (downloaded.size()) > maxRememberedFiles)
                downloaded.erase (downloaded.begin());
        }

        saveDownloaded();
    }

    std::vector<juce::File> getDownloadedFiles() const
    {
        const std::lock_guard<std::mutex> lock (mutex);
        return downloaded;
    }

    // Removes one entry from the visible list only.
    void removeDownloadedFile (const juce::File& file)
    {
        {
            const std::lock_guard<std::mutex> lock (mutex);
            downloaded.erase (std::remove (downloaded.begin(), downloaded.end(), file), downloaded.end());
        }

        saveDownloaded();
    }

    // Empties the whole list. Importer history and the files stay untouched.
    void clearDownloadedFiles()
    {
        {
            const std::lock_guard<std::mutex> lock (mutex);
            downloaded.clear();
        }

        saveDownloaded();
    }

    //==========================================================================
    // MP4 to MP3: the queue itself is the list (see Mp3Converter).
    void rememberConvertedFile (const juce::File& file)
    {
        if (file == juce::File())
            return;

        {
            const std::lock_guard<std::mutex> lock (mutex);
            if (std::find (converted.begin(), converted.end(), file) == converted.end())
                converted.push_back (file);

            while (static_cast<int> (converted.size()) > maxRememberedFiles)
                converted.erase (converted.begin());
        }

        saveConverted();
    }

    // Removes one queue entry in any state (waiting, converting, converted or
    // failed). The finished MP3 stays on disk.
    void removeQueueEntry (int jobId)
    {
        juce::File output;
        for (const auto& job : converter.snapshot())
            if (job.id == jobId)
                output = job.output;

        converter.removeJob (jobId);

        if (output != juce::File())
        {
            {
                const std::lock_guard<std::mutex> lock (mutex);
                converted.erase (std::remove (converted.begin(), converted.end(), output), converted.end());
            }

            saveConverted();
        }
    }

    // Empties the whole queue (also stopping a running conversion). Files stay.
    void clearQueue()
    {
        converter.clearAll();

        {
            const std::lock_guard<std::mutex> lock (mutex);
            converted.clear();
        }

        saveConverted();
    }

private:
    static juce::StringArray splitPaths (const juce::String& text)
    {
        return juce::StringArray::fromLines (text);
    }

    // `legacyKey` is the single "last file" slot used by earlier versions.
    static std::vector<juce::File> readSavedPaths (const juce::Identifier& key, const juce::Identifier& legacyKey)
    {
        std::vector<juce::File> result;
        auto text = user_settings::getString (key, {});
        if (text.isEmpty())
            text = user_settings::getString (legacyKey, {});

        for (const auto& line : splitPaths (text))
            if (line.trim().isNotEmpty())
                result.emplace_back (line.trim());

        return result;
    }

    static juce::String joinPaths (const std::vector<juce::File>& files)
    {
        juce::StringArray lines;
        for (const auto& file : files)
            lines.add (file.getFullPathName());

        return lines.joinIntoString ("\n");
    }

    void saveDownloaded()
    {
        juce::String text;
        {
            const std::lock_guard<std::mutex> lock (mutex);
            text = joinPaths (downloaded);
        }

        user_settings::setString ("mediaDownloadedPaths", text);
        user_settings::setString ("mediaLastDownloadPath", {});
    }

    void saveConverted()
    {
        juce::String text;
        {
            const std::lock_guard<std::mutex> lock (mutex);
            text = joinPaths (converted);
        }

        user_settings::setString ("mediaConvertedPaths", text);
        user_settings::setString ("mediaLastConvertPath", {});
    }

    mutable std::mutex mutex;
    std::vector<juce::File> downloaded;
    std::vector<juce::File> converted;
    Mp3Converter converter;
    LinkImporter importer;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MediaJobService)
};
} // namespace nbridge
