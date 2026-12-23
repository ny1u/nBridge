#include "ProcessLoopback.h"

#include "Windows/WinHeaders.h"
#include <audioclientactivationparams.h>
#include <ks.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <propidl.h>
#include <wrl/implements.h>


namespace nbridge
{
namespace
{
constexpr DWORD processLoopbackFlags = AUDCLNT_STREAMFLAGS_LOOPBACK
                                     | AUDCLNT_STREAMFLAGS_EVENTCALLBACK
                                     | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
                                     | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;

constexpr DWORD nativeProcessLoopbackFlags = AUDCLNT_STREAMFLAGS_LOOPBACK
                                           | AUDCLNT_STREAMFLAGS_EVENTCALLBACK;

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::FtmBase;
using Microsoft::WRL::Make;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;
using Microsoft::WRL::ClassicCom;

class ActivationCompletionHandler final
    : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
                          FtmBase,
                          IActivateAudioInterfaceCompletionHandler>
{
public:
    ActivationCompletionHandler()
        : completed (CreateEventW (nullptr, FALSE, FALSE, nullptr))
    {
    }

    ~ActivationCompletionHandler() override
    {
        if (completed != nullptr)
            CloseHandle (completed);
    }

    STDMETHODIMP ActivateCompleted (IActivateAudioInterfaceAsyncOperation* operation) override
    {
        HRESULT operationResult = E_UNEXPECTED;
        HRESULT activationResult = E_UNEXPECTED;
        ComPtr<IUnknown> activated;

        if (operation != nullptr)
        {
            operationResult = operation->GetActivateResult (&activationResult,
                                                            activated.GetAddressOf());
        }

        if (SUCCEEDED (operationResult) && SUCCEEDED (activationResult))
        {
            result = activated.As (&audioClient);
            if (FAILED (result))
                activationHresult = result;
            else
                activationHresult = S_OK;
        }
        else
        {
            activationHresult = FAILED (operationResult) ? operationResult : activationResult;
        }

        if (completed != nullptr)
            SetEvent (completed);

        return S_OK;
    }

    HANDLE eventHandle() const noexcept { return completed; }
    HRESULT activationHresult = E_UNEXPECTED;
    ComPtr<IAudioClient> audioClient;

private:
    HANDLE completed = nullptr;
    HRESULT result = E_UNEXPECTED;
};
} // namespace

ProcessLoopback::~ProcessLoopback()
{
    closeClient();
}

int ProcessLoopback::getWindowsBuildNumber() noexcept
{
    using RtlGetVersionFn = LONG (WINAPI*) (PRTL_OSVERSIONINFOW);

    const auto ntdll = GetModuleHandleW (L"ntdll.dll");
    if (ntdll == nullptr)
        return 0;

    const auto getVersion = reinterpret_cast<RtlGetVersionFn> (
        GetProcAddress (ntdll, "RtlGetVersion"));

    if (getVersion == nullptr)
        return 0;

    RTL_OSVERSIONINFOW info {};
    info.dwOSVersionInfoSize = sizeof (info);
    return SUCCEEDED (getVersion (&info)) ? static_cast<int> (info.dwBuildNumber) : 0;
}

bool ProcessLoopback::isSupported() noexcept
{
    return getWindowsBuildNumber() >= firstAttemptBuild;
}

bool ProcessLoopback::isDocumentedSupported() noexcept
{
    // Microsoft's reference pages list "Windows 10 Build 20348" as the minimum.
    return getWindowsBuildNumber() >= firstDocumentedBuild;
}

juce::String ProcessLoopback::getUnsupportedMessage()
{
    return "Application capture requires Windows 10 version 2004 (build 19041) or newer. "
           "This Windows build is " + juce::String (getWindowsBuildNumber()) + ".";
}

juce::String ProcessLoopback::getSupportMessage()
{
    const auto build = getWindowsBuildNumber();
    if (build >= firstDocumentedBuild)
        return {};

    if (build >= firstAttemptBuild)
        return "Build " + juce::String (build)
             + ": app capture is experimental; Microsoft documents build "
             + juce::String (firstDocumentedBuild) + "+.";

    return getUnsupportedMessage();
}

bool ProcessLoopback::isApiUnavailableError (HRESULT result) noexcept
{
    return result == E_NOTIMPL
        || result == E_NOINTERFACE
        || result == REGDB_E_CLASSNOTREG
        || result == HRESULT_FROM_WIN32 (ERROR_NOT_SUPPORTED)
        || result == HRESULT_FROM_WIN32 (ERROR_CALL_NOT_IMPLEMENTED)
        || result == HRESULT_FROM_WIN32 (ERROR_PROC_NOT_FOUND)
        || result == HRESULT_FROM_WIN32 (ERROR_MOD_NOT_FOUND);
}

bool ProcessLoopback::isProcessAlive (DWORD processId) noexcept
{
    if (processId == 0)
        return false;

    const auto handle = OpenProcess (SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
                                     FALSE, processId);
    if (handle == nullptr)
    {
        // Access denied is not proof that the process exited.
        return GetLastError() == ERROR_ACCESS_DENIED;
    }

    const auto state = WaitForSingleObject (handle, 0);
    CloseHandle (handle);
    return state == WAIT_TIMEOUT;
}

HRESULT ProcessLoopback::activateProcessClient (DWORD processId,
                                                HANDLE stopEvent,
                                                ComPtr<IAudioClient>& client,
                                                juce::String& errorMessage)
{
    if (! isSupported())
    {
        errorMessage = getUnsupportedMessage();
        return E_NOTIMPL;
    }

    if (processId == 0)
    {
        errorMessage = "No application process was selected";
        return E_INVALIDARG;
    }

    AUDIOCLIENT_ACTIVATION_PARAMS activation {};
    activation.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    activation.ProcessLoopbackParams.TargetProcessId = processId;
    activation.ProcessLoopbackParams.ProcessLoopbackMode =
        PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;

    PROPVARIANT activationParams {};
    activationParams.vt = VT_BLOB;
    activationParams.blob.cbSize = sizeof (activation);
    activationParams.blob.pBlobData = reinterpret_cast<BYTE*> (&activation);

    auto handler = Make<ActivationCompletionHandler>();
    if (handler == nullptr || handler->eventHandle() == nullptr)
    {
        errorMessage = "Unable to allocate the process loopback activation handler";
        return E_OUTOFMEMORY;
    }

    ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
    auto result = ActivateAudioInterfaceAsync (VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK,
                                               __uuidof (IAudioClient),
                                               &activationParams,
                                               handler.Get(),
                                               operation.GetAddressOf());

    if (FAILED (result))
    {
        errorMessage = "Unable to activate application loopback capture: " + describeHresult (result);
        return result;
    }

    HANDLE waitHandles[2] { handler->eventHandle(), stopEvent };
    const auto waitResult = WaitForMultipleObjects (stopEvent != nullptr ? 2u : 1u,
                                                    waitHandles,
                                                    FALSE,
                                                    15000);

    if (waitResult == WAIT_OBJECT_0 + 1)
    {
        errorMessage = "Application capture was cancelled";
        return E_ABORT;
    }

    if (waitResult == WAIT_TIMEOUT)
    {
        errorMessage = "Windows did not finish activating application capture within 15 seconds";
        return HRESULT_FROM_WIN32 (ERROR_TIMEOUT);
    }

    if (waitResult != WAIT_OBJECT_0)
    {
        errorMessage = "Waiting for application capture activation failed";
        return HRESULT_FROM_WIN32 (GetLastError());
    }

    if (FAILED (handler->activationHresult) || handler->audioClient == nullptr)
    {
        result = FAILED (handler->activationHresult) ? handler->activationHresult : E_FAIL;
        errorMessage = "Windows rejected application capture for this process: "
                     + describeHresult (result);
        return result;
    }

    client = handler->audioClient;
    return S_OK;
}

HRESULT ProcessLoopback::open (const CaptureOpenRequest& request,
                               HANDLE stopEvent,
                               juce::String& errorMessage)
{
    closeClient();

    targetProcessId = request.processId;

    // The virtual process-loopback device has no mix format (GetMixFormat is
    // not implemented), so the format must be given explicitly. Build-dependent
    // behaviour: some builds reject float or AUTOCONVERTPCM, so try several
    // combinations, each on a freshly activated client.
    enum class Attempt { FloatAutoConvert, Pcm16Native, FloatNative };
    constexpr Attempt attempts[] { Attempt::FloatAutoConvert, Attempt::Pcm16Native, Attempt::FloatNative };

    HRESULT lastResult = E_FAIL;
    juce::String lastError;

    for (const auto attempt : attempts)
    {
        ComPtr<IAudioClient> client;
        juce::String activationError;
        auto result = activateProcessClient (request.processId, stopEvent, client, activationError);

        if (FAILED (result))
        {
            // Activation itself failed (API missing, target gone, cancelled,
            // timeout): another format will not help.
            errorMessage = activationError;
            if (isApiUnavailableError (result) && ! isDocumentedSupported())
                errorMessage = "Application capture is not available on Windows build "
                             + juce::String (getWindowsBuildNumber()) + " ("
                             + describeHresult (result) + "). System Audio still works.";
            return result;
        }

        juce::String initError;
        if (attempt == Attempt::FloatAutoConvert)
        {
            WAVEFORMATEXTENSIBLE preferred {};
            makeFloatStereoFormat (request.requestedSampleRate, preferred);
            result = initialiseAudioClient (client, reinterpret_cast<const WAVEFORMATEX*> (&preferred),
                                            processLoopbackFlags, initError);
        }
        else if (attempt == Attempt::Pcm16Native)
        {
            // Format used by Microsoft's ApplicationLoopback sample.
            WAVEFORMATEX fallback {};
            makePcm16StereoFormat (48000, fallback);
            result = initialiseAudioClient (client, &fallback, nativeProcessLoopbackFlags, initError);
        }
        else
        {
            WAVEFORMATEXTENSIBLE floatFormat {};
            makeFloatStereoFormat (48000, floatFormat);
            result = initialiseAudioClient (client, reinterpret_cast<const WAVEFORMATEX*> (&floatFormat),
                                            nativeProcessLoopbackFlags, initError);
        }

        if (SUCCEEDED (result))
        {
            return S_OK;
        }

        lastResult = result;
        lastError = initError;
        closeClient();
    }

    errorMessage = "Windows rejected every audio format for application capture: " + lastError;
    return lastResult;
}

bool ProcessLoopback::isSourceAlive() const noexcept
{
    return targetProcessId != 0 && isProcessAlive (targetProcessId);
}
} // namespace nbridge
