#include "gps_route_serve_client.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>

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

} // namespace

auto EncodeFrame(Kind kind, std::uint32_t id, std::span<const std::uint8_t> payload,
        std::vector<std::uint8_t>& frame) noexcept -> bool {
    try {
        frame.clear();
        frame.reserve(HeaderSize + payload.size());
        frame.insert(frame.end(), {'M', 'S', 'Q', '1'});
        PutU16(frame, ProtocolVersion);
        PutU16(frame, static_cast<std::uint16_t>(kind));
        PutU32(frame, id);
        PutU32(frame, static_cast<std::uint32_t>(payload.size()));
        frame.insert(frame.end(), payload.begin(), payload.end());
        return payload.size() <= 0xFFFFFFFFU;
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
        std::string utf8;
        for (const auto* roots : {&request.excelRoots, &request.tileRoots}) {
            for (const auto& root : *roots) {
                if (!ToUtf8(root, utf8) || utf8.size() > 0xFFFFU) return false;
                PutU16(payload, static_cast<std::uint16_t>(utf8.size()));
                payload.insert(payload.end(), utf8.begin(), utf8.end());
            }
        }
        return true;
    } catch (...) {
        return false;
    }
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

Client::~Client() {
    Shutdown(0U);
}

void Client::Configure(std::filesystem::path helperPath, HANDLE stopEvent, LogFn log) noexcept {
    helperPath_ = std::move(helperPath);
    stopEvent_ = stopEvent;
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
    for (HANDLE* handle : {&toHelper_, &fromHelper_, &process_, &ioEvent_}) {
        if (*handle != nullptr) CloseHandle(*handle);
        *handle = nullptr;
    }
    // Closing the job kills anything still inside it.
    if (job_ != nullptr) CloseHandle(job_);
    job_ = nullptr;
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
    HANDLE childErr = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit,
        OPEN_EXISTING, 0U, nullptr);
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
    const bool haveList = attributeBytes != 0U
        && InitializeProcThreadAttributeList(attributes, 1U, 0U, &attributeBytes)
        && UpdateProcThreadAttribute(attributes, 0U, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
            inherited.data(), sizeof(HANDLE) * inherited.size(), nullptr, nullptr);
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = haveList ? sizeof(startup) : sizeof(startup.StartupInfo);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = childIn;
    startup.StartupInfo.hStdOutput = childOut;
    startup.StartupInfo.hStdError = childErr;
    startup.lpAttributeList = haveList ? attributes : nullptr;
    PROCESS_INFORMATION info{};
    const DWORD flags = CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS | CREATE_SUSPENDED
        | (haveList ? EXTENDED_STARTUPINFO_PRESENT : 0U);
    const auto workingDirectory = helperPath_.parent_path();
    const BOOL created = CreateProcessW(helperPath_.c_str(), mutableCommand.data(), nullptr, nullptr, TRUE,
        flags, nullptr, workingDirectory.empty() ? nullptr : workingDirectory.c_str(),
        &startup.StartupInfo, &info);
    const DWORD createError = GetLastError();
    if (haveList) DeleteProcThreadAttributeList(attributes);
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
    const bool inJob = job_ != nullptr && AssignProcessToJobObject(job_, process_);
    if (!inJob && !jobWarningLogged_) {
        jobWarningLogged_ = true;
        Log(true, "MapSense GPS route: the route helper could not be placed in a job object; it is still stopped when MapSense unloads.");
    }
    ResumeThread(info.hThread);
    CloseHandle(info.hThread);
    ++counters_.processesStarted;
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
            const HANDLE waits[3]{ioEvent_, process_, stopEvent_};
            const DWORD count = stopEvent_ != nullptr ? 3U : 2U;
            for (;;) {
                const auto now = GetTickCount64();
                const DWORD remaining = now >= deadline ? 0U
                    : static_cast<DWORD>(std::min<ULONGLONG>(deadline - now, 0xFFFFFFFEULL));
                const DWORD wait = WaitForMultipleObjects(count, waits, FALSE, remaining);
                if (wait == WAIT_OBJECT_0) break;
                CancelIoEx(pipe, &overlapped);
                GetOverlappedResult(pipe, &overlapped, &transferred, TRUE);
                if (wait == WAIT_OBJECT_0 + 1U) return Io::HelperExit;
                if (wait == WAIT_OBJECT_0 + 2U) return Io::Stopped;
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
    Kill();
}

auto Client::Route(const RouteRequest& request, DWORD timeoutMilliseconds) noexcept -> Result {
    Result result{};
    if (unavailable_) {
        result.outcome = Outcome::Unavailable;
        return result;
    }
    ++counters_.requests;
    const auto deadline = GetTickCount64() + timeoutMilliseconds;
    if (process_ != nullptr && WaitForSingleObject(process_, 0U) == WAIT_OBJECT_0) {
        // The helper ended between requests (crash or killed from outside): start a new one now
        // instead of failing this request.
        DWORD exitCode{};
        GetExitCodeProcess(process_, &exitCode);
        char message[192]{};
        std::snprintf(message, sizeof(message),
            "MapSense GPS route: the route helper had exited (code %lu); starting it again.",
            static_cast<unsigned long>(exitCode));
        Log(true, message);
        ++counters_.helperFailures;
        Kill();
        if (++consecutiveFailures_ >= MaximumConsecutiveHelperFailures) {
            unavailable_ = true;
            counters_.unavailable = true;
            Log(true, "MapSense GPS route: the route helper keeps exiting; GPS uses one helper process per route for the rest of this session.");
            result.outcome = Outcome::Unavailable;
            return result;
        }
    }
    if (process_ == nullptr) {
        if (!Start(result)) {
            ++counters_.helperFailures;
            if (++consecutiveFailures_ >= MaximumConsecutiveHelperFailures) {
                unavailable_ = true;
                counters_.unavailable = true;
                Log(true, "MapSense GPS route: the route helper could not be started repeatedly; GPS uses one helper process per route for the rest of this session.");
            }
            return result;
        }
        // Version handshake: an older helper has no `serve` and exits.
        ResponseHeader header{};
        std::vector<std::uint8_t> body;
        const auto handshakeDeadline = GetTickCount64() + HandshakeTimeoutMilliseconds;
        const bool answered = Exchange(Kind::Ping, {}, handshakeDeadline, header, body, result);
        const std::string_view identity(reinterpret_cast<const char*>(body.data()), body.size());
        if (!answered || header.status != Status::Ok
            || identity.substr(0U, HelperIdentityPrefix.size()) != HelperIdentityPrefix
            || identity.find(ServeCapability) == std::string_view::npos) {
            if (result.outcome == Outcome::Stopped) return result;
            Kill();
            unavailable_ = true;
            counters_.unavailable = true;
            Log(true, "MapSense GPS route: the route helper has no serve mode (older helper?); GPS uses one helper process per route.");
            result = {};
            result.outcome = Outcome::Unavailable;
            return result;
        }
        try {
            Log(false, "MapSense GPS route: route helper started (" + std::string(identity) + ", pid "
                + std::to_string(processId_) + ").");
        } catch (...) {
        }
    }

    std::vector<std::uint8_t> payload;
    if (!EncodeRoutePayload(request, payload)) {
        result.outcome = Outcome::RouteFailed;
        result.stage = "serve-request";
        result.text = "InvalidRequestEncoding";
        return result;
    }
    ResponseHeader header{};
    if (!Exchange(Kind::Route, payload, deadline, header, result.bytes, result)) {
        if (result.outcome == Outcome::HelperFailed) {
            ++counters_.helperFailures;
            const bool giveUp = ++consecutiveFailures_ >= MaximumConsecutiveHelperFailures;
            char message[256]{};
            if (giveUp) {
                std::snprintf(message, sizeof(message),
                    "MapSense GPS route: the route helper failed %u times in a row (%s); GPS uses one helper process per route for the rest of this session.",
                    consecutiveFailures_, result.stage);
            } else {
                std::snprintf(message, sizeof(message),
                    "MapSense GPS route: the route helper stopped (%s, failure %u); it restarts at the next route.",
                    result.stage, consecutiveFailures_);
            }
            Log(true, message);
            if (giveUp) {
                unavailable_ = true;
                counters_.unavailable = true;
            }
        }
        result.bytes.clear();
        return result;
    }
    consecutiveFailures_ = 0U;
    if (header.status == Status::Ok) {
        result.outcome = Outcome::Route;
        result.stage = "serve";
        return result;
    }
    result.outcome = Outcome::RouteFailed;
    result.stage = header.status == Status::Malformed ? "serve-malformed" : "serve-route";
    result.text.assign(result.bytes.begin(), result.bytes.end());
    result.bytes.clear();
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
    unavailable_ = false;
    consecutiveFailures_ = 0U;
    counters_.unavailable = false;
}

} // namespace RuffnecKk::MapSense::RouteServe
