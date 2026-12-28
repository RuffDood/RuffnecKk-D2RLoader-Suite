#include "d3d12_imgui_host.hpp"
#include "automap_sprite_package.hpp"
#include "game_file.hpp"
#include "ui_localization.hpp"
#include "localized_fonts.hpp"

// MapSense's Dear ImGui host (Diablo #1527) on D2RLoader's
// GraphicsService and InputService. The loader calls OnRender with an open
// command list and OnDevice around resizes, and sends the mouse and text input.
// This file installs no hook, creates no command queue and never touches the
// window procedure.
// The ImGui submission path is an adapted derivative of locbones/D2RHUD-2.4 at
// b9373f8508282948ceb3e2b56f892d9eba475744. Credit: locbones.

#include <D2RLPlugin/api.h>
#include <D2RLPlugin/graphics.h>
#include <D2RLPlugin/input.h>

#include <d3d12.h>
#include <imgui.h>
#include <imgui_impl_dx12.h>
#include <wincrypt.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <bitset>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace RuffnecKk::MapSense {
namespace {
using Microsoft::WRL::ComPtr;
namespace Graphics = D2RL::Graphics;
namespace Input = D2RL::Input;

constexpr UINT PrimeMhChestSrvDescriptorIndex = 0U;
constexpr UINT PrimeMhSuperChestSrvDescriptorIndex = 1U;
constexpr UINT AutomapSpriteSrvDescriptorIndex = 2U;
constexpr UINT FirstFontSrvDescriptorIndex = 3U;
// Each font atlas upload takes a fresh descriptor, because the GPU can still
// read the previous one. A GpuIdle notice makes all of them free again once
// half of them are used.
constexpr UINT FontSrvDescriptorCount = 16U;
constexpr UINT MapSenseSrvDescriptorCount =
    FirstFontSrvDescriptorIndex + FontSrvDescriptorCount;
// Dear ImGui reuses a vertex buffer after this many frames more than the swap
// chain has back buffers.
constexpr UINT OverlayExtraFrames = 2U;

// Exact transparent PrimeMH artwork by Joffreybesos
// (https://github.com/joffreybesos/PrimeMH). Keeping the original compressed
// PNG bytes in the DLL preserves the original pixels and avoids fragile
// companion files.
// Source: joffreybesos/PrimeMH@master src/gui/images/chest.png
// SHA-256: BA429FA42223DE03E4B347E0AE5F28CE188C4CBB140687C0A526A180BF869BDC
constexpr std::string_view PrimeMhChestPngBase64 = R"PRIMEPNG(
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
)PRIMEPNG";
// Source: joffreybesos/PrimeMH@master src/gui/images/superchest.png
// SHA-256: D3DC7EE43A74B7BEA491576DC5B7E418D0CB22D38280C773FAAC0DF5D2372D2B
constexpr std::string_view PrimeMhSuperChestPngBase64 = R"PRIMEPNG(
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
Z0dZOhS4GF3o7NuALKNNkV7codWtkKcys7EHX9T06l/dcc/wvO4MWqFAG8pVLhI1VXM5GFVPH5QXNZ9T0WBs/v359Hhnbv7YwZOr
5Gy+hIlUkNFkvV0lt4WWXlSg481l5giI/HqAWuQKQRsv2YDIx/l1LNxmDTe0dBs87VdhLLoHjxxpx5PPTyKbXoSHqUJbR6+dOPrD
bVxJAwGfnk14Cp+rVdIDw6Pzq771g9nf+dbDfIkEux9XBv8YOqunL1pbnR+Izl+Qz0+/Wde16slVcoppvVTJBWsz3H4XfLR1HwXq
6lqNrp4eZqZM0eOSQ4SQ7r0Yc23XYlh/LQ7V2nFkqo7R0WHWRlM0lwadPEsIXXyRUU9EfBNWefIfT4w8f8P4iZFVwxOz78lk8seZ
VNr7AeIrzgW9JEg3hhfv3tQ5523U0l84VZWcJDhm/CpWvV18k5OakqcvqKGoXwxv++uQbQxgfN6L4yfEtyxVyQ2CYH8B8PjojRv1
WrU0ND+5/8+mxvbtnJqZ2HBi/PivFbNz9xGjvCxCq9qfK3pperZMW3qLP+91O7c5rMrRU1XJdSZ4Xq7ka159AXq7Yyz563juwD4W
hYWTq2SmAvM1WuJePv9XfO5NC5OHLp2deO53q9XMoUbD3jL7Yeh6meicgCLU6544wCR2e60w8eFKIVdtrZLLVQMjI/vwqX/4LI6N
TsmXR4Z2P7PbkOXy6DXdxZiru45yOl9luf32Qmbs+tnx53+7lMvcR7Bkz/i80mmBIs4wnUujf6DTLgT7DN3egJLjai4Aqabl+IKe
VHVzX+Xj5XJyoFFb+CarZFMSvlotR5dQQnt7t+QOZi41V2EucbhumF/I5cq/klqc+pmZsb031gpTt3V1dNxZr9fkFzkW+y5N4DxT
860vFpJPJvkVpfycNBaO2WAJyeaUc+knbjZocv/gZHgwGE68l8lfKp9Pvr+ja/N4OBx9vF4vP51enNrLGmvaqFaKzC7rNA3L5wth
Ve86atNRZsILzHU6bf9SKizQj9JjOelwaZ6yASXXCfZSEmbq9EesY7jE1fw8K/Iwo1P8LEMy8H8BBfduNhgw6/4AAAAASUVORK5C
YII=
)PRIMEPNG";

// Every callback that touches ImGui holds this mutex: the render, input and
// device callbacks of the loader, and MapSense's own worker threads. It is
// recursive because drawPanel calls back into this API.
std::recursive_mutex HostMutex;
D3D12ImGuiHostCallbacks Callbacks{};
const D2RL::GraphicsService* GraphicsApi{};
const D2RL::InputService* InputApi{};

enum class DeviceState : std::uint8_t { None, Ready, Resizing, WaitingForGpu };
struct HostListeners {
    Graphics::ListenerHandle device{};
    Graphics::ListenerHandle render{};
    Input::ListenerHandle input{};
    Input::ListenerHandle forwarded{};
    Input::ListenerHandle window{};
} Listeners;

bool Configured{};
bool RendererInitialized{};
// Set after a failed build; the next device notice allows a new attempt.
bool RendererFailed{};
bool ImGuiContextCreated{};
DeviceState State{DeviceState::None};
Graphics::DeviceInfo Device{};
// The device description that the live DX12 backend was built for.
Graphics::DeviceInfo Built{};
// True while no command of ours can still be in flight: from a GpuIdle notice
// until the next recorded frame.
bool GpuProvenIdle{true};
UINT NextFontDescriptor{};
std::vector<void*> RetiredBackends;

// Process-lifetime storage: the loader skips DeviceClosing when it cannot
// prove that the GPU is done, and then these references must outlive the DLL's
// static destructors.
struct RendererStorage {
    ComPtr<ID3D12DescriptorHeap> srvHeap;
    ComPtr<ID3D12Resource> primeMhChestTexture;
    ComPtr<ID3D12Resource> primeMhSuperChestTexture;
    ComPtr<ID3D12Resource> automapSpriteTexture;
    std::array<ComPtr<ID3D12Resource>, 3> textureUploads;
};
RendererStorage* const ProcessRendererStorage = new RendererStorage{};
auto& SrvHeap = ProcessRendererStorage->srvHeap;
auto& PrimeMhChestTexture = ProcessRendererStorage->primeMhChestTexture;
auto& PrimeMhSuperChestTexture =
    ProcessRendererStorage->primeMhSuperChestTexture;
auto& AutomapSpriteTexture = ProcessRendererStorage->automapSpriteTexture;
auto& TextureUploads = ProcessRendererStorage->textureUploads;
std::chrono::steady_clock::time_point LastFrameTime{};

std::atomic<bool> MenuOpen{};
// A pending warm request is consumed by the next render callback; armed stays
// set so a release at a resize rebuilds the renderer before the next automap.
std::atomic<bool> WarmRequestPending{};
std::atomic<bool> WarmInitArmed{};
std::atomic<std::uint8_t> WarmRequestReason{};
std::atomic<HWND> PublishedGameWindow{};
std::atomic<D3D12ImGuiLogCallback> InfoLogger{};
std::atomic<D3D12ImGuiLogCallback> WarningLogger{};

// Input state, all under HostMutex. Coordinates are target pixels; the loader
// reports the pointer in client pixels.
D3D12ImGuiPanelBounds PanelBounds{};
std::atomic_bool PointerOverMenu{};
bool AwaitingFirstBounds{};
std::uint32_t OwnedMouseButtons{};
ImVec2 ClientToTarget{1.0F, 1.0F};
bool ClearImGuiFocus{};
Input::TextSessionHandle TextSession{Input::InvalidTextSessionHandle};
bool TextSessionRefusalLogged{};
bool CaretVisible{};
ImVec2 Caret{};
float CaretHeight{};
std::array<bool, 6> ShortcutKeysDown{};
// A MapSense text box is active, or a click in the panel may activate one in
// the next frames. D2RLoader keeps keys from the game only while a text session
// is open, so until then OnInput keeps them itself.
bool TextBoxActive{};
std::uint32_t PanelClickFrames{};
std::bitset<256U> OwnedKeys;

D3D12ImGuiHostStatus Status{};
constexpr std::uint32_t MaximumLoggedDeviceNotices = 40U;
std::uint32_t LoggedDeviceNotices{};
bool FirstFrameLogged{};

void LogWarning(const char* message) noexcept;
void LogInfo(const char* message) noexcept;

constexpr float MapSenseDefaultFontSize = 15.0F;
constexpr std::array SelectableMapSenseMenuScales{
    1.0F,
    1.25F,
    1.5F,
    1.75F,
    2.0F,
};
static constexpr ImWchar ExtendedLatinAndPunctuationRanges[]{
    0x0100, 0x024F, // Latin Extended A/B and IPA additions
    0x1E00, 0x1EFF, // Latin Extended Additional
    0x2000, 0x206F, // General punctuation, including typographic quotes
    0x20A0, 0x20CF, // Currency symbols
    0,
};
constexpr std::size_t MaximumMapSenseSystemFontBytes =
    64U * 1'024U * 1'024U;
