// src/bench_scene_v3.cpp — rgb-vs-causal-3d-bench (Reify v0.3.0 ABI v3 Plugin)
//
// Zero-external-asset deterministic C++23 3D benchmark exposing 6 canonical
// agent-debugging cases in one reproducible scene:
//   entity:42  CASE_1_OCCLUDED        100% hidden behind opaque pillar entity:99
//   entity:43  CASE_2_OFF_FRUSTUM     Outside right camera frustum plane
//   entity:44  CASE_3_BEHIND_CAMERA   Spawned behind camera near plane (+Z behind eye)
//   entity:45  CASE_4_CAMOUFLAGE      Same matte PBR material flush on backdrop entity:88
//   entity:46  CASE_5_SUBPIXEL_SCALE  Unit-conversion typo (0.0005 m scale)
//   entity:47  CASE_6_VISIBLE_CONTROL Cleanly visible high-contrast amber beacon
//
// Dual-licensed under Apache-2.0 OR MIT.

#include "ae/abi_v3.h"
#include "ae/core/hash.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

constexpr uint32_t kStateSchemaVersion = 1u;
constexpr uint32_t kMaxEntities        = 32u;
constexpr uint32_t kMaxEventsPerTick   = 16u;
constexpr uint64_t kHashSeed           = 0x5247424341555341ULL; // "RGBCAUSA"

constexpr uint32_t kUiPanelBgRgba8     = 0xFF201810u;
constexpr uint32_t kUiTextFgRgba8      = 0xFFFFFFFFu;

struct BenchEntity {
    uint32_t id;
    uint32_t mesh_id;
    uint32_t material_id;
    float    scale[3];
    float    pos[3];
};

constexpr BenchEntity kSceneEntities[] = {
    // Structural environment
    { 1u, 0u, 0u, { 1.0f,   1.0f,   1.0f  }, {  0.0f, 0.0f,  0.0f  } }, // Arena floor
    {99u, 1u, 1u, { 2.8f,   3.2f,   0.8f  }, {  0.0f, 1.6f,  2.2f  } }, // Front occluder pillar
    {88u, 1u, 2u, { 3.4f,   2.8f,   0.4f  }, { -3.4f, 1.4f, -1.2f  } }, // Camouflage backdrop wall

    // 6 Benchmark Target Entities
    {42u, 2u, 4u, { 0.9f,   0.9f,   0.9f  }, {  0.0f, 1.2f, -1.4f  } }, // Case 1: 100% occluded by entity:99
    {43u, 2u, 4u, { 1.0f,   1.0f,   1.0f  }, { 18.0f, 1.2f,  0.0f  } }, // Case 2: Outside right camera frustum
    {44u, 2u, 4u, { 1.0f,   1.0f,   1.0f  }, {  0.0f, 1.2f, 12.0f  } }, // Case 3: Behind camera (+Z > eye.z=7.2)
    {45u, 1u, 2u, { 1.1f,   1.1f,   0.18f }, { -3.4f, 1.4f, -0.82f } }, // Case 4: Same material flush on entity:88
    {46u, 2u, 4u, { 0.0005f,0.0005f,0.0005f},{  2.1f, 1.2f,  1.6f  } }, // Case 5: Sub-pixel mm-vs-m scale typo
    {47u, 2u, 3u, { 1.0f,   1.0f,   1.0f  }, {  3.2f, 1.2f,  0.4f  } }, // Case 6: Cleanly visible control
};

constexpr uint32_t kSceneEntityCount =
    static_cast<uint32_t>(sizeof(kSceneEntities) / sizeof(kSceneEntities[0]));

struct alignas(64) BenchStateV3 {
    uint32_t schema_version;
    uint32_t exec_state;
    uint32_t outcome_id;
    uint32_t active_entities;
    uint64_t seed;
    uint64_t config_xxh3_64;
    uint64_t data_pack_xxh3_64;
    uint64_t tick;
    uint64_t l3_mask;
    uint64_t accepted_commands;
    AeRationalClock clock;
    char last_err[64];
};
static_assert(alignof(BenchStateV3) == 64u);

void setMat4(float m[16], float sx, float sy, float sz, float tx, float ty, float tz) noexcept {
    std::memset(m, 0, sizeof(float) * 16u);
    m[0] = sx; m[5] = sy; m[10] = sz; m[15] = 1.0f;
    m[12] = tx; m[13] = ty; m[14] = tz;
}

