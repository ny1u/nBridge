#include "Logger.h"

#include <mutex>

namespace nbridge
{
namespace
{
std::mutex logMutex;
std::unique_ptr<juce::FileLogger> fileLogger;
}

juce::File AppLogger::logFile()
{
    const auto directory = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("nBridge");
    directory.createDirectory();
    return directory.getChildFile ("nBridge.log");
}

void AppLogger::write (const juce::String& message)
{
    const std::lock_guard<std::mutex> lock (logMutex);

    if (fileLogger == nullptr)
    {
        auto file = logFile();
        if (file.getSize() > 2 * 1024 * 1024)
            file.deleteFile();

        fileLogger = std::make_unique<juce::FileLogger> (file, "nBridge 1.1.0");
    }

    fileLogger->logMessage (message);
}
} // namespace nbridge
