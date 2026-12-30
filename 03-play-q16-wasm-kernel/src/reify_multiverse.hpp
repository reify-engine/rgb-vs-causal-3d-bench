#pragma once
// Reify Multiverse — Zero-libm Deterministic C++23 4-Universe Physics + 48kHz Hertzian Contact Audio Kernel
// Bit-exact across Linux x86_64 (Clang 18, GCC 13), WASM32 (Emscripten), and Apple Silicon ARM64.
// Zero <cmath> / libm calls anywhere in simulation or hashing.

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace reify::mv {

inline constexpr int      kNumUniverses   = 4;
inline constexpr int      kMaxBodies      = 80;
inline constexpr int      kMaxConstraints = 24;
inline constexpr int      kMaxShockwaves  = 24;
inline constexpr int      kMaxAudioEvents = 64;
inline constexpr int      kMaxLogEntries  = 64;

inline constexpr int      kSampleRate     = 48000;
inline constexpr int      kMaxAudioFrames = 1024;
inline constexpr int      kAudioVoices    = 24;
inline constexpr int      kModalModes     = 8;

// -----------------------------------------------------------------------------
// Pure Integer Q16.16 Deterministic Fixed-Point Math (ZERO libm, ZERO FP drift)
// -----------------------------------------------------------------------------
using Fx = int64_t;
inline constexpr int kFracBits = 16;
inline constexpr Fx  kOne      = 1LL << kFracBits;
inline constexpr Fx  kHalf     = 1LL << (kFracBits - 1);
inline constexpr Fx  kPiFx     = 205887LL;  // 3.14159265 * 65536
inline constexpr Fx  kTwoPiFx  = 411775LL;  // 6.28318530 * 65536
inline constexpr Fx  kHalfPiFx = 102944LL;  // 1.57079632 * 65536

[[nodiscard]] constexpr Fx fx_from_int(int64_t v) noexcept { return v << kFracBits; }
[[nodiscard]] constexpr Fx fx_from_milli(int64_t m) noexcept { return (m * kOne) / 1000LL; }
[[nodiscard]] constexpr float fx_to_f32(Fx v) noexcept { return static_cast<float>(v) * (1.0f / 65536.0f); }
[[nodiscard]] inline Fx fx_from_f32_boundary(float v) noexcept {
    // Only used at external interactive UI input boundary (raycast click -> fixed-point).
    if (!(v == v)) return 0; // NaN guard
    if (v > 10000.0f) v = 10000.0f;
    if (v < -10000.0f) v = -10000.0f;
    return static_cast<Fx>(v * 65536.0f);
}

[[nodiscard]] constexpr Fx fx_abs(Fx a) noexcept { return a < 0 ? -a : a; }
[[nodiscard]] constexpr Fx fx_min(Fx a, Fx b) noexcept { return a < b ? a : b; }
[[nodiscard]] constexpr Fx fx_max(Fx a, Fx b) noexcept { return a > b ? a : b; }
[[nodiscard]] constexpr Fx fx_clamp(Fx x, Fx lo, Fx hi) noexcept {
    return x < lo ? lo : (x > hi ? hi : x);
}

[[nodiscard]] inline Fx fx_mul(Fx a, Fx b) noexcept {
    // Truncating arithmetic shift via 128-bit intermediate (exact on x86_64, ARM64, wasm32)
    __int128 prod = static_cast<__int128>(a) * static_cast<__int128>(b);
    return static_cast<Fx>(prod >> kFracBits);
}

[[nodiscard]] inline Fx fx_div(Fx a, Fx b) noexcept {
    if (b == 0) return (a >= 0) ? (1LL << 40) : -(1LL << 40);
    __int128 num = static_cast<__int128>(a) << kFracBits;
    return static_cast<Fx>(num / static_cast<__int128>(b));
}

// Bit-exact integer square root of unsigned 128-bit value -> uint64_t
[[nodiscard]] inline uint64_t isqrt128(unsigned __int128 n) noexcept {
    if (n == 0) return 0;
    unsigned __int128 x = n;
    // Fast initial estimate via bit length
    int bits = 0;
    {
        unsigned __int128 t = n;
        while (t >>= 1) ++bits;
    }
    x = static_cast<unsigned __int128>(1) << ((bits >> 1) + 1);
    while (true) {
        unsigned __int128 y = (x + n / x) >> 1;
        if (y >= x) return static_cast<uint64_t>(x);
        x = y;
    }
}

[[nodiscard]] inline Fx fx_sqrt(Fx a) noexcept {
    if (a <= 0) return 0;
    unsigned __int128 scaled = static_cast<unsigned __int128>(static_cast<uint64_t>(a)) << kFracBits;
    return static_cast<Fx>(isqrt128(scaled));
}

// Pure integer Bhaskara-refined sin/cos in Q16.16 (0 libm, continuous, <0.001 error)
[[nodiscard]] inline Fx fx_sin(Fx x) noexcept {
    // Reduce to [-pi, pi]
    x = x % kTwoPiFx;
    if (x > kPiFx) x -= kTwoPiFx;
    if (x < -kPiFx) x += kTwoPiFx;
    const bool neg = (x < 0);
    if (neg) x = -x; // now x in [0, pi]
    // Bhaskara I approximation: 16*x*(pi - x) / (5*pi^2 - 4*x*(pi - x))
    const Fx p = fx_mul(x, kPiFx - x); // x*(pi - x) in Q16.16
    const Fx pi2 = fx_mul(kPiFx, kPiFx);
    const Fx num = 16LL * p;
    const Fx den = 5LL * pi2 - 4LL * p;
    Fx res = fx_div(num, den);
    if (res > kOne) res = kOne;
    return neg ? -res : res;
}

[[nodiscard]] inline Fx fx_cos(Fx x) noexcept {
    return fx_sin(x + kHalfPiFx);
}

// -----------------------------------------------------------------------------
// Fixed-Point 3D Vector, Quaternion, and 3x3 Rotation Matrix
// -----------------------------------------------------------------------------
struct Vec3 {
    Fx x = 0, y = 0, z = 0;
    constexpr Vec3 operator+(Vec3 o) const noexcept { return {x + o.x, y + o.y, z + o.z}; }
    constexpr Vec3 operator-(Vec3 o) const noexcept { return {x - o.x, y - o.y, z - o.z}; }
    constexpr Vec3 operator-() const noexcept { return {-x, -y, -z}; }
    Vec3 operator*(Fx s) const noexcept { return {fx_mul(x, s), fx_mul(y, s), fx_mul(z, s)}; }
    Vec3& operator+=(Vec3 o) noexcept { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(Vec3 o) noexcept { x -= o.x; y -= o.y; z -= o.z; return *this; }
};

[[nodiscard]] inline Fx vdot(Vec3 a, Vec3 b) noexcept {
    return fx_mul(a.x, b.x) + fx_mul(a.y, b.y) + fx_mul(a.z, b.z);
}

[[nodiscard]] inline Vec3 vcross(Vec3 a, Vec3 b) noexcept {
    return {
        fx_mul(a.y, b.z) - fx_mul(a.z, b.y),
        fx_mul(a.z, b.x) - fx_mul(a.x, b.z),
        fx_mul(a.x, b.y) - fx_mul(a.y, b.x)
    };
}

[[nodiscard]] inline Fx vlen_sq(Vec3 v) noexcept { return vdot(v, v); }
[[nodiscard]] inline Fx vlen(Vec3 v) noexcept { return fx_sqrt(vlen_sq(v)); }

[[nodiscard]] inline Vec3 vnorm(Vec3 v, Vec3 fallback = {0, kOne, 0}) noexcept {
    Fx l = vlen(v);
    if (l <= 64) return fallback;
    return {fx_div(v.x, l), fx_div(v.y, l), fx_div(v.z, l)};
}

struct Quat {
    Fx x = 0, y = 0, z = 0, w = kOne;
};

[[nodiscard]] inline Quat qnorm(Quat q) noexcept {
    Fx n2 = fx_mul(q.x, q.x) + fx_mul(q.y, q.y) + fx_mul(q.z, q.z) + fx_mul(q.w, q.w);
    Fx n  = fx_sqrt(n2);
    if (n <= 64) return {0, 0, 0, kOne};
    return {fx_div(q.x, n), fx_div(q.y, n), fx_div(q.z, n), fx_div(q.w, n)};
}

[[nodiscard]] inline Quat q_from_axis_angle(Vec3 axis, Fx rad) noexcept {
    Vec3 n = vnorm(axis);
    Fx half = rad >> 1;
    Fx s = fx_sin(half);
    Fx c = fx_cos(half);
    return qnorm({fx_mul(n.x, s), fx_mul(n.y, s), fx_mul(n.z, s), c});
}

[[nodiscard]] inline Quat qmul(Quat a, Quat b) noexcept {
    return {
        fx_mul(a.w, b.x) + fx_mul(a.x, b.w) + fx_mul(a.y, b.z) - fx_mul(a.z, b.y),
        fx_mul(a.w, b.y) - fx_mul(a.x, b.z) + fx_mul(a.y, b.w) + fx_mul(a.z, b.x),
        fx_mul(a.w, b.z) + fx_mul(a.x, b.y) - fx_mul(a.y, b.x) + fx_mul(a.z, b.w),
        fx_mul(a.w, b.w) - fx_mul(a.x, b.x) - fx_mul(a.y, b.y) - fx_mul(a.z, b.z)
    };
}

struct Mat3 {
    // Columns are local X, Y, Z axes in world space
    Vec3 c0{kOne, 0, 0};
    Vec3 c1{0, kOne, 0};
    Vec3 c2{0, 0, kOne};
};

[[nodiscard]] inline Mat3 mat3_from_quat(Quat q) noexcept {
    Fx xx = fx_mul(q.x, q.x), yy = fx_mul(q.y, q.y), zz = fx_mul(q.z, q.z);
    Fx xy = fx_mul(q.x, q.y), xz = fx_mul(q.x, q.z), yz = fx_mul(q.y, q.z);
    Fx wx = fx_mul(q.w, q.x), wy = fx_mul(q.w, q.y), wz = fx_mul(q.w, q.z);
    Mat3 m;
    m.c0 = {kOne - 2 * (yy + zz), 2 * (xy + wz),        2 * (xz - wy)};
    m.c1 = {2 * (xy - wz),        kOne - 2 * (xx + zz), 2 * (yz + wx)};
    m.c2 = {2 * (xz + wy),        2 * (yz - wx),        kOne - 2 * (xx + yy)};
    return m;
}

[[nodiscard]] inline Vec3 mat3_mul(const Mat3& m, Vec3 v) noexcept {
    return {
        fx_mul(m.c0.x, v.x) + fx_mul(m.c1.x, v.y) + fx_mul(m.c2.x, v.z),
        fx_mul(m.c0.y, v.x) + fx_mul(m.c1.y, v.y) + fx_mul(m.c2.y, v.z),
        fx_mul(m.c0.z, v.x) + fx_mul(m.c1.z, v.y) + fx_mul(m.c2.z, v.z)
    };
}

[[nodiscard]] inline Vec3 mat3_tmul(const Mat3& m, Vec3 v) noexcept {
    return {vdot(m.c0, v), vdot(m.c1, v), vdot(m.c2, v)};
}

// -----------------------------------------------------------------------------
// Deterministic PRNG (SplitMix64) & Canonical FNV-1a 64-bit State Hash
// -----------------------------------------------------------------------------
struct SplitMix64 {
    uint64_t state = 0x5245494659323032ULL;
    uint64_t next() noexcept {
        uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }
    Fx next_signed_fx(Fx amp) noexcept {
        int64_t r = static_cast<int64_t>((next() >> 32) & 0xFFFFFFFFULL) - 0x80000000LL;
        return static_cast<Fx>((static_cast<__int128>(r) * amp) >> 31);
    }
};

struct Fnv1a64 {
    uint64_t h = 14695981039346656037ULL;
    void mix_u64(uint64_t v) noexcept {
        for (int i = 0; i < 8; ++i) {
            h ^= static_cast<uint64_t>((v >> (i * 8)) & 0xFFu);
            h *= 1099511628211ULL;
        }
    }
    void mix_i64(int64_t v) noexcept { mix_u64(static_cast<uint64_t>(v)); }
    void mix_u32(uint32_t v) noexcept {
        for (int i = 0; i < 4; ++i) {
            h ^= static_cast<uint64_t>((v >> (i * 8)) & 0xFFu);
            h *= 1099511628211ULL;
        }
    }
};

[[nodiscard]] inline uint64_t fold_merkle_4(uint64_t h0, uint64_t h1, uint64_t h2, uint64_t h3) noexcept {
    Fnv1a64 f;
    f.mix_u64(0x52454946594D5634ULL); // "REIFYMV4"
    f.mix_u64(h0);
    f.mix_u64(h1);
    f.mix_u64(h2);
    f.mix_u64(h3);
    return f.h;
}

// -----------------------------------------------------------------------------
// Simulation POD Data Structures
// -----------------------------------------------------------------------------
enum ShapeKind : uint32_t {
    SHAPE_BOX    = 0,
    SHAPE_SPHERE = 1,
};

enum MaterialKind : uint32_t {
    MAT_OBSIDIAN = 0, // Smoked architectural glass
    MAT_TITANIUM = 1, // Brushed titanium kinetic striker
    MAT_STONE    = 2, // Monolithic basalt/stone base
    MAT_AMBER    = 3, // Optical amber prism crystal
};

enum PresetKind : int {
    PRESET_CATHEDRAL = 0,
    PRESET_DOMINO    = 1,
    PRESET_PENDULUM  = 2,
    PRESET_CRADLE    = 3,
    PRESET_CHALLENGE = 4, // Precision Cleave: 3 strikers, 4 physical laws, integer-only input
};

struct RigidBody {
    Vec3     pos{};
    Vec3     vel{};
    Quat     rot{};
    Vec3     ang_vel{};
    Vec3     half_extents{kHalf, kHalf, kHalf}; // For sphere: x = radius
    Fx       inv_mass = 0;                      // 0 = static/kinematic
    Fx       inv_inertia = 0;                   // isotropic approximation for fast stable SI
    Fx       restitution = fx_from_milli(350);
    Fx       friction    = fx_from_milli(520);
    Fx       hit_energy  = 0;                   // visual flash intensity [0..kOne]
    uint32_t shape       = SHAPE_BOX;
    uint32_t material    = MAT_OBSIDIAN;
    uint32_t active      = 0;
    uint32_t body_id     = 0;
    uint32_t still       = 0;                   // challenge only: ticks spent almost motionless
};

// RigidBody::active values. Presets 0-3 only ever use 0 and 1.
inline constexpr uint32_t kBodyAsleep = 2; // challenge only: rests as static support until something moving touches it

struct DistConstraint {
    int32_t  body_a = -1; // -1 = world anchor
    int32_t  body_b = -1;
    Vec3     anchor_a{};  // world point if body_a == -1, else local offset
    Vec3     anchor_b{};
    Fx       length = kOne;
    uint32_t active = 0;
};

struct Shockwave {
    Vec3     pos{};
    Fx       radius = 0;
    Fx       intensity = 0;
    uint32_t material = MAT_AMBER;
    uint32_t age = 0;
    uint32_t active = 0;
};

struct ContactAudioEvent {
    float    pos_x = 0.0f;
    float    pos_y = 0.0f;
    float    pos_z = 0.0f;
    float    rel_vn = 0.0f;
    float    eff_mass = 1.0f;
    uint32_t mat_a = 0;
    uint32_t mat_b = 0;
    uint32_t universe = 0;
};

struct WorldState {
    uint64_t  tick = 0;
    uint64_t  seed = 0;
    uint64_t  state_hash = 0;
    int32_t   preset = PRESET_CATHEDRAL;
    uint32_t  body_count = 0;
    uint32_t  constraint_count = 0;
    uint32_t  active_contacts = 0;
    uint32_t  shockwave_head = 0;
    RigidBody      bodies[kMaxBodies]{};
    DistConstraint constraints[kMaxConstraints]{};
    Shockwave      shockwaves[kMaxShockwaves]{};
};

enum LogOp : uint32_t {
    LOG_FORK = 1,
    LOG_FIRE = 2,
};

struct InputLogEntry {
    uint64_t tick = 0;
    uint32_t op = 0;
    uint32_t flags = 0;
    Vec3     origin{};
    Vec3     dir{};
};

// -----------------------------------------------------------------------------
// 48kHz Zero-Trig Coupled-Form Hertzian Modal Contact Audio Synthesizer
// -----------------------------------------------------------------------------
struct ModalVoice {
    bool     active = false;
    int      remaining = 0;
    int      hertz_rem = 0;
    float    hertz_sin = 0.0f;
    float    hertz_cos = 1.0f;
    float    hertz_cos_step = 1.0f;
    float    hertz_sin_step = 0.0f;
    float    hertz_amp = 0.0f;
    float    pan_l = 0.707f;
    float    pan_r = 0.707f;
    uint32_t universe = 0;
    // 8 coupled-form modal oscillators (zero sin/cos in sample loop)
    float    s[kModalModes]{};
    float    c[kModalModes]{};
    float    w_cos[kModalModes]{};
    float    w_sin[kModalModes]{};
    float    decay[kModalModes]{};
    float    gain[kModalModes]{};
};

class HertzianAudioSynth {
public:
    void reset() noexcept;
    void set_enabled(bool e) noexcept { enabled_ = e; }
    void set_focus(int u) noexcept { focus_universe_ = u; }
    void set_heavy(bool h) noexcept { heavy_ = h; } // adds the low structural body used by the challenge
    void trigger(const ContactAudioEvent& ev) noexcept;
    void render_stereo(float* out_interleaved, int frames) noexcept;

private:
    bool       enabled_ = false;
    bool       heavy_ = false;
    int        focus_universe_ = -1; // -1 = all 4 universes spatially panned
    uint32_t   next_voice_ = 0;
    ModalVoice voices_[kAudioVoices]{};
    // Tiny deterministic stereo early-reflection delay line (no heap alloc)
    static constexpr int kDelayLen = 4096;
    float      delay_l_[kDelayLen]{};
    float      delay_r_[kDelayLen]{};
    int        delay_idx_ = 0;
    float      dc_x_l_ = 0.0f, dc_y_l_ = 0.0f;
    float      dc_x_r_ = 0.0f, dc_y_r_ = 0.0f;
};

// -----------------------------------------------------------------------------
// Main 4-Universe Multiverse Engine
// -----------------------------------------------------------------------------
// One challenge shot, fully described by small integers so that a URL can carry it exactly.
struct ChallengeShot {
    int32_t delta   = 0; // ticks since the previous shot (0 for the first shot)
    int32_t azimuth = 0; // launcher bearing around the fortress, 0..4095 of a full turn
    int32_t yaw     = 0; // 0..4095, 2048 = straight at the centre, +-22.5 deg
    int32_t pitch   = 0; // 0..1023, -10 deg .. +50 deg
};

inline constexpr int kChShots       = 3;
inline constexpr int kChMinDelta    = 20;  // reload, in ticks
inline constexpr int kChHoldTicks   = 240; // time holds here until the next shot is fired
inline constexpr int kChFinalTicks  = 300; // the score locks here after the third shot
inline constexpr int kChPreviewMax  = 96;

class MultiverseEngine {
public:
    // Precision Cleave challenge. Every input is an integer; the clock only advances inside
    // challenge_tick(), so shots + seed determine the final state completely.
    int      challenge_fire(int azimuth, int yaw, int pitch) noexcept;
    int      challenge_tick() noexcept; // 0 = time holds, 1 = advanced one tick, 2 = score locked
    int      challenge_phase() const noexcept;
    int      challenge_shots() const noexcept { return ch_shots_; }
    int      challenge_since() const noexcept { return ch_since_; }
    const ChallengeShot& challenge_shot(int i) const noexcept { return ch_log_[i]; }
    int      challenge_collapse_bp(int u) const noexcept; // 0..10000
    int      challenge_blocks() const noexcept { return ch_blocks_; }
    int      challenge_felled(int u) const noexcept;
    uint32_t challenge_asleep(int u) const noexcept;
    int      challenge_preview(int u, int azimuth, int yaw, int pitch, const float** out) noexcept;

    void init(uint64_t seed, int preset) noexcept;
    void step() noexcept;
    uint32_t fork_now(bool record_log = true) noexcept;
    void fire_projectile(Vec3 origin, Vec3 dir, bool fork_all, bool record_log = true) noexcept;

    [[nodiscard]] uint64_t tick() const noexcept { return worlds_[0].tick; }
    [[nodiscard]] bool     is_forked() const noexcept { return forked_; }
    [[nodiscard]] uint32_t fork_latency_us() const noexcept { return fork_latency_us_; }
    [[nodiscard]] uint64_t hash(int u) const noexcept { return worlds_[u & 3].state_hash; }
    [[nodiscard]] uint64_t merkle_hash() const noexcept {
        return fold_merkle_4(worlds_[0].state_hash, worlds_[1].state_hash,
                             worlds_[2].state_hash, worlds_[3].state_hash);
    }
    [[nodiscard]] uint32_t contacts(int u) const noexcept { return worlds_[u & 3].active_contacts; }
    [[nodiscard]] uint32_t body_count(int u) const noexcept { return worlds_[u & 3].body_count; }
    [[nodiscard]] uint32_t constraint_count(int u) const noexcept { return worlds_[u & 3].constraint_count; }

    const float* export_instances(int u) noexcept;
    const float* export_shockwaves(int u) noexcept;
    const float* export_constraints(int u) noexcept;

    // Replay-verifies the entire timeline from tick 0 using the recorded input log
    bool verify_replay(uint64_t out_hashes[4]) const noexcept;

    // Audio controls
    void audio_set_enabled(bool e) noexcept { audio_.set_enabled(e); }
    void audio_set_focus(int u) noexcept { audio_.set_focus(u); }
    const float* audio_render(int frames) noexcept;

private:
    static void build_preset(WorldState& w, uint64_t seed, int preset) noexcept;
    static void build_challenge(WorldState& w, uint64_t seed, int universe_idx) noexcept;
    static void challenge_muzzle(int azimuth, int yaw, int pitch, Vec3& pos, Vec3& vel) noexcept;
    Fx          block_progress(int u, int i) const noexcept; // 0..kOne
    static void apply_fork_perturbation(WorldState& w, int universe_idx, uint64_t seed) noexcept;
    static void spawn_projectile(WorldState& w, Vec3 origin, Vec3 dir, int universe_idx, uint64_t seed) noexcept;
    static void step_world(WorldState& w, int universe_idx, ContactAudioEvent* ev_buf, int& ev_count) noexcept;
    static void step_challenge(WorldState& w, int universe_idx, ContactAudioEvent* ev_buf, int& ev_count) noexcept;
    static uint64_t compute_world_hash(const WorldState& w) noexcept;

    WorldState         worlds_[kNumUniverses]{};
    bool               forked_ = false;
    uint32_t           fork_latency_us_ = 0;
    uint64_t           root_seed_ = 0;
    int                preset_ = PRESET_CATHEDRAL;
    InputLogEntry      log_[kMaxLogEntries]{};
    int                log_count_ = 0;

    // Challenge state
    Vec3               ch_rest_[kMaxBodies]{};
    int                ch_blocks_ = 0;
    int                ch_shots_  = 0;
    int                ch_since_  = 0;
    ChallengeShot      ch_log_[kChShots]{};
    float              ch_path_[kChPreviewMax * 4]{};

    // Export buffers (flat float32 for zero-copy WebGL2 instancing & AudioWorklet)
    float              inst_buf_[kMaxBodies * 16]{};
    float              wave_buf_[kMaxShockwaves * 8]{};
    float              cons_buf_[kMaxConstraints * 8]{};
    float              audio_buf_[kMaxAudioFrames * 2]{};
    HertzianAudioSynth audio_{};
};

} // namespace reify::mv
