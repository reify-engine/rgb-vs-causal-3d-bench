#include "reify_multiverse.hpp"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#define REIFY_EXPORT extern "C" EMSCRIPTEN_KEEPALIVE
#else
#define REIFY_EXPORT extern "C"
#endif

#include <chrono>

namespace reify::mv {

namespace {

inline constexpr Fx kDt        = 1092;              // 1/60 s in Q16.16 (0.0166626)
inline constexpr Fx kGravity   = -642908;           // -9.81 m/s^2 in Q16.16
inline constexpr Fx kSlop      = 393;               // 0.006 m penetration slop
inline constexpr Fx kBiasScale = 11796;             // 0.18 Baumgarte factor

// Pure arithmetic deterministic float helpers for Hertzian DSP (ZERO libm calls!)
inline float det_abs_f(float x) noexcept { return x < 0.0f ? -x : x; }
inline float det_clamp_f(float x, float lo, float hi) noexcept {
    return x < lo ? lo : (x > hi ? hi : x);
}
inline float det_sqrt_f(float x) noexcept {
    if (x <= 0.0f) return 0.0f;
    uint32_t i = 0;
    std::memcpy(&i, &x, 4);
    i = 0x5F3759DFu - (i >> 1);
    float y = 0.0f;
    std::memcpy(&y, &i, 4);
    y = y * (1.5f - 0.5f * x * y * y);
    y = y * (1.5f - 0.5f * x * y * y);
    y = y * (1.5f - 0.5f * x * y * y);
    return x * y;
}
inline float det_sin_f(float x) noexcept {
    constexpr float kTwoPi = 6.28318530718f;
    constexpr float kPi    = 3.14159265359f;
    // Range reduction without fmodf
    int q = static_cast<int>(x / kTwoPi);
    x -= static_cast<float>(q) * kTwoPi;
    if (x > kPi) x -= kTwoPi;
    if (x < -kPi) x += kTwoPi;
    // 7th-order minimax-like polynomial on [-pi, pi]
    // Fold into [-pi/2, pi/2]
    constexpr float kHalfPi = 1.57079632679f;
    if (x > kHalfPi) x = kPi - x;
    else if (x < -kHalfPi) x = -kPi - x;
    const float x2 = x * x;
    return x * (1.0f + x2 * (-0.1666665668f + x2 * (0.0083330251f - 0.0001980741f * x2)));
}
inline float det_cos_f(float x) noexcept {
    return det_sin_f(x + 1.57079632679f);
}
inline float det_exp_neg_f(float x) noexcept {
    // Computes exp(-x) for x >= 0 using (1 + x/64)^(-64) style Padé / halving
    if (x <= 0.0f) return 1.0f;
    if (x > 20.0f) return 0.0f;
    // 6 halvings -> t = x / 64 in [0, 0.3125]
    float t = -x * 0.015625f;
    float e = 1.0f + t * (1.0f + t * (0.5f + t * (0.16666667f + t * 0.04166667f)));
    e *= e; // 2
    e *= e; // 4
    e *= e; // 8
    e *= e; // 16
    e *= e; // 32
    e *= e; // 64
    return e;
}

// Four physical laws, one per universe. The same shot meets all four.
struct ChallengeLaw {
    Fx       gravity;       // m/s^2, Q16.16
    uint32_t material;      // block material (look and sound)
    int64_t  density_milli; // block mass scale
    int64_t  friction_milli;
    int64_t  restitution_milli;
};
inline constexpr ChallengeLaw kLaws[kNumUniverses] = {
    {-642908,  MAT_STONE,    1150, 600, 120}, // A: basalt,          9.81 m/s^2 (1.00 g)
    {-243139,  MAT_TITANIUM, 1400, 420, 260}, // B: titanium,        3.71 m/s^2 (0.38 g)
    {-106168,  MAT_OBSIDIAN,  900, 300, 340}, // C: obsidian glass,  1.62 m/s^2 (0.17 g)
    {-1624637, MAT_AMBER,    1000, 500, 180}, // D: amber crystal,  24.79 m/s^2 (2.53 g)
};
inline constexpr Fx kChRadius      = 622592;  // launcher ring radius, 9.5 m
inline constexpr Fx kChMuzzleY     = 98304;   // 1.5 m
inline constexpr Fx kChSpeed       = 1441792; // 22 m/s
inline constexpr Fx kChBallRadius  = 32768;   // 0.5 m
inline constexpr int64_t kChBallMassMilli = 20000;
inline constexpr Fx kChFellDist    = 98304;   // a block counts in full once it has moved 1.5 m

// Helper to add a body to WorldState
int add_body(WorldState& w,
             Vec3 pos,
             Vec3 half_extents,
             Fx mass,
             uint32_t shape,
             uint32_t material,
             Fx restitution = fx_from_milli(320),
             Fx friction    = fx_from_milli(580)) noexcept {
    if (w.body_count >= kMaxBodies) return -1;
    const int idx = static_cast<int>(w.body_count++);
    RigidBody& b = w.bodies[idx];
    b = RigidBody{};
    b.pos          = pos;
    b.rot          = {0, 0, 0, kOne};
    b.half_extents = half_extents;
    b.shape        = shape;
    b.material     = material;
    b.restitution  = restitution;
    b.friction     = friction;
    b.active       = 1;
    b.body_id      = static_cast<uint32_t>(idx + 1);
    if (mass > 0) {
        b.inv_mass = fx_div(kOne, mass);
        // Box inertia ~ m * (w^2 + h^2 + d^2) / 3, Sphere ~ 2/5 m r^2
        Fx r2 = 0;
        if (shape == SHAPE_SPHERE) {
            r2 = fx_mul(fx_from_milli(400), fx_mul(half_extents.x, half_extents.x));
        } else {
            Fx sx = half_extents.x * 2, sy = half_extents.y * 2, sz = half_extents.z * 2;
            r2 = (fx_mul(sx, sx) + fx_mul(sy, sy) + fx_mul(sz, sz)) / 12;
        }
        Fx I = fx_mul(mass, fx_max(r2, fx_from_milli(20)));
        b.inv_inertia = fx_div(kOne, I);
    } else {
        b.inv_mass = 0;
        b.inv_inertia = 0;
    }
    return idx;
}

int add_constraint(WorldState& w, int32_t a, int32_t b, Vec3 anchor_a, Vec3 anchor_b, Fx length) noexcept {
    if (w.constraint_count >= kMaxConstraints) return -1;
    const int idx = static_cast<int>(w.constraint_count++);
    DistConstraint& c = w.constraints[idx];
    c.body_a   = a;
    c.body_b   = b;
    c.anchor_a = anchor_a;
    c.anchor_b = anchor_b;
    c.length   = length;
    c.active   = 1;
    return idx;
}

void spawn_shockwave(WorldState& w, Vec3 pos, Fx intensity, uint32_t mat) noexcept {
    Shockwave& sw = w.shockwaves[w.shockwave_head % kMaxShockwaves];
    w.shockwave_head = (w.shockwave_head + 1u) % kMaxShockwaves;
    sw.pos       = {pos.x, fx_from_milli(18), pos.z};
    sw.radius    = fx_from_milli(120);
    sw.intensity = fx_clamp(intensity, fx_from_milli(150), kOne);
    sw.material  = mat;
    sw.age       = 0;
    sw.active    = 1;
}

void emit_contact_event(WorldState& w,
                        int universe_idx,
                        Vec3 pos,
                        Fx rel_vn,
                        Fx eff_mass,
                        uint32_t mat_a,
                        uint32_t mat_b,
                        ContactAudioEvent* ev_buf,
                        int& ev_count) noexcept {
    if (rel_vn < fx_from_milli(450)) return; // ignore micro-resting noise
    const Fx norm_e = fx_clamp(fx_div(rel_vn, fx_from_int(8)), 0, kOne);
    if (pos.y < fx_from_milli(900) && rel_vn > fx_from_milli(1100)) {
        spawn_shockwave(w, pos, norm_e, (mat_a == MAT_AMBER || mat_b == MAT_AMBER) ? MAT_AMBER : mat_a);
    }
    if (ev_buf && ev_count < kMaxAudioEvents) {
        ContactAudioEvent& ev = ev_buf[ev_count++];
        ev.pos_x    = fx_to_f32(pos.x);
        ev.pos_y    = fx_to_f32(pos.y);
        ev.pos_z    = fx_to_f32(pos.z);
        ev.rel_vn   = fx_to_f32(rel_vn);
        ev.eff_mass = fx_to_f32(eff_mass);
        ev.mat_a    = mat_a;
        ev.mat_b    = mat_b;
        ev.universe = static_cast<uint32_t>(universe_idx);
    }
}

struct ContactManifold {
    int  a = -1;
    int  b = -1; // -1 = ground plane
    Vec3 normal{0, kOne, 0}; // points from B to A (pushing A along +normal)
    Vec3 point{};
    Fx   penetration = 0;
};

// Apply single impulse-based contact resolution
void solve_contact(WorldState& w,
                   const ContactManifold& cm,
                   int universe_idx,
                   bool emit_events,
                   ContactAudioEvent* ev_buf,
                   int& ev_count) noexcept {
    RigidBody& A = w.bodies[cm.a];
    RigidBody* B = (cm.b >= 0) ? &w.bodies[cm.b] : nullptr;

    const Fx inv_mA = A.inv_mass;
    const Fx inv_iA = A.inv_inertia;
    const Fx inv_mB = B ? B->inv_mass : 0;
    const Fx inv_iB = B ? B->inv_inertia : 0;
    if (inv_mA + inv_mB == 0) return;

    const Vec3 rA = cm.point - A.pos;
    const Vec3 rB = B ? (cm.point - B->pos) : Vec3{};

    const Vec3 vA = A.vel + vcross(A.ang_vel, rA);
    const Vec3 vB = B ? (B->vel + vcross(B->ang_vel, rB)) : Vec3{};
    const Vec3 rv = vA - vB;

    const Fx vn = vdot(rv, cm.normal);

    // Baumgarte positional bias
    const Fx pen_excess = fx_max(0, cm.penetration - kSlop);
    const Fx bias = fx_div(fx_mul(kBiasScale, pen_excess), kDt);

    // Only apply restitution if impact speed exceeds resting threshold
    const Fx e_base = B ? fx_max(A.restitution, B->restitution) : A.restitution;
    const Fx e = (vn < -fx_from_milli(900)) ? e_base : 0;

    // Effective mass along normal
    const Vec3 rAxN = vcross(rA, cm.normal);
    const Vec3 rBxN = vcross(rB, cm.normal);
    Fx k_normal = inv_mA + inv_mB +
                  fx_mul(vlen_sq(rAxN), inv_iA) +
                  fx_mul(vlen_sq(rBxN), inv_iB);
    if (k_normal <= 16) return;

    const Fx j_num = -(fx_mul(kOne + e, vn)) + bias;
    if (j_num <= 0) return;

    const Fx j = fx_div(j_num, k_normal);
    const Vec3 imp = cm.normal * j;

    if (inv_mA > 0) {
        A.vel     += imp * inv_mA;
        A.ang_vel += vcross(rA, imp) * inv_iA;
    }
    if (B && inv_mB > 0) {
        B->vel     -= imp * inv_mB;
        B->ang_vel -= vcross(rB, imp) * inv_iB;
    }

    // Impact glow & Hertzian acoustic contact trigger on first solver iteration
    if (emit_events && vn < -fx_from_milli(450)) {
        const Fx impact_spd = -vn;
        const Fx glow = fx_clamp(fx_div(impact_spd, fx_from_int(7)), 0, kOne);
        A.hit_energy = fx_max(A.hit_energy, glow);
        if (B) B->hit_energy = fx_max(B->hit_energy, glow);
        const Fx eff_m = fx_div(kOne, fx_max(inv_mA + inv_mB, fx_from_milli(50)));
        emit_contact_event(w, universe_idx, cm.point, impact_spd, eff_m,
                           A.material, B ? B->material : MAT_STONE, ev_buf, ev_count);
    }

    // Tangential Coulomb friction
    const Vec3 vA2 = A.vel + vcross(A.ang_vel, rA);
    const Vec3 vB2 = B ? (B->vel + vcross(B->ang_vel, rB)) : Vec3{};
    const Vec3 rv2 = vA2 - vB2;
    const Vec3 vt  = rv2 - cm.normal * vdot(rv2, cm.normal);
    const Fx vt_len = vlen(vt);
    if (vt_len > 64) {
        const Vec3 t = {fx_div(vt.x, vt_len), fx_div(vt.y, vt_len), fx_div(vt.z, vt_len)};
        const Vec3 rAxT = vcross(rA, t);
        const Vec3 rBxT = vcross(rB, t);
        Fx k_tan = inv_mA + inv_mB +
                   fx_mul(vlen_sq(rAxT), inv_iA) +
                   fx_mul(vlen_sq(rBxT), inv_iB);
        if (k_tan > 16) {
            Fx jt = -fx_div(vt_len, k_tan);
            const Fx mu = B ? ((A.friction + B->friction) >> 1) : A.friction;
            const Fx max_f = fx_mul(j, mu);
            jt = fx_clamp(jt, -max_f, max_f);
            const Vec3 f_imp = t * jt;
            if (inv_mA > 0) {
                A.vel     += f_imp * inv_mA;
                A.ang_vel += vcross(rA, f_imp) * inv_iA;
            }
            if (B && inv_mB > 0) {
                B->vel     -= f_imp * inv_mB;
                B->ang_vel -= vcross(rB, f_imp) * inv_iB;
            }
        }
    }
}

// Project OBB onto unit axis -> half-extent radius
inline Fx obb_radius_on_axis(const Mat3& R, Vec3 he, Vec3 axis) noexcept {
    return fx_mul(he.x, fx_abs(vdot(R.c0, axis))) +
           fx_mul(he.y, fx_abs(vdot(R.c1, axis))) +
           fx_mul(he.z, fx_abs(vdot(R.c2, axis)));
}

// Closest point on OBB to world point p
inline Vec3 closest_point_obb(const RigidBody& box, const Mat3& R, Vec3 p) noexcept {
    const Vec3 d = p - box.pos;
    const Fx lx = fx_clamp(vdot(d, R.c0), -box.half_extents.x, box.half_extents.x);
    const Fx ly = fx_clamp(vdot(d, R.c1), -box.half_extents.y, box.half_extents.y);
    const Fx lz = fx_clamp(vdot(d, R.c2), -box.half_extents.z, box.half_extents.z);
    return box.pos + R.c0 * lx + R.c1 * ly + R.c2 * lz;
}

// Generate all active contact manifolds for the world
int generate_contacts(const WorldState& w,
                      const Mat3* rot_mats,
                      ContactManifold* out,
                      int max_out) noexcept {
    int count = 0;
    const int n = static_cast<int>(w.body_count);

    // 1. Ground plane y = 0 contacts
    for (int i = 0; i < n && count < max_out; ++i) {
        const RigidBody& b = w.bodies[i];
        if (!b.active || b.inv_mass == 0) continue;
        if (b.shape == SHAPE_SPHERE) {
            const Fx pen = b.half_extents.x - b.pos.y;
            if (pen > 0) {
                out[count++] = ContactManifold{
                    i, -1, {0, kOne, 0}, {b.pos.x, 0, b.pos.z}, pen
                };
            }
        } else {
            // Test all 8 OBB corners against y = 0
            const Mat3& R = rot_mats[i];
            const Vec3 ex = R.c0 * b.half_extents.x;
            const Vec3 ey = R.c1 * b.half_extents.y;
            const Vec3 ez = R.c2 * b.half_extents.z;
            // Broadphase Y check
            const Fx max_y = fx_abs(ex.y) + fx_abs(ey.y) + fx_abs(ez.y);
            if (b.pos.y - max_y > 0) continue;

            for (int sx = -1; sx <= 1; sx += 2) {
                for (int sy = -1; sy <= 1; sy += 2) {
                    for (int sz = -1; sz <= 1; sz += 2) {
                        if (count >= max_out) break;
                        Vec3 corner = b.pos;
                        if (sx > 0) corner += ex; else corner -= ex;
                        if (sy > 0) corner += ey; else corner -= ey;
                        if (sz > 0) corner += ez; else corner -= ez;
                        if (corner.y < 0) {
                            out[count++] = ContactManifold{
                                i, -1, {0, kOne, 0}, {corner.x, 0, corner.z}, -corner.y
                            };
                        }
                    }
                }
            }
        }
    }

    // 2. Body-vs-Body contacts
    for (int i = 0; i < n && count < max_out; ++i) {
        const RigidBody& A = w.bodies[i];
        if (!A.active) continue;
        const Fx rA_bound = (A.shape == SHAPE_SPHERE)
            ? A.half_extents.x
            : (A.half_extents.x + A.half_extents.y + A.half_extents.z);

        for (int j = i + 1; j < n && count < max_out; ++j) {
            const RigidBody& B = w.bodies[j];
            if (!B.active) continue;
            if (A.inv_mass == 0 && B.inv_mass == 0) continue;

            const Fx rB_bound = (B.shape == SHAPE_SPHERE)
                ? B.half_extents.x
                : (B.half_extents.x + B.half_extents.y + B.half_extents.z);
            const Vec3 dp = A.pos - B.pos;
            const Fx sum_r = rA_bound + rB_bound;
            if (fx_abs(dp.x) > sum_r || fx_abs(dp.y) > sum_r || fx_abs(dp.z) > sum_r) continue;

            if (A.shape == SHAPE_SPHERE && B.shape == SHAPE_SPHERE) {
                const Fx d2 = vlen_sq(dp);
                const Fx sr = A.half_extents.x + B.half_extents.x;
                if (d2 < fx_mul(sr, sr)) {
                    const Fx d = fx_sqrt(d2);
                    const Vec3 nrm = (d > 64) ? Vec3{fx_div(dp.x, d), fx_div(dp.y, d), fx_div(dp.z, d)} : Vec3{0, kOne, 0};
                    const Vec3 pt = B.pos + nrm * B.half_extents.x;
                    out[count++] = ContactManifold{i, j, nrm, pt, sr - d};
                }
            } else if (A.shape == SHAPE_SPHERE && B.shape == SHAPE_BOX) {
                const Vec3 cp = closest_point_obb(B, rot_mats[j], A.pos);
                const Vec3 diff = A.pos - cp;
                const Fx d2 = vlen_sq(diff);
                const Fx rad = A.half_extents.x;
                if (d2 < fx_mul(rad, rad)) {
                    const Fx d = fx_sqrt(d2);
                    const Vec3 nrm = (d > 64) ? Vec3{fx_div(diff.x, d), fx_div(diff.y, d), fx_div(diff.z, d)} : vnorm(dp);
                    out[count++] = ContactManifold{i, j, nrm, cp, rad - d};
                }
            } else if (A.shape == SHAPE_BOX && B.shape == SHAPE_SPHERE) {
                const Vec3 cp = closest_point_obb(A, rot_mats[i], B.pos);
                const Vec3 diff = cp - B.pos; // points from B to A
                const Fx d2 = vlen_sq(diff);
                const Fx rad = B.half_extents.x;
                if (d2 < fx_mul(rad, rad)) {
                    const Fx d = fx_sqrt(d2);
                    const Vec3 nrm = (d > 64) ? Vec3{fx_div(diff.x, d), fx_div(diff.y, d), fx_div(diff.z, d)} : vnorm(dp);
                    out[count++] = ContactManifold{i, j, nrm, cp, rad - d};
                }
            } else {
                // OBB vs OBB: 6 face-axis SAT (fast, stable for architectural stacks & dominoes)
                const Mat3& RA = rot_mats[i];
                const Mat3& RB = rot_mats[j];
                const Vec3 axes[6] = {RA.c0, RA.c1, RA.c2, RB.c0, RB.c1, RB.c2};
                Fx min_pen = 1LL << 40;
                int best_axis = -1;
                bool separated = false;
                for (int k = 0; k < 6; ++k) {
                    const Vec3 ax = axes[k];
                    const Fx dist = fx_abs(vdot(dp, ax));
                    const Fx rA = obb_radius_on_axis(RA, A.half_extents, ax);
                    const Fx rB = obb_radius_on_axis(RB, B.half_extents, ax);
                    const Fx pen = (rA + rB) - dist;
                    if (pen <= 0) { separated = true; break; }
                    if (pen < min_pen) {
                        min_pen = pen;
                        best_axis = k;
                    }
                }
                if (separated || best_axis < 0) continue;

                Vec3 nrm = axes[best_axis];
                if (vdot(dp, nrm) < 0) nrm = -nrm; // ensure normal points B -> A

                // Compute symmetric contact point via mutual closest points projected to overlap midpoint
                const Vec3 pOnA = closest_point_obb(A, RA, B.pos);
                const Vec3 pOnB = closest_point_obb(B, RB, A.pos);
                const Vec3 pt{
                    (pOnA.x + pOnB.x) >> 1,
                    (pOnA.y + pOnB.y) >> 1,
                    (pOnA.z + pOnB.z) >> 1
                };
                out[count++] = ContactManifold{i, j, nrm, pt, min_pen};
            }
        }
    }
    return count;
}

void solve_constraints(WorldState& w) noexcept {
    for (uint32_t ci = 0; ci < w.constraint_count; ++ci) {
        const DistConstraint& c = w.constraints[ci];
        if (!c.active || c.body_b < 0) continue;
        RigidBody& B = w.bodies[c.body_b];
        RigidBody* A = (c.body_a >= 0) ? &w.bodies[c.body_a] : nullptr;

        const Vec3 pA = A ? (A->pos + mat3_mul(mat3_from_quat(A->rot), c.anchor_a)) : c.anchor_a;
        const Vec3 pB = B.pos + mat3_mul(mat3_from_quat(B.rot), c.anchor_b);
        const Vec3 delta = pB - pA;
        const Fx dist = vlen(delta);
        if (dist <= 64) continue;

        const Vec3 n = {fx_div(delta.x, dist), fx_div(delta.y, dist), fx_div(delta.z, dist)};
        const Fx err = dist - c.length;
        const Fx inv_mA = A ? A->inv_mass : 0;
        const Fx inv_mB = B.inv_mass;
        const Fx w_sum = inv_mA + inv_mB;
        if (w_sum <= 0) continue;

        // Position projection + velocity projection along rod axis
        const Fx corr = fx_div(err, w_sum);
        if (A && inv_mA > 0) A->pos += n * fx_mul(corr, inv_mA);
        if (inv_mB > 0)      B.pos  -= n * fx_mul(corr, inv_mB);

        const Vec3 vA = A ? A->vel : Vec3{};
        const Fx rel_v = vdot(B.vel - vA, n);
        const Fx j = fx_div(-rel_v, w_sum);
        if (A && inv_mA > 0) A->vel -= n * fx_mul(j, inv_mA);
        if (inv_mB > 0)      B.vel  += n * fx_mul(j, inv_mB);
    }
}

} // namespace

// =============================================================================
// 48kHz Zero-Trig Coupled-Form Hertzian Modal Contact Audio Synthesizer
// =============================================================================
void HertzianAudioSynth::reset() noexcept {
    for (auto& v : voices_) v = ModalVoice{};
    std::memset(delay_l_, 0, sizeof(delay_l_));
    std::memset(delay_r_, 0, sizeof(delay_r_));
    delay_idx_ = 0;
    dc_x_l_ = dc_y_l_ = dc_x_r_ = dc_y_r_ = 0.0f;
}

void HertzianAudioSynth::trigger(const ContactAudioEvent& ev) noexcept {
    if (!enabled_) return;
    if (focus_universe_ >= 0 && static_cast<int>(ev.universe) != focus_universe_) return;
    if (ev.rel_vn < 0.45f) return;

    // Physical material parameters (Young's modulus GPa, density, fundamental Hz, damping)
    struct MatAcoustic {
        float f0;
        float damp;
        float bright;
        float ratios[kModalModes];
    };
    static constexpr MatAcoustic kMats[4] = {
        // 0: Obsidian Glass — crisp crystalline shell eigenmodes
        {540.0f, 3.6f, 0.92f, {1.00f, 1.58f, 2.32f, 3.19f, 4.11f, 5.27f, 6.48f, 7.93f}},
        // 1: Brushed Titanium — metallic bell/bar overtones
        {420.0f, 2.2f, 0.85f, {1.00f, 2.01f, 2.76f, 3.98f, 5.40f, 6.82f, 8.15f, 9.61f}},
        // 2: Cast Stone — architectural low-mid block resonance
        {195.0f, 7.8f, 0.45f, {1.00f, 1.41f, 1.89f, 2.47f, 3.12f, 3.85f, 4.62f, 5.41f}},
        // 3: Amber Crystal — luminous high-Q harmonic chime
        {690.0f, 1.9f, 0.98f, {1.00f, 1.50f, 2.24f, 3.00f, 4.02f, 5.18f, 6.31f, 7.72f}},
    };

    const MatAcoustic& mA = kMats[ev.mat_a & 3u];
    const MatAcoustic& mB = kMats[ev.mat_b & 3u];

    // Pick voice slot (round-robin or steal quietest)
    ModalVoice& v = voices_[next_voice_ % kAudioVoices];
    ++next_voice_;
    v = ModalVoice{};
    v.active   = true;
    v.universe = ev.universe;

    // Velocity-scaled impact amplitude + mass pitch scaling (bigger mass -> lower f0)
    const float mass_scale = det_clamp_f(1.0f / det_sqrt_f(det_clamp_f(ev.eff_mass, 0.2f, 12.0f)), 0.52f, 1.55f);
    // Subtle universe harmonic detuning when all 4 universes ring together (makes bifurcation audible!)
    static constexpr float kUniDetune[4] = {1.000f, 1.018f, 0.984f, 1.037f};
    const float detune = (focus_universe_ < 0) ? kUniDetune[ev.universe & 3u] : 1.0f;

    const float vel_norm = det_clamp_f(ev.rel_vn / 11.0f, 0.04f, 1.0f);
    const float amp = vel_norm * vel_norm * 0.26f;

    // Hertzian contact pulse duration T_c in samples (0.35 ms .. 2.8 ms @ 48 kHz)
    const float tc_sec = det_clamp_f(0.0018f / det_sqrt_f(det_clamp_f(ev.rel_vn, 0.4f, 18.0f)), 0.00035f, 0.0028f);
    v.hertz_rem = static_cast<int>(tc_sec * static_cast<float>(kSampleRate));
    if (v.hertz_rem < 12) v.hertz_rem = 12;
    const float hw = 3.14159265f / static_cast<float>(v.hertz_rem);
    v.hertz_sin = 0.0f;
    v.hertz_cos = 1.0f;
    v.hertz_cos_step = det_cos_f(hw);
    v.hertz_sin_step = det_sin_f(hw);
    v.hertz_amp = amp * (heavy_ ? 0.90f : 0.42f);
    // Challenge voicing: a heavy strike excites a low structural mode under the material's own partials
    const float weight = heavy_ ? det_clamp_f(ev.eff_mass * 0.12f, 0.15f, 1.0f) * vel_norm : 0.0f;

    // Stereo panning: spatial X + universe quad-stereo offset when in 4-world mix
    static constexpr float kUniPan[4] = {-0.45f, 0.45f, -0.30f, 0.30f};
    float pan = det_clamp_f(ev.pos_x * 0.10f + (focus_universe_ < 0 ? kUniPan[ev.universe & 3u] : 0.0f), -0.92f, 0.92f);
    const float ang = (pan + 1.0f) * 0.78539816f; // [0, pi/2]
    v.pan_l = det_cos_f(ang);
    v.pan_r = det_sin_f(ang);

    int max_frames = 0;
    for (int m = 0; m < kModalModes; ++m) {
        const MatAcoustic& src = (m & 1) ? mB : mA;
        const bool sub_mode = heavy_ && m == 0;
        const float freq = sub_mode ? 104.0f * mass_scale * detune
                                    : det_clamp_f(src.f0 * src.ratios[m] * mass_scale * detune * (heavy_ ? 0.62f : 1.0f), 65.0f, 14500.0f);
        const float w = (6.28318530718f * freq) / static_cast<float>(kSampleRate);
        v.w_cos[m] = det_cos_f(w);
        v.w_sin[m] = det_sin_f(w);
        // Mode-dependent damping rate (higher modes decay faster per viscoelastic beta)
        const float damp_hz = sub_mode ? 11.0f : src.damp * (heavy_ ? 1.9f : 1.0f) * (1.0f + 0.55f * static_cast<float>(m));
        v.decay[m] = det_exp_neg_f(damp_hz / static_cast<float>(kSampleRate));
        // Hertzian pulse excites lower modes strongly, sharp impacts excite high modes
        const float rolloff = 1.0f / (1.0f + static_cast<float>(m) * (1.35f - 0.7f * src.bright * vel_norm));
        v.gain[m] = sub_mode ? 0.36f * weight : amp * rolloff * (heavy_ ? 0.42f : 1.0f / 3.2f);
        v.s[m] = 0.0f;
        v.c[m] = 0.0f;
        const int est = static_cast<int>((4.5f / damp_hz) * static_cast<float>(kSampleRate));
        if (est > max_frames) max_frames = est;
    }
    v.remaining = (max_frames > 48000) ? 48000 : ((max_frames < 2400) ? 2400 : max_frames);
}

void HertzianAudioSynth::render_stereo(float* out_interleaved, int frames) noexcept {
    if (frames > kMaxAudioFrames) frames = kMaxAudioFrames;
    if (!enabled_) {
        std::memset(out_interleaved, 0, static_cast<size_t>(frames) * 2u * sizeof(float));
        return;
    }

    for (int f = 0; f < frames; ++f) {
        float mix_l = 0.0f;
        float mix_r = 0.0f;

        for (int vi = 0; vi < kAudioVoices; ++vi) {
            ModalVoice& v = voices_[vi];
            if (!v.active) continue;

            // 1. Hertzian contact pulse F(t) = A * sin^(3/2)(pi*t/T_c) via zero-trig coupled oscillator
            float force = 0.0f;
            if (v.hertz_rem > 0) {
                const float s_pos = v.hertz_sin > 0.0f ? v.hertz_sin : 0.0f;
                // sin^(3/2) = s * sqrt(s)
                force = v.hertz_amp * s_pos * det_sqrt_f(s_pos);
                const float ns = v.hertz_sin * v.hertz_cos_step + v.hertz_cos * v.hertz_sin_step;
                const float nc = v.hertz_cos * v.hertz_cos_step - v.hertz_sin * v.hertz_sin_step;
                v.hertz_sin = ns;
                v.hertz_cos = nc;
                --v.hertz_rem;
            }

            // 2. 8-mode Coupled-Form Modal Resonator Bank (ZERO sin/cos in sample loop!)
            float sample = force * 0.35f; // direct transient radiation
            for (int m = 0; m < kModalModes; ++m) {
                // Inject Hertzian force impulse into cosine velocity state
                const float cs = v.c[m] + force * v.gain[m];
                const float sn = v.s[m];
                const float r  = v.decay[m];
                const float ns = (sn * v.w_cos[m] + cs * v.w_sin[m]) * r;
                const float nc = (cs * v.w_cos[m] - sn * v.w_sin[m]) * r;
                v.s[m] = ns;
                v.c[m] = nc;
                sample += ns;
            }

            mix_l += sample * v.pan_l;
            mix_r += sample * v.pan_r;

            if (--v.remaining <= 0) {
                v.active = false;
            }
        }

        // 3. Subtle architectural room early-reflection tail (cross-coupled stereo feedback)
        const int tap1 = (delay_idx_ - 1327 + kDelayLen) & (kDelayLen - 1);
        const int tap2 = (delay_idx_ - 2113 + kDelayLen) & (kDelayLen - 1);
        const int tap3 = (delay_idx_ - 3499 + kDelayLen) & (kDelayLen - 1);
        const float refl_l = 0.22f * delay_r_[tap1] + 0.14f * delay_l_[tap2] + 0.08f * delay_r_[tap3];
        const float refl_r = 0.22f * delay_l_[tap1] + 0.14f * delay_r_[tap2] + 0.08f * delay_l_[tap3];
        delay_l_[delay_idx_] = mix_l + refl_l * 0.42f;
        delay_r_[delay_idx_] = mix_r + refl_r * 0.42f;
        delay_idx_ = (delay_idx_ + 1) & (kDelayLen - 1);

        float out_l = mix_l + refl_l * 0.32f;
        float out_r = mix_r + refl_r * 0.32f;

        // 4. DC Blocker + Soft Cubic True-Peak Limiter (zero clipping)
        const float dcl = out_l - dc_x_l_ + 0.995f * dc_y_l_;
        dc_x_l_ = out_l; dc_y_l_ = dcl;
        const float dcr = out_r - dc_x_r_ + 0.995f * dc_y_r_;
        dc_x_r_ = out_r; dc_y_r_ = dcr;

        auto soft_limit = [](float x) noexcept -> float {
            if (x > 0.85f) return 0.85f + 0.12f * ((x - 0.85f) / (1.0f + (x - 0.85f)));
            if (x < -0.85f) return -0.85f + 0.12f * ((x + 0.85f) / (1.0f - (x + 0.85f)));
            return x;
        };

        out_interleaved[f * 2]     = soft_limit(dcl * 1.15f);
        out_interleaved[f * 2 + 1] = soft_limit(dcr * 1.15f);
    }
}

// =============================================================================
// Multiverse Presets (All pure Q16.16 deterministic geometry)
// =============================================================================
void MultiverseEngine::build_preset(WorldState& w, uint64_t seed, int preset) noexcept {
    w = WorldState{};
    w.seed   = seed;
    w.preset = preset;
    w.tick   = 0;

    if (preset == PRESET_CATHEDRAL) {
        // Architectural Obsidian & Amber Glass Spire + Cantilevered Bridge (48 bodies)
        // Base stone plinth
        add_body(w, {0, fx_from_milli(220), 0}, {fx_from_milli(2600), fx_from_milli(220), fx_from_milli(1600)},
                 0, SHAPE_BOX, MAT_STONE, fx_from_milli(200), fx_from_milli(700));

        // 5 cross-braced structural tiers of smoked obsidian pillars + horizontal lintels
        Fx y = fx_from_milli(440);
        for (int tier = 0; tier < 5; ++tier) {
            const Fx span = fx_from_milli(1700 - tier * 170);
            const Fx p_h  = fx_from_milli(440);
            const Fx p_w  = fx_from_milli(210);
            const Fx p_d  = fx_from_milli(420);
            const uint32_t pillar_mat = (tier == 2 || tier == 4) ? MAT_AMBER : MAT_OBSIDIAN;

            // Left & right twin columns
            add_body(w, {-span, y + p_h, -fx_from_milli(480)}, {p_w, p_h, p_d}, fx_from_milli(2200), SHAPE_BOX, pillar_mat);
            add_body(w, {-span, y + p_h,  fx_from_milli(480)}, {p_w, p_h, p_d}, fx_from_milli(2200), SHAPE_BOX, pillar_mat);
            add_body(w, { span, y + p_h, -fx_from_milli(480)}, {p_w, p_h, p_d}, fx_from_milli(2200), SHAPE_BOX, pillar_mat);
            add_body(w, { span, y + p_h,  fx_from_milli(480)}, {p_w, p_h, p_d}, fx_from_milli(2200), SHAPE_BOX, pillar_mat);

            // Central core buttress on lower tiers
            if (tier < 3) {
                add_body(w, {0, y + p_h, 0}, {fx_from_milli(260), p_h, fx_from_milli(680)},
                         fx_from_milli(2600), SHAPE_BOX, MAT_STONE);
            }

            // Bridging lintel beams across columns
            const Fx lintel_h = fx_from_milli(150);
            const Fx lintel_y = y + p_h * 2 + lintel_h;
            add_body(w, {0, lintel_y, -fx_from_milli(480)}, {span + fx_from_milli(340), lintel_h, fx_from_milli(380)},
                     fx_from_milli(2800), SHAPE_BOX, MAT_OBSIDIAN);
            add_body(w, {0, lintel_y,  fx_from_milli(480)}, {span + fx_from_milli(340), lintel_h, fx_from_milli(380)},
                     fx_from_milli(2800), SHAPE_BOX, MAT_OBSIDIAN);

            y = lintel_y + lintel_h;
        }

        // Optical Amber Prism Capstone Spire
        add_body(w, {0, y + fx_from_milli(420), 0}, {fx_from_milli(480), fx_from_milli(420), fx_from_milli(480)},
                 fx_from_milli(1900), SHAPE_BOX, MAT_AMBER);
        add_body(w, {0, y + fx_from_milli(1140), 0}, {fx_from_milli(240), fx_from_milli(300), fx_from_milli(240)},
                 fx_from_milli(1100), SHAPE_BOX, MAT_AMBER);

        // Side flanking glass monoliths
        for (int s = -1; s <= 1; s += 2) {
            for (int k = 0; k < 3; ++k) {
                add_body(w, {s * fx_from_milli(3150), fx_from_milli(520 + k * 1040), 0},
                         {fx_from_milli(260), fx_from_milli(520), fx_from_milli(520)},
                         fx_from_milli(1600), SHAPE_BOX, (k == 2) ? MAT_AMBER : MAT_OBSIDIAN);
            }
        }
    } else if (preset == PRESET_DOMINO) {
        // Domino Bifurcation: central trunk splitting into 3 diverging architectural waves + amber target stack
        const Vec3 dom_he{fx_from_milli(95), fx_from_milli(680), fx_from_milli(340)};
        // Trunk: 10 dominoes from x = -4.8 to x = -0.3
        for (int i = 0; i < 10; ++i) {
            const Fx x = fx_from_milli(-4600 + i * 480);
            int idx = add_body(w, {x, dom_he.y, 0}, dom_he, fx_from_milli(1200), SHAPE_BOX,
                               (i == 0 || i == 9) ? MAT_AMBER : MAT_OBSIDIAN,
                               fx_from_milli(280), fx_from_milli(480));
            if (i == 0 && idx >= 0) {
                // Slight forward lean so the wave starts smoothly even before fork
                w.bodies[idx].rot = q_from_axis_angle({0, 0, kOne}, -fx_from_milli(180));
                w.bodies[idx].vel = {fx_from_milli(900), 0, 0};
            }
        }
        // 3 Fan Branches: upper (+Z), center (0), lower (-Z)
        for (int br = -1; br <= 1; ++br) {
            const Fx angle = br * fx_from_milli(430); // +/- 24.6 deg
            const Fx ca = fx_cos(angle), sa = fx_sin(angle);
            for (int i = 0; i < 11; ++i) {
                const Fx d = fx_from_milli(460 + i * 470);
                const Fx x = fx_from_milli(-100) + fx_mul(ca, d);
                const Fx z = fx_mul(sa, d) + br * fx_from_milli(240);
                const uint32_t mat = (i % 4 == 3) ? MAT_AMBER : MAT_OBSIDIAN;
                int idx = add_body(w, {x, dom_he.y, z}, dom_he, fx_from_milli(1150), SHAPE_BOX, mat,
                                   fx_from_milli(300), fx_from_milli(460));
                if (idx >= 0) {
                    w.bodies[idx].rot = q_from_axis_angle({0, kOne, 0}, -angle);
                }
            }
            // Crystal target monolith at end of each branch
            const Fx end_d = fx_from_milli(5850);
            const Fx tx = fx_from_milli(-100) + fx_mul(ca, end_d);
            const Fx tz = fx_mul(sa, end_d) + br * fx_from_milli(240);
            for (int lv = 0; lv < 3; ++lv) {
                add_body(w, {tx, fx_from_milli(360 + lv * 720), tz},
                         {fx_from_milli(320), fx_from_milli(360), fx_from_milli(320)},
                         fx_from_milli(1400), SHAPE_BOX, (lv == 2) ? MAT_AMBER : MAT_STONE);
            }
        }
    } else if (preset == PRESET_PENDULUM) {
        // Pendulum Chaos: Twin high-energy double pendulums suspended over an obsidian crystal gallery
        const Fx rail_y = fx_from_milli(6400);
        const Fx L1 = fx_from_milli(2050);
        const Fx L2 = fx_from_milli(1950);

        // Two overhead anchor crossbars (static)
        add_body(w, {-fx_from_milli(1600), rail_y, 0}, {fx_from_milli(320), fx_from_milli(120), fx_from_milli(620)},
                 0, SHAPE_BOX, MAT_STONE);
        add_body(w, { fx_from_milli(1600), rail_y, 0}, {fx_from_milli(320), fx_from_milli(120), fx_from_milli(620)},
                 0, SHAPE_BOX, MAT_STONE);

        // Twin double pendulums starting near-horizontal (high chaotic Lyapunov exponent!)
        for (int p = 0; p < 2; ++p) {
            const Fx ax = (p == 0) ? -fx_from_milli(1600) : fx_from_milli(1600);
            const Fx dir = (p == 0) ? -kOne : kOne;
            const Vec3 anchor{ax, rail_y, 0};
            // Arm 1 angled upward-outward
            const Vec3 p1{ax + fx_mul(dir, fx_from_milli(1920)), rail_y + fx_from_milli(710), 0};
            // Arm 2 angled further out
            const Vec3 p2{p1.x + fx_mul(dir, fx_from_milli(1550)), p1.y - fx_from_milli(1180), fx_from_milli((p == 0) ? 180 : -180)};

            int b1 = add_body(w, p1, {fx_from_milli(340), fx_from_milli(340), fx_from_milli(340)},
                              fx_from_milli(4500), SHAPE_SPHERE, MAT_TITANIUM, fx_from_milli(750), fx_from_milli(200));
            int b2 = add_body(w, p2, {fx_from_milli(420), fx_from_milli(420), fx_from_milli(420)},
                              fx_from_milli(5500), SHAPE_SPHERE, MAT_AMBER, fx_from_milli(820), fx_from_milli(200));
            add_constraint(w, -1, b1, anchor, {0, 0, 0}, L1);
            add_constraint(w, b1, b2, {0, 0, 0}, {0, 0, 0}, L2);
        }

        // Obsidian & Amber Glass Gallery beneath the sweeping pendulum arcs (36 bodies)
        for (int col = -3; col <= 3; ++col) {
            for (int row = -1; row <= 1; row += 2) {
                for (int h = 0; h < 2; ++h) {
                    const Fx x = col * fx_from_milli(840);
                    const Fx z = row * fx_from_milli(520);
                    const Fx y = fx_from_milli(460 + h * 920);
                    const uint32_t mat = ((col + h) % 3 == 0) ? MAT_AMBER : MAT_OBSIDIAN;
                    add_body(w, {x, y, z}, {fx_from_milli(210), fx_from_milli(460), fx_from_milli(210)},
                             fx_from_milli(1100), SHAPE_BOX, mat, fx_from_milli(400), fx_from_milli(500));
                }
            }
        }
    } else {
        // PRESET_CRADLE: 7-Sphere Titanium & Amber Precision Newton Cradle + flanking crystal towers
        const Fx rail_y = fx_from_milli(5300);
        const Fx rope_l = fx_from_milli(3350);
        const Fx rad    = fx_from_milli(390);
        const Fx pitch  = rad * 2 + fx_from_milli(12);

        // Overhead rail bar
        add_body(w, {0, rail_y, 0}, {fx_from_milli(3200), fx_from_milli(110), fx_from_milli(180)},
                 0, SHAPE_BOX, MAT_STONE);

        // 7 suspended precision spheres
        for (int i = 0; i < 7; ++i) {
            const Fx x0 = (i - 3) * pitch;
            Vec3 pos{x0, rail_y - rope_l, 0};
            if (i == 0) {
                // Pull leftmost striker sphere up to 52 deg
                const Fx ang = fx_from_milli(910);
                pos.x = x0 - fx_mul(rope_l, fx_sin(ang));
                pos.y = rail_y - fx_mul(rope_l, fx_cos(ang));
            } else if (i == 1) {
                // Pull second sphere up to 48 deg for massive dual-impulse transfer
                const Fx ang = fx_from_milli(840);
                pos.x = x0 - fx_mul(rope_l, fx_sin(ang));
                pos.y = rail_y - fx_mul(rope_l, fx_cos(ang));
            }
            const uint32_t mat = (i == 0 || i == 6) ? MAT_AMBER : MAT_TITANIUM;
            int bi = add_body(w, pos, {rad, rad, rad}, fx_from_milli(4200), SHAPE_SPHERE, mat,
                              fx_from_milli(960), fx_from_milli(80));
            add_constraint(w, -1, bi, {x0, rail_y, 0}, {0, 0, 0}, rope_l);
        }

        // Flanking crystal glass towers right in the rebound arc of sphere 6!
        for (int lv = 0; lv < 5; ++lv) {
            add_body(w, {fx_from_milli(3550), fx_from_milli(420 + lv * 840), -fx_from_milli(380)},
                     {fx_from_milli(250), fx_from_milli(420), fx_from_milli(250)},
                     fx_from_milli(950), SHAPE_BOX, (lv == 4) ? MAT_AMBER : MAT_OBSIDIAN);
            add_body(w, {fx_from_milli(3550), fx_from_milli(420 + lv * 840),  fx_from_milli(380)},
                     {fx_from_milli(250), fx_from_milli(420), fx_from_milli(250)},
                     fx_from_milli(950), SHAPE_BOX, (lv == 4) ? MAT_AMBER : MAT_OBSIDIAN);
            add_body(w, {fx_from_milli(4300), fx_from_milli(420 + lv * 840), 0},
                     {fx_from_milli(270), fx_from_milli(420), fx_from_milli(460)},
                     fx_from_milli(1100), SHAPE_BOX, (lv % 2 == 0) ? MAT_OBSIDIAN : MAT_AMBER);
        }
    }

    w.state_hash = compute_world_hash(w);
}

// Precision Cleave fortress. Geometry comes from the seed and is identical in all four universes;
// only gravity and material differ. No per-universe random perturbation: same shot, four laws.
void MultiverseEngine::build_challenge(WorldState& w, uint64_t seed, int universe_idx) noexcept {
    w = WorldState{};
    w.seed   = seed;
    w.preset = PRESET_CHALLENGE;
    const ChallengeLaw& law = kLaws[universe_idx & 3];
    SplitMix64 rng{seed ^ 0x434C454156453031ULL}; // "CLEAVE01"

    const Fx base_yaw = rng.next_signed_fx(kHalfPiFx >> 1);
    const Fx cy = fx_cos(base_yaw), sy = fx_sin(base_yaw);
    const Quat base_rot = q_from_axis_angle({0, kOne, 0}, base_yaw);
    const Fx seam = fx_from_milli(4); // blocks overlap by 4 mm so a contact exists at every joint

    auto place = [&](Fx x, Fx y, Fx z, Vec3 he, uint32_t mat) {
        // 1.0 density unit = 1000 kg per 1 m^3 half-scale block, scaled down for solver range
        const Fx vol  = fx_mul(fx_mul(he.x, he.y), he.z) * 8;
        const Fx mass = fx_max(fx_mul(fx_mul(vol, fx_from_milli(2600)), fx_from_milli(law.density_milli)), fx_from_milli(300));
        const int i = add_body(w, {fx_mul(cy, x) + fx_mul(sy, z), y, fx_mul(cy, z) - fx_mul(sy, x)}, he, mass,
                               SHAPE_BOX, mat, fx_from_milli(law.restitution_milli), fx_from_milli(law.friction_milli));
        if (i >= 0) {
            w.bodies[i].rot = base_rot;
            w.bodies[i].active = kBodyAsleep;
        }
        return i;
    };
    const uint32_t cap_mat = (law.material == MAT_AMBER) ? MAT_TITANIUM : MAT_AMBER;

    // Central obelisk: seven tapered drums and a capstone
    const Fx ox = rng.next_signed_fx(fx_from_milli(450));
    const Fx oz = rng.next_signed_fx(fx_from_milli(450));
    Fx y = 0;
    for (int k = 0; k < 7; ++k) {
        const Fx hw = fx_from_milli(640 - k * 42);
        const Fx hh = fx_from_milli(430);
        place(ox, y + hh, oz, {hw, hh, hw}, law.material);
        y += hh * 2 - seam;
    }
    place(ox, y + fx_from_milli(300), oz, {fx_from_milli(270), fx_from_milli(300), fx_from_milli(270)}, cap_mat);

    // Two gates: four corner towers, bridged by a heavy lintel along z
    Fx gate_x[2]{}, gate_z = 0;
    for (int g = 0; g < 2; ++g) {
        const int side = g ? 1 : -1;
        const int floors = 3 + static_cast<int>(rng.next() % 2ULL); // 3..4
        const Fx gx = side * (fx_from_milli(2350)) + rng.next_signed_fx(fx_from_milli(300));
        const Fx gz = fx_from_milli(1500) + rng.next_signed_fx(fx_from_milli(200));
        gate_x[g] = gx; gate_z = fx_max(gate_z, gz);
        const Vec3 he{fx_from_milli(360), fx_from_milli(480), fx_from_milli(360)};
        Fx ty = 0;
        for (int f = 0; f < floors; ++f) {
            place(gx, ty + he.y, -gz, he, law.material);
            place(gx, ty + he.y,  gz, he, law.material);
            ty += he.y * 2 - seam;
        }
        place(gx, ty + fx_from_milli(190), 0, {fx_from_milli(330), fx_from_milli(190), gz + fx_from_milli(420)}, law.material);
        ty += fx_from_milli(380) - seam;
        place(gx, ty + fx_from_milli(260), 0, {fx_from_milli(260), fx_from_milli(260), fx_from_milli(260)}, cap_mat);
    }

    // Curtain walls along x, one or two courses high
    for (int s = -1; s <= 1; s += 2) {
        const int courses = 1 + static_cast<int>(rng.next() % 2ULL);
        const Fx zz = s * (gate_z + fx_from_milli(60));
        const Fx half = (gate_x[1] - gate_x[0]) / 4 - fx_from_milli(200);
        Fx wy = 0;
        for (int k = 0; k < courses; ++k) {
            const Fx hh = fx_from_milli(400);
            const Fx mid = (gate_x[0] + gate_x[1]) >> 1;
            place(mid - half, wy + hh, zz, {half - fx_from_milli(12), hh, fx_from_milli(210)}, law.material);
            place(mid + half, wy + hh, zz, {half - fx_from_milli(12), hh, fx_from_milli(210)}, law.material);
            wy += hh * 2 - seam;
        }
    }
    w.state_hash = compute_world_hash(w);
}

void MultiverseEngine::apply_fork_perturbation(WorldState& w, int universe_idx, uint64_t seed) noexcept {
    SplitMix64 rng{seed ^ (0x9E3779B97F4A7C15ULL * static_cast<uint64_t>(universe_idx + 1)) ^ (w.tick << 7)};

    if (w.preset == PRESET_CATHEDRAL) {
        // Launch a high-energy titanium-amber kinetic projectile with 4 subtly perturbed angles & heights!
        static constexpr int64_t kYawOffsetMilli[4]   = {-240, 120, -480, 520};
        static constexpr int64_t kHeightOffsetMilli[4]= {0, 520, -380, 880};
        static constexpr int64_t kSpeedMilli[4]       = {16500, 17400, 15800, 18200};

        const Fx dy = fx_from_milli(2600 + kHeightOffsetMilli[universe_idx & 3]) + rng.next_signed_fx(fx_from_milli(180));
        const Fx dz = fx_from_milli(kYawOffsetMilli[universe_idx & 3]) + rng.next_signed_fx(fx_from_milli(140));
        const Vec3 origin{-fx_from_milli(6800), dy, dz * 3};
        const Vec3 target{0, fx_from_milli(2200 + kHeightOffsetMilli[universe_idx & 3] / 2), dz};
        const Vec3 dir = vnorm(target - origin);
        int bi = add_body(w, origin, {fx_from_milli(520), fx_from_milli(520), fx_from_milli(520)},
                          fx_from_milli(12500), SHAPE_SPHERE, MAT_AMBER, fx_from_milli(550), fx_from_milli(250));
        if (bi >= 0) {
            w.bodies[bi].vel = dir * fx_from_milli(kSpeedMilli[universe_idx & 3]);
            w.bodies[bi].hit_energy = kOne;
        }
    } else if (w.preset == PRESET_DOMINO) {
        // Perturb the leading kinetic wavefront & fire a secondary splitter marble toward the Y-junction
        static constexpr int64_t kAimZ[4] = {-950, 950, -180, 420};
        const Vec3 origin{-fx_from_milli(4200), fx_from_milli(1100), fx_from_milli(kAimZ[universe_idx & 3])};
        const Vec3 target{fx_from_milli(300), fx_from_milli(650), fx_from_milli(kAimZ[universe_idx & 3] * 2)};
        const Vec3 dir = vnorm(target - origin);
        int bi = add_body(w, origin, {fx_from_milli(340), fx_from_milli(340), fx_from_milli(340)},
                          fx_from_milli(5500), SHAPE_SPHERE, MAT_TITANIUM, fx_from_milli(650), fx_from_milli(180));
        if (bi >= 0) {
            w.bodies[bi].vel = dir * fx_from_milli(11200 + universe_idx * 450);
            w.bodies[bi].hit_energy = kOne;
        }
    } else if (w.preset == PRESET_PENDULUM) {
        // Subtle deterministic velocity perturbation to the 4 pendulum bobs -> dramatic Lyapunov chaos!
        static constexpr int64_t kKickX[4] = {-850, 950, -2100, 2250};
        static constexpr int64_t kKickZ[4] = {420, -580, 1280, -1350};
        for (uint32_t i = 0; i < w.body_count; ++i) {
            if (w.bodies[i].shape == SHAPE_SPHERE) {
                w.bodies[i].vel.x += fx_from_milli(kKickX[universe_idx & 3]) + rng.next_signed_fx(fx_from_milli(180));
                w.bodies[i].vel.z += fx_from_milli(kKickZ[universe_idx & 3]) + rng.next_signed_fx(fx_from_milli(180));
                w.bodies[i].hit_energy = kOne;
            }
        }
    } else {
        // PRESET_CRADLE: perturb striker velocities & add subtle lateral angle so rebound shatters towers differently
        static constexpr int64_t kBoostX[4] = {800, 2400, -900, 3800};
        static constexpr int64_t kBoostZ[4] = {0, 620, -680, 1180};
        for (uint32_t i = 0; i < w.body_count; ++i) {
            if (w.bodies[i].shape == SHAPE_SPHERE && w.bodies[i].material == MAT_AMBER) {
                w.bodies[i].vel.x += fx_from_milli(kBoostX[universe_idx & 3]);
                w.bodies[i].vel.z += fx_from_milli(kBoostZ[universe_idx & 3]);
                w.bodies[i].hit_energy = kOne;
            }
        }
    }
    w.state_hash = compute_world_hash(w);
}

void MultiverseEngine::spawn_projectile(WorldState& w, Vec3 origin, Vec3 dir, int universe_idx, uint64_t seed) noexcept {
    // Perturb launch direction subtly per universe so every click produces 4 diverging futures
    SplitMix64 rng{seed ^ (static_cast<uint64_t>(universe_idx + 1) * 0x517CC1B727220A95ULL) ^ (w.tick << 9)};
    static constexpr int64_t kSpreadX[4] = {0, 68, -68, 135};
    static constexpr int64_t kSpreadY[4] = {0, 52, -45, 95};
    Vec3 pdir = {
        dir.x + fx_from_milli(kSpreadX[universe_idx & 3]) + rng.next_signed_fx(fx_from_milli(18)),
        dir.y + fx_from_milli(kSpreadY[universe_idx & 3]) + rng.next_signed_fx(fx_from_milli(18)),
        dir.z + rng.next_signed_fx(fx_from_milli(24))
    };
    pdir = vnorm(pdir);

    int idx = -1;
    if (w.body_count < kMaxBodies) {
        idx = add_body(w, origin, {fx_from_milli(440), fx_from_milli(440), fx_from_milli(440)},
                       fx_from_milli(11000), SHAPE_SPHERE, MAT_AMBER, fx_from_milli(600), fx_from_milli(240));
    } else {
        // Recycle last body if full
        idx = kMaxBodies - 1;
        w.bodies[idx].pos = origin;
        w.bodies[idx].rot = {0, 0, 0, kOne};
        w.bodies[idx].ang_vel = {};
        w.bodies[idx].shape = SHAPE_SPHERE;
        w.bodies[idx].material = MAT_AMBER;
        w.bodies[idx].half_extents = {fx_from_milli(440), fx_from_milli(440), fx_from_milli(440)};
        w.bodies[idx].inv_mass = fx_div(kOne, fx_from_milli(11000));
    }
    if (idx >= 0) {
        const Fx speed = fx_from_milli(17200 + (universe_idx & 3) * 520);
        w.bodies[idx].vel = pdir * speed;
        w.bodies[idx].hit_energy = kOne;
    }
    w.state_hash = compute_world_hash(w);
}

void MultiverseEngine::step_world(WorldState& w, int universe_idx, ContactAudioEvent* ev_buf, int& ev_count) noexcept {
    if (w.preset == PRESET_CHALLENGE) { step_challenge(w, universe_idx, ev_buf, ev_count); return; }
    const int n = static_cast<int>(w.body_count);

    // 1. Integrate forces & gentle air damping
    for (int i = 0; i < n; ++i) {
        RigidBody& b = w.bodies[i];
        if (!b.active) continue;
        // Decay visual hit energy smoothly
        b.hit_energy = fx_mul(b.hit_energy, fx_from_milli(915));
        if (b.inv_mass == 0) continue;

        b.vel.y += fx_mul(kGravity, kDt);
        // Subtle aerodynamic damping (0.9985 linear, 0.994 angular)
        b.vel     = b.vel * fx_from_milli(998);
        b.ang_vel = b.ang_vel * fx_from_milli(994);
    }

    // 2. Precompute rotation matrices & generate contacts
    Mat3 rot_mats[kMaxBodies];
    for (int i = 0; i < n; ++i) {
        rot_mats[i] = mat3_from_quat(w.bodies[i].rot);
    }

    ContactManifold manifolds[256];
    const int mcount = generate_contacts(w, rot_mats, manifolds, 256);
    w.active_contacts = static_cast<uint32_t>(mcount);

    // 3. Sequential Impulse Solver (6 iterations)
    for (int iter = 0; iter < 6; ++iter) {
        for (int c = 0; c < mcount; ++c) {
            solve_contact(w, manifolds[c], universe_idx, iter == 0, ev_buf, ev_count);
        }
        solve_constraints(w);
    }

    // 4. Integrate positions & orientations + micro-resting sleep stabilization
    for (int i = 0; i < n; ++i) {
        RigidBody& b = w.bodies[i];
        if (!b.active || b.inv_mass == 0) continue;

        b.pos += b.vel * kDt;

        // Quaternion derivative: dq = 0.5 * (wx, wy, wz, 0) * q * dt
        const Fx hdt = kDt >> 1;
        const Quat wq{fx_mul(b.ang_vel.x, hdt), fx_mul(b.ang_vel.y, hdt), fx_mul(b.ang_vel.z, hdt), 0};
        const Quat dq = qmul(wq, b.rot);
        b.rot = qnorm({b.rot.x + dq.x, b.rot.y + dq.y, b.rot.z + dq.z, b.rot.w + dq.w});

        // Keep bodies inside arena floor safety bound
        if (b.pos.y < -fx_from_int(2)) {
            b.pos.y = fx_from_milli(200);
            b.vel.y = fx_abs(b.vel.y) >> 1;
        }
    }

    // 5. Advance visual shockwave rings
    for (int s = 0; s < kMaxShockwaves; ++s) {
        Shockwave& sw = w.shockwaves[s];
        if (!sw.active) continue;
        sw.radius += fx_from_milli(95);
        sw.intensity = fx_mul(sw.intensity, fx_from_milli(910));
        if (++sw.age > 42 || sw.intensity < fx_from_milli(15)) {
            sw.active = 0;
        }
    }

    ++w.tick;
    w.state_hash = compute_world_hash(w);
}

// =============================================================================
// Precision Cleave solver. Stacks must stand on their own until they are struck, so this path uses
// clipped face manifolds (up to 4 points), accumulated impulses and sleeping. Same Q16.16 arithmetic,
// same canonical hash. Presets 0-3 never reach it and keep their published hashes.
// =============================================================================
namespace {

struct ChContact {
    int  a = -1, b = -1;        // b = -1: ground
    Vec3 n{}, t1{}, t2{};       // n points from b to a
    Vec3 ra{}, rb{};
    Fx   pen = 0, mn = 0, mt1 = 0, mt2 = 0, target = 0, mu = 0;
    Fx   jn = 0, j1 = 0, j2 = 0;
};
inline constexpr int kChMaxContacts = 640;

inline Vec3 mat3_col(const Mat3& m, int i) noexcept { return i == 0 ? m.c0 : (i == 1 ? m.c1 : m.c2); }
inline Fx   v3_get(Vec3 v, int i) noexcept { return i == 0 ? v.x : (i == 1 ? v.y : v.z); }

// Clip polygon against dot(p - o, ax) <= lim
int clip_halfspace(const Vec3* in, int n, Vec3* out, Vec3 o, Vec3 ax, Fx lim) noexcept {
    int m = 0;
    for (int i = 0; i < n; ++i) {
        const Vec3 p = in[i], q = in[(i + 1) % n];
        const Fx dp = vdot(p - o, ax) - lim;
        const Fx dq = vdot(q - o, ax) - lim;
        if (dp <= 0 && m < 8) out[m++] = p;
        if (((dp < 0 && dq > 0) || (dp > 0 && dq < 0)) && m < 8) out[m++] = p + (q - p) * fx_div(dp, dp - dq);
    }
    return m;
}

// Box-box manifold. Returns the point count, points and depths; n points from B to A.
int box_box(const RigidBody& A, const Mat3& RA, const RigidBody& B, const Mat3& RB, Vec3& n, Vec3* pts, Fx* deps) noexcept {
    const Vec3 dp = A.pos - B.pos;
    Fx best = 1LL << 40;
    int axis = -1;
    for (int k = 0; k < 6; ++k) {
        const Vec3 ax = k < 3 ? mat3_col(RA, k) : mat3_col(RB, k - 3);
        const Fx pen = obb_radius_on_axis(RA, A.half_extents, ax) + obb_radius_on_axis(RB, B.half_extents, ax) - fx_abs(vdot(dp, ax));
        if (pen <= 0) return 0;
        if (pen < best - 66) { best = pen; axis = k; } // 1 mm hysteresis keeps the reference face steady
    }
    if (axis < 0) return 0;
    const bool refA = axis < 3;
    const RigidBody& R = refA ? A : B;
    const RigidBody& I = refA ? B : A;
    const Mat3& MR = refA ? RA : RB;
    const Mat3& MI = refA ? RB : RA;
    const int ra = refA ? axis : axis - 3;
    Vec3 rn = mat3_col(MR, ra);                    // outward normal of the reference face, towards I
    if (vdot(I.pos - R.pos, rn) < 0) rn = -rn;
    n = refA ? -rn : rn;

    int ia = 0;
    Fx id = 0;
    for (int k = 0; k < 3; ++k) {
        const Fx d = vdot(mat3_col(MI, k), rn);
        if (fx_abs(d) > fx_abs(id)) { id = d; ia = k; }
    }
    const Vec3 in = id > 0 ? -mat3_col(MI, ia) : mat3_col(MI, ia);
    const int iu = (ia + 1) % 3, iv = (ia + 2) % 3;
    const Vec3 fc = I.pos + in * v3_get(I.half_extents, ia);
    const Vec3 eu = mat3_col(MI, iu) * v3_get(I.half_extents, iu);
    const Vec3 ev = mat3_col(MI, iv) * v3_get(I.half_extents, iv);
    Vec3 p0[8] = {fc + eu + ev, fc - eu + ev, fc - eu - ev, fc + eu - ev};
    Vec3 p1[8];
    int m = 4;
    for (int s = 1; s <= 2 && m; ++s) {
        const int k = (ra + s) % 3;
        const Vec3 ax = mat3_col(MR, k);
        const Fx lim = v3_get(R.half_extents, k);
        m = clip_halfspace(p0, m, p1, R.pos, ax, lim);
        if (m) m = clip_halfspace(p1, m, p0, R.pos, -ax, lim);
    }
    const Fx face = v3_get(R.half_extents, ra);
    Vec3 q[8];
    Fx d[8];
    int c = 0, deepest = 0;
    for (int i = 0; i < m; ++i) {
        const Fx dep = face - vdot(p0[i] - R.pos, rn);
        if (dep <= 0) continue;
        q[c] = p0[i]; d[c] = dep;
        if (dep > d[deepest]) deepest = c;
        ++c;
    }
    if (c == 0) { // edge-on contact: fall back to the overlap midpoint
        const Vec3 pa = closest_point_obb(A, RA, B.pos), pb = closest_point_obb(B, RB, A.pos);
        pts[0] = {(pa.x + pb.x) >> 1, (pa.y + pb.y) >> 1, (pa.z + pb.z) >> 1};
        deps[0] = best;
        return 1;
    }
    const int out = c > 4 ? 4 : c;
    for (int i = 0; i < out; ++i) { // polygon order is kept, so an even stride spans the patch
        const int j = (deepest + (i * c) / out) % c;
        pts[i] = q[j]; deps[i] = d[j];
    }
    return out;
}

inline Fx body_im(const RigidBody& b) noexcept { return b.active == kBodyAsleep ? 0 : b.inv_mass; }
inline Fx body_ii(const RigidBody& b) noexcept { return b.active == kBodyAsleep ? 0 : b.inv_inertia; }

inline Vec3 rel_velocity(const WorldState& w, const ChContact& c) noexcept {
    const RigidBody& A = w.bodies[c.a];
    Vec3 v = A.vel + vcross(A.ang_vel, c.ra);
    if (c.b >= 0) v -= w.bodies[c.b].vel + vcross(w.bodies[c.b].ang_vel, c.rb);
    return v;
}
inline void apply_impulse(WorldState& w, const ChContact& c, Vec3 j) noexcept {
    RigidBody& A = w.bodies[c.a];
    if (const Fx im = body_im(A); im > 0) { A.vel += j * im; A.ang_vel += vcross(c.ra, j) * body_ii(A); }
    if (c.b < 0) return;
    RigidBody& B = w.bodies[c.b];
    if (const Fx im = body_im(B); im > 0) { B.vel -= j * im; B.ang_vel -= vcross(c.rb, j) * body_ii(B); }
}

} // namespace

void MultiverseEngine::step_challenge(WorldState& w, int universe_idx, ContactAudioEvent* ev_buf, int& ev_count) noexcept {
    const int n = static_cast<int>(w.body_count);
    const Fx gravity = kLaws[universe_idx & 3].gravity;

    for (int i = 0; i < n; ++i) {
        RigidBody& b = w.bodies[i];
        b.hit_energy = fx_mul(b.hit_energy, fx_from_milli(915));
        if (b.active == kBodyAsleep) continue;
        b.vel.y += fx_mul(gravity, kDt);
        b.vel     = b.vel * fx_from_milli(998);
        b.ang_vel = b.ang_vel * fx_from_milli(994);
    }

    Mat3 rot[kMaxBodies];
    for (int i = 0; i < n; ++i) rot[i] = mat3_from_quat(w.bodies[i].rot);

    ChContact cs[kChMaxContacts];
    int m = 0;
    auto push = [&](int a, int b, Vec3 nrm, Vec3 p, Fx pen) {
        if (m >= kChMaxContacts) return;
        ChContact& c = cs[m++];
        c = ChContact{};
        c.a = a; c.b = b; c.n = nrm; c.pen = pen;
        c.ra = p - w.bodies[a].pos;
        if (b >= 0) c.rb = p - w.bodies[b].pos;
    };

    for (int i = 0; i < n; ++i) {
        const RigidBody& b = w.bodies[i];
        if (b.active == kBodyAsleep) continue;
        if (b.shape == SHAPE_SPHERE) {
            const Fx pen = b.half_extents.x - b.pos.y;
            if (pen > 0) push(i, -1, {0, kOne, 0}, {b.pos.x, 0, b.pos.z}, pen);
            continue;
        }
        const Vec3 ex = rot[i].c0 * b.half_extents.x, ey = rot[i].c1 * b.half_extents.y, ez = rot[i].c2 * b.half_extents.z;
        if (b.pos.y > fx_abs(ex.y) + fx_abs(ey.y) + fx_abs(ez.y)) continue;
        for (int k = 0; k < 8; ++k) {
            const Vec3 p = b.pos + ((k & 1) ? ex : -ex) + ((k & 2) ? ey : -ey) + ((k & 4) ? ez : -ez);
            if (p.y < 0) push(i, -1, {0, kOne, 0}, {p.x, 0, p.z}, -p.y);
        }
    }
    for (int i = 0; i < n; ++i) {
        const RigidBody& A = w.bodies[i];
        const bool sa = A.shape == SHAPE_SPHERE;
        const Fx ra = sa ? A.half_extents.x : A.half_extents.x + A.half_extents.y + A.half_extents.z;
        for (int j = i + 1; j < n; ++j) {
            const RigidBody& B = w.bodies[j];
            if (A.active == kBodyAsleep && B.active == kBodyAsleep) continue;
            const bool sb = B.shape == SHAPE_SPHERE;
            const Fx reach = ra + (sb ? B.half_extents.x : B.half_extents.x + B.half_extents.y + B.half_extents.z);
            const Vec3 dp = A.pos - B.pos;
            if (fx_abs(dp.x) > reach || fx_abs(dp.y) > reach || fx_abs(dp.z) > reach) continue;
            if (sa || sb) {
                const Vec3 pa = sa ? A.pos : closest_point_obb(A, rot[i], B.pos);
                const Vec3 pb = sb ? B.pos : closest_point_obb(B, rot[j], A.pos);
                const Vec3 diff = pa - pb;
                const Fx rad = (sa ? A.half_extents.x : 0) + (sb ? B.half_extents.x : 0);
                const Fx d2 = vlen_sq(diff);
                if (d2 >= fx_mul(rad, rad)) continue;
                const Fx d = fx_sqrt(d2);
                const Vec3 nrm = d > 64 ? Vec3{fx_div(diff.x, d), fx_div(diff.y, d), fx_div(diff.z, d)} : vnorm(dp);
                push(i, j, nrm, sa ? pb + (sb ? nrm * B.half_extents.x : Vec3{}) : pa, rad - d);
            } else {
                Vec3 nrm, pts[4];
                Fx dep[4];
                const int k = box_box(A, rot[i], B, rot[j], nrm, pts, dep);
                for (int q = 0; q < k; ++q) push(i, j, nrm, pts[q], dep[q]);
            }
        }
    }
    w.active_contacts = static_cast<uint32_t>(m);

    // Wake whatever a moving body touches. List order is fixed, so this is deterministic.
    const Fx wake_v2 = fx_from_milli(25); // about 0.16 m/s
    for (int k = 0; k < m; ++k) {
        if (cs[k].b < 0) continue;
        RigidBody& A = w.bodies[cs[k].a];
        RigidBody& B = w.bodies[cs[k].b];
        if (A.active == B.active) continue;
        RigidBody& mover = A.active == kBodyAsleep ? B : A;
        RigidBody& rest  = A.active == kBodyAsleep ? A : B;
        if (vlen_sq(mover.vel) + vlen_sq(mover.ang_vel) > wake_v2) { rest.active = 1; rest.still = 0; }
    }

    // Prepare
    int last_a = -2, last_b = -2;
    for (int k = 0; k < m; ++k) {
        ChContact& c = cs[k];
        const RigidBody& A = w.bodies[c.a];
        const RigidBody* B = c.b >= 0 ? &w.bodies[c.b] : nullptr;
        const Fx im = body_im(A) + (B ? body_im(*B) : 0);
        if (im == 0) continue;
        c.t1 = vnorm(fx_abs(c.n.x) > fx_from_milli(700) ? vcross(c.n, {0, kOne, 0}) : vcross(c.n, {kOne, 0, 0}), {0, 0, kOne});
        c.t2 = vcross(c.n, c.t1);
        const Fx ia = body_ii(A), ib = B ? body_ii(*B) : 0;
        auto eff = [&](Vec3 d) {
            return im + fx_mul(vlen_sq(vcross(c.ra, d)), ia) + (B ? fx_mul(vlen_sq(vcross(c.rb, d)), ib) : 0);
        };
        c.mn = eff(c.n); c.mt1 = eff(c.t1); c.mt2 = eff(c.t2);
        c.mu = B ? (A.friction + B->friction) >> 1 : A.friction;
        const Fx vn = vdot(rel_velocity(w, c), c.n);
        const Fx e  = B ? (A.restitution + B->restitution) >> 1 : A.restitution;
        const Fx bounce = vn < -kOne ? fx_mul(e, -vn) : 0;
        const Fx push_out = fx_min(fx_div(fx_mul(fx_from_milli(150), fx_max(0, c.pen - kSlop)), kDt), fx_from_int(2));
        c.target = fx_max(bounce, push_out);

        if (vn < -fx_from_milli(450) && !(c.a == last_a && c.b == last_b)) { // one event per pair per tick
            last_a = c.a; last_b = c.b;
            const Fx glow = fx_clamp(fx_div(-vn, fx_from_int(7)), 0, kOne);
            w.bodies[c.a].hit_energy = fx_max(A.hit_energy, glow);
            if (B) w.bodies[c.b].hit_energy = fx_max(B->hit_energy, glow);
            emit_contact_event(w, universe_idx, A.pos + c.ra, -vn, fx_div(kOne, fx_max(im, fx_from_milli(50))),
                               A.material, B ? B->material : MAT_STONE, ev_buf, ev_count);
        }
    }

    for (int iter = 0; iter < 10; ++iter) {
        for (int k = 0; k < m; ++k) {
            ChContact& c = cs[k];
            if (c.mn <= 16) continue;
            const Fx vn = vdot(rel_velocity(w, c), c.n);
            const Fx jn = fx_max(0, c.jn + fx_div(c.target - vn, c.mn));
            apply_impulse(w, c, c.n * (jn - c.jn));
            c.jn = jn;
            const Fx lim = fx_mul(c.mu, jn);
            const Vec3 v = rel_velocity(w, c);
            const Fx j1 = fx_clamp(c.j1 - fx_div(vdot(v, c.t1), c.mt1), -lim, lim);
            const Fx j2 = fx_clamp(c.j2 - fx_div(vdot(v, c.t2), c.mt2), -lim, lim);
            apply_impulse(w, c, c.t1 * (j1 - c.j1) + c.t2 * (j2 - c.j2));
            c.j1 = j1; c.j2 = j2;
        }
    }

    // A body may only fall asleep while something holds it up
    bool held[kMaxBodies]{};
    for (int k = 0; k < m; ++k) {
        if (cs[k].jn <= 0) continue;
        if (cs[k].n.y > kHalf) held[cs[k].a] = true;
        if (cs[k].b >= 0 && cs[k].n.y < -kHalf) held[cs[k].b] = true;
    }
    for (int i = 0; i < n; ++i) {
        RigidBody& b = w.bodies[i];
        if (b.active == kBodyAsleep) continue;
        b.pos += b.vel * kDt;
        const Fx hdt = kDt >> 1;
        const Quat dq = qmul({fx_mul(b.ang_vel.x, hdt), fx_mul(b.ang_vel.y, hdt), fx_mul(b.ang_vel.z, hdt), 0}, b.rot);
        b.rot = qnorm({b.rot.x + dq.x, b.rot.y + dq.y, b.rot.z + dq.z, b.rot.w + dq.w});
        b.still = (held[i] && vlen_sq(b.vel) + vlen_sq(b.ang_vel) < fx_from_milli(12)) ? b.still + 1 : 0;
        if (b.still >= 24) { b.active = kBodyAsleep; b.vel = {}; b.ang_vel = {}; }
    }

    for (int s = 0; s < kMaxShockwaves; ++s) {
        Shockwave& sw = w.shockwaves[s];
        if (!sw.active) continue;
        sw.radius += fx_from_milli(95);
        sw.intensity = fx_mul(sw.intensity, fx_from_milli(910));
        if (++sw.age > 42 || sw.intensity < fx_from_milli(15)) sw.active = 0;
    }
    ++w.tick;
    w.state_hash = compute_world_hash(w);
}


uint64_t MultiverseEngine::compute_world_hash(const WorldState& w) noexcept {
    Fnv1a64 f;
    f.mix_u64(w.tick);
    f.mix_u64(w.seed);
    f.mix_u32(static_cast<uint32_t>(w.preset));
    f.mix_u32(w.body_count);
    for (uint32_t i = 0; i < w.body_count; ++i) {
        const RigidBody& b = w.bodies[i];
        f.mix_i64(b.pos.x); f.mix_i64(b.pos.y); f.mix_i64(b.pos.z);
        f.mix_i64(b.vel.x); f.mix_i64(b.vel.y); f.mix_i64(b.vel.z);
        f.mix_i64(b.rot.x); f.mix_i64(b.rot.y); f.mix_i64(b.rot.z); f.mix_i64(b.rot.w);
        f.mix_i64(b.ang_vel.x); f.mix_i64(b.ang_vel.y); f.mix_i64(b.ang_vel.z);
    }
    return f.h;
}

// =============================================================================
// MultiverseEngine Public API
// =============================================================================
void MultiverseEngine::init(uint64_t seed, int preset) noexcept {
    root_seed_ = seed;
    preset_    = preset;
    forked_    = false;
    fork_latency_us_ = 0;
    log_count_ = 0;
    audio_.reset();
    audio_.set_heavy(preset == PRESET_CHALLENGE);
    ch_blocks_ = ch_shots_ = ch_since_ = 0;

    if (preset == PRESET_CHALLENGE) {
        for (int u = 0; u < kNumUniverses; ++u) build_challenge(worlds_[u], seed, u);
        ch_blocks_ = static_cast<int>(worlds_[0].body_count);
        for (int i = 0; i < ch_blocks_; ++i) ch_rest_[i] = worlds_[0].bodies[i].pos;
        forked_ = true;
        return;
    }
    build_preset(worlds_[0], seed, preset);
    for (int u = 1; u < kNumUniverses; ++u) {
        std::memcpy(&worlds_[u], &worlds_[0], sizeof(WorldState));
    }
}

uint32_t MultiverseEngine::fork_now(bool record_log) noexcept {
    const auto t0 = std::chrono::steady_clock::now();

    // True Copy-on-Write / instant POD state snapshot from Universe alpha -> beta, gamma, delta
    for (int u = 1; u < kNumUniverses; ++u) {
        std::memcpy(&worlds_[u], &worlds_[0], sizeof(WorldState));
    }
    for (int u = 0; u < kNumUniverses; ++u) {
        apply_fork_perturbation(worlds_[u], u, root_seed_);
    }

    const auto t1 = std::chrono::steady_clock::now();
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
    fork_latency_us_ = static_cast<uint32_t>(us > 0 ? us : 1);
    forked_ = true;

    if (record_log && log_count_ < kMaxLogEntries) {
        log_[log_count_++] = InputLogEntry{worlds_[0].tick, LOG_FORK, 0, {}, {}};
    }
    return fork_latency_us_;
}

void MultiverseEngine::fire_projectile(Vec3 origin, Vec3 dir, bool fork_all, bool record_log) noexcept {
    if (!forked_ && fork_all) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int u = 1; u < kNumUniverses; ++u) {
            std::memcpy(&worlds_[u], &worlds_[0], sizeof(WorldState));
        }
        const auto t1 = std::chrono::steady_clock::now();
        const auto us = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
        fork_latency_us_ = static_cast<uint32_t>(us > 0 ? us : 1);
        forked_ = true;
    }

    if (forked_) {
        for (int u = 0; u < kNumUniverses; ++u) {
            spawn_projectile(worlds_[u], origin, dir, u, root_seed_);
        }
    } else {
        spawn_projectile(worlds_[0], origin, dir, 0, root_seed_);
        for (int u = 1; u < kNumUniverses; ++u) {
            std::memcpy(&worlds_[u], &worlds_[0], sizeof(WorldState));
        }
    }

    if (record_log && log_count_ < kMaxLogEntries) {
        log_[log_count_++] = InputLogEntry{worlds_[0].tick, LOG_FIRE, fork_all ? 1u : 0u, origin, dir};
    }
}

