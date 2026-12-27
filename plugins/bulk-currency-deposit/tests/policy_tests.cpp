#include "bulk_currency_deposit_policy.hpp"

#include <array>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

using namespace ruffneckk::bulk_currency_deposit;

[[noreturn]] void FailRequirement(
        const char* expression,
        const char* file,
        int line) {
    std::cerr << file << ':' << line
        << ": requirement failed: " << expression << '\n';
    std::exit(EXIT_FAILURE);
}

void Require(bool condition, const char* expression, const char* file, int line) {
    if (!condition) FailRequirement(expression, file, line);
}

#define REQUIRE(expression) \
    Require(static_cast<bool>(expression), #expression, __FILE__, __LINE__)

namespace {

std::string ReadTextFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    REQUIRE(input);
    std::string content{
        std::istreambuf_iterator<char>(input),
        std::istreambuf_iterator<char>()};
    // Source files may be checked out as CRLF while packaged TOML stays LF.
    std::erase(content, '\r');
    return content;
}

std::vector<std::uint8_t> ReadBinaryFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    REQUIRE(input);
    return {
        std::istreambuf_iterator<char>(input),
        std::istreambuf_iterator<char>()};
}

std::uint16_t ReadU16(
        const std::vector<std::uint8_t>& bytes,
        std::size_t offset) {
    REQUIRE(offset + sizeof(std::uint16_t) <= bytes.size());
    return static_cast<std::uint16_t>(bytes[offset])
        | static_cast<std::uint16_t>(bytes[offset + 1]) << 8;
}

std::uint32_t ReadU32(
        const std::vector<std::uint8_t>& bytes,
        std::size_t offset) {
    REQUIRE(offset + sizeof(std::uint32_t) <= bytes.size());
    return static_cast<std::uint32_t>(bytes[offset])
        | static_cast<std::uint32_t>(bytes[offset + 1]) << 8
        | static_cast<std::uint32_t>(bytes[offset + 2]) << 16
        | static_cast<std::uint32_t>(bytes[offset + 3]) << 24;
}

void VerifySpriteLayout(
        const std::filesystem::path& path,
        std::uint16_t expectedFrameWidth,
        std::uint32_t expectedWidth,
        std::uint32_t expectedHeight,
        std::uint32_t expectedFrameCount) {
    const auto bytes = ReadBinaryFile(path);
    REQUIRE(bytes.size() >= 40);
    REQUIRE(std::memcmp(bytes.data(), "SPa1", 4) == 0
        || std::memcmp(bytes.data(), "SpA1", 4) == 0);
    REQUIRE(ReadU16(bytes, 6) == expectedFrameWidth);
    REQUIRE(ReadU32(bytes, 8) == expectedWidth);
    REQUIRE(ReadU32(bytes, 12) == expectedHeight);
    REQUIRE(ReadU32(bytes, 20) == expectedFrameCount);
    REQUIRE(bytes.size()
        == 40ULL + 4ULL * expectedWidth * expectedHeight);
}

std::array<std::uint64_t, 4> ReadFrameBrightness(
        const std::filesystem::path& path) {
    const auto bytes = ReadBinaryFile(path);
    REQUIRE(bytes.size() >= 40);
    REQUIRE(std::memcmp(bytes.data(), "SPa1", 4) == 0
        || std::memcmp(bytes.data(), "SpA1", 4) == 0);
    const auto frameWidth = ReadU16(bytes, 6);
    const auto width = ReadU32(bytes, 8);
    const auto height = ReadU32(bytes, 12);
    const auto frameCount = ReadU32(bytes, 20);
    REQUIRE(frameCount == 4);
    REQUIRE(width == frameWidth * frameCount);
    REQUIRE(bytes.size() == 40ULL + 4ULL * width * height);

    std::array<std::uint64_t, 4> brightness{};
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t frame = 0; frame < frameCount; ++frame) {
            for (std::uint32_t x = 0; x < frameWidth; ++x) {
                const auto pixel = 40ULL
                    + 4ULL * (y * width + frame * frameWidth + x);
                const auto alpha = bytes[pixel + 3];
                brightness[frame] += alpha
                    * (static_cast<std::uint64_t>(bytes[pixel])
                        + bytes[pixel + 1]
                        + bytes[pixel + 2]);
            }
        }
    }
    return brightness;
}

void VerifyButtonFrameOrder(const std::filesystem::path& path) {
    const auto brightness = ReadFrameBrightness(path);
    REQUIRE(brightness[1] < brightness[0]);
    REQUIRE(brightness[2] > brightness[1]);
    REQUIRE(brightness[3] > brightness[0]);
}

} // namespace

