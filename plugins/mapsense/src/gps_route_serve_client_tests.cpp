// gps_route_serve_client: framing, restart and fallback. The test executable doubles as a fake
// helper: started as "<exe> serve" it speaks the serve protocol in the mode named by the
// MAPSENSE_FAKE_HELPER environment variable:
//   serve        answers ping, echoes each route payload behind "MSR2", exits on shutdown
//   route-error  answers every route with status 1 "StartBlocked"
//   crash-route  exits with code 3 when a route arrives
//   hang-route   never answers a route
//   hang-atlas   answers routes, never answers labels/geometry/atlas
//   serve1       fork.3's helper: identity "serve 1", routes only
//   old          exits with code 1 at once (a helper without `serve`)
//   no-serve     answers the ping with an identity that has no serve capability
//   die-at-start exits with code 3 at once (a crash while starting)
//   cancel       identity "serve 3"; a geometry/atlas request waits up to 1.5 s for the cancel
//                event named after its process id and answers status 1 "Cancelled" when it is set
//   slow-atlas   a "serve 2" helper (no cancel) that answers geometry/atlas after 600 ms
//   panic-route  writes a Zig-style panic line to stderr and exits with code 3 when a route arrives
//   flood-route  writes 8 MiB to stderr, ending with a marker line, then exits with code 3 when a
//                route arrives
//   noisy-serve  writes a line to stderr for every request and answers it normally
// With MAPSENSE_REAL_HELPER=<path of RuffnecKkMapSenseMapgen.exe> only the real-helper cancel
// test runs (ctest: RUFFNECKK_MAPSENSE_HELPER_EXE).
// "<exe> job-child" starts a client, prints the helper pid and exits without shutting it down.

#include "gps_route_serve_client.hpp"
#include "helper_failure_diagnostics.hpp"

#include <tlhelp32.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace RuffnecKk::MapSense::RouteServe;

int Failures{};

void Expect(bool condition, const char* what) {
    std::printf("%s %s\n", condition ? "ok  " : "FAIL", what);
    std::fflush(stdout);
    if (!condition) ++Failures;
}

auto ReadExact(HANDLE handle, void* data, DWORD size) -> bool {
    auto* bytes = static_cast<std::uint8_t*>(data);
    while (size != 0U) {
        DWORD read{};
        if (!ReadFile(handle, bytes, size, &read, nullptr) || read == 0U) return false;
        bytes += read;
        size -= read;
    }
    return true;
}

void Reply(HANDLE out, std::uint32_t id, std::uint16_t status, const void* payload, std::uint32_t size) {
    std::uint8_t header[16]{'M', 'S', 'P', '1', 1, 0,
        static_cast<std::uint8_t>(status), static_cast<std::uint8_t>(status >> 8U)};
    std::memcpy(header + 8, &id, 4U);
    std::memcpy(header + 12, &size, 4U);
    DWORD written{};
    WriteFile(out, header, 16U, &written, nullptr);
    if (size != 0U) WriteFile(out, payload, size, &written, nullptr);
}

void WriteStderr(const std::string& text) {
    DWORD written{};
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
}

