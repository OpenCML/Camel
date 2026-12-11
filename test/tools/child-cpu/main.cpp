// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The CPU time (user + system) the kernel charged one command, and everything that command started,
// on the three platforms the test runner runs on, and the whole tree killed when the bound comes
// first.
//
//   camel-child-cpu --report <file> [--timeout-ms <n>] -- <command> [args...]
//   camel-child-cpu --self-check
//
// The runner judges a case's timeout margin on this figure and only on this figure (the rule is
// quoted where the reading is made: test/tools/run-tests.mjs#timeoutMarginVerdict). A margin is a
// statement about the work a case's process tree did, so the figure is that tree's CPU time. A
// platform that cannot report one leaves the margin unjudged rather than measured on the wall clock,
// which on a shared host is the neighbours' scheduling. This tool makes the reading a property of
// the test suite and not of the host:
//
//   * Windows -- a job object. `TotalUserTime` + `TotalKernelTime` of the job's basic accounting is
//     "all active processes associated with the job, as well as all terminated processes no longer
//     associated with the job", in 100-nanosecond ticks: a grandchild that has already exited is
//     still in the figure, and so is one that is still running. The job carries
//     `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`, so the tree dies with this process even when this
//     process is ended with `TerminateProcess` and runs no handler.
//   * Linux and macOS -- the delta of `getrusage(RUSAGE_CHILDREN)` around the one command this
//     process reaps; the kernel folds a reaped child's times into its parent's, recursively, so the
//     delta is the whole tree -- the same figure `cutime` + `cstime` of /proc/self/stat gives, taken
//     by a process whose only child is this command.
//
// The report is one JSON line in a file (`--report`), not a descriptor: a native process on Windows
// receives descriptors 0, 1 and 2 from the CRT and nothing else, so a fourth pipe is a channel only
// a node child can be given. The file is written beside its target and renamed onto it, so a reader
// never sees half a line. Its fields are `cpu_ms`, `exit_code`, `signal`, `error`, `reading`,
// `timed_out`, and `accounting`, which names the mechanism that produced the figure ("job" or
// "children") so a reading can be attributed without knowing the host.
//
// A figure that cannot be read is `cpu_ms: null` with the reason in `reading` -- the platform's own
// words where there are any (a Win32 error code and its meaning). The command is not run twice and
// no figure is invented: the runner treats no reading as no margin, never as a pass.
//
// The command's end is this process's end: the exit code is passed through, and on a platform with
// signals the command's signal is raised against this process after the report is written, so the
// test's record names the command's own end and not this tool's.
//
//   camel-child-cpu --self-check
//
// asks the question the runner asks once per run -- can this host report a child tree's CPU time at
// all -- and prints one JSON line on standard output: `readable`, `reason`, `accounting`,
// `platform`. Exit 0 where a figure can be read, 1 with the reason elsewhere. `test/tools/child-cpu.mjs`
// and `test/tools/have-child-cpu.mjs` both ask this same question of this same program, so the
// wrapper and the precondition cannot drift apart.

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <poll.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

/// The CPU time one command's process tree cost, or why it could not be read.
struct Reading {
    bool have  = false;
    double ms  = 0.0;
    std::string reason;
    const char *accounting = "";
};

/// How one run of the command ended.
struct Outcome {
    int exitCode      = 0;
    const char *signal = nullptr;
    bool timedOut     = false;
    std::string error;
    Reading cpu;
};

/** One JSON field, with the escaping JSON needs and nothing else does. */
std::string jsonString(const std::string &value) {
    std::string out = "\"";
    for (const char c : value) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char escaped[8];
                std::snprintf(escaped, sizeof escaped, "\\u%04x", static_cast<unsigned char>(c));
                out += escaped;
            } else {
                out += c;
            }
        }
    }
    out += '"';
    return out;
}

