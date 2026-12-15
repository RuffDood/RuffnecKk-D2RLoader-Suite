#include "gps_route_serve_client.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace RuffnecKk::MapSense::RouteServe {
namespace {

void PutU16(std::vector<std::uint8_t>& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8U));
}

void PutU32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (unsigned shift = 0U; shift < 32U; shift += 8U) out.push_back(static_cast<std::uint8_t>(value >> shift));
}

void PutU64(std::vector<std::uint8_t>& out, std::uint64_t value) {
    for (unsigned shift = 0U; shift < 64U; shift += 8U) out.push_back(static_cast<std::uint8_t>(value >> shift));
}

[[nodiscard]] auto GetU16(const std::uint8_t* bytes) noexcept -> std::uint16_t {
    return static_cast<std::uint16_t>(bytes[0] | (bytes[1] << 8U));
}

[[nodiscard]] auto GetU32(const std::uint8_t* bytes) noexcept -> std::uint32_t {
    return static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8U)
        | (static_cast<std::uint32_t>(bytes[2]) << 16U) | (static_cast<std::uint32_t>(bytes[3]) << 24U);
}

[[nodiscard]] auto ToUtf8(const std::filesystem::path& path, std::string& out) noexcept -> bool {
    out.clear();
    const auto& wide = path.native();
    if (wide.empty() || wide.size() > 32'767U) return false;
    const int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(),
        static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (length <= 0) return false;
    try {
        out.resize(static_cast<std::size_t>(length));
    } catch (...) {
        return false;
    }
    return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(),
        static_cast<int>(wide.size()), out.data(), length, nullptr, nullptr) == length;
}

std::atomic_uint32_t PipeSerial{};

[[nodiscard]] auto PutRoots(const RouteRequest*, const std::vector<std::filesystem::path>& excel,
    const std::vector<std::filesystem::path>& tiles, std::vector<std::uint8_t>& payload) -> bool;

} // namespace

auto EncodeFrame(Kind kind, std::uint32_t id, std::span<const std::uint8_t> payload,
        std::vector<std::uint8_t>& frame) noexcept -> bool {
    if (payload.size() > 0xFFFFFFFFU) return false;
    try {
        frame.clear();
        frame.reserve(HeaderSize + payload.size());
        frame.insert(frame.end(), {'M', 'S', 'Q', '1'});
        PutU16(frame, ProtocolVersion);
        PutU16(frame, static_cast<std::uint16_t>(kind));
        PutU32(frame, id);
        PutU32(frame, static_cast<std::uint32_t>(payload.size()));
        frame.insert(frame.end(), payload.begin(), payload.end());
        return true;
    } catch (...) {
        return false;
    }
}

auto EncodeRoutePayload(const RouteRequest& request, std::vector<std::uint8_t>& payload) noexcept -> bool {
    if (request.excelRoots.size() > 255U || request.tileRoots.size() > 255U) return false;
    try {
        payload.clear();
        PutU32(payload, request.seed);
        PutU32(payload, request.difficulty);
        PutU32(payload, static_cast<std::uint32_t>(request.levelId));
        PutU32(payload, static_cast<std::uint32_t>(request.fromX));
        PutU32(payload, static_cast<std::uint32_t>(request.fromY));
        PutU32(payload, static_cast<std::uint32_t>(request.toX));
        PutU32(payload, static_cast<std::uint32_t>(request.toY));
        payload.push_back(request.teleport ? 1U : 0U);
        payload.push_back(request.follow ? 1U : 0U);
        PutU16(payload, 0U);
        PutU64(payload, request.fingerprint);
        payload.push_back(static_cast<std::uint8_t>(request.excelRoots.size()));
        payload.push_back(static_cast<std::uint8_t>(request.tileRoots.size()));
        PutU16(payload, 0U);
        return PutRoots(&request, request.excelRoots, request.tileRoots, payload);
    } catch (...) {
        return false;
    }
}

namespace {

[[nodiscard]] auto PutRoots(const RouteRequest*, const std::vector<std::filesystem::path>& excel,
        const std::vector<std::filesystem::path>& tiles, std::vector<std::uint8_t>& payload) -> bool {
    std::string utf8;
    for (const auto* roots : {&excel, &tiles}) {
        for (const auto& root : *roots) {
            // Same spelling for routes and atlas requests, so the helper keeps one table set.
            if (!ToUtf8(root.lexically_normal(), utf8) || utf8.size() > 0xFFFFU) return false;
            PutU16(payload, static_cast<std::uint16_t>(utf8.size()));
            payload.insert(payload.end(), utf8.begin(), utf8.end());
        }
    }
    return true;
}

} // namespace

