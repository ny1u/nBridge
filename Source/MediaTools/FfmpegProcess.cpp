#include "FfmpegProcess.h"

#include "Windows/WinHeaders.h"

#include <string>
#include <vector>

namespace nbridge
{
namespace
{
class ScopedHandle
{
public:
    explicit ScopedHandle (HANDLE h = nullptr) noexcept : handle (h) {}
    ~ScopedHandle() { reset(); }
    ScopedHandle (const ScopedHandle&) = delete;
    ScopedHandle& operator= (const ScopedHandle&) = delete;

    void reset (HANDLE h = nullptr) noexcept
    {
        if (handle != nullptr && handle != INVALID_HANDLE_VALUE)
            CloseHandle (handle);
        handle = h;
    }

    HANDLE get() const noexcept { return handle; }
    bool valid() const noexcept { return handle != nullptr && handle != INVALID_HANDLE_VALUE; }

private:
    HANDLE handle;
};

std::wstring quoteArgument (const juce::String& argument)
{
    const std::wstring raw (argument.toWideCharPointer());
    if (! raw.empty() && raw.find_first_of (L" \t\"") == std::wstring::npos)
        return raw;

    std::wstring quoted = L"\"";
    for (const auto c : raw)
    {
        if (c == L'"')
            quoted += L'\\';
        quoted += c;
    }

    // A trailing backslash would escape the closing quote.
    if (! quoted.empty() && quoted.back() == L'\\')
        quoted += L'\\';

    quoted += L'"';
    return quoted;
}
juce::File currentModuleFile()
{
    // Inside a VST3 host `currentExecutableFile` is the host's .exe, so ask
    // Windows for the module that contains this code instead.
    HMODULE module = nullptr;
    if (GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
                                | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR> (&currentModuleFile), &module))
    {
        std::vector<wchar_t> path (32768);
        const auto capacity = static_cast<DWORD> (path.size());
        const auto length = GetModuleFileNameW (module, path.data(), capacity);
        if (length > 0 && length < capacity)
            return juce::File (juce::String (path.data(), static_cast<int> (length)));
    }

    return juce::File::getSpecialLocation (juce::File::currentExecutableFile);
}
} // namespace

juce::File FfmpegProcess::locate()
{
    return locateTool ("ffmpeg.exe");
}

juce::File FfmpegProcess::locateTool (const juce::String& executableName)
{
    std::vector<juce::File> candidates;

    const auto binary = currentModuleFile();
    const auto binaryDir = binary.getParentDirectory();
    candidates.push_back (binaryDir.getChildFile (executableName));
    candidates.push_back (binaryDir.getChildFile (executableName.upToLastOccurrenceOf (".", false, false))
                                        .getChildFile (executableName));
    candidates.push_back (binaryDir.getParentDirectory().getChildFile ("Resources").getChildFile (executableName));
    candidates.push_back (juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                              .getChildFile ("..").getChildFile ("Local").getChildFile ("nBridge")
                              .getChildFile (executableName));

    for (const auto& candidate : candidates)
        if (candidate.existsAsFile())
            return candidate;

    const auto path = juce::SystemStats::getEnvironmentVariable ("PATH", {});
    for (const auto& folder : juce::StringArray::fromTokens (path, ";", "\""))
    {
        if (folder.trim().isEmpty())
            continue;

        const auto exe = juce::File (folder.trim()).getChildFile (executableName);
        if (exe.existsAsFile())
            return exe;
    }

    return {};
}