/** The report line, in the shape the wrapper wrote on the fourth pipe. */
std::string reportLine(const Outcome &outcome) {
    char number[64];
    std::string json = "{";
    if (outcome.cpu.have) {
        std::snprintf(number, sizeof number, "%.3f", outcome.cpu.ms);
        json += "\"cpu_ms\":";
        json += number;
    } else {
        json += "\"cpu_ms\":null";
    }
    std::snprintf(number, sizeof number, "%d", outcome.exitCode);
    json += ",\"exit_code\":";
    json += number;
    json += ",\"signal\":";
    json += outcome.signal == nullptr ? std::string("null") : jsonString(outcome.signal);
    json += ",\"error\":";
    json += outcome.error.empty() ? std::string("null") : jsonString(outcome.error);
    json += ",\"reading\":";
    json += outcome.cpu.have ? std::string("null") : jsonString(outcome.cpu.reason);
    json += ",\"timed_out\":";
    json += outcome.timedOut ? "true" : "false";
    json += ",\"accounting\":";
    json += jsonString(outcome.cpu.accounting);
    json += "}\n";
    return json;
}

/**
 * Writes the report beside its target and renames it onto it: a reader that opens the target sees a
 * whole line or no file, never half of one.
 */
bool writeReport(const std::string &path, const std::string &line, std::string &error) {
    const std::string temporary = path + ".tmp";
    std::FILE *file             = std::fopen(temporary.c_str(), "wb");
    if (file == nullptr) {
        error = "cannot open " + temporary + " (" + std::strerror(errno) + ")";
        return false;
    }
    const bool written = std::fwrite(line.data(), 1, line.size(), file) == line.size();
    const bool flushed = std::fclose(file) == 0;
    if (!written || !flushed) {
        error = "cannot write " + temporary;
        std::remove(temporary.c_str());
        return false;
    }
    if (std::rename(temporary.c_str(), path.c_str()) != 0) {
        error = "cannot rename " + temporary + " onto " + path + " (" + std::strerror(errno) + ")";
        std::remove(temporary.c_str());
        return false;
    }
    return true;
}

#ifdef _WIN32

/** One argument as UTF-16, which is what `CreateProcessW` reads: a command line is wide here. */
std::wstring toWide(const std::string &text) {
    if (text.empty()) return std::wstring();
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) return std::wstring();
    std::wstring wide(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    return wide;
}

/** The command line `CreateProcessW` reads, with the quoting its parser undoes. */
std::wstring commandLine(const std::vector<std::string> &arguments) {
    std::wstring line;
    for (const std::string &argument : arguments) {
        const std::wstring wide = toWide(argument);
        if (!line.empty()) line += L' ';
        const bool needsQuotes =
            wide.empty() || wide.find_first_of(L" \t\"") != std::wstring::npos;
        if (!needsQuotes) {
            line += wide;
            continue;
        }
        line += L'"';
        size_t backslashes = 0;
        for (const wchar_t c : wide) {
            if (c == L'\\') {
                ++backslashes;
                continue;
            }
            if (c == L'"') {
                line.append(backslashes * 2 + 1, L'\\');
                line += L'"';
            } else {
                line.append(backslashes, L'\\');
                line += c;
            }
            backslashes = 0;
        }
        // Backslashes before the closing quote would escape it; double them.
        line.append(backslashes * 2, L'\\');
        line += L'"';
    }
    return line;
}

std::string win32Reason(const char *what, DWORD code) {
    char text[512];
    const DWORD length = FormatMessageA(
        FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        code,
        0,
        text,
        sizeof text,
        nullptr);
    std::string message = length > 0 ? std::string(text, length) : std::string("no message");
    while (!message.empty() && (message.back() == '\n' || message.back() == '\r' || message.back() == ' '))
        message.pop_back();
    char prefix[128];
    std::snprintf(prefix, sizeof prefix, "%s failed (error %lu): ", what, static_cast<unsigned long>(code));
    return std::string(prefix) + message;
}