auto EncodeAtlasPayload(const AtlasRequest& request, std::vector<std::uint8_t>& payload) noexcept -> bool {
    if (request.excelRoots.size() > 255U || request.tileRoots.size() > 255U) return false;
    try {
        payload.clear();
        PutU32(payload, request.seed);
        PutU32(payload, request.difficulty);
        PutU32(payload, static_cast<std::uint32_t>(request.act));
        PutU32(payload, static_cast<std::uint32_t>(request.levelId));
        payload.push_back(static_cast<std::uint8_t>(request.excelRoots.size()));
        payload.push_back(static_cast<std::uint8_t>(request.tileRoots.size()));
        PutU16(payload, 0U);
        return PutRoots(nullptr, request.excelRoots, request.tileRoots, payload);
    } catch (...) {
        return false;
    }
}

auto SplitAtlasResponse(std::span<const std::uint8_t> body, std::string& text,
        std::vector<std::uint8_t>& binary) noexcept -> bool {
    if (body.size() < 4U) return false;
    const auto length = GetU32(body.data());
    if (length > body.size() - 4U) return false;
    try {
        text.assign(reinterpret_cast<const char*>(body.data() + 4), length);
        binary.assign(body.begin() + 4 + length, body.end());
    } catch (...) {
        return false;
    }
    return true;
}

auto DecodeResponseHeader(std::span<const std::uint8_t> bytes, ResponseHeader& header) noexcept -> bool {
    if (bytes.size() != HeaderSize || std::memcmp(bytes.data(), "MSP1", 4U) != 0
        || GetU16(bytes.data() + 4) != ProtocolVersion) {
        return false;
    }
    const auto status = GetU16(bytes.data() + 6);
    if (status > static_cast<std::uint16_t>(Status::Malformed)) return false;
    header.status = static_cast<Status>(status);
    header.id = GetU32(bytes.data() + 8);
    header.length = GetU32(bytes.data() + 12);
    return header.length <= MaximumResponsePayload;
}

void StderrCapture::Append(const char* data, std::size_t size) noexcept {
    try {
        std::scoped_lock lock(mutex_);
        if (head_.size() < HelperStderrHeadBytes) {
            const auto take = std::min(size, HelperStderrHeadBytes - head_.size());
            head_.append(data, take);
            data += take;
            size -= take;
        }
        if (size == 0U) return;
        if (size >= HelperStderrTailBytes) {
            dropped_ = dropped_ || !tail_.empty() || size > HelperStderrTailBytes;
            tail_.assign(data + (size - HelperStderrTailBytes), HelperStderrTailBytes);
            return;
        }
        tail_.append(data, size);
        if (tail_.size() > HelperStderrTailBytes) {
            tail_.erase(0U, tail_.size() - HelperStderrTailBytes);
            dropped_ = true;
        }
    } catch (...) {
    }
}

void StderrCapture::Clear() noexcept {
    std::scoped_lock lock(mutex_);
    head_.clear();
    tail_.clear();
    dropped_ = false;
}

auto StderrCapture::Text() const noexcept -> std::string {
    try {
        std::scoped_lock lock(mutex_);
        std::string text = head_;
        if (dropped_) text += "\n...[stderr truncated]...\n";
        text += tail_;
        return text;
    } catch (...) {
        return {};
    }
}

Client::Client() noexcept : lock_(CreateMutexW(nullptr, FALSE, nullptr)) {}

auto WINAPI Client::ReadStderr(void* client) -> DWORD {
    auto& self = *static_cast<Client*>(client);
    // One copy of the handle: the owner clears stderrRead_ when it stops this thread.
    const HANDLE pipe = self.stderrRead_;
    std::array<char, 4'096U> buffer{};
    for (;;) {
        DWORD read{};
        // Ends when the helper's end of the pipe closes (it exited) or the read is cancelled.
        if (!ReadFile(pipe, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr)
                || read == 0U) {
            return 0U;
        }
        self.stderrCapture_.Append(buffer.data(), read);
    }
}

auto StopStderrReaderThread(HANDLE& thread, HANDLE& pipe) noexcept -> bool {
    bool ended = true;
    if (thread != nullptr) {
        for (int attempt = 0; attempt < 20 && WaitForSingleObject(thread, 100U) == WAIT_TIMEOUT; ++attempt) {
            CancelSynchronousIo(thread);
        }
        ended = WaitForSingleObject(thread, 0U) == WAIT_OBJECT_0;
        CloseHandle(thread);
        thread = nullptr;
    }
    // A reader that is still running keeps using this handle value: leak it rather than close it.
    if (pipe != nullptr && ended) CloseHandle(pipe);
    pipe = nullptr;
    return ended;
}

