#include "game.h"
#include "settings.h"

#include <exception>
#include <stdexcept>
#include <string>

namespace {

// Every hooked address is found by a byte pattern with exactly one match. On D2R 3.2.92777 they are:
//   0x5EFEC0 Golden Bird scroll callback (wrap)     0x5EF790 Golden Bird line chooser (wrap)
//   0x5E5210 Hellforge operate (wrap)               0x5E5344 Hellforge item question (call)
//   0x5E5478 Hellforge weapon question (call)       0x5E849E Cain's soulstone (call)
//   0x547D8B Anya's potion question (call)
constexpr D2RL::PluginInfo PluginInfo {
	.infoSize = sizeof(D2RL::PluginInfo),
	.abiVersion = D2RL_PLUGIN_ABI_VERSION,
	.id = "ruffneckk-quest-shortcuts",
	.name = "Quest Shortcuts",
	.version = "1.0.0",
	.author = "RuffnecKk",
	.description = "Removes needless back-and-forth from four campaign quests.",
	.flags = D2RL::PluginFlags::Server | D2RL::PluginFlags::NativeHooks,
};

// Throws when the file exists but cannot be read or is invalid.
auto ReadSettings(const D2RL::PluginContext& context) -> qs::Settings {
	if (!context.EnsureConfig(qs::DefaultConfig)) {
		context.LogWarn("The settings file could not be created; every shortcut is on.");
		return {};
	}
	uint32_t size = 0;
	(void)context.ReadConfig(nullptr, 0, &size);
	std::string text(size, '\0');
	if (size == 0 || !context.ReadConfig(text.data(), size, nullptr)) {
		throw std::runtime_error("the settings file cannot be read");
	}
	text.resize(size - 1);  // the final null
	return qs::ParseSettings(text);
}

// pd2rX has these four shortcuts in its own core-rules plugin. PD2R ships a core-rules plugin without them, so only the name tells.
auto IsPd2rx(const D2RL::PluginContext& context) noexcept -> bool {
	return context.activeMod != nullptr && _stricmp(context.activeMod, "pd2rX") == 0;
}

// `blocked`: null, or why the shortcut cannot be installed.
auto Install(bool wanted, const char* name, const char* blocked, auto install) noexcept -> bool {
	if (!wanted) {
		qs::Info("%s: off (settings)", name);
		return false;
	}
	const char* why = blocked != nullptr ? blocked : install();
	if (why == nullptr) {
		qs::Info("%s: on", name);
	} else {
		qs::Warn("%s: off, %s", name, why);
	}
	return why == nullptr;
}

}  // namespace

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* { return &PluginInfo; }

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(const D2RL::PluginContext* context) noexcept -> bool {
	if (!D2RL::HasContext(context)) {
		return false;
	}
	try {
		if (IsPd2rx(*context)) {
			context->LogInfo("pd2rX already has these shortcuts; Quest Shortcuts does nothing here.");
			return true;
		}
		const qs::Settings settings = ReadSettings(*context);
		qs::Game& game = qs::g_game;
		game.context = context;
		(void)context->QueryService(&game.units);
		(void)context->QueryService(&game.world);
		(void)context->QueryService(&game.mutations);
		(void)context->QueryService(&game.lifecycle);
		(void)context->QueryService(&game.threads);
		(void)context->QueryService(&game.resources);
		(void)context->QueryService(&game.tables);
		(void)context->QueryService(&game.text);
		(void)context->QueryService(&game.sounds);
		if (!D2RL::HasUnitServiceField(game.units, D2RL::UnitServiceForEachPlayerFieldEnd) ||
		    !D2RL::HasWorldServiceField(game.world, D2RL::WorldServiceSetQuestFlagFieldEnd) ||
		    !D2RL::HasMutationServiceField(game.mutations, D2RL::MutationServiceRevertTransactionFieldEnd)) {
			context->LogError("Quest Shortcuts is off: it needs D2RLoader 1.4.2 or newer.");
			return false;
		}
		const char* build = D2RL::GetBuildName(context);
		qs::Info("Quest Shortcuts %s, D2R build %s: validating native fingerprints", PluginInfo.version, build != nullptr ? build : "unknown");
		const char* noRecords = qs::FindQuestRecords() ? nullptr : "the game's quest records were not found, this game version is not supported";
		const bool bird = Install(settings.goldenBird, "golden-bird", noRecords, qs::InstallGoldenBird);
		(void)Install(settings.meshif, "meshif", nullptr, qs::InstallMeshif);
		const bool forge = Install(settings.hellforge, "hellforge", noRecords, qs::InstallHellforge);
		const bool anya = Install(settings.anya, "anya", noRecords, qs::InstallAnya);
		qs::InstallText(bird, forge, anya);
		return true;
	} catch (const std::exception& error) {
		context->LogError((std::string("Quest Shortcuts is off: ") + error.what()).c_str());
		return false;
	}
}

// D2RLoader removes a plugin's hooks, listeners and text when it unloads the plugin.
D2RL_PLUGIN_EXPORT auto D2RLoaderUnloadPlugin() noexcept -> void {}
