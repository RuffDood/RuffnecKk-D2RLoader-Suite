// The deposit against a fake D2RLoader: a player, an Advanced Stash and shared tabs. The fake host applies each command
// with the game's own rules, so a command built on stale amounts fails here as it does in the game.
#include "deposit.hpp"
#include "settings_page.hpp"

#include <cstdlib>
#include <iostream>
#include <map>
#include <string>

using namespace ruffneckk::bulk_currency_deposit;
namespace cc = D2RL::ClientCommands;
namespace inv = D2RL::Inventory;
namespace items = D2RL::Items;
namespace ui = D2RL::Panels;
namespace un = D2RL::Units;
using Ctx = const D2RL::PluginContext*;

#define CHECK(expression) \
    do { \
        if (!(expression)) { \
            std::cerr << __LINE__ << ": " << #expression << '\n'; \
            std::exit(1); \
        } \
    } while (false)

namespace {

constexpr std::uint32_t PlayerId = 1, AdvancedId = 90, ItemHandles = 1000;

struct FakeItem {
    std::uint32_t id;
    std::string code;
    items::ItemContainer container{items::ItemContainer::Inventory};
    bool material{true};
};

struct World {
    std::uint64_t panels{1ULL << static_cast<std::uint32_t>(ui::StockPanel::Stash)};
    std::uint32_t flags{};
    bool cursor{}, dialog{}, sendFails{};
    std::int32_t carried{};
    std::map<std::uint32_t, std::int32_t> bank;  // by unit ID; the player's own ID is the personal stash
    std::vector<FakeItem> items;
    std::uint32_t stackCount{}, stackLimit{255}, stackFlags{};
    std::vector<std::uint32_t> movedItems;
    std::vector<std::uint32_t> goldTo;
    inv::GoldLimits limits{.carried = 1000, .personalStash = 1000, .sharedStashTab = 500};
} world;

auto Pack(const std::string& code) -> std::uint32_t {  // the game pads with spaces
    std::uint32_t out{};
    for (unsigned i = 0; i < 4; ++i) out |= static_cast<std::uint32_t>(i < code.size() ? code[i] : ' ') << (i * 8);
    return out;
}

auto __cdecl GetUiState(Ctx, ui::UiState* state) noexcept -> ui::Result {
    state->mode = ui::UiMode::Game;
    state->flags = world.flags;
    state->openStockPanels = world.panels;
    return ui::Result::Success;
}
auto __cdecl InvLocal(Ctx, D2RL::PlayerHandle* player) noexcept -> inv::Result {
    *player = D2RL::PlayerHandle{PlayerId};
    return inv::Result::Success;
}
auto __cdecl Cursor(Ctx, D2RL::PlayerHandle, D2RL::ItemHandle*) noexcept -> inv::Result {
    return world.cursor ? inv::Result::Success : inv::Result::NotFound;
}
auto __cdecl FindPanel(Ctx, const char* name, D2RL::Widgets::WidgetHandle* handle) noexcept -> D2RL::Widgets::Result {
    *handle = D2RL::Widgets::WidgetHandle{1};
    return world.dialog && std::string_view(name) == "DropGoldModal" ? D2RL::Widgets::Result::Success : D2RL::Widgets::Result::NotFound;
}
auto __cdecl WidgetState(Ctx, D2RL::Widgets::WidgetHandle, D2RL::Widgets::State* state) noexcept -> D2RL::Widgets::Result {
    state->visible = true;
    return D2RL::Widgets::Result::Success;
}
auto __cdecl UnitLocal(Ctx, D2RL::UnitHandle* unit) noexcept -> un::Result {
    *unit = D2RL::UnitHandle{PlayerId};
    return un::Result::Success;
}
auto __cdecl UnitInfo(Ctx, D2RL::UnitHandle unit, un::UnitInfo* info) noexcept -> un::Result {
    info->identity.id = static_cast<std::uint32_t>(unit);
    return un::Result::Success;
}
auto __cdecl FromIdentity(Ctx, const D2RL::Lifecycle::UnitIdentity* identity, D2RL::UnitHandle* unit) noexcept -> un::Result {
    if (!world.bank.contains(identity->id)) return un::Result::NotFound;
    *unit = D2RL::UnitHandle{identity->id};
    return un::Result::Success;
}
auto __cdecl ReadStat(Ctx, D2RL::UnitHandle unit, std::uint32_t stat, std::uint32_t, D2RL::Stats::ValueKind, std::int32_t* value) noexcept
    -> D2RL::Stats::Result {
    *value = stat == 14 ? world.carried : world.bank[static_cast<std::uint32_t>(unit)];
    return D2RL::Stats::Result::Success;
}
auto __cdecl Limits(Ctx, D2RL::UnitHandle, inv::GoldLimits* limits) noexcept -> inv::Result {
    *limits = world.limits;
    return inv::Result::Success;
}
auto __cdecl Items(Ctx ctx, D2RL::UnitHandle, std::uint32_t mask, inv::ItemCallback callback, void* user, std::uint32_t*) noexcept -> inv::Result {
    for (const auto& item : world.items) {
        if ((mask & items::ContainerBit(item.container)) == 0) continue;
        items::ItemInfo info{};
        info.code = Pack(item.code);
        info.runtimeId = item.id;
        info.container = item.container;
        info.quantity = 1;
        info.unit = D2RL::UnitHandle{ItemHandles + item.id};
        if (callback(ctx, &info, user) != inv::IterationAction::Continue) break;
    }
    return inv::Result::Success;
}
auto __cdecl StashClass(Ctx, D2RL::UnitHandle unit, std::uint32_t* classId) noexcept -> inv::Result {
    for (const auto& item : world.items) {
        if (ItemHandles + item.id != static_cast<std::uint32_t>(unit)) continue;
        *classId = Pack(item.code);
        return item.material ? inv::Result::Success : inv::Result::Unsupported;
    }
    return inv::Result::NotFound;
}
auto __cdecl StashEntry(Ctx, D2RL::UnitHandle, std::uint32_t, inv::AdvancedStashEntry* entry) noexcept -> inv::Result {
    if (world.stackCount == 0) return inv::Result::Unavailable;  // as the loader answers for an empty slot
    entry->flags = inv::AdvancedStashTabAvailable | world.stackFlags;
    entry->count = world.stackCount;
    entry->capacity = world.stackLimit;
    return inv::Result::Success;
}
auto __cdecl SendCommand(Ctx, const std::uint8_t* bytes, std::uint32_t size) noexcept -> D2RL::Network::Result {
    if (world.sendFails) return D2RL::Network::Result::Unavailable;
    if (bytes[0] == cc::BankGoldOpcode) {
        cc::BankGoldCommand gold;
        CHECK(size == sizeof(gold));
        std::memcpy(&gold, bytes, size);
        const auto amount = static_cast<std::int32_t>(~gold.amount + 1U);
        CHECK(amount > 0 && amount <= world.carried);
        CHECK(gold.carriedGold == static_cast<std::uint32_t>(world.carried));
        CHECK(gold.bankGold == static_cast<std::uint32_t>(world.bank[gold.stashId]));
        world.bank[gold.stashId] += amount;
        const auto limit = gold.stashId == PlayerId ? world.limits.personalStash : world.limits.sharedStashTab;
        CHECK(world.bank[gold.stashId] <= static_cast<std::int32_t>(limit));
        // The client learns the new amounts later: the plugin counts on its own
        world.goldTo.push_back(gold.stashId);
        world.carried -= amount;
    } else {
        cc::AdvancedStashItemCommand put;
        CHECK(bytes[0] == cc::AdvancedStashItemOpcode && size == sizeof(put));
        std::memcpy(&put, bytes, size);
        CHECK(put.subcommand == cc::AdvancedStashMove && put.stashId == AdvancedId && put.param0 == 0 && put.param1 == 0 && put.param2 == 0);
        world.movedItems.push_back(put.itemId);
    }
    return D2RL::Network::Result::Success;
}

template<class Service>
auto Blank() -> Service {
    Service service{};
    return service;
}

using Ids = std::vector<std::uint32_t>;

void Link(StashLinks& links, std::uint32_t owner, std::uint32_t stash, bool advanced, std::uint8_t other = 0) {
    std::uint8_t bytes[24]{0x83};
    std::memcpy(bytes + 1, &owner, 4);
    std::memcpy(bytes + 5, &stash, 4);
    bytes[13] = other;
    bytes[23] = advanced ? 1 : 0;
    links.Add(bytes, sizeof(bytes));
}

} // namespace

