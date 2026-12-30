#include "imgui_settings_panel.hpp"
#include "map_occluders.hpp"
#include "panel_rectangles.hpp"
#include "ui_localization.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

using namespace RuffnecKk::MapSense;
namespace {
int Failures{};
void Check(bool value, const char* expression, int line) {
    if (!value) {
        std::cerr << "FAIL " << line << ": " << expression << '\n';
        ++Failures;
    }
}
#define CHECK(value) Check(static_cast<bool>(value), #value, __LINE__)

constexpr std::array Sections{UiTextId::Appearance, UiTextId::MapAndReveal,
    UiTextId::Monsters, UiTextId::Immunities, UiTextId::Missiles,
    UiTextId::Objects, UiTextId::Navigation};

auto Panel() -> ImGuiWindow* {
    return ImGui::FindWindowByName("MapSense###RuffnecKkMapSenseSettings");
}

auto Frame(Config& config, bool& expanded, std::uint64_t session = 1U)
        -> ImGuiSettingsBounds {
    ImGui::NewFrame();
    const auto result = DrawImGuiSettingsPanel(config, expanded, session, false, false, 1.0F, nullptr);
    ImGui::Render();
    return result;
}

void CheckCollapsedSections() {
    for (const auto section : Sections) {
        CHECK(Panel()->StateStorage.GetInt(Panel()->GetID(UiText(section)), 0) == 0);
    }
}

// Rectangles as D2RLoader reported them in pd2rX at 1280x720.
void CheckPanelRectangles() {
    using namespace PanelRectangles;
    const auto covered = [](const PanelRectangles::Panel& panel) {
        std::vector<Rectangle> found;
        AddCovered(panel, 1280.0F, 720.0F, found);
        return found;
    };
    const auto reach = [&](const PanelRectangles::Panel& panel) {
        float right{};
        for (const auto& area : covered(panel)) right = std::max(right, area.right);
        return right;
    };
    const Rectangle screen{0.0F, 0.0F, 1280.0F, 720.0F};
    const Rectangle leftSide{79.0F, 69.0F, 466.0F, 571.0F};

    CHECK(reach({.name = "QuestLogPanelExpansion", .type = "QuestLogPanel", .hasClickCatcher = true,
        .bounds = leftSide, .clickCatchers = {leftSide}}) == 466.0F);
    // The character sheet repeats a child name.
    CHECK(reach({.name = "CharacterStatsPanel", .type = "CharacterStatsPanel",
        .childrenUnknown = true, .bounds = leftSide}) == 466.0F);
    CHECK(reach({.name = "CharacterStatsPanel", .type = "CharacterStatsPanel",
        .bounds = leftSide}) == 466.0F);
    // Advanced Stats has no bounds of its own.
    const auto advanced = covered({.name = "AdvancedStatsPanel", .type = "AdvancedStatsPanel",
        .hasClickCatcher = true, .clickCatchers = {{466.0F, 69.0F, 758.0F, 569.0F}}});
    CHECK(advanced.size() == 1U && advanced[0].left == 466.0F && advanced[0].right == 758.0F);
    // A controller panel sits mid-screen; its click catcher can be narrower than its art.
    const PanelRectangles::Panel controller{.name = "SkillsTreePanel", .type = "SkillsTreePanel", .hasClickCatcher = true,
        .bounds = {341.0F, 91.0F, 939.0F, 563.0F}, .clickCatchers = {{341.0F, 106.0F, 705.0F, 604.0F}}};
    CHECK(covered(controller).size() == 2U && reach(controller) == 939.0F);
    // A plugin's panel counts like the game's.
    CHECK(reach({.name = "core-rules/CosmeticsPanel", .type = "Panel", .hasClickCatcher = true,
        .bounds = {112.0F, 70.0F, 1107.0F, 565.0F}}) == 1107.0F);
    // Full-screen bounds are a container; the click catchers are what covers.
    CHECK(reach({.name = "PanelBordersPanel", .type = "BordersPanel", .hasClickCatcher = true,
        .bounds = screen, .clickCatchers = {{0.0F, 0.0F, 80.0F, 720.0F}}}) == 80.0F);
    CHECK(covered({.name = "InGameMoviePlayerPanel", .type = "Panel",
        .childrenUnknown = true, .bounds = screen}).empty());
    // The controller's backdrop lies behind its panels and over the whole screen.
    const auto backdrop = covered({.name = "ControllerOverlay", .type = "ControllerOverlayPanel",
        .bounds = screen});
    CHECK(backdrop.size() == 1U && backdrop[0].left == 0.0F && backdrop[0].right == 1280.0F
        && backdrop[0].top == 0.0F && backdrop[0].bottom == 720.0F);

    // The HUD, the automap and a plugin's counters never hide the map.
    CHECK(covered({.name = "HUDPanel", .type = "HUDPanelHD", .hasClickCatcher = true,
        .bounds = {155.0F, 583.0F, 1139.0F, 838.0F},
        .clickCatchers = {{179.0F, 648.0F, 1104.0F, 731.0F}}}).empty());
    CHECK(covered({.name = "AutoMap", .type = "AutoMapPanel", .childrenUnknown = true,
        .bounds = {854.0F, 26.0F, 1280.0F, 266.0F}}).empty());
    CHECK(covered({.name = "dps-counter/DpsPanel", .type = "Panel",
        .bounds = {230.0F, 553.0F, 390.0F, 568.0F}}).empty());
}

// Map symbols are cut out of the ground labels and tooltips on screen.
void CheckMapOccluders() {
    using namespace MapOccluders;
    Registry registry;
    std::vector<Rectangle> found;
    registry.Publish(7U, {0.0F, 0.0F, 10.0F, 10.0F}, 1000U);
    registry.Publish(7U, {5.0F, 0.0F, 15.0F, 10.0F}, 1010U); // moved
    registry.Publish(TooltipKey, {50.0F, 50.0F, 90.0F, 90.0F}, 1010U);
    registry.Publish(8U, {5.0F, 5.0F, 5.0F, 9.0F}, 1010U); // empty
    registry.Collect(found, 1050U);
    CHECK(found.size() == 2U && found[0].left == 5.0F);
    registry.Collect(found, 1010U + LifetimeMilliseconds + 1U);
    CHECK(found.empty());

    // Each point is visible exactly once, or not at all under an occluder.
    const std::vector<Rectangle> holes{{20.0F, 20.0F, 60.0F, 40.0F}, {50.0F, 30.0F, 120.0F, 70.0F}};
    std::vector<Rectangle> parts;
    VisibleParts({0.0F, 0.0F, 100.0F, 100.0F}, holes, parts);
    const auto count = [](const std::vector<Rectangle>& all, float x, float y) {
        return std::count_if(all.begin(), all.end(), [&](const Rectangle& r) {
            return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
        });
    };
    for (float y = 0.5F; y < 100.0F; ++y) {
        for (float x = 0.5F; x < 100.0F; ++x) {
            if (count(parts, x, y) != (count(holes, x, y) == 0 ? 1 : 0)) {
                CHECK(!"visible parts");
                return;
            }
        }
    }

    // Drawing from before the map keeps its clip; map drawing loses the label's area.
    ImGui::NewFrame();
    auto& list = *ImGui::GetForegroundDrawList();
    list.AddRectFilled({30.0F, 25.0F}, {40.0F, 35.0F}, IM_COL32_WHITE);
    const auto first = list.IdxBuffer.Size;
    list.AddRectFilled({10.0F, 10.0F}, {70.0F, 60.0F}, IM_COL32_WHITE);
    const auto last = list.IdxBuffer.Size;
    auto occluders = holes;
    occluders.push_back({300.0F, 300.0F, 320.0F, 320.0F}); // covers no symbol
    CutDrawing(list, first, occluders);
    CHECK(occluders.size() == 2U);
    list.AddRectFilled({30.0F, 25.0F}, {40.0F, 35.0F}, IM_COL32_WHITE); // drawn above
    int before{};
    int map{};
    int after{};
    for (const auto& command : list.CmdBuffer) {
        if (command.ElemCount == 0U) continue;
        const Rectangle clip{command.ClipRect.x, command.ClipRect.y,
            command.ClipRect.z, command.ClipRect.w};
        const auto begin = static_cast<int>(command.IdxOffset);
        const auto covered = Overlap(clip, holes[0]) || Overlap(clip, holes[1]);
        if (begin < first) {
            ++before;
            CHECK(covered && begin + static_cast<int>(command.ElemCount) == first);
        } else if (begin < last) {
            ++map;
            CHECK(!covered && begin == first
                && begin + static_cast<int>(command.ElemCount) == last);
        } else {
            ++after;
            CHECK(covered);
        }
    }
    CHECK(before == 1 && map > 1 && after == 1);
    ImGui::Render();
}

// The Drop Markers list (#1173) drawn and clicked with no screen: the probe
// reports where each control was drawn, and the mouse events go there.
struct DropHarness final {
    DropsOptions drops{.enabled = true};
    std::vector<DropRow> rows{};
    DropMenuState state{};
    DropMenuProbe probe{};
    DropPillarAvailability availability{DropPillarAvailability::Available};
    bool saved{};