std::vector<std::uint8_t> MapSenseBaseFontBytes;
std::vector<std::uint8_t> MapSenseJapaneseFontBytes;
std::vector<std::uint8_t> MapSenseKoreanFontBytes;
std::vector<std::uint8_t> MapSenseSimplifiedChineseFontBytes;
std::vector<std::uint8_t> MapSenseTraditionalChineseFontBytes;
std::wstring MapSenseAutomapFontPath;
std::wstring MapSenseAutomapSpritePath;
std::vector<std::uint8_t> MapSenseAutomapFontBytes;
struct MapSenseMenuFontEntry {
    float scale{};
    ImFont* font{};
    LocalizedFontProfile profile{};
};
std::array<MapSenseMenuFontEntry,
    (SelectableMapSenseMenuScales.size() + 1U)
        * LocalizedFontProfileCount> MapSenseMenuFonts{};
std::size_t MapSenseMenuFontCount{};
std::array<ImFont*, LocalizedFontProfileCount> MapSenseLabelFonts{};
LocalizedFontRangeStorage MapSenseFontRanges;
LocalizedFontProfile ActiveMapSenseFontProfile{};
ImFont* MapSenseAutomapFont{};
float MapSenseAutomaticMenuScale{1.0F};
float LastRenderedMapSenseMenuScale{};
D3D12ImGuiTextureView PrimeMhChestTextureView{};
D3D12ImGuiTextureView PrimeMhSuperChestTextureView{};
D3D12ImGuiTextureView AutomapSpriteTextureView{};

[[nodiscard]] auto LoadSystemFontFile(
        const char* filename,
        std::vector<std::uint8_t>& bytes) noexcept -> bool {
    bytes.clear();
    try {
        if (filename == nullptr || filename[0] == '\0') return false;
        std::array<wchar_t, 32'768U> windows{};
        const auto count = GetWindowsDirectoryW(windows.data(),
            static_cast<UINT>(windows.size()));
        if (count == 0U || count >= windows.size()) return false;
        const auto path = std::filesystem::path(windows.data()) / L"Fonts" / filename;
        std::ifstream input(path, std::ios::binary | std::ios::ate);
        if (!input) return false;
        const auto length = input.tellg();
        if (length <= 0
            || static_cast<std::uint64_t>(length)
                > MaximumMapSenseSystemFontBytes) {
            return false;
        }
        bytes.resize(static_cast<std::size_t>(length));
        input.seekg(0, std::ios::beg);
        input.read(
            reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
        if (!input || input.gcount()
                != static_cast<std::streamsize>(bytes.size())) {
            bytes.clear();
            return false;
        }
        return true;
    } catch (...) {
        bytes.clear();
        return false;
    }
}

[[nodiscard]] auto LoadAutomapFontFile(
        const std::wstring& path,
        std::vector<std::uint8_t>& bytes) noexcept -> bool {
    bytes.clear();
    if (path.empty()) return false;
    try {
        const std::filesystem::path fontPath(path);
        std::error_code error;
        if (!std::filesystem::is_regular_file(fontPath, error) || error)
            return false;
        std::ifstream input(fontPath, std::ios::binary | std::ios::ate);
        if (!input) return false;
        const auto length = input.tellg();
        if (length <= 0
            || static_cast<std::uint64_t>(length)
                > MaximumMapSenseSystemFontBytes) {
            return false;
        }
        bytes.resize(static_cast<std::size_t>(length));
        input.seekg(0, std::ios::beg);
        input.read(
            reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
        if (!input || input.gcount()
                != static_cast<std::streamsize>(bytes.size())) {
            bytes.clear();
            return false;
        }
        return true;
    } catch (...) {
        bytes.clear();
        return false;
    }
}

// Reads Exocet from the game's archives, for a game without a mod or a mod
// without the font. The archives are open once the renderer starts, not at
// plugin load. False, with the reason in `error`, when they do not give it.
[[nodiscard]] auto LoadGameAutomapFont(
        const D2RL::PluginContext* context,
        std::string& error) noexcept -> bool {
    try {
        if (!ReadGameFile(context,
                "data/hd/ui/fonts/exocetblizzardot-medium.otf",
                MaximumMapSenseSystemFontBytes,
                MapSenseAutomapFontBytes, error)) {
            return false;
        }
        LogInfo("MapSense: D2R Exocet font read from the game's archives.");
        return true;
    } catch (...) {
        MapSenseAutomapFontBytes.clear();
        // Short enough for the string's own buffer, so it cannot throw.
        error = "out of memory";
        return false;
    }
}

// Run before the render listener is registered. Renderer initialization runs in
// the render callback, so that path only consumes these immutable bytes. Its
// one read is Exocet from the archives, when the mod does not ship the font.
void PreloadLocalizedMapSenseFonts() noexcept {
    static_cast<void>(LoadAutomapFontFile(
        MapSenseAutomapFontPath,
        MapSenseAutomapFontBytes));
    static_cast<void>(LoadSystemFontFile(
        "segoeui.ttf",
        MapSenseBaseFontBytes));
    static_cast<void>(LoadSystemFontFile(
        "msgothic.ttc",
        MapSenseJapaneseFontBytes));
    static_cast<void>(LoadSystemFontFile(
        "malgun.ttf",
        MapSenseKoreanFontBytes));
    static_cast<void>(LoadSystemFontFile(
        "msyh.ttc",
        MapSenseSimplifiedChineseFontBytes));
    static_cast<void>(LoadSystemFontFile(
        "msjh.ttc",
        MapSenseTraditionalChineseFontBytes));
}

[[nodiscard]] auto AddSystemFont(
        ImFontAtlas& atlas,
        const std::vector<std::uint8_t>& bytes,
        const ImWchar* ranges,
        float pixelSize,
        bool merge) noexcept -> ImFont* {
    if (bytes.empty()
        || bytes.size()
            > static_cast<std::size_t>((std::numeric_limits<int>::max)())) {
        return nullptr;
    }
    ImFontConfig config{};
    config.MergeMode = merge;
    config.FontDataOwnedByAtlas = false;
    config.PixelSnapH = false;
    config.OversampleH = 2;
    config.OversampleV = 2;
    config.RasterizerDensity = 1.25F;
    return atlas.AddFontFromMemoryTTF(
        const_cast<std::uint8_t*>(bytes.data()),
        static_cast<int>(bytes.size()),
        pixelSize,
        &config,
        ranges);
}

// The context's default font. MapSense
// builds a separate locale-prioritized set when D2R's language becomes ready;
// it never replaces this default.
// No font is redistributed with the plugin.
[[nodiscard]] auto AddLocalizedMapSenseFont(
        ImFontAtlas& atlas,
        float pixelSize) noexcept
        -> ImFont* {
    // ImFontConfig retains GlyphRanges until the atlas is built later by the
    // renderer backend. Keep this generated range alive across that deferred
    // build instead of handing ImGui a pointer into a local ImVector.
    static ImVector<ImWchar> baseRanges;
    if (baseRanges.empty()) {
        ImFontGlyphRangesBuilder baseBuilder;
        baseBuilder.AddRanges(atlas.GetGlyphRangesDefault());
        baseBuilder.AddRanges(atlas.GetGlyphRangesGreek());
        baseBuilder.AddRanges(atlas.GetGlyphRangesCyrillic());
        baseBuilder.AddRanges(atlas.GetGlyphRangesVietnamese());
        baseBuilder.AddRanges(ExtendedLatinAndPunctuationRanges);
        baseBuilder.BuildRanges(&baseRanges);
    }

    ImFont* font = AddSystemFont(
        atlas,
        MapSenseBaseFontBytes,
        baseRanges.Data,
        pixelSize,
        false);
    if (font == nullptr) {
        ImFontConfig fallback{};
        fallback.SizePixels = pixelSize;
        font = atlas.AddFontDefault(&fallback);
    }
    if (font == nullptr) return nullptr;

    // Every merge targets the first font. ImGui skips duplicate codepoints and
    // only adds glyphs that the selected system font actually contains.
    static_cast<void>(AddSystemFont(
        atlas,
        MapSenseJapaneseFontBytes,
        atlas.GetGlyphRangesJapanese(),
        pixelSize,
        true));
    static_cast<void>(AddSystemFont(
        atlas,
        MapSenseKoreanFontBytes,
        atlas.GetGlyphRangesKorean(),
        pixelSize,
        true));
    static_cast<void>(AddSystemFont(
        atlas,
        MapSenseSimplifiedChineseFontBytes,
        atlas.GetGlyphRangesChineseFull(),
        pixelSize,
        true));
    static_cast<void>(AddSystemFont(
        atlas,
        MapSenseTraditionalChineseFontBytes,
        atlas.GetGlyphRangesChineseFull(),
        pixelSize,
        true));
    return font;
}

// The shared 15 px fallback retains broad D2R label coverage. The larger menu
// font needs only MapSense's own translated UI strings, otherwise a 4K context
// would duplicate every CJK glyph at twice the linear resolution.
[[nodiscard]] auto MapSenseFontSources() noexcept -> LocalizedFontSources {
    return {MapSenseBaseFontBytes, MapSenseJapaneseFontBytes,
        MapSenseKoreanFontBytes, MapSenseSimplifiedChineseFontBytes,
        MapSenseTraditionalChineseFontBytes};
}

[[nodiscard]] auto AddMapSenseMenuFont(
        ImFontAtlas& atlas,
        ImFont* defaultFont,
        float scale,
        LocalizedFontProfile profile) -> bool {
    for (std::size_t index = 0U;
            index < MapSenseMenuFontCount;
            ++index) {
        if (MapSenseMenuFonts[index].scale == scale
                && MapSenseMenuFonts[index].profile == profile) return true;
    }
    if (MapSenseMenuFontCount >= MapSenseMenuFonts.size()) return false;
    // Exocet draws the Western menu, so that menu never shares the label font.
    const bool exocet = profile == LocalizedFontProfile::Western
        && !MapSenseAutomapFontBytes.empty();
    auto* const font = scale == 1.0F && !exocet
        ? defaultFont
        : AddMapSenseLocalizedFont(atlas, MapSenseFontRanges, MapSenseFontSources(), profile,
            MapSenseDefaultFontSize * scale, true, MapSenseAutomapFontBytes);
    if (font == nullptr) return false;
    MapSenseMenuFonts[MapSenseMenuFontCount++] = {scale, font, profile};
    return true;
}

[[nodiscard]] auto AddMapSenseLanguageFonts(ImFontAtlas& atlas,
        LocalizedFontProfile profile, ImFont* sharedFont) -> bool {
    const auto index = static_cast<std::size_t>(profile);
    if (MapSenseLabelFonts[index] != nullptr) return true;
    auto* const labels = profile == LocalizedFontProfile::Western
        ? sharedFont : AddMapSenseLocalizedFont(atlas, MapSenseFontRanges, MapSenseFontSources(),
            profile, MapSenseDefaultFontSize, false);
    if (labels == nullptr) return false;
    for (const auto scale : SelectableMapSenseMenuScales) {
        if (!AddMapSenseMenuFont(atlas, labels, scale, profile)) return false;
    }
    if (!AddMapSenseMenuFont(atlas, labels, MapSenseAutomaticMenuScale, profile))
        return false;
    MapSenseLabelFonts[index] = labels;
    constexpr std::array<const char*, LocalizedFontProfileCount> profiles{
        "western", "jaJP", "koKR", "zhCN", "zhTW"};
    char message[192]{};
    std::snprintf(message, sizeof(message),
        "MapSense: locale-priority-r3 private font set ready for %s; missing-glyph-only fallback; shared font unchanged.",
        profiles[index]);
    LogInfo(message);
    if (profile != LocalizedFontProfile::Western
            && MapSenseFontSources()[index].empty()) {
        LogWarning("MapSense: the preferred language font is not installed; only missing glyphs use available system-font fallbacks.");
    }
    return true;
}

[[nodiscard]] auto ResolveActiveMapSenseMenuScale() noexcept -> float {
    auto scale = MapSenseAutomaticMenuScale;
    if (Callbacks.resolveMenuScale != nullptr) {
        scale = Callbacks.resolveMenuScale(
            MapSenseAutomaticMenuScale,
            Callbacks.userData);
    }
    if (!(scale >= 1.0F && scale <= 2.0F)) {
        return MapSenseAutomaticMenuScale;
    }
    for (std::size_t index = 0U;
            index < MapSenseMenuFontCount;
            ++index) {
        if (MapSenseMenuFonts[index].scale == scale
                && MapSenseMenuFonts[index].profile == ActiveMapSenseFontProfile)
            return scale;
    }
    return MapSenseAutomaticMenuScale;
}

[[nodiscard]] auto FindMapSenseMenuFont(float scale) noexcept -> ImFont* {
    for (std::size_t index = 0U;
            index < MapSenseMenuFontCount;
            ++index) {
        if (MapSenseMenuFonts[index].scale == scale
                && MapSenseMenuFonts[index].profile == ActiveMapSenseFontProfile) {
            return MapSenseMenuFonts[index].font;
        }
    }
    return nullptr;
}

void LogMapSenseMenuScaleSelection(float scale) noexcept {
    if (LastRenderedMapSenseMenuScale == scale) return;
    LastRenderedMapSenseMenuScale = scale;
    std::array<char, 128> message{};
    const int written = std::snprintf(
        message.data(),
        message.size(),
        "MapSense: settings menu selected scale %.3f; font rasterized at %.1f px.",
        static_cast<double>(scale),
        static_cast<double>(MapSenseDefaultFontSize * scale));
    if (written > 0) LogInfo(message.data());
}

// Exocet comes from the active mod package or from the game's own archives, so
// the plugin does not redistribute the font. It remains a separate atlas font:
// any label containing a glyph absent from Exocet keeps the fully localized
// Windows fallback above. The Western settings menu merges the same bytes.
[[nodiscard]] auto AddAutomapMapSenseFont(ImFontAtlas& atlas) noexcept
        -> ImFont* {
    if (MapSenseAutomapFontBytes.empty()) return nullptr;
    static constexpr ImWchar WesternAutomapRanges[]{
        0x0020, 0x00FF, // Basic Latin and Latin-1 Supplement
        0x0100, 0x024F, // Latin Extended A/B and IPA additions
        0x0370, 0x052F, // Greek, Coptic, Cyrillic and Cyrillic Supplement
        0x1E00, 0x1EFF, // Latin Extended Additional
        0x2000, 0x206F, // General punctuation
        0x20A0, 0x20CF, // Currency symbols
        0,
    };
    return AddSystemFont(
        atlas,
        MapSenseAutomapFontBytes,
        WesternAutomapRanges,
        MapSenseDefaultFontSize,
        false);
}

struct DecodedRgbaImage {
    UINT width{};
    UINT height{};
    std::vector<std::uint8_t> pixels{};
};

class ScopedComInitialization final {
public:
    ScopedComInitialization() noexcept
        : result_(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}

    ~ScopedComInitialization() {
        if (SUCCEEDED(result_)) CoUninitialize();
    }

    ScopedComInitialization(const ScopedComInitialization&) = delete;
    auto operator=(const ScopedComInitialization&)
        -> ScopedComInitialization& = delete;

    [[nodiscard]] auto ready() const noexcept -> bool {
        return SUCCEEDED(result_) || result_ == RPC_E_CHANGED_MODE;
    }

private:
    HRESULT result_{};
};

[[nodiscard]] auto DecodeEmbeddedBase64(
        std::string_view encoded,
        std::vector<std::uint8_t>& decoded) noexcept -> bool {
    decoded.clear();
    if (encoded.empty()
        || encoded.size() > static_cast<std::size_t>(MAXDWORD)) {
        return false;
    }
    DWORD decodedSize{};
    if (CryptStringToBinaryA(
            encoded.data(),
            static_cast<DWORD>(encoded.size()),
            CRYPT_STRING_BASE64,
            nullptr,
            &decodedSize,
            nullptr,
            nullptr) == FALSE
        || decodedSize == 0U
        || decodedSize > 1U * 1'024U * 1'024U) {
        return false;
    }
    try {
        decoded.resize(decodedSize);
    } catch (...) {
        return false;
    }
    if (CryptStringToBinaryA(
            encoded.data(),
            static_cast<DWORD>(encoded.size()),
            CRYPT_STRING_BASE64,
            decoded.data(),
            &decodedSize,
            nullptr,
            nullptr) == FALSE) {
        decoded.clear();
        return false;
    }
    decoded.resize(decodedSize);
    return true;
}

[[nodiscard]] auto DecodePrimeMhPng(
        std::string_view encoded,
        DecodedRgbaImage& image) noexcept -> bool {
    image = {};
    std::vector<std::uint8_t> pngBytes;
    if (!DecodeEmbeddedBase64(encoded, pngBytes)
        || pngBytes.size() > static_cast<std::size_t>(MAXDWORD)) {
        return false;
    }

    ScopedComInitialization com;
    if (!com.ready()) return false;

    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(CoCreateInstance(
            CLSID_WICImagingFactory,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&factory)))
        || FAILED(factory->CreateStream(&stream))
        || FAILED(stream->InitializeFromMemory(
            pngBytes.data(), static_cast<DWORD>(pngBytes.size())))
        || FAILED(factory->CreateDecoderFromStream(
            stream.Get(),
            nullptr,
            WICDecodeMetadataCacheOnLoad,
            &decoder))
        || FAILED(decoder->GetFrame(0U, &frame))
        || FAILED(factory->CreateFormatConverter(&converter))
        || FAILED(converter->Initialize(
            frame.Get(),
            GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0,
            WICBitmapPaletteTypeCustom))) {
        return false;
    }

    UINT width{};
    UINT height{};
    if (FAILED(converter->GetSize(&width, &height))
        || width == 0U
        || height == 0U
        || width > 512U
        || height > 512U
        || width > (std::numeric_limits<UINT>::max)() / 4U) {
        return false;
    }
    const UINT stride = width * 4U;
    if (height > (std::numeric_limits<UINT>::max)() / stride)
        return false;
    const UINT byteCount = stride * height;
    try {
        image.pixels.resize(byteCount);
    } catch (...) {
        return false;
    }
    if (FAILED(converter->CopyPixels(
            nullptr,
            stride,
            byteCount,
            image.pixels.data()))) {
        image = {};
        return false;
    }
    image.width = width;
    image.height = height;
    return true;
}

