#include "AudioDeviceManager.h"

#include "WinHeaders.h"
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <propsys.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>

namespace nbridge
{
namespace
{
// PKEY_AudioEngine_DeviceFormat is declared but not exported by any import
// library in the Windows SDK, so define the same property key locally.
const PROPERTYKEY kAudioEngineDeviceFormat = {
    { 0xf19f064d, 0x82c, 0x4e27, { 0xbc, 0x73, 0x68, 0x82, 0xa1, 0xbb, 0x8e, 0x4c } }, 0
};

using Microsoft::WRL::ComPtr;

class ScopedCom
{
public:
    ScopedCom()
    {
        result = CoInitializeEx (nullptr, COINIT_MULTITHREADED);
        shouldUninitialise = result == S_OK || result == S_FALSE;
    }

    ~ScopedCom()
    {
        if (shouldUninitialise)
            CoUninitialize();
    }

    bool isUsable() const noexcept
    {
        return SUCCEEDED (result) || result == RPC_E_CHANGED_MODE;
    }

private:
    HRESULT result = E_FAIL;
    bool shouldUninitialise = false;
};

juce::String getDeviceFriendlyName (IMMDevice* device)
{
    ComPtr<IPropertyStore> properties;
    if (FAILED (device->OpenPropertyStore (STGM_READ, properties.GetAddressOf())))
        return {};

    PROPVARIANT value;
    PropVariantInit (&value);
    juce::String name;

    if (SUCCEEDED (properties->GetValue (PKEY_Device_FriendlyName, &value))
        && value.vt == VT_LPWSTR)
        name = juce::String (value.pwszVal);

    PropVariantClear (&value);
    return name;
}

juce::String getDeviceDetail (IMMDevice* device)
{
    ComPtr<IPropertyStore> properties;
    if (FAILED (device->OpenPropertyStore (STGM_READ, properties.GetAddressOf())))
        return "Stereo";

    PROPVARIANT value;
    PropVariantInit (&value);
    juce::String detail { "Stereo" };

    if (SUCCEEDED (properties->GetValue (kAudioEngineDeviceFormat, &value))
        && value.vt == VT_BLOB
        && value.blob.cbSize >= sizeof (WAVEFORMATEX))
    {
        const auto* format = reinterpret_cast<const WAVEFORMATEX*> (value.blob.pBlobData);
        if (format->nChannels == 2)
            detail = "Stereo";
        else if (format->nChannels == 1)
            detail = "Mono";
        else if (format->nChannels > 2)
            detail = juce::String (format->nChannels) + " channels";

        if (format->nSamplesPerSec > 0)
        {
            const auto khz = static_cast<double> (format->nSamplesPerSec) / 1000.0;
            detail += " " + juce::String::charToString ((juce::juce_wchar) 0x00B7) + " "
                      + juce::String (khz, khz == std::floor (khz) ? 0 : 1) + " kHz";
        }
    }

    PropVariantClear (&value);
    return detail;
}
} // namespace

std::vector<AudioDeviceInfo> AudioDeviceManager::enumeratePlaybackDevices()
{
    std::vector<AudioDeviceInfo> devices;
    ScopedCom com;
    if (! com.isUsable())
        return devices;

    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED (CoCreateInstance (__uuidof (MMDeviceEnumerator),
                                  nullptr,
                                  CLSCTX_ALL,
                                  IID_PPV_ARGS (enumerator.GetAddressOf()))))
        return devices;

    juce::String defaultId;
    ComPtr<IMMDevice> defaultDevice;
    if (SUCCEEDED (enumerator->GetDefaultAudioEndpoint (eRender, eConsole,
                                                        defaultDevice.GetAddressOf())))
    {
        LPWSTR id = nullptr;
        if (SUCCEEDED (defaultDevice->GetId (&id)) && id != nullptr)
        {
            defaultId = juce::String (id);
            CoTaskMemFree (id);
        }
    }

    ComPtr<IMMDeviceCollection> collection;
    if (FAILED (enumerator->EnumAudioEndpoints (eRender, DEVICE_STATE_ACTIVE,
                                                collection.GetAddressOf())))
        return devices;

    UINT count = 0;
    collection->GetCount (&count);

    for (UINT i = 0; i < count; ++i)
    {
        ComPtr<IMMDevice> device;
        if (FAILED (collection->Item (i, device.GetAddressOf())))
            continue;

        LPWSTR id = nullptr;
        if (FAILED (device->GetId (&id)) || id == nullptr)
            continue;

        AudioDeviceInfo info;
        info.id = juce::String (id);
        CoTaskMemFree (id);

        info.name = getDeviceFriendlyName (device.Get());
        if (info.name.isEmpty())
            info.name = "Playback device " + juce::String (static_cast<int> (i + 1));

        info.detail = getDeviceDetail (device.Get());
        info.isDefault = info.id == defaultId;
        devices.push_back (std::move (info));
    }

    std::sort (devices.begin(), devices.end(), [] (const auto& a, const auto& b)
    {
        if (a.isDefault != b.isDefault)
            return a.isDefault;

        return a.name.compareIgnoreCase (b.name) < 0;
    });

    return devices;
}

bool AudioDeviceManager::deviceExists (const juce::String& deviceId)
{
    if (deviceId.isEmpty())
        return true;

    const auto devices = enumeratePlaybackDevices();
    return std::any_of (devices.begin(), devices.end(), [&deviceId] (const auto& device)
    {
        return device.id == deviceId;
    });
}
} // namespace nbridge
