#include "app.h"
#include "../../mu_lib/mu/mu_math.h"
#include <math.h>
#include <string.h>

static const float KV_TOD_SPEED_PER_SEC = 1.0f / 360.0f; /* 6-minute full day cycle */
static const float KV_PLAYER_HOP        = 6.8f;

void init_app(KvApp *app, uint64_t seed) {
    MU_ASSERT(app != NULL);
    memset(app, 0, sizeof(*app));
    mu_pcg32_init(&app->rng_world, seed, 1u);
    mu_pcg32_init(&app->rng_ai, seed, 2u);
    init_mood(&app->mood);
    init_bodies(&app->bodies);
    init_colliders(&app->colliders);

    float floor_n[3] = { 0.0f, 1.0f, 0.0f };
    add_plane_collider(&app->colliders, floor_n, 0.0f);

    float start[3] = { 0.0f, 0.70f, 0.0f };
    app->player_id = add_body(&app->bodies, KV_FAMILY_DEWBELLE, KV_TRAIT_GLOW, start, 0.55f);
}

uint32_t step_app(KvApp *app, const KvInputFrame *input, float frame_dt_sec) {
    MU_ASSERT(app != NULL && input != NULL);
    float clamped = frame_dt_sec > 0.0f ? frame_dt_sec : 0.0f;
    app->accum_sec += clamped;

    uint32_t steps = 0u;
    while (app->accum_sec >= KV_FIXED_DT_SEC && steps < KV_MAX_STEPS) {
        KvBodyControl *pc = &app->controls[app->player_id];
        pc->move_dir[0] = input->move_xz[0];
        pc->move_dir[1] = 0.0f;
        pc->move_dir[2] = input->move_xz[1];
        pc->wants_hop   = (steps == 0u) ? input->wants_hop : 0u;
        pc->hop_impulse = KV_PLAYER_HOP;

        step_mood(&app->mood, KV_FIXED_DT_SEC, KV_TOD_SPEED_PER_SEC,
                  input->target_weather, input->weather_intensity, input->vitality);
        step_bodies(&app->bodies, app->controls, &app->colliders, KV_FIXED_DT_SEC);

        app->accum_sec -= KV_FIXED_DT_SEC;
        app->tick_count++;
        steps++;
    }
    /* Drop excess backlog after hitting the 4-step clamp to avoid spiral of death. */
    if (steps == KV_MAX_STEPS && app->accum_sec >= KV_FIXED_DT_SEC) {
        app->accum_sec = fmodf(app->accum_sec, KV_FIXED_DT_SEC);
    }
    app->interp_alpha = mu_clamp(app->accum_sec / KV_FIXED_DT_SEC, 0.0f, 1.0f);
    return steps;
}

void app_interp_pos(const KvApp *app, uint16_t body_id, float out_pos[3]) {
    MU_ASSERT(app != NULL && out_pos != NULL && body_id < app->bodies.count);
    float a = app->interp_alpha;
    out_pos[0] = mu_lerp(app->bodies.prev_px[body_id], app->bodies.px[body_id], a);
    out_pos[1] = mu_lerp(app->bodies.prev_py[body_id], app->bodies.py[body_id], a);
    out_pos[2] = mu_lerp(app->bodies.prev_pz[body_id], app->bodies.pz[body_id], a);
}