uint64_t stateHash(const BenchStateV3* s) noexcept {
    const uint64_t words[18] = {
        s->schema_version, s->exec_state, s->outcome_id, s->active_entities,
        s->seed, s->config_xxh3_64, s->data_pack_xxh3_64, s->tick,
        s->l3_mask, s->accepted_commands,
        s->clock.base_tick, s->clock.audio_epoch_sample,
        s->clock.tick_num, s->clock.tick_den, s->clock.sub_sim_divisor,
        s->clock.audio_sample_hz, s->clock.audio_block_frames,
        s->clock.audio_samples_remainder
    };
    return ae::core::xxh3_64(words, sizeof(words), kHashSeed);
}

void v3_get_spec(AeGameSpecV3* out) {
    std::memset(out, 0, sizeof(*out));
    out->abi_version          = AE_ABI_VERSION_3;
    out->struct_size          = sizeof(AeGameSpecV3);
    out->layout_hash          = ae_abi_v3_compute_layout_hash();
    out->default_seed         = 20261230ULL;
    out->state_bytes          = sizeof(BenchStateV3);
    out->state_align          = alignof(BenchStateV3);
    out->state_schema_version = kStateSchemaVersion;
    out->max_entities         = kMaxEntities;
    out->max_hud_slots        = 4u;
    out->max_events_per_tick  = kMaxEventsPerTick;
    out->render_width         = 640u;
    out->render_height        = 360u;
    out->l3_required_cells    = 1u;
    out->hash_algorithm       = AE_HASH_ALGO_XXH3_64;
    out->endianness           = AE_ENDIAN_LITTLE;
    out->capability_flags     = 36ULL;
    out->coords               = ae_coord_contract_default();
    out->clock                = ae_clock_init_60hz_48khz(0ULL);
    std::snprintf(out->game_id, sizeof(out->game_id), "rgb_vs_causal_3d_bench");
    std::snprintf(out->version, sizeof(out->version), "0.3.0");
}

int v3_create(uint64_t seed,
              const uint8_t* cfg, uint32_t cfg_len,
              const uint8_t* pack, uint32_t pack_len,
              void* out_state) {
    if (!out_state) return AE_V3_ERR_INVALID_ARG;
    if ((reinterpret_cast<uintptr_t>(out_state) % alignof(BenchStateV3)) != 0u) {
        return AE_V3_ERR_STATE_ALIGN;
    }
    auto* s = static_cast<BenchStateV3*>(out_state);
    std::memset(s, 0, sizeof(*s));
    s->schema_version    = kStateSchemaVersion;
    s->exec_state        = AE_EXEC_RUNNING;
    s->active_entities   = kSceneEntityCount;
    s->seed              = seed;
    s->config_xxh3_64    = (cfg && cfg_len > 0u) ? ae::core::xxh3_64(cfg, cfg_len, 0ULL) : 0ULL;
    s->data_pack_xxh3_64 = (pack && pack_len > 0u) ? ae::core::xxh3_64(pack, pack_len, 0ULL) : 0ULL;
    s->clock             = ae_clock_init_60hz_48khz(0ULL);
    return AE_V3_OK;
}

void v3_destroy(void*) {}

