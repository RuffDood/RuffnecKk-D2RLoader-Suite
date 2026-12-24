#include "config_parser.hpp"
#include "default_config.hpp"

#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace {

bool Same(float left, float right) {
    return std::fabs(left - right) < 0.0001f;
}

bool SameColor(const FloatingDamage::Color& left, const FloatingDamage::Color& right) {
    return Same(left.red, right.red) && Same(left.green, right.green)
        && Same(left.blue, right.blue) && Same(left.alpha, right.alpha);
}

bool Expect(bool condition, const char* message) {
    if (condition) return true;
    std::cerr << message << '\n';
    return false;
}

// Fails the test through an empty text when "from" is not there.
std::string Replaced(std::string text, std::string_view from, std::string_view to) {
    const auto at = text.find(from);
    if (at == std::string::npos) {
        std::cerr << "missing in the shipped TOML: " << from << '\n';
        return {};
    }
    return text.replace(at, from.size(), to);
}

// D2RLoader adds this line at the end of an older file (seen in game).
const std::string BleedLine = "bleed = [0.92, 0.22, 0.10, 1.0]\n";

// The file that 1.5.6 shipped, made from today's.
std::string Shipped156(const std::string& shipped) {
    auto text = Replaced(shipped,
        "# Logs the first life loss shown, and totals when D2R closes.",
        "# Logs bounded renderer, projection, and first-hit details for troubleshooting.");
    text = Replaced(text,
        "# Save this file while D2R runs and the change applies at once.",
        "# Changes take effect after restarting D2R unless you use the plugin console commands.");
    text = Replaced(text,
        "# true uses the physical, fire, lightning, cold, poison, magic, and bleed colors\n"
        "# below. A physical critical uses the critical color. Bleed is open wounds.\n"
        "# false uses the normal/critical colors for every number.\n"
        "color_by_damage_type = true\n",
        "# false uses the normal/critical colors for every hit. true uses the physical,\n"
        "# fire, lightning, cold, poison, and magic colors below.\n"
        "color_by_damage_type = false\n");
    text = Replaced(text,
        "# true also shows each added hit as a small + number that rises beside the\n"
        "# combined one. false shows only the combined number.\n"
        "# Time: 0.01 to 60 seconds. Size: 0.001 to 16.\n"
        "# Travel and height offset: -4096 to 4096.\n"
        "show_tick_popups = false\n",
        "# Shows each added hit as a smaller travelling number beside the combined total.\n"
        "# Time: 0.01 to 60 seconds. Size: 0.001 to 16.\n"
        "# Travel and height offset: -4096 to 4096.\n"
        "show_tick_popups = true\n");
    text = Replaced(text,
        "# Safety limit for hit numbers, and apart from them for the running totals of\n"
        "# poison, bleed and other rapid damage. Valid range: 1 to 4096.\n",
        "# Safety limit for active and queued numbers. Valid range: 1 to 4096.\n");
    text = Replaced(text,
        "# Combines hits that follow each other on the same monster into one number.\n"
        "# Poison, bleed, burning and hits in a very fast stream, such as ground fire,\n"
        "# always add up in a running total beside the monster instead.\n",
        "# Combines rapid hits against the same monster into one running total.\n");
    return Replaced(text, BleedLine, "");
}

bool NumberColors(const FloatingDamage::Config& config) {
    using FloatingDamage::Element;
    using FloatingDamage::Kind;
    const auto is = [&](Kind kind, Element element, const FloatingDamage::Color& color) {
        return SameColor(FloatingDamage::NumberColor(config, kind, element), color);
    };
    if (!config.colorByDamageType)
        return is(Kind::Normal, Element::Bleed, config.normalColor)
            && is(Kind::Normal, Element::Fire, config.normalColor)
            && is(Kind::Critical, Element::Fire, config.criticalColor)
            && is(Kind::Critical, Element::Physical, config.criticalColor);
    return is(Kind::Normal, Element::Physical, config.physicalColor)
        && is(Kind::Critical, Element::Physical, config.criticalColor)
        && is(Kind::Normal, Element::Fire, config.fireColor)
        && is(Kind::Critical, Element::Fire, config.fireColor)
        && is(Kind::Critical, Element::Magic, config.magicColor)
        && is(Kind::Normal, Element::Poison, config.poisonColor)
        && is(Kind::Normal, Element::Bleed, config.bleedColor);
}

