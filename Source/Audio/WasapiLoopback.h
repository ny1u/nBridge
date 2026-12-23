#pragma once

#include "WasapiCaptureBase.h"

#include <mmdeviceapi.h>
#include <wrl/client.h>

namespace nbridge
{
class WasapiLoopback final : public WasapiCaptureBase
{
public:
    ~WasapiLoopback() override;

    HRESULT open (const CaptureOpenRequest& request,
                  HANDLE stopEvent,
                  juce::String& errorMessage) override;

    bool isSourceAlive() const noexcept override;

private:
    HRESULT activateDevice (const juce::String& deviceId, juce::String& errorMessage);
    HRESULT tryFormat (const WAVEFORMATEX* format, DWORD flags, juce::String& errorMessage);

    Microsoft::WRL::ComPtr<IMMDevice> device;
    juce::String openedDeviceId;
    bool followsDefault = false;
};
} // namespace nbridge
