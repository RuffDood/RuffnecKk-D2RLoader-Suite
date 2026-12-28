#include "rules.hpp"

#include <D2RLPlugin/console.h>

#include <exception>
#include <string>
#include <string_view>

namespace {

constexpr D2RL::PluginInfo Info {
	.infoSize = sizeof(D2RL::PluginInfo),
	.abiVersion = D2RL_PLUGIN_ABI_VERSION,
	.id = "ruffneckk-expanded-critical-strike",
	.name = "Expanded Critical Strike",
	.version = "0.3.0",
	.author = "RuffnecKk",
	.description = "Lets Impale, Sacrifice and Smite deal critical hits.",
	.flags = D2RL::PluginFlags::Server,
};

ecs::Rules g_rules;

// D2RLoader creates the file from the embedded defaults. Throws when it cannot be read or is invalid.
auto ReadSettings(const D2RL::PluginContext& context) -> ecs::Settings {
	uint32_t size = 0;
	(void)context.ReadConfig(nullptr, 0, &size);
	std::string text(size, '\0');
	if (size == 0 || !context.ReadConfig(text.data(), size, nullptr)) {
		throw std::runtime_error("the settings file cannot be read");
	}
	text.resize(size - 1);  // the final null
	return ecs::ParseSettings(text);
}

auto __cdecl TraceCommand(D2R::Game::Client*, const D2RL::ConsoleCommandContext* command, void*) noexcept -> D2RL::ConsoleCommandResult {
	const std::string_view args = command != nullptr && command->args != nullptr
		? std::string_view(command->args, command->argsLength) : std::string_view();
	if (args != "on" && args != "off") {
		return D2RL::ConsoleCommandResult::InvalidArguments;
	}
	g_rules.SetTrace(args == "on");
	if (command->plugin != nullptr) {
		command->plugin->WriteConsoleMessage(args == "on" ? "ecs-trace: on" : "ecs-trace: off");
	}
	return D2RL::ConsoleCommandResult::Handled;
}

}  // namespace

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* { return &Info; }

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(const D2RL::PluginContext* context) noexcept -> bool {
	if (!D2RL::HasContext(context)) {
		return false;
	}
	try {
		const ecs::Settings settings = ReadSettings(*context);
		const D2RL::CombatService* combat = nullptr;
		const D2RL::StatService* stats = nullptr;
		const D2RL::UnitService* units = nullptr;
		ecs::MasteryServices mastery;
		(void)context->QueryService(&combat);
		(void)context->QueryService(&stats);
		(void)context->QueryService(&units);
		(void)context->QueryService(&mastery.inventory);
		(void)context->QueryService(&mastery.items);
		(void)context->QueryService(&mastery.tables);
		mastery.stats = stats;
		if (const char* why = g_rules.Install(context, settings, combat, stats, units, mastery)) {
			context->LogError(("Expanded Critical Strike is off: " + std::string(why) + ".").c_str());
			return false;
		}
		D2RL::ConsoleCommandRegistration trace = D2RL::MakeConsoleCommand("ecs-trace", TraceCommand, "Logs each Impale, Sacrifice and Smite roll.");
		trace.usage = "ecs-trace on|off";
		if (!context->RegisterConsoleCommand(trace)) {
			context->LogWarn("Expanded Critical Strike: the ecs-trace command is not available.");
		}
		const auto word = [](bool on) { return on ? "on" : "off"; };
		const char* build = D2RL::GetBuildName(context);
		context->LogInfo((std::string("Expanded Critical Strike ") + Info.version + ": Impale " + word(settings.impale) + ", Sacrifice " +
		                  word(settings.sacrifice) + ", Smite " + word(settings.smite) + ", critical raises Sacrifice's life cost " +
		                  word(settings.criticalAffectsSelfDamage) + " (D2R build " + (build != nullptr ? build : "unknown") + ").").c_str());
		return true;
	} catch (const std::exception& error) {
		context->LogError((std::string("Expanded Critical Strike is off: ") + error.what()).c_str());
		return false;
	}
}

// D2RLoader removes a plugin's listeners and commands when it unloads the plugin.
D2RL_PLUGIN_EXPORT auto D2RLoaderUnloadPlugin() noexcept -> void {}