void Client::StopStderrReader() noexcept {
    StopStderrReaderThread(stderrThread_, stderrRead_);
}

Client::~Client() {
    Shutdown(0U);
    if (lock_ != nullptr) CloseHandle(lock_);
}

void Client::Configure(std::filesystem::path helperPath, HANDLE stopEvent, LogFn log) noexcept {
    helperPath_ = std::move(helperPath);
    defaultStopEvent_ = stopEvent;
    log_ = std::move(log);
}

void Client::Log(bool warning, const std::string& message) const noexcept {
    if (!log_) return;
    try {
        log_(warning, message);
    } catch (...) {
    }
}

void Client::CloseHandles() noexcept {
    for (HANDLE* handle : {&toHelper_, &fromHelper_, &process_, &ioEvent_, &helperCancel_}) {
        if (*handle != nullptr) CloseHandle(*handle);
        *handle = nullptr;
    }
    // Closing the job kills anything still inside it.
    if (job_ != nullptr) CloseHandle(job_);
    job_ = nullptr;
    // With the helper and its job gone, the pipe's write end is closed and the reader ends.
    StopStderrReader();
    processId_ = 0U;
}

void Client::Kill() noexcept {
    if (process_ != nullptr) {
        TerminateProcess(process_, ERROR_CANCELLED);
        WaitForSingleObject(process_, 2'000U);
    }
    CloseHandles();
}

auto Client::Start(Result& result) noexcept -> bool {
    CloseHandles();
    SECURITY_ATTRIBUTES inherit{.nLength = sizeof(inherit), .lpSecurityDescriptor = nullptr, .bInheritHandle = TRUE};
    wchar_t toName[96]{};
    wchar_t fromName[96]{};
    const auto serial = PipeSerial.fetch_add(1U, std::memory_order_relaxed);
    swprintf(toName, 96, L"\\\\.\\pipe\\RuffnecKkMapSense-route-in-%lu-%lu",
        static_cast<unsigned long>(GetCurrentProcessId()), static_cast<unsigned long>(serial));
    swprintf(fromName, 96, L"\\\\.\\pipe\\RuffnecKkMapSense-route-out-%lu-%lu",
        static_cast<unsigned long>(GetCurrentProcessId()), static_cast<unsigned long>(serial));
    toHelper_ = CreateNamedPipeW(toName, PIPE_ACCESS_OUTBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1U, 64U * 1'024U, 0U, 0U, nullptr);
    fromHelper_ = CreateNamedPipeW(fromName, PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1U, 0U, 256U * 1'024U, 0U, nullptr);
    if (toHelper_ == INVALID_HANDLE_VALUE) toHelper_ = nullptr;
    if (fromHelper_ == INVALID_HANDLE_VALUE) fromHelper_ = nullptr;
    ioEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE childIn = toHelper_ != nullptr
        ? CreateFileW(toName, GENERIC_READ, 0U, &inherit, OPEN_EXISTING, 0U, nullptr) : INVALID_HANDLE_VALUE;
    HANDLE childOut = fromHelper_ != nullptr
        ? CreateFileW(fromName, GENERIC_WRITE, 0U, &inherit, OPEN_EXISTING, 0U, nullptr) : INVALID_HANDLE_VALUE;
    // The helper's stderr goes to a pipe that a thread drains into a bounded buffer: the cause of a
    // crash (a panic message) is not lost, and a helper that floods stderr cannot block on it. If
    // the pipe or its thread cannot be made, stderr goes to NUL as before.
    stderrCapture_.Clear();
    HANDLE childErr = INVALID_HANDLE_VALUE;
    {
        HANDLE errRead{};
        HANDLE errWrite{};
        if (CreatePipe(&errRead, &errWrite, &inherit, 0U)) {
            SetHandleInformation(errRead, HANDLE_FLAG_INHERIT, 0U);
            stderrRead_ = errRead;
            stderrThread_ = CreateThread(nullptr, 0U, &Client::ReadStderr, this, 0U, nullptr);
            if (stderrThread_ != nullptr) {
                childErr = errWrite;
            } else {
                CloseHandle(errWrite);
                CloseHandle(stderrRead_);
                stderrRead_ = nullptr;
            }
        }
    }
    if (childErr == INVALID_HANDLE_VALUE) {
        childErr = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit,
            OPEN_EXISTING, 0U, nullptr);
    }
    const auto closeChildEnds = [&]() noexcept {
        for (HANDLE handle : {childIn, childOut, childErr}) {
            if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
        }
    };
    if (toHelper_ == nullptr || fromHelper_ == nullptr || ioEvent_ == nullptr
        || childIn == INVALID_HANDLE_VALUE || childOut == INVALID_HANDLE_VALUE || childErr == INVALID_HANDLE_VALUE) {
        result.windowsError = GetLastError();
        closeChildEnds();
        CloseHandles();
        result.outcome = Outcome::HelperFailed;
        result.stage = "serve-pipes";
        return false;
    }

    job_ = CreateJobObjectW(nullptr, nullptr);
    if (job_ != nullptr) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
            CloseHandle(job_);
            job_ = nullptr;
        }
    }

    std::wstring command;
    try {
        command = L"\"" + helperPath_.native() + L"\" serve";
    } catch (...) {
        closeChildEnds();
        CloseHandles();
        result.outcome = Outcome::HelperFailed;
        result.stage = "serve-command";
        return false;
    }
    std::vector<wchar_t> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back(L'\0');

    // Only the three pipe/NUL handles are inherited.
    SIZE_T attributeBytes{};
    InitializeProcThreadAttributeList(nullptr, 1U, 0U, &attributeBytes);
    std::vector<std::uint8_t> attributeStorage(attributeBytes);
    auto* const attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeStorage.data());
    std::array<HANDLE, 3U> inherited{childIn, childOut, childErr};
    const bool attributesInitialized = attributeBytes != 0U
        && InitializeProcThreadAttributeList(attributes, 1U, 0U, &attributeBytes);
    const bool haveList = attributesInitialized
        && UpdateProcThreadAttribute(attributes, 0U, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
            inherited.data(), sizeof(HANDLE) * inherited.size(), nullptr, nullptr);
    if (!haveList) {
        // The helper lives for the session: never let it inherit every inheritable handle. The
        // caller falls back to the one-shot route helper.
        result.windowsError = GetLastError();
        if (attributesInitialized) DeleteProcThreadAttributeList(attributes);
        closeChildEnds();
        CloseHandles();
        result.outcome = Outcome::HelperFailed;
        result.stage = "serve-handle-list";
        return false;
    }
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = childIn;
    startup.StartupInfo.hStdOutput = childOut;
    startup.StartupInfo.hStdError = childErr;
    startup.lpAttributeList = attributes;
    PROCESS_INFORMATION info{};
    // Routes, labels and the atlas all go through this one helper, and the player waits on each.
    // Below Normal let a busy PC starve the helper past its timeouts (#417).
    const DWORD flags = CREATE_NO_WINDOW | NORMAL_PRIORITY_CLASS | CREATE_SUSPENDED
        | EXTENDED_STARTUPINFO_PRESENT;
    const auto workingDirectory = helperPath_.parent_path();
    const BOOL created = CreateProcessW(helperPath_.c_str(), mutableCommand.data(), nullptr, nullptr, TRUE,
        flags, nullptr, workingDirectory.empty() ? nullptr : workingDirectory.c_str(),
        &startup.StartupInfo, &info);
    const DWORD createError = GetLastError();
    DeleteProcThreadAttributeList(attributes);
    closeChildEnds();
    if (!created) {
        CloseHandles();
        result.outcome = Outcome::HelperFailed;
        result.stage = "serve-create-process";
        result.windowsError = createError;
        return false;
    }
    process_ = info.hProcess;
    processId_ = info.dwProcessId;
    // The helper opens this by its own process id when it starts (serve 3); it is still suspended.
    wchar_t cancelName[64]{};
    swprintf(cancelName, 64, L"Local\\RuffnecKkMapSense-cancel-%lu", static_cast<unsigned long>(processId_));
    helperCancel_ = CreateEventW(nullptr, TRUE, FALSE, cancelName);
    const bool inJob = job_ != nullptr && AssignProcessToJobObject(job_, process_);
    if (!inJob && !jobWarningLogged_) {
        jobWarningLogged_ = true;
        Log(true, "MapSense GPS route: the route helper could not be placed in a job object; it is still stopped when MapSense unloads.");
    }
    ResumeThread(info.hThread);
    CloseHandle(info.hThread);
    {
        std::scoped_lock stateLock(stateMutex_);
        ++counters_.processesStarted;
    }
    return true;
}

