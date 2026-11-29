#pragma once

// Client for `RuffnecKkMapSenseMapgen.exe serve` (MapSense Fork stage 3): one long-lived helper per
// session instead of one process per GPS replan.
//
// The helper starts on the first route request, inside a job object that kills it when the job
// handle closes, so it never outlives the game. Requests and responses are framed (see
// mapgen/src/main.zig, "serve") over two overlapped named pipes. All waiting happens on the
// calling (route worker) thread and wakes only for I/O, helper exit, the stop event or the request
// deadline; there is no polling and no timer.
//
// A helper that dies or times out is killed and started again at the next request. After
// MaximumConsecutiveHelperFailures failures in a row, or when the helper does not answer the
// version handshake (an older helper without `serve`), the client reports Unavailable for the rest
// of its life and the caller uses the one-shot helper path instead.

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace RuffnecKk::MapSense::RouteServe {

inline constexpr std::uint16_t ProtocolVersion = 1U;
inline constexpr std::size_t HeaderSize = 16U;
inline constexpr std::uint32_t MaximumResponsePayload = 4U * 1'024U * 1'024U;
inline constexpr unsigned MaximumConsecutiveHelperFailures = 3U;
inline constexpr DWORD HandshakeTimeoutMilliseconds = 10'000U;
inline constexpr std::string_view HelperIdentityPrefix = "RuffnecKkMapSenseMapgen ";
inline constexpr std::string_view ServeCapability = " serve 1";

enum class Kind : std::uint16_t { Ping = 1U, Route = 2U, Shutdown = 3U };
enum class Status : std::uint16_t { Ok = 0U, Failed = 1U, Malformed = 2U };

struct RouteRequest final {
    std::uint32_t seed{};
    std::uint32_t difficulty{};
    std::int32_t levelId{};
    std::int32_t fromX{};
    std::int32_t fromY{};
    std::int32_t toX{};
    std::int32_t toY{};
    bool teleport{};
    bool follow{true};
    std::uint64_t fingerprint{};
    std::vector<std::filesystem::path> excelRoots;
    std::vector<std::filesystem::path> tileRoots;
};

struct ResponseHeader final {
    Status status{};
    std::uint32_t id{};
    std::uint32_t length{};
};

// Framing, shared by the client and the tests.
[[nodiscard]] auto EncodeFrame(Kind kind, std::uint32_t id, std::span<const std::uint8_t> payload,
    std::vector<std::uint8_t>& frame) noexcept -> bool;
[[nodiscard]] auto EncodeRoutePayload(const RouteRequest& request,
    std::vector<std::uint8_t>& payload) noexcept -> bool;
[[nodiscard]] auto DecodeResponseHeader(std::span<const std::uint8_t> bytes,
    ResponseHeader& header) noexcept -> bool;

enum class Outcome {
    Route,          // bytes holds the MSR artifact
    RouteFailed,    // the helper answered with an error (no route); text holds its error name
    HelperFailed,   // helper died, timed out or broke the protocol; it restarts at the next request
    Unavailable,    // serve mode is off for this client: use the one-shot path
    Stopped,        // the stop event was set
};

struct Result final {
    Outcome outcome{Outcome::HelperFailed};
    std::vector<std::uint8_t> bytes;
    std::string text;
    const char* stage{""};
    DWORD windowsError{};
};

struct Counters final {
    std::uint64_t processesStarted{};
    std::uint64_t requests{};
    std::uint64_t helperFailures{};
    bool unavailable{};
};

using LogFn = std::function<void(bool warning, const std::string& message)>;

class Client final {
public:
    Client() = default;
    ~Client();
    Client(const Client&) = delete;
    auto operator=(const Client&) -> Client& = delete;

    // stopEvent: a manual-reset event the owner sets to abandon any wait; may be null.
    void Configure(std::filesystem::path helperPath, HANDLE stopEvent, LogFn log) noexcept;
    [[nodiscard]] auto Route(const RouteRequest& request, DWORD timeoutMilliseconds) noexcept -> Result;
    // Asks the helper to exit, waits up to graceMilliseconds, then terminates it.
    void Shutdown(DWORD graceMilliseconds = 1'000U) noexcept;
    // Back to the initial state (after Shutdown): serve mode allowed again.
    void ResetAvailability() noexcept;

    [[nodiscard]] auto GetCounters() const noexcept -> Counters { return counters_; }
    [[nodiscard]] auto HelperProcessId() const noexcept -> DWORD { return processId_; }

private:
    enum class Io { Ok, Broken, HelperExit, Timeout, Stopped };

    [[nodiscard]] auto Start(Result& result) noexcept -> bool;
    [[nodiscard]] auto Exchange(Kind kind, std::span<const std::uint8_t> payload,
        ULONGLONG deadline, ResponseHeader& header, std::vector<std::uint8_t>& body,
        Result& result) noexcept -> bool;
    [[nodiscard]] auto Transfer(bool write, HANDLE pipe, std::uint8_t* data, std::size_t size,
        ULONGLONG deadline) noexcept -> Io;
    void FailHelper(Result& result, const char* stage, Io io) noexcept;
    void Kill() noexcept;
    void CloseHandles() noexcept;
    void Log(bool warning, const std::string& message) const noexcept;

    std::filesystem::path helperPath_;
    HANDLE stopEvent_{};
    LogFn log_;
    HANDLE job_{};
    HANDLE process_{};
    DWORD processId_{};
    HANDLE toHelper_{};
    HANDLE fromHelper_{};
    HANDLE ioEvent_{};
    std::uint32_t nextId_{1U};
    unsigned consecutiveFailures_{};
    bool unavailable_{};
    bool jobWarningLogged_{};
    Counters counters_{};
};

} // namespace RuffnecKk::MapSense::RouteServe
