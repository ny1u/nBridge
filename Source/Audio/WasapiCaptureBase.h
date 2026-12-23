#pragma once

#include "CaptureTypes.h"

#include <juce_core/juce_core.h>

#include "Windows/WinHeaders.h"
#include <audioclient.h>
#include <wrl/client.h>

#include <cstdint>
#include <vector>

namespace nbridge
{
struct CaptureOpenRequest
{
    juce::String deviceId;
    DWORD processId = 0;
    int requestedSampleRate = 48000;
};

struct CaptureFormatInfo
{
    int sampleRate = 0;
    int channels = 0;
    int bitsPerSample = 0;
    int blockAlign = 0;
    int formatTag = 0;
    uint32_t channelMask = 0;
    bool isFloat = false;
};

class IWasapiCaptureSource
{
public:
    virtual ~IWasapiCaptureSource() = default;

    virtual HRESULT open (const CaptureOpenRequest& request,
                          HANDLE stopEvent,
                          juce::String& errorMessage) = 0;
    virtual HRESULT start() = 0;
    virtual HRESULT stop() = 0;
    virtual HANDLE eventHandle() const noexcept = 0;

    virtual HRESULT getNextPacket (BYTE*& data, UINT32& frames, DWORD& flags) = 0;
    virtual HRESULT releasePacket (UINT32 frames) = 0;

    virtual bool isSourceAlive() const noexcept = 0;
    virtual const WAVEFORMATEX* getFormat() const noexcept = 0;
    virtual CaptureFormatInfo getFormatInfo() const noexcept = 0;
};

class WasapiCaptureBase : public IWasapiCaptureSource
{
public:
    ~WasapiCaptureBase() override;

    HRESULT start() override;
    HRESULT stop() override;
    HANDLE eventHandle() const noexcept override { return sampleEvent; }
    HRESULT getNextPacket (BYTE*& data, UINT32& frames, DWORD& flags) override;
    HRESULT releasePacket (UINT32 frames) override;
    const WAVEFORMATEX* getFormat() const noexcept override;
    CaptureFormatInfo getFormatInfo() const noexcept override { return formatInfo; }

    static juce::String describeHresult (HRESULT result);
    static bool makeFloatStereoFormat (int sampleRate, WAVEFORMATEXTENSIBLE& format);
    static bool makePcm16StereoFormat (int sampleRate, WAVEFORMATEX& format);

protected:
    HRESULT initialiseAudioClient (Microsoft::WRL::ComPtr<IAudioClient> client,
                                   const WAVEFORMATEX* requestedFormat,
                                   DWORD streamFlags,
                                   juce::String& errorMessage);
    void closeClient() noexcept;
    void updateFormatInfo (const WAVEFORMATEX& format) noexcept;

    Microsoft::WRL::ComPtr<IAudioClient> audioClient;
    Microsoft::WRL::ComPtr<IAudioCaptureClient> captureClient;
    HANDLE sampleEvent = nullptr;
    bool running = false;
    std::vector<uint8_t> formatBytes;
    CaptureFormatInfo formatInfo;
};
} // namespace nbridge
