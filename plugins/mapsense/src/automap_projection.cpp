#include "automap_projection.hpp"

#include <D2RLPlugin/api.h>

namespace RuffnecKk::MapSense {
namespace {

const D2RL::PluginContext* Context{};
const D2RL::OverlayService* Overlay{};

} // namespace

auto BindAutomapProjection(const D2RL::PluginContext* context) noexcept -> bool {
    Context = context;
    Overlay = nullptr;
    const D2RL::OverlayService* service{};
    if (context->QueryService(&service) != D2RL::ServiceQueryResult::Success
        || !D2RL::HasOverlayServiceField(
            service, D2RL::OverlayServiceWorldToAutomapFieldEnd)
        || service->getViewInfo == nullptr
        || service->getAutomapInfo == nullptr
        || service->worldToAutomap == nullptr) {
        return false;
    }
    Overlay = service;
    return true;
}

auto ReadAutomapFrame(AutomapFrame& output) noexcept -> bool {
    output = {};
    if (Overlay == nullptr) return false;
    D2RL::Overlay::ViewInfo view{};
    view.structSize = D2RL::Overlay::ViewInfoSize;
    D2RL::Overlay::AutomapInfo map{};
    map.structSize = D2RL::Overlay::AutomapInfoSize;
    if (Overlay->getViewInfo(Context, &view) != D2RL::Overlay::Result::Success) return false;
    const auto width = std::round(view.picture.right - view.picture.left);
    const auto height = std::round(view.picture.bottom - view.picture.top);
    constexpr auto MaximumSize = 1'000'000.0F;
    if (!(width > 0.0F && width < MaximumSize && height > 0.0F && height < MaximumSize)) {
        return false;
    }
    const auto nativeWidth = static_cast<std::int32_t>(width);
    const auto nativeHeight = static_cast<std::int32_t>(height);
    output.nativeWidth = nativeWidth;
    output.nativeHeight = nativeHeight;
    if (Overlay->getAutomapInfo(Context, &map) != D2RL::Overlay::Result::Success
        || map.shown == 0U) {
        return false;
    }
    std::int32_t right{};
    std::int32_t bottom{};
    AutomapFrame frame{
        .picture = view.picture,
        .nativeWidth = nativeWidth,
        .nativeHeight = nativeHeight,
    };
    if (!Detail::AutomapNativeFromPixel(map.rectangle.left, view.picture.left,
            view.picture.right, nativeWidth, frame.clipLeft)
        || !Detail::AutomapNativeFromPixel(map.rectangle.right, view.picture.left,
            view.picture.right, nativeWidth, right)
        || !Detail::AutomapNativeFromPixel(map.rectangle.top, view.picture.top,
            view.picture.bottom, nativeHeight, frame.clipTop)
        || !Detail::AutomapNativeFromPixel(map.rectangle.bottom, view.picture.top,
            view.picture.bottom, nativeHeight, bottom)) {
        return false;
    }
    frame.clipWidth = right - frame.clipLeft;
    frame.clipHeight = bottom - frame.clipTop;
    output = frame;
    return true;
}

auto ProjectClientToAutomap(
        const AutomapFrame& frame,
        std::int32_t clientX,
        std::int32_t clientY,
        std::int32_t& nativeX,
        std::int32_t& nativeY) noexcept -> bool {
    if (Overlay == nullptr) return false;
    const auto world = Detail::AutomapWorldFromClient(clientX, clientY);
    D2RL::Overlay::Point point{};
    bool visible{};
    return Overlay->worldToAutomap(Context, &world, &point, &visible)
            == D2RL::Overlay::Result::Success
        && Detail::AutomapNativeFromPixel(point.x, frame.picture.left,
            frame.picture.right, frame.nativeWidth, nativeX)
        && Detail::AutomapNativeFromPixel(point.y, frame.picture.top,
            frame.picture.bottom, frame.nativeHeight, nativeY);
}

} // namespace RuffnecKk::MapSense