    void Frame() {
        probe = {};
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({20.0F, 20.0F});
        ImGui::SetNextWindowSize({1000.0F, 600.0F});
        ImGui::Begin("DropMenuTest");
        saved = DrawDropMarkersSection(drops, rows, availability, state, &probe);
        ImGui::End();
        ImGui::Render();
    }

    [[nodiscard]] auto Cell(std::string_view rowId, int column) const
            -> const DropMenuCell* {
        for (const auto& cell : probe.cells) {
            if (cell.rowId == rowId && cell.column == column) return &cell;
        }
        return nullptr;
    }

    // A full click: hover, press, release. Returns whether the release frame
    // asked for a save.
    auto ClickAt(float x, float y) -> bool {
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(x, y);
        Frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        Frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        Frame();
        const auto result = saved;
        Frame();
        return result;
    }

    auto Click(std::string_view rowId, int column) -> bool {
        const auto* const cell = Cell(rowId, column);
        CHECK(cell != nullptr);
        return cell != nullptr && ClickAt(cell->x, cell->y);
    }

    void Search(const char* text) {
        auto& io = ImGui::GetIO();
        (void)ClickAt(probe.searchX, probe.searchY);
        io.AddKeyEvent(ImGuiMod_Ctrl, true);
        io.AddKeyEvent(ImGuiKey_A, true);
        Frame();
        io.AddKeyEvent(ImGuiKey_A, false);
        io.AddKeyEvent(ImGuiMod_Ctrl, false);
        io.AddInputCharactersUTF8(text);
        Frame();
        Frame();
    }
};

void CheckDropMarkersList() {
    DropHarness menu;
    const std::string weapons = "name\tcode\ttype\tnamestr\r\nHand Axe\thax\taxe\thax\r\n";
    const std::string armor = "name\tcode\ttype\tnamestr\r\nCap\tcap\thelm\tcap\r\n";
    const std::string misc =
        "name\tcode\ttype\tnamestr\r\nRing\trin\tring\trin\r\nAmulet\tamu\tamul\tamu\r\n"
        "Key\tkey\tkey\tkey\r\nBer Rune\tr30\trune\tr30\r\n";
    const std::string uniques =
        "index\tenabled\tcode\r\nStone of Jordan\t1\trin\r\nNagelring\t1\trin\r\n";
    const std::string setItems =
        "index\tset\titem\r\nAngelic Wings\tAngelic Raiment\tamu\r\n";
    auto parsed = ParseDropCatalogue(DropTables{
        weapons, armor, misc, {}, uniques, setItems, {}});
    CHECK(parsed.has_value());
    if (!parsed) return;
    menu.rows = std::move(*parsed);
    // Order: Ber (rune), then Ring, Amulet, Key, then the unique and set rows.
    menu.Frame();
    menu.Frame();
    for (const auto* id : {"r30", "rin", "amu", "key", "u/rin", "s/amu"}) {
        for (int column = 0; column < 6; ++column) {
            CHECK(menu.Cell(id, column) != nullptr);
        }
    }
    for (int column = 1; column < 6; ++column) CHECK(menu.Cell("", column) != nullptr);
    CHECK(menu.Cell("u/rin", 0) != nullptr);

    // Ticking the Pop-up Text of a base row ticks every item behind it.
    CHECK(menu.Click("u/rin", 3));
    CHECK(menu.drops.popup.size() == 2U);
    CHECK(menu.drops.popup.at("u:Stone of Jordan") && menu.drops.popup.at("u:Nagelring"));
    CHECK(menu.drops.chatLine.empty() && menu.drops.pillar.empty());
    // One specific item unticked: the base row reads partly ticked, and the
    // next click on it ticks the whole row again.
    SetDropTicked(menu.drops, DropColumn::Popup, "u:Nagelring", false);
    const auto* const uniqueRing = [&]() -> const DropRow* {
        for (const auto& row : menu.rows) {
            if (row.kind == DropRowKind::UniqueBase) return &row;
        }
        return nullptr;
    }();
    CHECK(uniqueRing != nullptr);
    if (uniqueRing == nullptr) return;
    CHECK(RowTick(menu.drops, *uniqueRing, DropColumn::Popup) == DropTick::Partial);
    menu.Frame();
    CHECK(menu.Click("u/rin", 3));
    CHECK(RowTick(menu.drops, *uniqueRing, DropColumn::Popup) == DropTick::All);
    CHECK(menu.Click("u/rin", 3));
    CHECK(RowTick(menu.drops, *uniqueRing, DropColumn::Popup) == DropTick::None);

    // All on a row ticks every signal; with only some on it reads partly ticked.
    CHECK(menu.Click("key", 1));
    CHECK(IsDropTicked(menu.drops, DropColumn::ChatLine, "key")
          && IsDropTicked(menu.drops, DropColumn::Popup, "key")
          && IsDropTicked(menu.drops, DropColumn::Pillar, "key"));
    CHECK(IsDropTicked(menu.drops, DropColumn::Marker, "key"));
    CHECK(menu.Click("key", 5));
    CHECK(!IsDropTicked(menu.drops, DropColumn::Marker, "key"));
    CHECK(menu.Click("key", 5));
    CHECK(menu.Click("key", 2));
    CHECK(!IsDropTicked(menu.drops, DropColumn::ChatLine, "key"));
    CHECK(RowAllTick(menu.drops, menu.rows[3]) == DropTick::Partial);
    menu.Frame();
    CHECK(menu.Click("key", 1));
    CHECK(RowAllTick(menu.drops, menu.rows[3]) == DropTick::All);

    // The Light Beams column greyed out: a click ticks nothing and the All
    // tick leaves it alone.
    DropHarness legacy;
    legacy.rows = menu.rows;
    legacy.availability = DropPillarAvailability::LegacyGraphics;
    legacy.Frame();
    legacy.Frame();
    CHECK(!legacy.Click("key", 4));
    CHECK(!IsDropTicked(legacy.drops, DropColumn::Pillar, "key"));
    CHECK(legacy.Click("key", 1));
    CHECK(IsDropTicked(legacy.drops, DropColumn::ChatLine, "key"));
    CHECK(!IsDropTicked(legacy.drops, DropColumn::Pillar, "key"));
    CHECK(RowAllTick(legacy.drops, legacy.rows[3], DropColumns{true, true, false})
          == DropTick::All);

    // The search shows the matching rows only.
    menu.Search("ring");
    CHECK(std::string_view(menu.state.search) == "ring");
    CHECK(menu.state.shown.size() == 2U);
    // The focused box owns the keyboard: the host swallows game hotkeys while
    // WantTextInput is set, and Enter gives it back.
    CHECK(ImGui::GetIO().WantTextInput);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
    menu.Frame();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
    menu.Frame();
    menu.Frame();
    CHECK(!ImGui::GetIO().WantTextInput);
    CHECK(std::string_view(menu.state.search) == "ring");
    CHECK(menu.Cell("key", 1) == nullptr);
    CHECK(menu.Cell("rin", 1) != nullptr && menu.Cell("u/rin", 1) != nullptr);
    // A column header acts on those rows only.
    CHECK(menu.Click("", 2));
    CHECK(IsDropTicked(menu.drops, DropColumn::ChatLine, "rin"));
    CHECK(IsDropTicked(menu.drops, DropColumn::ChatLine, "u:Stone of Jordan"));
    CHECK(IsDropTicked(menu.drops, DropColumn::ChatLine, "u:Nagelring"));
    CHECK(!IsDropTicked(menu.drops, DropColumn::ChatLine, "amu"));
    CHECK(!IsDropTicked(menu.drops, DropColumn::ChatLine, "s:Angelic Wings"));
    // Clicked again, the header unticks them.
    CHECK(menu.Click("", 2));
    CHECK(!IsDropTicked(menu.drops, DropColumn::ChatLine, "rin"));
    CHECK(!IsDropTicked(menu.drops, DropColumn::ChatLine, "u:Nagelring"));
    // The All header ticks every signal of the rows shown.
    CHECK(menu.Click("", 1));
    CHECK(IsDropTicked(menu.drops, DropColumn::Pillar, "u:Nagelring"));
    CHECK(IsDropTicked(menu.drops, DropColumn::Popup, "rin"));
    CHECK(!IsDropTicked(menu.drops, DropColumn::Pillar, "s:Angelic Wings"));

    // No match: no rows, and the list says so.
    menu.Search("zzzz");
    CHECK(menu.state.shown.empty());
    CHECK(menu.Cell("key", 1) == nullptr);

}

// "Name items before identification" (#1174): the switch unfolds the unique and
// set base rows into their items, never changes a tick, and the announcements
// follow it. Driven through the drawn controls, with no screen.
void CheckNameItemsSwitch() {
    // The previous list's search box may still be the active item.
    ImGui::GetIO().AddMousePosEvent(-1000.0F, -1000.0F);
    ImGui::NewFrame();
    ImGui::ClearActiveID();
    ImGui::EndFrame();
    DropHarness menu;
    const std::string weapons = "name\tcode\ttype\tnamestr\r\nHand Axe\thax\taxe\thax\r\n";
    const std::string armor = "name\tcode\ttype\tnamestr\r\nCap\tcap\thelm\tcap\r\n";
    const std::string misc =
        "name\tcode\ttype\tnamestr\r\nRing\trin\tring\trin\r\nAmulet\tamu\tamul\tamu\r\n"
        "Key\tkey\tkey\tkey\r\nBer Rune\tr30\trune\tr30\r\n";
    const std::string uniques =
        "index\tenabled\tcode\r\nStone of Jordan\t1\trin\r\nNagelring\t1\trin\r\n";
    const std::string setItems =
        "index\tset\titem\r\nAngelic Wings\tAngelic Raiment\tamu\r\n";
    auto parsed = ParseDropCatalogue(DropTables{
        weapons, armor, misc, {}, uniques, setItems, {}});
    CHECK(parsed.has_value());
    if (!parsed) return;
    menu.rows = std::move(*parsed);
    menu.Frame();
    menu.Frame();

    // The master switch hides the list and keeps every tick.
    CHECK(!DropsOptions{}.enabled);
    CHECK(menu.ClickAt(menu.probe.enabledX, menu.probe.enabledY));
    CHECK(!menu.drops.enabled);
    menu.Frame();
    CHECK(menu.probe.cells.empty() && menu.probe.enabledX > 0.0F);
    CHECK(menu.ClickAt(menu.probe.enabledX, menu.probe.enabledY));
    CHECK(menu.drops.enabled);
    menu.Frame();

    // Off by default: base rows, no specific rows.
    CHECK(!menu.drops.nameItems);
    CHECK(menu.Cell("u/rin", 2) != nullptr && menu.Cell("s/amu", 2) != nullptr);
    CHECK(menu.Cell("u:Stone of Jordan", 2) == nullptr);
    CHECK(menu.probe.switchX > 0.0F);

    // On: every unique and set base unfolds into its items; other rows stay.
    CHECK(menu.ClickAt(menu.probe.switchX, menu.probe.switchY));
    CHECK(menu.drops.nameItems);
    menu.Frame();
    CHECK(menu.Cell("u/rin", 2) == nullptr && menu.Cell("s/amu", 2) == nullptr);
    for (const auto* id : {"u:Stone of Jordan", "u:Nagelring", "s:Angelic Wings"}) {
        for (int column = 0; column < 6; ++column) {
            CHECK(menu.Cell(id, column) != nullptr);
        }
    }
    CHECK(menu.Cell("rin", 2) != nullptr && menu.Cell("key", 2) != nullptr
          && menu.Cell("r30", 2) != nullptr);

    // Tick only the Stone of Jordan's chat line, with the switch on.
    CHECK(menu.Click("u:Stone of Jordan", 2));
    CHECK(menu.drops.chatLine.size() == 1U);
    CHECK(menu.drops.chatLine.at("u:Stone of Jordan"));
    CHECK(menu.drops.popup.empty() && menu.drops.pillar.empty());
    const auto ticksOn = menu.drops;

    // Off: the base row unfolds back and reads partly ticked; no tick moved.
    CHECK(menu.ClickAt(menu.probe.switchX, menu.probe.switchY));
    CHECK(!menu.drops.nameItems);
    menu.Frame();
    CHECK(menu.Cell("u/rin", 2) != nullptr);
    CHECK(menu.Cell("u:Stone of Jordan", 2) == nullptr);
    CHECK(menu.drops.chatLine == ticksOn.chatLine);
    CHECK(menu.drops.popup == ticksOn.popup && menu.drops.pillar == ticksOn.pillar);
    const DropRow* uniqueRing = nullptr;
    for (const auto& row : menu.rows) {
        if (row.kind == DropRowKind::UniqueBase) uniqueRing = &row;
    }
    CHECK(uniqueRing != nullptr);
    if (uniqueRing == nullptr) return;
    CHECK(RowTick(menu.drops, *uniqueRing, DropColumn::ChatLine) == DropTick::Partial);

    // Only the Stone of Jordan fires, with the switch either way; the line
    // names the base off and the item on.
    for (const auto nameItems : {false, true}) {
        std::vector<std::string> fired;
        std::string line;
        for (const auto& row : menu.rows) {
            if (row.kind != DropRowKind::UniqueBase
                && row.kind != DropRowKind::SetBase) {
                continue;
            }
            for (const auto& item : row.items) {
                if (IsDropChatLineEnabled(menu.drops, item.key)
                    || IsDropPopupEnabled(menu.drops, item.key)) {
                    fired.push_back(item.key);
                    line = FormatDropLine(
                        "{item} dropped",
                        DropAnnouncementName(row.kind, row.name, item.name,
                                             nameItems, "Unique {base}",
                                             "Set {base}"));
                }
            }
        }
        CHECK(fired == std::vector<std::string>{"u:Stone of Jordan"});
        CHECK(line == (nameItems ? "Stone of Jordan dropped" : "Unique Ring dropped"));
    }

    // The switch is saved with the other Drop Markers settings.
    menu.drops.nameItems = true;
    Config config;
    config.drops = menu.drops;
    const auto text = SerializeConfig(config);
    CHECK(text.find("name_items_before_identification = true") != std::string::npos);
    const auto reloaded = ParseConfig(text);
    CHECK(reloaded.drops.nameItems);
    CHECK(reloaded.drops.chatLine == menu.drops.chatLine);
    CHECK(SerializeConfig(reloaded) == text);
}
} // namespace