[[nodiscard]] auto RecordTextureUpload(
        ID3D12Device* device,
        ID3D12GraphicsCommandList* commandList,
        const DecodedRgbaImage& image,
        UINT descriptorIndex,
        ComPtr<ID3D12Resource>& texture,
        ComPtr<ID3D12Resource>& upload,
        D3D12ImGuiTextureView& view) noexcept -> bool {
    texture.Reset();
    upload.Reset();
    view = {};
    if (device == nullptr
        || commandList == nullptr
        || !SrvHeap
        || descriptorIndex >= MapSenseSrvDescriptorCount
        || image.width == 0U
        || image.height == 0U
        || image.pixels.size()
            != static_cast<std::size_t>(image.width) * image.height * 4U) {
        return false;
    }

    D3D12_HEAP_PROPERTIES defaultHeap{};
    defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
    defaultHeap.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    defaultHeap.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
    defaultHeap.CreationNodeMask = 1U;
    defaultHeap.VisibleNodeMask = 1U;

    D3D12_RESOURCE_DESC textureDesc{};
    textureDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    textureDesc.Width = image.width;
    textureDesc.Height = image.height;
    textureDesc.DepthOrArraySize = 1U;
    textureDesc.MipLevels = 1U;
    textureDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    textureDesc.SampleDesc.Count = 1U;
    textureDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    textureDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
    if (FAILED(device->CreateCommittedResource(
            &defaultHeap,
            D3D12_HEAP_FLAG_NONE,
            &textureDesc,
            D3D12_RESOURCE_STATE_COPY_DEST,
            nullptr,
            IID_PPV_ARGS(&texture)))) {
        return false;
    }

    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT rowCount{};
    UINT64 rowByteCount{};
    UINT64 uploadByteCount{};
    device->GetCopyableFootprints(
        &textureDesc,
        0U,
        1U,
        0U,
        &footprint,
        &rowCount,
        &rowByteCount,
        &uploadByteCount);
    const UINT sourceRowBytes = image.width * 4U;
    if (uploadByteCount == 0U
        || rowCount != image.height
        || rowByteCount < sourceRowBytes) {
        texture.Reset();
        return false;
    }

    D3D12_HEAP_PROPERTIES uploadHeap{};
    uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
    uploadHeap.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    uploadHeap.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
    uploadHeap.CreationNodeMask = 1U;
    uploadHeap.VisibleNodeMask = 1U;

    D3D12_RESOURCE_DESC uploadDesc{};
    uploadDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    uploadDesc.Width = uploadByteCount;
    uploadDesc.Height = 1U;
    uploadDesc.DepthOrArraySize = 1U;
    uploadDesc.MipLevels = 1U;
    uploadDesc.Format = DXGI_FORMAT_UNKNOWN;
    uploadDesc.SampleDesc.Count = 1U;
    uploadDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (FAILED(device->CreateCommittedResource(
            &uploadHeap,
            D3D12_HEAP_FLAG_NONE,
            &uploadDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr,
            IID_PPV_ARGS(&upload)))) {
        texture.Reset();
        return false;
    }

    void* mapped{};
    D3D12_RANGE noReadRange{0U, 0U};
    if (FAILED(upload->Map(0U, &noReadRange, &mapped)) || mapped == nullptr) {
        upload.Reset();
        texture.Reset();
        return false;
    }
    auto* const destination = static_cast<std::uint8_t*>(mapped)
        + footprint.Offset;
    for (UINT row = 0U; row < image.height; ++row) {
        std::memcpy(
            destination
                + static_cast<std::size_t>(row)
                    * footprint.Footprint.RowPitch,
            image.pixels.data()
                + static_cast<std::size_t>(row) * sourceRowBytes,
            sourceRowBytes);
    }
    D3D12_RANGE writtenRange{
        static_cast<SIZE_T>(footprint.Offset),
        static_cast<SIZE_T>(footprint.Offset + uploadByteCount),
    };
    upload->Unmap(0U, &writtenRange);

    D3D12_TEXTURE_COPY_LOCATION destinationLocation{};
    destinationLocation.pResource = texture.Get();
    destinationLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    destinationLocation.SubresourceIndex = 0U;
    D3D12_TEXTURE_COPY_LOCATION sourceLocation{};
    sourceLocation.pResource = upload.Get();
    sourceLocation.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    sourceLocation.PlacedFootprint = footprint;
    commandList->CopyTextureRegion(
        &destinationLocation,
        0U,
        0U,
        0U,
        &sourceLocation,
        nullptr);

    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    barrier.Transition.pResource = texture.Get();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    barrier.Transition.StateAfter =
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    commandList->ResourceBarrier(1U, &barrier);

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = textureDesc.Format;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Shader4ComponentMapping =
        D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Texture2D.MostDetailedMip = 0U;
    srvDesc.Texture2D.MipLevels = 1U;
    auto cpuHandle = SrvHeap->GetCPUDescriptorHandleForHeapStart();
    auto gpuHandle = SrvHeap->GetGPUDescriptorHandleForHeapStart();
    const UINT descriptorSize = device->GetDescriptorHandleIncrementSize(
        D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    cpuHandle.ptr += static_cast<SIZE_T>(descriptorIndex) * descriptorSize;
    gpuHandle.ptr += static_cast<UINT64>(descriptorIndex) * descriptorSize;
    device->CreateShaderResourceView(texture.Get(), &srvDesc, cpuHandle);
    view = D3D12ImGuiTextureView{
        .textureId = gpuHandle.ptr,
        .width = image.width,
        .height = image.height,
    };
    return true;
}
[[nodiscard]] auto LoadAutomapSpriteImage(
        DecodedRgbaImage& image) noexcept -> bool {
    image = {};
    if (MapSenseAutomapSpritePath.empty()) return false;
    try {
        std::ifstream input(
            std::filesystem::path{MapSenseAutomapSpritePath},
            std::ios::binary | std::ios::ate);
        if (!input) return false;
        const auto size = input.tellg();
        if (size != static_cast<std::streamoff>(
                AutomapSpritePackageBytes)) {
            return false;
        }
        std::vector<std::uint8_t> bytes(
            static_cast<std::size_t>(size));
        input.seekg(0, std::ios::beg);
        input.read(
            reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
        if (!input || input.peek() != std::char_traits<char>::eof()) {
            return false;
        }
        AutomapSpriteRgbaAtlas atlas;
        if (!ParseAutomapSpritePackage(bytes, atlas)) return false;
        if (atlas.width > (std::numeric_limits<UINT>::max)()
            || atlas.height > (std::numeric_limits<UINT>::max)()) {
            return false;
        }
        image.width = static_cast<UINT>(atlas.width);
        image.height = static_cast<UINT>(atlas.height);
        image.pixels = std::move(atlas.pixels);
        return true;
    } catch (...) {
        image = {};
        return false;
    }
}

void LogInfo(const char* message) noexcept {
    if (const auto logger = InfoLogger.load(std::memory_order_acquire))
        logger(message);
}

void LogWarning(const char* message) noexcept {
    if (const auto logger = WarningLogger.load(std::memory_order_acquire))
        logger(message);
}

auto FeedMouseButtonLocked(std::uint32_t button, bool down) noexcept -> void {
    if (ImGuiContextCreated && button >= 1U && button <= 5U)
        ImGui::GetIO().AddMouseButtonEvent(static_cast<int>(button) - 1, down);
}

// The loader keeps the ownership of a consumed press until its release, so the
// game never sees that release even when the menu closed in between.
void CancelOwnedMouseButtonsLocked() noexcept {
    for (std::uint32_t button = 1U; button <= 5U; ++button) {
        if ((OwnedMouseButtons & (1U << button)) != 0U)
            FeedMouseButtonLocked(button, false);
    }
    OwnedMouseButtons = 0U;
}

void FeedModifiersLocked(std::uint32_t modifiers) noexcept {
    const auto held = [modifiers](Input::ModifierState left,
            Input::ModifierState right) noexcept {
        return (modifiers & (static_cast<std::uint32_t>(left)
            | static_cast<std::uint32_t>(right))) != 0U;
    };
    auto& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Ctrl, held(Input::ModifierState::LeftControl,
        Input::ModifierState::RightControl));
    io.AddKeyEvent(ImGuiMod_Shift, held(Input::ModifierState::LeftShift,
        Input::ModifierState::RightShift));
    io.AddKeyEvent(ImGuiMod_Alt, held(Input::ModifierState::LeftAlt,
        Input::ModifierState::RightAlt));
}

auto PointInsidePanelLocked(ImVec2 point) noexcept -> bool {
    if (!RendererInitialized || State != DeviceState::Ready
        || !MenuOpen.load(std::memory_order_acquire)) return false;
    if (AwaitingFirstBounds) return true;
    return PanelBounds.visible
        && point.x >= PanelBounds.left && point.x < PanelBounds.right
        && point.y >= PanelBounds.top && point.y < PanelBounds.bottom;
}

// Keys typed into a MapSense box must not reach the game's hotkeys, also when
// no text session is open: before its first frame, after a focus loss, or when
// D2RLoader refused it.
auto OnKeyLocked(const Input::InputEvent& event) noexcept
        -> Input::InputEventResult {
    using Kind = Input::InputEventKind;
    constexpr auto Native = Input::InputEventResult::Native;
    constexpr auto Consume = Input::InputEventResult::Consume;
    if (event.kind == Kind::Cancel) {
        OwnedKeys.reset();
        return Native;
    }
    if (event.code >= OwnedKeys.size()) return Native;
    if (event.kind == Kind::Up) {
        if (!OwnedKeys.test(event.code)) return Native;
        OwnedKeys.reset(event.code);
        return Consume;
    }
    if (event.kind != Kind::Down
        || !MenuOpen.load(std::memory_order_acquire) || !RendererInitialized
        || TextSession != Input::InvalidTextSessionHandle
        || (!TextBoxActive && PanelClickFrames == 0U)) return Native;
    if (event.code == VK_TAB || event.code == VK_ESCAPE) {
        // Both leave the box and keep their meaning in the game.
        ClearImGuiFocus = true;
        TextBoxActive = false;
        PanelClickFrames = 0U;
        return Native;
    }
    OwnedKeys.set(event.code);
    return Consume;
}

auto __cdecl OnInput(const D2RL::PluginContext*, Input::InputEvent* event,
        void*) noexcept -> Input::InputEventResult {
    using Kind = Input::InputEventKind;
    constexpr auto Native = Input::InputEventResult::Native;
    if (event == nullptr || event->structSize < Input::InputEventSize)
        return Native;
    std::scoped_lock lock(HostMutex);
    if (!Configured) return Native;

    if (event->device == Input::InputDevice::Keyboard) {
        // Tab toggles the native automap and Escape opens the pause menu.
        // MapSense drops its own automap pixels first and never keeps the key.
        if (event->kind == Kind::Down
            && (event->code == VK_TAB || event->code == VK_ESCAPE)
            && Callbacks.ownedOverlayDismissal != nullptr) {
            Callbacks.ownedOverlayDismissal(event->code == VK_ESCAPE
                    && TextSession == Input::InvalidTextSessionHandle,
                Callbacks.userData);
        }
        return OnKeyLocked(*event);
    }
    if (event->kind == Kind::Cancel) {
        CancelOwnedMouseButtonsLocked();
        return Native;
    }

    const bool open = MenuOpen.load(std::memory_order_acquire)
        && RendererInitialized;
    if (!open && OwnedMouseButtons == 0U) return Native;
    const ImVec2 point{
        static_cast<float>(event->pointerX) * ClientToTarget.x,
        static_cast<float>(event->pointerY) * ClientToTarget.y};
    if (ImGuiContextCreated) ImGui::GetIO().AddMousePosEvent(point.x, point.y);
    const bool owned = OwnedMouseButtons != 0U
        || PointInsidePanelLocked(point);
    const auto result = owned ? Input::InputEventResult::Consume : Native;

    switch (event->kind) {
    case Kind::Down:
        if (!owned && (TextBoxActive
                || TextSession != Input::InvalidTextSessionHandle)) {
            // A click in the world leaves the text box, so the game gets its
            // keys back.
            ClearImGuiFocus = true;
            TextBoxActive = false;
        }
        if (!owned || event->code < 1U || event->code > 5U) return Native;
        OwnedMouseButtons |= 1U << event->code;
        FeedModifiersLocked(event->modifiers);
        FeedMouseButtonLocked(event->code, true);
        // ImGui reports an active box one frame after it handles the click.
        PanelClickFrames = 3U;
        ++Status.menuClicks;
        return result;
    case Kind::Up:
        if (event->code > 5U
            || (OwnedMouseButtons & (1U << event->code)) == 0U) return Native;
        OwnedMouseButtons &= ~(1U << event->code);
        FeedMouseButtonLocked(event->code, false);
        return Input::InputEventResult::Consume;
    case Kind::Wheel:
        if (!owned) return Native;
        ImGui::GetIO().AddMouseWheelEvent(
            0.0F, static_cast<float>(event->wheelSteps));
        ++Status.menuWheels;
        return result;
    case Kind::Move:
        return result;
    default:
        return Native;
    }
}

// Runs after every other listener of the same stage, so it counts exactly the
// presses that MapSense let through to the game. `mapsense status` prints them.
auto __cdecl OnForwardedInput(const D2RL::PluginContext*,
        Input::InputEvent* event, void*) noexcept -> Input::InputEventResult {
    if (event != nullptr && event->structSize >= Input::InputEventSize) {
        std::scoped_lock lock(HostMutex);
        if (event->kind == Input::InputEventKind::Wheel) {
            ++Status.gameWheels;
        } else if (event->kind == Input::InputEventKind::Down) {
            if (event->device == Input::InputDevice::Mouse) ++Status.gameClicks;
            else if (event->code == VK_TAB) ++Status.gameTabs;
            else if (event->code == VK_ESCAPE) ++Status.gameEscapes;
            else ++Status.gameKeys;
        }
    }
    return Input::InputEventResult::Native;
}

void __cdecl OnWindow(const D2RL::PluginContext*,
        const Input::WindowEvent* event, void*) noexcept {
    if (event == nullptr || event->structSize < Input::WindowEventSize) return;
    const auto changed = [event](Input::WindowChange change) noexcept {
        return (event->changes & static_cast<std::uint32_t>(change)) != 0U;
    };
    std::scoped_lock lock(HostMutex);
    if (changed(Input::WindowChange::FocusLost)
        || changed(Input::WindowChange::Minimized)) {
        ++Status.focusLosses;
        CancelOwnedMouseButtonsLocked();
        OwnedKeys.reset();
        // An active text box stays active. Dropping it here would turn the next
        // keys into game hotkeys while the player still sees the box in use.
        if (ImGuiContextCreated) ImGui::GetIO().AddFocusEvent(false);
    } else if (changed(Input::WindowChange::FocusGained)
        && ImGuiContextCreated) {
        ImGui::GetIO().AddFocusEvent(true);
    }
}

[[nodiscard]] constexpr auto EditKeyToImGui(std::uint32_t key) noexcept
        -> ImGuiKey {
    switch (key) {
    case VK_BACK: return ImGuiKey_Backspace;
    case VK_DELETE: return ImGuiKey_Delete;
    case VK_LEFT: return ImGuiKey_LeftArrow;
    case VK_RIGHT: return ImGuiKey_RightArrow;
    case VK_UP: return ImGuiKey_UpArrow;
    case VK_DOWN: return ImGuiKey_DownArrow;
    case VK_HOME: return ImGuiKey_Home;
    case VK_END: return ImGuiKey_End;
    case VK_RETURN: return ImGuiKey_Enter;
    case VK_ESCAPE: return ImGuiKey_Escape;
    default: return ImGuiKey_None;
    }
}

void __cdecl OnText(const D2RL::PluginContext*, const Input::TextEvent* event,
        void*) noexcept {
    if (event == nullptr || event->structSize < Input::TextEventSize) return;
    std::scoped_lock lock(HostMutex);
    if (event->kind == Input::TextEventKind::Ended) {
        TextSession = Input::InvalidTextSessionHandle;
        // After a focus loss the box stays active, and the render callback opens
        // a new session when the focus is back.
        if (event->endReason != Input::TextSessionEndReason::FocusLost)
            ClearImGuiFocus = true;
        return;
    }
    if (!ImGuiContextCreated) return;
    auto& io = ImGui::GetIO();
    if (event->kind == Input::TextEventKind::Character) {
        if (event->codePoint < 0x20U || event->codePoint == 0x7FU) return;
        io.AddInputCharacter(event->codePoint);
        ++Status.menuCharacters;
    } else if (event->kind == Input::TextEventKind::EditKey) {
        if (event->virtualKey == VK_TAB) {
            // D2RLoader keeps every key from the game while a session is open.
            // Leaving the box ends it, so the next Tab opens the automap.
            ClearImGuiFocus = true;
            return;
        }
        const auto key = EditKeyToImGui(event->virtualKey);
        if (key == ImGuiKey_None) return;
        FeedModifiersLocked(event->modifiers);
        io.AddKeyEvent(key, true);
        io.AddKeyEvent(key, false);
        ++Status.menuEditKeys;
    }
}

// A text session sends characters and edit keys, but no modifier release and
// not Ctrl+A, C, V, X, Y or Z. Those come from the key state once per frame.
void FeedTextShortcutsLocked() noexcept {
    constexpr std::array<std::pair<std::uint32_t, ImGuiKey>, 6> Keys{{
        {'A', ImGuiKey_A}, {'C', ImGuiKey_C}, {'V', ImGuiKey_V},
        {'X', ImGuiKey_X}, {'Y', ImGuiKey_Y}, {'Z', ImGuiKey_Z}}};
    Input::InputState state{};
    state.structSize = Input::InputStateSize;
    const bool known = MenuOpen.load(std::memory_order_acquire)
        && InputApi->getInputState(Callbacks.context, &state)
            == Input::Result::Success;
    const auto held = [&](std::uint32_t any, std::uint32_t left,
            std::uint32_t right) {
        return known && (Input::IsKeyHeld(state, any)
            || Input::IsKeyHeld(state, left)
            || Input::IsKeyHeld(state, right));
    };
    const bool controlHeld = held(VK_CONTROL, VK_LCONTROL, VK_RCONTROL);
    const bool altHeld = held(VK_MENU, VK_LMENU, VK_RMENU);
    auto& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Ctrl, controlHeld);
    io.AddKeyEvent(ImGuiMod_Shift, held(VK_SHIFT, VK_LSHIFT, VK_RSHIFT));
    io.AddKeyEvent(ImGuiMod_Alt, altHeld);
    // AltGr reports Ctrl and Alt together and types a character.
    const bool control = controlHeld && !altHeld
        && TextSession != Input::InvalidTextSessionHandle;
    for (std::size_t index = 0U; index < Keys.size(); ++index) {
        const bool down = control && Input::IsKeyHeld(state, Keys[index].first);
        if (down == ShortcutKeysDown[index]) continue;
        ShortcutKeysDown[index] = down;
        io.AddKeyEvent(Keys[index].second, down);
        if (down) ++Status.menuShortcuts;
    }
}

