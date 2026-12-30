// Prints final hashes and collapse for a fixed set of challenge runs. Compare with challenge_wasm.mjs.
#include "reify_multiverse.hpp"
#include <cinttypes>
#include <cstdio>
using namespace reify::mv;
int main() {
    static MultiverseEngine e;
    SplitMix64 r{0x52455041524954ULL};
    auto R = [&](int a, int b) { return a + static_cast<int>((r.next() >> 33) % static_cast<uint64_t>(b - a + 1)); };
    for (int c = 0; c < 16; ++c) {
        const uint64_t seed = r.next();
        e.init(seed, PRESET_CHALLENGE);
        for (int k = 0; k < 3; ++k) {
            const int delta = k ? R(20, 240) : 0, az = R(0, 4095), yaw = R(900, 3200), pitch = R(120, 480);
            while (k && e.challenge_since() < delta && e.challenge_tick() == 1) {}
            e.challenge_fire(az, yaw, pitch);
        }
        while (e.challenge_tick() == 1) {}
        std::printf("%016" PRIx64 " %016" PRIx64, seed, e.merkle_hash());
        for (int u = 0; u < 4; ++u) std::printf(" %016" PRIx64 ":%d", e.hash(u), e.challenge_collapse_bp(u));
        std::printf("\n");
    }
}
