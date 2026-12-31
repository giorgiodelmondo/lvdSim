// SPDX-License-Identifier: GPL-3.0-or-later
#include "process.hpp"

#include <cstdlib>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <fcntl.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif
#ifdef __APPLE__
#include <climits>
#include <mach-o/dyld.h>
#include <sys/event.h>
#endif
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace lvd::tools {

#ifdef _WIN32

namespace {

// Ctrl-C and Ctrl-Break go to every process of the console. While runProcess waits, the child decides what
// they mean (nvc ends a run of its shell, see docs/protocol.md "Interrupting a run"); this process must not
// end and leave it running. A handler, not SetConsoleCtrlHandler(nullptr, TRUE), which children would
// inherit.
BOOL WINAPI ignoreConsoleBreak(DWORD type) {
    return type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT;
}

struct ConsoleBreakGuard {
    ConsoleBreakGuard() { SetConsoleCtrlHandler(ignoreConsoleBreak, TRUE); }
    ~ConsoleBreakGuard() { SetConsoleCtrlHandler(ignoreConsoleBreak, FALSE); }
    ConsoleBreakGuard(const ConsoleBreakGuard&) = delete;
    ConsoleBreakGuard& operator=(const ConsoleBreakGuard&) = delete;
};

std::wstring widen(const std::string& s) {
    if (s.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string narrow(const std::wstring& w) {
    if (w.empty())
        return {};
    const int len =
        WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

// Quoting rules of CommandLineToArgvW / the MSVC runtime.
std::wstring quoteArg(const std::wstring& a) {
    if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos)
        return a;
    std::wstring r = L"\"";
    for (std::size_t i = 0;; ++i) {
        std::size_t backslashes = 0;
        while (i < a.size() && a[i] == L'\\') {
            ++i;
            ++backslashes;
        }
        if (i == a.size()) {
            r.append(backslashes * 2, L'\\');
            break;
        }
        if (a[i] == L'"') {
            r.append(backslashes * 2 + 1, L'\\');
            r += L'"';
        } else {
            r.append(backslashes, L'\\');
            r += a[i];
        }
    }
    r += L'"';
    return r;
}

std::wstring getEnv(const wchar_t* name, bool* present) {
    const DWORD n = GetEnvironmentVariableW(name, nullptr, 0);
    if (n == 0) {
        *present = false;
        return {};
    }
    std::wstring v(n, L'\0');
    const DWORD got = GetEnvironmentVariableW(name, v.data(), n);
    v.resize(got);
    *present = true;
    return v;
}

// Sets variables for the lifetime of the object and restores the previous values afterwards.
class EnvGuard {
public:
    void set(const std::wstring& name, const std::wstring& value) {
        Saved s;
        s.name = name;
        s.old = getEnv(name.c_str(), &s.had);
        saved_.push_back(s);
        SetEnvironmentVariableW(name.c_str(), value.c_str());
    }
    ~EnvGuard() {
        for (auto it = saved_.rbegin(); it != saved_.rend(); ++it)
            SetEnvironmentVariableW(it->name.c_str(), it->had ? it->old.c_str() : nullptr);
    }

private:
    struct Saved {
        std::wstring name, old;
        bool had = false;
    };
    std::vector<Saved> saved_;
};

// A job object that ends its processes when the last handle to it is closed, so also when this process ends
// in whatever way. nullptr when there is none to be had.
HANDLE newJob() {
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job == nullptr)
        return nullptr;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
    info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof info);
    return job;
}

HANDLE putIntoNewJob(HANDLE process) {
    HANDLE job = newJob();
    if (job != nullptr && !AssignProcessToJobObject(job, process)) {
        CloseHandle(job);
        job = nullptr;
    }
    return job;
}

// Closes the handle and lets the processes live that still run.
void releaseJob(HANDLE job) {
    if (job == nullptr)
        return;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof info);
    CloseHandle(job);
}

} // namespace

