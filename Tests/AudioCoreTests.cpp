#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include "Audio/AudioBufferFIFO.h"
#include "Audio/AudioFormatConverter.h"
#include "Audio/AudioResampler.h"

#if JUCE_WINDOWS
#include "Windows/WinHeaders.h"
#include <ks.h>
#include <ksmedia.h>
#include <mmreg.h>

#endif
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <iostream>
#include <iterator>
#include <thread>
#include <vector>

namespace
{
class FifoTest final : public juce::UnitTest
{
public:
    FifoTest() : juce::UnitTest ("AudioBufferFIFO", "nBridge") {}

    void runTest() override
    {
        beginTest ("Basic write and read");
        {
            nbridge::AudioBufferFIFO fifo (1024);
            std::vector<float> input (512);
            for (size_t i = 0; i < input.size(); ++i)
                input[i] = static_cast<float> (i);

            expectEquals<juce::int64> (fifo.write (input.data(), 256), 256u);
            expectEquals<juce::int64> (fifo.getAvailableFrames(), 256u);

            std::vector<float> output (512, -1.0f);
            expectEquals<juce::int64> (fifo.read (output.data(), 256), 256u);
            expectEquals<juce::int64> (fifo.getAvailableFrames(), 0u);
            for (size_t i = 0; i < 512; ++i)
                expectEquals (output[i], input[i]);
        }

        beginTest ("Wrap-around and partial reads");
        {
            nbridge::AudioBufferFIFO fifo (1024);
            std::vector<float> first (1400);
            for (size_t i = 0; i < first.size(); ++i)
                first[i] = static_cast<float> (i);

            expectEquals<juce::int64> (fifo.write (first.data(), 700), 700u);
            std::vector<float> discard (2400);
            expectEquals<juce::int64> (fifo.read (discard.data(), 600), 600u);
            expectEquals<juce::int64> (fifo.write (first.data(), 700), 700u);
            expectEquals<juce::int64> (fifo.getAvailableFrames(), 800u);

            std::vector<float> output (1600);
            expectEquals<juce::int64> (fifo.read (output.data(), 800), 800u);
            expectEquals<juce::int64> (fifo.getAvailableFrames(), 0u);
        }

        beginTest ("Overflow does not overwrite queued data");
        {
            nbridge::AudioBufferFIFO fifo (1024);
            std::vector<float> input (2048);
            for (size_t i = 0; i < input.size(); ++i)
                input[i] = static_cast<float> (i);

            expectEquals<juce::int64> (fifo.write (input.data(), 1000), 1000u);
            expectEquals<juce::int64> (fifo.write (input.data(), 100), 24u);
            expectEquals<juce::int64> (fifo.getAvailableFrames(), 1024u);
        }

        beginTest ("Consumer-side backlog discard");
        {
            nbridge::AudioBufferFIFO fifo (1024);
            std::vector<float> input (600, 1.0f);
            fifo.write (input.data(), 600);
            fifo.discardOldest (100);
            expectEquals<juce::int64> (fifo.getAvailableFrames(), 500u);
            fifo.snapToWriter();
            expectEquals<juce::int64> (fifo.getAvailableFrames(), 0u);
        }

        beginTest ("Concurrent producer and consumer preserve sample order");
        {
            nbridge::AudioBufferFIFO fifo (4096);
            std::atomic<bool> producerDone { false };
            std::atomic<uint32_t> produced { 0 };
            std::atomic<uint32_t> consumed { 0 };
            std::atomic<uint32_t> mismatches { 0 };

            std::thread producer ([&]
            {
                uint32_t frameIndex = 0;
                while (frameIndex < 200000)
                {
                    float block[64 * 2];
                    for (int frame = 0; frame < 64; ++frame)
                    {
                        const auto value = static_cast<float> (frameIndex + static_cast<uint32_t> (frame));
                        block[frame * 2] = value;
                        block[frame * 2 + 1] = -value;
                    }

                    uint32_t offset = 0;
                    while (offset < 64)
                    {
                        const auto written = fifo.write (block + offset * 2, 64 - offset);
                        offset += written;
                        if (written == 0)
                            std::this_thread::yield();
                    }

                    frameIndex += 64;
                    produced.store (frameIndex, std::memory_order_relaxed);
                }

                producerDone.store (true, std::memory_order_release);
            });

            std::vector<float> block (64 * 2);
            while (! producerDone.load (std::memory_order_acquire)
                   || fifo.getAvailableFrames() > 0)
            {
                const auto got = fifo.read (block.data(), 64);
                if (got == 0)
                {
                    std::this_thread::yield();
                    continue;
                }

                for (uint32_t frame = 0; frame < got; ++frame)
                {
                    const auto expected = static_cast<float> (consumed.load (std::memory_order_relaxed) + frame);
                    if (block[frame * 2] != expected || block[frame * 2 + 1] != -expected)
                        mismatches.fetch_add (1, std::memory_order_relaxed);
                }

                consumed.fetch_add (got, std::memory_order_relaxed);
            }

            producer.join();
            expectEquals<juce::int64> (mismatches.load(), 0u);
            expectEquals<juce::int64> (consumed.load(), 200000u);
        }
    }
};

#if JUCE_WINDOWS
class ConverterTest final : public juce::UnitTest
{
public:
    ConverterTest() : juce::UnitTest ("AudioFormatConverter", "nBridge") {}

