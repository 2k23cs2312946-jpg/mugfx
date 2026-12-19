/* cozy_cabin.c — Snowfall Cabin: a warm little cabin on a snowy twilight island.
 *
 * A soft stylized diorama with glowing windows, chimney smoke, snow-laden pines,
 * a frozen pond, a snowman and gently falling snow. Built with the same
 * vk.h + fg.h + platform.h stack as the other desktop examples.
 */
#include "showcase_app.h"

typedef struct CabinTick {
    uint32_t smoke_first, smoke_count;
    uint32_t flake_first, flake_count;
    float    flake_phase[72];
    float    flake_speed[72];
} CabinTick;

static float cabin_rng(mu_pcg32 *r, float lo, float hi)
{
    return lo + ((float)mu_pcg32_next_u32(r) * (1.0f / 4294967296.0f)) * (hi - lo);
}

static void cabin_add(ScObj *objs, uint32_t *n, uint32_t mesh,
                      float px, float py, float pz,
                      float rx, float ry, float rz,
                      float sx, float sy, float sz,
                      float r, float g, float b,
                      float sr, float sg, float sb,
                      uint8_t kind, float gloss, float ao)
{
    objs[(*n)++] = (ScObj){
        .mesh = mesh, .pos = { px, py, pz }, .rot = { rx, ry, rz }, .scale = { sx, sy, sz },
        .albedo = { r, g, b }, .shade = { sr, sg, sb }, .mat_kind = kind,
        .gloss = gloss, .ink_weight = 0.0f, .ao = ao,
        .bob_amp = 0.0f, .bob_phase = 0.0f, .two_sided = false,
    };
}

static void cabin_tick(float dt, float t_sec, ScObj *objs, uint32_t obj_count, void *user)
{
    CabinTick *st = (CabinTick *)user;
    (void)obj_count;

    /* Warm chimney smoke curls up and drifts right, fading as it grows. */
    for (uint32_t k = 0; k < st->smoke_count; ++k)
    {
        ScObj *o = &objs[st->smoke_first + k];
        float speed = 0.11f + 0.015f * (float)k;
        o->pos[0] += (0.22f + 0.03f * (float)k) * dt;
        o->pos[1] += speed * dt;
        o->pos[2] -= 0.025f * dt;
        float prog = (o->pos[1] - 4.58f) / 2.25f;
        if (prog >= 1.0f) {
            o->pos[0] = 0.85f;
            o->pos[1] = 4.58f + 0.04f * (float)k;
            o->pos[2] = -1.15f;
            o->rot[1] = 0.0f;
            prog = 0.0f;
        }
        float base = 0.26f + 0.07f * (float)k;
        float s = base * (0.55f + 1.35f * prog);
        o->scale[0] = o->scale[1] = o->scale[2] = s;
        o->rot[1] += 0.35f * dt;
    }

    /* Wind-driven snow drifts across the island and wraps around. */
    for (uint32_t k = 0; k < st->flake_count; ++k)
    {
        ScObj *o = &objs[st->flake_first + k];
        float ph = st->flake_phase[k];
        o->pos[0] += (0.46f + 0.25f * sinf(t_sec * 1.3f + ph)) * dt;
        o->pos[2] += (0.20f + 0.18f * cosf(t_sec * 1.1f + ph * 1.7f)) * dt;
        o->pos[1] -= st->flake_speed[k] * dt;
        o->rot[1] += 0.6f * dt;
        if (o->pos[1] < 0.05f) o->pos[1] += 10.5f;
        if (o->pos[0] > 10.5f) o->pos[0] -= 21.0f;
        if (o->pos[2] > 9.5f)  o->pos[2] -= 19.0f;
    }
}

