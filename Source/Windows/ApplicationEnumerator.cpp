#include "ApplicationEnumerator.h"

#include "WinHeaders.h"
#include <audiopolicy.h>
#include <winver.h>
#include <mmdeviceapi.h>
#include <propsys.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <vector>

namespace nbridge
{
namespace
{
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

juce::String fileDescription (const juce::String& path)
{
    DWORD ignored = 0;
    const auto size = GetFileVersionInfoSizeW (path.toWideCharPointer(), &ignored);
    if (size == 0)
        return {};

    std::vector<uint8_t> data (size);
    if (! GetFileVersionInfoW (path.toWideCharPointer(), 0, size, data.data()))
        return {};

    struct Translation
    {
        WORD language;
        WORD codePage;
    };

    Translation* translations = nullptr;
    UINT translationBytes = 0;
    juce::String result;

    if (VerQueryValueW (data.data(), L"\\VarFileInfo\\Translation",
                        reinterpret_cast<void**> (&translations), &translationBytes)
        && translationBytes >= sizeof (Translation) && translations != nullptr)
    {
        for (UINT i = 0; i < translationBytes / sizeof (Translation); ++i)
        {
            const auto query = "\\StringFileInfo\\"
                             + juce::String::toHexString (translations[i].language).paddedLeft ('0', 4)
                             + juce::String::toHexString (translations[i].codePage).paddedLeft ('0', 4)
                             + "\\FileDescription";

            wchar_t* value = nullptr;
            UINT valueChars = 0;
            if (VerQueryValueW (data.data(), query.toWideCharPointer(),
                                reinterpret_cast<void**> (&value), &valueChars)
                && value != nullptr && valueChars > 0)
            {
                result = juce::String (value, static_cast<int> (valueChars)).trim();
                if (result.isNotEmpty())
                    break;
            }
        }
    }

    return result;
}

juce::Image imageFromHicon (HICON icon, int size)
{
    if (icon == nullptr || size <= 0)
        return {};

    BITMAPINFO bitmapInfo {};
    bitmapInfo.bmiHeader.biSize = sizeof (BITMAPINFOHEADER);
    bitmapInfo.bmiHeader.biWidth = size;
    bitmapInfo.bmiHeader.biHeight = -size;
    bitmapInfo.bmiHeader.biPlanes = 1;
    bitmapInfo.bmiHeader.biBitCount = 32;
    bitmapInfo.bmiHeader.biCompression = BI_RGB;

    void* pixels = nullptr;
    const auto screen = GetDC (nullptr);
    const auto bitmap = CreateDIBSection (screen, &bitmapInfo, DIB_RGB_COLORS,
                                          &pixels, nullptr, 0);
    if (bitmap == nullptr || pixels == nullptr)
    {
        if (bitmap != nullptr)
            DeleteObject (bitmap);
        ReleaseDC (nullptr, screen);
        return {};
    }

    const auto memory = CreateCompatibleDC (screen);
    const auto oldBitmap = SelectObject (memory, bitmap);
    std::memset (pixels, 0, static_cast<size_t> (size) * static_cast<size_t> (size) * 4);
    DrawIconEx (memory, 0, 0, icon, size, size, 0, nullptr, DI_NORMAL);
    SelectObject (memory, oldBitmap);
    DeleteDC (memory);
    ReleaseDC (nullptr, screen);

    juce::Image image (juce::Image::ARGB, size, size, true);
    juce::Image::BitmapData destination (image, juce::Image::BitmapData::writeOnly);
    const auto* source = static_cast<const uint8_t*> (pixels);

    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            const auto index = static_cast<size_t> (y * size + x) * 4;
            const auto blue = source[index];
            const auto green = source[index + 1];
            const auto red = source[index + 2];
            auto alpha = source[index + 3];

            if (alpha == 0 && (red != 0 || green != 0 || blue != 0))
                alpha = 255;

            juce::PixelARGB pixel;
            pixel.setARGB (alpha,
                           static_cast<uint8_t> (red * alpha / 255),
                           static_cast<uint8_t> (green * alpha / 255),
                           static_cast<uint8_t> (blue * alpha / 255));
            auto* target = reinterpret_cast<juce::PixelARGB*> (
                destination.getPixelPointer (x, y));
            *target = pixel;
        }
    }

    DeleteObject (bitmap);
    return image;
}

juce::Image iconForPath (const juce::String& path)
{
    SHFILEINFOW info {};
    if (SHGetFileInfoW (path.toWideCharPointer(), 0, &info, sizeof (info),
                        SHGFI_ICON | SHGFI_SMALLICON) == 0
        || info.hIcon == nullptr)
        return {};

    auto image = imageFromHicon (info.hIcon, 20);
    DestroyIcon (info.hIcon);
    return image;
}