void MultiverseEngine::step() noexcept {
    ContactAudioEvent events[kMaxAudioEvents];
    int ev_count = 0;

    if (!forked_) {
        step_world(worlds_[0], 0, events, ev_count);
        for (int u = 1; u < kNumUniverses; ++u) {
            std::memcpy(&worlds_[u], &worlds_[0], sizeof(WorldState));
        }
    } else {
        for (int u = 0; u < kNumUniverses; ++u) {
            step_world(worlds_[u], u, events, ev_count);
        }
    }

    // Feed Hertzian contact synthesizer
    if (preset_ == PRESET_CHALLENGE) { // only the four hardest hits of a tick speak, so one blow stays one blow
        for (int k = 0; k < 4 && k < ev_count; ++k) {
            int top = k;
            for (int i = k + 1; i < ev_count; ++i) {
                if (events[i].rel_vn * events[i].eff_mass > events[top].rel_vn * events[top].eff_mass) top = i;
            }
            const ContactAudioEvent hold = events[k];
            events[k] = events[top];
            events[top] = hold;
            audio_.trigger(events[k]);
        }
        return;
    }
    for (int i = 0; i < ev_count; ++i) {
        audio_.trigger(events[i]);
    }
}

bool MultiverseEngine::verify_replay(uint64_t out_hashes[4]) const noexcept {
    // Re-runs the entire timeline from Tick 0 using the exact seed, preset, and recorded input log!
    static MultiverseEngine shadow;
    shadow.init(root_seed_, preset_);
    const uint64_t target_tick = worlds_[0].tick;
    int li = 0;

    for (uint64_t t = 0; t <= target_tick; ++t) {
        while (li < log_count_ && log_[li].tick == t) {
            if (log_[li].op == LOG_FORK) {
                shadow.fork_now(false);
            } else if (log_[li].op == LOG_FIRE) {
                shadow.fire_projectile(log_[li].origin, log_[li].dir, log_[li].flags != 0u, false);
            }
            ++li;
        }
        if (t < target_tick) {
            shadow.step();
        }
    }

    bool ok = true;
    for (int u = 0; u < kNumUniverses; ++u) {
        out_hashes[u] = shadow.hash(u);
        if (out_hashes[u] != worlds_[u].state_hash) ok = false;
    }
    return ok;
}

