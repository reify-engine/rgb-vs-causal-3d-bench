// Native x86_64 / ARM64 Parity Verification CLI for Reify Multiverse
// Runs the exact same 600-tick multi-body impact + 4-way fork scenario across all 4 presets
// and prints canonical JSON with 64-bit state hashes for 0-bit cross-ISA parity verification.

#include "reify_multiverse.hpp"

#include <cinttypes>
#include <cstdio>

namespace {
constexpr uint64_t kBenchSeed = 0x5245494659323032ULL; // "REIFY202"
constexpr int      kTotalTicks = 600;
constexpr int      kForkTick   = 120;
constexpr int      kFireTick   = 260;

const char* preset_name(int p) {
    switch (p) {
        case 0: return "cathedral_collapse";
        case 1: return "domino_bifurcation";
        case 2: return "pendulum_chaos";
        case 3: return "newton_cradle";
        default: return "unknown";
    }
}
} // namespace

int main() {
    using namespace reify::mv;
    static MultiverseEngine eng;

    std::printf("{\n");
#if defined(__aarch64__) || defined(_M_ARM64)
    std::printf("  \"arch\": \"arm64\",\n");
#elif defined(__x86_64__) || defined(_M_X64)
    std::printf("  \"arch\": \"x86_64\",\n");
#else
    std::printf("  \"arch\": \"unknown\",\n");
#endif
#if defined(__clang__)
    std::printf("  \"compiler\": \"clang-%d.%d.%d\",\n", __clang_major__, __clang_minor__, __clang_patchlevel__);
#elif defined(__GNUC__)
    std::printf("  \"compiler\": \"gcc-%d.%d.%d\",\n", __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__);
#else
    std::printf("  \"compiler\": \"unknown\",\n");
#endif
    std::printf("  \"seed_hex\": \"0x%016" PRIx64 "\",\n", kBenchSeed);
    std::printf("  \"ticks\": %d,\n", kTotalTicks);
    std::printf("  \"fork_tick\": %d,\n", kForkTick);
    std::printf("  \"presets\": {\n");

    for (int p = 0; p < 4; ++p) {
        eng.init(kBenchSeed, p);
        uint32_t fork_us = 0;
        for (int t = 0; t < kTotalTicks; ++t) {
            if (t == kForkTick) {
                fork_us = eng.fork_now(true);
            }
            if (t == kFireTick) {
                // Exact Q16.16 raycast strike
                eng.fire_projectile({-393216, 262144, 196608}, {52428, -19660, -26214}, true, true);
            }
            eng.step();
        }
        uint64_t verified[4]{};
        const bool replay_ok = eng.verify_replay(verified);

        std::printf("    \"%s\": {\n", preset_name(p));
        std::printf("      \"bodies\": %u,\n", eng.body_count(0));
        std::printf("      \"fork_us\": %u,\n", fork_us);
        std::printf("      \"replay_verified\": %s,\n", replay_ok ? "true" : "false");
        std::printf("      \"merkle_600\": \"0x%016" PRIx64 "\",\n", eng.merkle_hash());
        std::printf("      \"universes\": [\n");
        for (int u = 0; u < 4; ++u) {
            std::printf("        \"0x%016" PRIx64 "\"%s\n", eng.hash(u), (u < 3) ? "," : "");
        }
        std::printf("      ]\n");
        std::printf("    }%s\n", (p < 3) ? "," : "");
    }
    std::printf("  }\n");
    std::printf("}\n");
    return 0;
}
