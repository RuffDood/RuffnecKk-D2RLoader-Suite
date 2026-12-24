#pragma once

#include <D2RLPlugin/api.h>

#include <array>
#include <cstdint>
#include <string_view>

namespace FloatingDamage {

inline constexpr int FontCount = 14;

struct FontFace {
    D2RL::Overlay::FontSource source;
    const char* name;
    // Font units per em over ascent plus descent. text_size counts the whole
    // line, as it did in earlier versions; the loader counts the em.
    float emPerLine;
};

// The indices are font_index in the TOML, so their order is fixed.
inline constexpr std::array<FontFace, FontCount> FontFaces{{
    {D2RL::Overlay::FontSource::SystemFamily, "Segoe UI", 0.75184f},
    {D2RL::Overlay::FontSource::SystemFamily, "Arial", 0.89510f},
    {D2RL::Overlay::FontSource::SystemFamily, "Calibri", 1.0f},
    {D2RL::Overlay::FontSource::SystemFamily, "Georgia", 0.88010f},
    {D2RL::Overlay::FontSource::SystemFamily, "Verdana", 0.82282f},
    {D2RL::Overlay::FontSource::SystemFamily, "Tahoma", 0.82848f},
    {D2RL::Overlay::FontSource::SystemFamily, "Trebuchet MS", 0.86123f},
    {D2RL::Overlay::FontSource::SystemFamily, "Consolas", 1.0f},
    {D2RL::Overlay::FontSource::SystemFamily, "Times New Roman", 0.90300f},
    {D2RL::Overlay::FontSource::SystemFamily, "Courier New", 0.88276f},
    {D2RL::Overlay::FontSource::SystemFamily, "Comic Sans MS", 0.71759f},
    {D2RL::Overlay::FontSource::SystemFamily, "Impact", 0.81986f},
    {D2RL::Overlay::FontSource::ResourceFile,
        "data/hd/ui/fonts/kodia.ttf", 0.92593f},
    {D2RL::Overlay::FontSource::ResourceFile,
        "data/hd/ui/fonts/exocetblizzardot-medium.otf", 0.92593f},
}};

// The loader keeps every size it draws and a font holds a limited number of
// glyphs. The pop animation asks for a new size each frame, so sizes go in
// half-pixel steps. In a test with a new size on every draw, the font filled
// up and most text was no longer drawn.
float SnapTextSize(float size) noexcept;

struct TextLook {
    D2RL::Overlay::Color color;
    D2RL::Overlay::Color outline;
    D2RL::Overlay::Color shadow;
    D2RL::Overlay::Point shadowOffset;
    float outlineWidth;
};

// Creates each font when it is first drawn. Used on the UI thread only,
// except Clear, which runs after the frame listener is gone.
class FontCache {
public:
    void Bind(
        const D2RL::PluginContext* context,
        const D2RL::OverlayService* overlay) noexcept;
    // The index whose face draws: the requested one, or 0 while it is missing.
    // now is in seconds.
    int Resolve(int index, double now) noexcept;
    void RetryMissing() noexcept;
    D2RL::Overlay::FontHandle Handle(int index) const noexcept;
    void Release(int index) noexcept;
    void Clear() noexcept;

private:
    // A font that does not exist is given up at once. After any other error
    // it is asked for again, RetrySeconds apart, up to MaxTries times.
    struct Missing {
        int tries;
        double nextTry;
    };
    static constexpr int MaxTries = 5;
    static constexpr double RetrySeconds = 2.0;

    bool Create(int index, double now) noexcept;

    const D2RL::PluginContext* context_{};
    const D2RL::OverlayService* overlay_{};
    std::array<D2RL::Overlay::FontHandle, FontCount> handles_{};
    std::array<Missing, FontCount> missing_{};
};

class TextPainter {
public:
    TextPainter(
        const D2RL::PluginContext* context,
        const D2RL::OverlayService* overlay,
        D2RL::Overlay::CanvasHandle canvas,
        FontCache& fonts,
        int fontIndex,
        double now) noexcept;

    float Width(std::string_view text, float lineSize) const noexcept;
    void DrawCentered(
        std::string_view text,
        float lineSize,
        float centerX,
        float centerY,
        const TextLook& look) const noexcept;

    static std::uint64_t Failures() noexcept;

private:
    const D2RL::PluginContext* context_;
    const D2RL::OverlayService* overlay_;
    D2RL::Overlay::CanvasHandle canvas_;
    FontCache& fonts_;
    int font_;
};

} // namespace FloatingDamage