int main() {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = {1920.0F, 1080.0F};
    io.DeltaTime = 1.0F / 60.0F;
    io.Fonts->AddFontDefault();
    CHECK(io.Fonts->Build());
    Config config{};
    bool expanded{};
    CHECK(!Frame(config, expanded).expanded);
    // Dear ImGui keeps the preceding game's header state in this context.
    for (const auto section : Sections) {
        Panel()->StateStorage.SetInt(Panel()->GetID(UiText(section)), 1);
    }
    expanded = true;
    CHECK(Frame(config, expanded).expanded);
    CheckCollapsedSections();

    // Opening sections during a game must work and stay open on later frames.
    for (const auto section : Sections) {
        Panel()->StateStorage.SetInt(Panel()->GetID(UiText(section)), 1);
    }
    CHECK(!Frame(config, expanded).saveRequested);
    for (const auto section : Sections) {
        CHECK(Panel()->StateStorage.GetInt(Panel()->GetID(UiText(section)), 0) == 1);
    }
    config.menu.theme = MenuTheme::ArcaneSanctuary;
    config.overlay.opacity = 0.43F;
    config.revealMap = true;
    config.menu.startExpanded = true; // Obsolete inputs cannot force open.
    config.overlay.startMenuOpen = true;
    const auto savedSettings = SerializeConfig(config);
    const auto nextGame = Frame(config, expanded, 2U);
    CHECK(!nextGame.expanded && !expanded && !nextGame.saveRequested);
    CHECK(SerializeConfig(config) == savedSettings);
    expanded = true;
    CHECK(Frame(config, expanded, 2U).expanded);
    CheckCollapsedSections();

    // Drive the real checkbox: a click changes the setting and asks for a save.
    const auto rowHeight = ImGui::GetFontSize()
        + ImGui::GetStyle().FramePadding.y * 2.0F + ImGui::GetStyle().ItemSpacing.y;
    const auto start = Panel()->DC.CursorStartPos;
    io.AddMousePosEvent(start.x + 8.0F, start.y + rowHeight + 8.0F);
    (void)Frame(config, expanded, 2U);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    CHECK(!Frame(config, expanded, 2U).saveRequested);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    CHECK(Frame(config, expanded, 2U).saveRequested);
    CHECK(!config.enabled);
    CHECK(!Frame(config, expanded, 2U).saveRequested);

    // A drag changes the live value, saves once on release, and cannot lose
    // that save when the panel closes before the edited item deactivates.
    Panel()->StateStorage.SetInt(Panel()->GetID(UiText(UiTextId::MapAndReveal)), 1);
    (void)Frame(config, expanded, 2U);
    const auto opacityBefore = config.overlay.opacity;
    io.AddMousePosEvent(start.x + 60.0F, start.y + rowHeight * 6.0F + 8.0F);
    (void)Frame(config, expanded, 2U);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    CHECK(!Frame(config, expanded, 2U).saveRequested);
    io.AddMousePosEvent(start.x + 220.0F, start.y + rowHeight * 6.0F + 8.0F);
    CHECK(!Frame(config, expanded, 2U).saveRequested);
    CHECK(config.overlay.opacity != opacityBefore);
    expanded = false;
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    CHECK(Frame(config, expanded, 2U).saveRequested);
    CHECK(!Frame(config, expanded, 2U).saveRequested);

    // New sessions reset even when the preceding frame was already collapsed.
    CHECK(!Frame(config, expanded, 3U).expanded);
    expanded = true;
    (void)Frame(config, expanded, 3U);
    CheckCollapsedSections();
    CheckDropMarkersList();
    CheckNameItemsSwitch();
    CheckMapOccluders();
    CheckPanelRectangles();
    ImGui::DestroyContext();
    return Failures == 0 ? 0 : 1;
}