auto Client::Transfer(bool write, HANDLE pipe, std::uint8_t* data, std::size_t size, ULONGLONG deadline) noexcept -> Io {
    std::size_t done = 0U;
    while (done < size) {
        OVERLAPPED overlapped{};
        overlapped.hEvent = ioEvent_;
        ResetEvent(ioEvent_);
        const auto chunk = static_cast<DWORD>(std::min<std::size_t>(size - done, 1U << 20U));
        DWORD transferred{};
        const BOOL immediate = write
            ? WriteFile(pipe, data + done, chunk, &transferred, &overlapped)
            : ReadFile(pipe, data + done, chunk, &transferred, &overlapped);
        if (!immediate) {
            const DWORD error = GetLastError();
            if (error == ERROR_BROKEN_PIPE || error == ERROR_NO_DATA) return Io::HelperExit;
            if (error != ERROR_IO_PENDING) return Io::Broken;
            for (;;) {
                HANDLE waits[4]{ioEvent_, process_, nullptr, nullptr};
                DWORD count = 2U;
                DWORD stopIndex = MAXIMUM_WAIT_OBJECTS;
                DWORD cancelIndex = MAXIMUM_WAIT_OBJECTS;
                if (stopEvent_ != nullptr) {
                    stopIndex = count;
                    waits[count++] = stopEvent_;
                }
                if (activeCancel_ != nullptr) {
                    cancelIndex = count;
                    waits[count++] = activeCancel_;
                }
                const auto now = GetTickCount64();
                const DWORD remaining = now >= deadline ? 0U
                    : static_cast<DWORD>(std::min<ULONGLONG>(deadline - now, 0xFFFFFFFEULL));
                const DWORD wait = WaitForMultipleObjects(count, waits, FALSE, remaining);
                if (wait == WAIT_OBJECT_0) break;
                if (wait == WAIT_OBJECT_0 + cancelIndex) {
                    // Tell the helper once and keep waiting for its answer.
                    activeCancel_ = nullptr;
                    if (helperCancel_ != nullptr && serveVersion_ >= CancelServeVersion) SetEvent(helperCancel_);
                    continue;
                }
                CancelIoEx(pipe, &overlapped);
                GetOverlappedResult(pipe, &overlapped, &transferred, TRUE);
                if (wait == WAIT_OBJECT_0 + 1U) return Io::HelperExit;
                if (wait == WAIT_OBJECT_0 + stopIndex) return Io::Stopped;
                if (wait == WAIT_TIMEOUT) return Io::Timeout;
                return Io::Broken;
            }
            if (!GetOverlappedResult(pipe, &overlapped, &transferred, FALSE)) {
                const DWORD error2 = GetLastError();
                return error2 == ERROR_BROKEN_PIPE ? Io::HelperExit : Io::Broken;
            }
        }
        if (transferred == 0U) return Io::HelperExit;
        done += transferred;
    }
    return Io::Ok;
}

