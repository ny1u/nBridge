#pragma once

#include <juce_core/juce_core.h>

namespace nbridge
{
class AppLogger
{
public:
    static void write (const juce::String& message);
    static juce::File logFile();
};
} // namespace nbridge