// ---------------- Precision Cleave ----------------
void MultiverseEngine::challenge_muzzle(int azimuth, int yaw, int pitch, Vec3& pos, Vec3& vel) noexcept {
    const Fx az = (static_cast<Fx>(azimuth) * kTwoPiFx) / 4096;
    const Fx ya = az + (static_cast<Fx>(yaw - 2048) * kPiFx) / 16384;
    const Fx pi = (static_cast<Fx>(pitch - 171) * kPiFx) / 3072;
    const Fx cp = fx_cos(pi);
    pos = {fx_mul(fx_sin(az), kChRadius), kChMuzzleY, fx_mul(fx_cos(az), kChRadius)};
    const Vec3 dir = vnorm({-fx_mul(fx_sin(ya), cp), fx_sin(pi), -fx_mul(fx_cos(ya), cp)});
    vel = dir * kChSpeed;
}

int MultiverseEngine::challenge_phase() const noexcept {
    if (ch_shots_ == 0) return 0;
    if (ch_shots_ < kChShots) return ch_since_ >= kChHoldTicks ? 0 : 1;
    return ch_since_ >= kChFinalTicks ? 2 : 1;
}

int MultiverseEngine::challenge_fire(int azimuth, int yaw, int pitch) noexcept {
    if (preset_ != PRESET_CHALLENGE || ch_shots_ >= kChShots) return 0;
    if (ch_shots_ > 0 && ch_since_ < kChMinDelta) return 0;
    if (azimuth < 0 || azimuth > 4095 || yaw < 0 || yaw > 4095 || pitch < 0 || pitch > 1023) return 0;
    Vec3 pos, vel;
    challenge_muzzle(azimuth, yaw, pitch, pos, vel);
    for (int u = 0; u < kNumUniverses; ++u) {
        WorldState& w = worlds_[u];
        const int i = add_body(w, pos, {kChBallRadius, kChBallRadius, kChBallRadius}, fx_from_milli(kChBallMassMilli),
                               SHAPE_SPHERE, MAT_TITANIUM, fx_from_milli(200), fx_from_milli(300));
        if (i < 0) return 0;
        w.bodies[i].vel = vel;
        w.bodies[i].hit_energy = kOne;
        w.state_hash = compute_world_hash(w);
    }
    ch_log_[ch_shots_++] = {ch_shots_ == 0 ? 0 : ch_since_, azimuth, yaw, pitch};
    ch_since_ = 0;
    return 1;
}

