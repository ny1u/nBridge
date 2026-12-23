#pragma once

#include "Audio/CaptureTypes.h"

#include <juce_core/juce_core.h>

#include <vector>

namespace nbridge
{
class AudioDeviceManager
{
public:
    static std::vector<AudioDeviceInfo> enumeratePlaybackDevices();
    static bool deviceExists (const juce::String& deviceId);
};
} // namespace nbridge