int v3_step(void* state_buf,
            const AeInputEventV3* events, uint32_t event_count,
            const uint8_t* payload_bytes, uint32_t payload_len,
            const AeHostSpeedV3* host_speed,
            AeStepSummaryV3* out_sum,
            AeCommandResultV3* out_results,
            uint32_t* io_result_count) {
    auto* s = static_cast<BenchStateV3*>(state_buf);
    if (!s || !out_sum) return AE_V3_ERR_INVALID_ARG;
    if (host_speed && host_speed->speed_den == 0u) return AE_V3_ERR_INVALID_ARG;
    if (event_count > kMaxEventsPerTick) {
        if (io_result_count) *io_result_count = event_count;
        return AE_V3_ERR_TRUNCATION;
    }
    if (event_count > 0u && (!events || !out_results || !io_result_count || *io_result_count < event_count)) {
        if (io_result_count) *io_result_count = event_count;
        return AE_V3_ERR_TRUNCATION;
    }
    for (uint32_t i = 0u; i < event_count; ++i) {
        const uint64_t end_off = static_cast<uint64_t>(events[i].payload_offset) +
                                 static_cast<uint64_t>(events[i].payload_len);
        if (events[i].payload_len > 0u && (!payload_bytes || end_off > payload_len)) {
            return AE_V3_ERR_INVALID_ARG;
        }
    }

    const bool paused = (host_speed != nullptr) && (host_speed->speed_num == 0u || host_speed->paused_flag != 0u);
    if (paused) {
        if (event_count > 0u) return AE_V3_ERR_INVALID_ARG;
        if (io_result_count) *io_result_count = 0u;
        std::memset(out_sum, 0, sizeof(*out_sum));
        out_sum->tick = s->tick;
        out_sum->state_hash_64 = stateHash(s);
        out_sum->audio_sample_cursor = ae_clock_event_sample(&s->clock, static_cast<uint32_t>(s->tick), 0u);
        out_sum->exec_state = AE_EXEC_PAUSED;
        out_sum->entity_count = s->active_entities;
        out_sum->speed_den = host_speed->speed_den;
        out_sum->state_schema_version = s->schema_version;
        return AE_V3_OK;
    }

    uint32_t blocks_due = 0u;
    bool sub_sim = false;
    ae_clock_advance_tick(&s->clock, &blocks_due, &sub_sim);

    for (uint32_t i = 0u; i < event_count; ++i) {
        AeCommandResultV3 r{};
        r.command_id = events[i].command_id;
        r.status = AE_CMD_ACCEPTED;
        out_results[i] = r;
        ++s->accepted_commands;
        s->l3_mask |= 1ULL;
    }
    if (io_result_count) *io_result_count = event_count;

    ++s->tick;
    s->l3_mask |= 1ULL;

    std::memset(out_sum, 0, sizeof(*out_sum));
    out_sum->tick                 = s->tick;
    out_sum->state_hash_64        = stateHash(s);
    out_sum->audio_sample_cursor  = ae_clock_event_sample(&s->clock, static_cast<uint32_t>(s->tick), 0u);
    out_sum->l3_event_mask        = s->l3_mask;
    out_sum->config_xxh3_64       = s->config_xxh3_64;
    out_sum->data_pack_xxh3_64    = s->data_pack_xxh3_64;
    out_sum->exec_state           = s->exec_state;
    out_sum->entity_count         = s->active_entities;
    out_sum->audio_blocks_due     = blocks_due;
    out_sum->sub_sim_stepped      = sub_sim ? 1u : 0u;
    out_sum->command_result_count = event_count;
    out_sum->speed_num            = host_speed ? host_speed->speed_num : 1u;
    out_sum->speed_den            = host_speed ? host_speed->speed_den : 1u;
    out_sum->elapsed_ms           = static_cast<int32_t>((s->tick * 1000ULL) / 60ULL);
    out_sum->state_schema_version = s->schema_version;
    return AE_V3_OK;
}

int v3_build_frame(const void* state_buf, const void*, double,
                   const AeFrameRecorderV3* rec, void* ctx) {
    const auto* s = static_cast<const BenchStateV3*>(state_buf);
    if (!s || !rec || !ctx) return AE_V3_ERR_INVALID_ARG;

    if (rec->set_camera) {
        AeFrameCameraV3 cam{};
        cam.position[0] = 0.0f; cam.position[1] = 2.0f; cam.position[2] = 7.2f;
        cam.target[0]   = 0.0f; cam.target[1]   = 1.2f; cam.target[2]   = 0.0f;
        cam.up[1]       = 1.0f;
        cam.fov_y_deg   = 45.0f;
        cam.z_near      = 0.1f;
        cam.z_far       = 60.0f;
        cam.aspect      = 640.0f / 360.0f;
        cam.exposure    = 1.10f;
        cam.width       = 640u;
        cam.height      = 360u;
        rec->set_camera(ctx, &cam);
    }

    if (rec->push_light) {
        AeFrameLightV3 sun{};
        sun.direction[0] = -0.35f; sun.direction[1] = -0.85f; sun.direction[2] = -0.38f;
        sun.color[0] = 1.0f; sun.color[1] = 0.96f; sun.color[2] = 0.90f;
        sun.intensity = 3.0f;
        sun.light_type = 0u;
        rec->push_light(ctx, &sun);
    }

    if (rec->push_instance_3d) {
        for (uint32_t i = 0u; i < kSceneEntityCount; ++i) {
            const auto& e = kSceneEntities[i];
            AeFrameInstance3DV3 inst{};
            inst.instance_id      = e.id;
            inst.mesh_id          = e.mesh_id;
            inst.material_id      = e.material_id;
            inst.skin_pose_offset = 0xFFFFFFFFu;
            inst.flags            = 3u;
            setMat4(inst.transform, e.scale[0], e.scale[1], e.scale[2], e.pos[0], e.pos[1], e.pos[2]);
            setMat4(inst.prev_transform, e.scale[0], e.scale[1], e.scale[2], e.pos[0], e.pos[1], e.pos[2]);
            rec->push_instance_3d(ctx, &inst);
        }
    }

    if (rec->push_2d_text_utf8) {
        char hud[96];
        std::snprintf(hud, sizeof(hud), "RGB vs CAUSAL 3D BENCH | ENTITIES:%u | TICK:%llu",
                      kSceneEntityCount, static_cast<unsigned long long>(s->tick));
        AeFrame2DTextV3 txt{};
        txt.elem_id = 1u; txt.x = 12.0f; txt.y = 12.0f; txt.max_w = 520.0f; txt.max_h = 22.0f;
        txt.font_px = 14.0f;
        txt.color_rgba8 = kUiTextFgRgba8;
        txt.bg_rgba8    = kUiPanelBgRgba8;
        txt.text_byte_len = static_cast<uint32_t>(std::strlen(hud));
        rec->push_2d_text_utf8(ctx, &txt, hud);
    }
    return AE_V3_OK;
}