int MultiverseEngine::challenge_tick() noexcept {
    const int phase = challenge_phase();
    if (phase != 1) return phase;
    step();
    ++ch_since_;
    return 1;
}

Fx MultiverseEngine::block_progress(int u, int i) const noexcept {
    const Fx d = vlen(worlds_[u & 3].bodies[i].pos - ch_rest_[i]);
    return fx_min(fx_div(d, kChFellDist), kOne);
}

int MultiverseEngine::challenge_collapse_bp(int u) const noexcept {
    if (ch_blocks_ == 0) return 0;
    Fx sum = 0;
    for (int i = 0; i < ch_blocks_; ++i) sum += block_progress(u, i);
    return static_cast<int>((sum * 10000) / (static_cast<Fx>(ch_blocks_) * kOne));
}

int MultiverseEngine::challenge_felled(int u) const noexcept {
    int n = 0;
    for (int i = 0; i < ch_blocks_; ++i) n += block_progress(u, i) >= kOne;
    return n;
}

uint32_t MultiverseEngine::challenge_asleep(int u) const noexcept {
    uint32_t n = 0;
    for (int i = 0; i < ch_blocks_; ++i) n += worlds_[u & 3].bodies[i].active == kBodyAsleep;
    return n;
}

// Flight path up to first contact, using the same integrator as step_world. Read-only.
int MultiverseEngine::challenge_preview(int u, int azimuth, int yaw, int pitch, const float** out) noexcept {
    const WorldState& w = worlds_[u & 3];
    Vec3 p, v;
    challenge_muzzle(azimuth, yaw, pitch, p, v);
    Mat3 rot[kMaxBodies];
    const int nb = static_cast<int>(w.body_count);
    for (int i = 0; i < nb; ++i) rot[i] = mat3_from_quat(w.bodies[i].rot);
    int n = 0;
    while (n < kChPreviewMax) {
        float* o = &ch_path_[n * 4];
        o[0] = fx_to_f32(p.x); o[1] = fx_to_f32(p.y); o[2] = fx_to_f32(p.z); o[3] = 0.0f;
        ++n;
        bool hit = p.y < kChBallRadius;
        for (int i = 0; i < nb && !hit; ++i) {
            const RigidBody& b = w.bodies[i];
            const Vec3 dp = p - b.pos;
            const Fx reach = kChBallRadius + b.half_extents.x + b.half_extents.y + b.half_extents.z;
            if (fx_abs(dp.x) > reach || fx_abs(dp.y) > reach || fx_abs(dp.z) > reach) continue;
            if (b.shape == SHAPE_SPHERE) hit = vlen_sq(dp) < fx_mul(kChBallRadius * 2, kChBallRadius * 2);
            else hit = vlen_sq(p - closest_point_obb(b, rot[i], p)) < fx_mul(kChBallRadius, kChBallRadius);
        }
        if (hit) { o[3] = 1.0f; break; }
        v.y += fx_mul(kLaws[u & 3].gravity, kDt);
        v = v * fx_from_milli(998);
        p += v * kDt;
    }
    *out = ch_path_;
    return n;
}

