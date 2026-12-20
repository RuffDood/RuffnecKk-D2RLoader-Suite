#pragma once
#include <array>
#include <cstdint>

namespace instant_auras {
struct AssignedSkill {
    int32_t id{-1};
    bool aura{};
    bool possessed{};
    bool active{};
};
struct Snapshot {
    bool ready{};
    std::array<AssignedSkill, 6> assigned{};
};
enum class Result { NotReady, NoAura, Ambiguous, AlreadyActive, Activated, Declined };
struct Timer {
    int32_t counter{};
    int32_t extra{};
    bool unique{};
};
constexpr bool ValidCounter(int32_t value) noexcept { return value != 0 && value != -1; }
template<class Pulse>
bool FinishActivation(bool rightMatches, bool immediate, const Timer& timer, Pulse&& pulse) noexcept {
    if (!rightMatches || !timer.unique || !ValidCounter(timer.counter)) return false;
    // Immediate rows already dispatched inside native assignment. Other rows reuse
    // the pending timer's exact arguments; native scheduling replaces that timer.
    if (!immediate) pulse(timer.counter, timer.extra);
    return true;
}

// Native ownership, record selection and pointer lifetimes stay inside the adapter.
// No persistent session/GUID cache is needed: readiness always examines current data.
template<class Activate>
Result EnsureAssignedAura(const Snapshot& snapshot, Activate&& activate) noexcept {
    if (!snapshot.ready) return Result::NotReady;
    const AssignedSkill* selected{};
    for (const auto& skill : snapshot.assigned) {
        if (skill.id <= 0 || !skill.aura || !skill.possessed) continue;
        if (selected && selected->id != skill.id) return Result::Ambiguous;
        selected = &skill;
    }
    if (!selected) return Result::NoAura;
    if (selected->active) return Result::AlreadyActive;
    return activate(selected->id) ? Result::Activated : Result::Declined;
}
}