void EndTextSessionLocked() noexcept {
    if (TextSession == Input::InvalidTextSessionHandle) return;
    static_cast<void>(InputApi->endTextSession(Callbacks.context, TextSession));
    TextSession = Input::InvalidTextSessionHandle;
}

// Runs in the render callback, which is on the SDK UI thread as these calls
// require. A game text box or another plugin keeps the keys while it has them.
void UpdateTextSessionLocked(bool wanted) noexcept {
    if (!wanted) {
        EndTextSessionLocked();
        return;
    }
    if (TextSession == Input::InvalidTextSessionHandle) {
        const Input::TextSessionRegistration registration{
            .structSize = Input::TextSessionRegistrationSize,
            .callback = OnText};
        const auto result = InputApi->beginTextSession(
            Callbacks.context, &registration, &TextSession);
        if (result != Input::Result::Success) {
            TextSession = Input::InvalidTextSessionHandle;
            if (!std::exchange(TextSessionRefusalLogged, true)) {
                char message[128]{};
                std::snprintf(message, sizeof(message),
                    "MapSense: the text box could not take the keyboard (result %u).",
                    static_cast<unsigned>(result));
                LogWarning(message);
            }
            return;
        }
        ++Status.textSessions;
    }
    if (!CaretVisible || ClientToTarget.x <= 0.0F || ClientToTarget.y <= 0.0F)
        return;
    const Input::WindowRect rect{
        static_cast<std::int32_t>(Caret.x / ClientToTarget.x),
        static_cast<std::int32_t>(Caret.y / ClientToTarget.y),
        1,
        static_cast<std::int32_t>(CaretHeight / ClientToTarget.y)};
    static_cast<void>(InputApi->setTextSessionRect(
        Callbacks.context, TextSession, &rect));
}

