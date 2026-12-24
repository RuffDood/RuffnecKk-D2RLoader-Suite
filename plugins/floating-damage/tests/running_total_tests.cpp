#include "dps_window.hpp"
#include "running_total.hpp"

#include <iostream>

namespace {

using namespace FloatingDamage;

int Failures{};

void Expect(bool condition, const char* message) {
    if (condition) return;
    ++Failures;
    std::cerr << message << '\n';
}

constexpr float Frame = 0.04f;

void OneTotal() {
    RunningTotals totals;
    std::int64_t life{};
    int updates{};
    std::int64_t last{};
    for (int tick = 0; tick < 125; ++tick) {
        const int amount = 6 + tick % 2;
        totals.Add(1, 7, Element::Poison, amount);
        life += amount;
        const auto shown = totals.begin()->shown;
        if (shown != last) ++updates;
        last = shown;
        totals.Advance(Frame);
    }
    Expect(totals.Count() == 1 && totals.begin()->total == life,
        "the ticks of one monster are not one total");
    // 5 seconds.
    Expect(updates >= 15 && updates <= 21, "the total does not change about 4 times a second");
    for (int frame = 0; frame < 7; ++frame) totals.Advance(Frame);
    Expect(totals.begin()->shown == life, "the last value is not the exact total");
    Expect(totals.begin()->Fade() == 1.0f, "the total fades too early");
    for (int frame = 0; frame < 15; ++frame) totals.Advance(Frame);
    Expect(totals.Count() == 1 && totals.begin()->Fade() == 1.0f, "the total is not held");
    for (int frame = 0; frame < 6; ++frame) totals.Advance(Frame);
    Expect(totals.Count() == 1 && totals.begin()->Fade() < 1.0f, "the total does not fade");

    totals.Add(1, 7, Element::Poison, 5);
    Expect(totals.begin()->total == life + 5 && totals.begin()->Fade() == 1.0f,
        "a tick before the end does not continue the total");
    for (int frame = 0; frame < 40; ++frame) totals.Advance(Frame);
    Expect(totals.Count() == 0, "the total stays");
    totals.Add(1, 7, Element::Poison, 5);
    Expect(totals.begin()->shown == 5, "a new effect does not start from zero");
}

void Kill() {
    RunningTotals totals;
    totals.Add(1, 7, Element::Bleed, 10);
    totals.Advance(Frame);
    totals.Add(1, 7, Element::Bleed, 33);
    Expect(totals.begin()->shown == 10, "the total changes on every tick");
    // The monster leaves the game: what is held on the screen is the last value.
    totals.begin()->Show();
    Expect(totals.begin()->shown == 43, "a kill does not show the final total");
}

void Colors() {
    RunningTotal total;
    int changes{};
    auto last = Element::Bleed;
    for (int tick = 0; tick < 200; ++tick) {
        // Two effects of the same strength, now one ahead and now the other.
        total.Add(tick % 2 ? Element::Poison : Element::Bleed, 20 + tick % 3);
        total.Advance(Frame);
        if (total.element != last) ++changes;
        last = total.element;
    }
    Expect(changes == 0, "the color flickers between two equal effects");
    total.Add(Element::Fire, 3'000);
    Expect(total.element == Element::Bleed, "the color changes between two updates");
    total.Show();
    Expect(total.element == Element::Fire, "the color is not that of the largest part");
}

void Limit() {
    RunningTotals totals;
    totals.Add(1, 1, Element::Poison, 5);
    totals.Advance(Frame);
    totals.Add(1, 2, Element::Poison, 5);
    totals.Add(1, 3, Element::Poison, 5);
    totals.Trim(2);
    Expect(totals.Count() == 2, "more totals than the limit");
    for (const auto& total : totals)
        Expect(total.unitId != 1, "the limit does not drop the oldest total");

    // The player lowers the limit while twenty monsters are poisoned.
    RunningTotals crowd;
    for (int frame = 0; frame < 10; ++frame) {
        for (std::uint32_t unit = 0; unit < 20; ++unit)
            if (frame < 9 || unit >= 12) crowd.Add(1, unit, Element::Poison, 5);
        crowd.Advance(Frame);
        crowd.Trim(20);
    }
    Expect(crowd.Count() == 20, "totals are missing below the limit");
    crowd.Trim(8);
    Expect(crowd.Count() == 8, "a lower limit does not remove totals");
    for (const auto& total : crowd)
        Expect(total.unitId >= 12 && total.total == 50,
            "a lower limit does not keep the totals that still grow");
    for (std::uint32_t unit = 12; unit < 20; ++unit)
        crowd.Add(1, unit, Element::Poison, 5);
    crowd.Advance(Frame);
    crowd.Trim(1);
    Expect(crowd.Count() == 1 && crowd.begin()->unitId == 12,
        "totals of the same age do not go newest first");
}

// Hits at a steady rate; how many of them joined the total.
int Joined(RapidHits& hits, double& now, double perSecond, int count,
        Element element = Element::Fire) {
    int joined{};
    for (int hit = 0; hit < count; ++hit) {
        now += 1.0 / perSecond;
        joined += hits.Join(7, element, now) ? 1 : 0;
    }
    return joined;
}

void Rapid() {
    RapidHits hits;
    double now{100.0};
    Expect(Joined(hits, now, 6.25, 200) == 0, "a fast weapon attack joins the total");
    now += 5.0;
    Expect(Joined(hits, now, 26.0, 60) == 60 - 11,
        "ground fire does not join after its first hits");
    // Slower, but not slow enough to leave.
    Expect(Joined(hits, now, 8.0, 40) == 40, "the display changes back too early");
    Expect(Joined(hits, now, 4.0, 40) <= 6, "slow hits stay in the total");
    Expect(Joined(hits, now, 8.0, 40) == 0, "the display changes back and forth");

    // Each element and each monster on its own.
    now += 5.0;
    int joined{};
    for (int hit = 0; hit < 60; ++hit) {
        now += 1.0 / 26.0;
        joined += hits.Join(7, Element::Fire, now) ? 1 : 0;
        if (hit % 6 == 0) Expect(!hits.Join(7, Element::Physical, now),
            "a weapon hit joins because of the fire");
        if (hit % 6 == 0) Expect(!hits.Join(8, Element::Fire, now),
            "a hit on another monster joins");
    }
    Expect(joined == 49, "mixed elements disturb the rate");

    // Many hits in one frame, as Blaze does.
    now += 5.0;
    int burst{};
    for (int hit = 0; hit < 30; ++hit) burst += hits.Join(9, Element::Fire, now) ? 1 : 0;
    Expect(burst == 19, "a burst in one frame is not rapid");

    // Many monsters: the old ones make room, a running one stays.
    for (std::uint32_t unit = 1'000; unit < 3'000; ++unit) {
        now += 0.01;
        hits.Join(unit, Element::Cold, now);
        if (unit % 4 == 0 && unit > 1'100)
            Expect(hits.Join(9, Element::Fire, now), "a running stream was forgotten");
        else if (unit % 4 == 0) hits.Join(9, Element::Fire, now);
    }
}

// Every point is in a hit number or in the total, and never in both.
void ExactSum() {
    RapidHits hits;
    RunningTotals totals;
    std::int64_t taken{}, numbers{};
    double now{};
    for (int hit = 0; hit < 500; ++hit) {
        now += hit < 250 ? 0.03 : 0.3;
        const int amount = 1 + hit % 9;
        taken += amount;
        if (hits.Join(7, Element::Fire, now)) totals.Add(1, 7, Element::Fire, amount);
        else numbers += amount;
    }
    Expect(totals.begin()->total + numbers == taken && numbers > 0,
        "a point was lost or shown twice");
}

// A bleed and a poison of 5 seconds with a hit: the counter has every loss at
// its own time, and not when the total on the screen changes.
void Dps() {
    DpsWindow dps;
    RunningTotals totals;
    std::int64_t life{100};
    dps.Add(100);
    for (int tick = 0; tick < 124; ++tick) {
        const int amount = 6 + tick % 13;
        const auto from = tick % 2 ? Element::Poison : Element::Bleed;
        dps.Advance(Frame, 5.0f);
        totals.Advance(Frame);
        dps.Add(amount);
        totals.Add(1, 7, from, amount);
        life += amount;
        Expect(dps.Life() == life, "a tick is missing in the DPS counter");
    }
    Expect(dps.PerSecond(5.0f) == static_cast<std::int64_t>(static_cast<double>(life) / 5.0 + 0.5),
        "the DPS counter is not the life lost by the window");
    Expect(totals.begin()->total == life - 100, "the total has the hit in it");
    for (int frame = 0; frame < 130; ++frame) dps.Advance(Frame, 5.0f);
    Expect(dps.Life() == 0 && dps.Empty(), "old damage stays in the DPS counter");
}

} // namespace

int main() {
    OneTotal();
    Kill();
    Colors();
    Limit();
    Rapid();
    ExactSum();
    Dps();
    if (Failures == 0) std::cout << "Floating Damage running total: PASS\n";
    return Failures == 0 ? 0 : 1;
}