ProcessResult runProcess(const std::vector<std::string>& argv, const ProcessOptions& options) {
    ProcessResult result;
    if (argv.empty()) {
        result.error = "empty command";
        return result;
    }

    EnvGuard guard;
    for (const auto& [k, v] : options.env)
        guard.set(widen(k), widen(v));
    if (!options.pathPrepend.empty()) {
        bool had = false;
        const std::wstring old = getEnv(L"PATH", &had);
        std::wstring path;
        for (const std::string& d : options.pathPrepend)
            path += widen(d) + L";";
        guard.set(L"PATH", path + old);
    }

    std::wstring cmd;
    for (std::size_t i = 0; i < argv.size(); ++i) {
        if (i != 0)
            cmd += L' ';
        cmd += quoteArg(widen(argv[i]));
    }

    HANDLE readEnd = nullptr, writeEnd = nullptr;
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);

    if (options.capture || options.onOutput) {
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        if (!CreatePipe(&readEnd, &writeEnd, &sa, 0)) {
            result.error = "CreatePipe failed";
            return result;
        }
        SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
        si.hStdOutput = writeEnd;
        si.hStdError = writeEnd;
    }

    PROCESS_INFORMATION pi{};
    const std::wstring cwd = widen(options.workingDir);
    const ConsoleBreakGuard ignoreBreaks;
    const BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                   options.endWithParent ? CREATE_SUSPENDED : 0, nullptr,
                                   cwd.empty() ? nullptr : cwd.c_str(), &si, &pi);
    if (writeEnd != nullptr)
        CloseHandle(writeEnd);
    if (!ok) {
        if (readEnd != nullptr)
            CloseHandle(readEnd);
        result.error = "cannot start '" + argv[0] + "' (error " + std::to_string(GetLastError()) + ")";
        return result;
    }
    result.started = true;
    HANDLE job = nullptr;
    if (options.endWithParent) {
        job = putIntoNewJob(pi.hProcess);
        ResumeThread(pi.hThread);
    }

    if (readEnd != nullptr) {
        char buf[4096];
        DWORD n = 0;
        while (ReadFile(readEnd, buf, sizeof buf, &n, nullptr) && n > 0) {
            if (options.onOutput)
                options.onOutput(std::string(buf, n));
            else
                result.output.append(buf, n);
        }
        CloseHandle(readEnd);
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    result.exitCode = static_cast<int>(code);
    releaseJob(job); // what a script has left running on purpose goes on
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return result;
}

ChildProcess::~ChildProcess() {
    if (started_ && !ended_)
        kill();
    if (process_ != nullptr)
        CloseHandle(static_cast<HANDLE>(process_));
    if (job_ != nullptr)
        CloseHandle(static_cast<HANDLE>(job_));
}

