// MapSense Fork stage 5: a missing game site switches off only the user-facing features that
// depend on it (game_features.hpp), never the plugin and never an unrelated feature. Runs the
// real matcher on memory-layout dumps of the game:
//
//   ruffneckk_mapsense_game_features_tests <loader-only dump> [...]
//
// For every site: one compared byte at its known place is changed; the matcher then misses that
// site (and any site whose bytes contain that byte); exactly the user features that need one of
// the missed sites' table features are off, all the others on. A few cases are also spelled out
// by hand, independently of the table in game_features.hpp.
#include "game_features.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <vector>

namespace {

namespace T = ::mapsense_patterns;
namespace gp = ::game_patterns;
namespace F = RuffnecKk::MapSense::GameFeatures;
using User = F::User;

int Failures = 0;

uint64_t Missing(std::vector<uint8_t>& image, gp::Result* results) {
    gp::detail::BufferInfo info{};
    const auto img = gp::FromBuffer(image.data(), image.size(), &info);
    gp::Resolve(T::kPatterns, T::Count, img, results);
    return gp::MissingFeatures(T::kPatterns, T::Count, results);
}

uint32_t FlipOffset(int id) {
    const auto& p = T::kPatterns[id];
    if (p.size == 0) { // through a parent: a compared byte of its own body
        int at = p.bodySize - 1;
        while (at > 0 && p.bodyMask[at] == 0) --at;
        return p.target + static_cast<uint32_t>(at);
    }
    int at = p.anchor;
    if (at < 0 || p.mask[at] == 0) {
        for (at = p.size - 1; at > 0 && p.mask[at] == 0; --at) {}
    }
    return p.knownRva + static_cast<uint32_t>(at);
}

uint64_t OffWithSiteBroken(std::vector<uint8_t>& image, int id, gp::Result* results) {
    const auto at = FlipOffset(id);
    const auto was = image[at];
    image[at] = static_cast<uint8_t>(was ^ 0x5A);
    const auto missing = Missing(image, results);
    image[at] = was;
    return missing;
}

int IdOf(const char* name) {
    for (int id = 0; id < T::Count; ++id) {
        if (std::strcmp(T::kPatterns[id].name, name) == 0) return id;
    }
    std::printf("  FAIL: no site %s in the table\n", name);
    ++Failures;
    return -1;
}

// The hand-written cases.
void Expect(std::vector<uint8_t>& image, const char* site, std::initializer_list<User> off) {
    const int id = IdOf(site);
    if (id < 0) return;
    gp::Result results[T::Count];
    const auto missing = OffWithSiteBroken(image, id, results);
    for (int u = 0; u < static_cast<int>(User::Count); ++u) {
        bool expectOff = false;
        for (const auto x : off) expectOff = expectOff || static_cast<int>(x) == u;
        const bool isOff = !F::Available(static_cast<User>(u), missing);
        if (isOff != expectOff) {
            std::printf("  FAIL: %s broken: %s is %s, expected %s\n", site, F::kUser[u].name,
                isOff ? "off" : "on", expectOff ? "off" : "on");
            ++Failures;
        }
    }
    std::printf("  %-32s broken -> %zu feature(s) off, the rest on\n", site, off.size());
}

void Run(const char* path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = static_cast<std::streamsize>(file.tellg());
    std::vector<uint8_t> image(static_cast<size_t>(size > 0 ? size : 0));
    file.seekg(0);
    if (size <= 0 || !file.read(reinterpret_cast<char*>(image.data()), size)) {
        std::printf("%s: cannot read\n", path);
        ++Failures;
        return;
    }
    std::printf("%s\n", path);
    gp::Result base[T::Count];
    if (Missing(image, base) != 0) {
        std::printf("  FAIL: not every site found in the unchanged dump\n");
        ++Failures;
        return;
    }
    for (int u = 0; u < static_cast<int>(User::Count); ++u) {
        if (!F::Available(static_cast<User>(u), 0)) ++Failures;
    }

    // Every site alone.
    int sites = 0;
    for (int id = 0; id < T::Count; ++id) {
        gp::Result results[T::Count];
        const auto missing = OffWithSiteBroken(image, id, results);
        if (gp::Found(results[id])) {
            std::printf("  FAIL: %s still found when broken\n", T::kPatterns[id].name);
            ++Failures;
        }
        uint64_t brokenFeatures = 0;
        for (int j = 0; j < T::Count; ++j) {
            if (!gp::Found(results[j])) brokenFeatures |= T::kPatterns[j].features;
        }
        if (missing != brokenFeatures || (missing & T::kPatterns[id].features) != T::kPatterns[id].features) {
            std::printf("  FAIL: %s broken: table features off %llx, expected %llx\n", T::kPatterns[id].name,
                static_cast<unsigned long long>(missing), static_cast<unsigned long long>(brokenFeatures));
            ++Failures;
        }
        for (int u = 0; u < static_cast<int>(User::Count); ++u) {
            const bool depends = (F::kUser[u].needs & brokenFeatures) != 0;
            if (F::Available(static_cast<User>(u), missing) == depends) {
                std::printf("  FAIL: %s broken: %s is %s\n", T::kPatterns[id].name, F::kUser[u].name,
                    depends ? "on" : "off");
                ++Failures;
            }
        }
        ++sites;
    }
    std::printf("  every site broken alone (%d): only the user features that need it are off\n", sites);

    // Spelled out: what each kind of game code switches off.
    Expect(image, "CreateActiveRoom", {User::RevealMap, User::Navigation, User::CollisionProbe});
    Expect(image, "FindAutomapCell", {User::RevealMap, User::AutomapLabels});
    Expect(image, "InitLevel", {User::RevealMap, User::AutomapLabels, User::Navigation, User::CollisionProbe});
    Expect(image, "GetMonStatsRecord", {User::MonsterMarkers});
    Expect(image, "GetUnitStat", {User::MonsterMarkers});
    Expect(image, "MissileUnitTypeWitness", {User::MissileMarkers});
    Expect(image, "GetObjectRuntimeFlagsC8", {User::RevealMap, User::AutomapLabels, User::ObjectsAndPoi});
    Expect(image, "RenderAutomapUnit", {User::RevealMap, User::AutomapLabels, User::ObjectsAndPoi,
        User::MonsterMarkers, User::MissileMarkers, User::Navigation});
    Expect(image, "GetLevelWarp", {User::Navigation});
    Expect(image, "OpenUiStateReadWitness", {User::PanelState});
    Expect(image, "SavedSeedCopyAWitness", {User::SeedPicker, User::SeedDropdownArt, User::RevealMap,
        User::AutomapLabels});
    Expect(image, "FileRead", {User::SeedDropdownArt});
    Expect(image, "FirstNegativeIndexGuardWitness", {User::SFillLocation});
    Expect(image, "TooltipBuild", {User::ItemTooltip});
    Expect(image, "CollisionAllocateGrid", {User::CollisionProbe});
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: %s <loader-only dump> [...]\n", argv[0]);
        return 2;
    }
    for (int i = 1; i < argc; ++i) Run(argv[i]);
    std::printf("%s: %d failure(s)\n", Failures == 0 ? "PASS" : "FAIL", Failures);
    return Failures == 0 ? 0 : 1;
}