void StoreCaret(ImGuiContext*, ImGuiViewport*, ImGuiPlatformImeData* data) {
    CaretVisible = data->WantVisible;
    Caret = data->InputPos;
    CaretHeight = data->InputLineHeight;
}

[[nodiscard]] auto CreateBackendLocked() noexcept -> bool {
    if (NextFontDescriptor >= FontSrvDescriptorCount) return false;
    auto cpu = SrvHeap->GetCPUDescriptorHandleForHeapStart();
    auto gpu = SrvHeap->GetGPUDescriptorHandleForHeapStart();
    const auto offset = (FirstFontSrvDescriptorIndex + NextFontDescriptor)
        * Device.device->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    cpu.ptr += offset;
    gpu.ptr += offset;
    if (!ImGui_ImplDX12_Init(Device.device,
            static_cast<int>(Device.backBufferCount + OverlayExtraFrames),
            static_cast<DXGI_FORMAT>(Device.format), SrvHeap.Get(), cpu, gpu)) {
        return false;
    }
    ++NextFontDescriptor;
    if (!ImGui_ImplDX12_CreateDeviceObjects()) return false;
    Built = Device;
    return true;
}

void ReleaseRetiredBackendsLocked() noexcept {
    if (RetiredBackends.empty()) return;
    auto& io = ImGui::GetIO();
    auto* const live = io.BackendRendererUserData;
    const auto* const name = io.BackendRendererName;
    const auto flags = io.BackendFlags;
    const auto texture = io.Fonts->TexID;
    for (auto* const retired : RetiredBackends) {
        io.BackendRendererUserData = retired;
        ImGui_ImplDX12_Shutdown();
    }
    RetiredBackends.clear();
    io.BackendRendererUserData = live;
    io.BackendRendererName = name;
    io.BackendFlags = flags;
    io.Fonts->SetTexID(texture);
}

