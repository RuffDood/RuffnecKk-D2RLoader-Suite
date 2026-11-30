#pragma once

// Collects a helper process's stdout/stderr pipe until it closes and the process exits.
//
// WaitForHelperOutput (stage 2) wakes only when data arrives, the process ends, or the timeout
// expires: a reader thread blocks in ReadFile, and the caller waits once on {process, reader}.
// PollForHelperOutput is the former loop (peek the pipe, wait 5 ms on the process), about 200
// wakeups per second for the whole helper run; it remains the fallback when the reader thread
// cannot be created. Both return the same result for the same helper run: the same output, the
// same failure stage names, the same response limit and timeout.

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace RuffnecKk::MapSense::Detail {

struct HelperPipeWaitResult final {
    bool success{};
    bool timedOut{};
    const char* failureStage{"process-exit"};
    DWORD windowsError{};
    // Times the waiting thread woke up (wait returns, plus reader returns from ReadFile).
    std::uint64_t wakeups{};
};

[[nodiscard]] inline auto ReadAvailableHelperPipe(
        HANDLE pipe, std::string& output, std::size_t maximumBytes) noexcept -> bool {
    for (;;) {
        DWORD available{};
        if (!PeekNamedPipe(pipe, nullptr, 0U, nullptr, &available, nullptr)) {
            return GetLastError() == ERROR_BROKEN_PIPE;
        }
        if (available == 0U) return true;
        std::array<char, 8'192U> buffer{};
        const auto requested = static_cast<DWORD>(std::min<std::size_t>(buffer.size(), available));
        DWORD read{};
        if (!ReadFile(pipe, buffer.data(), requested, &read, nullptr)) {
            return GetLastError() == ERROR_BROKEN_PIPE;
        }
        if (read == 0U) return true;
        if (output.size() > maximumBytes - read) return false;
        try {
            output.append(buffer.data(), read);
        } catch (...) {
            return false;
        }
    }
}

[[nodiscard]] inline auto PollForHelperOutput(
        HANDLE process, HANDLE pipe, std::string& output, std::size_t maximumBytes,
        std::uint64_t started, std::uint64_t timeoutMilliseconds) noexcept -> HelperPipeWaitResult {
    HelperPipeWaitResult result{};
    result.success = true;
    for (;;) {
        ++result.wakeups;
        if (!ReadAvailableHelperPipe(pipe, output, maximumBytes)) {
            result.failureStage = "read-output-or-response-limit";
            result.success = false;
            break;
        }
        const auto wait = WaitForSingleObject(process, 5U);
        if (wait == WAIT_OBJECT_0) {
            result.success = ReadAvailableHelperPipe(pipe, output, maximumBytes);
            if (!result.success) result.failureStage = "drain-output-or-response-limit";
            break;
        }
        if (wait == WAIT_FAILED) {
            result.failureStage = "wait-process";
            result.windowsError = GetLastError();
            result.success = false;
            break;
        }
        if (GetTickCount64() - started > timeoutMilliseconds) {
            result.timedOut = true;
            result.failureStage = "timeout";
            TerminateProcess(process, ERROR_TIMEOUT);
            WaitForSingleObject(process, 1'000U);
            result.success = false;
            break;
        }
    }
    return result;
}

namespace HelperPipeReader {

struct State final {
    HANDLE pipe{};
    std::string* output{};
    std::size_t maximumBytes{};
    bool ok{true};
    std::uint64_t reads{};
};

inline DWORD WINAPI Run(void* parameter) {
    auto& state = *static_cast<State*>(parameter);
    std::array<char, 8'192U> buffer{};
    for (;;) {
        DWORD read{};
        const bool readOk = ReadFile(state.pipe, buffer.data(),
            static_cast<DWORD>(buffer.size()), &read, nullptr) != FALSE;
        ++state.reads;
        if (!readOk) {
            // The write end closed (the helper exited): a normal end of output. An aborted read
            // is the waiter ending the drain (CancelSynchronousIo) after the helper exited.
            const auto error = GetLastError();
            state.ok = error == ERROR_BROKEN_PIPE || error == ERROR_OPERATION_ABORTED;
            return 0U;
        }
        if (read == 0U) continue;
        if (state.output->size() > state.maximumBytes - read) {
            state.ok = false;
            return 0U;
        }
        try {
            state.output->append(buffer.data(), read);
        } catch (...) {
            state.ok = false;
            return 0U;
        }
    }
}

} // namespace HelperPipeReader

[[nodiscard]] inline auto WaitForHelperOutput(
        HANDLE process, HANDLE pipe, std::string& output, std::size_t maximumBytes,
        std::uint64_t started, std::uint64_t timeoutMilliseconds) noexcept -> HelperPipeWaitResult {
    HelperPipeReader::State reader{
        .pipe = pipe, .output = &output, .maximumBytes = maximumBytes};
    const HANDLE readerThread = CreateThread(
        nullptr, 64U * 1'024U, HelperPipeReader::Run, &reader, 0U, nullptr);
    if (readerThread == nullptr) {
        return PollForHelperOutput(process, pipe, output, maximumBytes, started, timeoutMilliseconds);
    }

    // Once the helper has exited, everything it wrote is already in the pipe. Another process that
    // inherited a copy of the write end can keep the pipe open, so EOF is awaited only this long.
    constexpr std::uint64_t DrainAfterExitMilliseconds = 250U;
    HelperPipeWaitResult result{};
    result.success = true;
    bool processDone{};
    bool readerDone{};
    std::uint64_t exitedAt{};
    while (!(processDone && readerDone)) {
        const auto elapsed = GetTickCount64() - started;
        if (elapsed > timeoutMilliseconds) {
            result.timedOut = true;
            result.failureStage = "timeout";
            TerminateProcess(process, ERROR_TIMEOUT);
            WaitForSingleObject(process, 1'000U);
            result.success = false;
            break;
        }
        // Wake at most once past the deadline so the timeout check above runs.
        const auto remaining = static_cast<DWORD>(
            std::min<std::uint64_t>(timeoutMilliseconds - elapsed + 1U, 0xFFFFFFFEU));
        DWORD wait{};
        if (!processDone && !readerDone) {
            const HANDLE handles[2]{process, readerThread};
            wait = WaitForMultipleObjects(2U, handles, FALSE, remaining);
        } else if (!processDone) {
            wait = WaitForSingleObject(process, remaining);
        } else {
            const auto drained = GetTickCount64() - exitedAt;
            if (drained >= DrainAfterExitMilliseconds) {
                // The pipe stayed open past the helper's exit: stop the reader and take what is
                // left in the pipe, as the poll loop does.
                while (WaitForSingleObject(readerThread, 10U) == WAIT_TIMEOUT) {
                    (void)CancelSynchronousIo(readerThread);
                }
                readerDone = true;
                result.success = reader.ok && ReadAvailableHelperPipe(pipe, output, maximumBytes);
                if (!result.success) result.failureStage = "drain-output-or-response-limit";
                break;
            }
            wait = WaitForSingleObject(readerThread, static_cast<DWORD>(std::min<std::uint64_t>(
                remaining, DrainAfterExitMilliseconds - drained)));
            if (wait == WAIT_OBJECT_0) wait = WAIT_OBJECT_0 + 1U;
        }
        ++result.wakeups;
        if (wait == WAIT_OBJECT_0) {
            processDone = true;
            exitedAt = GetTickCount64();
        } else if (wait == WAIT_OBJECT_0 + 1U) {
            readerDone = true;
            if (!reader.ok) {
                result.failureStage = processDone
                    ? "drain-output-or-response-limit" : "read-output-or-response-limit";
                result.success = false;
                break;
            }
        } else if (wait == WAIT_FAILED) {
            result.failureStage = "wait-process";
            result.windowsError = GetLastError();
            result.success = false;
            break;
        }
    }
    if (!readerDone) {
        // Only on failure paths: end the helper so its pipe closes and the reader returns
        // before its state (on this stack) goes away.
        DWORD exitCode{};
        if (GetExitCodeProcess(process, &exitCode) && exitCode == STILL_ACTIVE) {
            TerminateProcess(process, ERROR_CANCELLED);
        }
        if (WaitForSingleObject(readerThread, 5'000U) != WAIT_OBJECT_0) {
            (void)CancelSynchronousIo(readerThread);
            WaitForSingleObject(readerThread, INFINITE);
        }
    }
    CloseHandle(readerThread);
    result.wakeups += reader.reads;
    return result;
}

} // namespace RuffnecKk::MapSense::Detail