/**
 * The job every process the command starts belongs to, with the limit that ends them with this
 * process: a writer that kills the wrapper ends the tree too, because the job's handle closes.
 */
HANDLE createReportingJob(std::string &reason) {
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job == nullptr) {
        reason = win32Reason("CreateJobObject", GetLastError());
        return nullptr;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits) == 0) {
        reason = win32Reason("SetInformationJobObject", GetLastError());
        CloseHandle(job);
        return nullptr;
    }
    return job;
}

Reading jobCpu(HANDLE job) {
    Reading reading;
    reading.accounting = "job";
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting{};
    if (QueryInformationJobObject(job, JobObjectBasicAccountingInformation, &accounting, sizeof accounting, nullptr) ==
        0) {
        reading.reason = win32Reason("QueryInformationJobObject", GetLastError());
        return reading;
    }
    // 100-nanosecond ticks to milliseconds for both halves.
    reading.ms   = static_cast<double>(accounting.TotalUserTime.QuadPart + accounting.TotalKernelTime.QuadPart) /
                 10000.0;
    reading.have = true;
    return reading;
}

Outcome run(const std::vector<std::string> &arguments, long long timeoutMs, int &signalNumber) {
    Outcome outcome;
    std::string reason;
    (void)signalNumber;
    HANDLE job = createReportingJob(reason);
    if (job == nullptr) {
        outcome.error = reason;
        outcome.cpu.reason = reason;
        outcome.cpu.accounting = "job";
        outcome.exitCode = 127;
        return outcome;
    }
    std::wstring line      = commandLine(arguments);
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    // Suspended: the job is given the process before it runs a single instruction, so nothing it
    // starts can escape the accounting.
    const BOOL created = CreateProcessW(
        nullptr,
        line.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_SUSPENDED,
        nullptr,
        nullptr,
        &startup,
        &process);
    if (created == 0) {
        const DWORD code = GetLastError();
        outcome.error    = win32Reason("CreateProcess", code);
        outcome.cpu.reason = outcome.error;
        outcome.cpu.accounting = "job";
        outcome.exitCode = 127;
        CloseHandle(job);
        return outcome;
    }
    if (AssignProcessToJobObject(job, process.hProcess) == 0) {
        const DWORD code = GetLastError();
        outcome.error    = win32Reason("AssignProcessToJobObject", code);
        outcome.cpu.reason = outcome.error;
        outcome.cpu.accounting = "job";
        outcome.exitCode = 127;
        TerminateProcess(process.hProcess, 127);
        WaitForSingleObject(process.hProcess, 5000);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        CloseHandle(job);
        return outcome;
    }
    ResumeThread(process.hThread);
    CloseHandle(process.hThread);
    const DWORD wait = WaitForSingleObject(
        process.hProcess,
        timeoutMs > 0 ? static_cast<DWORD>(timeoutMs) : INFINITE);
    if (wait == WAIT_TIMEOUT) {
        outcome.timedOut = true;
        // The whole tree: the job holds every process the command started, whatever forked what.
        TerminateJobObject(job, 1);
        WaitForSingleObject(process.hProcess, INFINITE);
    } else if (wait == WAIT_FAILED) {
        outcome.error = win32Reason("WaitForSingleObject", GetLastError());
    }
    DWORD code = 0;
    if (GetExitCodeProcess(process.hProcess, &code) != 0) outcome.exitCode = static_cast<int>(code);
    // The figure is real even for a tree that was terminated: the accounting keeps the times of
    // terminated processes.
    outcome.cpu = jobCpu(job);
    CloseHandle(process.hProcess);
    // KILL_ON_JOB_CLOSE: a grandchild the command left running ends here too.
    CloseHandle(job);
    return outcome;
}

#else // POSIX

std::string posixReason(const char *what, int code) {
    return std::string(what) + " failed (" + std::strerror(code) + ")";
}