// Uploads the font atlas again after a font was added. Dear ImGui's backend
// would release objects that the GPU can still read, and the SDK has no way to
// ask for GPU completion. So the old backend instance is kept whole until a
// notice with GpuIdle and a new one takes its place.
[[nodiscard]] auto RebuildBackendLocked() noexcept -> bool {
    if (NextFontDescriptor >= FontSrvDescriptorCount) return false;
    auto& io = ImGui::GetIO();
    try {
        RetiredBackends.push_back(io.BackendRendererUserData);
    } catch (...) {
        return false;
    }
    io.BackendRendererUserData = nullptr;
    ++Status.backendRebuilds;
    return CreateBackendLocked();
}

// Only valid while GpuProvenIdle, or before anything was recorded.
void ReleaseRendererLocked() noexcept {
    RendererInitialized = false;
    if (ImGuiContextCreated) {
        ReleaseRetiredBackendsLocked();
        if (ImGui::GetIO().BackendRendererUserData != nullptr)
            ImGui_ImplDX12_Shutdown();
        ImGui::DestroyContext();
        ImGuiContextCreated = false;
    }
    MapSenseMenuFonts = {};
    MapSenseMenuFontCount = 0U;
    MapSenseLabelFonts = {};
    MapSenseFontRanges.ranges.clear();
    ActiveMapSenseFontProfile = LocalizedFontProfile::Western;
    MapSenseAutomapFont = nullptr;
    MapSenseAutomaticMenuScale = 1.0F;
    LastRenderedMapSenseMenuScale = 0.0F;
    PrimeMhChestTextureView = {};
    PrimeMhSuperChestTextureView = {};
    AutomapSpriteTextureView = {};
    *ProcessRendererStorage = {};
    NextFontDescriptor = 0U;
    Built = {};
    LastFrameTime = {};
    OwnedMouseButtons = 0U;
    ShortcutKeysDown = {};
    TextBoxActive = false;
    PanelClickFrames = 0U;
    OwnedKeys.reset();
    CaretVisible = false;
    PanelBounds = {};
    AwaitingFirstBounds = MenuOpen.load(std::memory_order_acquire);
}

auto FailRendererInitialization(std::uint32_t stage,
        const char* message) noexcept -> bool {
    ++Status.rendererInitFailures;
    Status.lastInitFailureStage = stage;
    LogWarning(message);
    RendererFailed = true;
    if (GpuProvenIdle) ReleaseRendererLocked();
    return false;
}

void InitializeTexturesLocked(ID3D12GraphicsCommandList* commandList) noexcept {
    DecodedRgbaImage chest;
    DecodedRgbaImage superChest;
    if (DecodePrimeMhPng(PrimeMhChestPngBase64, chest)
        && DecodePrimeMhPng(PrimeMhSuperChestPngBase64, superChest)
        && chest.width == 58U && chest.height == 50U
        && superChest.width == 69U && superChest.height == 110U
        && RecordTextureUpload(Device.device, commandList, chest,
            PrimeMhChestSrvDescriptorIndex, PrimeMhChestTexture,
            TextureUploads[0], PrimeMhChestTextureView)
        && RecordTextureUpload(Device.device, commandList, superChest,
            PrimeMhSuperChestSrvDescriptorIndex, PrimeMhSuperChestTexture,
            TextureUploads[1], PrimeMhSuperChestTextureView)) {
        LogInfo("MapSense: exact PrimeMH chest and special-chest textures are ready.");
    } else {
        PrimeMhChestTextureView = {};
        PrimeMhSuperChestTextureView = {};
        LogWarning("MapSense: PrimeMH chest textures could not be initialized; chest markers use the procedural fallback.");
    }

    if (MapSenseAutomapSpritePath.empty()) return;
    DecodedRgbaImage sprites;
    if (LoadAutomapSpriteImage(sprites)
        && sprites.width == AutomapSpriteIndexAtlasWidth
        && sprites.height == AutomapSpriteRgbaAtlasHeight
        && RecordTextureUpload(Device.device, commandList, sprites,
            AutomapSpriteSrvDescriptorIndex, AutomapSpriteTexture,
            TextureUploads[2], AutomapSpriteTextureView)) {
        LogInfo("MapSense: exact automap sprite atlas is ready for the generated map underlay.");
    } else {
        LogWarning("MapSense: automap sprite atlas is unavailable or invalid; the generated map underlay remains fail-closed.");
    }
}

[[nodiscard]] auto HashFontAtlasPixels(
        const unsigned char* pixels, std::size_t size) noexcept -> std::uint64_t {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    std::size_t offset = 0U;
    for (; offset + sizeof(std::uint64_t) <= size; offset += sizeof(std::uint64_t)) {
        std::uint64_t word{};
        std::memcpy(&word, pixels + offset, sizeof(word));
        hash = (hash ^ word) * 0x100000001b3ULL;
    }
    for (; offset < size; ++offset)
        hash = (hash ^ pixels[offset]) * 0x100000001b3ULL;
    return hash;
}

void LogRendererInitTiming(
        const char* trigger,
        std::chrono::steady_clock::time_point started) noexcept {
    const auto elapsedMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - started).count();
    const auto& atlas = *ImGui::GetIO().Fonts;
    int glyphs = 0;
    for (const auto* font : atlas.Fonts) glyphs += font->Glyphs.Size;
    const auto bytes = atlas.TexPixelsRGBA32 == nullptr ? std::size_t{0}
        : static_cast<std::size_t>(atlas.TexWidth)
            * static_cast<std::size_t>(atlas.TexHeight) * 4U;
    const auto hash = bytes == 0U ? 0ULL
        : HashFontAtlasPixels(reinterpret_cast<const unsigned char*>(
            atlas.TexPixelsRGBA32), bytes);
    char message[256]{};
    const int written = std::snprintf(message, sizeof(message),
        "MapSense: renderer initialization took %.1f ms (trigger=%s); font atlas %dx%d, %d fonts, %d glyphs, rgba-fnv64=%016llX.",
        elapsedMs, trigger != nullptr ? trigger : "unknown",
        atlas.TexWidth, atlas.TexHeight, atlas.Fonts.Size, glyphs,
        static_cast<unsigned long long>(hash));
    if (written > 0) LogInfo(message);
}

[[nodiscard]] constexpr auto WarmInitTriggerName(std::uint8_t reason) noexcept
        -> const char* {
    switch (static_cast<D3D12ImGuiWarmInitReason>(reason)) {
        case D3D12ImGuiWarmInitReason::GameJoined: return "warm-game-joined";
        case D3D12ImGuiWarmInitReason::LanguageReady: return "warm-language-ready";
        case D3D12ImGuiWarmInitReason::ResizeBuffers: return "warm-resize-buffers";
    }
    return "warm";
}

[[nodiscard]] auto InitializeRendererLocked(
        const Graphics::RenderFrame& frame, const char* trigger) noexcept
        -> bool {
    ++Status.rendererInitAttempts;
    const auto initStarted = std::chrono::steady_clock::now();
    try {
        const D3D12_DESCRIPTOR_HEAP_DESC srvDesc{
            .Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
            .NumDescriptors = MapSenseSrvDescriptorCount,
            .Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE};
        if (FAILED(Device.device->CreateDescriptorHeap(
                &srvDesc, IID_PPV_ARGS(&SrvHeap)))) {
            return FailRendererInitialization(1,
                "MapSense: renderer initialization failed at SRV heap creation.");
        }
        static_cast<void>(SrvHeap->SetName(L"RuffnecKk MapSense SRV heap"));

        IMGUI_CHECKVERSION();
        if (ImGui::CreateContext() == nullptr) {
            return FailRendererInitialization(2,
                "MapSense: renderer initialization failed at ImGui context creation.");
        }
        ImGuiContextCreated = true;
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
        // D2R remains the sole cursor owner.
        io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
        ImGui::GetPlatformIO().Platform_SetImeDataFn = StoreCaret;
        std::string automapFontError = "unusable font file";
        if (MapSenseAutomapFontBytes.empty()) {
            static_cast<void>(
                LoadGameAutomapFont(Callbacks.context, automapFontError));
        }
        auto* const sharedFont =
            AddLocalizedMapSenseFont(*io.Fonts, MapSenseDefaultFontSize);
        if (sharedFont == nullptr) {
            return FailRendererInitialization(3,
                "MapSense: renderer initialization failed while adding its localized font atlas.");
        }
        io.FontDefault = sharedFont;
        MapSenseAutomaticMenuScale = ComputeMapSenseMenuScale(Device.height);
        ActiveMapSenseFontProfile =
            ResolveLocalizedFontProfile(CurrentUiLanguage());
        if (!AddMapSenseLanguageFonts(*io.Fonts,
                ActiveMapSenseFontProfile, sharedFont)) {
            return FailRendererInitialization(3,
                "MapSense: renderer initialization failed while adding its selectable settings-menu fonts.");
        }
        MapSenseAutomapFont = AddAutomapMapSenseFont(*io.Fonts);
        if (MapSenseAutomapFont == nullptr) {
            LogWarning(("MapSense: D2R Exocet font could not be loaded ("
                + automapFontError
                + "); automap labels use the localized system fallback.").c_str());
        } else {
            LogInfo("MapSense: automap labels use D2R's Exocet font.");
        }
        ImGui::StyleColorsDark();
        if (!CreateBackendLocked()) {
            return FailRendererInitialization(4,
                "MapSense: renderer initialization failed at ImGui DirectX 12 startup.");
        }
        // From here the frame's command list refers to our objects.
        GpuProvenIdle = false;
        InitializeTexturesLocked(frame.commandList);
        RendererInitialized = true;
        char message[192]{};
        std::snprintf(message, sizeof(message),
            "MapSense: settings menu automatic scale %.3f for the %ux%u back buffer; %zu selectable font sizes are ready.",
            static_cast<double>(MapSenseAutomaticMenuScale),
            Device.width, Device.height, MapSenseMenuFontCount);
        LogInfo(message);
        LogRendererInitTiming(trigger, initStarted);
        return true;
    } catch (...) {
        return FailRendererInitialization(5,
            "MapSense: renderer initialization failed with an unexpected exception.");
    }
}