std::vector<juce::String> endpointIds()
{
    std::vector<juce::String> result;

    const auto addId = [&result] (LPWSTR id)
    {
        if (id == nullptr)
            return;

        const juce::String value (id);
        CoTaskMemFree (id);
        if (value.isNotEmpty()
            && std::find (result.begin(), result.end(), value) == result.end())
            result.push_back (value);
    };

    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED (CoCreateInstance (__uuidof (MMDeviceEnumerator),
                                  nullptr,
                                  CLSCTX_ALL,
                                  IID_PPV_ARGS (enumerator.GetAddressOf()))))
        return result;

    ComPtr<IMMDeviceCollection> devices;
    if (SUCCEEDED (enumerator->EnumAudioEndpoints (eRender, DEVICE_STATE_ACTIVE,
                                                   devices.GetAddressOf())))
    {
        UINT count = 0;
        devices->GetCount (&count);
        for (UINT i = 0; i < count; ++i)
        {
            ComPtr<IMMDevice> device;
            if (FAILED (devices->Item (i, device.GetAddressOf())))
                continue;

            LPWSTR id = nullptr;
            if (SUCCEEDED (device->GetId (&id)))
                addId (id);
        }
    }

    // Some applications register on the role-specific default endpoint even
    // when the general endpoint list has changed underneath us.
    const ERole roles[] { eConsole, eMultimedia, eCommunications };
    for (const auto role : roles)
    {
        ComPtr<IMMDevice> device;
        LPWSTR id = nullptr;
        if (SUCCEEDED (enumerator->GetDefaultAudioEndpoint (eRender, role,
                                                           device.GetAddressOf()))
            && SUCCEEDED (device->GetId (&id)))
            addId (id);
    }

    return result;
}

struct ProcessTree
{
    std::map<uint32_t, uint32_t> parents;
    std::map<uint32_t, juce::String> pathCache;

    juce::String pathFor (uint32_t pid)
    {
        const auto found = pathCache.find (pid);
        if (found != pathCache.end())
            return found->second;

        auto path = ApplicationEnumerator::processImagePath (pid);
        pathCache.emplace (pid, path);
        return path;
    }

    uint32_t rootFor (uint32_t pid, const juce::String& path)
    {
        auto root = pid;
        auto current = pid;

        for (int depth = 0; depth < 32; ++depth)
        {
            const auto parent = parents.find (current);
            if (parent == parents.end() || parent->second == 0 || parent->second == current)
                break;

            const auto parentPath = pathFor (parent->second);
            if (! parentPath.equalsIgnoreCase (path))
                break;

            root = parent->second;
            current = parent->second;
        }

        return root;
    }
};

ProcessTree processTree()
{
    ProcessTree tree;

    const auto snapshot = CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return tree;

    PROCESSENTRY32W entry {};
    entry.dwSize = sizeof (entry);

    if (Process32FirstW (snapshot, &entry))
    {
        do
        {
            tree.parents[entry.th32ProcessID] = entry.th32ParentProcessID;
        }
        while (Process32NextW (snapshot, &entry));
    }

    CloseHandle (snapshot);
    return tree;
}

juce::String sessionDisplayName (IAudioSessionControl2* session)
{
    LPWSTR value = nullptr;
    juce::String result;
    if (SUCCEEDED (session->GetDisplayName (&value)) && value != nullptr)
    {
        result = juce::String (value).trim();
        CoTaskMemFree (value);
    }
    return result;
}

juce::Image sessionIcon (IAudioSessionControl2* session)
{
    LPWSTR value = nullptr;
    if (SUCCEEDED (session->GetIconPath (&value)) && value != nullptr)
    {
        const juce::String path (value);
        CoTaskMemFree (value);
        if (path.isNotEmpty())
            return iconForPath (path);
    }

    return {};
}
} // namespace

juce::String ApplicationEnumerator::processImagePath (uint32_t processId)
{
    if (processId == 0)
        return {};

    const auto process = OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                      static_cast<DWORD> (processId));
    if (process == nullptr)
        return {};

    wchar_t path[32768] {};
    DWORD length = static_cast<DWORD> (std::size (path));
    juce::String result;

    if (QueryFullProcessImageNameW (process, 0, path, &length))
        result = juce::String (path, static_cast<int> (length));

    CloseHandle (process);
    return result;
}

juce::String ApplicationEnumerator::displayNameForImagePath (const juce::String& path)
{
    if (path.isEmpty())
        return {};

    auto description = fileDescription (path);
    if (description.isNotEmpty())
        return description;

    auto filename = juce::File (path).getFileNameWithoutExtension();
    return filename.isNotEmpty() ? filename : juce::File (path).getFileName();
}