const float* MultiverseEngine::export_instances(int u) noexcept {
    const WorldState& w = worlds_[u & 3];
    for (uint32_t i = 0; i < w.body_count; ++i) {
        const RigidBody& b = w.bodies[i];
        float* o = &inst_buf_[i * 16];
        o[0]  = fx_to_f32(b.pos.x);
        o[1]  = fx_to_f32(b.pos.y);
        o[2]  = fx_to_f32(b.pos.z);
        o[3]  = fx_to_f32(b.half_extents.x);
        o[4]  = fx_to_f32(b.half_extents.y);
        o[5]  = fx_to_f32(b.half_extents.z);
        o[6]  = fx_to_f32(b.rot.x);
        o[7]  = fx_to_f32(b.rot.y);
        o[8]  = fx_to_f32(b.rot.z);
        o[9]  = fx_to_f32(b.rot.w);
        o[10] = static_cast<float>(b.material);
        o[11] = fx_to_f32(b.hit_energy);
        o[12] = static_cast<float>(b.shape);
        o[13] = static_cast<float>(b.body_id);
        o[14] = (b.inv_mass == 0) ? 0.0f : 1.0f;
        // challenge only: how far this block has come loose, 0..1 (presets 0-3 leave ch_blocks_ at 0)
        o[15] = (static_cast<int>(i) < ch_blocks_) ? fx_to_f32(block_progress(u, static_cast<int>(i))) : 0.0f;
    }
    return inst_buf_;
}

