#ifndef KILNVALE_APP_H
#define KILNVALE_APP_H

/* Pure C99 game root for Kilnvale Stage 1.
 * Fixed 60 Hz simulation accumulator with 4-step clamp for deterministic shots.
 */

#include "body.h"
#include "mood.h"
#include "../../mu_lib/mu/mu_pcg.h"
#include <stdint.h>

MU_BEGIN_EXTERN_C

static const float    KV_FIXED_DT_SEC = 1.0f / 60.0f;
static const uint32_t KV_MAX_STEPS    = 4u;

typedef struct KvInputFrame {
    float   move_xz[2];
    uint8_t wants_hop;
    uint8_t target_weather;
    uint8_t pad[2];
    float   weather_intensity;
    float   vitality;
} KvInputFrame;

typedef struct KvApp {
    KvMoodState      mood;
    KvBodyPool       bodies;
    KvWorldColliders colliders;
    KvBodyControl    controls[KV_BODY_CAP];
    mu_pcg32         rng_world;
    mu_pcg32         rng_ai;
    float            accum_sec;
    float            interp_alpha;
    uint64_t         tick_count;
    uint16_t         player_id;
    uint16_t         pad;
} KvApp;

void     init_app(KvApp *app, uint64_t seed);
uint32_t step_app(KvApp *app, const KvInputFrame *input, float frame_dt_sec);
void     app_interp_pos(const KvApp *app, uint16_t body_id, float out_pos[3]);

MU_END_EXTERN_C

#endif
