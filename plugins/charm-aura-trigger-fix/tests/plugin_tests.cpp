// The plugin against fake SDK services: which items move, which skills are put back, and what a bad loader or settings
// file does.
#include "../src/plugin.cpp"

#include <fstream>
#include <iterator>

namespace {

using namespace RuffnecKk::CharmAuraTriggerFix;
namespace Items = D2RL::Items;
namespace Units = D2RL::Units;

int Failures = 0;

void Check(bool ok, const char* what) {
    std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    Failures += ok ? 0 : 1;
}

constexpr D2RL::UnitHandle Player = 0x20100000001, Defiance = 10, Prayer = 11, SpareHelm = 12, Plain = 13;
struct BagItem {
    D2RL::UnitHandle unit;
    std::int32_t x, y;
    std::uint32_t skill;
};
constexpr BagItem Bag[]{{Defiance, 0, 4, 104}, {Prayer, 1, 4, 99}, {SpareHelm, 4, 0, 118}, {Plain, 6, 0, 0}};

std::string ConfigText, Log, Moves, Hands;
bool RefuseMove = false, MoveDropsSkill = false, Dropped = false;
D2RL::Threads::Callback Job = nullptr;
void* JobData = nullptr;
Lifecycle::HostPlayerCallback Resurrect = nullptr;

D2RL::CombatService Combat{};
D2RL::InventoryService Inventory{};
D2RL::ItemService Item{};
D2RL::LifecycleService Life{};
D2RL::SkillService Skill{};
D2RL::StatService Stat{};
D2RL::ThreadService Thread{};
D2RL::UnitService Unit{};

auto Find(const D2RL::PluginContext*, D2RL::ServiceId id, std::uint32_t, const void** service) noexcept
    -> D2RL::ServiceQueryResult {
    *service = id == D2RL::CombatService::Id ? static_cast<const void*>(&Combat)
        : id == D2RL::InventoryService::Id   ? static_cast<const void*>(&Inventory)
        : id == D2RL::ItemService::Id        ? static_cast<const void*>(&Item)
        : id == D2RL::SkillService::Id       ? static_cast<const void*>(&Skill)
        : id == D2RL::StatService::Id        ? static_cast<const void*>(&Stat)
        : id == D2RL::ThreadService::Id      ? static_cast<const void*>(&Thread)
        : id == D2RL::UnitService::Id        ? static_cast<const void*>(&Unit)
                                             : static_cast<const void*>(&Life);
    return D2RL::ServiceQueryResult::Success;
}

void AddLog(const D2RL::PluginContext*, const char* line) noexcept {
    Log += line;
    Log += '\n';
}

auto ReadText(const D2RL::PluginContext*, char* output, std::uint32_t size, std::uint32_t*) noexcept -> bool {
    if (ConfigText.size() + 1 > size) return false;
    ConfigText.copy(output, ConfigText.size());
    output[ConfigText.size()] = '\0';
    return true;
}

const D2RL::PluginApi Api{.apiSize = D2RL::PluginApiSize, .logInfo = AddLog, .logWarn = AddLog, .logError = AddLog,
    .readConfig = ReadText, .queryService = Find};
const D2RL::PluginContext Context{.contextSize = D2RL::PluginContextSize, .api = &Api};

template<class Service>
void Full(Service& service) {
    service.serviceSize = sizeof(Service);
    service.serviceVersion = Service::AbiVersion;
}

void FakeServices() {
    Full(Combat), Full(Inventory), Full(Item), Full(Life), Full(Skill), Full(Stat), Full(Thread), Full(Unit);
    Inventory.forEachItemOfUnit = [](const D2RL::PluginContext* context, D2RL::UnitHandle, std::uint32_t mask, auto callback,
                                      void* data, std::uint32_t*) noexcept {
        for (const BagItem& bag : Bag) {
            Items::ItemInfo info{};
            info.structSize = Items::ItemInfoSize;
            info.unit = bag.unit;
            info.x = bag.x;
            info.y = bag.y;
            if (mask == Items::ContainerBit(Items::ItemContainer::Inventory)) (void)callback(context, &info, data);
        }
        return D2RL::Inventory::Result::Success;
    };
    Stat.forEachStat = [](const D2RL::PluginContext* context, D2RL::UnitHandle item, ValueKind, auto callback, void* data,
                           std::uint32_t*) noexcept {
        for (const BagItem& bag : Bag) {
            D2RL::Stats::StatEntry aura{};
            aura.statId = 151;
            aura.layer = bag.skill;
            aura.value = 9;
            if (bag.unit == item && bag.skill != 0) (void)callback(context, &aura, data);
        }
        return D2RL::Stats::Result::Success;
    };
    Stat.readStat = [](const D2RL::PluginContext*, D2RL::UnitHandle, std::uint32_t, std::uint32_t layer, ValueKind,
                        std::int32_t* value) noexcept {
        *value = layer == 104 || layer == 99 ? 9 : 0;
        return D2RL::Stats::Result::Success;
    };
    Unit.toPlayerHandle = [](const D2RL::PluginContext*, D2RL::UnitHandle unit, D2RL::PlayerHandle* player) noexcept {
        *player = 77;
        return unit == Player ? Units::Result::Success : Units::Result::NotFound;
    };
    Unit.toItemHandle = [](const D2RL::PluginContext*, D2RL::UnitHandle unit, D2RL::ItemHandle* item) noexcept {
        *item = unit + 100;
        return Units::Result::Success;
    };
    Item.executeExistingItemTransaction = [](const D2RL::PluginContext*, const Items::ExistingItemTransaction* transaction,
                                              Items::ExistingItemTransactionResult*) noexcept {
        const auto& move = transaction->operations[0];
        const auto& to = move.move.destination;
        if (transaction->player == 77 && move.kind == Items::ExistingItemOperationKind::Move
            && to.container == Items::ItemContainer::Inventory && to.placement == Items::Placement::Exact) {
            Moves += std::to_string(move.item) + "@" + std::to_string(to.x) + "," + std::to_string(to.y) + " ";
        }
        Dropped = MoveDropsSkill;
        return RefuseMove ? Items::Result::Busy : Items::Result::Success;
    };
    Skill.getActiveSkills = [](const D2RL::PluginContext*, D2RL::UnitHandle, Skills::ActiveSkills* hands) noexcept {
        hands->left = {0, 0, D2RL::InvalidUnitHandle};
        hands->right = Dropped ? Skills::ActiveSkill{0, 0, D2RL::InvalidUnitHandle} : Skills::ActiveSkill{149, 0, Defiance};
        return Units::Result::Success;
    };
    Combat.setActiveSkill = [](const D2RL::PluginContext*, D2RL::UnitHandle, SkillHand hand, std::uint32_t skill,
                                D2RL::UnitHandle owner) noexcept {
        Hands += (hand == SkillHand::Left ? "L" : "R") + std::to_string(skill) + "/" + std::to_string(owner) + " ";
        return D2RL::Combat::Result::Success;
    };
    Thread.runOnGameThread = [](const D2RL::PluginContext*, D2RL::Threads::Callback job, void* data) noexcept {
        Job = job;
        JobData = data;
        return D2RL::Threads::Result::Success;
    };
    Life.registerPlayerResurrectedListener = [](const D2RL::PluginContext*, const Lifecycle::HostPlayerListener* listener,
                                                 Lifecycle::ListenerHandle* handle) noexcept {
        Resurrect = listener->callback;
        *handle = 1;
        return Lifecycle::Result::Success;
    };
}

void Die(D2RL::UnitHandle unit) {
    Lifecycle::HostPlayerEvent event{};
    event.structSize = Lifecycle::HostPlayerEventSize;
    event.kind = Lifecycle::HostEventKind::PlayerResurrected;
    event.unit = unit;
    Job = nullptr;
    Moves.clear(), Hands.clear();
    Dropped = false;
    Resurrect(&Context, &event, nullptr);
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    std::ifstream input(argv[1], std::ios::binary);
    const std::string shipped{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    Check(shipped.find("match = [\"plugin.enabled\"]") != std::string::npos, "the loader gets its match list as an array");
    FakeServices();

    ConfigText = "[plugin]\nenabled = maybe\n";
    Check(!D2RLoaderLoadPlugin(&Context) && Log.find("line 2") != std::string::npos, "a bad settings file names its line");
    ConfigText = "[plugin]\nenabled = false\n[diagnostics]\nenabled = false\n";
    Check(D2RLoaderLoadPlugin(&Context) && Resurrect == nullptr, "disabled: loads and listens to nothing");

    ConfigText = shipped;
    Life.serviceSize = D2RL::LifecycleServiceRegisterPlayerResurrectedListenerFieldEnd - 1;
    Check(!D2RLoaderLoadPlugin(&Context) && Log.find("Update to 1.4.2") != std::string::npos, "an older loader is refused with the reason");
    Full(Life);
    Check(D2RLoaderLoadPlugin(&Context) && Resurrect != nullptr, "the shipped settings turn the fix on");

    Die(Player);
    Check(Moves.empty() && Job != nullptr, "nothing moves inside the resurrect notice");
    Job(&Context, JobData);
    Check(Moves == "110@0,4 111@1,4 ", "each aura charm moves onto its own cell; the spare helm and the plain item stay");
    Check(Hands.empty(), "an unchanged skill is left alone");

    MoveDropsSkill = true;
    Die(Player);
    Job(&Context, JobData);
    Check(Hands == "R149/10 ", "a charm's skill goes back on its mouse button");
    MoveDropsSkill = false;

    RefuseMove = true;
    Die(Player);
    Job(&Context, JobData);
    Check(RestartedCharms == 4 && FailedRestarts == 2 && Log.find("could not be restarted") != std::string::npos,
        "a refused move is counted and logged");
    Die(D2RL::InvalidUnitHandle);
    Check(Job == nullptr && FailedRestarts == 3, "a notice without a player unit queues nothing");
    return Failures == 0 ? 0 : 1;
}