const float* MultiverseEngine::export_shockwaves(int u) noexcept {
    const WorldState& w = worlds_[u & 3];
    for (int i = 0; i < kMaxShockwaves; ++i) {
        const Shockwave& sw = w.shockwaves[i];
        float* o = &wave_buf_[i * 8];
        o[0] = fx_to_f32(sw.pos.x);
        o[1] = fx_to_f32(sw.pos.y);
        o[2] = fx_to_f32(sw.pos.z);
        o[3] = fx_to_f32(sw.radius);
        o[4] = sw.active ? fx_to_f32(sw.intensity) : 0.0f;
        o[5] = static_cast<float>(sw.material);
        o[6] = 0.0f;
        o[7] = 0.0f;
    }
    return wave_buf_;
}

const float* MultiverseEngine::export_constraints(int u) noexcept {
    const WorldState& w = worlds_[u & 3];
    for (uint32_t i = 0; i < w.constraint_count; ++i) {
        const DistConstraint& c = w.constraints[i];
        float* o = &cons_buf_[i * 8];
        Vec3 pA = c.anchor_a;
        if (c.body_a >= 0) {
            const RigidBody& A = w.bodies[c.body_a];
            pA = A.pos + mat3_mul(mat3_from_quat(A.rot), c.anchor_a);
        }
        const RigidBody& B = w.bodies[c.body_b];
        const Vec3 pB = B.pos + mat3_mul(mat3_from_quat(B.rot), c.anchor_b);
        o[0] = fx_to_f32(pA.x); o[1] = fx_to_f32(pA.y); o[2] = fx_to_f32(pA.z);
        o[3] = fx_to_f32(pB.x); o[4] = fx_to_f32(pB.y); o[5] = fx_to_f32(pB.z);
        o[6] = 1.0f;            o[7] = 0.0f;
    }
    return cons_buf_;
}

