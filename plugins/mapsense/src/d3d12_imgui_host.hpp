#pragma once

// The ImGui submission path is an adapted derivative
// of locbones/D2RHUD-2.4 at b9373f8508282948ceb3e2b56f892d9eba475744.
// Credit: locbones
// (https://github.com/locbones/D2RHUD-2.4).

#include <windows.h>

#include <cstdint>

struct ImFont;
namespace D2RL { struct PluginContext; }

namespace RuffnecKk::MapSense {

// An empty ImGui frame must never reach D2R's GPU queue. This keeps the host
// dormant between visible MapSense draws.
[[nodiscard]] constexpr auto ShouldSubmitD3D12DrawData(
        int commandListCount,
        int vertexCount) noexcept -> bool {
    return commandListCount > 0 && vertexCount > 0;
}

// Scale only MapSense's settings surface from the actual D3D12 back buffer.
// The shared ImGui context, automap and external clients keep their own fonts
// and metrics. A zero height is treated like a sub-1080p surface so renderer
// recovery can never manufacture an oversized menu from incomplete metadata.
[[nodiscard]] constexpr auto ComputeMapSenseMenuScale(
        std::uint64_t backBufferHeight) noexcept -> float {
    constexpr std::uint64_t ReferenceHeight = 1'080U;
    constexpr std::uint64_t MaximumScaledHeight = 2'160U;
    if (backBufferHeight <= ReferenceHeight) return 1.0F;
    if (backBufferHeight >= MaximumScaledHeight) return 2.0F;
    return static_cast<float>(backBufferHeight)
        / static_cast<float>(ReferenceHeight);
}

// Bounds of the one interactive MapSense surface drawn in the current ImGui
// frame, in pixels of the render target. The input listener keeps the mouse
// events inside them.
struct D3D12ImGuiPanelBounds {
    bool visible{};
    float left{};
    float top{};
    float right{};
    float bottom{};
};

struct D3D12ImGuiTextureView {
    std::uint64_t textureId{};
    std::uint32_t width{};
    std::uint32_t height{};

    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return textureId != 0U && width != 0U && height != 0U;
    }
};

struct PrimeMhChestImagePlacement {
    float left{};
    float top{};
    float right{};
    float bottom{};
};

// PrimeMH's regular chest occupies 58x50 pixels. Its 69x110 special-chest
// image embeds the same chest at source offset (7,60), with its exact stars
// above it. Anchor both images on the center of the chest itself rather than
// on the center of the taller special-chest canvas.
[[nodiscard]] constexpr auto ComputePrimeMhChestImagePlacement(
        float centerX,
        float centerY,
        float chestWidth,
        bool specialChest) noexcept -> PrimeMhChestImagePlacement {
    if (chestWidth <= 0.0F) return {};
    constexpr float regularWidth = 58.0F;
    const float scale = chestWidth / regularWidth;
    if (!specialChest) {
        constexpr float regularHeight = 50.0F;
        return {
            centerX - regularWidth * 0.5F * scale,
            centerY - regularHeight * 0.5F * scale,
            centerX + regularWidth * 0.5F * scale,
            centerY + regularHeight * 0.5F * scale,
        };
    }
    constexpr float specialWidth = 69.0F;
    constexpr float specialHeight = 110.0F;
    constexpr float embeddedChestCenterX = 7.0F + regularWidth * 0.5F;
    constexpr float embeddedChestCenterY = 60.0F + 50.0F * 0.5F;
    const float left = centerX - embeddedChestCenterX * scale;
    const float top = centerY - embeddedChestCenterY * scale;
    return {
        left,
        top,
        left + specialWidth * scale,
        top + specialHeight * scale,
    };
}

// The callback runs in the loader's render callback between ImGui::NewFrame() and
// ImGui::Render(). It may change *open (for example, from a close button) and
// must return the complete interactive bounds of the rendered surface.
using D3D12ImGuiDrawPanelCallback = D3D12ImGuiPanelBounds (*)(
    bool* open,
    float menuScale,
    void* userData) noexcept;
// Resolves the menu-only scale for the next panel frame. The automatic value
// is derived from the real back buffer; returning it preserves automatic mode.
using D3D12ImGuiResolveMenuScaleCallback = float (*)(
    float automaticScale,
    void* userData) noexcept;
// Draws MapSense-owned, non-interactive additions into the current ImGui
// frame. Unlike drawPanel, this callback never publishes input bounds.
using D3D12ImGuiDrawOwnedOverlayCallback = void (*)(
    void* userData) noexcept;
// Returns true when MapSense has an owned visual ready and the host must submit
// a frame even while the settings panel is closed.
using D3D12ImGuiWantsOwnedOverlayCallback = bool (*)(
    void* userData) noexcept;
// `escape` is true for an Escape that opens the game's own menu, which the
// expanded settings menu would cover.
using D3D12ImGuiOwnedOverlayDismissalCallback = void (*)(
    bool escape, void* userData) noexcept;
using D3D12ImGuiLogCallback = void (*)(const char* message) noexcept;

