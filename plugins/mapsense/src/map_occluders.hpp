#pragma once

#include <imgui.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

// MapSense draws its map symbols over the finished game picture, so nothing the game puts above
// the automap hides them. The ground labels and tooltips on screen are recorded here, and the map
// drawing is cut out of their rectangles.
namespace RuffnecKk::MapSense::MapOccluders {

struct Rectangle final {
    float left{};
    float top{};
    float right{};
    float bottom{};
};

// The game lays out every label and tooltip again each frame; one not renewed is gone.
inline constexpr std::uint64_t LifetimeMilliseconds = 100U;
inline constexpr std::size_t MaximumEntries = 96U;
// Tooltip keys; an item id never has this bit.
inline constexpr std::uint64_t TooltipKey = UINT64_C(1) << 32U;

class Registry final {
public:
    // A label or tooltip that moves replaces its own rectangle and leaves no trail.
    void Publish(std::uint64_t key, const Rectangle& rectangle, std::uint64_t now) noexcept {
        if (!(rectangle.right > rectangle.left) || !(rectangle.bottom > rectangle.top)) return;
        const std::lock_guard lock(mutex_);
        Entry* slot = nullptr;
        for (auto& entry : entries_) {
            if (entry.tick != 0U && entry.key == key) {
                slot = &entry;
                break;
            }
            if (slot == nullptr && !Fresh(entry, now)) slot = &entry;
        }
        if (slot != nullptr) *slot = {key, rectangle, now};
    }

    void Collect(std::vector<Rectangle>& output, std::uint64_t now) {
        output.clear();
        const std::lock_guard lock(mutex_);
        for (const auto& entry : entries_) {
            if (Fresh(entry, now)) output.push_back(entry.rectangle);
        }
    }

private:
    struct Entry final {
        std::uint64_t key{};
        Rectangle rectangle{};
        std::uint64_t tick{};
    };

    [[nodiscard]] static auto Fresh(const Entry& entry, std::uint64_t now) noexcept -> bool {
        return entry.tick != 0U && (now <= entry.tick || now - entry.tick <= LifetimeMilliseconds);
    }

    std::mutex mutex_;
    std::array<Entry, MaximumEntries> entries_{};
};

inline Registry Shared;
// The game's picture height, for the frames around labels and tooltips.
inline std::atomic<int> ScreenHeight{720};

[[nodiscard]] inline auto Overlap(const Rectangle& a, const Rectangle& b) noexcept -> bool {
    return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}

// The parts of `area` outside every occluder, as rectangles that do not overlap.
inline void VisibleParts(const Rectangle& area, const std::vector<Rectangle>& occluders,
                         std::vector<Rectangle>& output) {
    static thread_local std::vector<Rectangle> next;
    output.assign(1U, area);
    for (const auto& hole : occluders) {
        next.clear();
        for (const auto& part : output) {
            if (!Overlap(part, hole)) {
                next.push_back(part);
                continue;
            }
            const auto top = std::max(part.top, hole.top);
            const auto bottom = std::min(part.bottom, hole.bottom);
            if (part.top < top) next.push_back({part.left, part.top, part.right, top});
            if (bottom < part.bottom) next.push_back({part.left, bottom, part.right, part.bottom});
            if (part.left < hole.left) next.push_back({part.left, top, hole.left, bottom});
            if (hole.right < part.right) next.push_back({hole.right, top, part.right, bottom});
        }
        output.swap(next);
    }
}

// Cuts everything `list` drew from index `firstIndex` on out of the occluders. The geometry stays;
// each draw command is repeated once per visible part of its clip rectangle.
inline void CutDrawing(ImDrawList& list, int firstIndex, std::vector<Rectangle>& occluders) {
    if (firstIndex >= list.IdxBuffer.Size || occluders.empty()) return;

    // Whole pixels, so that neighbouring parts meet without a seam.
    for (auto& hole : occluders) {
        hole = {std::floor(hole.left), std::floor(hole.top),
                std::ceil(hole.right), std::ceil(hole.bottom)};
    }
    // Most labels cover no symbol; each one kept multiplies the draw commands.
    const auto touched = [&](const Rectangle& hole) {
        for (const auto& command : list.CmdBuffer) {
            const auto end = static_cast<int>(command.IdxOffset + command.ElemCount);
            for (int index = std::max(firstIndex, static_cast<int>(command.IdxOffset));
                    index + 2 < end; index += 3) {
                const auto point = [&](int offset) -> const ImVec2& {
                    return list.VtxBuffer[static_cast<int>(command.VtxOffset)
                        + static_cast<int>(list.IdxBuffer[index + offset])].pos;
                };
                const auto& a = point(0);
                const auto& b = point(1);
                const auto& c = point(2);
                if (Overlap(hole, {std::min({a.x, b.x, c.x}), std::min({a.y, b.y, c.y}),
                        std::max({a.x, b.x, c.x}), std::max({a.y, b.y, c.y})})) return true;
            }
        }
        return false;
    };
    std::erase_if(occluders, [&](const Rectangle& hole) { return !touched(hole); });
    if (occluders.empty()) return;

    static thread_local std::vector<Rectangle> parts;
    ImVector<ImDrawCmd> commands;
    for (const auto& command : list.CmdBuffer) {
        const auto begin = static_cast<int>(command.IdxOffset);
        const auto end = begin + static_cast<int>(command.ElemCount);
        if (command.UserCallback != nullptr || end <= firstIndex) {
            commands.push_back(command);
            continue;
        }
        auto cut = command;
        if (begin < firstIndex) {
            // Drawing from before the map shares this command.
            auto before = command;
            before.ElemCount = static_cast<unsigned int>(firstIndex - begin);
            commands.push_back(before);
            cut.IdxOffset = static_cast<unsigned int>(firstIndex);
            cut.ElemCount = static_cast<unsigned int>(end - firstIndex);
        }
        if (cut.ElemCount == 0U) continue;
        VisibleParts({cut.ClipRect.x, cut.ClipRect.y, cut.ClipRect.z, cut.ClipRect.w},
            occluders, parts);
        for (const auto& part : parts) {
            cut.ClipRect = {part.left, part.top, part.right, part.bottom};
            commands.push_back(cut);
        }
    }
    list.CmdBuffer.swap(commands);
    // Later drawing starts its own command.
    list.AddDrawCmd();
}

} // namespace RuffnecKk::MapSense::MapOccluders
