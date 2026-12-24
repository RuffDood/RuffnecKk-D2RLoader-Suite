#pragma once

// Damage that comes in a stream: one running total for each monster instead of
// a number for each loss. Poison, open wounds and other drains always go there,
// and hits of one element while they come very fast, such as ground fire.
// No SDK call is made here, so the tests need no game.

#include "floating_damage.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace FloatingDamage {

// Tells when hits of one element on one monster come too fast to read. Only
// the time counts, not the skill or who hit. Used on the game thread only.
class RapidHits {
public:
    // Measured in game (#1613): Inferno 16 or more hits a second, ground fire
    // of Meteor and Fire Wall 26 or more, Blaze over 200; a weapon attack 4,
    // one Blizzard 6. The gap keeps the display from changing back and forth.
    static constexpr std::size_t EnterHits = 12;
    static constexpr std::size_t LeaveHits = 6;
    static constexpr double Seconds = 1.0;

    // One hit that is no critical. True when it belongs in the running total.
    bool Join(std::uint32_t unitId, Element element, double now) {
        if (streams_.size() >= 256)
            std::erase_if(streams_, [now](const auto& stream) {
                return now - stream.second.Ago(1) > Seconds;
            });
        Stream& stream = streams_[
            (static_cast<std::uint64_t>(unitId) << 8)
            | static_cast<std::uint8_t>(element)];
        stream.times[stream.count++ % EnterHits] = now;
        const std::size_t needed = stream.rapid ? LeaveHits : EnterHits;
        stream.rapid = stream.count >= needed
            && now - stream.Ago(needed) < Seconds;
        return stream.rapid;
    }

private:
    struct Stream {
        std::array<double, EnterHits> times{};
        std::size_t count{};
        bool rapid{};

        double Ago(std::size_t hits) const noexcept {
            return times[(count - hits) % EnterHits];
        }
    };
    std::unordered_map<std::uint64_t, Stream> streams_;
};

struct RunningTotal {
    static constexpr float UpdateSeconds = 0.25f;
    static constexpr float HoldSeconds = 1.0f;
    static constexpr float FadeSeconds = 0.3f;

    std::uint32_t unitType{};
    std::uint32_t unitId{};
    std::array<std::int64_t, static_cast<std::size_t>(LastElement) + 1> life{};
    std::int64_t total{};
    std::int64_t shown{};
    Element element{};
    float idle{};
    float sinceUpdate{};
    // Where it is drawn. Not visible until the monster is on the screen.
    float x{};
    float y{};
    float height{};
    bool visible{};

    void Add(Element from, int amount) noexcept {
        const bool first = total == 0;
        life[static_cast<std::size_t>(from)] += amount;
        total += amount;
        idle = 0.0f;
        if (first) {
            element = from;
            Show();
        }
    }

    void Advance(float dt) noexcept {
        idle += dt;
        sinceUpdate += dt;
        if (shown != total && sinceUpdate >= UpdateSeconds) Show();
    }

    // The exact total, now. Also for a monster that just left the game.
    void Show() noexcept {
        shown = total;
        sinceUpdate = 0.0f;
        // The element that removed the most. Two effects of the same strength
        // pass each other all the time, so a new one needs a tenth more.
        const auto most = std::max_element(life.begin(), life.end());
        if (*most * 10 > life[static_cast<std::size_t>(element)] * 11)
            element = static_cast<Element>(most - life.begin());
    }

    float Fade() const noexcept {
        return std::clamp(
            1.0f - (idle - HoldSeconds) / FadeSeconds, 0.0f, 1.0f);
    }
    bool Gone() const noexcept { return idle >= HoldSeconds + FadeSeconds; }
};

// The totals on the screen. Their limit is apart from that of the hit numbers,
// so neither can push out the other. UI thread only.
class RunningTotals {
public:
    void Add(
            std::uint32_t unitType,
            std::uint32_t unitId,
            Element element,
            int amount) {
        auto found = std::find_if(totals_.begin(), totals_.end(),
            [&](const RunningTotal& total) {
                return total.unitId == unitId && total.unitType == unitType;
            });
        if (found == totals_.end()) {
            RunningTotal total{};
            total.unitType = unitType;
            total.unitId = unitId;
            found = totals_.insert(totals_.end(), total);
        }
        found->Add(element, amount);
    }

    void Advance(float dt) {
        for (auto& total : totals_) total.Advance(dt);
        std::erase_if(totals_,
            [](const RunningTotal& total) { return total.Gone(); });
    }

    // Once per frame, because the player can lower the limit at any time. Those
    // that wait longest for a new loss go first, then the newest ones.
    void Trim(std::size_t limit) {
        if (totals_.size() <= limit) return;
        std::stable_sort(totals_.begin(), totals_.end(),
            [](const RunningTotal& a, const RunningTotal& b) {
                return a.idle < b.idle;
            });
        totals_.erase(
            totals_.begin() + static_cast<std::ptrdiff_t>(limit), totals_.end());
    }

    void Clear() noexcept { totals_.clear(); }
    std::size_t Count() const noexcept { return totals_.size(); }
    auto begin() noexcept { return totals_.begin(); }
    auto end() noexcept { return totals_.end(); }

private:
    std::vector<RunningTotal> totals_;
};

} // namespace FloatingDamage