struct D3D12ImGuiHostCallbacks {
    D3D12ImGuiDrawPanelCallback drawPanel{};
    D3D12ImGuiResolveMenuScaleCallback resolveMenuScale{};
    D3D12ImGuiDrawOwnedOverlayCallback drawOwnedOverlay{};
    D3D12ImGuiWantsOwnedOverlayCallback wantsOwnedOverlay{};
    D3D12ImGuiOwnedOverlayDismissalCallback ownedOverlayDismissal{};
    void* userData{};
    const D2RL::PluginContext* context{};
    D3D12ImGuiLogCallback info{};
    D3D12ImGuiLogCallback warning{};
};

struct D3D12ImGuiHostStatus {
    std::uint64_t renderCallbacks{};
    std::uint64_t renderedFrames{};
    std::uint64_t framesSkipped{};
    std::uint64_t rendererInitAttempts{};
    std::uint64_t rendererInitFailures{};
    std::uint64_t backendRebuilds{};
    std::uint64_t deviceNotices{};
    std::uint64_t focusLosses{};
    // Input that the menu kept.
    std::uint64_t menuClicks{};
    std::uint64_t menuWheels{};
    std::uint64_t menuCharacters{};
    std::uint64_t menuEditKeys{};
    std::uint64_t menuShortcuts{};
    std::uint64_t textSessions{};
    // Presses that MapSense let through to the game.
    std::uint64_t gameClicks{};
    std::uint64_t gameWheels{};
    std::uint64_t gameTabs{};
    std::uint64_t gameEscapes{};
    std::uint64_t gameKeys{};
    std::uint32_t lastInitFailureStage{};
    bool listenersRegistered{};
    bool rendererInitialized{};
    bool primeMhChestTexturesReady{};
    bool menuOpen{};
    bool textSessionActive{};
    D3D12ImGuiPanelBounds panelBounds{};
    HWND gameWindow{};
};

// Configure a player-owned D2R font before host initialization. The host
// copies the path and preloads the bytes before the first render callback.
// With nullptr, or a file that does not load, the host reads the font from the
// game's archives. The localized system font stays the last fallback.
void SetD3D12ImGuiAutomapFontPath(const wchar_t* path) noexcept;
// Configures the strict MSP1 companion package before renderer startup.
// Missing or invalid data disables only the atlas underlay.
void SetD3D12ImGuiAutomapSpritePath(const wchar_t* path) noexcept;
[[nodiscard]] auto GetD3D12ImGuiAutomapFont() noexcept -> ImFont*;
// Draw callbacks only. MapSense's locale-prioritized fallback, not the ImGui
// context's default font.
[[nodiscard]] auto GetD3D12ImGuiLocalizedFont() noexcept -> ImFont*;
[[nodiscard]] auto GetD3D12ImGuiAutomapSpriteTexture() noexcept
    -> D3D12ImGuiTextureView;
[[nodiscard]] auto GetD3D12ImGuiPrimeMhChestTexture(
    bool specialChest) noexcept -> D3D12ImGuiTextureView;

// Queries GraphicsService and InputService and registers the device, render,
// input and window listeners. Call it during plugin load. Drawing runs in the
// loader's render callback on the SDK UI thread.
[[nodiscard]] auto InitializeD3D12ImGuiHost(
    D3D12ImGuiHostCallbacks callbacks) noexcept -> bool;

// Removes the listeners and releases the renderer when the GPU is proven idle.
void ShutdownD3D12ImGuiHost() noexcept;

// Why the overlay renderer is built ahead of its first frame.
enum class D3D12ImGuiWarmInitReason : std::uint8_t {
    GameJoined = 1,
    LanguageReady = 2,
    ResizeBuffers = 3,
};

// Asks the next render callback to build the overlay
// renderer now (one attempt), or, if it already exists, to bring its language
// font set up to date, so neither cost lands on the first automap or menu frame.
// Called on game events only; the same initialization code runs as on demand.
void RequestD3D12ImGuiWarmInit(D3D12ImGuiWarmInitReason reason) noexcept;

void ToggleD3D12ImGuiMenu() noexcept;
void SetD3D12ImGuiMenuOpen(bool open) noexcept;
[[nodiscard]] auto IsD3D12ImGuiMenuOpen() noexcept -> bool;
[[nodiscard]] auto GetD3D12ImGuiHostStatus() noexcept
    -> D3D12ImGuiHostStatus;
// Lock-free, for the low-level mouse hook of the seed picker. Null until the
// first overlay frame.
[[nodiscard]] auto GetD3D12ImGuiGameWindow() noexcept -> HWND;
// True while the pointer is over the open MapSense menu; any thread, no lock.
[[nodiscard]] auto IsPointerOverD3D12ImGuiMenu() noexcept -> bool;
// Either Ctrl key is held while the game window has the focus. Any thread.
[[nodiscard]] auto IsD3D12ImGuiControlHeld() noexcept -> bool;

} // namespace RuffnecKk::MapSense
