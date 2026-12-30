// Native C++23 CLI verifier for a 120-character reify-engine.dev/play/ challenge URL.
// Usage: verify_url_cli [seed_hex s1_b36 s2_b36 s3_b36 expected_hash_hex]
#include "reify_multiverse.hpp"
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

struct Shot {
    int delta;
    int az;
    int yaw;
    int pitch;
};

static Shot unpack_base36(const char* s) {
    uint64_t v = std::strtoull(s, nullptr, 36);
    Shot out{};
    out.pitch = static_cast<int>(v & 1023ULL); v >>= 10;
    out.yaw   = static_cast<int>(v & 4095ULL); v >>= 12;
    out.az    = static_cast<int>(v & 4095ULL); v >>= 12;
    out.delta = static_cast<int>(v);
    return out;
}

int main(int argc, char** argv) {
    const char* seed_str   = (argc >= 6) ? argv[1] : "0x21f1c19d970458ca";
    const char* s1_str     = (argc >= 6) ? argv[2] : "cq3t8z";
    const char* s2_str     = (argc >= 6) ? argv[3] : "5hqdya4y";
    const char* s3_str     = (argc >= 6) ? argv[4] : "1gnwhmqe7";
    const char* expect_str = (argc >= 6) ? argv[5] : "706ec1091abd576b";

    const uint64_t seed = std::strtoull(seed_str, nullptr, 16);
    const uint64_t expect = std::strtoull(expect_str, nullptr, 16);
    const Shot shots[3] = {unpack_base36(s1_str), unpack_base36(s2_str), unpack_base36(s3_str)};

    static reify::mv::MultiverseEngine eng;
    eng.init(seed, reify::mv::PRESET_CHALLENGE);

    int ticks = 0;
    for (int k = 0; k < 3; ++k) {
        while (k > 0 && eng.challenge_since() < shots[k].delta && eng.challenge_tick() == 1) {
            ++ticks;
        }
        eng.challenge_fire(shots[k].az, shots[k].yaw, shots[k].pitch);
    }
    while (eng.challenge_tick() == 1) {
        ++ticks;
    }

    const uint64_t got = eng.merkle_hash();
    std::printf("native_cpp23 ticks=%d hash=0x%016" PRIx64 " expected=0x%016" PRIx64 " collapse=[%.2f%%, %.2f%%, %.2f%%, %.2f%%] verdict=%s\n",
                ticks, got, expect,
                eng.challenge_collapse_bp(0) / 100.0,
                eng.challenge_collapse_bp(1) / 100.0,
                eng.challenge_collapse_bp(2) / 100.0,
                eng.challenge_collapse_bp(3) / 100.0,
                (got == expect) ? "PASS" : "FAIL");
    return (got == expect) ? 0 : 1;
}