auto Client::Exchange(Kind kind, std::span<const std::uint8_t> payload, ULONGLONG deadline,
        ResponseHeader& header, std::vector<std::uint8_t>& body, Result& result) noexcept -> bool {
    const auto id = nextId_++;
    std::vector<std::uint8_t> frame;
    if (!EncodeFrame(kind, id, payload, frame)) {
        result.outcome = Outcome::HelperFailed;
        result.stage = "serve-encode";
        return false;
    }
    auto io = Transfer(true, toHelper_, frame.data(), frame.size(), deadline);
    if (io != Io::Ok) {
        FailHelper(result, "serve-write", io);
        return false;
    }
    std::array<std::uint8_t, HeaderSize> headerBytes{};
    io = Transfer(false, fromHelper_, headerBytes.data(), headerBytes.size(), deadline);
    if (io != Io::Ok) {
        FailHelper(result, "serve-read-header", io);
        return false;
    }
    if (!DecodeResponseHeader(headerBytes, header) || header.id != id) {
        FailHelper(result, "serve-protocol", Io::Broken);
        return false;
    }
    try {
        body.resize(header.length);
    } catch (...) {
        FailHelper(result, "serve-allocate", Io::Broken);
        return false;
    }
    io = Transfer(false, fromHelper_, body.data(), body.size(), deadline);
    if (io != Io::Ok) {
        FailHelper(result, "serve-read-body", io);
        return false;
    }
    return true;
}

