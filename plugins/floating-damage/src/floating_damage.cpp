#include "floating_damage.hpp"
#include "dps_window.hpp"
#include "running_total.hpp"

// The original player-facing feature design is credited to Fr4nsson's D2R
// Damage Numbers project (MIT). This implementation's queuing, combining,
// animation, layout, DPS aggregation and preview are direct
// derivatives of D2RHUD-2.4, used, modified, and redistributed with locbones'
// permission obtained 2026-08-16.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <random>
#include <string>
#include <vector>

#include "text_painter.hpp"

namespace FloatingDamage {
namespace {

constexpr float kReferenceDisplayHeight = 2160.0f;
constexpr float kMinimumSupportedDisplayHeight = 720.0f;

constexpr float CalculateResolutionScale(float displayHeight) noexcept
{
    return (displayHeight < kMinimumSupportedDisplayHeight
        ? kMinimumSupportedDisplayHeight
        : displayHeight) / kReferenceDisplayHeight;
}

static_assert(CalculateResolutionScale(720.0f) > 0.333f && CalculateResolutionScale(720.0f) < 0.334f);
static_assert(CalculateResolutionScale(1080.0f) == 0.5f);
static_assert(CalculateResolutionScale(1440.0f) > 0.666f && CalculateResolutionScale(1440.0f) < 0.667f);
static_assert(CalculateResolutionScale(2160.0f) == 1.0f);

struct TickPopup {
    std::string text;
    float age = 0.0f;
    float duration = 0.0f;
    float startOffsetX = 0.0f;
    float startOffsetY = 0.0f;
    float endOffsetX = 0.0f;
    float endOffsetY = 0.0f;
};

struct DamageEvent {
    int amount = 0;
    float screenX = 0.0f;
    float screenY = 0.0f;
    bool targetAnchored = false;
    Kind kind = Kind::Normal;
    Element element = Element::Physical;
    float projectionWaitSeconds = 0.0f;
    bool dpsRecorded = false;
    bool inTotal = false;
    uint32_t targetUnitType = UINT32_MAX;
    uint32_t targetUnitId = UINT32_MAX;
};

struct DamageNumber {
    std::string text;
    float x = 0.0f;
    float y = 0.0f;
    float anchorX = 0.0f;
    float anchorY = 0.0f;
    float localOffsetX = 0.0f;
    float localOffsetY = 0.0f;
    float animatedOffsetX = 0.0f;
    float animatedOffsetY = 0.0f;
    float drawX = 0.0f;
    float drawY = 0.0f;
    float combineIdleSeconds = 0.0f;
    float hitPulseAge = 0.0f;
    float vx = 0.0f;
    float vy = 0.0f;
    float age = 0.0f;
    float lifetime = 0.0f;
    Kind kind = Kind::Normal;
    Element element = Element::Physical;
    bool isProminent = false;
    bool canCombineHits = false;
    bool targetAnchored = false;
    bool targetVisible = true;
    int combinedAmount = 0;
    int spreadColumn = 0;
    float prominenceScale = 1.0f;
    std::vector<TickPopup> tickPopups;
    uint32_t targetUnitType = UINT32_MAX;
    uint32_t targetUnitId = UINT32_MAX;
};

// UI thread only: frames, console commands and config changes all run there.
// The game thread reads the atomics below instead.
Config g_config;
std::atomic_bool g_diagnosticsEnabled = false;
std::atomic_bool g_showDpsCounter = true;
std::atomic_bool g_enabled = true;
std::atomic_bool g_gameplayActive = false;
std::vector<DamageNumber> g_numbers;
RunningTotals g_totals;
std::vector<DamageEvent> g_pendingEvents;
DpsWindow g_dps;
// Avoid random_device during Windows loader initialization. A stable seed keeps
// the visual spread deterministic and cannot affect gameplay.
std::mt19937 g_rng{ 0xD2F10A7u };
std::mutex g_queueMutex;
std::atomic_bool g_clearDisplayRequested = false;
std::atomic_bool g_toggleRequested = false;
std::atomic<TargetScreenPositionProvider> g_targetScreenPositionProvider{ nullptr };

int ClampInt(int value, int minValue, int maxValue)
{
    return std::clamp(value, minValue, maxValue);
}

float ClampFloat(float value, float minValue, float maxValue)
{
    return std::clamp(value, minValue, maxValue);
}

float RandomFloat(float minValue, float maxValue)
{
    std::uniform_real_distribution<float> dist(minValue, maxValue);
    return dist(g_rng);
}

int RandomInt(int minValue, int maxValue)
{
    std::uniform_int_distribution<int> dist(minValue, maxValue);
    return dist(g_rng);
}

bool IsProminent(Kind kind)
{
    return kind != Kind::Normal;
}

float GetProminenceScale(Kind kind)
{
    return kind == Kind::Critical ? 1.06f : 1.0f;
}

std::string FormatWholeWithThousands(int amount)
{
    std::string raw = std::to_string(std::max(0, amount));
    std::string result;
    int digitCount = 0;
    for (auto it = raw.rbegin(); it != raw.rend(); ++it)
    {
        if (digitCount > 0 && digitCount % 3 == 0)
            result.insert(result.begin(), ',');
        result.insert(result.begin(), *it);
        ++digitCount;
    }
    return result;
}

std::string FormatDamageAmount(int amount)
{
    static const char* suffixes[] = { "", "k", "m", "b", "t" };

    const int clampedAmount = std::max(0, amount);
    double value = static_cast<double>(clampedAmount);
    int suffixIndex = 0;

    while (value >= 1000.0 && suffixIndex < 4)
    {
        value /= 1000.0;
        ++suffixIndex;
    }

    if (suffixIndex == 0)
        return FormatWholeWithThousands(clampedAmount);

    int roundedTenths = static_cast<int>((value * 10.0) + 0.5);
    if (roundedTenths >= 10000 && suffixIndex < 4)
    {
        value /= 1000.0;
        ++suffixIndex;
        roundedTenths = static_cast<int>((value * 10.0) + 0.5);
    }

    char text[32]{};
    if (roundedTenths < 1000 && roundedTenths % 10 != 0)
        std::snprintf(text, sizeof(text), "%d.%d%s", roundedTenths / 10, roundedTenths % 10, suffixes[suffixIndex]);
    else
        std::snprintf(text, sizeof(text), "%d%s", (roundedTenths + 5) / 10, suffixes[suffixIndex]);

    return text;
}

std::string FormatDpsAmount(long long amount)
{
    return FormatDamageAmount(static_cast<int>(std::min<long long>(amount, INT32_MAX)));
}

bool HasDamageTarget(uint32_t unitType, uint32_t unitId)
{
    return unitType != UINT32_MAX && unitId != UINT32_MAX;
}

bool IsHitCombiningEligible(const DamageEvent& event)
{
    return g_config.enableHitCombining &&
        event.kind == Kind::Normal &&
        event.amount > 0 &&
        event.amount <= g_config.maxCombinedHitSize &&
        HasDamageTarget(event.targetUnitType, event.targetUnitId);
}

bool IsSameTarget(const DamageNumber& number, const DamageEvent& event)
{
    return number.targetUnitType == event.targetUnitType &&
        number.targetUnitId == event.targetUnitId;
}

int GetNumberOfColumns()
{
    return ClampInt(g_config.numberOfColumns, 1, 9);
}

float GetColumnOffset(int column)
{
    if (column <= 0)
        return 0.0f;

    const int distance = (column + 1) / 2;
    const float direction = (column % 2) == 1 ? -1.0f : 1.0f;
    return direction * static_cast<float>(distance) * g_config.columnSpacing;
}

int GetNearestColumn(float sideOffset, int columnCount)
{
    int bestColumn = 0;
    float bestDistance = std::abs(sideOffset - GetColumnOffset(0));
    for (int column = 1; column < columnCount; ++column)
    {
        const float distance = std::abs(sideOffset - GetColumnOffset(column));
        if (distance < bestDistance)
        {
            bestColumn = column;
            bestDistance = distance;
        }
    }
    return bestColumn;
}

float GetScreenDistance(float x1, float y1, float x2, float y2)
{
    const float dx = x2 - x1;
    const float dy = y2 - y1;
    return std::sqrt(dx * dx + dy * dy);
}

bool IsSpreadRelatedNumber(const DamageNumber& number, const DamageEvent& event)
{
    const bool eventHasTarget = HasDamageTarget(event.targetUnitType, event.targetUnitId);
    const bool numberHasTarget = HasDamageTarget(number.targetUnitType, number.targetUnitId);

    if (eventHasTarget && numberHasTarget)
        return IsSameTarget(number, event);

    if (!eventHasTarget && !numberHasTarget)
        return GetScreenDistance(number.anchorX, number.anchorY, event.screenX, event.screenY) <= 72.0f;

    return false;
}

struct SpreadPlacement {
    int column = 0;
    float sideOffset = 0.0f;
    float verticalOffset = 0.0f;
};

SpreadPlacement CalculateSpreadPlacement(const DamageEvent& event)
{
    SpreadPlacement placement{};
    if (!g_config.spreadNumbersHorizontally)
        return placement;

    const int columnCount = GetNumberOfColumns();
    const float reuseSeconds = std::max(0.05f, g_config.columnReuseTimeSeconds);

    std::vector<int> columnCounts(static_cast<size_t>(columnCount), 0);
    std::vector<float> columnOldestAge(static_cast<size_t>(columnCount), -1.0f);
    int relatedCount = 0;

    for (const auto& number : g_numbers)
    {
        if (number.age >= number.lifetime)
            continue;
        // A number that still adds up hits keeps its column.
        if (number.combineIdleSeconds > reuseSeconds)
            continue;
        if (!IsSpreadRelatedNumber(number, event))
            continue;

        ++relatedCount;
        int column = number.spreadColumn >= 0 && number.spreadColumn < columnCount
            ? number.spreadColumn
            : GetNearestColumn(number.localOffsetX, columnCount);
        columnCounts[static_cast<size_t>(column)] += 1;
        columnOldestAge[static_cast<size_t>(column)] = std::max(columnOldestAge[static_cast<size_t>(column)], number.age);
    }

    int bestColumn = 0;
    for (int column = 0; column < columnCount; ++column)
    {
        if (columnCounts[static_cast<size_t>(column)] == 0)
        {
            bestColumn = column;
            break;
        }

        const int bestCount = columnCounts[static_cast<size_t>(bestColumn)];
        const int columnCountValue = columnCounts[static_cast<size_t>(column)];
        const float bestAge = columnOldestAge[static_cast<size_t>(bestColumn)];
        const float columnAge = columnOldestAge[static_cast<size_t>(column)];
        if (columnCountValue < bestCount || (columnCountValue == bestCount && columnAge > bestAge))
            bestColumn = column;
    }

    const int verticalStepCount = columnCount > 0 ? relatedCount / columnCount : 0;
    placement.column = bestColumn;
    placement.sideOffset = GetColumnOffset(bestColumn);
    placement.verticalOffset = std::min(
        std::max(0.0f, g_config.maxStackHeight),
        static_cast<float>(verticalStepCount) * g_config.stackHeightStep
    );
    return placement;
}

void AddTickPopup(DamageNumber& number, const DamageEvent& event)
{
    if (!g_config.showTickPopups || event.amount <= 0)
        return;

    TickPopup tick{};
    tick.text = "+" + FormatDamageAmount(event.amount);
    tick.duration = std::max(0.05f, g_config.tickPopupTimeSeconds);

    const float distance = std::max(0.0f, g_config.tickPopupTravel);
    const float sideSpread = std::min(14.0f, distance * 0.22f);
    tick.startOffsetX = RandomFloat(-sideSpread, sideSpread);
    tick.startOffsetY = -RandomFloat(distance * 0.65f, distance * 1.15f);
    tick.endOffsetX = tick.startOffsetX * 0.25f;
    tick.endOffsetY = g_config.tickPopupHeightOffset;

    constexpr size_t maxVisibleTickPops = 8;
    if (number.tickPopups.size() >= maxVisibleTickPops)
        number.tickPopups.erase(number.tickPopups.begin());

    number.tickPopups.push_back(tick);
}

void RefreshCombinedNumber(DamageNumber& number, const DamageEvent& event)
{
    number.combinedAmount += event.amount;
    number.text = FormatDamageAmount(number.combinedAmount);
    number.combineIdleSeconds = 0.0f;
    number.hitPulseAge = 0.0f;
    if (event.element != Element::Physical)
        number.element = event.element;
    number.kind = event.kind;
    AddTickPopup(number, event);

    number.targetUnitType = event.targetUnitType;
    number.targetUnitId = event.targetUnitId;
    if (event.targetAnchored)
    {
        number.targetAnchored = true;
        number.targetVisible = true;
        number.anchorX = event.screenX;
        number.anchorY = event.screenY;
    }

    const float refreshLifetime = std::max(0.05f, g_config.extendDisplayOnHitSeconds);
    const float fadeStart = ClampFloat(g_config.fadeOutStart, 0.05f, 0.95f);
    const float visibleLifetime = (number.age + std::min(0.12f, refreshLifetime)) / fadeStart;
    number.lifetime = std::max(number.lifetime, std::max(number.age + refreshLifetime, visibleLifetime));

    number.vx *= 0.35f;
    number.animatedOffsetY = std::max(number.animatedOffsetY, -28.0f);
}

bool TryCombineRapidHit(const DamageEvent& event)
{
    if (!IsHitCombiningEligible(event))
        return false;

    const float windowSeconds = static_cast<float>(std::max(50, g_config.combineWindowMs)) / 1000.0f;
    for (auto it = g_numbers.rbegin(); it != g_numbers.rend(); ++it)
    {
        DamageNumber& number = *it;
        if (!number.canCombineHits)
            continue;
        if (number.age >= number.lifetime)
            continue;
        if (number.combineIdleSeconds > windowSeconds)
            continue;
        if (!IsSameTarget(number, event))
            continue;
        if (number.element != event.element)
            continue;

        RefreshCombinedNumber(number, event);
        return true;
    }

    return false;
}

void SpawnNumberFromEvent(const DamageEvent& event)
{
    const SpreadPlacement placement = CalculateSpreadPlacement(event);

    DamageNumber number{};
    number.text = FormatDamageAmount(event.amount);
    number.anchorX = event.screenX;
    number.anchorY = event.screenY;
    number.localOffsetX = placement.sideOffset;
    number.localOffsetY = g_config.spawnHeightOffset - placement.verticalOffset;
    number.hitPulseAge = std::max(0.01f, g_config.hitPulseTimeSeconds);
    number.x = number.anchorX + number.localOffsetX;
    number.y = number.anchorY + number.localOffsetY;
    number.drawX = number.x;
    number.drawY = number.y;
    number.vx = RandomFloat(-g_config.sidewaysSpread, g_config.sidewaysSpread);
    number.vy = -g_config.upwardDriftSpeed * (IsProminent(event.kind) ? 1.05f : 1.0f);
    number.lifetime = std::max(0.10f, IsProminent(event.kind)
        ? g_config.criticalDisplayTimeSeconds
        : g_config.displayTimeSeconds);
    number.kind = event.kind;
    number.element = event.element;
    number.isProminent = IsProminent(event.kind);
    number.canCombineHits = IsHitCombiningEligible(event);
    number.targetAnchored = event.targetAnchored;
    number.targetVisible = true;
    number.combinedAmount = event.amount;
    number.spreadColumn = placement.column;
    number.prominenceScale = GetProminenceScale(event.kind);
    number.targetUnitType = event.targetUnitType;
    number.targetUnitId = event.targetUnitId;

    g_numbers.push_back(number);
}

void TrimActiveNumbers()
{
    const size_t maxActive = static_cast<size_t>(std::max(1, g_config.maxNumbersOnScreen));
    if (g_numbers.size() <= maxActive)
        return;
    g_numbers.erase(g_numbers.begin(), g_numbers.begin() + (g_numbers.size() - maxActive));
}

float DpsSeconds()
{
    return ClampFloat(g_config.dpsSampleTimeSeconds, 0.25f, 60.0f);
}

float CalculateFade(float age, float lifetime)
{
    if (lifetime <= 0.0f)
        return 0.0f;

    const float t = ClampFloat(age / lifetime, 0.0f, 1.0f);
    if (t <= g_config.fadeOutStart)
        return 1.0f;

    return ClampFloat((1.0f - t) / std::max(0.05f, 1.0f - g_config.fadeOutStart), 0.0f, 1.0f);
}

float CalculatePopScale(float age)
{
    const float popInSeconds = std::max(0.01f, g_config.popInTimeSeconds);
    const float popSettleSeconds = std::max(0.01f, g_config.settleTimeSeconds);

    if (age < popInSeconds)
    {
        const float t = age / popInSeconds;
        return g_config.spawnSize + t * (g_config.popBounceSize - g_config.spawnSize);
    }

    if (age < popInSeconds + popSettleSeconds)
    {
        const float t = (age - popInSeconds) / popSettleSeconds;
        return g_config.popBounceSize + t * (1.0f - g_config.popBounceSize);
    }

    return 1.0f;
}

float CalculateHitPulseScale(const DamageNumber& number)
{
    if (!number.canCombineHits)
        return 1.0f;

    const float pulseSeconds = std::max(0.01f, g_config.hitPulseTimeSeconds);
    if (number.hitPulseAge >= pulseSeconds)
        return 1.0f;

    const float t = ClampFloat(number.hitPulseAge / pulseSeconds, 0.0f, 1.0f);
    const float eased = (1.0f - t) * (1.0f - t);
    return 1.0f + ((std::max(1.0f, g_config.hitPulseSize) - 1.0f) * eased);
}

Color Faded(Color color, float fade)
{
    color.alpha = ClampFloat(color.alpha * fade, 0.0f, 1.0f);
    return color;
}

void DrawStyledText(
    const TextPainter& painter,
    float fontSize,
    float centerX,
    float centerY,
    const std::string& text,
    const Color& color,
    float fade,
    float resolutionScale)
{
    const bool hasShadow = g_config.shadowLeftRightOffset != 0.0f
        || g_config.shadowUpDownOffset != 0.0f;
    const TextLook look{
        .color = Faded(color, fade),
        .outline = Faded(g_config.outlineColor, fade),
        .shadow = Faded(g_config.shadowColor, hasShadow ? fade : 0.0f),
        .shadowOffset = {
            g_config.shadowLeftRightOffset * resolutionScale,
            g_config.shadowUpDownOffset * resolutionScale,
        },
        .outlineWidth = g_config.textOutlineWidth > 0
            ? std::max(1.0f, std::round(static_cast<float>(g_config.textOutlineWidth) * resolutionScale))
            : 0.0f,
    };
    painter.DrawCentered(text, fontSize, centerX, centerY, look);
}

void RenderTickPopup(
    const TextPainter& painter,
    const DamageNumber& number,
    const TickPopup& tick,
    float baseFontSize,
    float resolutionScale)
{
    if (!g_config.showTickPopups)
        return;

    const float duration = std::max(0.05f, tick.duration);
    if (tick.age >= duration)
        return;

    const float t = ClampFloat(tick.age / duration, 0.0f, 1.0f);
    const float moveT = 1.0f - std::pow(1.0f - t, 3.0f);
    const float drawX = number.drawX + tick.startOffsetX + ((tick.endOffsetX - tick.startOffsetX) * moveT);
    const float drawY = number.drawY + tick.startOffsetY + ((tick.endOffsetY - tick.startOffsetY) * moveT);

    const float popT = t < 0.30f ? t / 0.30f : ClampFloat(1.0f - ((t - 0.30f) / 0.70f), 0.0f, 1.0f);
    const float tickScale = std::max(0.25f, g_config.tickPopupSize) * (1.0f + (0.20f * popT));
    const float fontSize = std::max(10.0f * resolutionScale, baseFontSize * number.prominenceScale * tickScale);

    DrawStyledText(
        painter,
        fontSize,
        drawX,
        drawY,
        tick.text,
        NumberColor(g_config, number.kind, number.element),
        CalculateFade(tick.age, duration),
        resolutionScale
    );
}

// Beside the monster, below the numbers above its head. It moves only with the
// monster, and its left edge stays in place while it grows.
void RenderTotal(const TextPainter& painter, const RunningTotal& total, float resolutionScale)
{
    if (!total.visible)
        return;

    constexpr float Size = 0.85f;
    constexpr float Beside = 0.3f;
    constexpr float Below = 0.35f;
    // All digits as long as there is room: it is read as a count.
    const int shown = static_cast<int>(std::min<std::int64_t>(total.shown, INT32_MAX));
    const std::string text = shown < 100'000
        ? FormatWholeWithThousands(shown) : FormatDamageAmount(shown);
    const float fontSize = std::max(12.0f, g_config.textSize * Size) * resolutionScale;
    DrawStyledText(
        painter,
        fontSize,
        total.x + total.height * Beside + painter.Width(text, fontSize) * 0.5f,
        total.y + total.height * Below,
        text,
        NumberColor(g_config, Kind::Normal, total.element),
        total.Fade(),
        resolutionScale);
}

void RenderDpsNumber(const TextPainter& painter, float displayWidth, float displayHeight, float resolutionScale)
{
    if (!g_config.showDpsCounter)
        return;

    const std::string text = "DPS " + FormatDpsAmount(g_dps.PerSecond(DpsSeconds()));
    const float fontSize = ClampFloat(g_config.textSize - 6.0f, 20.0f, 40.0f) * resolutionScale;

    const float xPercent = ClampFloat(g_config.horizontalPositionPercent, 0.0f, 100.0f);
    const float yPercent = ClampFloat(g_config.verticalPositionPercent, 0.0f, 100.0f);
    const float anchorX = displayWidth * xPercent / 100.0f;
    const float anchorY = displayHeight * yPercent / 100.0f;

    const float blockWidth = painter.Width(text, fontSize);
    const float blockHeight = fontSize;
    float centerX = anchorX;
    float centerY = anchorY;

    if (xPercent <= 10.0f)
        centerX += blockWidth * 0.5f + (10.0f * resolutionScale);
    else if (xPercent >= 90.0f)
        centerX -= blockWidth * 0.5f + (10.0f * resolutionScale);

    if (yPercent <= 10.0f)
        centerY += blockHeight * 0.5f + (6.0f * resolutionScale);
    else if (yPercent >= 90.0f)
        centerY -= blockHeight * 0.5f + (6.0f * resolutionScale);

    const float horizontalMargin = 10.0f * resolutionScale;
    const float verticalMargin = 6.0f * resolutionScale;
    if (blockWidth + (horizontalMargin * 2.0f) <= displayWidth)
    {
        centerX = ClampFloat(
            centerX,
            horizontalMargin + (blockWidth * 0.5f),
            displayWidth - horizontalMargin - (blockWidth * 0.5f));
    }
    else
    {
        centerX = displayWidth * 0.5f;
    }
    if (blockHeight + (verticalMargin * 2.0f) <= displayHeight)
    {
        centerY = ClampFloat(
            centerY,
            verticalMargin + (blockHeight * 0.5f),
            displayHeight - verticalMargin - (blockHeight * 0.5f));
    }
    else
    {
        centerY = displayHeight * 0.5f;
    }

    DrawStyledText(
        painter,
        fontSize,
        centerX,
        centerY,
        text,
        g_config.normalColor,
        1.0f,
        resolutionScale);
}

int GeneratePreviewAmount(Kind kind)
{
    int amount = RandomInt(4, 1500);
    return kind == Kind::Critical ? amount * 2 : amount;
}

Kind RandomPreviewKind()
{
    return RandomInt(1, 100) <= 70 ? Kind::Normal : Kind::Critical;
}

Element RandomPreviewElement()
{
    switch (RandomInt(0, 6))
    {
    case 0: return Element::Fire;
    case 1: return Element::Lightning;
    case 2: return Element::Cold;
    case 3: return Element::Poison;
    case 4: return Element::Magic;
    case 5: return Element::Bleed;
    default: return Element::Physical;
    }
}

} // namespace

const Config& GetConfig() noexcept
{
    return g_config;
}

void SetConfig(const Config& config) noexcept
{
    g_config = config;
    g_diagnosticsEnabled.store(config.diagnosticsEnabled, std::memory_order_relaxed);
    g_showDpsCounter.store(config.showDpsCounter, std::memory_order_relaxed);
}

bool DiagnosticsEnabled() noexcept
{
    return g_diagnosticsEnabled.load(std::memory_order_relaxed);
}

bool ShowsDpsCounter() noexcept
{
    return g_showDpsCounter.load(std::memory_order_relaxed);
}

bool IsEnabled() noexcept
{
    return g_enabled.load(std::memory_order_acquire);
}

void SetEnabled(bool enabled)
{
    g_enabled.store(enabled, std::memory_order_release);
    if (!enabled)
        g_clearDisplayRequested.store(true, std::memory_order_release);
}

bool IsGameplayActive() noexcept
{
    return g_gameplayActive.load(std::memory_order_acquire);
}

void SetGameplayActive(bool active) noexcept
{
    g_gameplayActive.store(active, std::memory_order_release);
    if (active)
        return;

    {
        std::lock_guard<std::mutex> lock(g_queueMutex);
        g_pendingEvents.clear();
    }
    g_clearDisplayRequested.store(true, std::memory_order_release);
}

void RequestToggle() noexcept
{
    g_toggleRequested.store(true, std::memory_order_release);
}

float GetResolutionScale(float displayHeight) noexcept
{
    if (!std::isfinite(displayHeight) || displayHeight <= 0.0f)
        return 1.0f;

    return CalculateResolutionScale(displayHeight);
}

void SetTargetScreenPositionProvider(TargetScreenPositionProvider provider) noexcept
{
    g_targetScreenPositionProvider.store(provider, std::memory_order_release);
}

void QueueGameDamage(int amount, uint32_t unitType, uint32_t unitId, Kind kind, Element element, bool inTotal)
{
    if (!IsGameplayActive() || !IsEnabled() || amount <= 0)
        return;

    DamageEvent event{};
    event.amount = amount;
    event.targetAnchored = true;
    event.kind = kind;
    event.element = element;
    event.targetUnitType = unitType;
    event.targetUnitId = unitId;
    event.inTotal = inTotal;
    {
        std::lock_guard<std::mutex> lock(g_queueMutex);
        if (!IsGameplayActive() || !IsEnabled())
            return;
        g_pendingEvents.push_back(event);
    }
}

void CountDamage(int amount)
{
    if (!IsGameplayActive() || !IsEnabled())
        return;

    g_dps.Add(amount);
}

void QueuePreviewAt(float screenX, float screenY, Kind kind)
{
    if (!IsGameplayActive() || !IsEnabled())
        return;

    DamageEvent event{};
    event.amount = GeneratePreviewAmount(kind);
    event.screenX = screenX;
    event.screenY = screenY;
    event.kind = kind;
    event.element = g_config.colorByDamageType ? RandomPreviewElement() : Element::Physical;
    {
        std::lock_guard<std::mutex> lock(g_queueMutex);
        if (!IsGameplayActive() || !IsEnabled())
            return;
        g_pendingEvents.push_back(event);
    }
}

void QueuePreviewBurstAt(float screenX, float screenY)
{
    if (!IsGameplayActive() || !IsEnabled())
        return;

    for (int i = 0; i < g_config.previewNumberCount; ++i)
    {
        const float offsetX = RandomFloat(-g_config.previewSpread, g_config.previewSpread);
        const float offsetY = RandomFloat(-g_config.previewSpread, g_config.previewSpread);
        QueuePreviewAt(screenX + offsetX, screenY + offsetY, RandomPreviewKind());
    }
}

DpsReading CurrentDps()
{
    return {g_dps.PerSecond(DpsSeconds()), g_dps.Life(), DpsSeconds()};
}

size_t ActiveCount()
{
    return g_numbers.size() + g_totals.Count();
}

size_t PendingCount()
{
    std::lock_guard<std::mutex> lock(g_queueMutex);
    return g_pendingEvents.size();
}

void Update(float dt)
{
    if (g_toggleRequested.exchange(false, std::memory_order_acq_rel))
        SetEnabled(!IsEnabled());

    if (g_clearDisplayRequested.exchange(false, std::memory_order_acq_rel))
    {
        std::lock_guard<std::mutex> lock(g_queueMutex);
        g_pendingEvents.clear();
        g_numbers.clear();
        g_totals.Clear();
        g_dps.Clear();
    }

    if (!IsGameplayActive())
        return;

    std::vector<DamageEvent> pending;
    {
        std::lock_guard<std::mutex> lock(g_queueMutex);
        if (g_pendingEvents.empty() && g_numbers.empty() && g_totals.Count() == 0 && g_dps.Empty())
            return;
        pending.swap(g_pendingEvents);
    }

    const auto targetProvider = g_targetScreenPositionProvider.load(std::memory_order_acquire);

    if (!pending.empty())
    {
        std::vector<DamageEvent> deferred;
        for (auto event : pending)
        {
            if (!event.dpsRecorded)
            {
                g_dps.Add(event.amount);
                event.dpsRecorded = true;
            }
            // Also while the monster is off the screen: the total stays exact.
            if (event.inTotal)
            {
                g_totals.Add(
                    event.targetUnitType,
                    event.targetUnitId,
                    event.element,
                    event.amount);
                continue;
            }
            if (event.targetAnchored)
            {
                TargetPlace place{};
                if (targetProvider && targetProvider(
                        event.targetUnitType, event.targetUnitId, place))
                {
                    event.screenX = place.x;
                    event.screenY = place.y;
                }
                else
                {
                    event.projectionWaitSeconds += std::max(dt, 1.0f / 240.0f);
                    if (event.projectionWaitSeconds <= 0.15f)
                        deferred.push_back(event);
                    continue;
                }
            }
            if (!TryCombineRapidHit(event))
                SpawnNumberFromEvent(event);
        }
        if (!deferred.empty())
        {
            std::lock_guard<std::mutex> lock(g_queueMutex);
            g_pendingEvents.insert(
                g_pendingEvents.end(),
                deferred.begin(),
                deferred.end());
        }
        TrimActiveNumbers();
    }

    g_dps.Advance(dt, DpsSeconds());

    g_totals.Advance(dt);
    g_totals.Trim(static_cast<size_t>(std::max(1, g_config.maxNumbersOnScreen)));
    for (auto& total : g_totals)
    {
        TargetPlace place{};
        total.visible = targetProvider && targetProvider(total.unitType, total.unitId, place);
        if (!total.visible)
            continue;
        total.x = place.x;
        total.y = place.y;
        total.height = place.height;
        if (place.held)
            total.Show();
    }

    for (auto& number : g_numbers)
    {
        number.age += dt;
        number.combineIdleSeconds += dt;
        number.hitPulseAge += dt;

        for (auto& tick : number.tickPopups)
            tick.age += dt;

        number.tickPopups.erase(
            std::remove_if(
                number.tickPopups.begin(),
                number.tickPopups.end(),
                [](const TickPopup& tick) {
                    return tick.age >= std::max(0.05f, tick.duration);
                }
            ),
            number.tickPopups.end()
        );

        number.animatedOffsetX += number.vx * dt;
        number.animatedOffsetY += number.vy * dt;

        const bool wasTargetVisible = number.targetVisible;
        if (number.targetAnchored)
        {
            TargetPlace place{};
            number.targetVisible = targetProvider && targetProvider(
                number.targetUnitType, number.targetUnitId, place);
            if (number.targetVisible)
            {
                number.anchorX = place.x;
                number.anchorY = place.y;
            }
        }

        number.x = number.anchorX + number.localOffsetX + number.animatedOffsetX;
        number.y = number.anchorY + number.localOffsetY + number.animatedOffsetY;

        if (number.age <= dt * 1.5f || (number.targetAnchored && number.targetVisible && !wasTargetVisible))
        {
            number.drawX = number.x;
            number.drawY = number.y;
        }
        else
        {
            const float drawAlpha = ClampFloat(1.0f - std::exp(-120.0f * std::max(0.0f, dt)), 0.0f, 1.0f);
            number.drawX += (number.x - number.drawX) * drawAlpha;
            number.drawY += (number.y - number.drawY) * drawAlpha;
        }
    }

    g_numbers.erase(
        std::remove_if(
            g_numbers.begin(),
            g_numbers.end(),
            [](const DamageNumber& number) {
                return number.age >= number.lifetime;
            }
        ),
        g_numbers.end()
    );

    TrimActiveNumbers();
}

void Render(const TextPainter& painter, float displayWidth, float displayHeight)
{
    if (!IsGameplayActive() || !IsEnabled())
        return;

    const float resolutionScale = GetResolutionScale(displayHeight);

    // First, so that hit numbers are drawn over them.
    for (const auto& total : g_totals)
        RenderTotal(painter, total, resolutionScale);

    for (const auto& number : g_numbers)
    {
        if (number.targetAnchored && !number.targetVisible)
            continue;
        const float baseFontSize = (number.isProminent ? g_config.criticalHitSize : g_config.textSize) * resolutionScale;
        for (const auto& tick : number.tickPopups)
            RenderTickPopup(painter, number, tick, baseFontSize, resolutionScale);
    }

    for (const auto& number : g_numbers)
    {
        if (number.targetAnchored && !number.targetVisible)
            continue;
        const float baseFontSize = (number.isProminent ? g_config.criticalHitSize : g_config.textSize) * resolutionScale;
        const float popScale = std::max(
            CalculatePopScale(number.age),
            CalculateHitPulseScale(number)
        );
        const float fontSize = std::max(12.0f * resolutionScale, baseFontSize * number.prominenceScale * popScale);
        const float fade = CalculateFade(number.age, number.lifetime);

        DrawStyledText(
            painter,
            fontSize,
            number.drawX,
            number.drawY,
            number.text,
            NumberColor(g_config, number.kind, number.element),
            fade,
            resolutionScale
        );
    }

    RenderDpsNumber(painter, displayWidth, displayHeight, resolutionScale);
}

} // namespace FloatingDamage