const char *signalNameOf(int number) {
    switch (number) {
    case SIGABRT:
        return "SIGABRT";
    case SIGBUS:
        return "SIGBUS";
    case SIGFPE:
        return "SIGFPE";
    case SIGILL:
        return "SIGILL";
    case SIGINT:
        return "SIGINT";
    case SIGKILL:
        return "SIGKILL";
    case SIGPIPE:
        return "SIGPIPE";
    case SIGQUIT:
        return "SIGQUIT";
    case SIGSEGV:
        return "SIGSEGV";
    case SIGTERM:
        return "SIGTERM";
    default:
        return nullptr;
    }
}

double secondsOf(const timeval &value) {
    return static_cast<double>(value.tv_sec) + static_cast<double>(value.tv_usec) / 1e6;
}

Reading childrenCpu(bool haveBefore, const rusage &before) {
    Reading reading;
    reading.accounting = "children";
    rusage after{};
    if (!haveBefore) {
        reading.reason = "getrusage(RUSAGE_CHILDREN) failed before the command was started";
        return reading;
    }
    if (getrusage(RUSAGE_CHILDREN, &after) != 0) {
        reading.reason = posixReason("getrusage(RUSAGE_CHILDREN)", errno);
        return reading;
    }
    const double delta = (secondsOf(after.ru_utime) - secondsOf(before.ru_utime)) +
                         (secondsOf(after.ru_stime) - secondsOf(before.ru_stime));
    if (delta < 0.0) {
        reading.reason = "the children CPU time went backwards between the two reads";
        return reading;
    }
    reading.ms   = delta * 1000.0;
    reading.have = true;
    return reading;
}

Outcome run(const std::vector<std::string> &arguments, long long timeoutMs, int &signalNumber) {
    Outcome outcome;
    rusage before{};
    const bool haveBefore = getrusage(RUSAGE_CHILDREN, &before) == 0;
    std::vector<char *> argv;
    argv.reserve(arguments.size() + 1);
    for (const std::string &argument : arguments) argv.push_back(const_cast<char *>(argument.c_str()));
    argv.push_back(nullptr);
    const pid_t pid = fork();
    if (pid < 0) {
        const int code = errno;
        outcome.error  = posixReason("fork", code);
        outcome.cpu.reason = outcome.error;
        outcome.cpu.accounting = "children";
        outcome.exitCode = 127;
        return outcome;
    }
    if (pid == 0) {
        // With a bound of its own the command gets a group of its own: the bound kills the tree
        // with one signal aimed at that group. Without one the command stays in the group this
        // process was started in, so whoever ends that group -- the runner ends a timed-out case by
        // signalling the group of the process it started -- ends the command and what it started
        // too; a command in a group of its own would outlive its wrapper.
        if (timeoutMs > 0) setpgid(0, 0);
        execvp(argv[0], argv.data());
        _exit(127);
    }
    // The child sets its own group as well; the parent's call covers the window before it runs.
    if (timeoutMs > 0) setpgid(pid, pid);
    int status     = 0;
    bool reaped    = false;
    if (timeoutMs > 0) {
        long long waitedMs = 0;
        while (waitedMs < timeoutMs) {
            const pid_t done = waitpid(pid, &status, WNOHANG);
            if (done == pid) {
                reaped = true;
                break;
            }
            if (done < 0 && errno != EINTR) {
                outcome.error = posixReason("waitpid", errno);
                break;
            }
            poll(nullptr, 0, 10);
            waitedMs += 10;
        }
        if (!reaped) {
            outcome.timedOut = true;
            // The whole group: what the command started is in it unless it made a group of its own.
            kill(-pid, SIGKILL);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
            }
            reaped = true;
        }
    } else {
        while (waitpid(pid, &status, 0) < 0) {
            if (errno != EINTR) {
                outcome.error = posixReason("waitpid", errno);
                break;
            }
        }
        reaped = true;
    }
    if (reaped && outcome.error.empty()) {
        if (WIFEXITED(status)) {
            outcome.exitCode = WEXITSTATUS(status);
        } else if (WIFSIGNALED(status)) {
            signalNumber     = WTERMSIG(status);
            outcome.signal   = signalNameOf(signalNumber);
            outcome.exitCode = 128 + signalNumber;
        }
    }
    outcome.cpu = childrenCpu(haveBefore, before);
    return outcome;
}