bool ChildProcess::start(const std::vector<std::string>& argv, const ProcessOptions& options,
                         const std::string& outputFile, std::string* error) {
    if (argv.empty() || started_) {
        *error = argv.empty() ? "empty command" : "already started";
        return false;
    }
    EnvGuard guard;
    for (const auto& [k, v] : options.env)
        guard.set(widen(k), widen(v));
    if (!options.pathPrepend.empty()) {
        bool had = false;
        const std::wstring old = getEnv(L"PATH", &had);
        std::wstring path;
        for (const std::string& d : options.pathPrepend)
            path += widen(d) + L";";
        guard.set(L"PATH", path + old);
    }
    std::wstring cmd;
    for (std::size_t i = 0; i < argv.size(); ++i) {
        if (i != 0)
            cmd += L' ';
        cmd += quoteArg(widen(argv[i]));
    }

    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE out = CreateFileW(widen(outputFile).c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) {
        *error = "cannot write '" + outputFile + "'";
        return false;
    }
    HANDLE in =
        CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);

    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = in;
    si.hStdOutput = out;
    si.hStdError = out;
    PROCESS_INFORMATION pi{};
    const std::wstring cwd = widen(options.workingDir);
    const BOOL ok =
        CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED | CREATE_NO_WINDOW,
                       nullptr, cwd.empty() ? nullptr : cwd.c_str(), &si, &pi);
    CloseHandle(out);
    if (in != INVALID_HANDLE_VALUE)
        CloseHandle(in);
    if (!ok) {
        *error = "cannot start '" + argv[0] + "' (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    // A job object, so that kill() also ends what the child started.
    HANDLE job = putIntoNewJob(pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    process_ = pi.hProcess;
    job_ = job;
    started_ = true;
    return true;
}

bool ChildProcess::poll() {
    if (!started_ || ended_)
        return true;
    if (WaitForSingleObject(static_cast<HANDLE>(process_), 0) != WAIT_OBJECT_0)
        return false;
    DWORD code = 0;
    GetExitCodeProcess(static_cast<HANDLE>(process_), &code);
    exitCode_ = static_cast<int>(code);
    ended_ = true;
    return true;
}

void ChildProcess::kill() {
    if (!started_ || ended_)
        return;
    if (job_ != nullptr)
        TerminateJobObject(static_cast<HANDLE>(job_), 1);
    else
        TerminateProcess(static_cast<HANDLE>(process_), 1);
    WaitForSingleObject(static_cast<HANDLE>(process_), 5000);
    exitCode_ = -1;
    ended_ = true;
}

void endWithParentProcess() {}

std::string executablePath() {
    wchar_t buf[MAX_PATH * 4];
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(sizeof buf / sizeof buf[0]));
    if (n == 0)
        return {};
    return narrow(std::wstring(buf, n));
}

std::vector<std::string> programArguments(int argc, char** argv) {
    // From main's own arguments and not from GetCommandLineW: the C runtime has expanded *.vhd in them.
    std::vector<std::string> out;
    for (int i = 1; i < argc; ++i) {
        const int n = MultiByteToWideChar(CP_ACP, 0, argv[i], -1, nullptr, 0);
        std::wstring w(static_cast<std::size_t>(n), L'\0');
        MultiByteToWideChar(CP_ACP, 0, argv[i], -1, w.data(), n);
        w.resize(w.empty() ? 0 : w.size() - 1); // the terminating zero
        out.push_back(narrow(w));
    }
    return out;
}

std::string environmentValue(const char* name) {
    bool present = false;
    std::wstring v = getEnv(widen(name).c_str(), &present);
    return present ? narrow(v) : std::string();
}

#else // POSIX

std::vector<std::string> programArguments(int argc, char** argv) {
    return {argv + 1, argv + argc};
}

std::string environmentValue(const char* name) {
    const char* v = getenv(name);
    return v != nullptr ? v : "";
}

