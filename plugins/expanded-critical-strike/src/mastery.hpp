// The critical chance of a weapon mastery, as the game reads it for a melee hit (D2R 0x33D4F0, kind 2).
#pragma once
#include <D2RLPlugin/api.h>
#include <D2RLPlugin/data_tables.h>
#include <D2RLPlugin/inventory.h>
#include <D2RLPlugin/item.h>
#include <D2RLPlugin/stats.h>

#include <cstdint>

namespace ecs {

inline constexpr uint32_t StatMasteryMeleeCritical = 344;  // ItemStatCost.txt row passive_mastery_melee_crit

struct MasteryServices {
	const D2RL::StatService* stats = nullptr;
	const D2RL::InventoryService* inventory = nullptr;
	const D2RL::ItemService* items = nullptr;
	const D2RL::DataTableService* tables = nullptr;
};

[[nodiscard]] auto HasMasteryServices(const MasteryServices& services) noexcept -> bool;

// The highest critical chance among the masteries that apply to the unit's weapon, or 0. The weapon is the usable one in
// the right hand, else the usable one in the left hand; with two weapons the game may take the left one. False when
// D2RLoader refused a read: the chance then covers what could be read. Game thread only.
[[nodiscard]] auto ReadMasteryCritical(const D2RL::PluginContext* context, const MasteryServices& services, D2RL::UnitHandle unit,
                                       int32_t* chance) noexcept -> bool;

}  // namespace ecs