void Client::FailHelper(Result& result, const char* stage, Io io) noexcept {
    result.stage = stage;
    if (io == Io::Stopped) {
        result.outcome = Outcome::Stopped;
        Kill();
        return;
    }
    result.outcome = Outcome::HelperFailed;
    if (io == Io::Timeout) result.stage = "serve-timeout";
    else if (io == Io::HelperExit) result.stage = "serve-helper-exit";
    // The pipe closes just before the process is gone: give it a moment, then read its code.
    exitedByItself_ = io == Io::HelperExit && process_ != nullptr
        && WaitForSingleObject(process_, 1'000U) == WAIT_OBJECT_0
        && GetExitCodeProcess(process_, &exitCode_) != FALSE;
    Kill();  // also ends the stderr reader, so the capture is complete here
    result.helperStderr = stderrCapture_.Text();
}

namespace {

[[nodiscard]] constexpr auto CategoryName(Category category) noexcept -> const char* {
    return category == Category::Route ? "MapSense GPS route" : "MapSense external labels";
}

[[nodiscard]] constexpr auto CategoryFallback(Category category) noexcept -> const char* {
    return category == Category::Route ? "GPS uses one helper process per route"
                                       : "labels and atlases use one helper process per run";
}

} // namespace

void Client::MarkUnavailable(Category category, const char* why) noexcept {
    {
        std::scoped_lock stateLock(stateMutex_);
        auto& state = categories_[static_cast<std::size_t>(category)];
        if (state.unavailable) return;
        state.unavailable = true;
        if (category == Category::Route) counters_.unavailable = true;
        else counters_.atlasUnavailable = true;
    }
    char message[320]{};
    std::snprintf(message, sizeof(message), "%s: %s; %s for the rest of this session.",
        CategoryName(category), why, CategoryFallback(category));
    Log(true, message);
}

void Client::CountFailure(Category category, Result& result, const char* what) noexcept {
    {
        std::scoped_lock stateLock(stateMutex_);
        ++counters_.helperFailures;
    }
    auto& state = categories_[static_cast<std::size_t>(category)];
    ++state.consecutiveFailures;
    char message[256]{};
    if (state.consecutiveFailures >= MaximumConsecutiveHelperFailures) {
        std::snprintf(message, sizeof(message), "the helper failed %u times in a row (%s)",
            state.consecutiveFailures, result.stage);
        MarkUnavailable(category, message);
        return;
    }
    std::snprintf(message, sizeof(message), "%s: the helper %s (%s, failure %u); it restarts at the next request.",
        CategoryName(category), what, result.stage, state.consecutiveFailures);
    Log(true, message);
}

auto Client::Call(Category category, Kind kind, std::span<const std::uint8_t> payload,
        DWORD timeoutMilliseconds, HANDLE stopEvent, HANDLE cancelEvent) noexcept -> Result {
    Result result{};
    {
        std::scoped_lock stateLock(stateMutex_);
        if (categories_[static_cast<std::size_t>(category)].unavailable) {
            result.outcome = Outcome::Unavailable;
            return result;
        }
    }
    if (cancelEvent != nullptr && WaitForSingleObject(cancelEvent, 0U) == WAIT_OBJECT_0) {
        std::scoped_lock stateLock(stateMutex_);
        ++counters_.cancelled;
        result.outcome = Outcome::Cancelled;
        result.stage = "serve-cancelled";
        return result;
    }
    if (lock_ == nullptr) {
        result.outcome = Outcome::HelperFailed;
        result.stage = "serve-lock";
        return result;
    }
    const auto deadline = GetTickCount64() + timeoutMilliseconds;
    const HANDLE stop = stopEvent != nullptr ? stopEvent : defaultStopEvent_;
    HANDLE waits[3]{lock_, nullptr, nullptr};
    DWORD count = 1U;
    DWORD stopIndex = MAXIMUM_WAIT_OBJECTS;
    DWORD cancelIndex = MAXIMUM_WAIT_OBJECTS;
    if (stop != nullptr) {
        stopIndex = count;
        waits[count++] = stop;
    }
    if (cancelEvent != nullptr) {
        cancelIndex = count;
        waits[count++] = cancelEvent;
    }
    const DWORD wait = WaitForMultipleObjects(count, waits, FALSE, timeoutMilliseconds);
    if (wait == WAIT_OBJECT_0 + stopIndex) {
        result.outcome = Outcome::Stopped;
        return result;
    }
    if (wait == WAIT_OBJECT_0 + cancelIndex) {
        std::scoped_lock stateLock(stateMutex_);
        ++counters_.cancelled;
        result.outcome = Outcome::Cancelled;
        result.stage = "serve-cancelled";
        return result;
    }
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED_0) {
        std::scoped_lock stateLock(stateMutex_);
        ++counters_.busy;
        result.outcome = Outcome::Busy;
        result.stage = "serve-busy";
        return result;
    }
    stopEvent_ = stop;
    result = CallLocked(category, kind, payload, deadline, cancelEvent);
    stopEvent_ = nullptr;
    activeCancel_ = nullptr;
    ReleaseMutex(lock_);
    return result;
}