const float* MultiverseEngine::audio_render(int frames) noexcept {
    audio_.render_stereo(audio_buf_, frames);
    return audio_buf_;
}

} // namespace reify::mv

// =============================================================================
// C ABI Exports for WASM32 Browser & Node.js Parity Harness
// =============================================================================
namespace {
reify::mv::MultiverseEngine g_engine;
uint64_t g_verified_hashes[4]{};
} // namespace

REIFY_EXPORT void reify_init(uint32_t seed_lo, uint32_t seed_hi, int preset) {
    const uint64_t seed = (static_cast<uint64_t>(seed_hi) << 32) | static_cast<uint64_t>(seed_lo);
    g_engine.init(seed, preset);
}

REIFY_EXPORT void reify_step() {
    g_engine.step();
}

REIFY_EXPORT uint32_t reify_fork_now() {
    return g_engine.fork_now(true);
}

REIFY_EXPORT void reify_fire_projectile(float ox, float oy, float oz, float dx, float dy, float dz, int fork_all) {
    using namespace reify::mv;
    g_engine.fire_projectile(
        {fx_from_f32_boundary(ox), fx_from_f32_boundary(oy), fx_from_f32_boundary(oz)},
        {fx_from_f32_boundary(dx), fx_from_f32_boundary(dy), fx_from_f32_boundary(dz)},
        fork_all != 0,
        true
    );
}

