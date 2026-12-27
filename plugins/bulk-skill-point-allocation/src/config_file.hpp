// Where the settings file is, and reading and writing it. The places and their order are those of 1.x, so each mod can
// have its own BulkSkillPointAllocation.toml: the active mod's folder, the plugin's own, then the global one.
#pragma once

#include <D2RLPlugin/api.h>

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace RuffnecKk::BulkSkill::ConfigFile {

namespace fs = std::filesystem;

struct Folders {
    fs::path own;               // where a new file goes
    std::vector<fs::path> all;  // in reading order, without repeats
};

inline auto Text(const wchar_t* path) -> fs::path { return path == nullptr ? fs::path{} : fs::path(path); }

inline auto Find(const D2RL::PluginContext& context) -> Folders {
    Folders folders;
    const auto add = [&folders](const fs::path& folder) {
        const auto path = folder.lexically_normal();
        const auto same = [&path](const fs::path& other) { return CompareStringOrdinal(path.c_str(), -1, other.c_str(), -1, TRUE) == CSTR_EQUAL; };
        if (!path.empty() && std::ranges::none_of(folders.all, same)) folders.all.push_back(path);
    };
    fs::path game;
    const auto mod = Text(context.modSupportDirectory);  // <game>/mods/<mod>/d2rloader
    if (context.activeMod != nullptr && context.activeMod[0] != '\0' && !mod.empty()) {
        add(mod / L"config");
        game = mod.parent_path().parent_path().parent_path();
    }
    folders.own = Text(context.pluginConfigPath).parent_path();
    if (folders.own.empty()) throw std::runtime_error("the loader gave no settings path");
    add(folders.own);
    const auto scope = Text(context.scopeRootDirectory);
    if (game.empty() && !scope.empty()) game = context.loadScope == D2RL::LoadScope::Global ? scope : scope.parent_path().parent_path();
    if (!game.empty()) add(game / L"d2rloader" / L"config");
    return folders;
}

// The first folder that has the file, or an empty path.
inline auto First(const Folders& folders, const wchar_t* name) -> fs::path {
    for (const auto& folder : folders.all) if (fs::exists(folder / name)) return folder / name;
    return {};
}

inline auto Read(const fs::path& path) -> std::string {
    constexpr std::uintmax_t MaximumBytes = 65536;
    const auto size = fs::file_size(path);
    if (size > MaximumBytes) throw std::runtime_error("the file is larger than 64 KiB");
    std::ifstream file(path, std::ios::binary);
    std::string text(static_cast<std::size_t>(size), '\0');
    if (!file || !file.read(text.data(), static_cast<std::streamsize>(size))) throw std::runtime_error("the file could not be read");
    return text;
}

// Replaces the file in one step, so a failed write leaves the old one whole.
inline auto Write(const fs::path& path, std::string_view text) -> bool {
    std::error_code error;
    fs::create_directories(path.parent_path(), error);
    auto draft = path;
    draft += L".new";
    {
        std::ofstream file(draft, std::ios::binary | std::ios::trunc);
        file.write(text.data(), static_cast<std::streamsize>(text.size()));
        file.close();
        if (!file) return false;
    }
    if (MoveFileExW(draft.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    fs::remove(draft, error);
    return false;
}

}  // namespace RuffnecKk::BulkSkill::ConfigFile
