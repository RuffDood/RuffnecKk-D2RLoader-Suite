#include "policy.hpp"
#include "rare_patch.hpp"
#include "relay.hpp"
#include "tier_reroll.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace RuffnecKk::ProgressiveAffixes;

namespace {

void Check(bool condition) {
    if (!condition) throw std::runtime_error("progressive affix policy check failed");
}

Config Parse(std::string_view text) {
    std::istringstream input{std::string(text)};
    return ParseConfig(input);
}

bool Throws(std::string_view text) {
    try {
        static_cast<void>(Parse(text));
        return false;
    } catch (const std::invalid_argument&) {
        return true;
    }
}

void CheckDistribution(
        const WeightedCategory& category,
        std::int32_t itemLevel,
        const std::vector<std::uint32_t>& expected) {
    const auto* step = FindStep(category.steps, itemLevel);
    Check(step != nullptr);
    std::vector<std::uint32_t> actual(category.counts.size());
    for (std::uint32_t roll = 0; roll < TotalWeight(*step); ++roll) {
        const auto count = PickWeightedCount(category, *step, roll);
        const auto position = std::find(category.counts.begin(), category.counts.end(), count);
        Check(position != category.counts.end());
        ++actual[static_cast<std::size_t>(position - category.counts.begin())];
    }
    Check(actual == expected);
}

PropertyInfo Property(std::initializer_list<std::pair<int, int>> slots) {
    PropertyInfo info;
    info.stats.fill(-1);
    std::size_t slot{};
    for (const auto& [function, stat] : slots) {
        info.functions[slot] = static_cast<std::uint8_t>(function);
        info.stats[slot++] = stat;
    }
    return info;
}

AffixRecord Affix(std::int32_t group, AffixProperty first, AffixProperty second = {-1, 0, 0, 0}) {
    AffixRecord affix{};
    affix.group = group;
    affix.properties = {first, second, AffixProperty{-1, 0, 0, 0}};
    return affix;
}

void CheckTiers() {
    // 0 life, 1-2 attack speed, 3 poison, 4-5 class skills, 6 enhanced damage,
    // 7 fire range, 8-9 fire minimum and maximum, 10 charged skill
    const std::vector<PropertyInfo> properties{
        Property({{1, 7}}),
        Property({{8, 93}}),
        Property({{8, 93}}),
        Property({{15, 57}, {16, 58}, {17, 59}}),
        Property({{21, 83}}),
        Property({{21, 83}}),
        Property({{7, -1}}),
        Property({{15, 48}, {16, 49}}),
        Property({{1, 48}}),
        Property({{1, 49}}),
        Property({{19, 204}}),
    };
    const auto lookup = [&](std::int32_t code) -> const PropertyInfo* {
        return code >= 0 && static_cast<std::size_t>(code) < properties.size()
            ? &properties[static_cast<std::size_t>(code)]
            : nullptr;
    };
    const auto family = [&](const AffixRecord& affix) {
        Family result;
        Check(MakeFamily(affix, lookup, result));
        return result;
    };
    Check(family(Affix(1, {0, 0, 1, 5})) == family(Affix(1, {0, 0, 81, 100})));
    Check(family(Affix(1, {0, 0, 1, 5})) != family(Affix(2, {0, 0, 1, 5})));
    Check(family(Affix(7, {1, 0, 10, 10})) == family(Affix(7, {2, 0, 30, 30})));
    Check(family(Affix(9, {4, 0, 1, 1})) != family(Affix(9, {5, 0, 1, 1})));
    Check(family(Affix(3, {10, 36, 20, 1})) == family(Affix(3, {10, 36, 40, 5})));
    Check(family(Affix(3, {10, 36, 20, 1})) != family(Affix(3, {10, 47, 20, 1})));
    Check(family(Affix(4, {6, 0, 10, 20})) != family(Affix(4, {0, 0, 10, 20})));
    Check(family(Affix(5, {7, 0, 1, 3})) == family(Affix(5, {8, 0, 1, 1}, {9, 0, 3, 3})));
    Family unknown;
    Check(!MakeFamily(Affix(1, {99, 0, 1, 1}), lookup, unknown));

    const auto rank = [&](const AffixRecord& affix) { return MakeRank(affix, lookup); };
    Check(rank(Affix(1, {0, 0, 31, 40})) > rank(Affix(1, {0, 0, 11, 20})));
    // Requirement reductions are negative: the larger reduction is better.
    Check(rank(Affix(1, {0, 0, -30, -30})) > rank(Affix(1, {0, 0, -20, -20})));
    // Per-level properties keep their size in the parameter.
    Check(rank(Affix(1, {0, 6, 0, 0})) > rank(Affix(1, {0, 4, 0, 0})));
    // A lower poison rate over a longer time can be the better affix.
    Check(rank(Affix(6, {3, 150, 100, 100})) > rank(Affix(6, {3, 50, 120, 120})));
    Check(rank(Affix(5, {8, 0, 1, 1}, {9, 0, 3, 3})) == rank(Affix(5, {7, 0, 1, 3})));

    // Four tiers with weights 4/3/2/1; two rows share the second tier.
    const std::vector<TierCandidate> candidates{
        {10, 4, {1}}, {11, 2, {2}}, {12, 1, {2}}, {13, 2, {3}}, {14, 1, {4}},
    };
    const auto reroll = [&](std::uint32_t picked, std::uint32_t weighting,
                            std::initializer_list<std::uint32_t> values, std::size_t calls) {
        std::vector<std::uint32_t> queue(values);
        std::size_t used{};
        const auto result = RerollTier(candidates, picked, weighting, [&](std::uint32_t range) {
            Check(used < queue.size() && queue[used] < range);
            return queue[used++];
        });
        Check(used == calls);
        return result;
    };
    Check(reroll(10, 0, {}, 0) == 10);
    Check(reroll(14, FullWeighting, {}, 0) == 14);
    Check(reroll(99, FullWeighting, {}, 0) == 99);
    // Four tiers at 50%, out of 30000: the lowest rolls again 75% of the time,
    // the second 58.33% and the third 41.67%.
    Check(reroll(10, 5000, {22'499, 9}, 2) == 14);
    Check(reroll(10, 5000, {22'500}, 1) == 10);
    Check(reroll(11, 5000, {17'499, 9}, 2) == 14);
    Check(reroll(11, 5000, {17'500}, 1) == 11);
    Check(reroll(13, 5000, {12'499, 9}, 2) == 14);
    Check(reroll(13, 5000, {12'500}, 1) == 13);
    // A weighting above 100% counts as 100%.
    Check(reroll(13, 2 * FullWeighting, {29'999, 9}, 2) == 14);
    // A second roll that is not better keeps the first, the same tier included.
    Check(reroll(13, FullWeighting, {0, 0}, 2) == 13);
    Check(reroll(11, FullWeighting, {0, 6}, 2) == 11);

    // The exact odds at full weighting over every pair of rolls.
    std::array<std::uint32_t, 4> counts{};
    const std::vector<TierCandidate> even{{0, 1, {1}}, {1, 1, {2}}, {2, 1, {3}}, {3, 1, {4}}};
    for (std::uint32_t first = 0; first < 4; ++first) {
        for (std::uint32_t chance = 0; chance < 4; ++chance) {
            for (std::uint32_t second = 0; second < 4; ++second) {
                bool decided{};
                ++counts[RerollTier(even, first, FullWeighting, [&](std::uint32_t range) {
                    if (decided) return second;
                    decided = true;
                    return chance * range / 4;
                })];
            }
        }
    }
    // Full weighting is the better of two rolls, with or without the lean.
    Check(counts == std::array<std::uint32_t, 4>{4, 12, 20, 28});
    counts = {};
    for (std::uint32_t first = 0; first < 4; ++first) {
        for (std::uint32_t chance = 0; chance < 4; ++chance) {
            for (std::uint32_t second = 0; second < 4; ++second) {
                bool decided{};
                ++counts[RerollTier(even, first, FullWeighting, [&](std::uint32_t range) {
                    if (decided) return second;
                    decided = true;
                    return chance * range / 4;
                }, false)];
            }
        }
    }
    Check(counts == std::array<std::uint32_t, 4>{4, 12, 20, 28});
    // Without the lean the third tier rolls again half the time at 50%.
    std::uint32_t call{};
    Check(RerollTier(candidates, 13, 5000, [&](std::uint32_t range) {
        return call++ == 0 ? range / 2 - 1 : 9;
    }, false) == 14);

    Check(IsRequestedRow(786, 785, 1));
    Check(!IsRequestedRow(912, 785, 1));
    Check(!IsRequestedRow(1, 0, 0));
    Check(!IsRequestedRow(1, 0, -1));

    AffixRecord row = Affix(1, {0, 0, 1, 1});
    row.spawnable = 1;
    row.frequency = 3;
    row.level = 20;
    row.forClass = 255;
    AffixRoll roll{.affixLevel = 20};
    Check(CanRoll(row, roll));
    Check(AffixWeight(row, roll) == 3);
    roll.magicLevel = 3;
    Check(AffixWeight(row, roll) == 60);
    roll.needsRare = true;
    Check(!CanRoll(row, roll));
    row.rare = 1;
    Check(CanRoll(row, roll));
    row.maxLevel = 19;
    Check(!CanRoll(row, roll));
    Check(AffixLevel(1, 1, 0) == 1);
    Check(AffixLevel(50, 20, 0) == 40);
    Check(AffixLevel(99, 1, 0) == 99);
}

void CheckTierConfig(const Config& shipped) {
    // The shipped rows rise with the item level and with magic < rare < crafted.
    Check(!shipped.affixTiersEnabled);
    Check(shipped.affixTiers.size() == 4);
    Check(shipped.dynamicRerollPercentage);
    std::array<std::uint32_t, AffixTierQualities> previous{};
    for (const auto& step : shipped.affixTiers) {
        for (std::size_t quality = 0; quality < AffixTierQualities; ++quality) {
            Check(step.weights[quality] > previous[quality]);
            if (quality != 0) Check(step.weights[quality] > step.weights[quality - 1]);
        }
        previous = step.weights;
    }

    const std::string table = "[plugin]\nenabled = false\n[affix_tiers]\n";
    // Rows are ordered by level, however the file lists them.
    const auto set = Parse(table + "from_level_45 = [20, 12.5, 100]\nfrom_level_10 = [0, 1, 0]\n");
    Check(AnyAffixTiers(set.affixTiers));
    Check(AffixTierWeight(set.affixTiers, 0, 9) == 0);
    Check(AffixTierWeight(set.affixTiers, 1, 9) == 0);
    Check(AffixTierWeight(set.affixTiers, 1, 10) == 100);
    Check(AffixTierWeight(set.affixTiers, 0, 44) == 0);
    Check(AffixTierWeight(set.affixTiers, 0, 45) == 2000);
    Check(AffixTierWeight(set.affixTiers, 1, 99) == 1250);
    Check(AffixTierWeight(set.affixTiers, 2, 99) == 10000);
    Check(!AnyAffixTiers(Parse("[plugin]\nenabled = false\n").affixTiers));
    Check(!AnyAffixTiers(Parse(table + "from_level_1 = [0, 0, 0]\n").affixTiers));
    Check(Throws(table + "from_level_1 = [101, 0, 0]\n"));
    Check(Throws(table + "from_level_1 = [1, 2]\n"));
    Check(Throws(table + "from_level_0 = [1, 2, 3]\n"));
    Check(Throws(table + "from_level_1 = [1, 2, 3]\nfrom_level_01 = [1, 2, 3]\n"));
    Check(Throws(table + "magic = 50\n"));
    Check(!Parse(table + "from_level_1 = [1, 2, 3]\n").affixTiersEnabled);
    Check(Parse(table + "enabled = true\n").affixTiersEnabled);
    Check(Throws(table + "enabled = 1\n"));
    Check(Parse(table).dynamicRerollPercentage);
    Check(!Parse(table + "dynamic_reroll_percentage = false\n").dynamicRerollPercentage);
    Check(Throws(table + "dynamic_reroll_percentage = 1\n"));
    Check(Throws(table + "[affix_tiers]\n"));
}

} // namespace

int main(int argc, char** argv) {
    Check(argc == 2);
    std::ifstream shipped(argv[1]);
    Check(shipped.is_open());
    const auto config = ParseConfig(shipped);
    Check(config.enabled);
    Check(!config.diagnostics);
    Check(config.magic.size() == 4);
    Check(config.rare.size() == 2);
    Check(config.crafted.size() == 1);
    CheckTierConfig(config);
    CheckTiers();

    Check(config.magic[0].name == "weapons_and_armor");
    Check(config.magic[0].steps[0].minimumItemLevel == 65);
    Check(config.magic[1].steps[0].minimumItemLevel == 85);
    Check(config.magic[2].steps[0].minimumItemLevel == 90);
    Check(config.magic[3].itemTypes[0].wildcard);
    Check(FindStep(config.magic[0].steps, 64) == nullptr);
    Check(FindStep(config.magic[0].steps, 65)->minimumAffixes == 2);

    Check(config.rare[0].name == "rare_jewels");
    CheckDistribution(config.rare[0], 1, {5000, 5000});
    CheckDistribution(config.rare[0], 44, {5000, 5000});
    CheckDistribution(config.rare[0], 45, {3750, 6250});
    CheckDistribution(config.rare[0], 64, {3750, 6250});
    CheckDistribution(config.rare[0], 65, {2500, 7500});
    CheckDistribution(config.rare[0], 84, {2500, 7500});
    CheckDistribution(config.rare[0], 85, {0, 10000});
    CheckDistribution(config.rare[1], 1, {1250, 3750, 3750, 1250});
    CheckDistribution(config.rare[1], 44, {1250, 3750, 3750, 1250});
    CheckDistribution(config.rare[1], 45, {0, 2500, 5000, 2500});
    CheckDistribution(config.rare[1], 65, {0, 0, 5000, 5000});
    CheckDistribution(config.rare[1], 85, {0, 0, 0, 10000});
    CheckDistribution(config.crafted[0], 1, {4000, 2000, 2000, 2000});
    CheckDistribution(config.crafted[0], 31, {0, 6000, 2000, 2000});
    CheckDistribution(config.crafted[0], 51, {0, 0, 8000, 2000});
    CheckDistribution(config.crafted[0], 71, {0, 0, 0, 10000});

    const auto legacy = Parse(R"toml(
[plugin]
enabled = true
diagnostics = false
[[rare.categories]]
name = "jewels"
item_types = ["jewl"]
counts = [3, 4]
[[rare.categories.steps]]
minimum_item_level = 1
weights = [1, 1]
[[rare.categories]]
name = "all_other_items"
item_types = ["*"]
counts = [3, 4, 5, 6]
[[rare.categories.steps]]
minimum_item_level = 1
weights = [1, 3, 3, 1]
)toml");
    Check(legacy.rare.size() == 2);
    CheckDistribution(legacy.rare[0], 1, {1, 1});

    // A file D2RLoader 1.4.2 mixed: advanced categories, then the simple-format defaults it appended.
    const std::string advanced = R"toml(
[plugin]
enabled = true
[[rare.categories]]
name = "regular_rare_items"
item_types = ["*"]
counts = [3, 4, 5, 6]
[[rare.categories.steps]]
minimum_item_level = 1
weights = [0, 0, 0, 1]
[diagnostics]
enabled = false
)toml";
    const std::string appended = R"toml(
[crafted]
from_level_1 = [40, 20, 20, 20]
[magic]
weapons_and_armor = 65
jewels_rings_and_amulets = 85
charms = 90
[rare_jewels]
from_level_1 = [50, 50]
[regular_rare_items]
from_level_1 = [12.5, 37.5, 37.5, 12.5]
)toml";
    const auto mixed = Parse(advanced + appended);
    Check(mixed.ignoredSimpleTables
        == std::vector<std::string>{"magic", "rare_jewels", "regular_rare_items", "crafted"});
    Check(mixed.magic.empty() && mixed.crafted.empty() && mixed.rare.size() == 1);
    CheckDistribution(mixed.rare[0], 1, {0, 0, 0, 1});
    Check(Parse(appended + advanced).rare.size() == 1);
    Check(Parse(advanced).ignoredSimpleTables.empty());
    Check(config.ignoredSimpleTables.empty());
    // A mistake is still refused: in the advanced tables, and in a value or key of an ignored one.
    Check(Throws(advanced + "[crafted]\nfrom_level_1 = [40, 20, twenty, 20]\n"));
    Check(Throws(advanced + "[magic]\ncharm = 90\n"));
    Check(Throws(advanced + "[magic]\ncharms = high\n"));
    Check(Throws(advanced + "[unknown]\n"));
    Check(Throws(advanced + "[[rare.categories]]\nname = \"late\"\nitem_types = [\"ring\"]\ncounts = [3]\n" + appended));

    // The legacy [plugin] diagnostics key, then the [diagnostics] table D2RLoader appended, in either format.
    const auto legacyAdvanced = [](const std::string& legacyValue) {
        return "[plugin]\nenabled = true\ndiagnostics = " + legacyValue + R"toml(
[[rare.categories]]
name = "regular_rare_items"
item_types = ["*"]
counts = [3, 4, 5, 6]
[[rare.categories.steps]]
minimum_item_level = 1
weights = [0, 0, 0, 1]
)toml";
    };
    const std::string diagnosticsOff = "[diagnostics]\nenabled = false\n";
    const std::string diagnosticsOn = "[diagnostics]\nenabled = true\n";
    const auto legacyOn = Parse(legacyAdvanced("true") + diagnosticsOff + appended);
    Check(legacyOn.diagnostics);
    Check(legacyOn.ignoredDiagnosticsTable);
    Check(legacyOn.ignoredSimpleTables.size() == 4);
    Check(!Parse(legacyAdvanced("false") + diagnosticsOn).diagnostics);
    Check(Parse(diagnosticsOff + legacyAdvanced("true")).diagnostics);
    Check(!Parse(legacyAdvanced("true")).ignoredDiagnosticsTable);
    Check(!mixed.ignoredDiagnosticsTable);
    const auto legacySimple = Parse("[plugin]\nenabled = true\ndiagnostics = true\n" + appended + diagnosticsOff);
    Check(legacySimple.diagnostics);
    Check(legacySimple.ignoredDiagnosticsTable);
    Check(legacySimple.ignoredSimpleTables.empty());
    Check(legacySimple.magic.size() == 4 && legacySimple.rare.size() == 2 && legacySimple.crafted.size() == 1);
    Check(!Parse("[plugin]\nenabled = true\ndiagnostics = false\n" + appended + diagnosticsOn).diagnostics);
    Check(Throws("[plugin]\nenabled = true\ndiagnostics = true\n" + appended + diagnosticsOff + diagnosticsOff));
    Check(Throws("[plugin]\nenabled = true\ndiagnostics = true\ndiagnostics = true\n" + appended + diagnosticsOff));
    Check(Throws("[plugin]\nenabled = true\ndiagnostics = true\n" + appended + "[diagnostics]\nenabled = 0\n"));
    Check(Throws(legacyAdvanced("true") + diagnosticsOff + diagnosticsOff));
    Check(Throws(advanced + diagnosticsOff));
    Check(Throws(legacyAdvanced("true\ndiagnostics = true") + diagnosticsOff));
    Check(Throws(legacyAdvanced("true") + diagnosticsOff + "enabled = false\n"));
    Check(Throws(legacyAdvanced("true") + "[diagnostics]\nenable = false\n"));
    Check(Throws(legacyAdvanced("true") + "[diagnostics]\nenabled = 0\n"));
    Check(Throws(legacyAdvanced("1") + diagnosticsOff));

    const auto diagnostics = Parse(R"toml(
[plugin]
enabled = false
[diagnostics]
enabled = true
)toml");
    Check(!diagnostics.enabled);
    Check(diagnostics.diagnostics);
    const auto legacyDisabled = Parse(R"toml(
[plugin]
enabled = false
diagnostics = false
[diagnostics]
enabled = true
)toml");
    Check(!legacyDisabled.enabled && !legacyDisabled.diagnostics && legacyDisabled.ignoredDiagnosticsTable);

    const auto disabled = Parse("[plugin]\nenabled = false\n");
    Check(!disabled.enabled);
    Check(disabled.magic.empty());

    Check(Throws("[plugin]\nenabled = true\nunknown = false\n"));
    Check(Throws("[plugin]\nenabled = 1\n"));
    Check(Throws("[plugin]\nenabled = true\n"));
    Check(Throws(R"toml(
[plugin]
enabled = true
[magic]
weapons_and_armor = 65
jewels_rings_and_amulets = 85
charms = 90
[rare_jewels]
from_level_1 = [50, 49.9]
[regular_rare_items]
from_level_1 = [12.5, 37.5, 37.5, 12.5]
[crafted]
from_level_1 = [40, 20, 20, 20]
)toml"));
    Check(Throws(R"toml(
[plugin]
enabled = true
[magic]
weapons_and_armor = 65
jewels_rings_and_amulets = 85
charms = 90
[rare_jewels]
from_level_1 = [50, 25, 25]
[regular_rare_items]
from_level_1 = [12.5, 37.5, 37.5, 12.5]
[crafted]
from_level_1 = [40, 20, 20, 20]
)toml"));
    Check(Throws(R"toml(
[plugin]
enabled = true
[magic]
weapons_and_armor = 65
jewels_rings_and_amulets = 85
charms = 90
[rare_jewels]
from_level_1 = [37.555, 62.445]
[regular_rare_items]
from_level_1 = [12.5, 37.5, 37.5, 12.5]
[crafted]
from_level_1 = [40, 20, 20, 20]
)toml"));
    Check(Throws(R"toml(
[plugin]
enabled = true
[magic]
weapons_and_armor = 65
jewels_rings_and_amulets = 85
charms = 90
[rare_jewels]
from_level_45 = [50, 50]
[regular_rare_items]
from_level_1 = [12.5, 37.5, 37.5, 12.5]
[crafted]
from_level_1 = [40, 20, 20, 20]
)toml"));
    // Mixed with an advanced category that has no step.
    Check(Throws(R"toml(
[plugin]
enabled = true
[magic]
weapons_and_armor = 65
jewels_rings_and_amulets = 85
charms = 90
[rare_jewels]
from_level_1 = [50, 50]
[regular_rare_items]
from_level_1 = [12.5, 37.5, 37.5, 12.5]
[crafted]
from_level_1 = [40, 20, 20, 20]
[[rare.categories]]
name = "fallback"
item_types = ["*"]
counts = [3, 4]
)toml"));
    Check(Throws(R"toml(
[plugin]
enabled = true
[[rare.categories]]
name = "fallback"
item_types = ["*"]
counts = [3, 4]
[[rare.categories.steps]]
minimum_item_level = 1
weights = [1]
)toml"));
    Check(Throws(R"toml(
[plugin]
enabled = true
[[crafted.categories]]
name = "fallback"
item_types = ["*"]
counts = [1, 2, 3, 4]
[[crafted.categories.steps]]
minimum_item_level = 1
weights = [0, 0, 0, 0]
)toml"));
    Check(Throws(R"toml(
[plugin]
enabled = true
[[magic.categories]]
name = "fallback"
item_types = ["*"]
[[magic.categories.steps]]
minimum_item_level = 1
minimum_affixes = 3
)toml"));
    Check(Throws(R"toml(
[plugin]
enabled = true
[[magic.categories]]
name = "fallback"
item_types = ["*"]
[[magic.categories.steps]]
minimum_item_level = 1
minimum_affixes = 1
[[magic.categories]]
name = "late"
item_types = ["weap"]
[[magic.categories.steps]]
minimum_item_level = 65
minimum_affixes = 2
)toml"));
    Check(Throws(R"toml(
[plugin]
enabled = true
[[magic.categories]]
name = "invalid_code"
item_types = ["too-long"]
[[magic.categories.steps]]
minimum_item_level = 1
minimum_affixes = 2
[[magic.categories]]
name = "fallback"
item_types = ["*"]
[[magic.categories.steps]]
minimum_item_level = 1
minimum_affixes = 1
)toml"));

    constexpr auto target = std::uintptr_t{0x1122334455667788ULL};
    std::array<std::uint8_t, RelayStride> relay{};
    BuildPreservingFirstTwoArgumentsRelay(relay, target);
    constexpr std::array<std::uint8_t, 25> expected{
        0x51,
        0x52,
        0x48, 0x83, 0xEC, 0x28,
        0x48, 0xB8,
        0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,
        0xFF, 0xD0,
        0x48, 0x83, 0xC4, 0x28,
        0x5A,
        0x59,
        0xC3,
    };
    Check(std::equal(expected.begin(), expected.end(), relay.begin()));
    Check(std::all_of(
        relay.begin() + static_cast<std::ptrdiff_t>(expected.size()),
        relay.end(),
        [](std::uint8_t byte) { return byte == 0xCC; }));

    constexpr auto rareSite = std::uintptr_t{0x000000014058BC90ULL};
    constexpr auto rareRelay = rareSite + 0x1000;
    constexpr auto rareReturn = rareSite + RareSelectionPatchSize;
    std::array<std::uint8_t, RareSelectionPatchSize> rarePatch{};
    Check(BuildRareSelectionPatch(rarePatch, rareSite, rareRelay, rareReturn));
    constexpr std::array<std::uint8_t, RareSelectionPatchSize> expectedRarePatch{
        0xE8, 0xFB, 0x0F, 0x00, 0x00,
        0x44, 0x8B, 0xE0,
        0x4C, 0x8B, 0xCB,
        0xE9, 0x0E, 0x00, 0x00, 0x00,
        0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
        0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
    };
    Check(rarePatch == expectedRarePatch);

    std::int32_t callDisplacement{};
    std::memcpy(&callDisplacement, rarePatch.data() + 1, sizeof(callDisplacement));
    Check(rareSite + 5 + callDisplacement == rareRelay);
    std::int32_t jumpDisplacement{};
    std::memcpy(&jumpDisplacement, rarePatch.data() + 12, sizeof(jumpDisplacement));
    Check(rareSite + 16 + jumpDisplacement == rareReturn);
    Check(std::all_of(
        rarePatch.begin() + 16,
        rarePatch.end(),
        [](std::uint8_t byte) { return byte == 0x90; }));

    constexpr std::array<std::uint8_t, 3> stackCorruptingEncoding{
        0x41, 0x8B, 0xE0,
    };
    Check(std::search(
        rarePatch.begin(),
        rarePatch.end(),
        stackCorruptingEncoding.begin(),
        stackCorruptingEncoding.end()) == rarePatch.end());

    auto unchanged = rarePatch;
    Check(!BuildRareSelectionPatch(
        unchanged,
        rareSite,
        rareSite + static_cast<std::uintptr_t>(std::numeric_limits<std::int32_t>::max()) + 6,
        rareReturn));
    Check(unchanged == rarePatch);
    return 0;
}
