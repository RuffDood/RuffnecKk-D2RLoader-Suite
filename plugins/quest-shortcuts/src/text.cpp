// The quest lines that no longer fit, as D2RLoader string overrides, and the recordings that would contradict them.
// They replace the lines of a mod's own vo.json. A recording is muted only while our line is the one on screen, so another language or a
// mod with its own line keeps its voice.
#include "game.h"
#include "strings.h"

#include <string_view>

namespace qs {
namespace {

struct Recording {
	const char* sound;  // sounds.txt key
	const char* line;   // the text it speaks
	std::string_view json;
	bool on = false;
	uint32_t row = UINT32_MAX;
};
Recording g_recordings[] = {
    {"cain_act3_q4_early", "A3Q4Init1CainAct3", GoldenBirdText},
    {"cain_act3_q4_early_hd", "A3Q4Init1CainAct3", GoldenBirdText},
    {"cain_act3_q4_success", "A3Q4SuccessfulCainAct3", GoldenBirdText},
    {"cain_act3_q4_success_hd", "A3Q4SuccessfulCainAct3", GoldenBirdText},
    {"cain_act4_q3_init_no_stone", "A4Q3InitNoStoneCain", HellforgeText},
    {"cain_act4_q3_init_no_stone_hd", "A4Q3InitNoStoneCain", HellforgeText},
    {"cain_act4_q3_init_has_stone", "A4Q3InitHasStoneCain", HellforgeText},
    {"cain_act4_q3_init_has_stone_hd", "A4Q3InitHasStoneCain", HellforgeText},
    {"angel_act4_stone", "HellsAngelGossip1", HellforgeText},
    {"angel_act4_stone_hd", "HellsAngelGossip1", HellforgeText},
};

// True when every line of the text on screen is ours.
auto ShowsOurs(const Recording& recording) noexcept -> bool {
	char key[64] = "d2r:", text[4096];
	strcat_s(key, recording.line);
	if (g_game.text->getStringByKey(g_game.context, key, text, sizeof(text), nullptr) != D2RL::Localization::Result::Success) {
		return false;
	}
	const std::string_view shown(text);
	size_t from = 0;
	while (from <= shown.size()) {
		size_t to = shown.find('\n', from);
		if (to == std::string_view::npos) {
			to = shown.size();
		}
		const std::string_view line = shown.substr(from, to - from);
		if (!line.empty() && recording.json.find(line) == std::string_view::npos) {
			return false;
		}
		from = to + 1;
	}
	return true;
}

void __cdecl OnSound(const D2RL::PluginContext*, D2RL::Sounds::SoundEvent* event, void*) noexcept {
	for (const Recording& recording : g_recordings) {
		if (recording.on && recording.row == event->soundId) {
			if (ShowsOurs(recording)) {
				event->decision = D2RL::Sounds::SoundDecision::Mute;
				Info("text: %s is silent under its new line", recording.sound);
			}
			return;
		}
	}
}

void __cdecl OnTables(const D2RL::PluginContext* context, const D2RL::Lifecycle::DataTablesLoadedEvent*, void*) noexcept {
	int found = 0, wanted = 0;
	for (Recording& recording : g_recordings) {
		recording.row = UINT32_MAX;
		if (!recording.on) {
			continue;
		}
		++wanted;
		D2RL::DataTables::RowView view {.structSize = D2RL::DataTables::RowViewSize};
		const auto result = g_game.tables->findRowByName(context, D2RL::DataTables::Bank::Rotw, D2RL::DataTables::TableId::Sounds,
		                                                 recording.sound, &view);
		if (result == D2RL::DataTables::Result::Success) {
			recording.row = view.rowIndex;
			++found;
		} else {
			Warn("text: no sound row %s (%u)", recording.sound, static_cast<uint32_t>(result));
		}
	}
	Info("text: %d of %d recordings found", found, wanted);
}

auto Register(const char* path, std::string_view json) noexcept -> bool {
	const D2RL::Resources::ResourceRegistration registration {
	    .structSize = D2RL::Resources::ResourceRegistrationSize, .path = path, .bytes = json.data(), .byteCount = json.size()};
	D2RL::Resources::RegistrationHandle handle = D2RL::Resources::InvalidHandle;
	const auto result = g_game.resources->registerResource(g_game.context, &registration, &handle);
	if (result != D2RL::Resources::Result::Success) {
		Warn("text: %s was refused (%u); the game keeps its own lines", path, static_cast<uint32_t>(result));
	}
	return result == D2RL::Resources::Result::Success;
}

}  // namespace

void InstallText(bool goldenBird, bool hellforge, bool anya) noexcept {
	if (!D2RL::HasResourceServiceField(g_game.resources, D2RL::ResourceServiceRequiredSize)) {
		Warn("text: D2RLoader has no resource service; the game keeps its own lines");
		return;
	}
	constexpr const char* Folder[] = {"data/local/lng/strings/d2rloader/ruffneckk-quest-shortcuts/golden-bird.json",
	                                  "data/local/lng/strings/d2rloader/ruffneckk-quest-shortcuts/hellforge.json",
	                                  "data/local/lng/strings/d2rloader/ruffneckk-quest-shortcuts/anya.json"};
	const bool bird = goldenBird && Register(Folder[0], {GoldenBirdText, sizeof(GoldenBirdText) - 1});
	const bool forge = hellforge && Register(Folder[1], {HellforgeText, sizeof(HellforgeText) - 1});
	if (anya) {
		(void)Register(Folder[2], {AnyaText, sizeof(AnyaText) - 1});
	}
	if (!bird && !forge) {
		return;
	}
	for (Recording& recording : g_recordings) {
		recording.on = recording.json.data() == GoldenBirdText ? bird : forge;
	}
	const D2RL::Lifecycle::DataTablesLoadedListener tables {.structSize = D2RL::Lifecycle::DataTablesLoadedListenerSize, .callback = OnTables};
	const D2RL::Sounds::SoundListener sounds {.structSize = D2RL::Sounds::SoundListenerSize, .callback = OnSound};
	D2RL::Lifecycle::ListenerHandle tablesHandle = D2RL::Lifecycle::InvalidHandle;
	D2RL::Sounds::ListenerHandle soundsHandle = D2RL::Sounds::InvalidHandle;
	if (!D2RL::HasLifecycleServiceField(g_game.lifecycle, D2RL::LifecycleServiceRequiredSize) ||
	    !D2RL::HasDataTableServiceField(g_game.tables, D2RL::DataTableServiceFindRowByNameFieldEnd) ||
	    !D2RL::HasLocalizationServiceField(g_game.text, D2RL::LocalizationServiceRequiredSize) ||
	    !D2RL::HasSoundServiceField(g_game.sounds, D2RL::SoundServiceRegisterSoundListenerFieldEnd) ||
	    g_game.lifecycle->registerDataTablesLoadedListener(g_game.context, &tables, &tablesHandle) != D2RL::Lifecycle::Result::Success ||
	    g_game.sounds->registerSoundListener(g_game.context, &sounds, &soundsHandle) != D2RL::Sounds::Result::Success) {
		Warn("text: the old recordings stay audible under the new lines");
	}
}

}  // namespace qs
