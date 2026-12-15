#pragma once

// Client for `RuffnecKkMapSenseMapgen.exe serve`: one long-lived helper per session instead of one
// process per GPS replan or per label/geometry/atlas run. Routes
// and atlas requests share the helper and its cache; one request is in flight at a time.
//
// The helper starts on the first route request, inside a job object that kills it when the job
// handle closes, so it never outlives the game. Requests and responses are framed (see
// mapgen/src/main.zig, "serve") over two overlapped named pipes. All waiting happens on the
// calling (route worker) thread and wakes only for I/O, helper exit, the stop event or the request
// deadline; there is no polling and no timer.
//
// Requests are serialised by a mutex the caller waits for together with its stop event, bounded by
// its own deadline: a request that cannot get the helper in time returns Busy (the helper is not
// touched). A helper that dies or times out is killed and started again at the next request. Each
// category (routes, atlas) counts its own consecutive failures; after
// MaximumConsecutiveHelperFailures that category reports Unavailable for the rest of the session and
// the caller uses its one-shot helper path. A helper without `serve` makes both categories
// Unavailable at once: it answers the first ping without the serve capability, or (upstream's
// helper, which takes "serve" for a bad argument) exits by itself with OldHelperExitCode before
// answering. Any other failure of the first ping - a crash, a kill, a timeout - is an ordinary
// failure with its three tries. A helper whose serve version lacks atlas requests (fork.3's
// "serve 1") keeps routes and makes only atlas Unavailable.
//
// Cancel (helper "serve 3"): an atlas request may carry a cancel event. When it is set while the
// request is in flight, the client sets the helper's own cancel event; the helper stops the
// generation at its next level, answers "Cancelled" and keeps its cache. The reply is read as
// usual, so the next request starts on a clean stream. An older helper has no cancel: the request
// then runs to its end, as before.

#include <windows.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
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
inline constexpr std::string_view ServeCapability = " serve ";
inline constexpr unsigned RouteServeVersion = 1U;
inline constexpr unsigned AtlasServeVersion = 2U;
inline constexpr unsigned CancelServeVersion = 3U;
// What a helper without `serve` exits with when started as "<exe> serve" (an argument error).
inline constexpr DWORD OldHelperExitCode = 1U;
inline constexpr std::string_view CancelledErrorName = "Cancelled";

enum class Kind : std::uint16_t { Ping = 1U, Route = 2U, Shutdown = 3U, Labels = 4U, Geometry = 5U, Atlas = 6U };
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

// labels / geometry / atlas (the helper's `labels`, `geometry-binary`, `atlas-binary`).
struct AtlasRequest final {
    std::uint32_t seed{};
    std::uint32_t difficulty{};
    std::int32_t act{};
    std::int32_t levelId{};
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
[[nodiscard]] auto EncodeAtlasPayload(const AtlasRequest& request,
    std::vector<std::uint8_t>& payload) noexcept -> bool;
// geometry/atlas responses: u32 text length, text, MSA1 bytes.
[[nodiscard]] auto SplitAtlasResponse(std::span<const std::uint8_t> body, std::string& text,
    std::vector<std::uint8_t>& binary) noexcept -> bool;
[[nodiscard]] auto DecodeResponseHeader(std::span<const std::uint8_t> bytes,
    ResponseHeader& header) noexcept -> bool;

enum class Outcome {
    Route,          // success: bytes holds the response (MSR artifact / label text / atlas)
    RouteFailed,    // the helper answered with an error; text holds its error name
    HelperFailed,   // helper died, timed out or broke the protocol; it restarts at the next request
    Unavailable,    // serve mode is off for this category: use the one-shot path
    Stopped,        // the stop event was set
    Busy,           // another request held the helper until this request's deadline
    Cancelled,      // the cancel event was set: not sent, or the helper stopped it and kept its cache
};

enum class Category : std::size_t { Route = 0U, Atlas = 1U };

// What is kept of a helper's stderr: its first and its last bytes, so a panic message at the start
// and the last words before an exit both survive a flood. The reader thread appends to it as the
// helper writes; the pipe is always drained, so a helper cannot block on stderr.
inline constexpr std::size_t HelperStderrHeadBytes = 1'024U;
inline constexpr std::size_t HelperStderrTailBytes = 3'072U;
inline constexpr std::size_t MaximumHelperStderrBytes = HelperStderrHeadBytes + HelperStderrTailBytes;

// Ends the reader thread of a stderr pipe before its read end is closed. The thread stays blocked in
// ReadFile while any process still holds the pipe's write end, so the read is cancelled, repeatedly
// (a cancel sent before the thread enters ReadFile is lost), for at most about two seconds. Returns
// true when the thread has ended: then `thread` and `pipe` are both closed and set to nullptr. When
// the thread is still alive, `pipe` is leaked (set to nullptr, not closed) so that its handle value
// cannot be reused under the running reader; `thread` is closed either way.
auto StopStderrReaderThread(HANDLE& thread, HANDLE& pipe) noexcept -> bool;

class StderrCapture final {
public:
    void Append(const char* data, std::size_t size) noexcept;
    void Clear() noexcept;
    // Head, a truncation marker when bytes were dropped, tail. At most MaximumHelperStderrBytes
    // plus the marker; empty when the helper wrote nothing.
    [[nodiscard]] auto Text() const noexcept -> std::string;

private:
    mutable std::mutex mutex_;
    std::string head_;
    std::string tail_;
    bool dropped_{};
};

struct Result final {
    Outcome outcome{Outcome::HelperFailed};
    std::vector<std::uint8_t> bytes;
    std::string text;
    const char* stage{""};
    DWORD windowsError{};
    // HelperFailed only: the bounded stderr of the helper that failed (see StderrCapture).
    std::string helperStderr;
};

// The text for the `output=[...]` field of a failure line: the helper's stderr when the helper
// itself failed, otherwise the error name it answered with.
[[nodiscard]] inline auto HelperFailureOutput(const Result& result) -> std::string_view {
    return result.outcome == Outcome::HelperFailed ? std::string_view(result.helperStderr)
                                                   : std::string_view(result.text);
}

struct Counters final {
    std::uint64_t processesStarted{};
    std::uint64_t requests{};
    std::uint64_t helperFailures{};
    std::uint64_t busy{};
    std::uint64_t cancelled{};
    bool unavailable{};       // routes
    bool atlasUnavailable{};  // labels / geometry / atlas
};

using LogFn = std::function<void(bool warning, const std::string& message)>;

class Client final {
public:
    Client() noexcept;
    ~Client();
    Client(const Client&) = delete;
    auto operator=(const Client&) -> Client& = delete;

