#pragma once

#include <D2RLPlugin/widgets.h>

namespace MapSeedSelector {

using ScreenRect = D2RL::Widgets::ScreenRect;
using ExtendedWidgetService = D2RL::WidgetService;
using D2RL::HasWidgetServiceField;

inline constexpr auto WidgetServiceRequiredSize = D2RL::WidgetServiceRequiredSize;
inline constexpr auto WidgetServiceSetDropdownSelectionFieldEnd = static_cast<std::uint32_t>(
    offsetof(ExtendedWidgetService, setDropdownSelection) + sizeof(ExtendedWidgetService::setDropdownSelection));
inline constexpr auto WidgetServiceGetWidgetScreenRectFieldEnd = static_cast<std::uint32_t>(
    offsetof(ExtendedWidgetService, getWidgetScreenRect) + sizeof(ExtendedWidgetService::getWidgetScreenRect));

} // namespace MapSeedSelector
