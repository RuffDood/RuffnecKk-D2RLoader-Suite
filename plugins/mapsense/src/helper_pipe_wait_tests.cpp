// helper_pipe_wait.hpp: the blocking wait returns what the former 5 ms poll returned, with far
// fewer wakeups. The test runs itself as the helper ("child <chunks> <milliseconds> <bytes>"):
// the child writes <chunks> chunks of <bytes> bytes, sleeping <milliseconds> before each.

#include "helper_pipe_wait.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

using namespace RuffnecKk::MapSense::Detail;

int Failures{};

void Expect(bool condition, const char* what) {
    std::printf("%s %s\n", condition ? "ok  " : "FAIL", what);
    if (!condition) ++Failures;
}

auto RunChild(int argc, char** argv) -> int {
    const int chunks = std::atoi(argv[2]);
    const int milliseconds = std::atoi(argv[3]);
    const int bytes = std::atoi(argv[4]);
    std::string chunk(static_cast<std::size_t>(bytes), 'x');
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    for (int index = 0; index < chunks; ++index) {
        Sleep(static_cast<DWORD>(milliseconds));
        chunk[0] = static_cast<char>('a' + index % 26);
        DWORD written{};
        WriteFile(out, chunk.data(), static_cast<DWORD>(chunk.size()), &written, nullptr);
    }
    (void)argc;
    return 0;
}

struct Run final {
    HelperPipeWaitResult result{};
    std::string output;
    DWORD exitCode{};
    std::uint64_t elapsedMs{};
};

// holdWriteEnd: keep this process's copy of the write end open during the wait, as another
// process that inherited it would; the pipe then does not reach EOF when the helper exits.
template <class Wait>
auto RunHelper(const char* arguments, std::size_t maximumBytes, std::uint64_t timeoutMs, Wait wait,
        bool holdWriteEnd = false) -> Run {
    Run run{};
    SECURITY_ATTRIBUTES security{.nLength = sizeof(security), .lpSecurityDescriptor = nullptr, .bInheritHandle = TRUE};
    HANDLE readPipe{};
    HANDLE writePipe{};
    if (!CreatePipe(&readPipe, &writePipe, &security, 0U)) return run;
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0U);
    char self[MAX_PATH]{};
    GetModuleFileNameA(nullptr, self, MAX_PATH);
    std::string command = std::string("\"") + self + "\" child " + arguments;
    STARTUPINFOA startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = writePipe;
    startup.hStdError = writePipe;
    PROCESS_INFORMATION info{};
    if (!CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
            nullptr, nullptr, &startup, &info)) {
        CloseHandle(readPipe);
        CloseHandle(writePipe);
        return run;
    }
    if (!holdWriteEnd) CloseHandle(writePipe);
    const auto started = GetTickCount64();
    run.result = wait(info.hProcess, readPipe, run.output, maximumBytes, started, timeoutMs);
    run.elapsedMs = GetTickCount64() - started;
    if (holdWriteEnd) CloseHandle(writePipe);
    GetExitCodeProcess(info.hProcess, &run.exitCode);
    if (run.exitCode == STILL_ACTIVE) {
        TerminateProcess(info.hProcess, 1U);
        WaitForSingleObject(info.hProcess, 5'000U);
    }
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
    CloseHandle(readPipe);
    return run;
}

} // namespace

int main(int argc, char** argv) {
    if (argc >= 5 && std::strcmp(argv[1], "child") == 0) return RunChild(argc, argv);

    // A helper run of about one second: 10 chunks, 100 ms apart, 1 KiB each.
    const auto poll = RunHelper("10 100 1024", 1U << 20U, 15'000U, PollForHelperOutput);
    const auto block = RunHelper("10 100 1024", 1U << 20U, 15'000U, WaitForHelperOutput);
    Expect(poll.result.success && block.result.success, "both waits succeed");
    Expect(poll.output == block.output && block.output.size() == 10U * 1024U, "both collect the same output");
    Expect(std::strcmp(poll.result.failureStage, block.result.failureStage) == 0, "same stage name");
    std::printf("wakeups for a %llu ms helper run: poll=%llu (%.0f/s), blocking=%llu (%.1f/s)\n",
        static_cast<unsigned long long>(poll.elapsedMs),
        static_cast<unsigned long long>(poll.result.wakeups),
        poll.elapsedMs ? 1000.0 * static_cast<double>(poll.result.wakeups) / static_cast<double>(poll.elapsedMs) : 0.0,
        static_cast<unsigned long long>(block.result.wakeups),
        block.elapsedMs ? 1000.0 * static_cast<double>(block.result.wakeups) / static_cast<double>(block.elapsedMs) : 0.0);
    Expect(block.result.wakeups <= 15U, "blocking wait wakes only for data and exit");
    Expect(poll.result.wakeups >= 50U, "the former poll woke far more often");

    // Large output in one burst at the end, as the label helper does.
    const auto burst = RunHelper("1 300 500000", 2U << 20U, 15'000U, WaitForHelperOutput);
    Expect(burst.result.success && burst.output.size() == 500000U, "a 500 kB burst is read completely");

    // Response limit: same failure stage as before, no hang.
    const auto limitPoll = RunHelper("4 50 4096", 8'000U, 15'000U, PollForHelperOutput);
    const auto limitBlock = RunHelper("4 50 4096", 8'000U, 15'000U, WaitForHelperOutput);
    Expect(!limitBlock.result.success, "the response limit fails the run");
    Expect(std::strcmp(limitBlock.result.failureStage, "read-output-or-response-limit") == 0
            || std::strcmp(limitBlock.result.failureStage, "drain-output-or-response-limit") == 0,
        "the response-limit stage name is unchanged");
    Expect(!limitPoll.result.success, "the former poll also fails it");

    // Timeout: the helper is ended and the run reports timedOut, within the old bound.
    const auto timeout = RunHelper("1 3000 16", 1U << 20U, 400U, WaitForHelperOutput);
    Expect(!timeout.result.success && timeout.result.timedOut
            && std::strcmp(timeout.result.failureStage, "timeout") == 0, "timeout is reported");
    Expect(timeout.elapsedMs < 2'000U, "timeout ends the run promptly");
    Expect(timeout.exitCode == ERROR_TIMEOUT, "the helper is terminated with ERROR_TIMEOUT");

    // The pipe stays open after the helper exits: the wait drains it shortly after the exit
    // instead of waiting for EOF until the timeout.
    const auto held = RunHelper("3 50 1024", 1U << 20U, 15'000U, WaitForHelperOutput, true);
    Expect(held.result.success && !held.result.timedOut, "a pipe held open after the exit still succeeds");
    Expect(held.output.size() == 3U * 1024U, "and its output is complete");
    std::printf("pipe held open: the wait returned after %llu ms\n",
        static_cast<unsigned long long>(held.elapsedMs));
    Expect(held.elapsedMs < 2'000U, "the wait ends shortly after the helper exits");

    std::printf("%s (%d failures)\n", Failures == 0 ? "PASS" : "FAILED", Failures);
    return Failures == 0 ? 0 : 1;
}
