#include "gold.hpp"
#include "policy.hpp"
#include "settings_page.hpp"

#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

namespace {
auto Require(bool value, const char* expression, int line) -> bool {
    if (value) return true;
    std::cerr << "line " << line << ": failed: " << expression << '\n';
    return false;
}
}

#define REQUIRE(value) do { if (!Require((value), #value, __LINE__)) return 1; } while (false)

int main(int argc, char** argv) {
    using namespace ruffneckk::remote_stash;

    const auto missingMpqButtonConfig =
        std::filesystem::temp_directory_path()
        / "ruffneckk-remote-stash-missing-test"
        / "nested"
        / "button.toml";
    std::error_code missingMpqButtonConfigError;
    const auto missingMpqButtonConfigStatus = std::filesystem::status(
        missingMpqButtonConfig, missingMpqButtonConfigError);
    REQUIRE(!std::filesystem::exists(missingMpqButtonConfigStatus));
    REQUIRE(!missingMpqButtonConfigError
        || IsMissingFilesystemEntryError(missingMpqButtonConfigError));

    Hotkey hotkey{};
    REQUIRE(ParseHotkey("F24", hotkey));
    REQUIRE(hotkey.virtualKey == 0x87 && hotkey.device == InputDevice::Keyboard);
    REQUIRE(!ParseHotkey("F25", hotkey));
    REQUIRE(!ParseHotkey("F4294967297", hotkey));
    REQUIRE(ParseHotkey(";", hotkey));
    REQUIRE(hotkey.virtualKey == 0xBA && ModifierIndex(hotkey) == 0);
    REQUIRE(ParseHotkey("CTRL+SHIFT+F3", hotkey));
    REQUIRE(ModifierIndex(hotkey) == 4);
    REQUIRE(ParseHotkey("MOUSE4", hotkey));
    REQUIRE(hotkey.device == InputDevice::Mouse && hotkey.virtualKey == 0x05);

    REQUIRE(argc == 4);
    std::ifstream configFile(argv[1], std::ios::binary);
    REQUIRE(configFile.good());
    std::ostringstream configStream;
    configStream << configFile.rdbuf();
    REQUIRE(configStream.str().find(
        "close_remote_stash_and_inventory_together = false")
        != std::string::npos);
    REQUIRE(configStream.str().find("hotkey_mode") == std::string::npos);

    HotkeyConfig config{};
    std::string error;
    REQUIRE(ParseConfig(configStream.str(), config, error));
    REQUIRE(config.enabled);
    REQUIRE(config.inventoryButtonEnabled);
    REQUIRE(config.hotkeyEnabled);
    REQUIRE(config.controllerEnabled && config.keepOpenWhileWalking);
    REQUIRE(!config.diagnostics);
    REQUIRE(config.hotkeyText == "SHIFT+R");
    REQUIRE(config.hotkey.virtualKey == 'R');
    REQUIRE(config.hotkey.shift);
    REQUIRE(ModifierIndex(config.hotkey) == 1);
    REQUIRE(!config.closeRemoteStashAndInventoryTogether);
    REQUIRE(config.button.placement == ButtonPlacement::Automatic);
    REQUIRE(config.button.anchor == ButtonAnchor::BottomLeft);
    REQUIRE(config.button.offsetX == 0 && config.button.offsetY == 0);
    REQUIRE(config.button.width == 128 && config.button.height == 80);
    REQUIRE(config.button.spriteFile.empty());
    REQUIRE(config.button.lowendSpriteFile.empty());
    REQUIRE(config.button.normalFrame == 0);
    REQUIRE(config.button.pressedFrame == 2);
    REQUIRE(config.button.disabledFrame == 1);
    REQUIRE(config.button.hoveredFrame == 3);

    HotkeyConfig enabled{};
    REQUIRE(ParseConfig(
        "enabled = true\nhotkey = \"ALT+F12\"\n",
        enabled,
        error));
    REQUIRE(enabled.enabled);
    REQUIRE(enabled.inventoryButtonEnabled);
    REQUIRE(enabled.hotkeyEnabled);
    REQUIRE(enabled.hotkey.virtualKey == 0x7B);
    REQUIRE(enabled.hotkey.alt);
    REQUIRE(ModifierIndex(enabled.hotkey) == 3);
    REQUIRE(!enabled.closeRemoteStashAndInventoryTogether);

    auto invalid = configStream.str();
    invalid += "\n[unknown]\nenabled = true\n";
    REQUIRE(!ParseConfig(invalid, config, error));
    REQUIRE(ParseConfig(
        "enabled = true\nhotkey = \";\"\n"
        "close_remote_stash_and_inventory_together = true\n",
        config,
        error));
    REQUIRE(config.closeRemoteStashAndInventoryTogether);
    REQUIRE(ParseConfig(
        "enabled = true\nhotkey = \";\"\nhotkey_mode = \"remoteAndInventory\"\n",
        config,
        error));
    REQUIRE(config.closeRemoteStashAndInventoryTogether);
    REQUIRE(ParseConfig(
        "enabled = true\nhotkey = \";\"\nhotkey_mode = \"remoteOnly\"\n",
        config,
        error));
    REQUIRE(!config.closeRemoteStashAndInventoryTogether);
    REQUIRE(ParseConfig(
        "enabled = true\ninventory_button_enabled = false\n"
        "hotkey_enabled = true\nhotkey = \"SHIFT+R\"\n"
        "[diagnostics]\nenabled = true\n",
        config,
        error));
    REQUIRE(config.enabled);
    REQUIRE(!config.inventoryButtonEnabled);
    REQUIRE(config.hotkeyEnabled);
    REQUIRE(config.diagnostics);
    REQUIRE(!ParseConfig(
        "enabled = true\nhotkey = \"SHIFT+R\"\ndiagnostics = false\n"
        "[diagnostics]\nenabled = true\n",
        config,
        error));
    REQUIRE(ParseConfig(
        "enabled = false\nhotkey = \"SHIFT+R\"\n",
        config,
        error));
    REQUIRE(config.enabled);
    REQUIRE(config.inventoryButtonEnabled && !config.hotkeyEnabled);
    REQUIRE(ParseConfig(
        "enabled = false\ninventory_button_enabled = true\n"
        "hotkey_enabled = true\nhotkey = \"SHIFT+R\"\n",
        config,
        error));
    REQUIRE(!config.enabled);
    REQUIRE(config.inventoryButtonEnabled && config.hotkeyEnabled);
    REQUIRE(!ParseConfig(
        "enabled = true\nhotkey = \";\"\nhotkey_mode = \"paired\"\n",
        config,
        error));
    REQUIRE(!ParseConfig(
        "enabled = true\nhotkey = \";\"\nhotkey_mode = \"remoteOnly\"\n"
        "hotkey_mode = \"remoteAndInventory\"\n",
        config,
        error));
    REQUIRE(!ParseConfig(
        "enabled = true\nhotkey = \";\"\n"
        "close_remote_stash_and_inventory_together = false\n"
        "close_remote_stash_and_inventory_together = true\n",
        config,
        error));
    REQUIRE(!ParseConfig(
        "enabled = true\nhotkey = \";\"\n"
        "hotkey_mode = \"remoteOnly\"\n"
        "close_remote_stash_and_inventory_together = true\n",
        config,
        error));
    REQUIRE(!ParseConfig(
        "enabled = true\nhotkey = \";\"\n"
        "close_remote_stash_and_inventory_together = true\n"
        "hotkey_mode = \"remoteOnly\"\n",
        config,
        error));
    REQUIRE(!ParseConfig(
        "enabled = true\nhotkey = \";\"\n"
        "close_remote_stash_and_inventory_together = maybe\n",
        config,
        error));
    REQUIRE(!ParseConfig(
        "enabled = true\nhotkey = \";\"\nhotkey = \"F1\"\n",
        config,
        error));
    REQUIRE(ParseConfig(
        "enabled = true\ninventory_button_enabled = true\n"
        "hotkey_enabled = false\nhotkey = \"SHIFT+R\"\n"
        "[button]\nplacement = \"custom\"\nanchor = \"topRight\"\n"
        "offset_x = -42\noffset_y = 17\nwidth = 222\nheight = 99\n"
        "sprite_file = 'sprites\\custom.sprite'\n"
        "lowend_sprite_file = \"sprites/custom.lowend.sprite\"\n"
        "normal_frame = 4\npressed_frame = 5\n"
        "disabled_frame = 6\nhovered_frame = 7\n",
        config,
        error));
    REQUIRE(config.button.placement == ButtonPlacement::Custom);
    REQUIRE(config.button.anchor == ButtonAnchor::TopRight);
    REQUIRE(config.button.offsetX == -42 && config.button.offsetY == 17);
    REQUIRE(config.button.width == 222 && config.button.height == 99);
    REQUIRE(config.button.spriteFile == "sprites\\custom.sprite");
    REQUIRE(config.button.lowendSpriteFile == "sprites/custom.lowend.sprite");
    REQUIRE(config.button.normalFrame == 4);
    REQUIRE(config.button.pressedFrame == 5);
    REQUIRE(config.button.disabledFrame == 6);
    REQUIRE(config.button.hoveredFrame == 7);

    ButtonConfig mpqButton{};
    REQUIRE(ParseMpqButtonConfig(
        "# Per-skin Remote Stash button\n"
        "[button]\n"
        "placement = \"custom\"\n"
        "anchor = \"topRight\"\n"
        "offset_x = -77\n"
        "offset_y = 31\n"
        "width = 220\n"
        "height = 96\n"
        "sprite_file = \"data/hd/global/ui/panel/inventory/skin.sprite\"\n"
        "lowend_sprite_file = 'data\\hd\\global\\ui\\panel\\inventory\\skin.lowend.sprite'\n"
        "normal_frame = 4\n"
        "pressed_frame = 5\n"
        "disabled_frame = 6\n"
        "hovered_frame = 7\n",
        mpqButton,
        error));
    REQUIRE(mpqButton.placement == ButtonPlacement::Custom);
    REQUIRE(mpqButton.anchor == ButtonAnchor::TopRight);
    REQUIRE(mpqButton.offsetX == -77 && mpqButton.offsetY == 31);
    REQUIRE(mpqButton.width == 220 && mpqButton.height == 96);
    REQUIRE(mpqButton.spriteFile
        == "data/hd/global/ui/panel/inventory/skin.sprite");
    REQUIRE(mpqButton.lowendSpriteFile
        == "data\\hd\\global\\ui\\panel\\inventory\\skin.lowend.sprite");
    REQUIRE(mpqButton.normalFrame == 4);
    REQUIRE(mpqButton.pressedFrame == 5);
    REQUIRE(mpqButton.disabledFrame == 6);
    REQUIRE(mpqButton.hoveredFrame == 7);
    REQUIRE(ParseMpqButtonConfig(
        "[button]\noffset_x = 12\n",
        mpqButton,
        error));
    REQUIRE(mpqButton.placement == ButtonPlacement::Automatic);
    REQUIRE(mpqButton.anchor == ButtonAnchor::BottomLeft);
    REQUIRE(mpqButton.offsetX == 12 && mpqButton.offsetY == 0);
    REQUIRE(mpqButton.width == 128 && mpqButton.height == 80);
    REQUIRE(mpqButton.spriteFile.empty());
    REQUIRE(!ParseMpqButtonConfig(
        "offset_x = 12\n",
        mpqButton,
        error));
    REQUIRE(!ParseMpqButtonConfig(
        "[diagnostics]\nenabled = true\n",
        mpqButton,
        error));
    REQUIRE(!ParseMpqButtonConfig(
        "[button]\nsprite_file = \"C:/skin.sprite\"\n",
        mpqButton,
        error));
    REQUIRE(!ParseMpqButtonConfig(
        "[button]\nsprite_file = \"../skin.sprite\"\n",
        mpqButton,
        error));
    REQUIRE(!ParseMpqButtonConfig(
        "[button]\noffset_x = 1\noffset_x = 2\n",
        mpqButton,
        error));

    const auto mpqRoots = BuildActiveModMpqRoots(
        "SkinA",
        "C:/D2R/mods/SkinA",
        "C:/D2R/mods/SkinA/d2rloader",
        "C:/D2R",
        true);
    REQUIRE(mpqRoots.size() == 1);
    REQUIRE(mpqRoots[0].generic_string()
        == "C:/D2R/mods/SkinA/SkinA.mpq");
    const auto globalFallbackRoot = BuildActiveModMpqRoots(
        "SkinA", {}, {}, "C:/D2R", true);
    REQUIRE(globalFallbackRoot.size() == 1);
    REQUIRE(globalFallbackRoot[0].generic_string()
        == "C:/D2R/mods/SkinA/SkinA.mpq");
    REQUIRE(BuildActiveModMpqRoots(
        "../SkinA", {}, {}, {}, true).empty());
    REQUIRE(!ParseConfig(
        "enabled = true\nhotkey = \"SHIFT+R\"\n"
        "[button]\nwidth = 0\n",
        config,
        error));
    REQUIRE(!ParseConfig(
        "enabled = true\nhotkey = \"SHIFT+R\"\n"
        "[button]\nhovered_frame = 256\n",
        config,
        error));
    REQUIRE(!ParseConfig(
        "enabled = true\nhotkey = \"SHIFT+R\"\n"
        "[button]\nanchor = \"middle\"\n",
        config,
        error));
    REQUIRE(!ParseConfig(
        "enabled = true\n",
        config,
        error));

    REQUIRE(IsRemoteStashUiMessage(
        "PanelManager", "OpenPanel", "RuffnecKkRemoteStash"));
    REQUIRE(!IsRemoteStashUiMessage(
        "PlayerInventoryPanelMessage", "DropGold", ""));
    REQUIRE(!IsRemoteStashUiMessage(
        "PanelManager", "OpenPanel", "SettingsPanel"));

    const auto readBytes = [](const char* path) {
        std::ifstream file(path, std::ios::binary);
        if (!file) return std::vector<std::uint8_t>{};
        return std::vector<std::uint8_t>(
            std::istreambuf_iterator<char>(file),
            std::istreambuf_iterator<char>());
    };
    const auto sprite = readBytes(argv[2]);
    const auto lowend = readBytes(argv[3]);
    REQUIRE(!sprite.empty() && !lowend.empty());
    SpriteMetadata spriteMetadata{};
    SpriteMetadata lowendMetadata{};
    REQUIRE(InspectSpA1Sprite(
        sprite.data(), sprite.size(), spriteMetadata));
    REQUIRE(InspectSpA1Sprite(
        lowend.data(), lowend.size(), lowendMetadata));
    REQUIRE(spriteMetadata.frameCount == 4);
    REQUIRE(spriteMetadata.frameWidth == 128);
    REQUIRE(spriteMetadata.height == 80);
    REQUIRE(lowendMetadata.frameCount == 4);
    REQUIRE(lowendMetadata.frameWidth == 64);
    REQUIRE(lowendMetadata.height == 40);

    // A frameless sprite must leave the inventory visible around every state.
    // Check real embedded artwork, including the low-end asset, not a fixture.
    for (const auto* asset : {&sprite, &lowend}) {
        SpriteMetadata metadata{};
        REQUIRE(InspectSpA1Sprite(asset->data(), asset->size(), metadata));
        REQUIRE(asset->size() == 40ULL + metadata.atlasWidth * metadata.height * 4ULL);
        for (std::uint32_t frame = 0; frame < metadata.frameCount; ++frame) {
            std::size_t visible{};
            for (std::int32_t y = 0; y < metadata.height; ++y) {
                for (std::int32_t x = 0; x < metadata.frameWidth; ++x) {
                    const auto alpha = (*asset)[40 + (
                        y * metadata.atlasWidth + frame * metadata.frameWidth + x) * 4 + 3];
                    if (x == 0 || y == 0 || x == metadata.frameWidth - 1
                        || y == metadata.height - 1) REQUIRE(alpha == 0);
                    if (alpha > 16) ++visible;
                }
            }
            const auto area = static_cast<std::size_t>(metadata.frameWidth * metadata.height);
            REQUIRE(visible > area / 4 && visible < area * 3 / 4);
        }
    }

    const ButtonConfig defaultButton{};
    REQUIRE(ButtonFramesFit(defaultButton, spriteMetadata.frameCount));
    REQUIRE(!ButtonFramesFit(defaultButton, 3));
    const auto layout = BuildButtonLayoutJson(defaultButton);
    REQUIRE(layout.find("\"type\": \"ButtonWidget\"")
        != std::string::npos);
    REQUIRE(layout.find(
        "\"name\": \"ruffneckk-remote-stash/inventory-button\"")
        != std::string::npos);
    REQUIRE(layout.find("\"x\": -32000") != std::string::npos);
    REQUIRE(layout.find("\"width\": 128") != std::string::npos);
    REQUIRE(layout.find("\"height\": 80") != std::string::npos);
    REQUIRE(layout.find(
        "D2RLoader\\\\ruffneckk-remote-stash\\\\inventory-button")
        != std::string::npos);
    REQUIRE(layout.find("\"normalFrame\": 0") != std::string::npos);
    REQUIRE(layout.find("\"pressedFrame\": 2") != std::string::npos);
    REQUIRE(layout.find("\"disabledFrame\": 1") != std::string::npos);
    REQUIRE(layout.find("\"hoveredFrame\": 3") != std::string::npos);
    REQUIRE(layout.find(
        "\"tooltipString\": \"@ruffneckk-remote-stash:OpenStash\"")
        != std::string::npos);
    REQUIRE(layout.find(
        "\"tooltipString\": \"@OpenCurrentStashLegend\"")
        == std::string::npos);
    REQUIRE(layout.find("PanelManager:OpenPanel:RuffnecKkRemoteStash")
        != std::string::npos);
    REQUIRE(layout.find("DropGold") == std::string::npos);

    // Existing explicit sizes remain player-owned, including former defaults.
    HotkeyConfig legacyButton{};
    REQUIRE(ParseConfig(
        "enabled = true\nhotkey = \"SHIFT+R\"\n[button]\nwidth = 176\nheight = 112\n",
        legacyButton, error));
    REQUIRE(legacyButton.button.width == 176 && legacyButton.button.height == 112);
    const WidgetRect compactButton{0, 0, defaultButton.width, defaultButton.height};
    // Representative small and expanded panels use their own grid/footer geometry.
    // A larger background texture or fixed 1648px position must not be needed.
    for (const auto rows : {4, 6, 8}) {
        const WidgetRect ownGrid{95, 200, 980, rows * 98};
        const auto bottom = ownGrid.y + ownGrid.height;
        const WidgetRect ownPanel{0, 0, 1270, bottom + 158};
        const WidgetRect ownGold{780, bottom + 20, 80, 80};
        const WidgetRect ownAmount{860, bottom + 20, 249, 48};
        const auto result = PlaceDesktopFooterLeft(
            ownPanel, ownGrid, ownGold, ownAmount, compactButton);
        REQUIRE(result.valid);
        REQUIRE(Contains(ownPanel, result.rect));
        REQUIRE(!Intersects(ownGrid, result.rect));
        REQUIRE(!Intersects(UnionRect(ownGold, ownAmount), result.rect));
    }
    const auto compact = PlaceDesktopFooterLeft(
        {0, 0, 1000, 1400}, {100, 200, 700, 1100},
        {780, 1310, 80, 80}, {860, 1310, 120, 80}, compactButton);
    REQUIRE(compact.valid && compact.rect.y == 1310);
    REQUIRE(!PlaceDesktopFooterLeft(
        {0, 0, 1000, 1400}, {100, 200, 700, 1100},
        {780, 1310, 80, 80}, {860, 1310, 120, 80}, {0, 0, 176, 112}).valid);

    const WidgetRect panel{0, 0, 1000, 1600};
    const WidgetRect grid{100, 200, 700, 1100};
    const WidgetRect goldButton{780, 1380, 80, 80};
    const WidgetRect goldAmount{860, 1380, 120, 80};
    const WidgetRect button{0, 0, 176, 112};
    const auto automatic = PlaceDesktopFooterLeft(
        panel, grid, goldButton, goldAmount, button);
    REQUIRE(automatic.valid);
    REQUIRE(automatic.rect.x == grid.x);
    REQUIRE(!Intersects(automatic.rect, grid));
    REQUIRE(!Intersects(automatic.rect, UnionRect(goldButton, goldAmount)));
    auto custom = PlaceAtAnchor(
        panel, button, ButtonAnchor::BottomRight, -20, -30, true);
    REQUIRE(custom.valid);
    REQUIRE(custom.rect.x == 804 && custom.rect.y == 1458);
    custom = PlaceAtAnchor(
        panel, button, ButtonAnchor::TopLeft, -50, -60, false);
    REQUIRE(custom.valid && custom.rect.x == -50 && custom.rect.y == -60);

    // The full rule: beside the gold when it fits, a free corner when it does not, and custom is exact
    ButtonConfig look{};
    look.width = 176;
    look.height = 112;
    auto resolved = ResolveButtonPlacement(look, panel, grid, goldButton, goldAmount);
    REQUIRE(resolved.valid && resolved.rect.x == grid.x);
    const WidgetRect tightPanel{0, 0, 1000, 1400};
    resolved = ResolveButtonPlacement(look, tightPanel, {100, 200, 700, 1100}, {780, 1310, 80, 80}, {860, 1310, 120, 80});
    REQUIRE(resolved.valid && Contains(tightPanel, resolved.rect));
    REQUIRE(!Intersects(resolved.rect, {100, 200, 700, 1100}));
    // A mod's button already sits beside the gold: take the next free place in that row, never on top of it
    const WidgetRect widePanel{0, 0, 1162, 1853}, wideGrid{92, 896, 980, 784};
    const WidgetRect coin{250, 1712, 60, 60}, amount{310, 1712, 270, 60};
    const WidgetRect others[]{{110, 1700, 90, 90}, {980, 1700, 90, 90}};
    const ButtonConfig small{};
    resolved = ResolveButtonPlacement(small, widePanel, wideGrid, coin, amount, others);
    REQUIRE(resolved.valid && resolved.rect.x >= 580 && Right(resolved.rect) <= 980);
    REQUIRE(resolved.rect.y == ResolveButtonPlacement(small, widePanel, wideGrid, coin, amount).rect.y);
    for (const auto& other : others) REQUIRE(!Intersects(resolved.rect, other));
    look.placement = ButtonPlacement::Custom;
    look.anchor = ButtonAnchor::TopLeft;
    look.offsetX = -5;
    resolved = ResolveButtonPlacement(look, panel, grid, goldButton, goldAmount);
    REQUIRE(resolved.valid && resolved.rect.x == -5 && resolved.rect.y == 0);

    // Gold: command 0x27 stores a withdrawal as amount - 1 and a deposit as its complement
    REQUIRE(!gold::Decode(0).deposit && gold::Decode(0).amount == 1);
    REQUIRE(gold::Decode(~4999U).deposit && gold::Decode(~4999U).amount == 5000);
    REQUIRE(gold::Decode(0x7FFFFFFFU).amount == 0 && gold::Decode(0x80000000U).amount == 0);
    const gold::Balance purse{5000, 700};
    auto moved = gold::Resolve(purse, purse, {true, 5000}, 10000, 5700);
    REQUIRE(moved.valid && moved.after.carried == 0 && moved.after.bank == 5700);
    moved = gold::Resolve(purse, purse, {false, 700}, 5700, 0);
    REQUIRE(moved.valid && moved.after.carried == 5700 && moved.after.bank == 0);
    REQUIRE(!gold::Resolve(purse, purse, {true, 5001}, 10000, 99999).valid);   // more than carried
    REQUIRE(!gold::Resolve(purse, purse, {false, 701}, 99999, 99999).valid);   // more than stored
    REQUIRE(!gold::Resolve(purse, purse, {true, 5000}, 10000, 5699).valid);    // stash limit
    REQUIRE(!gold::Resolve(purse, purse, {false, 700}, 5699, 99999).valid);    // carried limit
    REQUIRE(!gold::Resolve(purse, {4999, 700}, {true, 1}, 99999, 99999).valid);  // stale client amounts
    REQUIRE(!gold::Resolve(purse, {5000, 701}, {true, 1}, 99999, 99999).valid);
    REQUIRE(!gold::Resolve(purse, purse, {true, 0}, 99999, 99999).valid);
    const gold::Balance huge{2147483000, 2147483000};
    REQUIRE(!gold::Resolve(huge, huge, {true, 1000}, 0xFFFFFFFFU, 0xFFFFFFFFU).valid);  // no overflow

    // The settings page knows every key it shows, and a live edit reaches the parser
    REQUIRE(LivePage::Known("controller_enabled") && !LivePage::RestartRequired("controller_enabled"));
    REQUIRE(LivePage::RestartRequired("hotkey"));
    const auto schema = LivePage::Schema();
    for (std::size_t at = schema.find("key = \""); at != std::string::npos; at = schema.find("key = \"", at + 1)) {
        const auto name = schema.substr(at + 7, schema.find('"', at + 7) - at - 7);
        REQUIRE(LivePage::Known(name) && !LivePage::Value(HotkeyConfig{}, name).empty());
    }
    HotkeyConfig live{};
    REQUIRE(ParseConfig(RuffnecKk::LiveSettings::Edit(configStream.str(), "controller_enabled", "false"), live, error));
    REQUIRE(!live.controllerEnabled && live.hotkeyEnabled);
    REQUIRE(ParseConfig(RuffnecKk::LiveSettings::Edit(configStream.str(), "keep_open_while_walking", "false"), live, error));
    REQUIRE(!live.keepOpenWhileWalking && live.controllerEnabled);
    return 0;
}