auto Client::CallLocked(Category category, Kind kind, std::span<const std::uint8_t> payload,
        ULONGLONG deadline, HANDLE cancelEvent) noexcept -> Result {
    Result result{};
    auto& state = categories_[static_cast<std::size_t>(category)];
    if (state.unavailable) {  // another caller gave up while this one waited
        result.outcome = Outcome::Unavailable;
        return result;
    }
    {
        std::scoped_lock stateLock(stateMutex_);
        ++counters_.requests;
    }
    if (process_ != nullptr && WaitForSingleObject(process_, 0U) == WAIT_OBJECT_0) {
        // The helper ended between requests (crash or killed from outside): start a new one now
        // instead of failing this request.
        DWORD exitCode{};
        GetExitCodeProcess(process_, &exitCode);
        Kill();
        result.stage = "serve-helper-exit";
        char what[64]{};
        std::snprintf(what, sizeof(what), "had exited (code %lu)", static_cast<unsigned long>(exitCode));
        CountFailure(category, result, what);
        if (state.unavailable) {
            result.outcome = Outcome::Unavailable;
            return result;
        }
        result = {};
    }
    if (process_ == nullptr) {
        if (!Start(result)) {
            CountFailure(category, result, "could not be started");
            if (state.unavailable) result.outcome = Outcome::Unavailable;
            return result;
        }
        // Version handshake: an older helper has no `serve` and exits.
        ResponseHeader header{};
        std::vector<std::uint8_t> body;
        const auto handshakeDeadline = GetTickCount64() + HandshakeTimeoutMilliseconds;
        exitedByItself_ = false;
        const bool answered = Exchange(Kind::Ping, {}, handshakeDeadline, header, body, result);
        const std::string_view identity(reinterpret_cast<const char*>(body.data()), body.size());
        const auto capability = identity.find(ServeCapability);
        serveVersion_ = 0U;
        if (answered && header.status == Status::Ok
            && identity.substr(0U, HelperIdentityPrefix.size()) == HelperIdentityPrefix
            && capability != std::string_view::npos) {
            for (auto at = capability + ServeCapability.size();
                    at < identity.size() && identity[at] >= '0' && identity[at] <= '9'; ++at) {
                serveVersion_ = serveVersion_ * 10U + static_cast<unsigned>(identity[at] - '0');
            }
        }
        if (serveVersion_ == 0U) {
            if (result.outcome == Outcome::Stopped) return result;
            if (!answered && !(exitedByItself_ && exitCode_ == OldHelperExitCode)) {
                // Not a helper without serve: it crashed, was killed or hung while starting.
                CountFailure(category, result, "did not answer at start");
                return result;
            }
            Kill();
            MarkUnavailable(Category::Route, "the helper has no serve mode (older helper?)");
            MarkUnavailable(Category::Atlas, "the helper has no serve mode (older helper?)");
            result = {};
            result.outcome = Outcome::Unavailable;
            return result;
        }
        try {
            Log(false, "MapSense helper: started (" + std::string(identity) + ", pid "
                + std::to_string(processId_) + ").");
        } catch (...) {
        }
    }
    if (serveVersion_ < (category == Category::Route ? RouteServeVersion : AtlasServeVersion)) {
        MarkUnavailable(category, "the helper's serve mode is too old for these requests");
        result = {};
        result.outcome = Outcome::Unavailable;
        return result;
    }

    // A stale cancel must not reach this request: the helper is idle now, so reset its event.
    if (helperCancel_ != nullptr) ResetEvent(helperCancel_);
    if (cancelEvent != nullptr && WaitForSingleObject(cancelEvent, 0U) == WAIT_OBJECT_0) {
        std::scoped_lock stateLock(stateMutex_);
        ++counters_.cancelled;
        result.outcome = Outcome::Cancelled;
        result.stage = "serve-cancelled";
        return result;
    }
    activeCancel_ = cancelEvent;
    ResponseHeader header{};
    const bool exchanged = Exchange(kind, payload, deadline, header, result.bytes, result);
    const bool cancelSent = cancelEvent != nullptr && activeCancel_ == nullptr;
    activeCancel_ = nullptr;
    if (!exchanged) {
        if (result.outcome == Outcome::HelperFailed) {
            CountFailure(category, result, "stopped");
            if (state.unavailable) result.outcome = Outcome::HelperFailed;
        }
        result.bytes.clear();
        return result;
    }
    state.consecutiveFailures = 0U;
    if (header.status == Status::Ok) {
        result.outcome = Outcome::Route;
        result.stage = "serve";
        return result;
    }
    result.outcome = Outcome::RouteFailed;
    result.stage = header.status == Status::Malformed ? "serve-malformed" : "serve-request-failed";
    result.text.assign(result.bytes.begin(), result.bytes.end());
    result.bytes.clear();
    if (cancelSent && header.status == Status::Failed && result.text == CancelledErrorName) {
        std::scoped_lock stateLock(stateMutex_);
        ++counters_.cancelled;
        result.outcome = Outcome::Cancelled;
        result.stage = "serve-cancelled";
    }
    return result;
}

