#pragma once

// The deposit itself: the game's own stash commands, sent for what the client shows. The host checks each one.
#include "bulk_currency_deposit_policy.hpp"

#include <D2RLPlugin/api.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <vector>

namespace ruffneckk::bulk_currency_deposit {

struct Services {
    const D2RL::PluginContext* context{};
    const D2RL::PanelService* panels{};
    const D2RL::NetworkService* network{};
    const D2RL::InventoryService* inventory{};
    const D2RL::UnitService* units{};
    const D2RL::StatService* stats{};
    const D2RL::WidgetService* widgets{};
};

// The stash units of each player, in tab order. The host links them to their owner with server command 0x83 at join:
// owner ID at byte 1, stash unit ID at byte 5, Advanced Stash flag at byte 23. Seen on D2RLoader 1.4.2 (run
// 20261227-3-amd-probe-base). Bytes 9 to 22 were zero for every tab that takes deposits. A tab with anything
// else there gets no gold: it can be remove-only or belong to another season.
class StashLinks {
public:
    static constexpr std::uint32_t MessageSize = 24;

    struct Stashes {
        std::uint32_t advanced{};  // 0: none
        std::vector<std::uint32_t> tabs;
    };

    void Add(const std::uint8_t* bytes, std::uint32_t size) noexcept {
        if (bytes == nullptr || size != MessageSize) return;
        Link link;
        std::memcpy(&link.owner, bytes + 1, 4);
        std::memcpy(&link.stash, bytes + 5, 4);
        link.advanced = bytes[23] != 0;
        link.plain = std::all_of(bytes + 9, bytes + 23, [](std::uint8_t byte) { return byte == 0; });
        try {
            const std::scoped_lock lock(mutex_);
            const auto known = std::find_if(links_.begin(), links_.end(),
                [&](const Link& other) { return other.owner == link.owner && other.stash == link.stash; });
            if (known != links_.end()) *known = link;
            else links_.push_back(link);
        } catch (...) {
            // No memory: this stash is left out
        }
    }

    void Clear() noexcept {
        const std::scoped_lock lock(mutex_);
        links_.clear();
    }

    auto Of(std::uint32_t owner) const -> Stashes {
        Stashes out;
        const std::scoped_lock lock(mutex_);
        for (const auto& link : links_) {
            if (link.owner != owner || !link.plain) continue;
            if (!link.advanced) out.tabs.push_back(link.stash);
            else if (out.advanced == 0) out.advanced = link.stash;
        }
        return out;
    }

