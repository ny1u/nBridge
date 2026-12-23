#include "WasapiCaptureBase.h"

#include "Windows/WinHeaders.h"
#include <ks.h>
#include <ksmedia.h>
#include <mmreg.h>

#include <cstring>

namespace nbridge
{
namespace
{
juce::String formatMessageForHresult (HRESULT result)
{
    wchar_t* buffer = nullptr;
    const auto length = FormatMessageW (FORMAT_MESSAGE_ALLOCATE_BUFFER
                                            | FORMAT_MESSAGE_FROM_SYSTEM
                                            | FORMAT_MESSAGE_IGNORE_INSERTS,
                                        nullptr,
                                        static_cast<DWORD> (result),
                                        MAKELANGID (LANG_NEUTRAL, SUBLANG_DEFAULT),
                                        reinterpret_cast<LPWSTR> (&buffer),
                                        0,
                                        nullptr);

    juce::String message;
    if (length > 0 && buffer != nullptr)
        message = juce::String (buffer, static_cast<int> (length)).trim();

    if (buffer != nullptr)
        LocalFree (buffer);

    return message;
}
} // namespace

WasapiCaptureBase::~WasapiCaptureBase()
{
    closeClient();
}

juce::String WasapiCaptureBase::describeHresult (HRESULT result)
{
    auto text = formatMessageForHresult (result);
    if (text.isEmpty())
        text = "Windows audio error";

    return text + " (0x" + juce::String::toHexString (static_cast<int> (result)).paddedLeft ('0', 8) + ")";
}

bool WasapiCaptureBase::makeFloatStereoFormat (int sampleRate, WAVEFORMATEXTENSIBLE& format)
{
    if (sampleRate <= 0)
        return false;

    std::memset (&format, 0, sizeof (format));
    format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    format.Format.nChannels = 2;
    format.Format.nSamplesPerSec = static_cast<DWORD> (sampleRate);
    format.Format.wBitsPerSample = 32;
    format.Format.nBlockAlign = 8;
    format.Format.nAvgBytesPerSec = static_cast<DWORD> (sampleRate) * 8;
    format.Format.cbSize = sizeof (WAVEFORMATEXTENSIBLE) - sizeof (WAVEFORMATEX);
    format.Samples.wValidBitsPerSample = 32;
    format.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    format.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    return true;
}

bool WasapiCaptureBase::makePcm16StereoFormat (int sampleRate, WAVEFORMATEX& format)
{
    if (sampleRate <= 0)
        return false;

    std::memset (&format, 0, sizeof (format));
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = 2;
    format.nSamplesPerSec = static_cast<DWORD> (sampleRate);
    format.wBitsPerSample = 16;
    format.nBlockAlign = 4;
    format.nAvgBytesPerSec = static_cast<DWORD> (sampleRate) * 4;
    return true;
}

HRESULT WasapiCaptureBase::initialiseAudioClient (Microsoft::WRL::ComPtr<IAudioClient> client,
                                                  const WAVEFORMATEX* requestedFormat,
                                                  DWORD streamFlags,
                                                  juce::String& errorMessage)
{
    if (client == nullptr || requestedFormat == nullptr)
    {
        errorMessage = "Invalid WASAPI client or audio format";
        return E_INVALIDARG;
    }

    const auto result = client->Initialize (AUDCLNT_SHAREMODE_SHARED,
                                            streamFlags,
                                            0,
                                            0,
                                            requestedFormat,
                                            nullptr);

    if (FAILED (result))
    {
        errorMessage = describeHresult (result);
        return result;
    }

    captureClient.Reset();
    auto captureResult = client->GetService (IID_PPV_ARGS (captureClient.ReleaseAndGetAddressOf()));
    if (FAILED (captureResult))
    {
        errorMessage = "Unable to obtain the WASAPI capture client: " + describeHresult (captureResult);
        captureClient.Reset();
        return captureResult;
    }

    sampleEvent = CreateEventW (nullptr, FALSE, FALSE, nullptr);
    if (sampleEvent == nullptr)
    {
        errorMessage = "Unable to create the WASAPI capture event";
        captureClient.Reset();
        return HRESULT_FROM_WIN32 (GetLastError());
    }

    captureResult = client->SetEventHandle (sampleEvent);
    if (FAILED (captureResult))
    {
        errorMessage = "Unable to attach the WASAPI capture event: " + describeHresult (captureResult);
        closeClient();
        return captureResult;
    }

    audioClient = std::move (client);
    const auto bytes = sizeof (WAVEFORMATEX) + requestedFormat->cbSize;
    formatBytes.assign (reinterpret_cast<const uint8_t*> (requestedFormat),
                        reinterpret_cast<const uint8_t*> (requestedFormat) + bytes);
    updateFormatInfo (*requestedFormat);
    return S_OK;
}

void WasapiCaptureBase::updateFormatInfo (const WAVEFORMATEX& format) noexcept
{
    formatInfo = {};
    formatInfo.sampleRate = static_cast<int> (format.nSamplesPerSec);
    formatInfo.channels = static_cast<int> (format.nChannels);
    formatInfo.bitsPerSample = static_cast<int> (format.wBitsPerSample);
    formatInfo.blockAlign = static_cast<int> (format.nBlockAlign);
    formatInfo.formatTag = static_cast<int> (format.wFormatTag);

    if (format.wFormatTag == WAVE_FORMAT_EXTENSIBLE
        && format.cbSize >= sizeof (WAVEFORMATEXTENSIBLE) - sizeof (WAVEFORMATEX))
    {
        const auto* extended = reinterpret_cast<const WAVEFORMATEXTENSIBLE*> (&format);
        formatInfo.channelMask = extended->dwChannelMask;
        formatInfo.isFloat = extended->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    }
    else
    {
        formatInfo.isFloat = format.wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
    }
}

HRESULT WasapiCaptureBase::start()
{
    if (audioClient == nullptr)
        return E_NOT_VALID_STATE;

    const auto result = audioClient->Start();
    if (SUCCEEDED (result))
        running = true;

    return result;
}

HRESULT WasapiCaptureBase::stop()
{
    if (audioClient != nullptr && running)
    {
        audioClient->Stop();
        running = false;
    }

    return S_OK;
}

HRESULT WasapiCaptureBase::getNextPacket (BYTE*& data, UINT32& frames, DWORD& flags)
{
    data = nullptr;
    frames = 0;
    flags = 0;

    if (captureClient == nullptr)
        return E_NOT_VALID_STATE;

    UINT32 packetFrames = 0;
    const auto sizeResult = captureClient->GetNextPacketSize (&packetFrames);
    if (FAILED (sizeResult))
        return sizeResult;

    if (packetFrames == 0)
        return S_FALSE;

    UINT64 devicePosition = 0;
    UINT64 qpcPosition = 0;
    const auto bufferResult = captureClient->GetBuffer (&data, &frames, &flags, &devicePosition, &qpcPosition);
    if (FAILED (bufferResult))
        return bufferResult;

    return S_OK;
}

HRESULT WasapiCaptureBase::releasePacket (UINT32 frames)
{
    return captureClient != nullptr ? captureClient->ReleaseBuffer (frames) : E_NOT_VALID_STATE;
}

const WAVEFORMATEX* WasapiCaptureBase::getFormat() const noexcept
{
    return formatBytes.empty() ? nullptr : reinterpret_cast<const WAVEFORMATEX*> (formatBytes.data());
}

void WasapiCaptureBase::closeClient() noexcept
{
    stop();

    if (audioClient != nullptr)
        audioClient->Reset();

    captureClient.Reset();
    audioClient.Reset();

    if (sampleEvent != nullptr)
    {
        CloseHandle (sampleEvent);
        sampleEvent = nullptr;
    }

    running = false;
}
} // namespace nbridge