// D2R's language can become ready after the renderer. Existing ImFont objects
// and io.FontDefault stay intact.
[[nodiscard]] auto EnsureMapSenseLanguageFontsLocked() noexcept -> bool {
    const auto language = CurrentUiLanguage();
    const auto profile = ResolveLocalizedFontProfile(language);
    if (profile == ActiveMapSenseFontProfile) return true;
    if (MapSenseLabelFonts[static_cast<std::size_t>(profile)] == nullptr) {
        auto ready = false;
        try {
            auto& io = ImGui::GetIO();
            ready = AddMapSenseLanguageFonts(*io.Fonts, profile, io.FontDefault)
                && RebuildBackendLocked();
        } catch (...) {
            ready = false;
        }
        if (!ready) {
            RendererInitialized = false;
            RendererFailed = true;
            LogWarning("MapSense: localized font upload failed; overlay drawing stopped safely.");
            return false;
        }
    }
    ActiveMapSenseFontProfile = profile;
    const auto code = UiLanguageCode(language);
    char message[160]{};
    std::snprintf(message, sizeof(message),
        "MapSense: private menu/label font priority switched to %.*s; shared client font unchanged.",
        static_cast<int>(code.size()), code.data());
    LogInfo(message);
    return true;
}

void RenderPanelFrameLocked(const Graphics::RenderFrame& frame,
        const Input::GameWindowInfo& window) noexcept {
    const auto now = std::chrono::steady_clock::now();
    const float deltaSeconds = LastFrameTime.time_since_epoch().count() == 0
        ? 0.0F
        : std::chrono::duration<float>(now - LastFrameTime).count();
    LastFrameTime = now;

    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(static_cast<float>(frame.width),
        static_cast<float>(frame.height));
    io.DeltaTime = deltaSeconds > 0.0F && deltaSeconds <= 0.1F
        ? deltaSeconds
        : (1.0F / 60.0F);
    if (std::exchange(ClearImGuiFocus, false)) {
        io.ClearInputKeys();
        ImGui::SetWindowFocus(nullptr);
    }
    FeedTextShortcutsLocked();
    ImGui_ImplDX12_NewFrame();
    ImGui::NewFrame();

    D3D12ImGuiPanelBounds bounds{};
    bool open = MenuOpen.load(std::memory_order_acquire);
    if (open && Callbacks.drawPanel) {
        const auto menuScale = ResolveActiveMapSenseMenuScale();
        auto* const menuFont = FindMapSenseMenuFont(menuScale);
        if (menuFont != nullptr) ImGui::PushFont(menuFont);
        bounds = Callbacks.drawPanel(&open, menuScale, Callbacks.userData);
        if (menuFont != nullptr) ImGui::PopFont();
        LogMapSenseMenuScaleSelection(menuScale);
    }
    if (!open) bounds = {};
    MenuOpen.store(open, std::memory_order_release);
    PanelBounds = bounds;
    PointerOverMenu.store(open && bounds.visible
        && io.MousePos.x >= bounds.left && io.MousePos.x < bounds.right
        && io.MousePos.y >= bounds.top && io.MousePos.y < bounds.bottom,
        std::memory_order_release);
    AwaitingFirstBounds = false;
    const bool focused = (window.flags & static_cast<std::uint32_t>(
        Input::GameWindowFlags::Focused)) != 0U;
    TextBoxActive = open && io.WantTextInput;
    if (PanelClickFrames != 0U) --PanelClickFrames;
    const bool wantsText = focused && TextBoxActive;

    if (Callbacks.drawOwnedOverlay != nullptr)
        Callbacks.drawOwnedOverlay(Callbacks.userData);

    ImGui::Render();
    UpdateTextSessionLocked(wantsText);
    auto* const drawData = ImGui::GetDrawData();
    if (drawData == nullptr
        || !ShouldSubmitD3D12DrawData(
            drawData->CmdListsCount, drawData->TotalVtxCount)) {
        return;
    }
    GpuProvenIdle = false;
    ID3D12DescriptorHeap* const heaps[]{SrvHeap.Get()};
    frame.commandList->SetDescriptorHeaps(1U, heaps);
    ImGui_ImplDX12_RenderDrawData(drawData, frame.commandList);
    ++Status.renderedFrames;
    if (!std::exchange(FirstFrameLogged, true)) {
        char message[192]{};
        std::snprintf(message, sizeof(message),
            "MapSense: first overlay frame recorded into the loader's command list; target=%ux%u format=%u client=%dx%d buffers=%u.",
            frame.width, frame.height, frame.format, window.clientWidth,
            window.clientHeight, Device.backBufferCount);
        LogInfo(message);
    }
}

void __cdecl OnRender(const D2RL::PluginContext*,
        const Graphics::RenderFrame* frame, void*) noexcept {
    if (frame == nullptr || frame->structSize < Graphics::RenderFrameSize)
        return;
    std::scoped_lock lock(HostMutex);
    if (!Configured) return;
    ++Status.renderCallbacks;

    const bool wantsFrame = MenuOpen.load(std::memory_order_acquire)
        || OwnedMouseButtons != 0U
        || (Callbacks.wantsOwnedOverlay != nullptr
            && Callbacks.wantsOwnedOverlay(Callbacks.userData));
    const bool warm = WarmRequestPending.load(std::memory_order_acquire);
    if (!wantsFrame && !warm) {
        EndTextSessionLocked();
        return;
    }

    Input::GameWindowInfo window{};
    window.structSize = Input::GameWindowInfoSize;
    if (State != DeviceState::Ready || RendererFailed
        || frame->commandList == nullptr || frame->format != Device.format
        || frame->width == 0U || frame->height == 0U
        || InputApi->getGameWindowInfo(Callbacks.context, &window)
            != Input::Result::Success
        || window.clientWidth <= 0 || window.clientHeight <= 0
        || (window.flags & static_cast<std::uint32_t>(
            Input::GameWindowFlags::Minimized)) != 0U) {
        ++Status.framesSkipped;
        // A menu that is not drawn owns no input.
        AwaitingFirstBounds = false;
        PanelBounds = {};
        EndTextSessionLocked();
        return;
    }
    PublishedGameWindow.store(reinterpret_cast<HWND>(window.window),
        std::memory_order_release);
    ClientToTarget = {
        static_cast<float>(frame->width)
            / static_cast<float>(window.clientWidth),
        static_cast<float>(frame->height)
            / static_cast<float>(window.clientHeight)};

    // One attempt per warm request; the first wanted frame also builds.
    WarmRequestPending.store(false, std::memory_order_release);
    if (!RendererInitialized && !InitializeRendererLocked(*frame, wantsFrame
            ? "overlay-frame"
            : WarmInitTriggerName(
                WarmRequestReason.load(std::memory_order_acquire)))) {
        return;
    }
    if (!EnsureMapSenseLanguageFontsLocked()) return;
    if (wantsFrame) RenderPanelFrameLocked(*frame, window);
}

void LogDeviceNoticeLocked(const Graphics::DeviceEvent& event) noexcept {
    if (LoggedDeviceNotices >= MaximumLoggedDeviceNotices) return;
    ++LoggedDeviceNotices;
    constexpr std::array<const char*, 4> Names{
        "DeviceReady", "BeforeResize", "AfterResize", "DeviceClosing"};
    const auto change = static_cast<std::size_t>(event.change);
    char message[224]{};
    std::snprintf(message, sizeof(message),
        "MapSense: device notice %s; gpu-idle=%s; %ux%u format=%u buffers=%u; renderer=%s.",
        change < Names.size() ? Names[change] : "unknown",
        GpuProvenIdle ? "yes" : "no", event.info.width, event.info.height,
        event.info.format, event.info.backBufferCount,
        RendererInitialized ? "built" : "none");
    LogInfo(message);
}

// Can run on another thread than the UI thread. The loader never runs it
// beside a render callback of this plugin.
void __cdecl OnDevice(const D2RL::PluginContext*,
        const Graphics::DeviceEvent* event, void*) noexcept {
    if (event == nullptr || event->structSize < Graphics::DeviceEventSize)
        return;
    std::scoped_lock lock(HostMutex);
    if ((event->flags & static_cast<std::uint32_t>(
            Graphics::DeviceEventFlags::GpuIdle)) != 0U) GpuProvenIdle = true;
    LogDeviceNoticeLocked(*event);
    ++Status.deviceNotices;

    switch (event->change) {
    case Graphics::DeviceChange::BeforeResize:
        // No back buffer or view of ours survives a render callback.
        State = DeviceState::Resizing;
        return;
    case Graphics::DeviceChange::DeviceClosing:
        ReleaseRendererLocked();
        Device = {};
        State = DeviceState::None;
        return;
    case Graphics::DeviceChange::DeviceReady:
    case Graphics::DeviceChange::AfterResize:
        break;
    default:
        return;
    }

    Device = event->info;
    State = Device.device != nullptr && Device.backBufferCount != 0U
        ? DeviceState::Ready : DeviceState::None;
    if (RendererFailed && GpuProvenIdle) {
        ReleaseRendererLocked();
        RendererFailed = false;
    }
    if (!RendererInitialized) return;

    const bool compatible = Built.device == Device.device
        && Built.format == Device.format
        && Built.backBufferCount == Device.backBufferCount;
    // The menu font sizes follow the height of the picture.
    if (compatible && ComputeMapSenseMenuScale(Device.height)
            == MapSenseAutomaticMenuScale) {
        if (GpuProvenIdle) ReleaseRetiredBackendsLocked();
        if (!GpuProvenIdle || NextFontDescriptor < FontSrvDescriptorCount / 2U)
            return;
    }
    if (!GpuProvenIdle) {
        if (compatible) {
            LogWarning("MapSense: the menu keeps its previous font sizes; the GPU was not idle at this resize.");
        } else {
            State = DeviceState::WaitingForGpu;
            LogWarning("MapSense: drawing paused until the loader confirms that the GPU is idle.");
        }
        return;
    }
    ReleaseRendererLocked();
    if (WarmInitArmed.load(std::memory_order_acquire)) {
        WarmRequestReason.store(static_cast<std::uint8_t>(
            D3D12ImGuiWarmInitReason::ResizeBuffers),
            std::memory_order_release);
        WarmRequestPending.store(true, std::memory_order_release);
    }
}