    auto Size() const noexcept -> std::size_t {
        const std::scoped_lock lock(mutex_);
        return links_.size();
    }

private:
    struct Link {
        std::uint32_t owner{};
        std::uint32_t stash{};
        bool advanced{};
        bool plain{};
    };
    mutable std::mutex mutex_;
    std::vector<Link> links_;
};

struct DepositResult {
    std::uint32_t itemsFound{};
    std::uint32_t itemsSent{};
    std::int32_t goldFound{};
    std::int32_t goldSent{};
    std::int32_t goldPersonal{};
    std::uint32_t tabsUsed{};
    const char* problem{};
};

inline auto StashOpen(const Services& game) noexcept -> bool {
    D2RL::Panels::UiState state{.structSize = sizeof(D2RL::Panels::UiState)};
    return game.panels->getUiState(game.context, &state) == D2RL::Panels::Result::Success
        && state.mode == D2RL::Panels::UiMode::Game
        && (state.openStockPanels & (1ULL << static_cast<std::uint32_t>(D2RL::Panels::StockPanel::Stash))) != 0;
}

// Why a press does nothing, or null when a deposit can run. UI thread.
inline auto Refusal(const Services& game) noexcept -> const char* {
    namespace ui = D2RL::Panels;
    namespace wg = D2RL::Widgets;
    if (!StashOpen(game)) return "the stash is closed";
    ui::UiState state{.structSize = sizeof(ui::UiState)};
    (void)game.panels->getUiState(game.context, &state);
    if ((state.flags & (ui::UiChatOpen | ui::UiTextEntryActive | ui::UiPauseMenuOpen)) != 0) return "a text box or menu is open";
    D2RL::PlayerHandle player{};
    D2RL::ItemHandle held{};
    if (game.inventory->getLocalPlayer(game.context, &player) != D2RL::Inventory::Result::Success) return "no player";
    if (game.inventory->getCursorItem(game.context, player, &held) != D2RL::Inventory::Result::NotFound) return "an item is on the cursor";
    // An amount typed in one of these boxes was read before this deposit changes it
    constexpr const char* Boxes[]{"TextInputModal", "DropGoldModal", "ConfirmationModal", "ButtonBindingModal", "KeyBindingDefaultsModal",
        "AddFriendModal", "LootFilterRenameProfileModal", "LootFilterExportProfileModal", "LootFilterDeleteProfileModal",
        "LootFilterNewProfileModal", "LootFilterImportProfileModal", "LootFilterRenameRuleModal", "LootFilterCopyRuleModal",
        "LootFilterDeleteRuleModal"};
    for (const auto* name : Boxes) {
        wg::WidgetHandle box{};
        wg::State shown{};
        if (game.widgets->findPanel(game.context, name, &box) == wg::Result::Success
            && game.widgets->getWidgetState(game.context, box, &shown) == wg::Result::Success && shown.visible) {
            return "a dialog is open";
        }
    }
    return nullptr;
}

template<class Command>
auto Send(const Services& game, const Command& command) noexcept -> bool {
    return game.network->sendClientCommand(game.context, reinterpret_cast<const std::uint8_t*>(&command),
               static_cast<std::uint32_t>(sizeof(command))) == D2RL::Network::Result::Success;
}

inline void DepositItems(const Services& game, const Config& settings, D2RL::UnitHandle player, std::uint32_t stash, DepositResult& result) {
    namespace items = D2RL::Items;
    namespace inv = D2RL::Inventory;
    struct Item {
        D2RL::UnitHandle unit;
        std::uint32_t id;
        std::uint32_t code;
        bool inCube;
        std::uint32_t amount;
    };
    struct List {
        std::vector<Item> items;
        bool cube{};
        bool failed{};
    } list;
    const auto collect = [](const D2RL::PluginContext*, const items::ItemInfo* item, void* user) noexcept -> inv::IterationAction {
        auto& out = *static_cast<List*>(user);
        const bool inCube = item->container == items::ItemContainer::Cube;
        // The item code is padded with spaces; the configured codes are not
        std::uint32_t code = item->code;
        if (code == HoradricCubeItemCode) {
            out.cube = out.cube || !inCube;
            return inv::IterationAction::Continue;
        }
        for (std::uint32_t shift = 0; shift < 32; shift += 8) {
            if (((code >> shift) & 0xFFU) == 0x20U) code &= ~(0xFFU << shift);
        }
        try {
            out.items.push_back({item->unit, item->runtimeId, code, inCube, static_cast<std::uint32_t>(std::max(item->quantity, 1))});
        } catch (...) {
            out.failed = true;
            return inv::IterationAction::Stop;
        }
        return inv::IterationAction::Continue;
    };
    const auto places = items::ContainerBit(items::ItemContainer::Inventory) | items::ContainerBit(items::ItemContainer::Cube);
    if (game.inventory->forEachItemOfUnit(game.context, player, places, collect, &list, nullptr) != inv::Result::Success || list.failed) {
        result.problem = "the inventory could not be read";
        return;
    }
    struct Room {
        std::uint32_t classId;
        std::uint32_t left;
    };
    std::vector<Room> rooms;
    for (const auto& item : list.items) {
        if ((item.inCube && !(settings.includeCubeMaterials && list.cube)) || !MatchesItemCodeFilter(settings, item.code)) continue;
        std::uint32_t classId{};
        if (game.inventory->getAdvancedStashClass(game.context, item.unit, &classId) != inv::Result::Success) continue;
        ++result.itemsFound;
        auto room = std::find_if(rooms.begin(), rooms.end(), [&](const Room& other) { return other.classId == classId; });
        if (room == rooms.end()) {
            inv::AdvancedStashEntry entry{.structSize = inv::AdvancedStashEntrySize};
            // The current tab has no entry until its first item of this kind: then the host alone knows the limit
            std::uint32_t left = std::numeric_limits<std::uint32_t>::max();
            if (game.inventory->getAdvancedStashEntry(game.context, player, classId, &entry) == inv::Result::Success
                && (entry.flags & (inv::AdvancedStashRemoveOnly | inv::AdvancedStashPreviousSeason)) == 0) {
                left = entry.capacity > entry.count ? entry.capacity - entry.count : 0;
            }
            room = rooms.insert(rooms.end(), {classId, left});
        }
        if (room->left < item.amount) continue;  // a full slot: the item stays where it is
        const D2RL::ClientCommands::AdvancedStashItemCommand put{.opcode = D2RL::ClientCommands::AdvancedStashItemOpcode,
            .subcommand = D2RL::ClientCommands::AdvancedStashMove, .itemId = item.id, .stashId = stash};
        if (!Send(game, put)) {
            result.problem = "the game refused to send an item";
            return;
        }
        room->left -= item.amount;
        ++result.itemsSent;
    }
}

inline void DepositGold(const Services& game, D2RL::UnitHandle player, std::uint32_t playerId, const std::vector<std::uint32_t>& tabs,
    DepositResult& result) noexcept {
    constexpr std::uint32_t StatGold = 14, StatGoldBank = 15;
    const auto read = [&](D2RL::UnitHandle unit, std::uint32_t stat, std::int32_t& value) noexcept {
        return game.stats->readStat(game.context, unit, stat, 0, D2RL::Stats::ValueKind::Effective, &value) == D2RL::Stats::Result::Success
            && value >= 0;
    };
    D2RL::Inventory::GoldLimits limits{.structSize = D2RL::Inventory::GoldLimitsSize};
    std::int32_t carried{};
    if (!read(player, StatGold, carried) || game.inventory->getGoldLimits(game.context, player, &limits) != D2RL::Inventory::Result::Success) {
        result.problem = "the gold could not be read";
        return;
    }
    result.goldFound = carried;
    // As much as this stash still takes, or -1 when it cannot be read or sent: then stop, never skip past it.
    const auto put = [&](std::uint32_t id, D2RL::UnitHandle stash, std::uint32_t limit) noexcept -> std::int32_t {
        std::int32_t bank{};
        if (!read(stash, StatGoldBank, bank)) return -1;
        const auto amount = static_cast<std::int32_t>(std::min<std::int64_t>(carried, std::int64_t{limit} - bank));
        if (amount <= 0) return 0;
        const D2RL::ClientCommands::BankGoldCommand command{.opcode = D2RL::ClientCommands::BankGoldOpcode, .stashId = id,
            .bankGold = static_cast<std::uint32_t>(bank), .carriedGold = static_cast<std::uint32_t>(carried),
            .amount = ~static_cast<std::uint32_t>(amount - 1)};
        if (!Send(game, command)) return -1;
        carried -= amount;
        result.goldSent += amount;
        return amount;
    };
    if (carried == 0) return;
    auto sent = put(playerId, player, limits.personalStash);  // the player's own ID names the personal stash
    result.goldPersonal = std::max(sent, 0);
    for (std::size_t i = 0; sent >= 0 && i < tabs.size() && carried > 0; ++i) {
        const auto identity = D2RL::Units::Identity(D2RL::Lifecycle::UnitType::Player, tabs[i]);
        D2RL::UnitHandle tab = D2RL::InvalidUnitHandle;
        sent = game.units->handleFromIdentity(game.context, &identity, &tab) == D2RL::Units::Result::Success
            ? put(tabs[i], tab, limits.sharedStashTab) : -1;
        if (sent > 0) ++result.tabsUsed;
    }
    if (sent < 0) result.problem = "a stash's gold could not be read or sent";
}

// UI thread: only it may send a game command.
inline auto Run(const Services& game, const Config& settings, const StashLinks& links) noexcept -> DepositResult {
    DepositResult result;
    try {
        D2RL::UnitHandle player = D2RL::InvalidUnitHandle;
        D2RL::Units::UnitInfo self{.structSize = D2RL::Units::UnitInfoSize};
        if (game.units->getLocalPlayer(game.context, &player) != D2RL::Units::Result::Success
            || game.units->getUnitInfo(game.context, player, &self) != D2RL::Units::Result::Success) {
            result.problem = "the player could not be read";
            return result;
        }
        const auto stashes = links.Of(self.identity.id);
        if (settings.depositGold) DepositGold(game, player, self.identity.id, stashes.tabs, result);
        if (stashes.advanced != 0) DepositItems(game, settings, player, stashes.advanced, result);
        else result.problem = "the Advanced Stash was not found";
    } catch (...) {
        result.problem = "out of memory";
    }
    return result;
}

} // namespace ruffneckk::bulk_currency_deposit
