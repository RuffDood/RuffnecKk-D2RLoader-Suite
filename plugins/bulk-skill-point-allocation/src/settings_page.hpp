// The page in I Hate TOMLs: its layout and how each key reads.
#pragma once

#include "settings.hpp"

#include <RuffnecKk/live_settings.hpp>

namespace RuffnecKk::BulkSkill::Page {

inline auto Value(const Settings& settings, std::string_view key) -> std::optional<std::string> {
    const auto flag = [](bool value) { return std::string(value ? "true" : "false"); };
    if (key == "enabled") return flag(settings.enabled);
    if (key == "skillPointsPerCtrlClick") return std::to_string(settings.pointsPerCtrlClick);
    if (key == "diagnostics") return flag(settings.diagnostics);
    if (key == "refund.enabled") return flag(settings.refundEnabled);
    if (key == "refund.single_removal") return LiveSettings::Quote(BindingText(settings.single));
    if (key == "refund.batch_removal") return LiveSettings::Quote(BindingText(settings.batch));
    if (key == "refund.all_removal") return LiveSettings::Quote(BindingText(settings.all));
    if (key == "refund.batch_points") return std::to_string(settings.batchPoints);
    return std::nullopt;
}

inline constexpr char Schema[] = R"(title = "Bulk Skill Point Allocation"
[[setting]]
key = "enabled"
type = "bool"
label = "Enable at next start"
restart = true
[[setting]]
key = "skillPointsPerCtrlClick"
type = "int"
label = "Points per Ctrl + click"
min = 1
max = 1000
step = 1
[[setting]]
key = "refund.enabled"
type = "bool"
label = "Refunds"
hint = "In TCP/IP games it must be on for you and the host"
[[setting]]
key = "refund.single_removal"
type = "string"
label = "Refund one point"
hint = "RightClick, MiddleClick, Mouse4 or Mouse5, with Ctrl+, Shift+ or Alt+ before it"
[[setting]]
key = "refund.batch_removal"
type = "string"
label = "Refund a batch"
[[setting]]
key = "refund.all_removal"
type = "string"
label = "Refund all"
[[setting]]
key = "refund.batch_points"
type = "int"
label = "Points per batch refund"
min = 1
max = 1000
step = 1
[[setting]]
key = "diagnostics"
type = "bool"
label = "Diagnostics"
)";

}  // namespace RuffnecKk::BulkSkill::Page
