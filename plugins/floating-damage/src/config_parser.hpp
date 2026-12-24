#pragma once

#include "floating_damage.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace FloatingDamage {

// Parses into a temporary Config and assigns output only after the entire file
// has passed syntax, type, range, table, key, and duplicate validation.
bool ParseConfigToml(
    std::string_view text,
    Config& output,
    std::string& error);

// What the text of the config file means for the settings in use.
enum class ConfigText { Unchanged, Invalid, Applied };

// The loader reports each save, also the plugin's own. The same text as last
// time changes nothing, so no save is read twice. Invalid text keeps inUse.
ConfigText ReadConfigText(
    std::string_view text,
    std::optional<std::string>& lastText,
    Config& inUse,
    std::string& error);

// pd2rX ships Synpoox's DPS Counter as a companion, so on pd2rX only the
// plugin's own DPS counter defaults off. Every other mod keeps it on. The
// comparison ignores ASCII case; an empty or unknown mod keeps the default.
bool DefaultShowDpsCounterForMod(std::string_view activeMod) noexcept;

// Returns the shipped default TOML with show_dps_counter set to the active
// mod's default. Only that one value differs between mods.
std::string DefaultConfigTomlForMod(
    std::string_view defaultToml,
    std::string_view activeMod);

// D2RLoader writes the embedded shipped TOML before the plugin starts, so a
// fresh configuration is byte-identical to the shipped default. On a mod
// whose default differs, such a never-edited file is replaced with the mod
// default; any file the player changed is kept.
bool ShouldApplyModDefault(
    std::string_view currentToml,
    std::string_view defaultToml,
    std::string_view activeMod) noexcept;

} // namespace FloatingDamage
