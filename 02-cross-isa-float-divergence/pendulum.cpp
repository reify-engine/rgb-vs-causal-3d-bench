// Double pendulum, float32, fixed 60 Hz. Prints the state bits so two builds can be compared tick by tick.
// -DDET=1 swaps <cmath> sin/cos for Reify's ae::core::det_* functions.
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#if DET
#include "ae/core/det_math.hpp"
static float S(float x) { return ae::core::det_sin(x); }
static float C(float x) { return ae::core::det_cos(x); }
#else
static float S(float x) { return std::sin(x); }
static float C(float x) { return std::cos(x); }
#endif
int main(int argc, char** argv) {
    const int ticks = argc > 1 ? std::atoi(argv[1]) : 3600;
    float a = 2.0f, b = 2.5f, u = 0.0f, v = 0.0f;
    const float g = 9.81f, h = 1.0f / 60.0f;
    for (int t = 0; t < ticks; ++t) {
        const float d = a - b, k = 2.0f - C(d) * C(d);
        const float ua = (-g * (2.0f * S(a)) - S(d) * (v * v + u * u * C(d)) + g * S(b) * C(d)) / k;
        const float va = (2.0f * S(d) * (u * u + g * C(a)) + S(d) * C(d) * v * v) / k;
        u += ua * h; v += va * h; a += u * h; b += v * h;
        std::printf("%d %08x %08x %.6f\n", t + 1, std::bit_cast<uint32_t>(a), std::bit_cast<uint32_t>(b), b);
    }
}