bool RejectWithoutMutation(std::string_view text) {
    FloatingDamage::Config output{};
    output.maxNumbersOnScreen = 777;
    output.fontIndex = 9;
    output.normalColor = {0.1f, 0.2f, 0.3f, 0.4f};
    std::string error;
    if (FloatingDamage::ParseConfigToml(text, output, error)) return false;
    return !error.empty()
        && output.maxNumbersOnScreen == 777
        && output.fontIndex == 9
        && SameColor(output.normalColor, FloatingDamage::Color{0.1f, 0.2f, 0.3f, 0.4f});
}

bool AcceptLegacyHotkeyWithoutApplying(std::string_view text) {
    FloatingDamage::Config output{};
    output.enabled = false;
    output.maxNumbersOnScreen = 777;
    output.fontIndex = 9;
    std::string error;
    if (!FloatingDamage::ParseConfigToml(text, output, error)) return false;
    const FloatingDamage::Config defaults{};
    return error.empty()
        && output.enabled == defaults.enabled
        && output.maxNumbersOnScreen == defaults.maxNumbersOnScreen
        && output.fontIndex == defaults.fontIndex;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Expected the shipped TOML path.\n";
        return 2;
    }
    std::ifstream input(argv[1], std::ios::binary);
    const std::string shipped{
        std::istreambuf_iterator<char>(input),
        std::istreambuf_iterator<char>()};
    bool ok = Expect(input.is_open() && !input.bad(), "Could not read the shipped TOML.");
    ok &= Expect(
        shipped == RuffnecKk::FloatingDamage::DefaultConfigToml,
        "Generated default TOML is not byte-exact with the shipped file.");

    FloatingDamage::Config config{};
    std::string error;
    ok &= Expect(
        FloatingDamage::ParseConfigToml(shipped, config, error),
        error.c_str());
    ok &= Expect(config.enabled, "enabled mismatch");
    ok &= Expect(!config.diagnosticsEnabled, "diagnostics mismatch");
    ok &= Expect(config.maxNumbersOnScreen == 160, "max_numbers mismatch");
    ok &= Expect(config.fontIndex == 13, "default font_index mismatch");
    const FloatingDamage::Config defaults{};
    ok &= Expect(defaults.fontIndex == 13, "constructed font default mismatch");
    FloatingDamage::Config sparse{};
    ok &= Expect(FloatingDamage::ParseConfigToml(
        "[general]\nenabled = true\n", sparse, error) && sparse.fontIndex == 13,
        "omitted font setting must default to Exocet");
    for (int index = 0; index <= 13; ++index) {
        FloatingDamage::Config selected{};
        const std::string text = "[general]\nfont_index = " + std::to_string(index) + "\n";
        ok &= Expect(FloatingDamage::ParseConfigToml(text, selected, error)
            && selected.fontIndex == index, "explicit font selection changed");
    }
    ok &= Expect(config.colorByDamageType && sparse.colorByDamageType,
        "color_by_damage_type must default to true, also when the file omits it");
    ok &= Expect(NumberColors(config), "a damage type has the wrong color");
    // A file from before 2.0: its own choice stays, and bleed gets the default.
    FloatingDamage::Config before{};
    ok &= Expect(FloatingDamage::ParseConfigToml(Shipped156(shipped), before, error)
        && !before.colorByDamageType && before.showTickPopups
        && NumberColors(before)
        && SameColor(before.bleedColor, config.bleedColor),
        "a 1.5.6 TOML must load, keep its two choices and get the bleed default");

    // Only pd2rX turns the plugin's own DPS counter off by default.
    ok &= Expect(config.showDpsCounter, "shipped show_dps_counter must stay on");
    for (const char* mod : {"pd2rX", "PD2RX", "pd2rx"}) {
        ok &= Expect(!FloatingDamage::DefaultShowDpsCounterForMod(mod),
            "pd2rX must default the DPS counter off");
        FloatingDamage::Config pd2rx{};
        const std::string text = FloatingDamage::DefaultConfigTomlForMod(
            RuffnecKk::FloatingDamage::DefaultConfigToml, mod);
        ok &= Expect(FloatingDamage::ParseConfigToml(text, pd2rx, error)
            && !pd2rx.showDpsCounter && pd2rx.enabled
            && pd2rx.fontIndex == config.fontIndex,
            "pd2rX default TOML must differ only by show_dps_counter = false");
        ok &= Expect(text.find("show_dps_counter = true") == std::string::npos
            && text.find("show_dps_counter = false") != std::string::npos,
            "pd2rX default TOML must turn the DPS counter off");
        // A loader-written (never-edited) shipped TOML is replaced on pd2rX.
        ok &= Expect(FloatingDamage::ShouldApplyModDefault(
                shipped, RuffnecKk::FloatingDamage::DefaultConfigToml, mod),
            "pd2rX must replace an untouched shipped TOML");
        // So is an untouched file of 1.5.6, with its older comments.
        const std::string older = Shipped156(shipped);
        ok &= Expect(FloatingDamage::ShouldApplyModDefault(
                older, RuffnecKk::FloatingDamage::DefaultConfigToml, mod)
            && FloatingDamage::ShouldApplyModDefault(
                older + BleedLine, RuffnecKk::FloatingDamage::DefaultConfigToml, mod)
            && !FloatingDamage::ShouldApplyModDefault(
                older + "#", RuffnecKk::FloatingDamage::DefaultConfigToml, mod)
            && !FloatingDamage::ShouldApplyModDefault(
                "", RuffnecKk::FloatingDamage::DefaultConfigToml, mod),
            "pd2rX must replace an untouched 1.5.6 TOML only");
        for (const auto& [from, to] : {
                std::pair{"color_by_damage_type = false", "color_by_damage_type = true"},
                std::pair{"show_tick_popups = true", "show_tick_popups = false"},
                std::pair{"text_size = 38.0", "text_size = 60.0"},
                std::pair{"normal = [0.92,", "normal = [0.91,"},
                std::pair{"# Font index", "# My font index"}}) {
            ok &= Expect(!FloatingDamage::ShouldApplyModDefault(
                    Replaced(older, from, to),
                    RuffnecKk::FloatingDamage::DefaultConfigToml, mod)
                && !FloatingDamage::ShouldApplyModDefault(
                    Replaced(older, from, to) + BleedLine,
                    RuffnecKk::FloatingDamage::DefaultConfigToml, mod),
                "pd2rX must keep an edited 1.5.6 TOML");
        }
        // The pd2rX file, also after the player sets the value back to true,
        // is never replaced again.
        std::string turnedOn = text;
        turnedOn.replace(turnedOn.find("show_dps_counter = false"),
            std::strlen("show_dps_counter = false"), "show_dps_counter = true");
        ok &= Expect(!FloatingDamage::ShouldApplyModDefault(
                text, RuffnecKk::FloatingDamage::DefaultConfigToml, mod)
            && !FloatingDamage::ShouldApplyModDefault(
                turnedOn, RuffnecKk::FloatingDamage::DefaultConfigToml, mod),
            "pd2rX must keep a player's choice");
        FloatingDamage::Config reenabled{};
        ok &= Expect(FloatingDamage::ParseConfigToml(turnedOn, reenabled, error)
            && reenabled.showDpsCounter,
            "a player can turn the DPS counter back on");
        auto edited = shipped;
        edited.replace(edited.find("font_index = 13"),
            std::strlen("font_index = 13"), "font_index = 12");
        ok &= Expect(!FloatingDamage::ShouldApplyModDefault(
                edited, RuffnecKk::FloatingDamage::DefaultConfigToml, mod),
            "pd2rX must keep an edited TOML");
    }
    for (const char* mod : {"", "Reimagined", "pd2", "pd2rX2", "BKVince"}) {
        ok &= Expect(FloatingDamage::DefaultShowDpsCounterForMod(mod),
            "other mods must keep the DPS counter on");
        ok &= Expect(FloatingDamage::DefaultConfigTomlForMod(
                RuffnecKk::FloatingDamage::DefaultConfigToml, mod) == shipped,
            "other mods must get the shipped TOML byte-exact");
        ok &= Expect(!FloatingDamage::ShouldApplyModDefault(
                shipped, RuffnecKk::FloatingDamage::DefaultConfigToml, mod),
            "other mods must never rewrite the configuration");
    }

    auto legacyShipped = shipped;
    const auto appearanceTable = legacyShipped.find("[appearance]");
    ok &= Expect(appearanceTable != std::string::npos,
        "appearance table missing for legacy migration test");
    if (appearanceTable != std::string::npos) {
        legacyShipped.insert(
            appearanceTable,
            "[hotkey]\n"
            "toggle_hotkey_enabled = false\n"
            "toggle_hotkey = \"MOUSE4\"\n\n");
        FloatingDamage::Config legacy{};
        std::string legacyError;
        ok &= Expect(FloatingDamage::ParseConfigToml(
            legacyShipped, legacy, legacyError), legacyError.c_str());
        ok &= Expect(legacy.enabled == config.enabled
            && legacy.maxNumbersOnScreen == config.maxNumbersOnScreen
            && legacy.fontIndex == config.fontIndex
            && Same(legacy.textSize, config.textSize),
            "legacy hotkey values changed the effective configuration");
    }

    auto kodiaConfig = shipped;
    const auto defaultFont = kodiaConfig.find("font_index = 13");
    ok &= Expect(defaultFont != std::string::npos, "default font setting missing");
    if (defaultFont != std::string::npos) {
        kodiaConfig.replace(defaultFont, std::string("font_index = 13").size(),
            "font_index = 12");
        FloatingDamage::Config kodia{};
        std::string kodiaError;
        ok &= Expect(FloatingDamage::ParseConfigToml(
            kodiaConfig, kodia, kodiaError), kodiaError.c_str());
        ok &= Expect(kodia.fontIndex == 12, "Kodia font_index rejected");
    }
    ok &= Expect(Same(config.textSize, 38.0f), "text_size mismatch");
    ok &= Expect(Same(config.criticalHitSize, 48.0f), "critical size mismatch");
    ok &= Expect(config.textOutlineWidth == 1, "outline mismatch");
    ok &= Expect(Same(config.shadowLeftRightOffset, 0.0f)
        && Same(config.shadowUpDownOffset, 0.0f), "shadow offsets mismatch");
    ok &= Expect(Same(config.displayTimeSeconds, 0.85f)
        && Same(config.criticalDisplayTimeSeconds, 0.95f)
        && Same(config.fadeOutStart, 0.75f), "display timing mismatch");
    ok &= Expect(Same(config.spawnSize, 0.01f)
        && Same(config.popBounceSize, 1.75f)
        && Same(config.popInTimeSeconds, 0.08f)
        && Same(config.settleTimeSeconds, 0.12f), "pop animation mismatch");
    ok &= Expect(Same(config.upwardDriftSpeed, 45.0f)
        && Same(config.sidewaysSpread, 0.0f)
        && Same(config.spawnHeightOffset, 0.0f), "drift mismatch");
    ok &= Expect(config.enableHitCombining
        && config.maxCombinedHitSize == 999999
        && config.combineWindowMs == 500, "combining mismatch");
    ok &= Expect(Same(config.extendDisplayOnHitSeconds, 0.52f)
        && Same(config.hitPulseSize, 1.24f)
        && Same(config.hitPulseTimeSeconds, 0.13f), "pulse mismatch");
    ok &= Expect(!config.showTickPopups
        && Same(config.tickPopupTimeSeconds, 0.70f)
        && Same(config.tickPopupSize, 0.60f)
        && Same(config.tickPopupTravel, 64.0f)
        && Same(config.tickPopupHeightOffset, -28.0f), "tick mismatch");
    ok &= Expect(config.spreadNumbersHorizontally
        && config.numberOfColumns == 7
        && Same(config.columnSpacing, 40.0f)
        && Same(config.stackHeightStep, 24.0f)
        && Same(config.columnReuseTimeSeconds, 0.60f)
        && Same(config.maxStackHeight, 96.0f), "layout mismatch");
    ok &= Expect(config.showDpsCounter
        && Same(config.horizontalPositionPercent, 2.0f)
        && Same(config.verticalPositionPercent, 98.0f)
        && Same(config.dpsSampleTimeSeconds, 5.0f), "DPS mismatch");
    ok &= Expect(config.previewNumberCount == 8
        && Same(config.previewSpread, 32.0f), "preview mismatch");
    ok &= Expect(SameColor(config.normalColor, FloatingDamage::Color{0.92f, 0.92f, 0.88f, 1.0f})
        && SameColor(config.criticalColor, FloatingDamage::Color{1.0f, 0.84f, 0.27f, 1.0f})
        && SameColor(config.physicalColor, FloatingDamage::Color{0.92f, 0.92f, 0.88f, 1.0f})
        && SameColor(config.fireColor, FloatingDamage::Color{1.0f, 0.45f, 0.12f, 1.0f})
        && SameColor(config.lightningColor, FloatingDamage::Color{1.0f, 0.95f, 0.35f, 1.0f})
        && SameColor(config.coldColor, FloatingDamage::Color{0.45f, 0.78f, 1.0f, 1.0f})
        && SameColor(config.poisonColor, FloatingDamage::Color{0.35f, 0.90f, 0.30f, 1.0f})
        && SameColor(config.magicColor, FloatingDamage::Color{0.72f, 0.45f, 1.0f, 1.0f})
        && SameColor(config.bleedColor, FloatingDamage::Color{0.92f, 0.22f, 0.10f, 1.0f})
        && SameColor(config.outlineColor, FloatingDamage::Color{0.16f, 0.11f, 0.03f, 1.0f})
        && SameColor(config.shadowColor, FloatingDamage::Color{0.16f, 0.11f, 0.02f, 1.0f}),
        "color mismatch");

    ok &= Expect(RejectWithoutMutation("[unknown]\nx = 1\n"), "unknown table accepted");
    ok &= Expect(RejectWithoutMutation("[general]\nwat = true\n"), "unknown key accepted");
    ok &= Expect(RejectWithoutMutation("[general]\nenabled = true\nenabled = false\n"), "duplicate key accepted");
    ok &= Expect(RejectWithoutMutation("[general]\nenabled = true\n[general]\nfont_index = 0\n"), "duplicate table accepted");
    ok &= Expect(RejectWithoutMutation("[diagnostics]\nenabled = false\nenabled = true\n"), "duplicate diagnostics accepted");
    ok &= Expect(RejectWithoutMutation("[diagnostics]\nverbose = true\n"), "unknown diagnostics key accepted");
    ok &= Expect(RejectWithoutMutation("[general]\ntoggle_hotkey = \"D\"\n"), "wrong-table key accepted");
    ok &= Expect(RejectWithoutMutation("[general]\nmax_numbers_on_screen = nope\n"), "bad integer accepted");
    ok &= Expect(RejectWithoutMutation("[animation]\nspawn_size = nan\n"), "non-finite number accepted");
    ok &= Expect(RejectWithoutMutation("[general]\nfont_index = 14\n"), "out-of-range font accepted");
    ok &= Expect(RejectWithoutMutation("[colors]\nnormal = [1.1, 0, 0, 1]\n"), "out-of-range color accepted");
    ok &= Expect(AcceptLegacyHotkeyWithoutApplying(
        "[hotkey]\n"
        "toggle_hotkey_enabled = false\n"
        "toggle_hotkey = \"MOUSE4\"\n"),
        "legacy hotkey settings were rejected or applied");
    ok &= Expect(RejectWithoutMutation(
        "[hotkey]\nunknown_hotkey = \"SHIFT+Z\"\n"),
        "unknown legacy hotkey key accepted");
    ok &= Expect(RejectWithoutMutation("enabled = true\n"), "setting before table accepted");
    ok &= Expect(RejectWithoutMutation("[general\nenabled = true\n"), "malformed table accepted");

    // A save while the game runs. The loader also reports the plugin's own.
    using FloatingDamage::ConfigText;
    std::optional<std::string> last;
    FloatingDamage::Config inUse{};
    const auto read = [&](std::string_view text) {
        return FloatingDamage::ReadConfigText(text, last, inUse, error);
    };
    ok &= Expect(read(shipped) == ConfigText::Applied
        && read(shipped) == ConfigText::Unchanged,
        "the same text was applied twice");
    constexpr std::string_view Edited = "[appearance]\ntext_size = 60.0\n";
    ok &= Expect(read(Edited) == ConfigText::Applied
        && Same(inUse.textSize, 60.0f), "a saved edit was not applied");
    constexpr std::string_view Broken = "[appearance]\ntext_size = big\n";
    error.clear();
    ok &= Expect(read(Broken) == ConfigText::Invalid
        && !error.empty() && Same(inUse.textSize, 60.0f),
        "an invalid edit changed the settings in use");
    ok &= Expect(read(Broken) == ConfigText::Unchanged,
        "an invalid edit was reported twice");
    ok &= Expect(read(Edited) == ConfigText::Applied,
        "the corrected text was not applied");
    ok &= Expect(read("") == ConfigText::Applied
        && Same(inUse.textSize, 38.0f), "empty text did not give the defaults");

    return ok ? 0 : 1;
}