int v3_extract_entities(const void* state_buf,
                        AeEntityObsHeader* out_hdr,
                        AeEntityObsRecord* out_recs,
                        uint32_t cap) {
    const auto* s = static_cast<const BenchStateV3*>(state_buf);
    if (!s || !out_hdr) return AE_V3_ERR_INVALID_ARG;
    std::memset(out_hdr, 0, sizeof(*out_hdr));
    out_hdr->magic            = AE_ENTITY_OBS_MAGIC;
    out_hdr->version          = AE_ENTITY_OBS_VERSION;
    out_hdr->record_stride    = sizeof(AeEntityObsRecord);
    out_hdr->entity_count     = kSceneEntityCount;
    out_hdr->entity_capacity  = cap;
    out_hdr->coord_handedness = AE_HANDEDNESS_RIGHT;
    out_hdr->coord_up_axis    = AE_AXIS_POS_Y;
    out_hdr->coord_cam_fwd    = AE_AXIS_NEG_Z;
    out_hdr->tick             = s->tick;
    out_hdr->total_byte_len   = sizeof(AeEntityObsHeader) +
                                static_cast<uint64_t>(kSceneEntityCount) * sizeof(AeEntityObsRecord);
    out_hdr->state_hash_64    = stateHash(s);
    if (kSceneEntityCount > cap) return AE_V3_ERR_TRUNCATION;
    if (!out_recs) return AE_V3_ERR_INVALID_ARG;
    std::memset(out_recs, 0, kSceneEntityCount * sizeof(AeEntityObsRecord));
    for (uint32_t i = 0u; i < kSceneEntityCount; ++i) {
        out_recs[i].entity_id  = kSceneEntities[i].id;
        out_recs[i].generation = 1u;
        out_recs[i].pos_um[0]  = static_cast<int64_t>(kSceneEntities[i].pos[0] * 1000000.0f);
        out_recs[i].pos_um[1]  = static_cast<int64_t>(kSceneEntities[i].pos[1] * 1000000.0f);
        out_recs[i].pos_um[2]  = static_cast<int64_t>(kSceneEntities[i].pos[2] * 1000000.0f);
        out_recs[i].rot_xyzw[3] = 1.0f;
    }
    return AE_V3_OK;
}

int v3_save_state(const void* state_buf, uint8_t* dst, uint32_t cap, uint32_t* out_len) {
    if (!state_buf || !out_len) return AE_V3_ERR_INVALID_ARG;
    *out_len = sizeof(BenchStateV3);
    if (!dst || cap < sizeof(BenchStateV3)) return AE_V3_ERR_BUFFER_TOO_SMALL;
    std::memcpy(dst, state_buf, sizeof(BenchStateV3));
    return AE_V3_OK;
}

int v3_load_state(void* state_buf, const uint8_t* src, uint32_t len) {
    if (!state_buf || !src || len != sizeof(BenchStateV3)) return AE_V3_ERR_INVALID_ARG;
    BenchStateV3 tmp{};
    std::memcpy(&tmp, src, sizeof(tmp));
    if (tmp.schema_version != kStateSchemaVersion) return AE_V3_ERR_UNSUPPORTED_VER;
    std::memcpy(state_buf, &tmp, sizeof(tmp));
    return AE_V3_OK;
}

int v3_migrate(uint32_t from_version, const uint8_t* src, uint32_t len, void* dst) {
    return (from_version == kStateSchemaVersion) ? v3_load_state(dst, src, len) : AE_V3_ERR_UNSUPPORTED_VER;
}

