#include "WasapiLoopback.h"

#include "Windows/WinHeaders.h"
#include <ks.h>
#include <ksmedia.h>

namespace nbridge
{
namespace
{
constexpr DWORD loopbackFlags = AUDCLNT_STREAMFLAGS_LOOPBACK
                              | AUDCLNT_STREAMFLAGS_EVENTCALLBACK
                              | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
                              | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;

constexpr DWORD nativeLoopbackFlags = AUDCLNT_STREAMFLAGS_LOOPBACK
                                    | AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
} // namespace

WasapiLoopback::~WasapiLoopback()
{
    closeClient();
}

HRESULT WasapiLoopback::activateDevice (const juce::String& deviceId, juce::String& errorMessage)
{
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator;
    auto result = CoCreateInstance (__uuidof (MMDeviceEnumerator),
                                    nullptr,
                                    CLSCTX_ALL,
                                    IID_PPV_ARGS (enumerator.GetAddressOf()));

    if (FAILED (result))
    {
        errorMessage = "Unable to create the Windows audio device enumerator: " + describeHresult (result);
        return result;
    }

    if (deviceId.isNotEmpty())
    {
        result = enumerator->GetDevice (deviceId.toWideCharPointer(), device.ReleaseAndGetAddressOf());
        if (FAILED (result))
        {
            errorMessage = "The selected playback device is unavailable: " + describeHresult (result);
            return result;
        }
    }
    else
    {
        result = enumerator->GetDefaultAudioEndpoint (eRender, eConsole, device.ReleaseAndGetAddressOf());
        if (FAILED (result))
        {
            errorMessage = "No active Windows playback device was found: " + describeHresult (result);
            return result;
        }
    }

    LPWSTR id = nullptr;
    if (SUCCEEDED (device->GetId (&id)) && id != nullptr)
    {
        openedDeviceId = juce::String (id);
        CoTaskMemFree (id);
    }

    return S_OK;
}

HRESULT WasapiLoopback::tryFormat (const WAVEFORMATEX* format, DWORD flags, juce::String& errorMessage)
{
    Microsoft::WRL::ComPtr<IAudioClient> client;
    auto result = device->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr,
                                    reinterpret_cast<void**> (client.GetAddressOf()));
    if (FAILED (result))
    {
        errorMessage = "Unable to activate the playback device: " + describeHresult (result);
        return result;
    }

    result = initialiseAudioClient (std::move (client), format, flags, errorMessage);
    return result;
}

HRESULT WasapiLoopback::open (const CaptureOpenRequest& request,
                              HANDLE stopEvent,
                              juce::String& errorMessage)
{
    (void) stopEvent;
    closeClient();
    followsDefault = request.deviceId.isEmpty();
    openedDeviceId.clear();

    auto result = activateDevice (request.deviceId, errorMessage);
    if (FAILED (result))
        return result;

    // Preferred path: let the Windows audio engine deliver exactly the format
    // the plugin needs. This avoids an extra application-level conversion.
    WAVEFORMATEXTENSIBLE preferred {};
    makeFloatStereoFormat (request.requestedSampleRate, preferred);
    result = tryFormat (reinterpret_cast<const WAVEFORMATEX*> (&preferred), loopbackFlags, errorMessage);

    if (FAILED (result))
    {
        // Some endpoints reject auto-conversion. Fall back to the native mix
        // format; the capture manager converts and resamples it.
        Microsoft::WRL::ComPtr<IAudioClient> formatClient;
        auto activateResult = device->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr,
                                                reinterpret_cast<void**> (formatClient.GetAddressOf()));
        if (FAILED (activateResult))
            return activateResult;

        WAVEFORMATEX* mixFormat = nullptr;
        const auto mixResult = formatClient->GetMixFormat (&mixFormat);
        if (FAILED (mixResult) || mixFormat == nullptr)
        {
            errorMessage = "The playback device does not expose a supported mix format: "
                         + describeHresult (FAILED (mixResult) ? mixResult : E_FAIL);
            return FAILED (mixResult) ? mixResult : E_FAIL;
        }

        result = initialiseAudioClient (std::move (formatClient), mixFormat,
                                        nativeLoopbackFlags, errorMessage);
        CoTaskMemFree (mixFormat);

        if (FAILED (result))
            return result;
    }

    return S_OK;
}

bool WasapiLoopback::isSourceAlive() const noexcept
{
    if (device == nullptr || audioClient == nullptr)
        return false;

    DWORD state = 0;
    if (FAILED (device->GetState (&state)) || state != DEVICE_STATE_ACTIVE)
        return false;

    if (! followsDefault)
        return true;

    // Without a recorded endpoint id we cannot detect a default-device change;
    // keep the stream alive rather than forcing a reconnect loop.
    if (openedDeviceId.isEmpty())
        return true;

    // The UI promises that "default output" follows Windows changes. Compare
    // the current default endpoint with the one this client was opened on so
    // the capture manager can reopen the new device.
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  IID_PPV_ARGS (enumerator.GetAddressOf()))))
        return true;

    Microsoft::WRL::ComPtr<IMMDevice> currentDefault;
    if (FAILED (enumerator->GetDefaultAudioEndpoint (eRender, eConsole,
                                                     currentDefault.GetAddressOf())))
        return false;

    LPWSTR id = nullptr;
    if (FAILED (currentDefault->GetId (&id)) || id == nullptr)
        return true;

    const juce::String currentId (id);
    CoTaskMemFree (id);
    return currentId == openedDeviceId;
}
} // namespace nbridge
