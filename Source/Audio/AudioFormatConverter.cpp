#include "AudioFormatConverter.h"

#include "Windows/WinHeaders.h"
#include <ks.h>
#include <ksmedia.h>
#include <mmreg.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace nbridge
{
namespace
{
constexpr float minus3dB = 0.70710678f;
constexpr float minus6dB = 0.5f;

bool isFloatSubFormat (const GUID& guid)
{
    return guid == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
}

bool isPcmSubFormat (const GUID& guid)
{
    return guid == KSDATAFORMAT_SUBTYPE_PCM;
}
} // namespace

bool AudioFormatConverter::configure (const WAVEFORMATEX* format)
{
    configured = false;
    lastOutputFrames = 0;

    if (format == nullptr || format->nChannels == 0 || format->nSamplesPerSec == 0
        || format->nBlockAlign == 0)
        return false;

    auto tag = format->wFormatTag;
    const auto containerBits = static_cast<int> (format->wBitsPerSample);
    auto effectiveBits = containerBits;
    channelMask = 0;

    if (tag == WAVE_FORMAT_EXTENSIBLE)
    {
        if (format->cbSize < sizeof (WAVEFORMATEXTENSIBLE) - sizeof (WAVEFORMATEX))
            return false;

        const auto* extended = reinterpret_cast<const WAVEFORMATEXTENSIBLE*> (format);
        channelMask = extended->dwChannelMask;

        if (isFloatSubFormat (extended->SubFormat))
        {
            tag = WAVE_FORMAT_IEEE_FLOAT;
            if (extended->Samples.wValidBitsPerSample != 0
                && extended->Samples.wValidBitsPerSample != format->wBitsPerSample)
                return false;
        }
        else if (isPcmSubFormat (extended->SubFormat))
        {
            tag = WAVE_FORMAT_PCM;
            if (extended->Samples.wValidBitsPerSample != 0)
            {
                if (extended->Samples.wValidBitsPerSample > containerBits)
                    return false;

                effectiveBits = extended->Samples.wValidBitsPerSample;
            }
        }
        else
        {
            return false;
        }
    }

    if (tag == WAVE_FORMAT_IEEE_FLOAT && containerBits == 32 && effectiveBits == 32)
        encoding = Encoding::Float32;
    else if (tag == WAVE_FORMAT_IEEE_FLOAT && containerBits == 64 && effectiveBits == 64)
        encoding = Encoding::Float64;
    else if (tag == WAVE_FORMAT_PCM && containerBits == 8 && effectiveBits == 8)
        encoding = Encoding::Pcm8;
    else if (tag == WAVE_FORMAT_PCM && containerBits == 16 && effectiveBits == 16)
        encoding = Encoding::Pcm16;
    else if (tag == WAVE_FORMAT_PCM && effectiveBits == 24 && (containerBits == 24 || containerBits == 32))
        encoding = Encoding::Pcm24;
    else if (tag == WAVE_FORMAT_PCM && containerBits == 32 && effectiveBits == 32)
        encoding = Encoding::Pcm32;
    else
        return false;

    numChannels = static_cast<int> (format->nChannels);
    blockAlign = static_cast<int> (format->nBlockAlign);
    bytesPerSample = containerBits / 8;
    validBits = effectiveBits;

    if (bytesPerSample <= 0 || blockAlign < numChannels * bytesPerSample)
        return false;

    if (channelMask == 0 && numChannels == 2)
        channelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;

    // WASAPI packets are normally much smaller, but reserve enough for a
    // generous engine period without allocating on the capture hot path.
    output.assign (static_cast<size_t> (8192) * 2, 0.0f);
    configured = true;
    return true;
}

float AudioFormatConverter::readSample (const uint8_t* data, uint32_t frame, int channel) const noexcept
{
    const auto* sample = data + static_cast<size_t> (frame) * static_cast<size_t> (blockAlign)
                       + static_cast<size_t> (channel) * static_cast<size_t> (bytesPerSample);

    switch (encoding)
    {
        case Encoding::Float32:
        {
            float value;
            std::memcpy (&value, sample, sizeof (value));
            return std::isfinite (value) ? value : 0.0f;
        }
        case Encoding::Float64:
        {
            double value;
            std::memcpy (&value, sample, sizeof (value));
            return std::isfinite (value) ? static_cast<float> (value) : 0.0f;
        }
        case Encoding::Pcm8:
            return (static_cast<float> (*sample) - 128.0f) / 128.0f;
        case Encoding::Pcm16:
        {
            int16_t value;
            std::memcpy (&value, sample, sizeof (value));
            return static_cast<float> (value) / 32768.0f;
        }
        case Encoding::Pcm24:
        {
            if (bytesPerSample >= 4)
            {
                int32_t value;
                std::memcpy (&value, sample, sizeof (value));
                return static_cast<float> (value) / 2147483648.0f;
            }

            const auto value = static_cast<int32_t> (static_cast<uint32_t> (sample[0]) << 8
                                                   | static_cast<uint32_t> (sample[1]) << 16
                                                   | static_cast<uint32_t> (sample[2]) << 24);
            return static_cast<float> (value) / 2147483648.0f;
        }
        case Encoding::Pcm32:
        {
            int32_t value;
            std::memcpy (&value, sample, sizeof (value));
            return static_cast<float> (value) / 2147483648.0f;
        }
    }

    return 0.0f;
}

const float* AudioFormatConverter::convert (const uint8_t* data, uint32_t frames) noexcept
{
    if (! configured)
        return nullptr;

    // Keep the capture hot path allocation-free. WASAPI packets are far below
    // this capacity; an unexpectedly large packet is truncated rather than
    // resizing the buffer on the capture thread.
    const auto capacityFrames = static_cast<uint32_t> (output.size() / 2);
    if (frames > capacityFrames)
        frames = capacityFrames;

    const auto required = static_cast<size_t> (frames) * 2;
    auto* destination = output.data();

    if (data == nullptr)
    {
        std::fill_n (destination, required, 0.0f);
        lastOutputFrames = frames;
        return destination;
    }

    if (numChannels == 2 && (channelMask == 0
        || channelMask == (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT)))
    {
        for (uint32_t frame = 0; frame < frames; ++frame)
        {
            destination[static_cast<size_t> (frame) * 2] = readSample (data, frame, 0);
            destination[static_cast<size_t> (frame) * 2 + 1] = readSample (data, frame, 1);
        }

        lastOutputFrames = frames;
        return destination;
    }

    if (numChannels == 1)
    {
        for (uint32_t frame = 0; frame < frames; ++frame)
        {
            const auto sample = readSample (data, frame, 0);
            destination[static_cast<size_t> (frame) * 2] = sample;
            destination[static_cast<size_t> (frame) * 2 + 1] = sample;
        }

        lastOutputFrames = frames;
        return destination;
    }

    // Map channel indices to speaker positions according to the WAVE channel
    // mask. If a device supplies a non-standard layout, preserve the first
    // two channels rather than guessing.
    int leftIndex = 0;
    int rightIndex = 1;
    int centerIndex = -1;
    int lfeIndex = -1;
    int backLeftIndex = -1;
    int backRightIndex = -1;
    int sideLeftIndex = -1;
    int sideRightIndex = -1;

    if (channelMask != 0)
    {
        int index = 0;
        const uint32_t orderedMask[] = {
            SPEAKER_FRONT_LEFT, SPEAKER_FRONT_RIGHT, SPEAKER_FRONT_CENTER,
            SPEAKER_LOW_FREQUENCY, SPEAKER_BACK_LEFT, SPEAKER_BACK_RIGHT,
            SPEAKER_FRONT_LEFT_OF_CENTER, SPEAKER_FRONT_RIGHT_OF_CENTER,
            SPEAKER_BACK_CENTER, SPEAKER_SIDE_LEFT, SPEAKER_SIDE_RIGHT,
            SPEAKER_TOP_CENTER, SPEAKER_TOP_FRONT_LEFT, SPEAKER_TOP_FRONT_CENTER,
            SPEAKER_TOP_FRONT_RIGHT, SPEAKER_TOP_BACK_LEFT, SPEAKER_TOP_BACK_CENTER,
            SPEAKER_TOP_BACK_RIGHT
        };

        leftIndex = -1;
        rightIndex = -1;

        for (const auto speaker : orderedMask)
        {
            if ((channelMask & speaker) == 0)
                continue;

            if (index >= numChannels)
                break;

            switch (speaker)
            {
                case SPEAKER_FRONT_LEFT:              leftIndex = index; break;
                case SPEAKER_FRONT_RIGHT:             rightIndex = index; break;
                case SPEAKER_FRONT_CENTER:            centerIndex = index; break;
                case SPEAKER_LOW_FREQUENCY:           lfeIndex = index; break;
                case SPEAKER_BACK_LEFT:               backLeftIndex = index; break;
                case SPEAKER_BACK_RIGHT:              backRightIndex = index; break;
                case SPEAKER_SIDE_LEFT:               sideLeftIndex = index; break;
                case SPEAKER_SIDE_RIGHT:              sideRightIndex = index; break;
                default: break;
            }

            ++index;
        }
    }

    for (uint32_t frame = 0; frame < frames; ++frame)
    {
        float left = 0.0f;
        float right = 0.0f;

        if (leftIndex >= 0 && leftIndex < numChannels)
            left += readSample (data, frame, leftIndex);
        if (rightIndex >= 0 && rightIndex < numChannels)
            right += readSample (data, frame, rightIndex);
        if (centerIndex >= 0)
        {
            const auto center = readSample (data, frame, centerIndex) * minus3dB;
            left += center;
            right += center;
        }
        if (lfeIndex >= 0)
        {
            const auto lfe = readSample (data, frame, lfeIndex) * minus6dB;
            left += lfe;
            right += lfe;
        }
        if (backLeftIndex >= 0)
            left += readSample (data, frame, backLeftIndex) * minus3dB;
        if (backRightIndex >= 0)
            right += readSample (data, frame, backRightIndex) * minus3dB;
        if (sideLeftIndex >= 0)
            left += readSample (data, frame, sideLeftIndex) * minus3dB;
        if (sideRightIndex >= 0)
            right += readSample (data, frame, sideRightIndex) * minus3dB;

        destination[static_cast<size_t> (frame) * 2] = juce::jlimit (-1.0f, 1.0f, left);
        destination[static_cast<size_t> (frame) * 2 + 1] = juce::jlimit (-1.0f, 1.0f, right);
    }

    lastOutputFrames = frames;
    return destination;
}
} // namespace nbridge
