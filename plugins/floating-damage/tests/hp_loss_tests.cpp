#include "hp_loss.hpp"

#include <cstdio>

namespace {

using namespace FloatingDamage;
using namespace FloatingDamage::HpLoss;
namespace Combat = D2RL::Combat;

int Failures{};

void Expect(bool condition, const char* what) {
    if (condition) return;
    ++Failures;
    std::printf("FAIL: %s\n", what);
}

Combat::HitResultEvent Result(
    std::int32_t before, std::int32_t total, std::uint32_t result = 0) {
    Combat::HitResultEvent event{};
    event.structSize = Combat::HitResultEventSize;
    event.result = result;
    event.total = total;
    event.lifeBefore = before;
    event.lifeAfter = before - total;
    return event;
}

Combat::LifeTickEvent Tick(std::int32_t life, std::int32_t amount) {
    Combat::LifeTickEvent event{};
    event.structSize = Combat::LifeTickEventSize;
    event.life = life;
    event.amount = amount;
    return event;
}

void DirectHits() {
    // The popup is the change of the visible life, carry included.
    Expect(LossFromHitResult(Result(20 * 256, 1023)).popup == 4,
        "a fractional hit rounds as the visible life does");
    Expect(LossFromHitResult(Result(20 * 256 - 794, 794)).popup == 3,
        "the carry of the previous hit counts");
    Expect(LossFromHitResult(Result(20 * 256, 100)).popup == 1,
        "a hit below one point still moves the visible life");
    Expect(LossFromHitResult(Result(20 * 256 + 200, 100)).popup == 0,
        "a hit that leaves the visible life shows nothing");
    const auto overkill = LossFromHitResult(Result(5 * 256, 900 * 256));
    Expect(overkill.popup == 5 && overkill.afterFixed == 0,
        "overkill shows only the life that was left");
    Expect(LossFromHitResult(Result(5 * 256, 0)).popup == 0,
        "an absorbed hit shows nothing");
    Expect(LossFromHitResult(Result(5 * 256, -512)).popup == 0,
        "a negative total never heals or shows");
    Expect(LossFromHitResult(Result(
        20 * 256, 5 * 256, Combat::HitResultCancelled)).popup == 0,
        "a cancelled hit shows nothing");

    // A second hit inside this one's reaction also lowered lifeAfter.
    auto nested = Result(100 * 256, 10 * 256);
    nested.lifeAfter = 60 * 256;
    Expect(LossFromHitResult(nested).popup == 10,
        "a nested hit is not counted in the outer hit");
}

void CrushingBlows() {
    Combat::CrushingBlowEvent blow{};
    blow.structSize = Combat::CrushingBlowEventSize;
    blow.life = 1000 * 256;
    blow.nativeDamage = 250 * 256;
    blow.damage = blow.nativeDamage;
    const auto native = LossFromCrushingBlow(blow);
    Expect(native.popup == 250 && native.afterFixed == 750 * 256,
        "a blow shows the life it removes");
    // The hit that carried it starts from the life that the blow left.
    const auto hit = LossFromHitResult(Result(native.afterFixed, 4 * 256));
    Expect(hit.popup == 4
        && native.popup + hit.popup
            == VisibleHitpointLoss(blow.life, hit.afterFixed),
        "a blow and its hit add up to the life lost, once each");
    blow.damage = 100 * 256;
    Expect(LossFromCrushingBlow(blow).popup == 100,
        "a blow that another plugin changed shows the changed amount");
    blow.damage = 0;
    Expect(LossFromCrushingBlow(blow).popup == 0,
        "a cancelled blow shows nothing");
    blow.damage = -256;
    Expect(LossFromCrushingBlow(blow).popup == 0,
        "a negative blow shows nothing");
    blow.damage = 5000 * 256;
    Expect(LossFromCrushingBlow(blow).popup == 1000,
        "a blow shows at most the life that was left");
}

void PeriodicTicks() {
    Expect(LossFromLifeTick(Tick(100 * 256, 3 * 256)).popup == 3,
        "a tick shows its loss");
    // Ticks below one point show when they cross a whole point.
    std::int32_t life = 10 * 256;
    std::int32_t shown = 0;
    for (int frame = 0; frame < 25; ++frame) {
        const auto loss = LossFromLifeTick(Tick(life, 64));
        shown += loss.popup;
        life = loss.afterFixed;
    }
    Expect(shown == 7 && life == 10 * 256 - 25 * 64,
        "small ticks add up to the visible loss");
    Expect(LossFromLifeTick(Tick(2 * 256, 50 * 256)).popup == 2,
        "a lethal tick shows only the life that was left");
    auto skipped = Tick(100 * 256, 3 * 256);
    skipped.action = Combat::LifeTickAction::Skip;
    Expect(LossFromLifeTick(skipped).popup == 0,
        "a skipped tick shows nothing");

    Expect(ElementFromTickState(115) == Element::Fire, "burning is fire");
    Expect(ElementFromTickState(62) == Element::Bleed, "open wounds is bleed");
    Expect(ElementFromTickState(2) == Element::Poison, "poison is poison");
    Expect(ElementFromTickState(0xFFFFFFFFU) == Element::Physical,
        "a tick without a state is physical");
}

void ElementsAndKind() {
    // Order: physical, fire, lightning, cold, magic, poison.
    const std::int32_t cold[6]{10, 0, 5, 40, 20, 0};
    const std::int32_t magic[6]{10, 0, 5, 4, 20, 0};
    const std::int32_t poison[6]{10, 0, 5, 4, 2, 11};
    const std::int32_t none[6]{};
    Expect(ElementFromHit(cold) == Element::Cold, "largest type is cold");
    Expect(ElementFromHit(magic) == Element::Magic, "largest type is magic");
    Expect(ElementFromHit(poison) == Element::Poison, "largest is poison");
    Expect(ElementFromHit(none) == Element::Physical, "default is physical");
    Expect(KindFromHitFlags(Combat::HitMelee | Combat::HitCritical)
        == Kind::Critical, "a critical hit is critical");
    Expect(KindFromHitFlags(Combat::HitMissile | Combat::HitBlocked)
        == Kind::Normal, "another hit is normal");
}

void HitPairs() {
    PendingHits hits;
    PendingHit found{};
    Expect(!hits.Take(7, found), "an unknown hit has no pair");
    hits.Remember({.hitId = 7, .targetId = 70, .element = Element::Fire});
    hits.Remember({.hitId = 8, .targetId = 80, .element = Element::Cold});
    Expect(hits.Take(8, found) && found.targetId == 80
        && found.element == Element::Cold, "the inner hit ends first");
    Expect(hits.Take(7, found) && found.targetId == 70
        && found.element == Element::Fire, "the outer hit keeps its data");
    Expect(!hits.Take(7, found), "a hit is taken once");
    hits.Remember({.hitId = Combat::NoHitId, .targetId = 1});
    Expect(!hits.Take(Combat::NoHitId, found), "NoHitId is never a hit");
    for (std::uint64_t id = 100; id < 140; ++id)
        hits.Remember({.hitId = id, .targetId = 1});
    Expect(!hits.Take(100, found) && hits.Take(139, found),
        "hits that never end give way to new ones");
}

Combat::Result __cdecl RegisterHit(const D2RL::PluginContext*,
    const Combat::HitListener*, Combat::ListenerHandle*) noexcept {
    return Combat::Result::Success;
}
Combat::Result __cdecl RegisterResult(const D2RL::PluginContext*,
    const Combat::HitResultListener*, Combat::ListenerHandle*) noexcept {
    return Combat::Result::Success;
}
Combat::Result __cdecl RegisterTick(const D2RL::PluginContext*,
    const Combat::LifeTickListener*, Combat::ListenerHandle*) noexcept {
    return Combat::Result::Success;
}
Combat::Result __cdecl Unregister(const D2RL::PluginContext*,
    Combat::ListenerHandle) noexcept {
    return Combat::Result::Success;
}
D2RL::Units::Result __cdecl GetUnitInfo(const D2RL::PluginContext*,
    D2RL::UnitHandle, D2RL::Units::UnitInfo*) noexcept {
    return D2RL::Units::Result::Success;
}

void Services() {
    D2RL::CombatService combat{};
    combat.serviceSize = sizeof(combat);
    combat.serviceVersion = D2RL::CombatService::AbiVersion;
    combat.registerHitListener = RegisterHit;
    combat.registerHitResultListener = RegisterResult;
    combat.registerLifeTickListener = RegisterTick;
    combat.unregisterListener = Unregister;
    D2RL::UnitService units{};
    units.serviceSize = sizeof(units);
    units.serviceVersion = D2RL::UnitService::AbiVersion;
    units.getUnitInfo = GetUnitInfo;
    Expect(MissingService(&combat, &units) == nullptr,
        "the full services are accepted");
    Expect(MissingService(nullptr, &units) != nullptr,
        "no combat service is refused");
    Expect(MissingService(&combat, nullptr) != nullptr,
        "no unit service is refused");
    Expect(!HasCrushingBlowListener(&combat),
        "a missing Crushing Blow listener is noticed, and is no refusal");
    // D2RLoader 1.4.1 has the service without these listeners.
    auto older = combat;
    older.serviceSize = 72;
    Expect(MissingService(&older, &units) != nullptr,
        "an older combat service is refused");
    older = combat;
    older.serviceSize = D2RL::CombatServiceRegisterHitResultListenerFieldEnd;
    Expect(MissingService(&older, &units) != nullptr,
        "a combat service without life ticks is refused");
}

} // namespace

int main() {
    DirectHits();
    CrushingBlows();
    PeriodicTicks();
    ElementsAndKind();
    HitPairs();
    Services();
    if (Failures == 0) std::printf("Floating Damage HP loss: PASS\n");
    return Failures == 0 ? 0 : 1;
}