    void runTest() override
    {
        beginTest ("PCM16 stereo");
        {
            WAVEFORMATEX format {};
            format.wFormatTag = WAVE_FORMAT_PCM;
            format.nChannels = 2;
            format.nSamplesPerSec = 48000;
            format.wBitsPerSample = 16;
            format.nBlockAlign = 4;
            format.nAvgBytesPerSec = 48000 * 4;

            std::vector<int16_t> samples { 16384, -16384, 32767, -32768 };
            nbridge::AudioFormatConverter converter;
            expect (converter.configure (&format));
            const auto* result = converter.convert (reinterpret_cast<const uint8_t*> (samples.data()), 2);
            expect (result != nullptr);
            expectWithinAbsoluteError (result[0], 0.5f, 0.0001f);
            expectWithinAbsoluteError (result[1], -0.5f, 0.0001f);
            expectWithinAbsoluteError (result[2], 0.99997f, 0.0001f);
            expectWithinAbsoluteError (result[3], -1.0f, 0.0001f);
        }

        beginTest ("Mono is duplicated");
        {
            WAVEFORMATEX format {};
            format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
            format.nChannels = 1;
            format.nSamplesPerSec = 44100;
            format.wBitsPerSample = 32;
            format.nBlockAlign = 4;
            format.nAvgBytesPerSec = 44100 * 4;

            const float samples[] { 0.25f, -0.75f };
            nbridge::AudioFormatConverter converter;
            expect (converter.configure (&format));
            const auto* result = converter.convert (reinterpret_cast<const uint8_t*> (samples), 2);
            expectWithinAbsoluteError (result[0], 0.25f, 0.0001f);
            expectWithinAbsoluteError (result[1], 0.25f, 0.0001f);
            expectWithinAbsoluteError (result[2], -0.75f, 0.0001f);
            expectWithinAbsoluteError (result[3], -0.75f, 0.0001f);
        }

        beginTest ("Extensible packed 24-bit and channel mask");
        {
            WAVEFORMATEXTENSIBLE format {};
            format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
            format.Format.nChannels = 6;
            format.Format.nSamplesPerSec = 48000;
            format.Format.wBitsPerSample = 24;
            format.Format.nBlockAlign = 18;
            format.Format.nAvgBytesPerSec = 48000 * 18;
            format.Format.cbSize = sizeof (WAVEFORMATEXTENSIBLE) - sizeof (WAVEFORMATEX);
            format.Samples.wValidBitsPerSample = 24;
            format.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT | SPEAKER_FRONT_CENTER
                                 | SPEAKER_LOW_FREQUENCY | SPEAKER_BACK_LEFT | SPEAKER_BACK_RIGHT;
            format.SubFormat = KSDATAFORMAT_SUBTYPE_PCM;

            std::vector<uint8_t> packet (18, 0);
            const auto write24 = [&packet] (int channel, int32_t value)
            {
                packet[static_cast<size_t> (channel) * 3] = static_cast<uint8_t> (value & 0xff);
                packet[static_cast<size_t> (channel) * 3 + 1] = static_cast<uint8_t> ((value >> 8) & 0xff);
                packet[static_cast<size_t> (channel) * 3 + 2] = static_cast<uint8_t> ((value >> 16) & 0xff);
            };

            write24 (0, 0x400000);
            write24 (1, 0x400000);

            nbridge::AudioFormatConverter converter;
            expect (converter.configure (&format.Format));
            const auto* result = converter.convert (packet.data(), 1);
            expectWithinAbsoluteError (result[0], 0.5f, 0.001f);
            expectWithinAbsoluteError (result[1], 0.5f, 0.001f);
        }

        beginTest ("Extensible 24 valid bits in a 32-bit container");
        {
            WAVEFORMATEXTENSIBLE format {};
            format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
            format.Format.nChannels = 2;
            format.Format.nSamplesPerSec = 48000;
            format.Format.wBitsPerSample = 32;
            format.Format.nBlockAlign = 8;
            format.Format.nAvgBytesPerSec = 48000 * 8;
            format.Format.cbSize = sizeof (WAVEFORMATEXTENSIBLE) - sizeof (WAVEFORMATEX);
            format.Samples.wValidBitsPerSample = 24;
            format.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
            format.SubFormat = KSDATAFORMAT_SUBTYPE_PCM;

            // 24 valid bits are left-aligned inside each 32-bit container.
            const int32_t samples[2] { 0x40000000, -0x40000000 };
            nbridge::AudioFormatConverter converter;
            expect (converter.configure (&format.Format));
            const auto* result = converter.convert (reinterpret_cast<const uint8_t*> (samples), 1);
            expectWithinAbsoluteError (result[0], 0.5f, 0.001f);
            expectWithinAbsoluteError (result[1], -0.5f, 0.001f);
        }

        beginTest ("Silent packets produce silence");
        {
            WAVEFORMATEX format {};
            format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
            format.nChannels = 2;
            format.nSamplesPerSec = 48000;
            format.wBitsPerSample = 32;
            format.nBlockAlign = 8;
            format.nAvgBytesPerSec = 48000 * 8;

            nbridge::AudioFormatConverter converter;
            expect (converter.configure (&format));
            const auto* result = converter.convert (nullptr, 64);
            expect (result != nullptr);
            expectEquals<juce::int64> (converter.getLastOutputFrames(), 64u);
            for (int i = 0; i < 128; ++i)
                expectEquals (result[i], 0.0f);
        }

        beginTest ("Oversized packets are clamped without reallocating");
        {
            WAVEFORMATEX format {};
            format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
            format.nChannels = 2;
            format.nSamplesPerSec = 48000;
            format.wBitsPerSample = 32;
            format.nBlockAlign = 8;
            format.nAvgBytesPerSec = 48000 * 8;

            std::vector<float> samples (9000 * 2, 0.1f);
            nbridge::AudioFormatConverter converter;
            expect (converter.configure (&format));
            expect (converter.convert (reinterpret_cast<const uint8_t*> (samples.data()), 9000) != nullptr);
            expectEquals<juce::int64> (converter.getLastOutputFrames(), 8192u);
        }

        beginTest ("Unsupported format is rejected");
        {
            WAVEFORMATEX format {};
            format.wFormatTag = 0x1234;
            format.nChannels = 2;
            format.nSamplesPerSec = 48000;
            format.wBitsPerSample = 20;
            format.nBlockAlign = 5;
            nbridge::AudioFormatConverter converter;
            expect (! converter.configure (&format));
        }
    }
};

#endif
class ResamplerTest final : public juce::UnitTest
{
public:
    ResamplerTest() : juce::UnitTest ("AudioResampler", "nBridge") {}

