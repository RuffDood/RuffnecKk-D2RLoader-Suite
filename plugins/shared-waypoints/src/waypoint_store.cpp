#include "waypoint_store.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <utility>

namespace shared_waypoints {
namespace {

class File {
public:
    explicit File(HANDLE handle) noexcept : handle_(handle) {}
    ~File() { close(); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    HANDLE get() const noexcept { return handle_; }
    explicit operator bool() const noexcept { return handle_ != INVALID_HANDLE_VALUE; }
    void close() noexcept
    {
        if (*this) CloseHandle(std::exchange(handle_, INVALID_HANDLE_VALUE));
    }
private:
    HANDLE handle_;
};

using Signature = std::array<char, 8>;
struct LedgerFormat {
    const wchar_t* name;
    Signature signature;
    WaypointMask slots;
};

#ifdef SHARED_WAYPOINTS_GENERAL
constexpr LedgerFormat vanillaFormat{
    L"RuffnecKk.SharedWaypoints.Vanilla39", {'R', 'K', 'S', 'W', 'P', 'V', '0', '1'}, vanillaSlots};
constexpr LedgerFormat customFormat{
    L"RuffnecKk.SharedWaypoints.Reimagined41", {'R', 'K', 'S', 'W', 'P', 'C', '0', '1'}, reimaginedSlots};
const LedgerFormat* formatFor(WaypointLayout layout) noexcept
{
    return layout == WaypointLayout::vanilla ? &vanillaFormat : &customFormat;
}
#else
constexpr LedgerFormat customFormat{
    L"RuffnecKk.SharedWaypoints", {'R', 'K', 'S', 'W', 'P', 'R', '0', '1'}, reimaginedSlots};
const LedgerFormat* formatFor(WaypointLayout layout) noexcept
{
    return layout == WaypointLayout::reimagined ? &customFormat : nullptr;
}
#endif

using Record = std::array<std::byte, Signature{}.size() + sizeof(WaypointLedger::Pools)>;
static_assert(Record{}.size() == 56);

std::optional<WaypointLedger> load(const std::filesystem::path& path, const LedgerFormat& format)
{
    const auto& signature = format.signature;
    File file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                          OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file) {
        if (GetLastError() == ERROR_FILE_NOT_FOUND) return WaypointLedger{};
        return std::nullopt;
    }

    LARGE_INTEGER size{};
    Record record{};
    DWORD bytesRead{};
    if (!GetFileSizeEx(file.get(), &size) || size.QuadPart != static_cast<LONGLONG>(record.size())
        || !ReadFile(file.get(), record.data(), static_cast<DWORD>(record.size()), &bytesRead, nullptr)
        || bytesRead != record.size()
        || std::memcmp(record.data(), signature.data(), signature.size()) != 0) {
        return std::nullopt;
    }

    WaypointLedger::Pools pools{};
    std::memcpy(&pools, record.data() + signature.size(), sizeof(pools));
    for (const auto& difficulties : pools) {
        if (std::any_of(difficulties.begin(), difficulties.end(),
                        [&format](WaypointMask mask) { return (mask & ~format.slots) != 0; })) {
            return std::nullopt;
        }
    }
    return WaypointLedger(pools);
}

bool publish(const std::filesystem::path& path, const std::filesystem::path& temporary,
             const LedgerFormat& format, const WaypointLedger& ledger)
{
    const auto& signature = format.signature;
    Record record{};
    std::memcpy(record.data(), signature.data(), signature.size());
    std::memcpy(record.data() + signature.size(), &ledger.pools(), sizeof(ledger.pools()));
    File file(CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                          FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    DWORD bytesWritten{};
    if (!file) return false;
    const bool written = WriteFile(file.get(), record.data(), static_cast<DWORD>(record.size()),
                                   &bytesWritten, nullptr)
        && bytesWritten == record.size() && FlushFileBuffers(file.get());
    file.close();
    if (written && MoveFileExW(temporary.c_str(), path.c_str(),
                               MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return true;
    }
    DeleteFileW(temporary.c_str());
    return false;
}

} // namespace

std::string ledgerFileName(WaypointLayout layout)
{
    const auto* format = formatFor(layout);
    if (!format) return {};
    std::string name;
    for (const wchar_t* c = format->name; *c; ++c) name.push_back(static_cast<char>(*c));
    return name + ".dat";
}

std::optional<WaypointMask> mergePersistent(
    const std::filesystem::path& profileDirectory, WaypointLayout layout, CharacterMode mode,
    Difficulty difficulty, WaypointMask discoveries, WaypointMask eligible, WaypointMask* ledgerPool)
{
    if (profileDirectory.empty()) return std::nullopt;
    const auto* formatPointer = formatFor(layout);
    if (!formatPointer) return std::nullopt;
    const auto& format = *formatPointer;
    const auto filePath = [&profileDirectory, &format](const wchar_t* extension) {
        return profileDirectory / (std::wstring(format.name) + extension);
    };
    const auto lockPath = filePath(L".lock");
    const auto storePath = filePath(L".dat");
    File lock(CreateFileW(lockPath.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                          FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!lock) return std::nullopt;

    auto ledger = load(storePath, format);
    if (!ledger) return std::nullopt;
    const auto before = ledger->pools();
    auto result = ledger->merge(mode, difficulty, discoveries & format.slots, eligible & format.slots);
    if (result) *result |= discoveries;
    if (result && ledgerPool) {
        *ledgerPool = ledger->pools()[static_cast<std::size_t>(mode)][static_cast<std::size_t>(difficulty)];
    }
    if (result && ledger->pools() != before
        && !publish(storePath, filePath(L".tmp"), format, *ledger)) {
        return std::nullopt;
    }
    return result;
}

} // namespace shared_waypoints