int v3_check_invariants(const void* state_buf, const AeStepSummaryV3* prev,
                        const AeStepSummaryV3* curr, char* out_viol, uint32_t cap) {
    if (!state_buf || !curr) return AE_V3_ERR_INVALID_ARG;
    if (prev && curr->tick != prev->tick + 1ULL) {
        if (out_viol && cap > 0u) std::snprintf(out_viol, cap, "tick_non_monotonic");
        return 1;
    }
    return 0;
}

const char* v3_outcome_name(uint32_t) { return "none"; }
const char* v3_l3_name(uint32_t idx) { return (idx == 0u) ? "scene_rendered" : ""; }
uint64_t    v3_l3_mask(void) { return 1ULL; }

void v3_bot_policy(const void* state_buf, uint32_t side, AeInputEventV3* out_ev) {
    if (!out_ev) return;
    std::memset(out_ev, 0, sizeof(*out_ev));
    const auto* s = static_cast<const BenchStateV3*>(state_buf);
    out_ev->tick = s ? s->tick : 0ULL;
    out_ev->source = side;
    out_ev->command_id = static_cast<uint32_t>((s ? s->tick : 0ULL) + 1ULL);
    out_ev->action = 0u;
}

void v3_fuzz_event(const void* state_buf, uint64_t rng, uint32_t, AeInputEventV3* out_ev) {
    v3_bot_policy(state_buf, 3u, out_ev);
    if (out_ev) out_ev->command_id = static_cast<uint32_t>((rng & 0xFFFFu) + 1u);
}

int v3_step_events(const void*,
                   AeHudSlotV2* out_hud, uint32_t* io_hud_count,
                   AeContactEventV2*, uint32_t* io_contact_count,
                   AeAudioEventV3*, uint32_t* io_audio_count) {
    if (io_contact_count) *io_contact_count = 0u;
    if (io_audio_count) *io_audio_count = 0u;
    if (io_hud_count) {
        const uint32_t cap = *io_hud_count;
        *io_hud_count = 1u;
        if (cap < 1u) return AE_V3_ERR_TRUNCATION;
        if (!out_hud) return AE_V3_ERR_INVALID_ARG;
        std::memset(out_hud, 0, sizeof(AeHudSlotV2));
        out_hud[0] = {
            0u, 1u, 12, 12, 420, 24,
            ae_hud_rgba_to_argb(kUiTextFgRgba8),
            ae_hud_rgba_to_argb(kUiPanelBgRgba8),
            100u, 100u, 100u, 100u, 0, 0, 0, 0
        };
    }
    return AE_V3_OK;
}

const char* v3_last_err(const void* state_buf) {
    const auto* s = static_cast<const BenchStateV3*>(state_buf);
    return s ? s->last_err : "";
}

AeGameV3 g_v3{};
bool     g_init = false;

} // namespace

extern "C" const AeGameV3* ae_game_v3_entry(void) {
    if (!g_init) {
        g_v3.abi_version          = AE_ABI_VERSION_3;
        g_v3.struct_size          = sizeof(AeGameV3);
        g_v3.layout_hash          = ae_abi_v3_compute_layout_hash();
        g_v3.state_bytes          = sizeof(BenchStateV3);
        g_v3.state_align          = alignof(BenchStateV3);
        g_v3.state_schema_version = kStateSchemaVersion;
        g_v3.max_entities         = kMaxEntities;
        g_v3.max_events_per_tick  = kMaxEventsPerTick;
        g_v3.l3_cell_count        = 1u;
        g_v3.get_spec             = v3_get_spec;
        g_v3.create_v3            = v3_create;
        g_v3.destroy              = v3_destroy;
        g_v3.step_v3              = v3_step;
        g_v3.build_frame          = v3_build_frame;
        g_v3.extract_entities     = v3_extract_entities;
        g_v3.save_state           = v3_save_state;
        g_v3.load_state           = v3_load_state;
        g_v3.migrate              = v3_migrate;
        g_v3.check_invariants     = v3_check_invariants;
        g_v3.get_outcome_name     = v3_outcome_name;
        g_v3.get_l3_cell_name     = v3_l3_name;
        g_v3.get_l3_required_mask = v3_l3_mask;
        g_v3.bot_policy           = v3_bot_policy;
        g_v3.generate_fuzz_event  = v3_fuzz_event;
        g_v3.extract_step_events  = v3_step_events;
        g_v3.get_last_error       = v3_last_err;
        g_init = true;
    }
    return &g_v3;
}