    static std::vector<float> generateSine (double rate, int frames, double frequency)
    {
        std::vector<float> result (static_cast<size_t> (frames) * 2);
        for (int i = 0; i < frames; ++i)
        {
            const auto sample = static_cast<float> (0.5 * std::sin (2.0 * juce::MathConstants<double>::pi
                                                                     * frequency * i / rate));
            result[static_cast<size_t> (i) * 2] = sample;
            result[static_cast<size_t> (i) * 2 + 1] = sample;
        }
        return result;
    }

    void runTest() override
    {
        beginTest ("48 kHz to 44.1 kHz preserves duration");
        {
            nbridge::AudioResampler resampler;
            expect (resampler.configure (48000.0, 44100.0));
            expect (! resampler.isBypass());

            const auto input = generateSine (48000.0, 48000, 1000.0);
            std::vector<float> output;
            constexpr uint32_t block = 480;

            for (uint32_t offset = 0; offset < 48000; offset += block)
            {
                uint32_t produced = 0;
                const auto* converted = resampler.process (input.data() + static_cast<size_t> (offset) * 2,
                                                           block, produced);
                if (converted != nullptr)
                    output.insert (output.end(), converted, converted + static_cast<size_t> (produced) * 2);
            }

            const auto outputFrames = output.size() / 2;
            expectWithinAbsoluteError (static_cast<double> (outputFrames), 44100.0, 600.0);

            double sum = 0.0;
            for (size_t i = 4000; i < output.size(); ++i)
                sum += static_cast<double> (output[i]) * output[i];
            const auto rms = std::sqrt (sum / static_cast<double> (output.size() - 4000));
            expectGreaterThan (rms, 0.2);
        }

        beginTest ("44.1 kHz to 48 kHz preserves duration");
        {
            nbridge::AudioResampler resampler;
            expect (resampler.configure (44100.0, 48000.0));
            const auto input = generateSine (44100.0, 44100, 440.0);
            std::vector<float> output;

            for (uint32_t offset = 0; offset < 44100; offset += 441)
            {
                uint32_t produced = 0;
                const auto* converted = resampler.process (input.data() + static_cast<size_t> (offset) * 2,
                                                           441, produced);
                if (converted != nullptr)
                    output.insert (output.end(), converted, converted + static_cast<size_t> (produced) * 2);
            }

            expectWithinAbsoluteError (static_cast<double> (output.size() / 2), 48000.0, 700.0);
        }

        beginTest ("Large 96 kHz packets stay within the output buffer");
        {
            nbridge::AudioResampler resampler;
            expect (resampler.configure (96000.0, 44100.0));
            const auto input = generateSine (96000.0, 32768, 1000.0);
            uint32_t produced = 0;
            const auto* converted = resampler.process (input.data(), 32768, produced);
            expect (converted != nullptr);
            expectGreaterThan<juce::int64> (produced, 0u);
            expectLessOrEqual<juce::int64> (produced, 32768u);
        }

        beginTest ("Irregular small packets preserve duration and finite stereo output");
        {
            static constexpr double rates[][2] {
                { 48000.0, 44100.0 },
                { 44100.0, 48000.0 },
                { 96000.0, 48000.0 }
            };
            static constexpr uint32_t packetSizes[] { 1, 7, 64, 255, 31, 480, 3, 1024 };

            for (const auto& ratePair : rates)
            {
                const auto sourceRate = ratePair[0];
                const auto destinationRate = ratePair[1];
                const auto inputFrames = static_cast<uint32_t> (sourceRate);
                const auto input = generateSine (sourceRate, static_cast<int> (inputFrames), 997.0);

                nbridge::AudioResampler resampler;
                expect (resampler.configure (sourceRate, destinationRate));

                std::vector<float> output;
                uint32_t offset = 0;
                uint32_t packetIndex = 0;
                while (offset < inputFrames)
                {
                    const auto frames = std::min (packetSizes[packetIndex % std::size (packetSizes)],
                                                  inputFrames - offset);
                    uint32_t produced = 0;
                    const auto* converted = resampler.process (
                        input.data() + static_cast<size_t> (offset) * 2, frames, produced);

                    if (converted != nullptr)
                        output.insert (output.end(), converted,
                                       converted + static_cast<size_t> (produced) * 2);

                    offset += frames;
                    ++packetIndex;
                }

                const auto expected = static_cast<double> (inputFrames)
                                    * destinationRate / sourceRate;
                expectWithinAbsoluteError (static_cast<double> (output.size() / 2),
                                           expected, 64.0);

                bool valid = true;
                for (const auto sample : output)
                    valid = valid && std::isfinite (sample) && std::abs (sample) <= 1.0f;
                expect (valid, "Resampler produced invalid samples");
            }
        }

        beginTest ("Equal rates bypass with no copy");
        {
            nbridge::AudioResampler resampler;
            expect (resampler.configure (48000.0, 48000.0));
            expect (resampler.isBypass());
            const auto input = generateSine (48000.0, 100, 1000.0);
            uint32_t produced = 0;
            const auto* result = resampler.process (input.data(), 100, produced);
            expect (result == input.data());
            expectEquals<juce::int64> (produced, 100u);
        }
    }
};

FifoTest fifoTest;
#if JUCE_WINDOWS
ConverterTest converterTest;
#endif
ResamplerTest resamplerTest;
} // namespace

int main()
{
    juce::UnitTestRunner runner;
    runner.setAssertOnFailure (false);
    runner.runAllTests();

    int failures = 0;
    for (int i = 0; i < runner.getNumResults(); ++i)
        failures += runner.getResult (i)->failures;

    if (failures > 0)
    {
        std::cerr << failures << " test assertion(s) failed\n";
        return 1;
    }

    std::cout << "All nBridge audio core tests passed\n";
    return 0;
}
