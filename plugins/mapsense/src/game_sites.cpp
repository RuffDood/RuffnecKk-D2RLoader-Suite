#include "game_sites.hpp"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace RuffnecKk::MapSense::GameSites {

std::uintptr_t FoundRva[Table::Count]{};

namespace {

namespace gp = ::game_patterns;

gp::Result Results[Table::Count]{};
gp::Image Image{};
std::uintptr_t Base{};
gp::detail::BufferInfo TestImage{};

void Log(const D2RL::PluginContext* context, bool warn, const char* message) noexcept {
    if (warn) {
        context->LogWarn(message);
    } else {
        context->LogInfo(message);
    }
}

void LogFeatures(const D2RL::PluginContext* context) noexcept {
    for (int feature = 0; feature < Table::FeatureCount; ++feature) {
        const auto bit = std::uint64_t{1} << feature;
        int sites = 0;
        int moved = 0;
        int missing = 0;
        char names[384]{};
        std::size_t used = 0;
        for (int id = 0; id < Table::Count; ++id) {
            if ((Table::kPatterns[id].features & bit) == 0) continue;
            ++sites;
            if (Results[id].how == gp::How::Moved) ++moved;
            if (gp::Found(Results[id])) continue;
            ++missing;
            const int n = std::snprintf(names + used, sizeof(names) - used, "%s%s",
                used == 0 ? "" : ", ", Table::kPatterns[id].name);
            if (n > 0) used = (std::min)(sizeof(names) - 1, used + static_cast<std::size_t>(n));
        }
        if (sites == 0) continue;
        char message[640]{};
        if (missing > 0) {
            std::snprintf(message, sizeof(message),
                "MapSense: game code for %s: off - %d of %d sites not found (%s).",
                Table::kFeatures[feature].title, missing, sites, names);
        } else if (moved > 0) {
            std::snprintf(message, sizeof(message),
                "MapSense: game code for %s: %d of %d sites found moved, the rest at their known places.",
                Table::kFeatures[feature].title, moved, sites);
        } else if (sites == 1) {
            std::snprintf(message, sizeof(message),
                "MapSense: game code for %s: its site found at its known place.",
                Table::kFeatures[feature].title);
        } else {
            std::snprintf(message, sizeof(message),
                "MapSense: game code for %s: all %d sites found at their known places.",
                Table::kFeatures[feature].title, sites);
        }
        Log(context, missing > 0, message);
    }
}

void LogUserFeatures(const D2RL::PluginContext* context) noexcept {
    const auto missing = gp::MissingFeatures(Table::kPatterns, Table::Count, Results);
    char on[512]{};
    char off[512]{};
    std::size_t onUsed = 0;
    std::size_t offUsed = 0;
    for (int index = 0; index < static_cast<int>(GameFeatures::User::Count); ++index) {
        const auto feature = static_cast<GameFeatures::User>(index);
        const bool available = GameFeatures::Available(feature, missing);
        char* const out = available ? on : off;
        std::size_t& used = available ? onUsed : offUsed;
        const int n = std::snprintf(out + used, sizeof(on) - used, "%s%s",
            used == 0 ? "" : ", ", GameFeatures::kUser[index].name);
        if (n > 0) used = (std::min)(sizeof(on) - 1, used + static_cast<std::size_t>(n));
    }
    char message[1100]{};
    std::snprintf(message, sizeof(message), "MapSense: features by game code: on: %s; off: %s.",
        onUsed > 0 ? on : "none", offUsed > 0 ? off : "none");
    Log(context, offUsed > 0, message);
}

} // namespace