#endif

int selfCheck() {
    std::string reason;
#ifdef _WIN32
    HANDLE job = createReportingJob(reason);
    if (job == nullptr) {
        std::printf("{\"readable\":false,\"reason\":%s,\"accounting\":\"job\",\"platform\":\"windows\"}\n",
                    jsonString(reason).c_str());
        return 1;
    }
    const Reading reading = jobCpu(job);
    CloseHandle(job);
    if (!reading.have) {
        std::printf("{\"readable\":false,\"reason\":%s,\"accounting\":\"job\",\"platform\":\"windows\"}\n",
                    jsonString(reading.reason).c_str());
        return 1;
    }
    std::printf("{\"readable\":true,\"reason\":null,\"accounting\":\"job\",\"platform\":\"windows\"}\n");
    return 0;
#else
    rusage children{};
    if (getrusage(RUSAGE_CHILDREN, &children) != 0) {
        reason = posixReason("getrusage(RUSAGE_CHILDREN)", errno);
        std::printf("{\"readable\":false,\"reason\":%s,\"accounting\":\"children\",\"platform\":\"posix\"}\n",
                    jsonString(reason).c_str());
        return 1;
    }
    std::printf("{\"readable\":true,\"reason\":null,\"accounting\":\"children\",\"platform\":\"posix\"}\n");
    return 0;
#endif
}

void usage() {
    std::fprintf(
        stderr,
        "usage: camel-child-cpu --report <file> [--timeout-ms <n>] -- <command> [args...]\n"
        "       camel-child-cpu --self-check\n");
}

} // namespace

int main(int argc, char **argv) {
    std::string reportPath;
    long long timeoutMs = 0;
    bool selfCheckOnly  = false;
    std::vector<std::string> arguments;
    bool afterSeparator = false;
    for (int at = 1; at < argc; ++at) {
        const std::string word = argv[at];
        if (afterSeparator) {
            arguments.push_back(word);
        } else if (word == "--") {
            afterSeparator = true;
        } else if (word == "--self-check") {
            selfCheckOnly = true;
        } else if (word == "--report" && at + 1 < argc) {
            reportPath = argv[++at];
        } else if (word == "--timeout-ms" && at + 1 < argc) {
            char *end      = nullptr;
            const long long parsed = std::strtoll(argv[++at], &end, 10);
            if (end == nullptr || *end != '\0' || parsed < 0) {
                std::fprintf(stderr, "camel-child-cpu: --timeout-ms takes a number of milliseconds\n");
                return 2;
            }
            timeoutMs = parsed;
        } else {
            std::fprintf(stderr, "camel-child-cpu: unknown argument '%s'\n", word.c_str());
            usage();
            return 2;
        }
    }
    if (selfCheckOnly) return selfCheck();
    if (reportPath.empty() || arguments.empty()) {
        usage();
        return 2;
    }
    int signalNumber       = 0;
    const Outcome outcome  = run(arguments, timeoutMs, signalNumber);
    std::string error;
    if (!writeReport(reportPath, reportLine(outcome), error)) {
        std::fprintf(stderr, "camel-child-cpu: %s\n", error.c_str());
        return 2;
    }
    if (!outcome.error.empty()) std::fprintf(stderr, "camel-child-cpu: %s\n", outcome.error.c_str());
#ifdef _WIN32
    return outcome.exitCode;
#else
    if (signalNumber != 0) {
        // The report is written; now die of what the command died of, so the record names the
        // command's end and not this tool's.
        signal(signalNumber, SIG_DFL);
        std::fflush(nullptr);
        raise(signalNumber);
    }
    return outcome.exitCode;
#endif
}