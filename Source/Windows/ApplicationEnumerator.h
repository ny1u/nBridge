#pragma once

#include "Audio/CaptureTypes.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <vector>

namespace nbridge
{
class ApplicationEnumerator
{
public:
    static std::vector<ApplicationInfo> enumerateAudioApplications();
    static uint32_t findProcessIdByExecutablePath (const juce::String& executablePath);
    static juce::String processImagePath (uint32_t processId);
    static juce::String displayNameForImagePath (const juce::String& path);
};
} // namespace nbridge