void Resolve(const D2RL::PluginContext* context) noexcept {
    for (auto& rva : FoundRva) rva = 0;
    for (auto& result : Results) result = {};
    if (!D2RL::HasContext(context) || context->exeBase == 0) return;
    Base = static_cast<std::uintptr_t>(context->exeBase);
    Image = gp::FromModule(Base);
    LARGE_INTEGER frequency{};
    LARGE_INTEGER from{};
    LARGE_INTEGER to{};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&from);
    const auto summary = gp::Resolve(Table::kPatterns, Table::Count, Image, Results);
    QueryPerformanceCounter(&to);
    const double ms = frequency.QuadPart > 0
        ? static_cast<double>(to.QuadPart - from.QuadPart) * 1000.0
            / static_cast<double>(frequency.QuadPart)
        : 0.0;
    for (int id = 0; id < Table::Count; ++id) {
        if (gp::Found(Results[id])) FoundRva[id] = Results[id].address - Base;
    }

    // The image stamp is only logged: read it only from headers that are where they claim to be.
    DWORD imageStamp{};
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(Base);
    if (dos->e_magic == IMAGE_DOS_SIGNATURE && dos->e_lfanew > 0
        && static_cast<std::uintptr_t>(dos->e_lfanew) <= 0x1000U - sizeof(IMAGE_NT_HEADERS64)) {
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(
            Base + static_cast<std::uintptr_t>(dos->e_lfanew));
        if (nt->Signature == IMAGE_NT_SIGNATURE) imageStamp = nt->FileHeader.TimeDateStamp;
    }
    char message[320]{};
    std::snprintf(message, sizeof(message),
        "MapSense: game code (image %08lX): %d of %d sites found at their known places, %d moved, %d not found, %d found more than once%s.",
        static_cast<unsigned long>(imageStamp), summary.known, Table::Count,
        summary.moved, summary.missing, summary.ambiguous,
        summary.searched ? " (searched the game's code)" : "");
    Log(context, summary.missing + summary.ambiguous > 0, message);
    if (summary.searched) {
        std::snprintf(message, sizeof(message), "MapSense: game code search took %.0f ms.", ms);
        Log(context, false, message);
    }
    for (int id = 0; id < Table::Count; ++id) {
        const auto& pattern = Table::kPatterns[id];
        switch (Results[id].how) {
        case gp::How::Moved:
            std::snprintf(message, sizeof(message),
                "MapSense: game code: %s found moved to +0x%llX (known +0x%llX).", pattern.name,
                static_cast<unsigned long long>(FoundRva[id]),
                static_cast<unsigned long long>(pattern.target));
            Log(context, false, message);
            break;
        case gp::How::Missing:
            std::snprintf(message, sizeof(message),
                "MapSense: game code: %s not found; what needs it stays off.", pattern.name);
            Log(context, true, message);
            break;
        case gp::How::Ambiguous:
            std::snprintf(message, sizeof(message),
                "MapSense: game code: %s found in more than one place; what needs it stays off.", pattern.name);
            Log(context, true, message);
            break;
        case gp::How::Known:
            break;
        }
    }
    LogFeatures(context);
    LogUserFeatures(context);
}

auto Found(Id id) noexcept -> bool {
    return id >= 0 && id < Table::Count && gp::Found(Results[id]);
}

auto Hooked(Id id) noexcept -> bool {
    return Found(id) && Results[id].hooked;
}

auto Ready(Feature feature) noexcept -> bool {
    if (feature < 0 || feature >= Table::FeatureCount) return false;
    return (gp::MissingFeatures(Table::kPatterns, Table::Count, Results)
        & (std::uint64_t{1} << feature)) == 0;
}

auto Available(GameFeatures::User feature) noexcept -> bool {
    return GameFeatures::Available(feature,
        gp::MissingFeatures(Table::kPatterns, Table::Count, Results));
}

auto ExpectedBytes(Id id, std::size_t offset,
        std::span<const std::uint8_t> original,
        std::span<std::uint8_t> out) noexcept -> bool {
    if (!Found(id) || out.size() < original.size()) return false;
    const auto& pattern = Table::kPatterns[id];
    const auto at = Results[id].address + offset;
    if (!gp::detail::Readable(Image, at, original.size())) return false;
    const auto* live = reinterpret_cast<const std::uint8_t*>(at);
    for (std::size_t i = 0; i < original.size(); ++i) {
        bool compared = true;
        if (pattern.kind == gp::Kind::Callee) {
            const auto k = offset + i;
            compared = pattern.body == nullptr || k >= pattern.bodySize || pattern.bodyMask[k] != 0;
        } else if (pattern.kind == gp::Kind::Function || pattern.kind == gp::Kind::Hook
                || pattern.kind == gp::Kind::Site) {
            const auto k = static_cast<std::size_t>(pattern.site) + offset + i;
            compared = k >= pattern.size || pattern.mask[k] != 0;
        }
        out[i] = compared ? original[i] : live[i];
    }
    return true;
}

void AssumeKnownPlacesForTests(std::uintptr_t base, std::size_t size) noexcept {
    Base = base;
    TestImage = {base, base + size};
    Image = {};
    Image.base = base;
    Image.textBegin = base;
    Image.textEnd = base + size;
    Image.region = gp::detail::BufferRegion;
    Image.user = &TestImage;
    for (int id = 0; id < Table::Count; ++id) {
        FoundRva[id] = Table::kPatterns[id].target;
        Results[id] = {base + Table::kPatterns[id].target, gp::How::Known, false};
    }
}

} // namespace RuffnecKk::MapSense::GameSites
