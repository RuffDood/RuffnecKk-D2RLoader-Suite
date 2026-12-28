#include "mastery.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>

namespace ecs {

namespace {

namespace inventory = D2RL::Inventory;
namespace tables = D2RL::DataTables;

constexpr uint32_t WeaponStateFieldEnd = offsetof(D2RL::InventoryService, getWeaponState) + sizeof(inventory::GetWeaponStateFn);
// isItemOfType comes after getItemInfoForUnit
constexpr uint32_t ItemTypeFieldEnd = offsetof(D2RL::ItemService, isItemOfType) + sizeof(D2RL::Items::IsItemOfTypeFn);

constexpr inventory::ItemTypeFourCC Weapon = inventory::MakeItemTypeFourCC("weap");
constexpr inventory::ItemTypeFourCC MeleeWeapon = inventory::MakeItemTypeFourCC("mele");

// The layer of a mastery stat: the ItemTypes row in the low 14 bits (0: any weapon), and in the high 2 bits
// Skills.txt's passivereqweaponcount
constexpr uint32_t LayerTypeMask = 0x3FFF, LayerCountShift = 14, LayerCountMask = 3;
constexpr uint32_t OneWeapon = 1, TwoWeapons = 2;

// The masteries are read this many at a time. There is no limit on them: D2RLoader 1.4.2 reads them all
// (D2RCore+0x55D370); only the game's own function, which it replaces, stopped at 32.
constexpr uint32_t BatchSize = 32;

struct Masteries {
	uint32_t skip = 0;  // those of the batches before this one
	uint32_t count = 0;
	uint32_t layers[BatchSize] {};
	int32_t chances[BatchSize] {};
};

auto __cdecl CollectMastery(const D2RL::PluginContext*, const D2RL::Stats::StatEntry* entry, void* user) noexcept -> D2RL::Units::Visit {
	auto& found = *static_cast<Masteries*>(user);
	if (entry->statId == StatMasteryMeleeCritical) {
		if (found.skip > 0) {
			--found.skip;
			return D2RL::Units::Visit::Continue;
		}
		found.layers[found.count] = entry->layer;
		found.chances[found.count] = entry->value;
		++found.count;
	}
	return found.count < BatchSize ? D2RL::Units::Visit::Continue : D2RL::Units::Visit::Stop;
}

auto IsType(const D2RL::PluginContext* context, const MasteryServices& services, D2RL::UnitHandle item, inventory::ItemTypeFourCC type,
            bool* result) noexcept -> bool {
	return services.items->isItemOfType(context, item, type, result) == D2RL::Items::Result::Success;
}

// What the game counts in one hand: nothing when the item there is broken or cannot be equipped (0x36AD20)
struct Hand {
	bool weapon = false, melee = false;
};

auto ReadHand(const D2RL::PluginContext* context, const MasteryServices& services, D2RL::UnitHandle item, Hand* hand) noexcept -> bool {
	*hand = {};
	if (item == D2RL::InvalidUnitHandle) {
		return true;
	}
	D2RL::Items::ItemInfo info {.structSize = D2RL::Items::ItemInfoSize};
	if (services.items->getItemInfoForUnit(context, item, &info) != D2RL::Items::Result::Success) {
		return false;
	}
	if ((info.nativeFlags & (D2RL::Items::ItemFlagBroken | D2RL::Items::ItemFlagNoEquip)) != 0) {
		return true;
	}
	return IsType(context, services, item, Weapon, &hand->weapon) && IsType(context, services, item, MeleeWeapon, &hand->melee);
}

auto ReadBatch(const D2RL::PluginContext* context, const MasteryServices& services, D2RL::UnitHandle unit, uint32_t skip,
               Masteries* found) noexcept -> bool {
	*found = {.skip = skip};
	return services.stats->forEachStat(context, unit, D2RL::Stats::ValueKind::Effective, CollectMastery, found, nullptr) ==
	       D2RL::Stats::Result::Success;
}

auto TypeCode(const D2RL::PluginContext* context, const MasteryServices& services, tables::Bank bank, uint32_t type,
              inventory::ItemTypeFourCC* code) noexcept -> bool {
	tables::RowView row {.structSize = tables::RowViewSize};
	tables::ColumnInfo column {.structSize = tables::ColumnInfoSize};
	tables::ColumnValue value {.structSize = tables::ColumnValueSize, .type = tables::ColumnType::Code};
	if (services.tables->getRow(context, bank, tables::TableId::ItemTypes, type, &row) != tables::Result::Success ||
	    (services.tables->getColumnInfo(context, tables::TableId::ItemTypes, "Code", &column) != tables::Result::Success &&
	     services.tables->getColumnInfo(context, tables::TableId::ItemTypes, "code", &column) != tables::Result::Success) ||
	    services.tables->readColumn(context, &row, &column, &value) != tables::Result::Success) {
		return false;
	}
	static_assert(sizeof(*code) == sizeof(value.code));
	std::memcpy(code, &value.code, sizeof(*code));
	// The code goes to isItemOfType as the table has it. A short one ends in a space ("axe "), and D2RLoader 1.4.2 does
	// not match it with the zero byte that ItemTypeFourCC describes.
	return true;
}

}  // namespace

auto HasMasteryServices(const MasteryServices& services) noexcept -> bool {
	return D2RL::HasStatServiceField(services.stats, D2RL::StatServiceForEachStatFieldEnd) &&
	       D2RL::HasInventoryServiceField(services.inventory, WeaponStateFieldEnd) &&
	       D2RL::HasItemServiceField(services.items, ItemTypeFieldEnd) &&
	       D2RL::HasDataTableServiceField(services.tables, D2RL::DataTableServiceReadColumnFieldEnd);
}

auto ReadMasteryCritical(const D2RL::PluginContext* context, const MasteryServices& services, D2RL::UnitHandle unit,
                         int32_t* chance) noexcept -> bool {
	*chance = 0;
	Masteries found;
	if (!ReadBatch(context, services, unit, 0, &found)) {
		return false;
	}
	if (found.count == 0) {
		return true;
	}
	inventory::WeaponState state {.structSize = inventory::WeaponStateSize};
	if (services.inventory->getWeaponState(context, unit, &state) != inventory::Result::Success) {
		return false;
	}
	const D2RL::UnitHandle right = state.activeSet == 0 ? state.primaryRight : state.secondaryRight;
	const D2RL::UnitHandle left = state.activeSet == 0 ? state.primaryLeft : state.secondaryLeft;
	Hand rightHand, leftHand;
	if (!ReadHand(context, services, right, &rightHand) || !ReadHand(context, services, left, &leftHand)) {
		return false;
	}
	if (!rightHand.weapon && !leftHand.weapon) {
		return true;
	}
	// With two weapons the game takes the one its inventory calls primary, mostly the first one equipped. No service
	// tells which one that is, so the right one stands in for it.
	const D2RL::UnitHandle weapon = rightHand.weapon ? right : left;
	const bool two = rightHand.melee && leftHand.melee && right != left;
	tables::Bank bank {};
	if (services.tables->getUnitBank(context, unit, &bank) != tables::Result::Success) {
		return false;
	}
	bool allRead = true;
	for (uint32_t skip = 0; found.count > 0;) {
		for (uint32_t i = 0; i < found.count; ++i) {
			const uint32_t count = (found.layers[i] >> LayerCountShift) & LayerCountMask;
			if ((count == OneWeapon && two) || (count == TwoWeapons && !two)) {
				continue;
			}
			if (const uint32_t type = found.layers[i] & LayerTypeMask; type != 0) {
				inventory::ItemTypeFourCC code {};
				bool matches = false;
				if (!TypeCode(context, services, bank, type, &code) || !IsType(context, services, weapon, code, &matches)) {
					allRead = false;
					continue;
				}
				if (!matches) {
					continue;
				}
			}
			*chance = std::max(*chance, found.chances[i]);
		}
		if (found.count < BatchSize) {
			break;
		}
		skip += BatchSize;
		if (!ReadBatch(context, services, unit, skip, &found)) {
			return false;
		}
	}
	return allRead;
}

}  // namespace ecs
