#include "native_ui_state.hpp"

#include <atomic>
#include <cstdint>

namespace RuffnecKk::MapSense {
namespace {

const D2RL::PluginContext* Context{};
const D2RL::PanelService* Panels{};
std::atomic_bool Active{};
std::atomic_uint64_t ReadFailures{};

} // namespace

auto InitializeNativeUiState(
        const D2RL::PluginContext* context) noexcept -> bool {
    ShutdownNativeUiState();
    if (!D2RL::HasContext(context)) return false;
    const D2RL::PanelService* service{};
    if (context->QueryService(&service) != D2RL::ServiceQueryResult::Success
        || !D2RL::HasPanelServiceField(
            service, D2RL::PanelServiceGetUiStateFieldEnd)
        || service->getUiState == nullptr) {
        return false;
    }
    Context = context;
    Panels = service;
    Active.store(true, std::memory_order_release);
    return true;
}

// Panels and Context stay set: the drawing callbacks are gone before this
// runs, and Active alone decides whether a read happens.
void ShutdownNativeUiState() noexcept {
    Active.store(false, std::memory_order_release);
    ReadFailures.store(0U, std::memory_order_relaxed);
}

auto AcquireNativeUiStateStatus(
        NativeUiStateStatus& status) noexcept -> bool {
    status = {};
    if (!Active.load(std::memory_order_acquire)) return false;

    D2RL::Panels::UiState state{};
    state.structSize = D2RL::Panels::UiStateSize;
    const auto result = Panels->getUiState(Context, &state);
    if (result != D2RL::Panels::Result::Success) {
        const auto failures =
            ReadFailures.fetch_add(1U, std::memory_order_relaxed) + 1U;
        status.readFailures = failures;
        if (failures == 1U) {
            D2RL::LogWarnF(Context,
                "MapSense: PanelService.getUiState failed (result=%u); map pixels stay hidden while it fails.",
                static_cast<unsigned>(result));
        }
        return false;
    }
    const auto activeMask = NativeUiStateMask(
        state.mode, state.openStockPanels);
    status = {
        .active = true,
        .retainAutomapProjection =
            ShouldRetainNativeAutomapProjectionForQuest(activeMask),
        .activeMask = activeMask,
        .mapHidingPanelOpen = IsMapHidingPanelOpen(state.openStockPanels),
        .otherStockPanels = NativeUiOtherStockPanels(state.openStockPanels),
        .readFailures = ReadFailures.load(std::memory_order_relaxed),
    };
    return true;
}

} // namespace RuffnecKk::MapSense