auto Client::Route(const RouteRequest& request, DWORD timeoutMilliseconds) noexcept -> Result {
    return Route(request, timeoutMilliseconds, nullptr);
}

auto Client::Route(const RouteRequest& request, DWORD timeoutMilliseconds, HANDLE stopEvent) noexcept -> Result {
    std::vector<std::uint8_t> payload;
    if (!EncodeRoutePayload(request, payload)) {
        Result result{};
        result.outcome = Outcome::RouteFailed;
        result.stage = "serve-request";
        result.text = "InvalidRequestEncoding";
        return result;
    }
    auto result = Call(Category::Route, Kind::Route, payload, timeoutMilliseconds, stopEvent, nullptr);
    if (result.outcome == Outcome::RouteFailed && std::strcmp(result.stage, "serve-request-failed") == 0) {
        result.stage = "serve-route";
    }
    return result;
}

auto Client::Atlas(Kind kind, const AtlasRequest& request, DWORD timeoutMilliseconds,
        HANDLE stopEvent, HANDLE cancelEvent) noexcept -> Result {
    std::vector<std::uint8_t> payload;
    if ((kind != Kind::Labels && kind != Kind::Geometry && kind != Kind::Atlas)
        || !EncodeAtlasPayload(request, payload)) {
        Result result{};
        result.outcome = Outcome::RouteFailed;
        result.stage = "serve-request";
        result.text = "InvalidRequestEncoding";
        return result;
    }
    auto result = Call(Category::Atlas, kind, payload, timeoutMilliseconds, stopEvent, cancelEvent);
    if (result.outcome == Outcome::RouteFailed && std::strcmp(result.stage, "serve-request-failed") == 0) {
        result.stage = kind == Kind::Labels ? "serve-labels" : kind == Kind::Geometry ? "serve-geometry" : "serve-atlas";
    }
    return result;
}

void Client::Shutdown(DWORD graceMilliseconds) noexcept {
    if (process_ != nullptr && toHelper_ != nullptr && graceMilliseconds != 0U) {
        std::vector<std::uint8_t> frame;
        if (EncodeFrame(Kind::Shutdown, nextId_++, {}, frame)) {
            const HANDLE savedStop = stopEvent_;
            stopEvent_ = nullptr;  // the stop event is usually set already during shutdown
            if (Transfer(true, toHelper_, frame.data(), frame.size(), GetTickCount64() + graceMilliseconds) == Io::Ok) {
                WaitForSingleObject(process_, graceMilliseconds);
            }
            stopEvent_ = savedStop;
        }
    }
    Kill();
}

void Client::ResetAvailability() noexcept {
    std::scoped_lock stateLock(stateMutex_);
    categories_ = {};
    counters_.unavailable = false;
    counters_.atlasUnavailable = false;
}

namespace {
std::mutex SharedMutex;
unsigned SharedUsers{};
} // namespace

auto SharedClient() noexcept -> Client& {
    static Client client;
    return client;
}

void AcquireSharedClient(const std::filesystem::path& helperPath, LogFn log) noexcept {
    std::scoped_lock lock(SharedMutex);
    if (SharedUsers++ == 0U) {
        SharedClient().Configure(helperPath, nullptr, std::move(log));
        SharedClient().ResetAvailability();
    }
}

void ReleaseSharedClient(DWORD graceMilliseconds) noexcept {
    std::scoped_lock lock(SharedMutex);
    if (SharedUsers == 0U) return;
    if (--SharedUsers == 0U) SharedClient().Shutdown(graceMilliseconds);
}

} // namespace RuffnecKk::MapSense::RouteServe