ProcessResult FfmpegProcess::run (const juce::File& executable,
                                  const juce::StringArray& arguments,
                                  const std::function<void (const juce::String&)>& onLine,
                                  const std::atomic<bool>& cancel,
                                  int timeoutMs)
{
    ProcessResult result;

    SECURITY_ATTRIBUTES inheritable {};
    inheritable.nLength = sizeof (inheritable);
    inheritable.bInheritHandle = TRUE;

    HANDLE readEnd = nullptr;
    HANDLE writeEnd = nullptr;
    if (! CreatePipe (&readEnd, &writeEnd, &inheritable, 0))
        return result;

    ScopedHandle readPipe (readEnd);
    ScopedHandle writePipe (writeEnd);
    SetHandleInformation (readPipe.get(), HANDLE_FLAG_INHERIT, 0);

    ScopedHandle nullInput (CreateFileW (L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                         &inheritable, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));

    std::wstring commandLine = quoteArgument (executable.getFullPathName());
    for (const auto& argument : arguments)
        commandLine += L" " + quoteArgument (argument);

    std::vector<wchar_t> mutableCommand (commandLine.begin(), commandLine.end());
    mutableCommand.push_back (L'\0');

    STARTUPINFOW startup {};
    startup.cb = sizeof (startup);
    startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    startup.hStdInput = nullInput.valid() ? nullInput.get() : GetStdHandle (STD_INPUT_HANDLE);
    startup.hStdOutput = writePipe.get();
    startup.hStdError = writePipe.get();

    PROCESS_INFORMATION info {};
    const auto created = CreateProcessW (executable.getFullPathName().toWideCharPointer(),
                                         mutableCommand.data(), nullptr, nullptr, TRUE,
                                         CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS | CREATE_SUSPENDED,
                                         nullptr, nullptr, &startup, &info);
    if (! created)
        return result;

    ScopedHandle process (info.hProcess);
    ScopedHandle thread (info.hThread);

    // Kill the whole process tree if the plugin is unloaded mid-conversion.
    ScopedHandle job (CreateJobObjectW (nullptr, nullptr));
    if (job.valid())
    {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject (job.get(), JobObjectExtendedLimitInformation, &limits, sizeof (limits));
        AssignProcessToJobObject (job.get(), process.get());
    }

    ResumeThread (thread.get());
    result.started = true;

    // The child owns its copy of the write end now.
    writePipe.reset();
    nullInput.reset();

    std::string pending;
    char buffer[4096];
    const auto startedAt = GetTickCount64();

    const auto flushLines = [&] (bool final)
    {
        for (;;)
        {
            const auto newline = pending.find ('\n');
            if (newline == std::string::npos)
                break;

            auto line = pending.substr (0, newline);
            pending.erase (0, newline + 1);
            if (! line.empty() && line.back() == '\r')
                line.pop_back();
            if (onLine != nullptr && ! line.empty())
                onLine (juce::String::fromUTF8 (line.c_str(), static_cast<int> (line.size())));
        }

        if (final && ! pending.empty())
        {
            if (onLine != nullptr)
                onLine (juce::String::fromUTF8 (pending.c_str(), static_cast<int> (pending.size())));
            pending.clear();
        }
    };

    const auto readAvailable = [&]
    {
        for (;;)
        {
            DWORD available = 0;
            if (! PeekNamedPipe (readPipe.get(), nullptr, 0, nullptr, &available, nullptr) || available == 0)
                return;

            DWORD got = 0;
            if (! ReadFile (readPipe.get(), buffer, static_cast<DWORD> (sizeof (buffer)), &got, nullptr) || got == 0)
                return;

            pending.append (buffer, buffer + got);
            flushLines (false);
        }
    };

    for (;;)
    {
        readAvailable();

        if (cancel.load (std::memory_order_acquire))
        {
            TerminateProcess (process.get(), 1);
            WaitForSingleObject (process.get(), 2000);
            result.cancelled = true;
            break;
        }

        if (timeoutMs > 0
            && GetTickCount64() - startedAt >= static_cast<ULONGLONG> (timeoutMs))
        {
            TerminateProcess (process.get(), 2);
            WaitForSingleObject (process.get(), 2000);
            result.timedOut = true;
            break;
        }

        if (WaitForSingleObject (process.get(), 40) == WAIT_OBJECT_0)
        {
            readAvailable();
            break;
        }
    }

    flushLines (true);

    DWORD exitCode = 0;
    GetExitCodeProcess (process.get(), &exitCode);
    result.exitCode = exitCode;
    return result;
}
} // namespace nbridge
