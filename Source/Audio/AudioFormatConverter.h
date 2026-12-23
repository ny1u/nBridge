#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>
#include <vector>

struct tWAVEFORMATEX;
using WAVEFORMATEX = tWAVEFORMATEX;

namespace nbridge
{
/**
    Converts a WASAPI shared-mode mix format to interleaved stereo float.

    Supported sample encodings: IEEE float 32/64, PCM 8/16/24/32 and
    WAVE_FORMAT_EXTENSIBLE variants. Mono is duplicated, multichannel layouts
    are downmixed by channel mask.
*/
class AudioFormatConverter
{
public:
    bool configure (const WAVEFORMATEX* format);

    /** Converts into an internal buffer. Returns the stereo frame count. */
    const float* convert (const uint8_t* data, uint32_t frames) noexcept;

    uint32_t getLastOutputFrames() const noexcept { return lastOutputFrames; }

private:
    enum class Encoding
    {
        Float32,
        Float64,
        Pcm8,
        Pcm16,
        Pcm24,
        Pcm32
    };

    float readSample (const uint8_t* data, uint32_t frame, int channel) const noexcept;

    bool configured = false;
    Encoding encoding = Encoding::Float32;
    int numChannels = 0;
    int bytesPerSample = 0;
    int validBits = 0;
    int blockAlign = 0;
    uint32_t channelMask = 0;
    std::vector<float> output;
    uint32_t lastOutputFrames = 0;
};
} // namespace nbridge
