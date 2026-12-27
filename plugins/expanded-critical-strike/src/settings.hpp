#pragma once
#include <stdexcept>
#include <string>
#include <string_view>
#include <toml++/toml.hpp>

namespace ecs {

struct Settings {
	bool impale = true;
	bool sacrifice = true;
	bool smite = true;
	bool criticalAffectsSelfDamage = true;
};

// Throws on invalid TOML, an unknown table or key, or a value that is not true or false.
// The [d2rl] table belongs to D2RLoader and is ignored.
inline auto ParseSettings(std::string_view text) -> Settings {
	Settings settings;
	const auto document = toml::parse(text);
	for (const auto& [table, node] : document) {
		if (table == "d2rl") {
			continue;
		}
		if ((table != "skills" && table != "sacrifice") || !node.is_table()) {
			throw std::invalid_argument("unknown entry \"" + std::string(table.str()) + "\"");
		}
		for (const auto& [key, value] : *node.as_table()) {
			bool* target = nullptr;
			if (table == "skills") {
				target = key == "impale" ? &settings.impale
				       : key == "sacrifice" ? &settings.sacrifice
				       : key == "smite" ? &settings.smite
				                        : nullptr;
			} else if (key == "critical_affects_self_damage") {
				target = &settings.criticalAffectsSelfDamage;
			}
			if (target == nullptr || !value.is_boolean()) {
				throw std::invalid_argument("\"" + std::string(table.str()) + "." + std::string(key.str()) +
				                            "\" is not a known true or false setting");
			}
			*target = value.as_boolean()->get();
		}
	}
	return settings;
}

}  // namespace ecs
