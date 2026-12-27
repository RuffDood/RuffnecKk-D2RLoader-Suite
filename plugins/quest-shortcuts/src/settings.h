#pragma once

#include <stdexcept>
#include <string>
#include <string_view>
#include <toml++/toml.hpp>

namespace qs {

struct Settings {
	bool goldenBird = true;
	bool meshif = true;
	bool hellforge = true;
	bool anya = true;
};

inline constexpr const char* DefaultConfig = R"(# Quest Shortcuts configuration.
# Restart the game after changing these settings.
[shortcuts]
# Act 3, The Golden Bird: Alkor takes the Jade Figurine and gives the Potion of Life in one talk.
golden_bird = true
# Act 2, The Seven Tombs: Meshif sails east without a talk with Jerhyn first.
meshif = true
# Act 4, Hell's Forge: once Hephasto is dead, one click breaks the Hellforge. No soulstone, no hammer.
hellforge = true
# Act 5, Prison of Ice: one click thaws Anya. No potion from Malah.
anya = true
)";

// Throws on invalid TOML, an unknown table or key, or a value that is not true or false.
// The [d2rl] table belongs to D2RLoader and is ignored.
inline auto ParseSettings(std::string_view text) -> Settings {
	Settings settings;
	const auto document = toml::parse(text);
	for (const auto& [table, node] : document) {
		if (table == "d2rl") {
			continue;
		}
		if (table != "shortcuts" || !node.is_table()) {
			throw std::invalid_argument("unknown entry \"" + std::string(table.str()) + "\"");
		}
		for (const auto& [key, value] : *node.as_table()) {
			bool* target = key == "golden_bird" ? &settings.goldenBird
			             : key == "meshif"      ? &settings.meshif
			             : key == "hellforge"   ? &settings.hellforge
			             : key == "anya"        ? &settings.anya
			                                    : nullptr;
			if (target == nullptr || !value.is_boolean()) {
				throw std::invalid_argument("\"shortcuts." + std::string(key.str()) + "\" is not a known true or false setting");
			}
			*target = value.as_boolean()->get();
		}
	}
	return settings;
}

}  // namespace qs
