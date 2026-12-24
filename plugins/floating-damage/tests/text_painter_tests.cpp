#include "text_painter.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace {

namespace Overlay = D2RL::Overlay;
using namespace FloatingDamage;

struct FakeLoader {
    std::vector<std::string> created;
    std::vector<Overlay::FontHandle> released;
    Overlay::FontHandle drawnWith{};
    Overlay::Point position{};
    Overlay::TextStyle style{};
    std::string missingFont;
    Overlay::Result createResult{Overlay::Result::NotFound};
    int warnings{};
    Overlay::Result drawResult{Overlay::Result::Success};
} Fake;

auto __cdecl CreateFont(
        const D2RL::PluginContext*,
        const Overlay::FontDescription* description,
        Overlay::FontHandle* handle) noexcept -> Overlay::Result {
    Fake.created.emplace_back(description->name);
    if (Fake.missingFont == description->name) return Fake.createResult;
    *handle = Fake.created.size();
    return Overlay::Result::Success;
}

auto __cdecl ReleaseFont(
        const D2RL::PluginContext*,
        Overlay::FontHandle handle) noexcept -> Overlay::Result {
    Fake.released.push_back(handle);
    return Overlay::Result::Success;
}

// Each character is one em wide, with ink from 0.25 to 0.75 em. Like the
// loader, it measures nothing when the text is transparent.
auto __cdecl MeasureStyledText(
        const D2RL::PluginContext*,
        Overlay::FontHandle,
        const char*,
        std::uint32_t length,
        const Overlay::TextStyle* style,
        Overlay::Rect* bounds) noexcept -> Overlay::Result {
    *bounds = {};
    if (style->color.alpha <= 0.0f) return Overlay::Result::Success;
    *bounds = {
        style->size * 0.25f,
        0.0f,
        style->size * (static_cast<float>(length) - 0.25f),
        style->size,
    };
    return Overlay::Result::Success;
}

auto __cdecl DrawStyledText(
        const D2RL::PluginContext*,
        Overlay::CanvasHandle,
        Overlay::FontHandle font,
        const char*,
        std::uint32_t,
        const Overlay::Point* position,
        const Overlay::TextStyle* style) noexcept -> Overlay::Result {
    Fake.drawnWith = font;
    Fake.position = *position;
    Fake.style = *style;
    return Fake.drawResult;
}

void __cdecl CountWarning(const D2RL::PluginContext*, const char*) noexcept {
    ++Fake.warnings;
}

bool Expect(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

bool Near(float left, float right) {
    return std::fabs(left - right) < 0.001f;
}

} // namespace