[[nodiscard]] auto RegisterListeners(
        const D2RL::PluginContext* context) noexcept -> bool {
    using Event = Input::InputEventMask;
    const Graphics::DeviceListenerRegistration device{
        .structSize = Graphics::DeviceListenerRegistrationSize,
        .callback = OnDevice};
    const Graphics::RenderListenerRegistration render{
        .structSize = Graphics::RenderListenerRegistrationSize,
        .phase = D2RL::Overlay::Phase::AfterGameUi,
        .callback = OnRender};
    Input::InputListenerRegistration input{
        .structSize = Input::InputListenerRegistrationSize,
        .stage = Input::InputStage::First,
        .devices = static_cast<std::uint32_t>(Input::InputDeviceMask::Mouse)
            | static_cast<std::uint32_t>(Input::InputDeviceMask::Keyboard),
        .events = static_cast<std::uint32_t>(Event::MouseMove)
            | static_cast<std::uint32_t>(Event::MouseButton)
            | static_cast<std::uint32_t>(Event::Wheel)
            | static_cast<std::uint32_t>(Event::Key),
        .callback = OnInput};
    const Input::WindowListenerRegistration window{
        .structSize = Input::WindowListenerRegistrationSize,
        .callback = OnWindow};
    if (GraphicsApi->registerDeviceListener(context, &device, &Listeners.device)
            != Graphics::Result::Success
        || GraphicsApi->registerRenderListener(
            context, &render, &Listeners.render) != Graphics::Result::Success
        || InputApi->registerInputListener(context, &input, &Listeners.input)
            != Input::Result::Success
        || InputApi->registerWindowListener(
            context, &window, &Listeners.window) != Input::Result::Success) {
        return false;
    }
    input.priority = INT_MIN;
    input.events &= ~static_cast<std::uint32_t>(Event::MouseMove);
    input.callback = OnForwardedInput;
    return InputApi->registerInputListener(
        context, &input, &Listeners.forwarded) == Input::Result::Success;
}

// Waits for running callbacks, so the caller must not hold HostMutex.
void UnregisterListeners(const D2RL::PluginContext* context,
        bool includeDevice) noexcept {
    if (Listeners.render != Graphics::InvalidListenerHandle)
        static_cast<void>(GraphicsApi->unregisterListener(
            context, Listeners.render));
    for (const auto handle : {
            Listeners.input, Listeners.forwarded, Listeners.window}) {
        if (handle != Input::InvalidListenerHandle)
            static_cast<void>(InputApi->unregisterListener(context, handle));
    }
    if (includeDevice && Listeners.device != Graphics::InvalidListenerHandle)
        static_cast<void>(GraphicsApi->unregisterListener(
            context, Listeners.device));
    Listeners = {.device = includeDevice
        ? Graphics::InvalidListenerHandle : Listeners.device};
}

} // namespace

void SetD3D12ImGuiAutomapFontPath(const wchar_t* path) noexcept {
    std::scoped_lock lock(HostMutex);
    if (Configured || RendererInitialized) return;
    try {
        MapSenseAutomapFontPath = path != nullptr ? path : L"";
    } catch (...) {
        MapSenseAutomapFontPath.clear();
    }
}

void SetD3D12ImGuiAutomapSpritePath(const wchar_t* path) noexcept {
    std::scoped_lock lock(HostMutex);
    if (Configured || RendererInitialized) return;
    try {
        MapSenseAutomapSpritePath = path != nullptr ? path : L"";
    } catch (...) {
        MapSenseAutomapSpritePath.clear();
    }
}

auto GetD3D12ImGuiAutomapFont() noexcept -> ImFont* {
    // Called only from draw callbacks, which hold HostMutex.
    return MapSenseAutomapFont;
}

auto GetD3D12ImGuiLocalizedFont() noexcept -> ImFont* {
    return MapSenseLabelFonts[static_cast<std::size_t>(ActiveMapSenseFontProfile)];
}

auto GetD3D12ImGuiAutomapSpriteTexture() noexcept
        -> D3D12ImGuiTextureView {
    std::scoped_lock lock(HostMutex);
    return AutomapSpriteTextureView;
}

auto GetD3D12ImGuiPrimeMhChestTexture(
        bool specialChest) noexcept -> D3D12ImGuiTextureView {
    std::scoped_lock lock(HostMutex);
    return specialChest
        ? PrimeMhSuperChestTextureView
        : PrimeMhChestTextureView;
}

auto InitializeD3D12ImGuiHost(
    D3D12ImGuiHostCallbacks callbacks) noexcept -> bool {
    if (callbacks.context == nullptr || callbacks.drawPanel == nullptr
        || callbacks.ownedOverlayDismissal == nullptr) return false;
    InfoLogger.store(callbacks.info, std::memory_order_release);
    WarningLogger.store(callbacks.warning, std::memory_order_release);
    if (callbacks.context->QueryService(&GraphicsApi)
            != D2RL::ServiceQueryResult::Success
        || !D2RL::HasGraphicsServiceField(
            GraphicsApi, D2RL::GraphicsServiceUnregisterListenerFieldEnd)
        || callbacks.context->QueryService(&InputApi)
            != D2RL::ServiceQueryResult::Success
        || !D2RL::HasInputServiceField(
            InputApi, D2RL::InputServiceUnregisterListenerFieldEnd)) {
        LogWarning("MapSense: D2RLoader's GraphicsService v1 or InputService listeners are unavailable; the overlay is off.");
        return false;
    }
    PreloadLocalizedMapSenseFonts();
    {
        std::scoped_lock lock(HostMutex);
        Callbacks = callbacks;
        Configured = true;
    }
    if (!RegisterListeners(callbacks.context)) {
        LogWarning("MapSense: D2RLoader refused a graphics or input listener; the overlay is off.");
        UnregisterListeners(callbacks.context, true);
        std::scoped_lock lock(HostMutex);
        Configured = false;
        Callbacks = {};
        return false;
    }
    {
        std::scoped_lock lock(HostMutex);
        Status.listenersRegistered = true;
    }
    LogInfo("MapSense: GraphicsService host registered (device, render, input and window listeners); no presentation hook and no window subclass.");
    return true;
}

void ShutdownD3D12ImGuiHost() noexcept {
    const D2RL::PluginContext* context{};
    bool gpuObjects{};
    {
        std::scoped_lock lock(HostMutex);
        if (!Configured) return;
        Configured = false;
        context = Callbacks.context;
        Status.listenersRegistered = false;
        MenuOpen.store(false, std::memory_order_release);
        // The loader sends DeviceClosing before it unloads a plugin. When it
        // could not, it keeps this DLL loaded and the GPU objects stay alive.
        if (SrvHeap && GpuProvenIdle) ReleaseRendererLocked();
        gpuObjects = SrvHeap != nullptr;
        if (gpuObjects) {
            LogWarning("MapSense: the loader has not confirmed that the GPU is idle; renderer objects stay alive.");
        }
    }
    UnregisterListeners(context, !gpuObjects);
    std::scoped_lock lock(HostMutex);
    Callbacks = {};
    InfoLogger.store(nullptr, std::memory_order_release);
    WarningLogger.store(nullptr, std::memory_order_release);
}

void RequestD3D12ImGuiWarmInit(D3D12ImGuiWarmInitReason reason) noexcept {
    WarmInitArmed.store(true, std::memory_order_release);
    WarmRequestReason.store(static_cast<std::uint8_t>(reason),
        std::memory_order_release);
    WarmRequestPending.store(true, std::memory_order_release);
}

void ToggleD3D12ImGuiMenu() noexcept {
    std::scoped_lock lock(HostMutex);
    SetD3D12ImGuiMenuOpen(!MenuOpen.load(std::memory_order_acquire));
}

void SetD3D12ImGuiMenuOpen(bool open) noexcept {
    // The render callback reads, lets the panel mutate, and republishes this
    // state under HostMutex, so a late frame cannot undo GameLeft.
    std::scoped_lock lock(HostMutex);
    const bool changed = MenuOpen.exchange(open, std::memory_order_acq_rel)
        != open;
    if (changed && open) AwaitingFirstBounds = true;
    if (!open) {
        CancelOwnedMouseButtonsLocked();
        AwaitingFirstBounds = false;
        PanelBounds = {};
    }
}

auto IsD3D12ImGuiMenuOpen() noexcept -> bool {
    return MenuOpen.load(std::memory_order_acquire);
}

auto GetD3D12ImGuiHostStatus() noexcept -> D3D12ImGuiHostStatus {
    std::scoped_lock lock(HostMutex);
    auto status = Status;
    status.rendererInitialized = RendererInitialized;
    status.primeMhChestTexturesReady =
        static_cast<bool>(PrimeMhChestTextureView);
    status.menuOpen = MenuOpen.load(std::memory_order_acquire);
    status.panelBounds = PanelBounds;
    status.textSessionActive = TextSession != Input::InvalidTextSessionHandle;
    status.gameWindow = PublishedGameWindow.load(std::memory_order_acquire);
    return status;
}

auto GetD3D12ImGuiGameWindow() noexcept -> HWND {
    return PublishedGameWindow.load(std::memory_order_acquire);
}

auto IsPointerOverD3D12ImGuiMenu() noexcept -> bool {
    return MenuOpen.load(std::memory_order_acquire)
        && PointerOverMenu.load(std::memory_order_acquire);
}

auto IsD3D12ImGuiControlHeld() noexcept -> bool {
    if (InputApi == nullptr) return false;
    Input::InputState state{};
    state.structSize = Input::InputStateSize;
    return InputApi->getInputState(Callbacks.context, &state)
            == Input::Result::Success
        && Input::IsKeyHeld(state, VK_CONTROL);
}

} // namespace RuffnecKk::MapSense