int main() {
    const auto rune = PackItemCode("r01");
    const auto material = PackItemCode("wms");
    REQUIRE(rune && material);
    REQUIRE(UnpackItemCode(*rune) == "r01");
    REQUIRE(!PackItemCode(""));
    REQUIRE(!PackItemCode("abcde"));

    Config parsed{};
    std::string error;
    constexpr std::string_view valid = R"toml(
[deposit]
enabled = true
inventory_button_enabled = true
item_delay_ms = 250
include_item_codes = [
    "r01",
    "gcw",
]
exclude_item_codes = ["wms"]

[button]
x = 7
y = 900
tooltip = 'Deposit "Currency" \ Now'
)toml";
    REQUIRE(ParseToml(valid, parsed, error));
    REQUIRE(parsed.enabled);
    REQUIRE(parsed.inventoryButtonEnabled);
    REQUIRE(parsed.button.x == 7);
    REQUIRE(parsed.button.y == 900);
    REQUIRE(parsed.button.tooltip == "Deposit \"Currency\" \\ Now");
    REQUIRE(parsed.includeItemCodes.size() == 2);
    REQUIRE(parsed.excludeItemCodes.size() == 1);
    REQUIRE(MatchesItemCodeFilter(parsed, *rune));
    REQUIRE(!MatchesItemCodeFilter(parsed, *material));
    REQUIRE(!MatchesItemCodeFilter(parsed, *PackItemCode("gcv")));

    Config legacy{};
    for (const auto delay : {0, 49, 50, 100, 250, 1000, 1001}) {
        const auto config = std::string{"[deposit]\nitem_delay_ms = "}
            + std::to_string(delay) + "\n";
        REQUIRE(ParseToml(config, legacy, error));
        REQUIRE(legacy.button.tooltip == DefaultButtonTooltip);
    }
    REQUIRE(!ParseToml("[deposit]\nitem_delay_ms = -1\n", legacy, error));
    REQUIRE(!ParseToml("[deposit]\nitem_delay_ms = 100.0\n", legacy, error));
    REQUIRE(!ParseToml("[deposit]\nitem_delay_ms = true\n", legacy, error));
    REQUIRE(!ParseToml("[deposit]\nitem_delay_ms = \"100\"\n", legacy, error));
    REQUIRE(!ParseToml(
        "[deposit]\nhotkey = \"SHIFT+D\"\n",
        parsed,
        error));
    REQUIRE(!ParseToml("[deposit]\nunknown = true\n", parsed, error));
    REQUIRE(!ParseToml("[deposit]\n[button]\nx = 32768\n", parsed, error));
    REQUIRE(!ParseToml("[deposit]\n[button]\nunknown = 1\n", parsed, error));
    REQUIRE(!ParseToml("[deposit]\n[button]\ntooltip = \"\"\n", parsed, error));
    const auto oversizedTooltip = std::string{"[deposit]\n[button]\ntooltip = \""}
        + std::string(MaximumButtonTooltipBytes + 1, 'x') + "\"\n";
    REQUIRE(!ParseToml(oversizedTooltip, parsed, error));
    REQUIRE(!ParseToml(
        "[deposit]\ninclude_item_codes = [\"r01\", \"r01\"]\n",
        parsed,
        error));
    REQUIRE(!ParseToml("enabled = true\n", parsed, error));

    Config packaged{};
    const auto packagedConfig =
        ReadTextFile(BULK_CURRENCY_DEPOSIT_CONFIG_FILE);
    REQUIRE(ParseToml(packagedConfig, packaged, error));
    REQUIRE(packaged.enabled);
    REQUIRE(!packaged.inventoryButtonEnabled);
    REQUIRE(!packaged.includeCubeMaterials);
    REQUIRE(packaged.depositGold);
    Config goldConfig;
    REQUIRE(ParseToml("[deposit]\n", goldConfig, error) && goldConfig.depositGold);
    REQUIRE(ParseToml("[deposit]\ndeposit_gold = false\n", goldConfig, error) && !goldConfig.depositGold);
    REQUIRE(!ParseToml("[deposit]\ndeposit_gold = 1\n", goldConfig, error));
    Config cubeConfig;
    REQUIRE(ParseToml("[deposit]\ninclude_cube_materials = true\n", cubeConfig, error));
    REQUIRE(cubeConfig.includeCubeMaterials);
    for (const auto* value : {"1", "\"true\"", "[]", "1.0"})
        REQUIRE(!ParseToml(std::string("[deposit]\ninclude_cube_materials = ") + value, cubeConfig, error));
    REQUIRE(packagedConfig.find("item_delay_ms =") == std::string::npos);
    REQUIRE(packaged.button.tooltip == DefaultButtonTooltip);

    REQUIRE(IsDepositUiMessage(
        "PanelManager", "OpenPanel", "RuffnecKkBulkCurrencyDeposit"));
    REQUIRE(!IsDepositUiMessage(
        "PanelManager", "OpenPanel", "RuffnecKkRemoteStash"));
    const auto layout = BuildButtonLayoutJson(parsed.button);
    REQUIRE(layout.find("\"x\": 7") != std::string::npos);
    REQUIRE(layout.find("\"y\": 900") != std::string::npos);
    REQUIRE(layout.find("\"hoveredFrame\": 3") != std::string::npos);
    REQUIRE(layout.find("RuffnecKkBulkCurrencyDeposit") != std::string::npos);
    REQUIRE(layout.find(
        "\"tooltipString\": \"Deposit \\\"Currency\\\" \\\\ Now\"")
        != std::string::npos);
    REQUIRE(layout.find("@RuffnecKkBulkCurrencyDepositTooltip")
        == std::string::npos);
    REQUIRE(EscapeJsonString("line\n\"quoted\"\\path\x01")
        == "line\\n\\\"quoted\\\"\\\\path\\u0001");

    VerifySpriteLayout(
        BULK_CURRENCY_DEPOSIT_BUTTON_MOLD_FILE,
        54,
        54,
        141,
        1);
    VerifySpriteLayout(
        BULK_CURRENCY_DEPOSIT_BUTTON_MOLD_LOWEND_FILE,
        27,
        27,
        71,
        1);
    VerifyButtonFrameOrder(BULK_CURRENCY_DEPOSIT_BUTTON_FILE);
    VerifyButtonFrameOrder(BULK_CURRENCY_DEPOSIT_BUTTON_LOWEND_FILE);
    std::cout << "Automatic Materials Deposit policy tests passed.\n";
}