namespace {

#ifdef __APPLE__
// Runs in a process of its own: ends `child` when `parent` ends. Only calls that are allowed after fork.
[[noreturn]] void watchParent(pid_t parent, pid_t child) {
    setsid(); // a Ctrl-C at the terminal is not for this process
    for (int fd = 0; fd < 1024; ++fd)
        close(fd); // a reader of the child's output waits until every copy of the pipe is closed
    const int queue = kqueue();
    struct kevent wanted[2];
    EV_SET(&wanted[0], child, EVFILT_PROC, EV_ADD, NOTE_EXIT, 0, nullptr);
    EV_SET(&wanted[1], parent, EVFILT_PROC, EV_ADD, NOTE_EXIT, 0, nullptr);
    if (kevent(queue, &wanted[0], 1, nullptr, 0, nullptr) != 0)
        _exit(0); // the child has ended already
    if (kevent(queue, &wanted[1], 1, nullptr, 0, nullptr) == 0) {
        struct kevent event;
        int n;
        do
            n = kevent(queue, nullptr, 0, &event, 1, nullptr);
        while (n < 0 && errno == EINTR);
        if (n != 1 || event.ident == static_cast<uintptr_t>(child))
            _exit(0);
    }
    kill(child, SIGKILL);
    _exit(0);
}
#endif

// Called in a new process: it is ended when `parent` ends, also when that is killed.
void dieWithParent([[maybe_unused]] pid_t parent) {
#ifdef __linux__
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    if (getppid() != parent) // it has ended already
        _exit(1);
#elif defined(__APPLE__)
    const pid_t child = getpid();
    const pid_t between = fork(); // so that the watcher is not a child of the program that runs here
    if (between == 0) {
        if (fork() == 0)
            watchParent(parent, child);
        _exit(0);
    }
    if (between > 0)
        waitpid(between, nullptr, 0);
#endif
}

// As system(): the parent ignores SIGINT while it waits, the child (which keeps the default) decides what it
// means (nvc ends a run of its shell); this process must not end and leave it running.
struct SigintGuard {
    struct sigaction old {};
    SigintGuard() {
        struct sigaction ign {};
        ign.sa_handler = SIG_IGN;
        sigemptyset(&ign.sa_mask);
        sigaction(SIGINT, &ign, &old);
    }
    ~SigintGuard() { sigaction(SIGINT, &old, nullptr); }
    SigintGuard(const SigintGuard&) = delete;
    SigintGuard& operator=(const SigintGuard&) = delete;
};

} // namespace

ProcessResult runProcess(const std::vector<std::string>& argv, const ProcessOptions& options) {
    ProcessResult result;
    if (argv.empty()) {
        result.error = "empty command";
        return result;
    }

    int fds[2] = {-1, -1};
    const bool piped = options.capture || options.onOutput;
    if (piped && pipe(fds) != 0) {
        result.error = "pipe failed";
        return result;
    }

    int errPipe[2];
    if (pipe(errPipe) != 0) {
        result.error = "pipe failed";
        return result;
    }
    fcntl(errPipe[1], F_SETFD, FD_CLOEXEC);

    const pid_t self = getpid();
    const pid_t pid = fork();
    if (pid < 0) {
        result.error = "fork failed";
        return result;
    }
    if (pid == 0) {
        if (options.endWithParent)
            dieWithParent(self);
        if (piped) {
            dup2(fds[1], STDOUT_FILENO);
            dup2(fds[1], STDERR_FILENO);
            close(fds[0]);
            close(fds[1]);
        }
        if (!options.workingDir.empty() && chdir(options.workingDir.c_str()) != 0)
            _exit(126);
        for (const auto& [k, v] : options.env)
            setenv(k.c_str(), v.c_str(), 1);
        if (!options.pathPrepend.empty()) {
            std::string path;
            for (const std::string& d : options.pathPrepend)
                path += d + ":";
            if (const char* old = getenv("PATH"))
                path += old;
            setenv("PATH", path.c_str(), 1);
        }
        std::vector<char*> args;
        for (const std::string& a : argv)
            args.push_back(const_cast<char*>(a.c_str()));
        args.push_back(nullptr);
        execvp(args[0], args.data());
        const char c = 1;
        (void)!write(errPipe[1], &c, 1); // tell the parent that exec failed
        _exit(127);
    }

    const SigintGuard ignoreSigint; // set after fork: the child keeps its own disposition
    close(errPipe[1]);
    if (piped) {
        close(fds[1]);
        char buf[4096];
        ssize_t n;
        while ((n = read(fds[0], buf, sizeof buf)) > 0) {
            if (options.onOutput)
                options.onOutput(std::string(buf, static_cast<std::size_t>(n)));
            else
                result.output.append(buf, static_cast<std::size_t>(n));
        }
        close(fds[0]);
    }
    char flag;
    const bool execFailed = read(errPipe[0], &flag, 1) == 1;
    close(errPipe[0]);

    int status = 0;
    waitpid(pid, &status, 0);
    if (execFailed) {
        result.error = "cannot start '" + argv[0] + "'";
        return result;
    }
    result.started = true;
    result.exitCode =
        WIFEXITED(status) ? WEXITSTATUS(status) : 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
    return result;
}

