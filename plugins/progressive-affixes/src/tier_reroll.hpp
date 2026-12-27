#pragma once

// The affix tier reroll, without calls into the game, so the tests can use it.
// A family is a prefix or suffix group that gives the same stats. Its tiers are
// ordered by the value they give, not by affix level: a higher level does not
// always give a higher value.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace RuffnecKk::ProgressiveAffixes {

// One property of an affix: a line of properties.txt and its numbers.
struct AffixProperty {
    std::int32_t code; // below 0: unused
    std::int32_t param;
    std::int32_t minimum;
    std::int32_t maximum;
};

// One row of magicsuffix.txt, magicprefix.txt or automagic.txt, as D2R holds it.
struct AffixRecord {
    char name[32];
    std::uint16_t nameId;
    std::uint16_t version;
    std::array<AffixProperty, 3> properties;
    std::uint8_t spawnable;
    std::uint8_t unknown1[3];
    std::int32_t level;
    std::int32_t group;
    std::int32_t maxLevel;
    std::uint8_t rare;
    std::uint8_t levelRequirement;
    std::uint8_t forClass; // 255: every class
    std::uint8_t unknown2[27];
    std::uint8_t frequency;
    std::uint8_t unknown3[9];
};
static_assert(sizeof(AffixRecord) == 0x8C);
static_assert(offsetof(AffixRecord, properties) == 0x24);
static_assert(offsetof(AffixRecord, spawnable) == 0x54);
static_assert(offsetof(AffixRecord, level) == 0x58);
static_assert(offsetof(AffixRecord, rare) == 0x64);
static_assert(offsetof(AffixRecord, frequency) == 0x82);

inline constexpr std::size_t MaxPropertySlots = 7;

// The stats and functions that one line of properties.txt applies.
struct PropertyInfo {
    std::array<std::int32_t, MaxPropertySlots> stats{}; // below 0: no stat
    std::array<std::uint8_t, MaxPropertySlots> functions{}; // 0: unused slot
};

struct Family {
    std::int32_t group{};
    std::array<std::int32_t, 3 * MaxPropertySlots> stats{};
    std::size_t statCount{};
    // Which skill, skill tab or class, for properties that name one.
    std::array<std::int64_t, 3> identity{};

    bool operator==(const Family&) const = default;
};

namespace Detail {

inline constexpr std::int32_t PoisonLengthStat = 59;
inline constexpr std::array<std::int32_t, 6> MinimumDamageStats{21, 48, 50, 52, 54, 57};
inline constexpr std::array<std::int32_t, 6> MaximumDamageStats{22, 49, 51, 53, 55, 58};
inline constexpr std::uint8_t ClassSkillsFunction = 21;
// skill tab, skill on an event, charged skill, single skill or aura
inline constexpr std::array<std::uint8_t, 4> SkillParameterFunctions{10, 11, 19, 22};

inline std::int64_t Magnitude(std::int64_t value) noexcept {
    return value < 0 ? -value : value;
}

} // namespace Detail