REIFY_EXPORT void reify_fire_projectile_fx(int32_t ox, int32_t oy, int32_t oz,
                                           int32_t dx, int32_t dy, int32_t dz,
                                           int fork_all) {
    g_engine.fire_projectile({ox, oy, oz}, {dx, dy, dz}, fork_all != 0, true);
}

REIFY_EXPORT uint32_t reify_get_tick() { return static_cast<uint32_t>(g_engine.tick()); }
REIFY_EXPORT int      reify_is_forked() { return g_engine.is_forked() ? 1 : 0; }
REIFY_EXPORT uint32_t reify_get_fork_us() { return g_engine.fork_latency_us(); }
REIFY_EXPORT uint32_t reify_get_contacts(int u) { return g_engine.contacts(u); }
REIFY_EXPORT uint32_t reify_get_body_count(int u) { return g_engine.body_count(u); }
REIFY_EXPORT uint32_t reify_get_constraint_count(int u) { return g_engine.constraint_count(u); }

REIFY_EXPORT uint32_t reify_get_hash_lo(int u) { return static_cast<uint32_t>(g_engine.hash(u) & 0xFFFFFFFFULL); }
REIFY_EXPORT uint32_t reify_get_hash_hi(int u) { return static_cast<uint32_t>(g_engine.hash(u) >> 32); }
REIFY_EXPORT uint32_t reify_get_merkle_lo()    { return static_cast<uint32_t>(g_engine.merkle_hash() & 0xFFFFFFFFULL); }
REIFY_EXPORT uint32_t reify_get_merkle_hi()    { return static_cast<uint32_t>(g_engine.merkle_hash() >> 32); }

REIFY_EXPORT int reify_verify_replay() {
    return g_engine.verify_replay(g_verified_hashes) ? 1 : 0;
}

REIFY_EXPORT uint32_t reify_get_verified_hash_lo(int u) { return static_cast<uint32_t>(g_verified_hashes[u & 3] & 0xFFFFFFFFULL); }
REIFY_EXPORT uint32_t reify_get_verified_hash_hi(int u) { return static_cast<uint32_t>(g_verified_hashes[u & 3] >> 32); }

REIFY_EXPORT const float* reify_export_instances(int u)   { return g_engine.export_instances(u); }
REIFY_EXPORT const float* reify_export_shockwaves(int u)  { return g_engine.export_shockwaves(u); }
REIFY_EXPORT const float* reify_export_constraints(int u) { return g_engine.export_constraints(u); }

REIFY_EXPORT void         reify_audio_set_enabled(int e) { g_engine.audio_set_enabled(e != 0); }
REIFY_EXPORT void         reify_audio_set_focus(int u)   { g_engine.audio_set_focus(u); }
REIFY_EXPORT const float* reify_audio_render(int frames) { return g_engine.audio_render(frames); }

// ---------------- Precision Cleave challenge ----------------
REIFY_EXPORT int reify_challenge_fire(int azimuth, int yaw, int pitch) { return g_engine.challenge_fire(azimuth, yaw, pitch); }
REIFY_EXPORT int reify_challenge_tick()  { return g_engine.challenge_tick(); }
REIFY_EXPORT int reify_challenge_phase() { return g_engine.challenge_phase(); }
REIFY_EXPORT int reify_challenge_shots() { return g_engine.challenge_shots(); }
REIFY_EXPORT int reify_challenge_since() { return g_engine.challenge_since(); }
REIFY_EXPORT int reify_challenge_blocks() { return g_engine.challenge_blocks(); }
REIFY_EXPORT int reify_challenge_felled(int u) { return g_engine.challenge_felled(u); }
REIFY_EXPORT int reify_challenge_collapse_bp(int u) { return g_engine.challenge_collapse_bp(u); }
REIFY_EXPORT int reify_challenge_shot_field(int i, int f) {
    if (i < 0 || i >= g_engine.challenge_shots()) return -1;
    const auto& s = g_engine.challenge_shot(i);
    return f == 0 ? s.delta : f == 1 ? s.azimuth : f == 2 ? s.yaw : s.pitch;
}
namespace { const float* g_path = nullptr; }
REIFY_EXPORT int          reify_challenge_preview(int u, int azimuth, int yaw, int pitch) { return g_engine.challenge_preview(u, azimuth, yaw, pitch, &g_path); }
REIFY_EXPORT const float* reify_challenge_path() { return g_path; }
REIFY_EXPORT int reify_challenge_moving() { // blocks still awake, summed over the four universes
    int n = 0;
    for (int u = 0; u < 4; ++u) n += g_engine.challenge_blocks() - static_cast<int>(g_engine.challenge_asleep(u));
    return n;
}