int main(int argc, char **argv)
{
    enum {
        M_BOX, M_GABLE, M_ISLAND, M_FIELD, M_DRIFT, M_ICE, M_POST, M_TRUNK, M_PINE,
        M_ROCK, M_BALL, M_SMOKE, M_LANTERN, M_STONE, M_FLAKE, M_CARROT,
        M_STICK, M_COAL, M_TORUS, M_COUNT
    };
    mu_shape shapes[M_COUNT];
    shapes[M_BOX]     = mu_shape_rounded_box_extents(1.0f, 1.0f, 1.0f, 0.065f, 4);
    shapes[M_ISLAND]  = mu_shape_rounded_cylinder(7.4f, 1.1f, 0.42f, 44, 5);
    shapes[M_FIELD]   = mu_shape_disk(120.0f, 56, 6);
    shapes[M_DRIFT]   = mu_shape_hemisphere(22, 10, 1.0f);
    shapes[M_ICE]     = mu_shape_disk(2.25f, 40, 7);
    shapes[M_POST]    = mu_shape_rounded_cylinder(0.075f, 1.0f, 0.03f, 10, 2);
    shapes[M_TRUNK]   = mu_shape_rounded_cylinder(0.19f, 0.85f, 0.06f, 11, 2);
    shapes[M_PINE]    = mu_shape_empty();
    for (int t = 0; t < 3; ++t) {
        float r = 1.10f - (float)t * 0.28f;
        float h = 1.35f - (float)t * 0.18f;
        mu_shape tier = mu_shape_cone(15, 2, r, h);
        mu_shape_translate(&tier, (mu_vec3){ 0.0f, 0.62f + (float)t * 0.70f + h * 0.5f, 0.0f });
        mu_shape_merge(&shapes[M_PINE], &tier);
        mu_shape_free(&tier);
    }
    shapes[M_ROCK]    = mu_shape_rock(2, 1.0f, 0.22f, 55u);
    mu_shape_taubin_smooth(&shapes[M_ROCK], 4, 0.5f, -0.53f);
    shapes[M_BALL]    = mu_shape_sphere(16, 12, 1.0f);
    shapes[M_SMOKE]   = mu_shape_icosphere(2, 0.6f);
    shapes[M_LANTERN] = mu_shape_sphere(14, 10, 0.22f);
    shapes[M_STONE]   = mu_shape_rounded_cylinder(0.44f, 0.12f, 0.05f, 18, 2);
    shapes[M_FLAKE]   = mu_shape_icosahedron(0.055f);
    shapes[M_CARROT]  = mu_shape_cone(10, 2, 0.085f, 0.38f);
    shapes[M_STICK]   = mu_shape_rounded_cylinder(0.032f, 0.95f, 0.015f, 7, 1);
    shapes[M_COAL]    = mu_shape_sphere(10, 8, 0.055f);
    shapes[M_TORUS]   = mu_shape_torus(22, 10, 0.30f, 0.075f);
    {
        mu_vec2 tri[3] = { { -1.9f, 0.0f }, { 1.9f, 0.0f }, { 0.0f, 0.96f } };
        shapes[M_GABLE] = mu_shape_extrude(tri, 3, 2.78f, 0.0f);
        mu_shape_rotate(&shapes[M_GABLE], (mu_vec3){ 1, 0, 0 }, -MU_PI * 0.5f);
    }

    ScObj objs[240];
    uint32_t n = 0;

    /* ---------------- snowy island & frozen pond ---------------- */
    /* wide snowfield so the little island sits in a soft blue-white landscape */
    cabin_add(objs, &n, M_FIELD, 0.0f, -1.16f, 0.0f, 0, 0, 0, 1.0f, 1.0f, 1.0f,
              0.78f, 0.84f, 0.95f, 0.46f, 0.58f, 0.86f, MAT_SOLID, 0.16f, 1.0f);
    cabin_add(objs, &n, M_ISLAND, 0.0f, -1.1f, 0.0f, 0, 0, 0, 1.0f, 1.0f, 0.95f,
              0.94f, 0.95f, 1.00f, 0.52f, 0.64f, 0.88f, MAT_SNOW, 0.22f, 1.0f);
    cabin_add(objs, &n, M_ICE, 4.0f, 0.035f, 2.2f, 0, 0, 0, 1.0f, 1.0f, 0.92f,
              0.64f, 0.86f, 0.98f, 0.34f, 0.56f, 0.84f, MAT_ICE, 0.85f, 1.0f);

    /* Soft snow drifts: behind the cabin, along the pond and island rim. */
    static const float drifts[8][5] = {
        { -3.6f, -0.02f, -3.1f, 2.2f, 0.42f },
        {  0.6f, -0.02f, -3.6f, 2.4f, 0.46f },
        {  5.6f, -0.04f, -0.4f, 1.7f, 0.38f },
        {  6.4f, -0.04f,  1.5f, 1.3f, 0.34f },
        { -5.5f, -0.02f,  2.6f, 1.8f, 0.40f },
        { -1.8f, -0.02f,  4.2f, 1.6f, 0.34f },
        {  2.2f, -0.03f,  5.3f, 1.4f, 0.32f },
        { -4.6f, -0.02f, -0.9f, 1.5f, 0.33f },
    };
    for (int i = 0; i < 8; ++i)
        cabin_add(objs, &n, M_DRIFT, drifts[i][0], drifts[i][1], drifts[i][2],
                  0, (float)i * 0.7f, 0, drifts[i][3], drifts[i][4], drifts[i][3] * 0.8f,
                  0.95f, 0.96f, 1.0f, 0.54f, 0.66f, 0.90f, MAT_SNOW, 0.2f, 1.0f);

    /* ---------------- the cabin ---------------- */
    const float cx = -0.5f, cz = -0.7f;
    /* plank body */
    cabin_add(objs, &n, M_BOX, cx, 1.20f, cz, 0, 0, 0, 4.0f, 2.30f, 3.0f,
              0.56f, 0.34f, 0.22f, 0.34f, 0.20f, 0.26f, MAT_SOLID, 0.12f, 1.0f);
    /* gable under the roof */
    cabin_add(objs, &n, M_GABLE, cx, 2.35f, cz, 0, 0, 0, 1.0f, 1.0f, 1.0f,
              0.52f, 0.31f, 0.20f, 0.32f, 0.19f, 0.25f, MAT_SOLID, 0.10f, 1.0f);

    /* roof slabs + thick snow blankets */
    cabin_add(objs, &n, M_BOX, -1.62f, 2.745f, cz, 0, 0, 0.458f, 2.64f, 0.20f, 3.70f,
              0.60f, 0.24f, 0.20f, 0.36f, 0.16f, 0.24f, MAT_SOLID, 0.14f, 0.88f);
    cabin_add(objs, &n, M_BOX,  0.62f, 2.745f, cz, 0, 0,-0.458f, 2.64f, 0.20f, 3.70f,
              0.60f, 0.24f, 0.20f, 0.36f, 0.16f, 0.24f, MAT_SOLID, 0.14f, 0.88f);
    cabin_add(objs, &n, M_BOX, -1.69f, 2.895f, cz, 0, 0, 0.458f, 2.54f, 0.14f, 3.62f,
              0.94f, 0.96f, 1.00f, 0.54f, 0.66f, 0.90f, MAT_SNOW, 0.24f, 0.95f);
    cabin_add(objs, &n, M_BOX,  0.69f, 2.895f, cz, 0, 0,-0.458f, 2.54f, 0.14f, 3.62f,
              0.94f, 0.96f, 1.00f, 0.54f, 0.66f, 0.90f, MAT_SNOW, 0.24f, 0.95f);

    /* chimney + snow cap */
    cabin_add(objs, &n, M_BOX, 0.85f, 3.35f, -1.15f, 0, 0, 0, 0.62f, 1.90f, 0.62f,
              0.58f, 0.56f, 0.62f, 0.36f, 0.34f, 0.44f, MAT_SOLID, 0.10f, 0.90f);
    cabin_add(objs, &n, M_BOX, 0.85f, 4.39f, -1.15f, 0, 0, 0, 0.80f, 0.16f, 0.80f,
              0.94f, 0.96f, 1.00f, 0.54f, 0.66f, 0.90f, MAT_SNOW, 0.20f, 0.95f);

    /* front door, knob and warm trim */
    cabin_add(objs, &n, M_BOX, cx, 0.86f, cz + 1.56f, 0, 0, 0, 0.80f, 1.34f, 0.12f,
              0.30f, 0.17f, 0.12f, 0.18f, 0.10f, 0.14f, MAT_SOLID, 0.18f, 0.92f);
    cabin_add(objs, &n, M_BALL, cx + 0.27f, 0.86f, cz + 1.63f, 0, 0, 0, 0.055f, 0.055f, 0.055f,
              1.00f, 0.80f, 0.38f, 1.00f, 0.68f, 0.28f, MAT_GLOW, 1.8f, 1.0f);
    /* door frame */
    cabin_add(objs, &n, M_BOX, cx - 0.44f, 0.88f, cz + 1.54f, 0, 0, 0, 0.10f, 1.46f, 0.16f,
              0.28f, 0.16f, 0.12f, 0.17f, 0.10f, 0.13f, MAT_SOLID, 0.12f, 0.95f);
    cabin_add(objs, &n, M_BOX, cx + 0.44f, 0.88f, cz + 1.54f, 0, 0, 0, 0.10f, 1.46f, 0.16f,
              0.28f, 0.16f, 0.12f, 0.17f, 0.10f, 0.13f, MAT_SOLID, 0.12f, 0.95f);
    cabin_add(objs, &n, M_BOX, cx, 1.57f, cz + 1.54f, 0, 0, 0, 0.98f, 0.10f, 0.16f,
              0.28f, 0.16f, 0.12f, 0.17f, 0.10f, 0.13f, MAT_SOLID, 0.12f, 0.95f);

    /* glowing front windows + wooden frames and mullions */
    static const float wins[2][2] = { { -1.72f, 1.62f }, { 0.72f, 1.62f } };
    for (int w = 0; w < 2; ++w) {
        float wx = wins[w][0], wy = wins[w][1];
        float wz = cz + 1.54f;
        cabin_add(objs, &n, M_BOX, wx, wy, wz, 0, 0, 0, 0.64f, 0.74f, 0.10f,
                  1.00f, 0.80f, 0.42f, 1.00f, 0.62f, 0.24f, MAT_GLOW, 2.6f, 1.0f);
        cabin_add(objs, &n, M_BOX, wx - 0.34f, wy, wz + 0.04f, 0, 0, 0, 0.075f, 0.88f, 0.10f,
                  0.26f, 0.15f, 0.11f, 0.15f, 0.09f, 0.12f, MAT_SOLID, 0.12f, 0.95f);
        cabin_add(objs, &n, M_BOX, wx + 0.34f, wy, wz + 0.04f, 0, 0, 0, 0.075f, 0.88f, 0.10f,
                  0.26f, 0.15f, 0.11f, 0.15f, 0.09f, 0.12f, MAT_SOLID, 0.12f, 0.95f);
        cabin_add(objs, &n, M_BOX, wx, wy + 0.40f, wz + 0.04f, 0, 0, 0, 0.76f, 0.075f, 0.10f,
                  0.26f, 0.15f, 0.11f, 0.15f, 0.09f, 0.12f, MAT_SOLID, 0.12f, 0.95f);
        cabin_add(objs, &n, M_BOX, wx, wy - 0.40f, wz + 0.04f, 0, 0, 0, 0.76f, 0.075f, 0.10f,
                  0.26f, 0.15f, 0.11f, 0.15f, 0.09f, 0.12f, MAT_SOLID, 0.12f, 0.95f);
        cabin_add(objs, &n, M_BOX, wx, wy, wz + 0.055f, 0, 0, 0, 0.055f, 0.76f, 0.08f,
                  0.26f, 0.15f, 0.11f, 0.15f, 0.09f, 0.12f, MAT_SOLID, 0.12f, 0.95f);
        cabin_add(objs, &n, M_BOX, wx, wy, wz + 0.055f, 0, 0, 0, 0.64f, 0.055f, 0.08f,
                  0.26f, 0.15f, 0.11f, 0.15f, 0.09f, 0.12f, MAT_SOLID, 0.12f, 0.95f);
    }

    /* side windows: right wall faces +X, left wall faces -X */
    cabin_add(objs, &n, M_BOX, cx + 2.04f, 1.55f, cz, 0, 0, 0, 0.10f, 0.68f, 0.78f,
              1.00f, 0.80f, 0.42f, 1.00f, 0.62f, 0.24f, MAT_GLOW, 2.3f, 1.0f);
    cabin_add(objs, &n, M_BOX, cx + 2.08f, 1.55f, cz, 0, 0, 0, 0.07f, 0.78f, 0.09f,
              0.26f, 0.15f, 0.11f, 0.15f, 0.09f, 0.12f, MAT_SOLID, 0.12f, 0.95f);
    cabin_add(objs, &n, M_BOX, cx - 2.04f, 1.52f, cz + 0.4f, 0, 0, 0, 0.10f, 0.64f, 0.66f,
              1.00f, 0.80f, 0.42f, 1.00f, 0.62f, 0.24f, MAT_GLOW, 2.1f, 1.0f);

    /* corner timber beams */
    static const float beams[4][2] = { { -2.04f, -2.24f }, { -2.04f, 0.84f }, { 1.04f, -2.24f }, { 1.04f, 0.84f } };
    for (int i = 0; i < 4; ++i)
        cabin_add(objs, &n, M_BOX, cx + beams[i][0], 1.22f, cz + beams[i][1], 0, 0, 0,
                  0.16f, 2.36f, 0.16f, 0.34f, 0.20f, 0.14f, 0.20f, 0.12f, 0.16f, MAT_SOLID, 0.12f, 0.95f);
    /* log bands across the front */
    for (int i = 0; i < 5; ++i)
        cabin_add(objs, &n, M_BOX, cx, 0.38f + (float)i * 0.44f, cz + 1.53f, 0, 0, 0,
                  4.06f, 0.06f, 0.08f, 0.50f, 0.30f, 0.19f, 0.30f, 0.18f, 0.23f, MAT_SOLID, 0.10f, 0.95f);

    /* porch deck, step, awning and snow */
    cabin_add(objs, &n, M_BOX, cx, 0.24f, cz + 2.18f, 0, 0, 0, 3.90f, 0.16f, 1.20f,
              0.52f, 0.34f, 0.23f, 0.32f, 0.20f, 0.24f, MAT_SOLID, 0.12f, 0.90f);
    cabin_add(objs, &n, M_BOX, cx, 0.11f, cz + 2.95f, 0, 0, 0, 1.45f, 0.13f, 0.46f,
              0.56f, 0.38f, 0.27f, 0.34f, 0.22f, 0.26f, MAT_SOLID, 0.12f, 0.92f);
    cabin_add(objs, &n, M_BOX, cx, 1.83f, cz + 2.03f, 0, 0, 0, 4.20f, 0.15f, 1.02f,
              0.50f, 0.26f, 0.20f, 0.30f, 0.16f, 0.22f, MAT_SOLID, 0.14f, 0.88f);
    cabin_add(objs, &n, M_BOX, cx, 1.96f, cz + 2.03f, 0, 0, 0, 4.10f, 0.12f, 0.94f,
              0.94f, 0.96f, 1.00f, 0.54f, 0.66f, 0.90f, MAT_SNOW, 0.24f, 0.95f);
    cabin_add(objs, &n, M_POST, cx - 1.86f, 0.30f, cz + 2.46f, 0, 0, 0, 1.0f, 1.48f, 1.0f,
              0.42f, 0.27f, 0.19f, 0.24f, 0.15f, 0.20f, MAT_SOLID, 0.12f, 0.90f);
    cabin_add(objs, &n, M_POST, cx + 1.86f, 0.30f, cz + 2.46f, 0, 0, 0, 1.0f, 1.48f, 1.0f,
              0.42f, 0.27f, 0.19f, 0.24f, 0.15f, 0.20f, MAT_SOLID, 0.12f, 0.90f);

    /* hanging porch lantern */
    cabin_add(objs, &n, M_LANTERN, cx + 1.08f, 1.42f, cz + 2.36f, 0, 0, 0, 0.95f, 0.95f, 0.95f,
              1.00f, 0.80f, 0.42f, 1.00f, 0.64f, 0.24f, MAT_GLOW, 2.7f, 1.0f);
    objs[n - 1].bob_amp = 0.025f; objs[n - 1].bob_phase = 0.4f;

    /* ---------------- pines ringing the island ---------------- */
    static const float pines[8][4] = {
        { -5.55f, -1.55f, 1.30f, 0.8f }, { -4.35f, -3.20f, 1.05f, 2.1f },
        { -2.25f, -4.45f, 1.42f, 3.7f }, {  0.35f, -5.10f, 1.18f, 5.0f },
        {  2.75f, -4.35f, 1.55f, 1.2f }, {  4.95f, -2.35f, 1.22f, 4.1f },
        {  5.45f, -0.75f, 0.92f, 5.6f }, { -5.70f,  1.35f, 1.08f, 2.9f },
    };
    for (int i = 0; i < 8; ++i) {
        float px = pines[i][0], pz = pines[i][1], s = pines[i][2], ry = pines[i][3];
        cabin_add(objs, &n, M_TRUNK, px, 0.02f, pz, 0, ry, 0, s, s, s,
                  0.40f, 0.25f, 0.17f, 0.22f, 0.14f, 0.17f, MAT_SOLID, 0.1f, 0.92f);
        cabin_add(objs, &n, M_PINE, px, 0.02f, pz, 0, ry, 0, s, s, s,
                  0.16f, 0.42f, 0.34f, 0.09f, 0.24f, 0.29f, MAT_SNOW_PINE, 0.18f, 0.96f);
    }

    /* a couple of snow-dusted boulders */
    static const float rocks[4][4] = {
        { -3.25f, 0.18f, 2.95f, 0.62f }, { 5.55f, 0.22f, 2.95f, 0.72f },
        { 1.90f, 0.14f, -3.55f, 0.55f }, { -4.85f, 0.16f, -0.45f, 0.58f },
    };
    for (int i = 0; i < 4; ++i)
        cabin_add(objs, &n, M_ROCK, rocks[i][0], rocks[i][1], rocks[i][2], 0, (float)i * 1.1f, 0,
                  rocks[i][3], rocks[i][3] * 0.72f, rocks[i][3],
                  0.92f, 0.94f, 1.0f, 0.54f, 0.66f, 0.88f, MAT_SNOW, 0.18f, 0.92f);

    /* stepping-stone path from the porch toward the pond */
    for (int i = 0; i < 6; ++i)
        cabin_add(objs, &n, M_STONE, cx + (i & 1 ? 0.18f : -0.08f) + 0.25f * (float)i * 0.25f,
                  0.015f, 2.25f + (float)i * 0.62f, 0, (float)i * 0.7f, 0,
                  1.0f + 0.10f * ((i & 1) ? 1.0f : -0.4f), 1.0f, 0.92f,
                  0.78f, 0.80f, 0.88f, 0.42f, 0.48f, 0.64f, MAT_SOLID, 0.16f, 0.95f);

    /* garden lanterns along the path and pond */
    static const float posts[4][3] = {
        { cx - 1.25f, 0.02f, 3.25f }, { cx + 1.15f, 0.02f, 3.95f },
        { 4.45f, 0.02f, 4.70f }, { -3.65f, 0.02f, 1.15f },
    };
    for (int i = 0; i < 4; ++i) {
        float lx = posts[i][0], lz = posts[i][2], ly = posts[i][1];
        cabin_add(objs, &n, M_POST, lx, ly, lz, 0, 0, 0, 0.72f, 0.86f, 0.72f,
                  0.38f, 0.24f, 0.18f, 0.21f, 0.13f, 0.18f, MAT_SOLID, 0.12f, 0.9f);
        cabin_add(objs, &n, M_LANTERN, lx, ly + 0.93f, lz, 0, 0, 0, 0.72f, 0.72f, 0.72f,
                  1.00f, 0.82f, 0.46f, 1.00f, 0.66f, 0.26f, MAT_GLOW, 2.5f, 1.0f);
        objs[n - 1].bob_amp = 0.015f; objs[n - 1].bob_phase = (float)i * 1.3f;
    }

    /* ---------------- friendly snowman by the pond ---------------- */
    const float sx = 1.35f, sz = 3.55f;
    cabin_add(objs, &n, M_BALL, sx, 0.43f, sz, 0, 0, 0, 0.55f, 0.48f, 0.52f,
              0.95f, 0.97f, 1.0f, 0.54f, 0.66f, 0.90f, MAT_SNOW, 0.22f, 0.95f);
    cabin_add(objs, &n, M_BALL, sx, 0.96f, sz, 0, 0, 0, 0.42f, 0.38f, 0.40f,
              0.95f, 0.97f, 1.0f, 0.54f, 0.66f, 0.90f, MAT_SNOW, 0.22f, 0.95f);
    cabin_add(objs, &n, M_BALL, sx, 1.43f, sz, 0, 0, 0, 0.32f, 0.30f, 0.32f,
              0.96f, 0.97f, 1.0f, 0.54f, 0.66f, 0.90f, MAT_SNOW, 0.24f, 0.96f);
    /* scarf */
    cabin_add(objs, &n, M_TORUS, sx, 1.22f, sz, 0, 0, 0, 1.0f, 0.82f, 1.0f,
              0.82f, 0.22f, 0.24f, 0.50f, 0.14f, 0.22f, MAT_SOLID, 0.2f, 0.95f);
    /* coal eyes, smile buttons */
    cabin_add(objs, &n, M_COAL, sx - 0.10f, 1.49f, sz + 0.285f, 0, 0, 0, 1, 1, 1,
              0.12f, 0.11f, 0.13f, 0.06f, 0.06f, 0.08f, MAT_SOLID, 0.5f, 0.9f);
    cabin_add(objs, &n, M_COAL, sx + 0.10f, 1.49f, sz + 0.285f, 0, 0, 0, 1, 1, 1,
              0.12f, 0.11f, 0.13f, 0.06f, 0.06f, 0.08f, MAT_SOLID, 0.5f, 0.9f);
    cabin_add(objs, &n, M_COAL, sx, 0.96f, sz + 0.38f, 0, 0, 0, 1, 1, 1,
              0.12f, 0.11f, 0.13f, 0.06f, 0.06f, 0.08f, MAT_SOLID, 0.5f, 0.9f);
    cabin_add(objs, &n, M_COAL, sx, 0.78f, sz + 0.405f, 0, 0, 0, 0.85f, 0.85f, 0.85f,
              0.12f, 0.11f, 0.13f, 0.06f, 0.06f, 0.08f, MAT_SOLID, 0.5f, 0.9f);
    /* carrot nose pointing +Z */
    cabin_add(objs, &n, M_CARROT, sx, 1.42f, sz + 0.36f, MU_PI * 0.5f, 0, 0, 1.0f, 1.0f, 1.0f,
              1.00f, 0.46f, 0.14f, 0.72f, 0.28f, 0.12f, MAT_SOLID, 0.22f, 0.95f);
    /* twig arms */
    cabin_add(objs, &n, M_STICK, sx + 0.36f, 1.00f, sz, 0, 0, -1.15f, 1.0f, 1.0f, 1.0f,
              0.36f, 0.23f, 0.16f, 0.20f, 0.13f, 0.16f, MAT_SOLID, 0.1f, 0.92f);
    cabin_add(objs, &n, M_STICK, sx - 0.36f, 1.00f, sz, 0, 0, 1.15f, 1.0f, 1.0f, 1.0f,
              0.36f, 0.23f, 0.16f, 0.20f, 0.13f, 0.16f, MAT_SOLID, 0.1f, 0.92f);

    /* ---------------- distant snowfield forest ---------------- */
    static const float far_pines[7][4] = {
        { -11.5f, -11.0f, 1.70f, 0.4f }, { -6.0f, -14.0f, 1.45f, 1.6f },
        {   0.8f, -16.5f, 1.85f, 2.9f }, {  7.5f, -13.0f, 1.55f, 4.0f },
        {  12.5f,  -7.5f, 1.35f, 5.2f }, { -13.0f,   1.0f, 1.30f, 2.2f },
        {  -1.5f,  13.5f, 1.20f, 0.9f },
    };
    for (int i = 0; i < 7; ++i) {
        float px = far_pines[i][0], pz = far_pines[i][1], s = far_pines[i][2];
        cabin_add(objs, &n, M_TRUNK, px, -1.15f, pz, 0, far_pines[i][3], 0, s, s, s,
                  0.38f, 0.24f, 0.20f, 0.22f, 0.15f, 0.20f, MAT_SOLID, 0.1f, 0.92f);
        cabin_add(objs, &n, M_PINE, px, -1.15f, pz, 0, far_pines[i][3], 0, s, s, s,
                  0.18f, 0.40f, 0.38f, 0.12f, 0.24f, 0.32f, MAT_SNOW_PINE, 0.16f, 0.96f);
    }
    static const float far_drifts[4][5] = {
        { -14.0f, -1.16f, -10.0f, 6.0f, 1.10f },
        {   8.0f, -1.16f, -15.0f, 7.0f, 1.25f },
        {  15.0f, -1.16f,   2.0f, 5.0f, 0.90f },
        { -12.0f, -1.16f,   9.0f, 5.5f, 0.95f },
    };
    for (int i = 0; i < 4; ++i)
        cabin_add(objs, &n, M_DRIFT, far_drifts[i][0], far_drifts[i][1], far_drifts[i][2],
                  0, (float)i * 0.9f, 0, far_drifts[i][3], far_drifts[i][4], far_drifts[i][3] * 0.85f,
                  0.80f, 0.85f, 0.96f, 0.48f, 0.60f, 0.88f, MAT_SOLID, 0.15f, 0.95f);

    /* ---------------- chimney smoke ---------------- */
    CabinTick tick = {0};
    tick.smoke_first = n;
    tick.smoke_count = 7;
    for (uint32_t k = 0; k < tick.smoke_count; ++k) {
        float base = 0.26f + 0.07f * (float)k;
        cabin_add(objs, &n, M_SMOKE,
                  0.85f + 0.04f * (float)k, 4.58f + 0.04f * (float)k, -1.15f,
                  0, 0.4f * (float)k, 0, base, base, base,
                  0.82f, 0.85f, 0.92f, 0.52f, 0.56f, 0.72f, MAT_SOLID, 0.0f, 1.0f);
    }

    /* ---------------- drifting snowflakes ---------------- */
    mu_pcg32 rng;
    mu_pcg32_init(&rng, 20261219u, 31u);
    tick.flake_first = n;
    tick.flake_count = 68;
    for (uint32_t k = 0; k < tick.flake_count; ++k) {
        tick.flake_phase[k] = cabin_rng(&rng, 0.0f, 6.28318f);
        tick.flake_speed[k] = cabin_rng(&rng, 0.85f, 1.85f);
        float sc = cabin_rng(&rng, 0.55f, 1.45f);
        cabin_add(objs, &n, M_FLAKE,
                  cabin_rng(&rng, -10.0f, 10.0f), cabin_rng(&rng, 0.4f, 10.2f), cabin_rng(&rng, -8.5f, 9.0f),
                  0, 0, 0, sc, sc, sc,
                  1.0f, 1.0f, 1.0f, 0.82f, 0.90f, 1.00f, MAT_GLOW, 1.35f, 1.0f);
    }

    ShowcaseConfig cfg = {
        .title = "mugfx: Snowfall Cabin", .style_id = STYLE_SOFT3D,
        .orbit_deg = -18.0f, .elev_deg = 13.5f, .distance = 14.0f, .target_y = 1.75f, .shadow_reach = 12.5f,
        .sun_dir = { -0.72f, 0.36f, 0.46f }, .sun_color = { 1.02f, 0.78f, 0.56f },
        .sky_color = { 0.42f, 0.44f, 0.64f },
        .zenith = { 0.04f, 0.05f, 0.14f }, .mid_sky = { 0.16f, 0.14f, 0.30f }, .horizon = { 0.42f, 0.26f, 0.36f },
        .fog_color = { 0.38f, 0.30f, 0.44f }, .fog_density = 0.012f,
        .ink_color = { 0, 0, 0, 0.0f }, .edge_thresh = { 1, 0.1f, 0.4f, 0.2f },
        .grade = { 1.00f, 0.50f, 1.12f, 0.42f }, .paper_strength = 0.0f, .bloom_threshold = 0.85f,
        .dof = { 14.0f, 4.5f, 12.5f, 7.0f },
        .tick = cabin_tick, .tick_user = &tick,
    };
    int r = showcase_run(argc, argv, &cfg, shapes, M_COUNT, objs, n);
    for (int i = 0; i < M_COUNT; ++i) mu_shape_free(&shapes[i]);
    return r;
}