// lookup(code) returns the PropertyInfo of a property, or nullptr. Without it
// there is no family, and the affix is left as it is.
template <typename Lookup>
bool MakeFamily(const AffixRecord& affix, Lookup&& lookup, Family& family) noexcept {
    family = {};
    family.group = affix.group;
    std::size_t identities{};
    for (const auto& property : affix.properties) {
        if (property.code < 0) continue;
        const PropertyInfo* info = lookup(property.code);
        if (!info) return false;
        bool hasStat{};
        for (std::size_t slot = 0; slot < MaxPropertySlots; ++slot) {
            const auto function = info->functions[slot];
            if (function == 0) continue;
            if (info->stats[slot] >= 0) {
                family.stats[family.statCount++] = info->stats[slot];
                hasStat = true;
            }
        }
        const auto uses = [&](std::uint8_t function) {
            return std::find(info->functions.begin(), info->functions.end(), function)
                != info->functions.end();
        };
        // Every class shares one stat, so the property itself names the class.
        if (uses(Detail::ClassSkillsFunction)) {
            family.identity[identities++] = (std::int64_t{property.code} << 32) | 1;
        } else if (std::any_of(
                Detail::SkillParameterFunctions.begin(),
                Detail::SkillParameterFunctions.end(),
                uses)) {
            family.identity[identities++] =
                (std::int64_t{property.code} << 32)
                | (std::int64_t{static_cast<std::uint32_t>(property.param)} << 1);
        }
        // Properties without a stat, such as enhanced damage, stand for themselves.
        if (!hasStat) family.stats[family.statCount++] = -1 - property.code;
    }
    const auto end = family.stats.begin() + static_cast<std::ptrdiff_t>(family.statCount);
    std::sort(family.stats.begin(), end);
    const auto last = std::unique(family.stats.begin(), end);
    std::fill(last, end, 0);
    family.statCount = static_cast<std::size_t>(last - family.stats.begin());
    std::sort(
        family.identity.begin(),
        family.identity.begin() + static_cast<std::ptrdiff_t>(identities));
    return family.statCount != 0;
}

// How good a row is within its family: larger compares as better.
using Rank = std::array<std::int64_t, 6>;

template <typename Lookup>
Rank MakeRank(const AffixRecord& affix, Lookup&& lookup) noexcept {
    Rank rank{};
    std::size_t used{};
    std::int64_t damageLow{-1};
    std::int64_t damageHigh{-1};
    for (const auto& property : affix.properties) {
        if (property.code < 0) continue;
        const PropertyInfo* info = lookup(property.code);
        if (!info) continue;
        auto low = Detail::Magnitude(property.minimum);
        auto high = Detail::Magnitude(property.maximum);
        // Per-level and socket properties keep their size in the parameter.
        if (low == 0 && high == 0) low = high = Detail::Magnitude(property.param);
        std::int32_t onlyStat{-1};
        std::size_t stats{};
        bool poison{};
        for (std::size_t slot = 0; slot < MaxPropertySlots; ++slot) {
            if (info->functions[slot] == 0 || info->stats[slot] < 0) continue;
            onlyStat = info->stats[slot];
            poison = poison || onlyStat == Detail::PoisonLengthStat;
            ++stats;
        }
        // Poison is a rate over its length; compare the damage it does in total.
        if (poison) {
            low = (low * Detail::Magnitude(property.param) + 128) / 256;
            high = (high * Detail::Magnitude(property.param) + 128) / 256;
        }
        const auto isIn = [&](const auto& list) {
            return stats == 1 && std::find(list.begin(), list.end(), onlyStat) != list.end();
        };
        if (isIn(Detail::MinimumDamageStats)) damageLow = low;
        if (isIn(Detail::MaximumDamageStats)) damageHigh = high;
        rank[used++] = high;
        rank[used++] = low;
    }
    // A minimum and a maximum damage property together are one damage range.
    if (damageLow >= 0 && damageHigh >= 0) rank = {damageHigh, damageLow};
    return rank;
}

// What the item allows. The item types are checked by the game itself.
struct AffixRoll {
    std::int32_t affixLevel{};
    std::int32_t magicLevel{}; // of the base item
    std::int32_t itemClass{8}; // 8: every class
    std::int32_t itemVersion{100};
    bool needsRare{};
};

// The level affixes compare with, from the item, its base and its magic level.
inline std::int32_t AffixLevel(
        std::int32_t itemLevel,
        std::int32_t baseLevel,
        std::int32_t magicLevel) noexcept {
    auto level = std::max(itemLevel, baseLevel);
    if (magicLevel != 0) level += magicLevel;
    else if (level < 99 - baseLevel / 2) level -= baseLevel / 2;
    else level = level * 2 - 99;
    return std::clamp(level, 1, 99);
}

