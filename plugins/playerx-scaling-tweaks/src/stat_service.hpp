#pragma once

// D2RLoader 1.4.0 StatService (ServiceId 24, service ABI 1), declared with the
// exact layout of D2RLoader/PluginSDK v0.4.0 include/D2RLPlugin/stats.h. The
// plugin keeps its vendored plugin API 3 SDK and queries the service through
// PluginContext::QueryService, so the loader's Core stat helpers are reached
// only through this service and never through a pinned Core address.

#include <D2RLPlugin/api.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace ruffneckk::player_scaling::stats {

inline constexpr auto StatServiceId = static_cast<D2RL::ServiceId>(24);
inline constexpr std::uint32_t StatServiceAbiVersion = 1;

enum class Result : std::uint32_t {
    Success = 0,
    InvalidArgument = 1,
    Unsupported = 2,
    Unavailable = 3,
    NotFound = 4,
    OwnerInactive = 5,
    OwnerMismatch = 6,
    CallbackFault = 7,
};

enum class ValueKind : std::uint32_t {
    Base = 0,
    Effective = 1,
    Native = 2,
};

using ReadUnitStatFn = Result(__cdecl*)(
    const D2RL::PluginContext* context, void* unit, std::uint32_t statId,
    std::uint32_t layer, ValueKind kind, std::int32_t* value) noexcept;

struct StatService {
    std::uint32_t serviceSize;
    std::uint32_t serviceVersion;
    void* registerStatRule;
    void* unregisterStatRule;
    ReadUnitStatFn readUnitStat;
    void* refreshUnitStat;
    void* setUnitStat;
};

static_assert(std::is_standard_layout_v<StatService>);
static_assert(sizeof(StatService) == 48);
static_assert(offsetof(StatService, readUnitStat) == 24);

inline constexpr std::uint32_t ReadUnitStatFieldEnd =
    static_cast<std::uint32_t>(offsetof(StatService, readUnitStat)
        + sizeof(ReadUnitStatFn));

inline auto HasReadUnitStat(const StatService* service) noexcept -> bool {
    return service != nullptr
        && service->serviceVersion == StatServiceAbiVersion
        && service->serviceSize >= ReadUnitStatFieldEnd
        && service->readUnitStat != nullptr;
}

inline auto ResultLabel(Result result) noexcept -> const char* {
    switch (result) {
    case Result::Success: return "success";
    case Result::InvalidArgument: return "invalid argument";
    case Result::Unsupported: return "unsupported";
    case Result::Unavailable: return "unavailable";
    case Result::NotFound: return "not found";
    case Result::OwnerInactive: return "owner inactive";
    case Result::OwnerMismatch: return "owner mismatch";
    case Result::CallbackFault: return "callback fault";
    default: return "unknown";
    }
}

} // namespace ruffneckk::player_scaling::stats