auto RunFakeHelper() -> int {
    char mode[64]{};
    GetEnvironmentVariableA("MAPSENSE_FAKE_HELPER", mode, sizeof(mode));
    if (std::strcmp(mode, "old") == 0) return 1;
    if (std::strcmp(mode, "die-at-start") == 0) return 3;
    const HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    wchar_t cancelName[64]{};
    swprintf(cancelName, 64, L"Local\\RuffnecKkMapSense-cancel-%lu", static_cast<unsigned long>(GetCurrentProcessId()));
    const HANDLE cancel = std::strcmp(mode, "cancel") == 0 ? OpenEventW(SYNCHRONIZE, FALSE, cancelName) : nullptr;
    for (;;) {
        std::uint8_t header[16]{};
        if (!ReadExact(in, header, 16U)) return 0;
        std::uint16_t kind{};
        std::uint32_t id{};
        std::uint32_t length{};
        std::memcpy(&kind, header + 6, 2U);
        std::memcpy(&id, header + 8, 4U);
        std::memcpy(&length, header + 12, 4U);
        std::vector<std::uint8_t> payload(length);
        if (length != 0U && !ReadExact(in, payload.data(), length)) return 0;
        if (kind == 1U) {
            const char* identity = std::strcmp(mode, "no-serve") == 0
                ? "RuffnecKkMapSenseMapgen 1.0.2"
                : std::strcmp(mode, "serve1") == 0
                ? "RuffnecKkMapSenseMapgen 1.0.2-fork.1 serve 1"
                : std::strcmp(mode, "cancel") == 0
                    ? "RuffnecKkMapSenseMapgen 1.0.2-fork.4 serve 3"
                    : "RuffnecKkMapSenseMapgen 1.0.2-fork.2 serve 2";
            Reply(out, id, 0U, identity, static_cast<std::uint32_t>(std::strlen(identity)));
        } else if (kind == 3U) {
            Reply(out, id, 0U, nullptr, 0U);
            return 0;
        } else if (std::strcmp(mode, "route-error") == 0) {
            Reply(out, id, 1U, "StartBlocked", 12U);
        } else if (std::strcmp(mode, "crash-route") == 0) {
            ExitProcess(3U);
        } else if (std::strcmp(mode, "panic-route") == 0) {
            WriteStderr("panic: index out of bounds: index 513, len 513\n");
            ExitProcess(3U);
        } else if (std::strcmp(mode, "flood-route") == 0) {
            const std::string chunk(1'023U, 'x');
            for (unsigned count = 0U; count < 8U * 1'024U; ++count) WriteStderr(chunk + "\n");
            WriteStderr("flood-end-marker\n");
            ExitProcess(3U);
        } else if (std::strcmp(mode, "hang-route") == 0 && kind == 2U) {
            Sleep(INFINITE);
        } else if (std::strcmp(mode, "hang-atlas") == 0 && kind >= 4U) {
            Sleep(INFINITE);
        } else if (kind >= 5U && cancel != nullptr
                && WaitForSingleObject(cancel, 1'500U) == WAIT_OBJECT_0) {
            Reply(out, id, 1U, "Cancelled", 9U);
        } else if (kind >= 4U) {
            if (std::strcmp(mode, "noisy-serve") == 0) WriteStderr("noise: atlas request\n");
            if (kind >= 5U && std::strcmp(mode, "slow-atlas") == 0) Sleep(600U);
            // labels: text; geometry/atlas: u32 text length, text, binary
            const char text[] = "MS1 H 3\n";
            std::vector<std::uint8_t> body;
            if (kind == 4U) {
                body.assign(text, text + sizeof(text) - 1U);
            } else {
                const std::uint32_t textLength = sizeof(text) - 1U;
                body.resize(4U);
                std::memcpy(body.data(), &textLength, 4U);
                body.insert(body.end(), text, text + textLength);
                body.insert(body.end(), payload.begin(), payload.end());
            }
            Reply(out, id, 0U, body.data(), static_cast<std::uint32_t>(body.size()));
        } else {
            if (std::strcmp(mode, "noisy-serve") == 0) WriteStderr("noise: route request\n");
            std::vector<std::uint8_t> body{'M', 'S', 'R', '2'};
            body.insert(body.end(), payload.begin(), payload.end());
            Reply(out, id, 0U, body.data(), static_cast<std::uint32_t>(body.size()));
        }
    }
}

auto SelfPath() -> std::filesystem::path {
    wchar_t buffer[MAX_PATH]{};
    GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    return buffer;
}

auto ThreadCount() -> DWORD {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0U);
    PROCESSENTRY32W entry{.dwSize = sizeof(entry)};
    DWORD threads{};
    if (snapshot != INVALID_HANDLE_VALUE && Process32FirstW(snapshot, &entry)) {
        do {
            if (entry.th32ProcessID == GetCurrentProcessId()) threads = entry.cntThreads;
        } while (Process32NextW(snapshot, &entry));
    }
    if (snapshot != INVALID_HANDLE_VALUE) CloseHandle(snapshot);
    return threads;
}

auto IsAlive(DWORD pid) -> bool {
    const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (process == nullptr) return false;
    const bool alive = WaitForSingleObject(process, 0U) == WAIT_TIMEOUT;
    CloseHandle(process);
    return alive;
}

auto MakeRequest(std::uint32_t seed) -> RouteRequest {
    RouteRequest request{};
    request.seed = seed;
    request.difficulty = 2U;
    request.levelId = 103;
    request.fromX = 5000;
    request.fromY = 5100;
    request.toX = 5200;
    request.toY = 5300;
    request.fingerprint = 0x0123456789ABCDEFULL;
    request.excelRoots = {L"C:\\mods\\data\\global\\excel"};
    request.tileRoots = {L"C:\\mods\\data\\global\\tiles", L"D:\\tiles"};
    return request;
}

void SetMode(const char* mode) { SetEnvironmentVariableA("MAPSENSE_FAKE_HELPER", mode); }

void TestFraming() {
    std::vector<std::uint8_t> payload;
    Expect(EncodeRoutePayload(MakeRequest(7U), payload), "route payload encodes");
    const std::size_t rootBytes = std::strlen("C:\\mods\\data\\global\\excel") + std::strlen("C:\\mods\\data\\global\\tiles")
        + std::strlen("D:\\tiles");
    Expect(payload.size() == 44U + 3U * 2U + rootBytes, "route payload layout has the documented size");
    Expect(payload[0] == 7U && payload[4] == 2U && payload[40] == 1U && payload[41] == 2U, "seed, difficulty and root counts are where the helper reads them");
    std::vector<std::uint8_t> frame;
    Expect(EncodeFrame(Kind::Route, 9U, payload, frame) && frame.size() == 16U + payload.size()
            && std::memcmp(frame.data(), "MSQ1", 4U) == 0 && frame[6] == 2U && frame[8] == 9U,
        "frame header: magic, kind, id");
    const std::uint8_t good[16]{'M', 'S', 'P', '1', 1, 0, 1, 0, 5, 0, 0, 0, 3, 0, 0, 0};
    ResponseHeader header{};
    Expect(DecodeResponseHeader(good, header) && header.status == Status::Failed && header.id == 5U && header.length == 3U,
        "response header decodes");
    std::uint8_t bad[16]{};
    std::memcpy(bad, good, 16U);
    bad[4] = 2U;
    Expect(!DecodeResponseHeader(bad, header), "another protocol version is refused");
    std::memcpy(bad, good, 16U);
    bad[15] = 0x7FU;
    Expect(!DecodeResponseHeader(bad, header), "an oversized response is refused");
    RouteRequest tooMany = MakeRequest(1U);
    tooMany.excelRoots.assign(256U, std::filesystem::path(L"C:\\x"));
    Expect(!EncodeRoutePayload(tooMany, payload), "more than 255 roots are refused");
}

void TestServeAndRestart() {
    SetMode("serve");
    Client client;
    std::vector<std::string> log;
    client.Configure(SelfPath(), nullptr, [&log](bool, const std::string& message) { log.push_back(message); });
    bool allRoutes = true;
    for (std::uint32_t index = 0U; index < 50U; ++index) {
        const auto result = client.Route(MakeRequest(index), 5'000U);
        std::vector<std::uint8_t> payload;
        (void)EncodeRoutePayload(MakeRequest(index), payload);
        allRoutes = allRoutes && result.outcome == Outcome::Route && result.bytes.size() == payload.size() + 4U
            && std::memcmp(result.bytes.data() + 4, payload.data(), payload.size()) == 0;
    }
    Expect(allRoutes, "50 routes answered with the right bytes");
    Expect(client.GetCounters().processesStarted == 1U, "one helper process for 50 routes");

    // Killed from outside between requests: the next request starts a new helper and succeeds.
    const DWORD pid = client.HelperProcessId();
    const HANDLE helper = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
    TerminateProcess(helper, 9U);
    WaitForSingleObject(helper, 5'000U);
    CloseHandle(helper);
    const auto afterKill = client.Route(MakeRequest(99U), 5'000U);
    Expect(afterKill.outcome == Outcome::Route, "a request after the helper was killed succeeds");
    Expect(client.GetCounters().processesStarted == 2U && client.HelperProcessId() != pid, "a new helper was started");

    // Handles and threads do not grow over 1000 requests.
    (void)client.Route(MakeRequest(1U), 5'000U);
    // Windows reports the real handle count; judge by it. Wine does not implement
    // GetProcessHandleCount (it fails or reports 0): there a freshly created handle's value is the
    // proxy, since Wine reuses the lowest free slot and a leak pushes it up. Real Windows does not
    // hand out the lowest free slot, so the proxy is not used there.
    const auto probe = [] {
        const HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        const auto value = reinterpret_cast<std::uintptr_t>(event);
        CloseHandle(event);
        DWORD count{};
        if (!GetProcessHandleCount(GetCurrentProcess(), &count)) count = 0U;
        return std::pair{value, count};
    };
    const auto handlesBefore = probe();
    const auto threadsBefore = ThreadCount();
    bool steady = true;
    for (std::uint32_t index = 0U; index < 1'000U; ++index) {
        steady = steady && client.Route(MakeRequest(index), 5'000U).outcome == Outcome::Route;
    }
    const auto handlesAfter = probe();
    const auto threadsAfter = ThreadCount();
    std::printf("next handle value %#llx -> %#llx, handle count %lu -> %lu, threads %lu -> %lu over 1000 requests\n",
        static_cast<unsigned long long>(handlesBefore.first), static_cast<unsigned long long>(handlesAfter.first),
        static_cast<unsigned long>(handlesBefore.second), static_cast<unsigned long>(handlesAfter.second),
        static_cast<unsigned long>(threadsBefore), static_cast<unsigned long>(threadsAfter));
    Expect(steady, "1000 more routes answered");
    const bool haveCount = handlesBefore.second != 0U && handlesAfter.second != 0U;
    const bool handlesSteady = haveCount ? handlesAfter.second <= handlesBefore.second + 2U
                                         : handlesAfter.first <= handlesBefore.first + 8U;
    Expect(handlesSteady && threadsAfter <= threadsBefore, "no handle or thread growth");
    Expect(client.GetCounters().processesStarted == 2U, "still the same helper");

    // Clean shutdown: the helper exits by itself on the shutdown request.
    const DWORD last = client.HelperProcessId();
    client.Shutdown(2'000U);
    Expect(!IsAlive(last), "shutdown ends the helper");
}

void TestRouteErrorKeepsHelper() {
    SetMode("route-error");
    Client client;
    client.Configure(SelfPath(), nullptr, {});
    const auto first = client.Route(MakeRequest(1U), 5'000U);
    const auto second = client.Route(MakeRequest(2U), 5'000U);
    Expect(first.outcome == Outcome::RouteFailed && first.text == "StartBlocked", "a route error is reported with its name");
    Expect(second.outcome == Outcome::RouteFailed && client.GetCounters().processesStarted == 1U
            && client.GetCounters().helperFailures == 0U, "route errors do not restart the helper");
    client.Shutdown();
}

void TestCrashFallback() {
    SetMode("crash-route");
    Client client;
    std::vector<std::string> log;
    client.Configure(SelfPath(), nullptr, [&log](bool warning, const std::string& message) {
        if (warning) log.push_back(message);
    });
    const auto a = client.Route(MakeRequest(1U), 5'000U);
    const auto b = client.Route(MakeRequest(2U), 5'000U);
    const auto c = client.Route(MakeRequest(3U), 5'000U);
    const auto d = client.Route(MakeRequest(4U), 5'000U);
    Expect(a.outcome == Outcome::HelperFailed && b.outcome == Outcome::HelperFailed && c.outcome == Outcome::HelperFailed,
        "a crashing helper fails each request and is restarted");
    Expect(client.GetCounters().processesStarted == 3U, "restarted for each request");
    Expect(d.outcome == Outcome::Unavailable && client.GetCounters().unavailable, "after 3 failures in a row the one-shot path takes over");
    Expect(log.size() == 3U, "one log line per failure, none per later request");
    Expect(!client.GetCounters().atlasUnavailable, "route failures leave label/atlas requests on serve");
}

void TestHelperStderrInFailureLine() {
    SetMode("panic-route");
    Client client;
    client.Configure(SelfPath(), nullptr, {});
    const auto result = client.Route(MakeRequest(1U), 5'000U);
    Expect(result.outcome == Outcome::HelperFailed && std::string_view(result.stage) == "serve-helper-exit",
        "a helper that panics ends the request with serve-helper-exit");
    Expect(result.helperStderr.find("panic: index out of bounds: index 513, len 513") != std::string::npos,
        "the result carries what the helper wrote to stderr");
    const auto line = RuffnecKk::MapSense::Detail::FormatHelperFailure({
        .stage = result.stage, .windowsError = result.windowsError, .command = "serve",
        .output = HelperFailureOutput(result)});
    Expect(line.find("stage=serve-helper-exit") != std::string::npos
            && line.find("output=[panic: index out of bounds: index 513, len 513") != std::string::npos,
        "the serve-helper-exit failure line's output=[...] holds the helper's stderr");
    client.Shutdown();
}

void TestHelperStderrIsBounded() {
    SetMode("flood-route");
    Client client;
    client.Configure(SelfPath(), nullptr, {});
    const auto started = GetTickCount64();
    const auto result = client.Route(MakeRequest(1U), 20'000U);
    const auto elapsed = GetTickCount64() - started;
    Expect(result.outcome == Outcome::HelperFailed && std::string_view(result.stage) == "serve-helper-exit",
        "a helper flooding stderr is not blocked by it and ends with serve-helper-exit");
    Expect(elapsed < 10'000U, "the flood is drained, not waited out until the request deadline");
    Expect(result.helperStderr.size() <= MaximumHelperStderrBytes + 64U,
        "the captured stderr stays within its bound after an 8 MiB flood");
    Expect(result.helperStderr.find("flood-end-marker") != std::string::npos,
        "the captured stderr keeps the end of the flood");
    const auto line = RuffnecKk::MapSense::Detail::FormatHelperFailure({
        .stage = result.stage, .command = "serve", .output = HelperFailureOutput(result)});
    Expect(line.size() < 4'000U, "the failure line stays short");
    StderrCapture capture;
    const std::string block(10'000U, 'y');
    for (unsigned count = 0U; count < 1'000U; ++count) capture.Append(block.data(), block.size());
    Expect(capture.Text().size() <= MaximumHelperStderrBytes + 64U, "the capture itself never grows past its bound");
    client.Shutdown();
}

auto WINAPI BlockedReader(void* pipe) -> DWORD {
    char byte{};
    DWORD read{};
    ReadFile(static_cast<HANDLE>(pipe), &byte, 1U, &read, nullptr);
    return 0U;
}

struct DeafReaderState {
    HANDLE release;
    HANDLE pipe;
};

// A reader that never sits in an I/O call, so a cancel cannot reach it.
auto WINAPI DeafReader(void* state) -> DWORD {
    const auto* shared = static_cast<DeafReaderState*>(state);
    WaitForSingleObject(shared->release, INFINITE);
    return 0U;
}

auto HandleIsOpen(HANDLE handle) -> bool {
    DWORD flags{};
    return GetHandleInformation(handle, &flags) != FALSE;
}

void TestStderrReaderIsJoinedOrLeaked() {
    // The write end stays open past the helper: the blocked reader is cancelled and joined, and the
    // read end is closed.
    HANDLE read{};
    HANDLE write{};
    Expect(CreatePipe(&read, &write, nullptr, 0U) != FALSE, "a pipe for the reader test");
    HANDLE thread = CreateThread(nullptr, 0U, &BlockedReader, read, 0U, nullptr);
    HANDLE pipe = read;
    const HANDLE readValue = read;
    const auto started = GetTickCount64();
    Expect(StopStderrReaderThread(thread, pipe), "a reader blocked on an open write end is cancelled and joined");
    Expect(GetTickCount64() - started < 3'000U, "the join is bounded");
    Expect(thread == nullptr && pipe == nullptr && !HandleIsOpen(readValue),
        "after a join the thread handle and the read end are closed");
    CloseHandle(write);

    // A reader that survives every cancel keeps its handle: the read end is leaked, not closed, so
    // its value cannot be reused under the running reader.
    HANDLE read2{};
    HANDLE write2{};
    Expect(CreatePipe(&read2, &write2, nullptr, 0U) != FALSE, "a second pipe for the reader test");
    DeafReaderState state{CreateEventW(nullptr, TRUE, FALSE, nullptr), read2};
    HANDLE deaf = CreateThread(nullptr, 0U, &DeafReader, &state, 0U, nullptr);
    HANDLE deafThread = nullptr;
    Expect(DuplicateHandle(GetCurrentProcess(), deaf, GetCurrentProcess(), &deafThread, SYNCHRONIZE, FALSE, 0U) != FALSE,
        "a second handle to watch the reader");
    HANDLE pipe2 = read2;
    Expect(!StopStderrReaderThread(deaf, pipe2), "a reader that ignores the cancel is reported as still running");
    Expect(deaf == nullptr && pipe2 == nullptr, "the owner's handles are cleared either way");
    Expect(HandleIsOpen(read2), "the read end of a still-running reader is leaked, not closed");
    Expect(WaitForSingleObject(deafThread, 0U) == WAIT_TIMEOUT, "the reader is still running");
    SetEvent(state.release);
    WaitForSingleObject(deafThread, 5'000U);
    CloseHandle(deafThread);
    CloseHandle(state.release);
    CloseHandle(read2);
    CloseHandle(write2);
}

void TestNormalSessionLogsNothingNew() {
    SetMode("noisy-serve");
    Client client;
    std::vector<std::string> log;
    client.Configure(SelfPath(), nullptr, [&log](bool warning, const std::string& message) {
        log.push_back(std::string(warning ? "W " : "I ") + message);
    });
    bool allAnswered = true;
    bool silent = true;
    for (std::uint32_t index = 0U; index < 20U; ++index) {
        const auto result = client.Route(MakeRequest(index), 5'000U);
        allAnswered = allAnswered && result.outcome == Outcome::Route;
        silent = silent && result.helperStderr.empty();
    }
    AtlasRequest atlas{};
    atlas.seed = 1U;
    atlas.act = 2;
    const auto labels = client.Atlas(Kind::Labels, atlas, 5'000U, nullptr);
    allAnswered = allAnswered && labels.outcome == Outcome::Route;
    silent = silent && labels.helperStderr.empty();
    Expect(allAnswered, "a helper that writes to stderr while answering still answers");
    Expect(silent, "a successful request carries no stderr");
    Expect(log.size() == 1U && log.front().rfind("I MapSense helper: started", 0U) == 0U,
        "a normal session logs only the start line, as before");
    client.Shutdown();
}

void TestOldHelper() {
    SetMode("old");
    Client client;
    std::vector<std::string> log;
    client.Configure(SelfPath(), nullptr, [&log](bool warning, const std::string& message) {
        if (warning) log.push_back(message);
    });
    const auto first = client.Route(MakeRequest(1U), 5'000U);
    const auto second = client.Route(MakeRequest(2U), 5'000U);
    Expect(first.outcome == Outcome::Unavailable && second.outcome == Outcome::Unavailable,
        "a helper without serve means the one-shot path");
    AtlasRequest atlas{};
    atlas.seed = 1U;
    atlas.act = 2;
    Expect(client.Atlas(Kind::Labels, atlas, 5'000U, nullptr).outcome == Outcome::Unavailable,
        "... for label requests too");
    Expect(client.GetCounters().processesStarted == 1U && log.size() == 2U, "tried once, one line per category");

    // The other way to be an old helper: it answers, without the serve capability.
    SetMode("no-serve");
    Client answering;
    answering.Configure(SelfPath(), nullptr, {});
    Expect(answering.Route(MakeRequest(1U), 5'000U).outcome == Outcome::Unavailable
        && answering.Route(MakeRequest(2U), 5'000U).outcome == Outcome::Unavailable
        && answering.GetCounters().processesStarted == 1U && answering.GetCounters().atlasUnavailable,
        "a helper that answers without the serve capability means the one-shot path, tried once");
}

void TestStartFailureIsRetried() {
    // A helper that dies while starting is not an old helper: the next request starts it again.
    SetMode("die-at-start");
    Client client;
    std::vector<std::string> log;
    client.Configure(SelfPath(), nullptr, [&log](bool warning, const std::string& message) {
        if (warning) log.push_back(message);
    });
    const auto died = client.Route(MakeRequest(1U), 5'000U);
    Expect(died.outcome == Outcome::HelperFailed && !client.GetCounters().unavailable
        && !client.GetCounters().atlasUnavailable, "a helper that dies at start fails that request only");
    Expect(log.size() == 1U && log.front().find("did not answer at start") != std::string::npos,
        "and is logged as a start failure, not as an old helper");
    SetMode("serve");
    Expect(client.Route(MakeRequest(2U), 5'000U).outcome == Outcome::Route
        && client.GetCounters().processesStarted == 2U, "the next request starts a helper and is answered");
    Expect(client.Route(MakeRequest(3U), 5'000U).outcome == Outcome::Route, "serve stays on");
    client.Shutdown();

    // Three in a row are still the limit.
    SetMode("die-at-start");
    Client failing;
    failing.Configure(SelfPath(), nullptr, {});
    const auto a = failing.Route(MakeRequest(1U), 5'000U);
    const auto b = failing.Route(MakeRequest(2U), 5'000U);
    const auto c = failing.Route(MakeRequest(3U), 5'000U);
    const auto d = failing.Route(MakeRequest(4U), 5'000U);
    Expect(a.outcome == Outcome::HelperFailed && b.outcome == Outcome::HelperFailed && d.outcome == Outcome::Unavailable
        && (c.outcome == Outcome::HelperFailed || c.outcome == Outcome::Unavailable)
        && failing.GetCounters().processesStarted == 3U && failing.GetCounters().unavailable
        && !failing.GetCounters().atlasUnavailable,
        "three start failures in a row turn that category to the one-shot path");
}

void TestTimeoutAndStop() {
    SetMode("hang-route");
    Client client;
    client.Configure(SelfPath(), nullptr, {});
    const auto started = GetTickCount64();
    const auto result = client.Route(MakeRequest(1U), 400U);
    const auto elapsed = GetTickCount64() - started;
    Expect(result.outcome == Outcome::HelperFailed && std::strcmp(result.stage, "serve-timeout") == 0, "a hanging helper times out");
    Expect(elapsed < 3'000U, "the timeout is honoured");

    const HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    Client stopped;
    stopped.Configure(SelfPath(), stop, {});
    (void)stopped.Route(MakeRequest(1U), 400U);  // starts the helper, times out
    struct Arg { HANDLE stop; } arg{stop};
    const HANDLE setter = CreateThread(nullptr, 0U, [](void* p) -> DWORD {
        Sleep(200U);
        SetEvent(static_cast<Arg*>(p)->stop);
        return 0U;
    }, &arg, 0U, nullptr);
    const auto stopResult = stopped.Route(MakeRequest(2U), 10'000U);
    WaitForSingleObject(setter, INFINITE);
    CloseHandle(setter);
    Expect(stopResult.outcome == Outcome::Stopped, "the stop event ends a wait");
    CloseHandle(stop);
}

void TestAtlasAndSharing() {
    SetMode("serve");
    Client client;
    client.Configure(SelfPath(), nullptr, {});
    AtlasRequest atlas{};
    atlas.seed = 1786498217U;
    atlas.difficulty = 2U;
    atlas.act = 3;
    atlas.levelId = 103;
    atlas.excelRoots = {L"C:\\mods\\..\\mods\\data\\global\\excel"};
    const auto labels = client.Atlas(Kind::Labels, atlas, 5'000U, nullptr);
    Expect(labels.outcome == Outcome::Route && std::string(labels.bytes.begin(), labels.bytes.end()) == "MS1 H 3\n",
        "a labels request returns the helper's text");
    const auto geometry = client.Atlas(Kind::Atlas, atlas, 5'000U, nullptr);
    std::string text;
    std::vector<std::uint8_t> binary;
    std::vector<std::uint8_t> payload;
    (void)EncodeAtlasPayload(atlas, payload);
    Expect(geometry.outcome == Outcome::Route && SplitAtlasResponse(geometry.bytes, text, binary)
            && text == "MS1 H 3\n" && binary == payload, "an atlas response splits into text and bytes");
    Expect(payload.size() == 20U + 2U + std::strlen("C:\\mods\\data\\global\\excel"),
        "roots are sent in normal form (same spelling as routes)");
    const auto route = client.Route(MakeRequest(1U), 5'000U);
    Expect(route.outcome == Outcome::Route && client.GetCounters().processesStarted == 1U,
        "routes and atlas requests share one helper");
    client.Shutdown();

    SetMode("serve1");
    Client older;
    older.Configure(SelfPath(), nullptr, {});
    Expect(older.Route(MakeRequest(1U), 5'000U).outcome == Outcome::Route, "fork.3's helper still serves routes");
    Expect(older.Atlas(Kind::Labels, atlas, 5'000U, nullptr).outcome == Outcome::Unavailable
            && older.GetCounters().atlasUnavailable && !older.GetCounters().unavailable,
        "... and label requests fall back to one-shot alone");
    older.Shutdown();

    // A hung label request holds the helper: a route waits at most its own deadline (Busy) and
    // the helper is not killed for it; the label request then times out and the helper restarts.
    SetMode("hang-atlas");
    Client shared;
    shared.Configure(SelfPath(), nullptr, {});
    (void)shared.Route(MakeRequest(1U), 5'000U);
    struct Arg { Client* client; AtlasRequest* atlas; Result result; } arg{&shared, &atlas, {}};
    const HANDLE labelThread = CreateThread(nullptr, 0U, [](void* p) -> DWORD {
        auto* const a = static_cast<Arg*>(p);
        a->result = a->client->Atlas(Kind::Geometry, *a->atlas, 1'500U, nullptr);
        return 0U;
    }, &arg, 0U, nullptr);
    Sleep(200U);
    const auto started = GetTickCount64();
    const auto busy = shared.Route(MakeRequest(2U), 400U);
    const auto waited = GetTickCount64() - started;
    WaitForSingleObject(labelThread, INFINITE);
    CloseHandle(labelThread);
    Expect(busy.outcome == Outcome::Busy && waited < 1'000U, "a route never waits past its own deadline");
    Expect(arg.result.outcome == Outcome::HelperFailed && std::strcmp(arg.result.stage, "serve-timeout") == 0,
        "the hung label request times out");
    Expect(shared.Route(MakeRequest(3U), 5'000U).outcome == Outcome::Route && shared.GetCounters().processesStarted == 2U,
        "the next route gets a fresh helper");
    shared.Shutdown();
}

struct CancelAfter final {
    HANDLE event{};
    DWORD delay{};
    HANDLE thread{};

    void Start() {
        thread = CreateThread(nullptr, 0U, [](void* p) -> DWORD {
            auto* const self = static_cast<CancelAfter*>(p);
            Sleep(self->delay);
            SetEvent(self->event);
            return 0U;
        }, this, 0U, nullptr);
    }
    void Join() {
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    }
};

void TestCancel() {
    AtlasRequest atlas{};
    atlas.seed = 1786498217U;
    atlas.difficulty = 2U;
    atlas.act = 3;
    atlas.levelId = 103;
    const HANDLE cancel = CreateEventW(nullptr, TRUE, FALSE, nullptr);

    SetMode("cancel");
    Client client;
    client.Configure(SelfPath(), nullptr, {});
    SetEvent(cancel);
    Expect(client.Atlas(Kind::Atlas, atlas, 5'000U, nullptr, cancel).outcome == Outcome::Cancelled
        && client.GetCounters().processesStarted == 0U, "a request cancelled before it is sent does not touch the helper");
    ResetEvent(cancel);

    Expect(client.Route(MakeRequest(1U), 5'000U).outcome == Outcome::Route, "the helper with cancel serves routes");
    const DWORD pid = client.HelperProcessId();
    CancelAfter later{cancel, 200U};
    later.Start();
    auto started = GetTickCount64();
    const auto cancelled = client.Atlas(Kind::Atlas, atlas, 5'000U, nullptr, cancel);
    auto elapsed = GetTickCount64() - started;
    later.Join();
    Expect(cancelled.outcome == Outcome::Cancelled && cancelled.bytes.empty(), "a cancel in flight ends the request as Cancelled");
    Expect(elapsed >= 150U && elapsed < 1'200U, "the helper stopped when it was told, not at its own end");
    Expect(client.GetCounters().cancelled == 2U && client.GetCounters().helperFailures == 0U,
        "a cancel is not a helper failure");
    ResetEvent(cancel);
    const auto labels = client.Atlas(Kind::Labels, atlas, 5'000U, nullptr, cancel);
    Expect(labels.outcome == Outcome::Route && std::string(labels.bytes.begin(), labels.bytes.end()) == "MS1 H 3\n",
        "the next request gets its own answer");
    // The helper's event was reset: a request without a cancel is not stopped by the old one.
    started = GetTickCount64();
    const auto geometry = client.Atlas(Kind::Geometry, atlas, 5'000U, nullptr);
    elapsed = GetTickCount64() - started;
    Expect(geometry.outcome == Outcome::Route && elapsed >= 1'400U, "an earlier cancel does not reach a later request");
    Expect(client.Route(MakeRequest(2U), 5'000U).outcome == Outcome::Route
        && client.HelperProcessId() == pid && client.GetCounters().processesStarted == 1U,
        "the same helper serves on after a cancel");
    client.Shutdown();

    // A helper without cancel ("serve 2"): the request runs to its end and is answered.
    SetMode("slow-atlas");
    Client older;
    older.Configure(SelfPath(), nullptr, {});
    CancelAfter early{cancel, 100U};
    early.Start();
    started = GetTickCount64();
    const auto finished = older.Atlas(Kind::Geometry, atlas, 5'000U, nullptr, cancel);
    elapsed = GetTickCount64() - started;
    early.Join();
    Expect(finished.outcome == Outcome::Route && elapsed >= 550U, "an older helper finishes a cancelled request");
    Expect(older.Route(MakeRequest(3U), 5'000U).outcome == Outcome::Route && older.GetCounters().processesStarted == 1U
        && older.GetCounters().helperFailures == 0U, "and keeps serving");
    older.Shutdown();
    CloseHandle(cancel);
}

// The real helper: a cancel in the middle of an atlas generation is answered early, the helper
// keeps serving, and what it generates afterwards equals a fresh helper's output.
auto RunRealHelperTest(const std::filesystem::path& helper) -> int {
    const auto request = [](std::uint32_t seed) {
        AtlasRequest atlas{};
        atlas.seed = seed;
        atlas.difficulty = 2U;
        atlas.act = 0;
        atlas.levelId = 1;
        return atlas;
    };
    const HANDLE cancel = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    Client client;
    client.Configure(helper, nullptr, [](bool, const std::string& message) { std::printf("     %s\n", message.c_str()); });
    auto started = GetTickCount64();
    const auto first = client.Atlas(Kind::Atlas, request(1786498217U), 60'000U, nullptr, cancel);
    const auto cold = GetTickCount64() - started;
    Expect(first.outcome == Outcome::Route && !first.bytes.empty(), "the real helper answers an atlas request");
    const DWORD pid = client.HelperProcessId();
    started = GetTickCount64();
    const auto second = client.Atlas(Kind::Atlas, request(777U), 60'000U, nullptr, cancel);
    const auto warm = GetTickCount64() - started;
    Expect(second.outcome == Outcome::Route, "a second seed is answered");
    auto route = MakeRequest(1786498217U);
    route.levelId = 2;
    route.excelRoots.clear();
    route.tileRoots.clear();
    started = GetTickCount64();
    const auto routeBefore = client.Route(route, 60'000U);
    const auto routeCold = GetTickCount64() - started;

    Result cancelled{};
    ULONGLONG cancelledAfter{};
    DWORD delay = warm > 8U ? static_cast<DWORD>(warm / 4U) : 2U;
    for (std::uint32_t attempt = 0U; attempt < 6U; ++attempt) {
        ResetEvent(cancel);
        CancelAfter later{cancel, delay};
        later.Start();
        started = GetTickCount64();
        cancelled = client.Atlas(Kind::Atlas, request(5000U + attempt), 60'000U, nullptr, cancel);
        cancelledAfter = GetTickCount64() - started;
        later.Join();
        if (cancelled.outcome == Outcome::Cancelled) break;
        delay = delay > 2U ? delay / 2U : 1U;
    }
    ResetEvent(cancel);
    Expect(cancelled.outcome == Outcome::Cancelled, "a cancel in the middle of a generation is answered Cancelled");
    Expect(cancelledAfter < warm, "the cancelled request ended before a full generation's time");
    Expect(client.HelperProcessId() == pid && client.GetCounters().processesStarted == 1U
        && client.GetCounters().helperFailures == 0U, "the helper was not restarted");

    // Cancels at points spread over a whole generation, for all three kinds: each ends either
    // Cancelled or answered, and the helper stays the same one.
    unsigned spreadCancelled{};
    bool spreadSound = true;
    for (std::uint32_t step = 1U; step <= 12U; ++step) {
        ResetEvent(cancel);
        CancelAfter later{cancel, static_cast<DWORD>(warm * step / 13U)};
        later.Start();
        const auto kind = step % 3U == 0U ? Kind::Labels : step % 3U == 1U ? Kind::Atlas : Kind::Geometry;
        const auto result = client.Atlas(kind, request(9000U + step), 60'000U, nullptr, cancel);
        later.Join();
        if (result.outcome == Outcome::Cancelled) ++spreadCancelled;
        else if (result.outcome != Outcome::Route) spreadSound = false;
    }
    ResetEvent(cancel);
    Expect(spreadSound && spreadCancelled != 0U && client.HelperProcessId() == pid,
        "12 cancels spread over the generation each end Cancelled or answered");
    std::printf("     %u of 12 spread cancels ended Cancelled\n", spreadCancelled);

    started = GetTickCount64();
    const auto routeAfter = client.Route(route, 60'000U);
    const auto routeWarm = GetTickCount64() - started;
    Expect(routeAfter.outcome == routeBefore.outcome && routeAfter.text == routeBefore.text
        && routeAfter.bytes == routeBefore.bytes, "a route is answered as before the cancel");
    Expect(routeWarm < routeCold, "the route environment was kept (the repeat is faster than the first)");

    const auto again = client.Atlas(Kind::Atlas, request(777U), 60'000U, nullptr, cancel);
    const auto third = client.Atlas(Kind::Atlas, request(5000U), 60'000U, nullptr, cancel);
    const auto labels = client.Atlas(Kind::Labels, request(5000U), 60'000U, nullptr, cancel);
    Client fresh;
    fresh.Configure(helper, nullptr, {});
    const auto freshThird = fresh.Atlas(Kind::Atlas, request(5000U), 60'000U, nullptr);
    const auto freshLabels = fresh.Atlas(Kind::Labels, request(5000U), 60'000U, nullptr);
    // The text ends in a timing line; compare the MSA1 bytes and the text without its last line.
    const auto split = [](const Result& result, std::string& text, std::vector<std::uint8_t>& binary) {
        if (!SplitAtlasResponse(result.bytes, text, binary)) return false;
        const auto cut = text.rfind("MS1 Z");
        if (cut != std::string::npos) text.resize(cut);
        return true;
    };
    std::string textA, textB;
    std::vector<std::uint8_t> binaryA, binaryB;
    Expect(again.outcome == Outcome::Route && split(again, textA, binaryA) && split(second, textB, binaryB)
        && textA == textB && binaryA == binaryB && !binaryA.empty(),
        "an earlier seed is generated again with the same bytes after the cancel");
    Expect(third.outcome == Outcome::Route && freshThird.outcome == Outcome::Route
        && split(third, textA, binaryA) && split(freshThird, textB, binaryB)
        && textA == textB && binaryA == binaryB && !binaryA.empty(),
        "the cancelled seed, generated again, equals a fresh helper's output");
    const auto withoutTiming = [](const Result& result) {
        std::string text(result.bytes.begin(), result.bytes.end());
        const auto cut = text.rfind("MS1 Z");
        if (cut != std::string::npos) text.resize(cut);
        return text;
    };
    Expect(labels.outcome == Outcome::Route && freshLabels.outcome == Outcome::Route
        && withoutTiming(labels) == withoutTiming(freshLabels) && !withoutTiming(labels).empty(),
        "labels after the cancel equal a fresh helper's");
    std::printf("     atlas cold %llu ms, warm %llu ms, cancelled after %llu ms (cancel sent at %lu ms); route first %llu ms, repeat %llu ms\n",
        static_cast<unsigned long long>(cold), static_cast<unsigned long long>(warm),
        static_cast<unsigned long long>(cancelledAfter), static_cast<unsigned long>(delay),
        static_cast<unsigned long long>(routeCold), static_cast<unsigned long long>(routeWarm));
    client.Shutdown();
    fresh.Shutdown();
    CloseHandle(cancel);
    std::printf("%s (%d failures)\n", Failures == 0 ? "PASS" : "FAILED", Failures);
    return Failures == 0 ? 0 : 1;
}

void TestJobKillsHelper() {
    // A child process owns a client and exits without shutting it down.
    wchar_t command[MAX_PATH + 32]{};
    swprintf(command, MAX_PATH + 32, L"\"%ls\" job-child", SelfPath().c_str());
    SECURITY_ATTRIBUTES inherit{.nLength = sizeof(inherit), .lpSecurityDescriptor = nullptr, .bInheritHandle = TRUE};
    HANDLE readPipe{};
    HANDLE writePipe{};
    CreatePipe(&readPipe, &writePipe, &inherit, 0U);
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0U);
    STARTUPINFOW startup{.cb = sizeof(startup)};
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = writePipe;
    startup.hStdError = writePipe;
    PROCESS_INFORMATION info{};
    SetMode("serve");
    const bool created = CreateProcessW(nullptr, command, nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info);
    CloseHandle(writePipe);
    char text[64]{};
    DWORD read{};
    if (created) {
        ReadFile(readPipe, text, sizeof(text) - 1U, &read, nullptr);
        WaitForSingleObject(info.hProcess, 10'000U);
        CloseHandle(info.hThread);
        CloseHandle(info.hProcess);
    }
    CloseHandle(readPipe);
    const DWORD helperPid = static_cast<DWORD>(std::strtoul(text, nullptr, 10));
    bool gone = false;
    for (int attempt = 0; attempt < 40 && helperPid != 0U; ++attempt) {
        if (!IsAlive(helperPid)) {
            gone = true;
            break;
        }
        Sleep(50U);
    }
    Expect(helperPid != 0U, "the child started a helper");
    Expect(gone, "the helper ends when the process that owns it ends (job object)");
}

auto RunJobChild() -> int {
    Client client;
    client.Configure(SelfPath(), nullptr, {});
    const auto result = client.Route(MakeRequest(1U), 5'000U);
    std::printf("%lu\n", static_cast<unsigned long>(client.HelperProcessId()));
    std::fflush(stdout);
    // Exit without Shutdown and without running destructors.
    TerminateProcess(GetCurrentProcess(), result.outcome == Outcome::Route ? 0U : 1U);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc >= 2 && std::strcmp(argv[1], "serve") == 0) return RunFakeHelper();
    if (argc >= 2 && std::strcmp(argv[1], "job-child") == 0) return RunJobChild();
    wchar_t realHelper[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"MAPSENSE_REAL_HELPER", realHelper, MAX_PATH) != 0U) {
        return RunRealHelperTest(realHelper);
    }
    TestFraming();
    TestServeAndRestart();
    TestRouteErrorKeepsHelper();
    TestCrashFallback();
    TestHelperStderrInFailureLine();
    TestHelperStderrIsBounded();
    TestStderrReaderIsJoinedOrLeaked();
    TestNormalSessionLogsNothingNew();
    TestOldHelper();
    TestStartFailureIsRetried();
    TestTimeoutAndStop();
    TestAtlasAndSharing();
    TestCancel();
    TestJobKillsHelper();
    std::printf("%s (%d failures)\n", Failures == 0 ? "PASS" : "FAILED", Failures);
    return Failures == 0 ? 0 : 1;
}