inline bool CanRoll(const AffixRecord& affix, const AffixRoll& roll) noexcept {
    if (affix.spawnable == 0 || affix.frequency == 0) return false;
    if (affix.version >= 100 && roll.itemVersion < 100) return false;
    if (affix.level > roll.affixLevel) return false;
    if (affix.maxLevel != 0 && roll.affixLevel > affix.maxLevel) return false;
    if (roll.needsRare && affix.rare == 0) return false;
    return affix.forClass == 255 || roll.itemClass == 8 || affix.forClass == roll.itemClass;
}

// The game's own weight: a base with a magic level also prefers high levels.
inline std::uint32_t AffixWeight(const AffixRecord& affix, const AffixRoll& roll) noexcept {
    const auto level = roll.magicLevel != 0 ? std::max(affix.level, 0) : 1;
    return static_cast<std::uint32_t>(affix.frequency) * static_cast<std::uint32_t>(level);
}

// Whether the picker returned the row it was asked for. It picks at random when
// that row cannot roll, which the affix-count settings rely on: they ask for row 1
// only to make sure an affix is taken. wanted counts from 1 within the prefix or
// suffix file, which starts after firstIndex rows.
inline bool IsRequestedRow(
        std::uint32_t picked,
        std::uint32_t firstIndex,
        std::int32_t wanted) noexcept {
    return wanted > 0 && picked == firstIndex + static_cast<std::uint32_t>(wanted);
}

struct TierCandidate {
    std::uint32_t id{};
    std::uint32_t weight{};
    Rank rank{};
};

inline constexpr std::uint32_t FullWeighting = 10'000; // 100.00%

// Rolls again with a chance of the weighting, and keeps the better of the two.
// With leanByTier the chance is weighting + weighting * (1 - weighting) * lean,
// where lean runs from 1 at the lowest tier to -1 at the top one. So 0 and 100%
// stay as they are, and equally common tiers average out to the weighting. candidates are the rows of one
// family that the item can roll, the picked one included. rng(range) returns
// 0 to range - 1.
template <typename Rng>
std::uint32_t RerollTier(
        std::span<const TierCandidate> candidates,
        std::uint32_t picked,
        std::uint32_t weighting,
        Rng&& rng,
        bool leanByTier = true) noexcept {
    const TierCandidate* current{};
    for (const auto& candidate : candidates) {
        if (candidate.id == picked) current = &candidate;
    }
    if (!current || weighting == 0) return picked;

    std::uint32_t tiers{};
    std::uint32_t atOrAbove{};
    std::uint32_t total{};
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        const auto& candidate = candidates[index];
        total += candidate.weight;
        const auto seen = std::any_of(
            candidates.begin(),
            candidates.begin() + static_cast<std::ptrdiff_t>(index),
            [&](const auto& earlier) { return earlier.rank == candidate.rank; });
        if (seen) continue;
        ++tiers;
        if (candidate.rank >= current->rank) ++atOrAbove;
    }
    // Nothing is better than the top tier, so there is nothing to roll.
    if (atOrAbove <= 1 || total == 0) return picked;

    const std::int64_t full = FullWeighting;
    const std::int64_t base = std::min(weighting, FullWeighting);
    const std::int64_t steps = tiers - 1; // at least 1: something is above the pick
    const std::int64_t below = tiers - atOrAbove;
    const auto lean = leanByTier ? (full - base) * (steps - 2 * below) : 0;
    // The chance is threshold out of full * steps.
    const auto threshold = base * (full * steps + lean) / full;
    if (rng(static_cast<std::uint32_t>(full * steps)) >= threshold) return picked;

    auto roll = rng(total);
    for (const auto& candidate : candidates) {
        if (roll < candidate.weight) {
            return candidate.rank > current->rank ? candidate.id : picked;
        }
        roll -= candidate.weight;
    }
    return picked;
}

} // namespace RuffnecKk::ProgressiveAffixes
