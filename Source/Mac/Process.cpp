#include "MediaTools/FfmpegProcess.h"
#include <chrono>
#include <cerrno>
#include <signal.h>
#include <string>
#include <crt_externs.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace nbridge
{
juce::File FfmpegProcess::locate() { return locateTool ("ffmpeg"); }

juce::File FfmpegProcess::locateTool (const juce::String& name)
{
    const auto tool = name.endsWith (".exe") ? name.dropLastCharacters (4) : name;
    Dl_info image {};
    static const char anchor = 0;
    if (! dladdr (&anchor, &image) || ! image.dli_fname) return {};
    auto dir = juce::File (image.dli_fname).getParentDirectory();
    for (auto root : { dir.getSiblingFile ("Helpers"), dir })
    {
        auto file = root.getChildFile (tool);
        if (file.existsAsFile() && access (file.getFullPathName().toRawUTF8(), X_OK) == 0) return file;
    }
    return {};
}

ProcessResult FfmpegProcess::run (const juce::File& executable, const juce::StringArray& arguments,
                                  const std::function<void (const juce::String&)>& onLine,
                                  const std::atomic<bool>& cancel, int timeoutMs)
{
    ProcessResult result;
    result.exitCode = 1;
    if (cancel.load() || ! executable.existsAsFile()) return result;
    auto path = executable.getFullPathName();
    std::vector<char*> argv { const_cast<char*> (path.toRawUTF8()) };
    for (const auto& a : arguments) argv.push_back (const_cast<char*> (a.toRawUTF8()));
    argv.push_back (nullptr);
    // Keep host descriptors private and give the child its own process group.
    int fd[2];
    if (pipe (fd)) return result;
    juce::ScopeGuard closeRead { [&] { close (fd[0]); } };
    juce::ScopeGuard closeWrite { [&] { if (fd[1] >= 0) close (fd[1]); } };
    if (fd[0] <= STDERR_FILENO || fcntl (fd[0], F_SETFL, O_NONBLOCK) < 0) return result;
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init (&actions)) return result;
    juce::ScopeGuard releaseActions { [&] { posix_spawn_file_actions_destroy (&actions); } };
    posix_spawnattr_t attr;
    if (posix_spawnattr_init (&attr)) return result;
    juce::ScopeGuard releaseAttr { [&] { posix_spawnattr_destroy (&attr); } };
    if (posix_spawnattr_setflags (&attr, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_CLOEXEC_DEFAULT)
        || posix_spawnattr_setpgroup (&attr, 0)
        || posix_spawn_file_actions_addopen (&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0)
        || posix_spawn_file_actions_adddup2 (&actions, fd[1], STDOUT_FILENO)
        || posix_spawn_file_actions_adddup2 (&actions, fd[1], STDERR_FILENO)) return result;

    pid_t pid = 0;
    if (posix_spawn (&pid, argv.front(), &actions, &attr, argv.data(), *_NSGetEnviron())) return result;
    result.started = true;
    close (fd[1]);
    fd[1] = -1;
    const auto start = std::chrono::steady_clock::now();
    std::string line;
    auto flush = [&] {
        if (onLine && ! line.empty()) onLine (juce::String::fromUTF8 (line.data(), static_cast<int> (line.size())));
        line.clear();
    };
    bool done = false;
    while (true)
    {
        char bytes[8192];
        ssize_t n = 0;
        for (int pass = 0; pass < 32 && (n = read (fd[0], bytes, sizeof bytes)) > 0; ++pass)
            for (ssize_t i = 0; i < n; ++i)
                if (bytes[i] == '\r' || bytes[i] == '\n') flush();
                else if (line.size() < 1024 * 1024) line += bytes[i];
        if (done) break;
        int status = 0;
        auto waited = waitpid (pid, &status, WNOHANG);
        if (waited == pid)
        {
            if (WIFEXITED (status)) result.exitCode = static_cast<unsigned long> (WEXITSTATUS (status));
            done = true;
            continue;
        }
        if (waited < 0 && errno != EINTR) break;
        result.cancelled = cancel.load();
        result.timedOut = timeoutMs > 0 && std::chrono::steady_clock::now() - start >= std::chrono::milliseconds (timeoutMs);
        if (result.cancelled || result.timedOut)
        {
            kill (-pid, SIGKILL);
            while (waitpid (pid, &status, 0) < 0 && errno == EINTR) {}
            break;
        }
        pollfd event { fd[0], POLLIN, 0 };
        if (n == 0) juce::Thread::sleep (20);
        else poll (&event, 1, 25);
    }
    flush();
    return result;
}
} // namespace nbridge
