#pragma once

#include "WasapiCaptureBase.h"

namespace nbridge
{
class ProcessLoopback final : public WasapiCaptureBase
{
public:
    ~ProcessLoopback() override;

    HRESULT open (const CaptureOpenRequest& request,
                  HANDLE stopEvent,
                  juce::String& errorMessage) override;

    bool isSourceAlive() const noexcept override;

    // First Windows 10 build (2004) that ships the VAD\\Process_Loopback virtual
    // device. Microsoft only documents build 20348+, so builds in
    // [19041, 20348) are "attempted": capture is tried and failures are
    // reported as "unavailable" instead of crashing or retrying forever.
    static constexpr int firstAttemptBuild = 19041;
    static constexpr int firstDocumentedBuild = 20348;

    static bool isSupported() noexcept;            // build >= 19041 (capture may be attempted)
    static bool isDocumentedSupported() noexcept;  // build >= 20348 (Microsoft-documented)
    static int getWindowsBuildNumber() noexcept;
    static juce::String getSupportMessage();       // empty when no caveat applies
    static juce::String getUnsupportedMessage();   // for builds below 19041
    static bool isApiUnavailableError (HRESULT result) noexcept;
    static bool isProcessAlive (DWORD processId) noexcept;

private:
    HRESULT activateProcessClient (DWORD processId, HANDLE stopEvent,
                                   Microsoft::WRL::ComPtr<IAudioClient>& client,
                                   juce::String& errorMessage);

    DWORD targetProcessId = 0;
};
} // namespace nbridge