std::vector<ApplicationInfo> ApplicationEnumerator::enumerateAudioApplications()
{
    std::vector<ApplicationInfo> result;
    ScopedCom com;
    if (! com.isUsable())
        return result;

    const auto currentProcess = static_cast<uint32_t> (GetCurrentProcessId());
    auto tree = processTree();
    std::map<juce::String, ApplicationInfo> byApplication;

    for (const auto& endpointId : endpointIds())
    {
        ComPtr<IMMDeviceEnumerator> enumerator;
        if (FAILED (CoCreateInstance (__uuidof (MMDeviceEnumerator),
                                      nullptr,
                                      CLSCTX_ALL,
                                      IID_PPV_ARGS (enumerator.GetAddressOf()))))
            continue;

        ComPtr<IMMDevice> device;
        if (FAILED (enumerator->GetDevice (endpointId.toWideCharPointer(),
                                           device.GetAddressOf())))
            continue;

        ComPtr<IAudioSessionManager2> sessionManager;
        if (FAILED (device->Activate (__uuidof (IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                      reinterpret_cast<void**> (sessionManager.GetAddressOf()))))
            continue;

        ComPtr<IAudioSessionEnumerator> sessions;
        if (FAILED (sessionManager->GetSessionEnumerator (sessions.GetAddressOf())))
            continue;

        int count = 0;
        sessions->GetCount (&count);

        for (int i = 0; i < count; ++i)
        {
            ComPtr<IAudioSessionControl> sessionControl;
            if (FAILED (sessions->GetSession (i, sessionControl.GetAddressOf())))
                continue;

            ComPtr<IAudioSessionControl2> session;
            if (FAILED (sessionControl.As (&session)))
                continue;

            DWORD pid = 0;
            if (FAILED (session->GetProcessId (&pid)) || pid == 0
                || pid == currentProcess)
                continue;

            if (session->IsSystemSoundsSession() == S_OK)
                continue;

            AudioSessionState state = AudioSessionStateExpired;
            if (SUCCEEDED (session->GetState (&state)) && state == AudioSessionStateExpired)
                continue;

            // GetProcessId() is reliable for normal desktop apps. If the
            // process is protected, the session name and icon still let the
            // user identify it; it stays selectable by PID.
            const auto path = processImagePath (pid);
            const auto displayName = sessionDisplayName (session.Get());

            auto name = displayNameForImagePath (path);
            if (name.isEmpty())
                name = displayName;
            if (name.isEmpty())
                name = path.isNotEmpty() ? juce::File (path).getFileNameWithoutExtension()
                                         : juce::String ("Application");

            auto icon = iconForPath (path);
            if (! icon.isValid())
                icon = sessionIcon (session.Get());

            ApplicationInfo info;
            info.pid = pid;
            info.name = name;
            info.executablePath = path;
            info.icon = icon;
            info.hasActiveAudio = state == AudioSessionStateActive;

            const auto key = path.isNotEmpty() ? path.toLowerCase()
                                               : "pid:" + juce::String (static_cast<int64_t> (pid));
            auto existing = byApplication.find (key);
            if (existing == byApplication.end())
            {
                byApplication.emplace (key, std::move (info));
            }
            else
            {
                existing->second.hasActiveAudio = existing->second.hasActiveAudio
                                               || info.hasActiveAudio;
            }
        }
    }

    result.reserve (byApplication.size());
    for (auto& entry : byApplication)
    {
        auto info = std::move (entry.second);
        if (info.executablePath.isNotEmpty())
        {
            // Capture the top-level instance of an app so process-loopback's
            // include-tree mode also covers its renderer/audio child processes.
            const auto root = tree.rootFor (info.pid, info.executablePath);
            if (root != 0)
                info.pid = root;
        }
        result.push_back (std::move (info));
    }

    std::sort (result.begin(), result.end(), [] (const auto& a, const auto& b)
    {
        if (a.hasActiveAudio != b.hasActiveAudio)
            return a.hasActiveAudio;

        return a.name.compareIgnoreCase (b.name) < 0;
    });

    return result;
}

uint32_t ApplicationEnumerator::findProcessIdByExecutablePath (const juce::String& executablePath)
{
    if (executablePath.isEmpty())
        return 0;

    const auto snapshot = CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return 0;

    PROCESSENTRY32W entry {};
    entry.dwSize = sizeof (entry);
    uint32_t result = 0;
    const auto ownPid = static_cast<uint32_t> (GetCurrentProcessId());

    if (Process32FirstW (snapshot, &entry))
    {
        do
        {
            if (entry.th32ProcessID == 0 || entry.th32ProcessID == ownPid)
                continue;

            const auto candidate = processImagePath (entry.th32ProcessID);
            if (candidate.isNotEmpty()
                && candidate.equalsIgnoreCase (executablePath))
            {
                result = static_cast<uint32_t> (entry.th32ProcessID);
                break;
            }
        }
        while (Process32NextW (snapshot, &entry));
    }

    CloseHandle (snapshot);
    return result;
}
} // namespace nbridge