    // stopEvent: the default manual-reset event that abandons waits (each call may pass its own).
    void Configure(std::filesystem::path helperPath, HANDLE stopEvent, LogFn log) noexcept;
    [[nodiscard]] auto Route(const RouteRequest& request, DWORD timeoutMilliseconds) noexcept -> Result;
    [[nodiscard]] auto Route(const RouteRequest& request, DWORD timeoutMilliseconds, HANDLE stopEvent) noexcept -> Result;
    // kind: Labels, Geometry or Atlas. cancelEvent (optional, manual-reset): set by the caller
    // when it no longer wants this request.
    [[nodiscard]] auto Atlas(Kind kind, const AtlasRequest& request, DWORD timeoutMilliseconds,
        HANDLE stopEvent, HANDLE cancelEvent = nullptr) noexcept -> Result;
    // Asks the helper to exit, waits up to graceMilliseconds, then terminates it.
    void Shutdown(DWORD graceMilliseconds = 1'000U) noexcept;
    // Back to the initial state (after Shutdown): serve mode allowed again.
    void ResetAvailability() noexcept;

    [[nodiscard]] auto GetCounters() const noexcept -> Counters {
        std::scoped_lock state(stateMutex_);
        return counters_;
    }
    [[nodiscard]] auto HelperProcessId() const noexcept -> DWORD { return processId_; }

private:
    enum class Io { Ok, Broken, HelperExit, Timeout, Stopped };
    struct CategoryState {
        unsigned consecutiveFailures{};
        bool unavailable{};
    };

    [[nodiscard]] auto Call(Category category, Kind kind, std::span<const std::uint8_t> payload,
        DWORD timeoutMilliseconds, HANDLE stopEvent, HANDLE cancelEvent) noexcept -> Result;
    [[nodiscard]] auto CallLocked(Category category, Kind kind, std::span<const std::uint8_t> payload,
        ULONGLONG deadline, HANDLE cancelEvent) noexcept -> Result;
    void CountFailure(Category category, Result& result, const char* what) noexcept;
    void MarkUnavailable(Category category, const char* why) noexcept;

    [[nodiscard]] auto Start(Result& result) noexcept -> bool;
    [[nodiscard]] auto Exchange(Kind kind, std::span<const std::uint8_t> payload,
        ULONGLONG deadline, ResponseHeader& header, std::vector<std::uint8_t>& body,
        Result& result) noexcept -> bool;
    [[nodiscard]] auto Transfer(bool write, HANDLE pipe, std::uint8_t* data, std::size_t size,
        ULONGLONG deadline) noexcept -> Io;
    void FailHelper(Result& result, const char* stage, Io io) noexcept;
    void Kill() noexcept;
    void CloseHandles() noexcept;
    void StopStderrReader() noexcept;
    static auto WINAPI ReadStderr(void* client) -> DWORD;
    void Log(bool warning, const std::string& message) const noexcept;

    std::filesystem::path helperPath_;
    HANDLE defaultStopEvent_{};
    HANDLE stopEvent_{};  // the current call's
    HANDLE lock_{};  // created with the client; serializes calls to the helper
    // Guards counters_ and categories_[].unavailable, which callers read without lock_.
    mutable std::mutex stateMutex_;
    LogFn log_;
    HANDLE job_{};
    HANDLE process_{};
    DWORD processId_{};
    HANDLE toHelper_{};
    HANDLE fromHelper_{};
    HANDLE ioEvent_{};
    HANDLE stderrRead_{};     // read end of the helper's stderr pipe
    HANDLE stderrThread_{};   // drains it into stderrCapture_ until the helper's end closes
    StderrCapture stderrCapture_;  // kept after the helper is gone, until the next start
    bool exitedByItself_{};   // the last failure was the helper ending on its own ...
    DWORD exitCode_{};        // ... with this exit code
    HANDLE helperCancel_{};   // the helper's cancel event (named after its process id)
    HANDLE activeCancel_{};   // the current request's cancel event, until it fired
    std::uint32_t nextId_{1U};
    unsigned serveVersion_{};
    std::array<CategoryState, 2U> categories_{};
    bool jobWarningLogged_{};
    Counters counters_{};
};

// One helper per process, shared by the route and label providers. The first Acquire configures
// it; the last Release shuts the helper down.
[[nodiscard]] auto SharedClient() noexcept -> Client&;
void AcquireSharedClient(const std::filesystem::path& helperPath, LogFn log) noexcept;
void ReleaseSharedClient(DWORD graceMilliseconds = 1'000U) noexcept;

} // namespace RuffnecKk::MapSense::RouteServe