ChildProcess::~ChildProcess() {
    if (started_ && !ended_)
        kill();
}

bool ChildProcess::start(const std::vector<std::string>& argv, const ProcessOptions& options,
                         const std::string& outputFile, std::string* error) {
    if (argv.empty() || started_) {
        *error = argv.empty() ? "empty command" : "already started";
        return false;
    }
    const int out = open(outputFile.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (out < 0) {
        *error = "cannot write '" + outputFile + "'";
        return false;
    }
    int errPipe[2];
    if (pipe(errPipe) != 0) {
        close(out);
        *error = "pipe failed";
        return false;
    }
    fcntl(errPipe[0], F_SETFD, FD_CLOEXEC);
    fcntl(errPipe[1], F_SETFD, FD_CLOEXEC);
    const pid_t self = getpid();
    const pid_t pid = fork();
    if (pid < 0) {
        close(out);
        close(errPipe[0]);
        close(errPipe[1]);
        *error = "fork failed";
        return false;
    }
    if (pid == 0) {
        dieWithParent(self);
        setpgid(0, 0); // own process group: kill() ends the child's children too
        const int in = open("/dev/null", O_RDONLY);
        if (in >= 0)
            dup2(in, STDIN_FILENO);
        dup2(out, STDOUT_FILENO);
        dup2(out, STDERR_FILENO);
        if (!options.workingDir.empty() && chdir(options.workingDir.c_str()) != 0)
            _exit(126);
        for (const auto& [k, v] : options.env)
            setenv(k.c_str(), v.c_str(), 1);
        if (!options.pathPrepend.empty()) {
            std::string path;
            for (const std::string& d : options.pathPrepend)
                path += d + ":";
            if (const char* old = getenv("PATH"))
                path += old;
            setenv("PATH", path.c_str(), 1);
        }
        std::vector<char*> args;
        for (const std::string& a : argv)
            args.push_back(const_cast<char*>(a.c_str()));
        args.push_back(nullptr);
        execvp(args[0], args.data());
        const char c = 1;
        (void)!write(errPipe[1], &c, 1);
        _exit(127);
    }
    setpgid(pid, pid);
    close(out);
    close(errPipe[1]);
    char flag;
    const bool execFailed = read(errPipe[0], &flag, 1) == 1;
    close(errPipe[0]);
    if (execFailed) {
        int status = 0;
        waitpid(pid, &status, 0);
        *error = "cannot start '" + argv[0] + "'";
        return false;
    }
    pid_ = pid;
    started_ = true;
    return true;
}

bool ChildProcess::poll() {
    if (!started_ || ended_)
        return true;
    int status = 0;
    const pid_t r = waitpid(pid_, &status, WNOHANG);
    if (r == 0)
        return false;
    exitCode_ = r == pid_ && WIFEXITED(status) ? WEXITSTATUS(status)
                                               : 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
    ended_ = true;
    return true;
}

void ChildProcess::kill() {
    if (!started_ || ended_)
        return;
    ::kill(-pid_, SIGKILL);
    ::kill(pid_, SIGKILL);
    int status = 0;
    waitpid(pid_, &status, 0);
    exitCode_ = -1;
    ended_ = true;
}

void endWithParentProcess() {
    const pid_t parent = getppid();
    if (parent != 1)
        dieWithParent(parent);
}

std::string executablePath() {
#ifdef __APPLE__
    char given[4096];
    std::uint32_t size = sizeof given;
    char real[PATH_MAX];
    if (_NSGetExecutablePath(given, &size) != 0 || realpath(given, real) == nullptr)
        return {};
    return real;
#else
    char buf[4096];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0)
        return {};
    return std::string(buf, static_cast<std::size_t>(n));
#endif
}

#endif

} // namespace lvd::tools
