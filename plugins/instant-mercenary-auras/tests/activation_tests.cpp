#include "../src/activation.hpp"
#include <cassert>
#include <cstddef>
#ifdef INSTANT_AURAS_PROVIDER_PATH
#include "admission_tests.hpp"
#endif

using namespace instant_auras;
int main() {
    int calls{};
    int assigned{};
    auto activate = [&](int id) noexcept { ++calls; assigned = id; return true; };
    Snapshot s{};
    assert(EnsureAssignedAura(s, activate) == Result::NotReady);
    s.ready = true;
    assert(EnsureAssignedAura(s, activate) == Result::NoAura);
    assert(calls == 0);

    // #82: the assigned aura is independent of its cast weight and other spells.
    s.assigned = {AssignedSkill{914, true, true, false}, {915, false, true, false},
                  {916, false, true, false}, {917, false, true, false}};
    assert(EnsureAssignedAura(s, activate) == Result::Activated);
    assert(calls == 1 && assigned == 914);
    s.assigned[0].active = true;
    for (int n = 0; n < 100; ++n)
        assert(EnsureAssignedAura(s, activate) == Result::AlreadyActive);
    assert(calls == 1); // Repeated readiness cannot restart an active pulse timer.

    // #83: record-derived identity works in every slot, including private IDs.
    for (int id : {98, 104, 108, 99, 114, 123, 914, 1201}) {
        for (std::size_t slot = 0; slot != s.assigned.size(); ++slot) {
            s.assigned = {};
            s.assigned[slot] = {id, true, true, false};
            assert(EnsureAssignedAura(s, activate) == Result::Activated);
            assert(assigned == id);
        }
    }
    s.assigned = {};
    s.assigned[0] = {914, true, false, false};
    assert(EnsureAssignedAura(s, activate) == Result::NoAura);
    s.assigned[0].possessed = true;
    s.assigned[1] = {914, true, true, false};
    assert(EnsureAssignedAura(s, activate) == Result::Activated); // Duplicate reference.
    s.assigned[1].id = 123;
    assert(EnsureAssignedAura(s, activate) == Result::Ambiguous);
    s.assigned[1] = {};
    assert(EnsureAssignedAura(s, [](int) noexcept { return false; }) == Result::Declined);

    // Resurrected/replaced instances are evaluated afresh, without a stale GUID cache.
    s.ready = false;
    assert(EnsureAssignedAura(s, activate) == Result::NotReady);
    s.ready = true;
    assert(EnsureAssignedAura(s, activate) == Result::Activated);
    int pulses{};
    int counter{};
    int extra{};
    auto pulse = [&](int c, int e) noexcept { ++pulses; counter = c; extra = e; };
    assert(FinishActivation(true, false, {37, 0, true}, pulse));
    assert(pulses == 1 && counter == 37 && extra == 0);
    assert(FinishActivation(true, true, {38, 9, true}, pulse));
    assert(pulses == 1); // No duplicate first pulse for native immediate auras.
    assert(!FinishActivation(false, false, {37, 0, true}, pulse));
    assert(!FinishActivation(true, false, {37, 0, false}, pulse));
    assert(!FinishActivation(true, false, {0, 0, true}, pulse));
    assert(!FinishActivation(true, false, {-1, 0, true}, pulse));
    assert(FinishActivation(true, false, {77, 19, true}, pulse));
    assert(pulses == 2 && counter == 77 && extra == 19);
#ifdef INSTANT_AURAS_PROVIDER_PATH
    TestAdmission();
#endif
    return 0;
}
