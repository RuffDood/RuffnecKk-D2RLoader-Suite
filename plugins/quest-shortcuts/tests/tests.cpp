#include "rules.h"
#include "settings.h"
#include "strings.h"

#include <cstdio>
#include <string_view>

namespace {
int g_failed = 0;
void Check(bool ok, const char* what) {
	if (!ok) {
		++g_failed;
		std::printf("FAILED: %s\n", what);
	}
}
auto Rejects(const char* text) -> bool {
	try {
		(void)qs::ParseSettings(text);
		return false;
	} catch (const std::exception&) {
		return true;
	}
}
}  // namespace

int main() {
	using namespace qs;
	namespace gb = goldenbird;
	namespace hf = hellforge;
	Check(gb::IsHandIn(gb::Alkor, gb::HandInMessage) && !gb::IsHandIn(gb::Meshif, gb::HandInMessage) && !gb::IsHandIn(gb::Alkor, gb::ClaimMessage), "hand-in is Alkor's line only");
	Check(gb::PaysNow(true, false, true), "a fresh hand-in pays");
	Check(!gb::PaysNow(false, false, true), "an older pending reward keeps its own line");
	Check(!gb::PaysNow(true, false, false) && !gb::PaysNow(true, true, true), "a refused or paid hand-in does not pay");
	Check(gb::SwapsAt(gb::Alkor, false, false) && !gb::SwapsAt(gb::Meshif, false, false) && !gb::SwapsAt(gb::Alkor, true, false) && !gb::SwapsAt(gb::Alkor, false, true), "the swap runs at Alkor on an open quest");
	Check(meshif::SkipsJerhyn(false, true) && !meshif::SkipsJerhyn(true, true) && !meshif::SkipsJerhyn(false, false), "Jerhyn is skipped only at his step");
	Check(anya::OnTouch(true, true, false, false) == anya::Touch::Stock, "a potion is used up as usual");
	Check(anya::OnTouch(false, false, false, false) == anya::Touch::Stock, "an unread record leaves the game's rule");
	Check(anya::OnTouch(false, true, false, false) == anya::Touch::Thaw, "no potion thaws");
	Check(anya::OnTouch(false, true, true, false) == anya::Touch::Nothing && anya::OnTouch(false, true, false, true) == anya::Touch::Nothing, "a done quest stays quiet");
	Check(hf::BreaksOnClick(true, false, false, true, hf::ModeEmpty), "the forge breaks after Hephasto");
	Check(!hf::BreaksOnClick(true, false, false, false, hf::ModeEmpty), "not while he lives");
	Check(!hf::BreaksOnClick(false, false, false, true, hf::ModeEmpty) && !hf::BreaksOnClick(true, true, false, true, hf::ModeEmpty) && !hf::BreaksOnClick(true, false, true, true, hf::ModeEmpty), "not on a closed or done quest");
	Check(!hf::BreaksOnClick(true, false, false, true, hf::ModeStone) && !hf::BreaksOnClick(true, false, false, true, hf::ModeBroken), "not on a laid stone or a broken forge");
	Check(hf::RefusesStone(false, hf::ModeEmpty) && !hf::RefusesStone(true, hf::ModeEmpty) && !hf::RefusesStone(false, hf::ModeStone), "no early soulstone");

	const Settings defaults = ParseSettings(DefaultConfig);
	Check(defaults.goldenBird && defaults.meshif && defaults.hellforge && defaults.anya, "the default file turns all on");
	const Settings one = ParseSettings("[d2rl]\nx = 1\n[shortcuts]\nanya = false\n");
	Check(one.goldenBird && one.meshif && one.hellforge && !one.anya, "one switch turns one off");
	Check(Rejects("[shortcuts]\nanya = 1\n") && Rejects("[shortcuts]\nany = true\n") && Rejects("[other]\n") && Rejects("anya"), "bad settings are refused");

	for (std::string_view text : {std::string_view(GoldenBirdText), std::string_view(HellforgeText), std::string_view(AnyaText)}) {
		Check(text.find("\"Key\": \"d2r:") != text.npos && text.find("\"enUS\"") != text.npos, "the text has game keys and English");
	}
	if (g_failed == 0) {
		std::printf("all checks passed\n");
	}
	return g_failed;
}
