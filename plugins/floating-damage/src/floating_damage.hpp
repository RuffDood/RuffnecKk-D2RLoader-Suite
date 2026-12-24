#pragma once

// Original player-facing feature design: Fr4nsson/D2RDamageNumbers (MIT).
// This implementation is directly derived from locbones/D2RHUD-2.4 at
// b9373f8508282948ceb3e2b56f892d9eba475744. locbones authorized its use,
// modification, and redistribution on 2026-08-16.

#include <D2RLPlugin/overlay.h>
#include <cstddef>
#include <cstdint>

namespace FloatingDamage {

using Color = D2RL::Overlay::Color;
class TextPainter;

// Kind and Element also travel to TCP/IP guests: add new values at the end.
enum class Kind {
    Normal,
    Critical
};

enum class Element {
    Physical,
    Fire,
    Lightning,
    Cold,
    Poison,
    Magic,
    Bleed
};
inline constexpr Element LastElement = Element::Bleed;

struct Config {
    bool enabled = true;
    bool diagnosticsEnabled = false;

    float textSize = 38.0f;
    float criticalHitSize = 48.0f;
    int textOutlineWidth = 1;
    float shadowLeftRightOffset = 0.0f;
    float shadowUpDownOffset = 0.0f;
    int maxNumbersOnScreen = 160;

    float displayTimeSeconds = 0.85f;
    float criticalDisplayTimeSeconds = 0.95f;
    float fadeOutStart = 0.75f;
    float spawnSize = 0.01f;
    float popBounceSize = 1.75f;
    float popInTimeSeconds = 0.08f;
    float settleTimeSeconds = 0.12f;
    float upwardDriftSpeed = 45.0f;
    float sidewaysSpread = 0.0f;
    float spawnHeightOffset = 0.0f;

    bool enableHitCombining = true;
    int maxCombinedHitSize = 999999;
    int combineWindowMs = 500;
    float extendDisplayOnHitSeconds = 0.52f;
    float hitPulseSize = 1.24f;
    float hitPulseTimeSeconds = 0.13f;
    bool showTickPopups = false;
    float tickPopupTimeSeconds = 0.70f;
    float tickPopupSize = 0.60f;
    float tickPopupTravel = 64.0f;
    float tickPopupHeightOffset = -28.0f;

    bool spreadNumbersHorizontally = true;
    int numberOfColumns = 7;
    float columnSpacing = 40.0f;
    float stackHeightStep = 24.0f;
    float columnReuseTimeSeconds = 0.60f;
    float maxStackHeight = 96.0f;

    bool showDpsCounter = true;
    float horizontalPositionPercent = 2.0f;
    float verticalPositionPercent = 98.0f;
    float dpsSampleTimeSeconds = 5.0f;

    int previewNumberCount = 8;
    float previewSpread = 32.0f;

    int fontIndex = 13;

    bool colorByDamageType = true;
    Color normalColor{0.92f, 0.92f, 0.88f, 1.0f};
    Color criticalColor{1.0f, 0.84f, 0.27f, 1.0f};
    Color physicalColor{0.92f, 0.92f, 0.88f, 1.0f};
    Color fireColor{1.0f, 0.45f, 0.12f, 1.0f};
    Color lightningColor{1.0f, 0.95f, 0.35f, 1.0f};
    Color coldColor{0.45f, 0.78f, 1.0f, 1.0f};
    Color poisonColor{0.35f, 0.90f, 0.30f, 1.0f};
    Color magicColor{0.72f, 0.45f, 1.0f, 1.0f};
    Color bleedColor{0.92f, 0.22f, 0.10f, 1.0f};
    Color outlineColor{0.16f, 0.11f, 0.03f, 1.0f};
    Color shadowColor{0.16f, 0.11f, 0.02f, 1.0f};
};

// The color of a number, its total and its small + numbers alike.
constexpr const Color& NumberColor(
    const Config& config, Kind kind, Element element) noexcept {
    // A physical critical keeps its own color. An elemental one shows its
    // element, and its size still tells that it is a critical.
    const bool critical = kind == Kind::Critical;
    if (!config.colorByDamageType)
        return critical ? config.criticalColor : config.normalColor;
    switch (element) {
    case Element::Fire: return config.fireColor;
    case Element::Lightning: return config.lightningColor;
    case Element::Cold: return config.coldColor;
    case Element::Poison: return config.poisonColor;
    case Element::Magic: return config.magicColor;
    case Element::Bleed: return config.bleedColor;
    default: return critical ? config.criticalColor : config.physicalColor;
    }
}

// The settings in use, for the UI thread only.
const Config& GetConfig() noexcept;
void SetConfig(const Config& config) noexcept;
// Any thread.
bool DiagnosticsEnabled() noexcept;
bool ShowsDpsCounter() noexcept;
// Whether numbers show now. The toggle key changes this and not the settings.
bool IsEnabled() noexcept;
void SetEnabled(bool enabled);
bool IsGameplayActive() noexcept;
void SetGameplayActive(bool active) noexcept;
void RequestToggle() noexcept;
float GetResolutionScale(float displayHeight) noexcept;
// The point above a monster, and its height on the screen.
struct TargetPlace {
    float x{};
    float y{};
    float height{};
    // The monster just left the game; this is its last place.
    bool held{};
};
using TargetScreenPositionProvider = bool(*)(
    std::uint32_t unitType,
    std::uint32_t unitId,
    TargetPlace& place) noexcept;
void SetTargetScreenPositionProvider(TargetScreenPositionProvider provider) noexcept;

// inTotal: for the monster's running total, not for a number of its own.
void QueueGameDamage(int amount, uint32_t unitType, uint32_t unitId, Kind kind, Element element, bool inTotal);
// UI thread: only the DPS counter, for a monster that this game does not have.
void CountDamage(int amount);
void QueuePreviewAt(float screenX, float screenY, Kind kind);
void QueuePreviewBurstAt(float screenX, float screenY);

void Update(float dt);
void Render(const TextPainter& painter, float displayWidth, float displayHeight);

// UI thread: what the DPS counter shows, also when it is off, and the life
// that it counts in its window.
struct DpsReading {
    std::int64_t perSecond{};
    std::int64_t life{};
    float seconds{};
};
DpsReading CurrentDps();
size_t ActiveCount();
size_t PendingCount();

} // namespace FloatingDamage