int main() {
    auto panels = Blank<D2RL::PanelService>();
    auto network = Blank<D2RL::NetworkService>();
    auto inventory = Blank<D2RL::InventoryService>();
    auto units = Blank<D2RL::UnitService>();
    auto stats = Blank<D2RL::StatService>();
    auto widgets = Blank<D2RL::WidgetService>();
    panels.getUiState = GetUiState;
    network.sendClientCommand = SendCommand;
    inventory.getLocalPlayer = InvLocal;
    inventory.getCursorItem = Cursor;
    inventory.forEachItemOfUnit = Items;
    inventory.getAdvancedStashClass = StashClass;
    inventory.getAdvancedStashEntry = StashEntry;
    inventory.getGoldLimits = Limits;
    units.getLocalPlayer = UnitLocal;
    units.getUnitInfo = UnitInfo;
    units.handleFromIdentity = FromIdentity;
    stats.readStat = ReadStat;
    widgets.findPanel = FindPanel;
    widgets.getWidgetState = WidgetState;
    const Services game{nullptr, &panels, &network, &inventory, &units, &stats, &widgets};

    StashLinks links;
    Link(links, PlayerId, 10, false);
    Link(links, PlayerId, 11, false, 1);  // remove-only or another season
    Link(links, PlayerId, 12, false);
    Link(links, 2, 50, false);  // another player of a TCP/IP game
    Link(links, 2, 51, true);
    Link(links, PlayerId, AdvancedId, true);
    Link(links, PlayerId, 10, false);  // sent again
    CHECK(links.Size() == 6);
    CHECK(links.Of(PlayerId).tabs == Ids({10, 12}) && links.Of(PlayerId).advanced == AdvancedId);
    const std::uint8_t shorter[5]{0x83};
    links.Add(shorter, sizeof(shorter));
    CHECK(links.Size() == 6);

    const auto reset = [](std::int32_t carried, std::int32_t personal, std::int32_t first, std::int32_t second) {
        world = {};
        world.carried = carried;
        world.bank = {{PlayerId, personal}, {10, first}, {11, 0}, {12, second}, {50, 0}};
    };
    Config settings;

    // Gold: personal first, then the shared tabs in order; what does not fit stays
    reset(700, 0, 0, 0);
    auto result = Run(game, settings, links);
    CHECK(world.goldTo == Ids({PlayerId}) && world.carried == 0 && result.goldSent == 700 && result.tabsUsed == 0);
    reset(900, 800, 100, 0);
    result = Run(game, settings, links);
    CHECK(world.goldTo == Ids({PlayerId, 10, 12}) && world.carried == 0 && result.goldPersonal == 200 && result.tabsUsed == 2);
    CHECK(world.bank[10] == 500 && world.bank[12] == 300 && world.bank[11] == 0 && world.bank[50] == 0);
    reset(900, 1000, 500, 400);
    result = Run(game, settings, links);
    CHECK(world.goldTo == Ids({12}) && world.carried == 800 && result.goldFound == 900 && result.goldSent == 100);
    reset(900, 1000, 500, 500);
    CHECK(Run(game, settings, links).goldSent == 0 && world.goldTo.empty() && world.carried == 900);
    reset(0, 0, 0, 0);
    CHECK(Run(game, settings, links).problem == nullptr && world.goldTo.empty());
    reset(900, 1000, 0, 0);
    world.bank.erase(10);  // a tab that cannot be read stops the gold: nothing skips past it
    result = Run(game, settings, links);
    CHECK(world.goldTo.empty() && result.problem != nullptr);
    reset(900, 0, 0, 0);
    settings.depositGold = false;
    CHECK(Run(game, settings, links).goldFound == 0 && world.carried == 900);

    // Items
    const auto bag = [&] {
        reset(0, 0, 0, 0);
        world.items = {{1, "r01"}, {2, "box", items::ItemContainer::Inventory, false}, {3, "r02", items::ItemContainer::Cube},
            {4, "hax", items::ItemContainer::Inventory, false}, {5, "gpv"}, {6, "r01"}};
    };
    bag();
    result = Run(game, settings, links);
    CHECK(world.movedItems == Ids({1, 5, 6}) && result.itemsFound == 3 && result.itemsSent == 3);
    settings.includeCubeMaterials = true;
    bag();
    (void)Run(game, settings, links);
    CHECK(world.movedItems == Ids({1, 3, 5, 6}));
    bag();
    world.items.erase(world.items.begin() + 1);  // the cube is in the stash, not carried
    (void)Run(game, settings, links);
    CHECK(world.movedItems == Ids({1, 5, 6}));
    settings.includeItemCodes = {*PackItemCode("r01"), *PackItemCode("r02")};
    settings.excludeItemCodes = {*PackItemCode("r02")};
    bag();
    (void)Run(game, settings, links);
    CHECK(world.movedItems == Ids({1, 6}));
    settings = {};
    bag();
    world.stackCount = 254;  // room for one of each: the second r01 stays
    result = Run(game, settings, links);
    CHECK(world.movedItems == Ids({1, 5}) && result.itemsFound == 3 && result.itemsSent == 2);
    bag();
    world.stackCount = 255;  // every slot is full
    CHECK(Run(game, settings, links).itemsSent == 0 && world.movedItems.empty());
    world.stackFlags = inv::AdvancedStashRemoveOnly | inv::AdvancedStashPreviousSeason;  // last season's full tab, the current slot is empty
    CHECK(Run(game, settings, links).itemsSent == 3);
    bag();
    world.sendFails = true;
    CHECK(Run(game, settings, links).problem != nullptr && world.movedItems.empty());

    // Without links nothing but the personal stash is known
    links.Clear();
    bag();
    world.carried = 100;
    result = Run(game, settings, links);
    CHECK(world.goldTo == Ids({PlayerId}) && world.movedItems.empty() && result.problem != nullptr);

    // When a press does nothing
    world = {};
    CHECK(Refusal(game) == nullptr);
    world.cursor = true;
    CHECK(Refusal(game) != nullptr);
    world = {};
    world.dialog = true;
    CHECK(Refusal(game) != nullptr);
    world = {};
    world.flags = ui::UiChatOpen;
    CHECK(Refusal(game) != nullptr);
    world = {};
    world.panels = 0;
    CHECK(Refusal(game) != nullptr && !StashOpen(game));

    // Settings page
    const std::string file = "[deposit]\r\nenabled = true # kept\r\ninclude_item_codes = [\r\n \"r01\", # old\r\n] # kept\r\n[button]\r\nx = 7\r\n";
    const auto edit = [&](const char* key, const char* value) { return LivePage::Edit(file, key, LivePage::FileValue(key, value)); };
    const auto gold = LivePage::Parse(edit("deposit.deposit_gold", "false"));
    CHECK(!gold.depositGold && gold.button.x == 7 && gold.includeItemCodes.size() == 1);
    CHECK(!LivePage::CopyLive(Config{}, gold, "deposit.deposit_gold").depositGold);
    CHECK(LivePage::IsLive("deposit.deposit_gold") && LivePage::Value(gold, "deposit.deposit_gold") == "false");
    CHECK(edit("deposit.include_item_codes", "'[\"r02\"]'").find("[\"r02\"] # kept\r\n") != std::string::npos);
    const auto schema = toml::parse(LivePage::Schema);
    for (const auto& field : *schema["setting"].as_array()) {
        const auto key = (*field.as_table())["key"].value<std::string>();
        if (key) CHECK(LivePage::Known(*key) && LivePage::Value(LivePage::Parse(edit(key->c_str(), LivePage::Value(gold, *key).c_str())), *key) == LivePage::Value(gold, *key));
    }
    std::cout << "deposit tests passed\n";
}
