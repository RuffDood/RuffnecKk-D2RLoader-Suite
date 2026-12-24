#include "text_painter.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>

namespace FloatingDamage {
namespace {

namespace Overlay = D2RL::Overlay;

std::atomic<std::uint64_t> TextFailures{};

Overlay::TextStyle MakeStyle(float size) noexcept {
    Overlay::TextStyle style{};
    style.structSize = Overlay::TextStyleSize;
    style.size = size;
    return style;
}

} // namespace

float SnapTextSize(float size) noexcept {
    return std::clamp(std::round(size * 2.0f) * 0.5f, 1.0f, 512.0f);
}

void FontCache::Bind(
        const D2RL::PluginContext* context,
        const D2RL::OverlayService* overlay) noexcept {
    context_ = context;
    overlay_ = overlay;
}

bool FontCache::Create(int index, double now) noexcept {
    const auto slot = static_cast<std::size_t>(index);
    auto& missing = missing_[slot];
    if (missing.tries >= MaxTries || now < missing.nextTry) return false;
    const auto& face = FontFaces[slot];
    Overlay::FontDescription description{};
    description.structSize = Overlay::FontDescriptionSize;
    description.source = face.source;
    description.name = face.name;
    const auto result = overlay_->createFont(
        context_, &description, &handles_[slot]);
    if (result == Overlay::Result::Success) {
        missing = {};
        return true;
    }
    handles_[slot] = Overlay::InvalidFontHandle;
    const bool first = missing.tries == 0;
    const bool permanent = result == Overlay::Result::NotFound
        || result == Overlay::Result::Unsupported;
    missing.tries = permanent ? MaxTries : missing.tries + 1;
    missing.nextTry = now + RetrySeconds;
    const bool gaveUp = missing.tries >= MaxTries;
    if (!first && !gaveUp) return false;
    char message[256]{};
    std::snprintf(
        message,
        sizeof(message),
        "FloatingDamage: font index %d (%s) is unavailable (result %u)%s; %s.",
        index,
        face.name,
        static_cast<unsigned>(result),
        index == 0 ? "" : "; index 0 is used",
        gaveUp ? "'floating-damage reload' tries again" : "trying again");
    context_->LogWarn(message);
    return false;
}

int FontCache::Resolve(int index, double now) noexcept {
    index = std::clamp(index, 0, FontCount - 1);
    for (const int candidate : {index, 0}) {
        if (Handle(candidate) != Overlay::InvalidFontHandle
                || Create(candidate, now))
            return candidate;
    }
    return 0;
}

void FontCache::RetryMissing() noexcept {
    missing_.fill({});
}

Overlay::FontHandle FontCache::Handle(int index) const noexcept {
    return handles_[static_cast<std::size_t>(index)];
}

void FontCache::Release(int index) noexcept {
    auto& handle = handles_[static_cast<std::size_t>(index)];
    if (handle != Overlay::InvalidFontHandle)
        (void)overlay_->releaseFont(context_, handle);
    handle = Overlay::InvalidFontHandle;
}

void FontCache::Clear() noexcept {
    for (int index = 0; index < FontCount; ++index) Release(index);
    RetryMissing();
}

TextPainter::TextPainter(
        const D2RL::PluginContext* context,
        const D2RL::OverlayService* overlay,
        Overlay::CanvasHandle canvas,
        FontCache& fonts,
        int fontIndex,
        double now) noexcept
    : context_(context),
      overlay_(overlay),
      canvas_(canvas),
      fonts_(fonts),
      font_(fonts.Resolve(fontIndex, now)) {}

float TextPainter::Width(
        std::string_view text,
        float lineSize) const noexcept {
    const float em = FontFaces[static_cast<std::size_t>(font_)].emPerLine;
    auto style = MakeStyle(SnapTextSize(lineSize * em));
    // The loader measures what can be seen: transparent text has no size.
    style.color = {1.0f, 1.0f, 1.0f, 1.0f};
    Overlay::Rect bounds{};
    if (overlay_->measureStyledText(
            context_,
            fonts_.Handle(font_),
            text.data(),
            static_cast<std::uint32_t>(text.size()),
            &style,
            &bounds) != Overlay::Result::Success) {
        TextFailures.fetch_add(1, std::memory_order_relaxed);
        return 0.0f;
    }
    // The bounds are the ink. Counting the left gap again on the right gives
    // the width of the text with its side spacing.
    return bounds.left + bounds.right;
}

void TextPainter::DrawCentered(
        std::string_view text,
        float lineSize,
        float centerX,
        float centerY,
        const TextLook& look) const noexcept {
    if (text.empty()) return;
    const float em = FontFaces[static_cast<std::size_t>(font_)].emPerLine;
    auto style = MakeStyle(SnapTextSize(lineSize * em));
    style.color = look.color;
    style.outlineColor = look.outline;
    style.shadowColor = look.shadow;
    style.shadowOffset = look.shadowOffset;
    style.outlineWidth = look.outlineWidth;
    // Whole pixels keep small digits sharp.
    const Overlay::Point position{
        std::floor(centerX - Width(text, lineSize) * 0.5f),
        std::floor(centerY - style.size / em * 0.5f),
    };
    const auto result = overlay_->drawStyledText(
        context_,
        canvas_,
        fonts_.Handle(font_),
        text.data(),
        static_cast<std::uint32_t>(text.size()),
        &position,
        &style);
    if (result == Overlay::Result::Success) return;
    TextFailures.fetch_add(1, std::memory_order_relaxed);
    // A full font starts again empty on the next frame.
    if (result == Overlay::Result::LimitReached) fonts_.Release(font_);
}

std::uint64_t TextPainter::Failures() noexcept {
    return TextFailures.load(std::memory_order_relaxed);
}

} // namespace FloatingDamage
