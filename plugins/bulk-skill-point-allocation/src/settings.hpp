// The settings: their TOML form, the checks on them, and the oldest releases' JSON file.
#pragma once

#include <toml++/toml.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <regex>
#include <stdexcept>
#include <string>
#include <string_view>

namespace RuffnecKk::BulkSkill {

enum class Button : std::uint32_t { Right = 2, Middle = 3, Mouse4 = 4, Mouse5 = 5 };  // the SDK's MouseButton codes
enum class Modifier : std::uint32_t { None = 0, Control = 1, Shift = 2, Alt = 4 };
enum class Action : std::uint8_t { Single = 0, Batch = 1, All = 2 };

struct Binding {
    Button button;
    Modifier modifier;
    bool operator==(const Binding&) const = default;
};

struct Settings {
    bool enabled = true;
    int pointsPerCtrlClick = 5;
    bool diagnostics = false;
    bool refundEnabled = true;
    Binding single{Button::Right, Modifier::None};
    Binding batch{Button::Right, Modifier::Control};
    Binding all{Button::Right, Modifier::Shift};
    int batchPoints = 5;
    bool operator==(const Settings&) const = default;
};

constexpr std::array ButtonNames{std::pair{Button::Right, std::string_view("RightClick")}, std::pair{Button::Middle, std::string_view("MiddleClick")},
    std::pair{Button::Mouse4, std::string_view("Mouse4")}, std::pair{Button::Mouse5, std::string_view("Mouse5")}};
constexpr std::array ModifierNames{std::pair{Modifier::Control, std::string_view("Ctrl+")}, std::pair{Modifier::Shift, std::string_view("Shift+")},
    std::pair{Modifier::Alt, std::string_view("Alt+")}};

inline auto ParseBinding(std::string_view text) -> Binding {
    Binding binding{Button::Right, Modifier::None};
    for (const auto& [modifier, name] : ModifierNames) {
        if (!text.starts_with(name)) continue;
        binding.modifier = modifier;
        text.remove_prefix(name.size());
        break;
    }
    for (const auto& [button, name] : ButtonNames) {
        if (text != name) continue;
        binding.button = button;
        return binding;
    }
    throw std::invalid_argument("a refund control is RightClick, MiddleClick, Mouse4 or Mouse5, with Ctrl+, Shift+ or Alt+ before it or nothing");
}

inline auto BindingText(Binding binding) -> std::string {
    std::string text;
    for (const auto& [modifier, name] : ModifierNames) if (modifier == binding.modifier) text = name;
    for (const auto& [button, name] : ButtonNames) if (button == binding.button) text += name;
    return text;
}

// `modifiers` has one bit for each held kind, so Ctrl + Shift matches no control.
inline auto Match(const Settings& settings, std::uint32_t button, std::uint32_t modifiers) noexcept -> std::optional<Action> {
    const Binding pressed{static_cast<Button>(button), static_cast<Modifier>(modifiers)};
    if (pressed == settings.single) return Action::Single;
    if (pressed == settings.batch) return Action::Batch;
    if (pressed == settings.all) return Action::All;
    return std::nullopt;
}

inline auto Parse(std::string_view text) -> Settings {
    const auto document = toml::parse(text);
    Settings settings;
    const auto flag = [](const toml::node& node, std::string_view key) {
        if (!node.is_boolean()) throw std::invalid_argument(std::string(key) + " must be true or false");
        return *node.value<bool>();
    };
    const auto points = [](const toml::node& node, std::string_view key) {
        const auto value = node.is_integer() ? *node.value<std::int64_t>() : 0;
        if (value < 1 || value > 1000) throw std::invalid_argument(std::string(key) + " must be a whole number from 1 to 1000");
        return static_cast<int>(value);
    };
    for (const auto& [key, node] : document) {
        const auto name = key.str();
        if (name == "enabled") settings.enabled = flag(node, name);
        else if (name == "skillPointsPerCtrlClick") settings.pointsPerCtrlClick = points(node, name);
        else if (name == "diagnostics") settings.diagnostics = flag(node, name);
        // 1.x: the Shift confirmation box that 2.0.0 removed. d2rl: the loader's own table.
        else if (name == "confirmShiftAllocation" || name == "d2rl") continue;
        else if (name == "refund") {
            if (!node.is_table()) throw std::invalid_argument("refund must be a table");
            for (const auto& [part, value] : *node.as_table()) {
                const auto field = part.str();
                if (field == "enabled") settings.refundEnabled = flag(value, "refund.enabled");
                else if (field == "batch_points") settings.batchPoints = points(value, "refund.batch_points");
                else if (field == "single_removal" || field == "batch_removal" || field == "all_removal") {
                    if (!value.is_string()) throw std::invalid_argument("refund." + std::string(field) + " must be text");
                    const auto binding = ParseBinding(*value.value<std::string>());
                    (field == "single_removal" ? settings.single : field == "batch_removal" ? settings.batch : settings.all) = binding;
                } else throw std::invalid_argument("unknown setting refund." + std::string(field));
            }
        } else throw std::invalid_argument("unknown setting " + std::string(name));
    }
    if (settings.single == settings.batch || settings.single == settings.all || settings.batch == settings.all) {
        throw std::invalid_argument("the three refund controls must differ");
    }
    return settings;
}

// The text without // and /* */ comments; those inside a string stay.
inline auto WithoutComments(std::string_view text) -> std::string {
    std::string result;
    for (std::size_t at = 0; at < text.size();) {
        if (text[at] == '"') {
            const auto start = at++;
            while (at < text.size() && text[at] != '"') at += text[at] == '\\' ? 2 : 1;
            at = std::min(at + 1, text.size());
            result += text.substr(start, at - start);
        } else if (text.substr(at, 2) == "//") {
            at = std::min(text.find('\n', at), text.size());
        } else if (text.substr(at, 2) == "/*") {
            const auto end = text.find("*/", at + 2);
            at = end == text.npos ? text.size() : end + 2;
        } else {
            result += text[at++];
        }
    }
    return result;
}

// The oldest releases kept three flat settings in a JSON file. Anything else in it is left behind.
inline auto ParseOldJson(std::string_view text) -> Settings {
    const auto json = WithoutComments(text);
    std::string document;
    for (const char* key : {"enabled", "skillPointsPerCtrlClick", "diagnostics"}) {
        std::smatch match;
        const std::regex pattern("\"" + std::string(key) + R"re("\s*:\s*([^,}\s]*))re");
        if (std::regex_search(json, match, pattern)) document += std::string(key) + " = " + match[1].str() + "\n";
    }
    return Parse(document);  // a bad value is refused, as in the TOML file
}

}  // namespace RuffnecKk::BulkSkill