int main() {
    D2RL::OverlayService overlay{};
    overlay.createFont = CreateFont;
    overlay.releaseFont = ReleaseFont;
    overlay.measureStyledText = MeasureStyledText;
    overlay.drawStyledText = DrawStyledText;
    D2RL::PluginApi api{};
    api.apiSize = D2RL::PluginApiSize;
    api.logWarn = CountWarning;
    D2RL::PluginContext context{};
    context.contextSize = sizeof(context);
    context.api = &api;
    const TextLook look{
        .color = {1.0f, 0.5f, 0.25f, 0.75f},
        .outline = {0.1f, 0.1f, 0.1f, 0.75f},
        .shadow = {},
        .shadowOffset = {2.0f, 3.0f},
        .outlineWidth = 1.0f,
    };
    bool ok = true;

    ok &= Expect(Near(SnapTextSize(11.73f), 11.5f)
            && Near(SnapTextSize(11.8f), 12.0f)
            && Near(SnapTextSize(0.01f), 1.0f)
            && Near(SnapTextSize(900.0f), 512.0f),
        "Text sizes must go in half pixels within the loader's range.");

    // Calibri (2) has one em per line: 40 px text is 40 px for the loader.
    FontCache fonts;
    fonts.Bind(&context, &overlay);
    {
        const TextPainter painter{&context, &overlay, 1, fonts, 2, 0.0};
        painter.DrawCentered("123", 40.0f, 500.7f, 300.4f, look);
        ok &= Expect(Fake.created.size() == 1 && Fake.created[0] == "Calibri",
            "Only the font that draws may be created.");
        ok &= Expect(Near(Fake.style.size, 40.0f)
                && Near(Fake.position.x, 440.0f)
                && Near(Fake.position.y, 280.0f),
            "Text must be centered on its point, on whole pixels.");
        ok &= Expect(Near(Fake.style.color.alpha, 0.75f)
                && Near(Fake.style.outlineWidth, 1.0f)
                && Near(Fake.style.shadowOffset.y, 3.0f),
            "The look must reach the loader unchanged.");
        ok &= Expect(Near(painter.Width("123", 40.0f), 120.0f),
            "The width must count the spacing on both sides.");
    }
    // Exocet (13): 48 px of line are 44.44 px of em, 44.5 after rounding.
    {
        const TextPainter painter{&context, &overlay, 1, fonts, 13, 0.0};
        painter.DrawCentered("9", 48.0f, 100.0f, 100.0f, look);
        ok &= Expect(Near(Fake.style.size, 44.5f)
                && Near(Fake.position.y, std::floor(100.0f - 44.5f / 0.92593f / 2)),
            "The size must convert from line height to em.");
    }
    // A font without room for more glyphs is made again.
    {
        Fake.drawResult = Overlay::Result::LimitReached;
        const auto failures = TextPainter::Failures();
        const TextPainter painter{&context, &overlay, 1, fonts, 13, 0.0};
        painter.DrawCentered("9", 48.0f, 100.0f, 100.0f, look);
        ok &= Expect(Fake.released.size() == 1 && Fake.released[0] == 2
                && TextPainter::Failures() == failures + 1,
            "A full font must be released and counted.");
        Fake.drawResult = Overlay::Result::Success;
        const TextPainter next{&context, &overlay, 1, fonts, 13, 0.0};
        next.DrawCentered("9", 48.0f, 100.0f, 100.0f, look);
        ok &= Expect(Fake.drawnWith == 3, "The next frame must have a new font.");
    }
    // A missing font falls back to index 0 and is asked for once.
    {
        Fake.missingFont = "data/hd/ui/fonts/kodia.ttf";
        const auto before = Fake.created.size();
        for (int frame = 0; frame < 3; ++frame) {
            const TextPainter painter{&context, &overlay, 1, fonts, 12, 0.0};
            painter.DrawCentered("9", 40.0f, 100.0f, 100.0f, look);
        }
        ok &= Expect(Fake.created.size() == before + 2
                && Fake.created.back() == "Segoe UI"
                && Near(Fake.style.size, 30.0f),
            "A missing font must fall back to Segoe UI at its own size.");
    }
    // Any other error is tried again, a limited number of times and apart.
    {
        const std::string kodia = Fake.missingFont;
        const auto tries = [&] {
            return std::count(Fake.created.begin(), Fake.created.end(), kodia);
        };
        ok &= Expect(Fake.warnings == 1, "A missing font must log once.");
        fonts.RetryMissing();
        Fake.createResult = Overlay::Result::Unavailable;
        const auto before = tries();
        for (int frame = 0; frame < 6000; ++frame)
            (void)fonts.Resolve(12, 100.0 + frame / 60.0);
        ok &= Expect(tries() == before + 5 && Fake.warnings == 3,
            "A failing font must be tried five times and log twice.");
        fonts.RetryMissing();
        ok &= Expect(fonts.Resolve(12, 300.0) == 0, "Index 0 must draw now.");
        Fake.missingFont.clear();
        ok &= Expect(fonts.Resolve(12, 301.0) == 0
                && fonts.Resolve(12, 302.5) == 12,
            "A font that loads later must be used.");
        fonts.Release(12);
    }
    const auto released = Fake.released.size();
    fonts.Clear();
    ok &= Expect(Fake.released.size() == released + 3,
        "Clear must release every font that is left.");
    return ok ? 0 : 1;
}
