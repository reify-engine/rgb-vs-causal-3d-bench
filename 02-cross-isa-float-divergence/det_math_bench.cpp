// Benchmark and ULP accuracy harness for ae::core::det_sin / det_cos vs std::sin / std::cos.
#include "ae/core/det_math.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

static uint64_t ulp_distance(float a, float b) {
    if (std::isnan(a) || std::isnan(b)) return UINT64_MAX;
    if (a == 0.0f && b == 0.0f) return 0;
    auto to_ordered = [](float v) -> int64_t {
        uint32_t u = std::bit_cast<uint32_t>(v);
        if (u & 0x80000000u) return -static_cast<int64_t>(u & 0x7FFFFFFFu);
        return static_cast<int64_t>(u);
    };
    int64_t d = to_ordered(a) - to_ordered(b);
    return static_cast<uint64_t>(d < 0 ? -d : d);
}

int main() {
    using clock = std::chrono::steady_clock;

    // 1. Throughput benchmark: 10,000,000 evaluations over [-100, 100]
    constexpr size_t N = 10'000'000;
    std::vector<float> xs(N);
    std::vector<float> out(N);
    for (size_t i = 0; i < N; ++i) {
        xs[i] = -100.0f + 200.0f * (static_cast<float>(i) / static_cast<float>(N));
    }

    auto bench = [&](const char* label, auto fn) {
        volatile float sink = 0.0f;
        fn(xs.data(), out.data(), 100000);
        sink = out[12345];

        double best_ns = 1e9;
        for (int run = 0; run < 5; ++run) {
            auto t0 = clock::now();
            fn(xs.data(), out.data(), N);
            auto t1 = clock::now();
            sink = out[(run * 9973) % N];
            double ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / static_cast<double>(N);
            if (ns < best_ns) best_ns = ns;
        }
        (void)sink;
        std::printf("BENCH %-24s %.3f ns/call (N=%zu, best of 5)\n", label, best_ns, N);
    };

    bench("det_sin_scalar", [](const float* in, float* o, size_t n) {
        for (size_t i = 0; i < n; ++i) o[i] = ae::core::det_sin(in[i]);
    });
    bench("det_cos_scalar", [](const float* in, float* o, size_t n) {
        for (size_t i = 0; i < n; ++i) o[i] = ae::core::det_cos(in[i]);
    });
    bench("det_sincos_scalar", [](const float* in, float* o, size_t n) {
        for (size_t i = 0; i < n; ++i) {
            float s, c;
            ae::core::det_sincos(in[i], s, c);
            o[i] = s + c;
        }
    });
    bench("det_sin_batch_simd", [](const float* in, float* o, size_t n) {
        ae::core::det_sin_batch_simd(in, o, n);
    });
    bench("det_cos_batch_simd", [](const float* in, float* o, size_t n) {
        ae::core::det_cos_batch_simd(in, o, n);
    });
    bench("libm_std_sin_f32", [](const float* in, float* o, size_t n) {
        for (size_t i = 0; i < n; ++i) o[i] = std::sin(in[i]);
    });
    bench("libm_std_cos_f32", [](const float* in, float* o, size_t n) {
        for (size_t i = 0; i < n; ++i) o[i] = std::cos(in[i]);
    });

    // 2. Accuracy vs double-precision std::sin / std::cos
    auto measure_ulp = [](const char* range_name, auto gen_fn, size_t count) {
        uint64_t max_ulp_sin_all = 0, max_ulp_cos_all = 0;
        uint64_t max_ulp_sin_ge05 = 0, max_ulp_cos_ge05 = 0;
        uint64_t max_ulp_sin_ge01 = 0, max_ulp_cos_ge01 = 0;
        double max_abs_sin = 0.0, max_abs_cos = 0.0;
        for (size_t i = 0; i < count; ++i) {
            float x = gen_fn(i);
            float ds = ae::core::det_sin(x);
            float dc = ae::core::det_cos(x);
            double rs_d = std::sin(static_cast<double>(x));
            double rc_d = std::cos(static_cast<double>(x));
            float rs = static_cast<float>(rs_d);
            float rc = static_cast<float>(rc_d);

            uint64_t us = ulp_distance(ds, rs);
            uint64_t uc = ulp_distance(dc, rc);
            double as = std::abs(static_cast<double>(ds) - rs_d);
            double ac = std::abs(static_cast<double>(dc) - rc_d);

            if (us > max_ulp_sin_all) max_ulp_sin_all = us;
            if (uc > max_ulp_cos_all) max_ulp_cos_all = uc;
            if (std::abs(rs_d) >= 0.5 && us > max_ulp_sin_ge05) max_ulp_sin_ge05 = us;
            if (std::abs(rc_d) >= 0.5 && uc > max_ulp_cos_ge05) max_ulp_cos_ge05 = uc;
            if (std::abs(rs_d) >= 0.1 && us > max_ulp_sin_ge01) max_ulp_sin_ge01 = us;
            if (std::abs(rc_d) >= 0.1 && uc > max_ulp_cos_ge01) max_ulp_cos_ge01 = uc;
            if (as > max_abs_sin) max_abs_sin = as;
            if (ac > max_abs_cos) max_abs_cos = ac;
        }
        std::printf("ULP %-20s N=%-10zu | sin: max_abs=%.3e ulp(|y|>=0.5)=%llu ulp(|y|>=0.1)=%llu ulp(all)=%llu | cos: max_abs=%.3e ulp(|y|>=0.5)=%llu ulp(|y|>=0.1)=%llu ulp(all)=%llu\n",
                    range_name, count,
                    max_abs_sin, (unsigned long long)max_ulp_sin_ge05, (unsigned long long)max_ulp_sin_ge01, (unsigned long long)max_ulp_sin_all,
                    max_abs_cos, (unsigned long long)max_ulp_cos_ge05, (unsigned long long)max_ulp_cos_ge01, (unsigned long long)max_ulp_cos_all);
    };

    measure_ulp("[-2pi,2pi]_10M", [](size_t i) {
        return static_cast<float>(-6.283185307179586 + 12.566370614359172 * (static_cast<double>(i) / 10'000'000.0));
    }, 10'000'000);

    constexpr uint32_t lo_bits = 0x39800000u; // 2^-12
    constexpr uint32_t hi_bits = 0x40C90FDBu; // 2*pi
    const size_t exhaust_n = static_cast<size_t>(hi_bits - lo_bits + 1);
    measure_ulp("[2^-12,2pi]_all_f32", [&](size_t i) {
        return std::bit_cast<float>(lo_bits + static_cast<uint32_t>(i));
    }, exhaust_n);

    measure_ulp("[-1000,1000]_10M", [](size_t i) {
        return static_cast<float>(-1000.0 + 2000.0 * (static_cast<double>(i) / 10'000'000.0));
    }, 10'000'000);

    measure_ulp("[2^20,2^28]_1M", [](size_t i) {
        return static_cast<float>(1048576.0 + 267386880.0 * (static_cast<double>(i) / 1'000'000.0));
    }, 1'000'000);

    return 0;
}
