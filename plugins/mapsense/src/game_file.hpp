#pragma once

#include <D2RLPlugin/api.h>

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace RuffnecKk::MapSense {

// Reads a whole file through the game's own lookup (its archives, or the active
// mod's copy). `path` starts with data/. Returns false with the reason in
// `error`, and leaves `bytes` empty.
[[nodiscard]] inline auto ReadGameFile(
        const D2RL::PluginContext* context,
        const char* path,
        std::uint64_t maximumBytes,
        std::vector<std::uint8_t>& bytes,
        std::string& error) -> bool {
    using D2RL::Resources::Result;
    bytes.clear();
    const D2RL::ResourceService* files{};
    if (context == nullptr
        || context->QueryService(&files) != D2RL::ServiceQueryResult::Success
        || !D2RL::HasResourceServiceField(
            files, D2RL::ResourceServiceCloseGameFileFieldEnd)
        || files->openGameFile == nullptr
        || files->getGameFileSize == nullptr
        || files->readGameFile == nullptr
        || files->closeGameFile == nullptr) {
        error = "D2RLoader's ResourceService cannot read game files";
        return false;
    }

    D2RL::Resources::GameFileHandle file{
        D2RL::Resources::InvalidGameFileHandle};
    const auto opened = files->openGameFile(context, path, &file);
    if (opened != Result::Success) {
        error = std::string("could not open game file (result=")
            + std::to_string(static_cast<unsigned>(opened)) + "): " + path;
        return false;
    }

    std::uint64_t size{};
    auto success = files->getGameFileSize(context, file, &size)
            == Result::Success
        && size != 0U && size <= maximumBytes
        && size <= (std::numeric_limits<std::uint32_t>::max)();
    if (success) {
        try {
            bytes.resize(static_cast<std::size_t>(size));
        } catch (...) {
            (void)files->closeGameFile(context, file);
            throw;
        }
        std::uint32_t read{};
        success = files->readGameFile(context, file, 0U, bytes.data(),
                static_cast<std::uint32_t>(size), &read) == Result::Success
            && read == size;
    }
    (void)files->closeGameFile(context, file);
    if (!success) {
        bytes.clear();
        error = std::string("could not read game file: ") + path;
    }
    return success;
}

} // namespace RuffnecKk::MapSense
