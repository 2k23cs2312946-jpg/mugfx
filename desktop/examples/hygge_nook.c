/* hygge_nook.c — Hygge Reading Nook: a cutaway room at dusk.
 *
 * A warm little diorama interior: fireplace with flickering fire, a big
 * caramel armchair with a cream throw, floor lamp, crowded bookshelf, starry
 * window with curtains, coffee table with a steaming mug, a sleeping cat,
 * a potted plant and a string of warm fairy lights on the mantel.
 */
#include "showcase_app.h"

typedef struct NookTick {
    uint32_t flame_first, flame_count;
    float    flame_phase[8];
    float    flame_scale[8];
    uint32_t mote_first, mote_count;
    float    mote_phase[16];
} NookTick;

static float nook_rng(mu_pcg32 *r, float lo, float hi)
{
    return lo + ((float)mu_pcg32_next_u32(r) * (1.0f / 4294967296.0f)) * (hi - lo);
}

static void nook_add(ScObj *objs, uint32_t *n, uint32_t mesh,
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

static void merge_box(mu_shape *dst, float sx, float sy, float sz, float r,
                      float tx, float ty, float tz)
{
    mu_shape b = mu_shape_rounded_box_extents(sx, sy, sz, r, 4);
    mu_shape_translate(&b, (mu_vec3){ tx, ty, tz });
    mu_shape_merge(dst, &b);
    mu_shape_free(&b);
}

static void nook_tick(float dt, float t_sec, ScObj *objs, uint32_t obj_count, void *user)
{
    NookTick *st = (NookTick *)user;
    (void)dt; (void)obj_count;
    /* gentle flame sway & flicker */
    for (uint32_t k = 0; k < st->flame_count; ++k) {
        ScObj *o = &objs[st->flame_first + k];
        float ph = st->flame_phase[k];
        float f = 1.0f + 0.10f * sinf(t_sec * 7.5f + ph) + 0.05f * sinf(t_sec * 11.0f + ph * 2.1f);
        o->scale[1] = st->flame_scale[k] * f;
        o->rot[2] = 0.10f * sinf(t_sec * 5.2f + ph);
    }
    /* floating dust motes around lamp and fire */
    for (uint32_t k = 0; k < st->mote_count; ++k) {
        ScObj *o = &objs[st->mote_first + k];
        float ph = st->mote_phase[k];
        o->pos[1] += (0.035f + 0.018f * sinf(t_sec * 0.9f + ph)) * dt;
        if (o->pos[1] > 3.15f) o->pos[1] = 0.55f;
    }
}

int main(int argc, char **argv)
{
    enum {
        M_BOX, M_BALL, M_CYL, M_TORUS, M_CHAIR, M_CUSHION, M_SHADE, M_FLAME,
        M_CANOPY, M_CONE, M_MOTE, M_COUNT
    };
    mu_shape shapes[M_COUNT];
    shapes[M_BOX]    = mu_shape_rounded_box_extents(1.0f, 1.0f, 1.0f, 0.065f, 4);
    shapes[M_BALL]   = mu_shape_sphere(18, 12, 1.0f);
    shapes[M_CYL]    = mu_shape_rounded_cylinder(0.5f, 1.0f, 0.06f, 18, 3);
    shapes[M_TORUS]  = mu_shape_torus(20, 10, 0.32f, 0.08f);
    shapes[M_CUSHION]= mu_shape_rounded_box_extents(1.05f, 0.24f, 0.95f, 0.11f, 4);
    shapes[M_SHADE]  = mu_shape_rounded_cylinder(0.45f, 0.55f, 0.08f, 22, 4);
    shapes[M_FLAME]  = mu_shape_teardrop(0.16f, 0.42f, 14, 10);
    shapes[M_CONE]   = mu_shape_cone(9, 2, 0.085f, 0.18f);
    shapes[M_MOTE]   = mu_shape_icosphere(1, 0.035f);
    shapes[M_CANOPY] = mu_shape_canopy(7, 0.55f, 51u);
    mu_shape_taubin_smooth(&shapes[M_CANOPY], 4, 0.5f, -0.52f);
    {
        /* one merged caramel armchair, facing +Z in local space */
        mu_shape chair = mu_shape_empty();
        merge_box(&chair, 1.55f, 0.58f, 1.32f, 0.18f, 0.0f, 0.48f, 0.0f);
        mu_shape back = mu_shape_rounded_box_extents(1.65f, 1.25f, 0.42f, 0.18f, 5);
        mu_shape_rotate(&back, (mu_vec3){ 1, 0, 0 }, -0.12f);
        mu_shape_translate(&back, (mu_vec3){ 0.0f, 1.18f, -0.46f });
        mu_shape_merge(&chair, &back);
        mu_shape_free(&back);
        merge_box(&chair, 0.34f, 0.82f, 1.36f, 0.15f, -0.90f, 0.78f, 0.02f);
        merge_box(&chair, 0.34f, 0.82f, 1.36f, 0.15f,  0.90f, 0.78f, 0.02f);
        shapes[M_CHAIR] = chair;
    }

    ScObj objs[260];
    uint32_t n = 0;

    /* ---------------- floor, walls & baseboards ---------------- */
    nook_add(objs, &n, M_BOX, 0.0f, -0.18f, 0.0f, 0, 0, 0, 8.60f, 0.36f, 7.20f,
             0.56f, 0.36f, 0.23f, 0.33f, 0.20f, 0.19f, MAT_SOLID, 0.16f, 1.0f);
    /* subtle plank seams */
    for (int i = 0; i < 6; ++i)
        nook_add(objs, &n, M_BOX, 0.0f, 0.008f, -2.55f + (float)i * 1.20f, 0, 0, 0,
                 8.42f, 0.016f, 0.035f, 0.42f, 0.26f, 0.17f, 0.25f, 0.15f, 0.15f, MAT_SOLID, 0.1f, 0.95f);
    /* back wall: warm cream */
    nook_add(objs, &n, M_BOX, 0.0f, 2.15f, -3.45f, 0, 0, 0, 8.60f, 4.30f, 0.32f,
             0.93f, 0.83f, 0.69f, 0.67f, 0.51f, 0.45f, MAT_SOLID, 0.10f, 0.95f);
    /* left wall: muted sage */
    nook_add(objs, &n, M_BOX, -4.35f, 2.15f, 0.0f, 0, 0, 0, 0.32f, 4.30f, 7.20f,
             0.45f, 0.55f, 0.44f, 0.28f, 0.34f, 0.34f, MAT_SOLID, 0.10f, 0.95f);
    /* baseboards */
    nook_add(objs, &n, M_BOX, 0.0f, 0.16f, -3.25f, 0, 0, 0, 8.36f, 0.32f, 0.10f,
             0.36f, 0.23f, 0.15f, 0.20f, 0.13f, 0.15f, MAT_SOLID, 0.12f, 0.95f);
    nook_add(objs, &n, M_BOX, -4.15f, 0.16f, 0.0f, 0, 0, 0, 0.10f, 0.32f, 6.98f,
             0.36f, 0.23f, 0.15f, 0.20f, 0.13f, 0.15f, MAT_SOLID, 0.12f, 0.95f);
    /* dark wood crown rail on top of back wall */
    nook_add(objs, &n, M_BOX, 0.0f, 4.25f, -3.27f, 0, 0, 0, 8.60f, 0.16f, 0.26f,
             0.34f, 0.21f, 0.14f, 0.19f, 0.12f, 0.14f, MAT_SOLID, 0.12f, 0.95f);

    /* ---------------- starry window with curtains ---------------- */
    const float wx = -0.72f, wy = 2.72f, wz = -3.24f;
    nook_add(objs, &n, M_BOX, wx, wy, wz, 0, 0, 0, 1.55f, 1.35f, 0.06f,
             0.05f, 0.09f, 0.24f, 0.03f, 0.05f, 0.15f, MAT_GLOW, 1.5f, 1.0f);
    /* moon and a few bright stars on the pane */
    nook_add(objs, &n, M_BALL, wx + 0.38f, wy + 0.32f, wz + 0.055f, 0, 0, 0,
             0.14f, 0.14f, 0.025f, 1.0f, 0.94f, 0.72f, 1.0f, 0.88f, 0.60f, MAT_GLOW, 2.2f, 1.0f);
    static const float stars[6][2] = {
        { -0.48f, 0.38f }, { -0.18f, 0.14f }, { 0.10f, 0.48f }, { 0.52f, 0.08f },
        { -0.58f, -0.08f }, { 0.18f, -0.28f },
    };
    for (int i = 0; i < 6; ++i)
        nook_add(objs, &n, M_BALL, wx + stars[i][0], wy + stars[i][1], wz + 0.055f, 0, 0, 0,
                 0.032f, 0.032f, 0.02f, 1.0f, 0.96f, 0.82f, 1.0f, 0.90f, 0.66f, MAT_GLOW, 2.4f, 1.0f);
    /* wooden frame and mullions */
    nook_add(objs, &n, M_BOX, wx - 0.82f, wy, wz + 0.07f, 0, 0, 0, 0.11f, 1.52f, 0.15f,
             0.34f, 0.21f, 0.14f, 0.19f, 0.12f, 0.15f, MAT_SOLID, 0.12f, 0.95f);
    nook_add(objs, &n, M_BOX, wx + 0.82f, wy, wz + 0.07f, 0, 0, 0, 0.11f, 1.52f, 0.15f,
             0.34f, 0.21f, 0.14f, 0.19f, 0.12f, 0.15f, MAT_SOLID, 0.12f, 0.95f);
    nook_add(objs, &n, M_BOX, wx, wy + 0.72f, wz + 0.07f, 0, 0, 0, 1.76f, 0.10f, 0.15f,
             0.34f, 0.21f, 0.14f, 0.19f, 0.12f, 0.15f, MAT_SOLID, 0.12f, 0.95f);
    nook_add(objs, &n, M_BOX, wx, wy - 0.72f, wz + 0.07f, 0, 0, 0, 1.76f, 0.10f, 0.15f,
             0.34f, 0.21f, 0.14f, 0.19f, 0.12f, 0.15f, MAT_SOLID, 0.12f, 0.95f);
    nook_add(objs, &n, M_BOX, wx, wy, wz + 0.085f, 0, 0, 0, 0.06f, 1.40f, 0.12f,
             0.34f, 0.21f, 0.14f, 0.19f, 0.12f, 0.15f, MAT_SOLID, 0.12f, 0.95f);
    nook_add(objs, &n, M_BOX, wx, wy, wz + 0.085f, 0, 0, 0, 1.55f, 0.06f, 0.12f,
             0.34f, 0.21f, 0.14f, 0.19f, 0.12f, 0.15f, MAT_SOLID, 0.12f, 0.95f);
    /* sill */
    nook_add(objs, &n, M_BOX, wx, wy - 0.80f, wz + 0.13f, 0, 0, 0, 1.90f, 0.12f, 0.28f,
             0.40f, 0.25f, 0.16f, 0.22f, 0.14f, 0.16f, MAT_SOLID, 0.12f, 0.95f);
    /* curtain rod and dusty-rose curtains */
    nook_add(objs, &n, M_CYL, wx, 3.58f, wz + 0.14f, 0, 0, MU_PI * 0.5f, 0.08f, 2.55f, 0.08f,
             0.34f, 0.21f, 0.14f, 0.19f, 0.12f, 0.15f, MAT_SOLID, 0.15f, 0.95f);
    nook_add(objs, &n, M_BOX, wx - 1.02f, 2.72f, wz + 0.15f, 0, 0, 0.03f, 0.42f, 1.92f, 0.16f,
             0.82f, 0.46f, 0.42f, 0.52f, 0.29f, 0.34f, MAT_SOLID, 0.10f, 0.93f);
    nook_add(objs, &n, M_BOX, wx + 1.02f, 2.72f, wz + 0.15f, 0, 0, -0.03f, 0.42f, 1.92f, 0.16f,
             0.82f, 0.46f, 0.42f, 0.52f, 0.29f, 0.34f, MAT_SOLID, 0.10f, 0.93f);

    /* ---------------- bookshelf on the back-left wall ---------------- */
    const float bx = -3.08f;
    nook_add(objs, &n, M_BOX, bx, 1.75f, -3.20f, 0, 0, 0, 1.86f, 3.28f, 0.12f,
             0.29f, 0.18f, 0.13f, 0.17f, 0.11f, 0.13f, MAT_SOLID, 0.14f, 0.92f);
    nook_add(objs, &n, M_BOX, bx - 0.90f, 1.75f, -3.02f, 0, 0, 0, 0.12f, 3.30f, 0.56f,
             0.40f, 0.26f, 0.17f, 0.23f, 0.15f, 0.17f, MAT_SOLID, 0.14f, 0.93f);
    nook_add(objs, &n, M_BOX, bx + 0.90f, 1.75f, -3.02f, 0, 0, 0, 0.12f, 3.30f, 0.56f,
             0.40f, 0.26f, 0.17f, 0.23f, 0.15f, 0.17f, MAT_SOLID, 0.14f, 0.93f);
    static const float shelf_y[5] = { 0.24f, 0.98f, 1.72f, 2.46f, 3.30f };
    for (int i = 0; i < 5; ++i)
        nook_add(objs, &n, M_BOX, bx, shelf_y[i], -3.02f, 0, 0, 0, 1.90f, 0.12f, 0.58f,
                 0.44f, 0.28f, 0.18f, 0.25f, 0.16f, 0.18f, MAT_SOLID, 0.14f, 0.93f);
    static const float book_cols[8][3] = {
        { 0.78f, 0.26f, 0.22f }, { 0.24f, 0.46f, 0.52f }, { 0.86f, 0.66f, 0.26f },
        { 0.90f, 0.84f, 0.70f }, { 0.28f, 0.32f, 0.48f }, { 0.38f, 0.54f, 0.36f },
        { 0.68f, 0.42f, 0.52f }, { 0.62f, 0.36f, 0.20f },
    };
    mu_pcg32 rng;
    mu_pcg32_init(&rng, 20260214u, 9u);
    for (int s = 0; s < 4; ++s) {
        float base = shelf_y[s] + 0.06f;
        float x = bx - 0.82f;
        int b = 0;
        while (x < bx + 0.80f && b < 10) {
            float w = nook_rng(&rng, 0.11f, 0.17f);
            float h = nook_rng(&rng, 0.38f, 0.61f);
            if (b == 3 || b == 7) { x += 0.12f; ++b; continue; }
            const float *c = book_cols[(s * 3 + b) % 8];
            nook_add(objs, &n, M_BOX, x + w * 0.5f, base + h * 0.5f, -2.97f, 0, 0, 0,
                     w, h, 0.34f, c[0], c[1], c[2], c[0] * 0.62f, c[1] * 0.48f, c[2] * 0.56f,
                     MAT_SOLID, 0.12f, 0.94f);
            x += w + 0.014f;
            ++b;
        }
    }
    /* a little leafy plant on top of the bookshelf */
    nook_add(objs, &n, M_CYL, bx - 0.55f, 3.36f, -2.92f, 0, 0, 0, 0.24f, 0.22f, 0.24f,
             0.62f, 0.34f, 0.22f, 0.38f, 0.22f, 0.22f, MAT_SOLID, 0.18f, 0.95f);
    nook_add(objs, &n, M_CANOPY, bx - 0.55f, 3.72f, -2.92f, 0, 0.4f, 0, 0.42f, 0.36f, 0.42f,
             0.30f, 0.54f, 0.34f, 0.18f, 0.34f, 0.28f, MAT_FOLIAGE, 0.16f, 0.95f);

    /* ---------------- fireplace ---------------- */
    const float fx = 1.45f;
    /* dark firebox */
    nook_add(objs, &n, M_BOX, fx, 0.92f, -3.21f, 0, 0, 0, 1.30f, 1.35f, 0.08f,
             0.07f, 0.06f, 0.07f, 0.04f, 0.04f, 0.05f, MAT_SOLID, 0.05f, 0.8f);
    /* stone pillars, lintel and hearth */
    nook_add(objs, &n, M_BOX, fx - 0.92f, 0.98f, -3.02f, 0, 0, 0, 0.58f, 1.86f, 0.62f,
             0.68f, 0.63f, 0.58f, 0.42f, 0.38f, 0.44f, MAT_SOLID, 0.12f, 0.92f);
    nook_add(objs, &n, M_BOX, fx + 0.92f, 0.98f, -3.02f, 0, 0, 0, 0.58f, 1.86f, 0.62f,
             0.68f, 0.63f, 0.58f, 0.42f, 0.38f, 0.44f, MAT_SOLID, 0.12f, 0.92f);
    nook_add(objs, &n, M_BOX, fx, 1.86f, -3.00f, 0, 0, 0, 2.42f, 0.52f, 0.66f,
             0.68f, 0.63f, 0.58f, 0.42f, 0.38f, 0.44f, MAT_SOLID, 0.12f, 0.92f);
    nook_add(objs, &n, M_BOX, fx, 0.06f, -2.75f, 0, 0, 0, 2.78f, 0.12f, 1.15f,
             0.62f, 0.58f, 0.56f, 0.38f, 0.35f, 0.42f, MAT_SOLID, 0.12f, 0.94f);
    /* wooden mantel shelf */
    nook_add(objs, &n, M_BOX, fx, 2.18f, -2.97f, 0, 0, 0, 2.98f, 0.16f, 0.86f,
             0.38f, 0.24f, 0.16f, 0.21f, 0.13f, 0.16f, MAT_SOLID, 0.14f, 0.92f);
    /* logs */
    nook_add(objs, &n, M_CYL, fx, 0.25f, -2.84f, 0, 0, MU_PI * 0.5f, 0.21f, 0.92f, 0.21f,
             0.28f, 0.17f, 0.12f, 0.16f, 0.10f, 0.12f, MAT_SOLID, 0.10f, 0.88f);
    nook_add(objs, &n, M_CYL, fx, 0.27f, -2.86f, MU_PI * 0.5f, 0.5f, 0, 0.19f, 0.68f, 0.19f,
             0.25f, 0.15f, 0.11f, 0.14f, 0.09f, 0.11f, MAT_SOLID, 0.10f, 0.88f);
    /* fire: layered warm teardrops */
    NookTick tick = {0};
    tick.flame_first = n;
    tick.flame_count = 6;
    static const float flames[6][5] = {
        { fx - 0.30f, 0.14f, -2.82f, 1.25f, 1.10f },
        { fx + 0.28f, 0.14f, -2.84f, 1.20f, 1.05f },
        { fx - 0.10f, 0.14f, -2.80f, 1.15f, 1.55f },
        { fx + 0.12f, 0.14f, -2.82f, 1.10f, 1.45f },
        { fx,        0.14f, -2.76f, 0.95f, 1.90f },
        { fx + 0.02f, 0.14f, -2.74f, 0.65f, 1.30f },
    };
    for (int i = 0; i < 6; ++i) {
        float scx = flames[i][3], scy = flames[i][4];
        float r = 1.0f, g = i < 2 ? 0.36f : (i < 4 ? 0.62f : 0.88f);
        float b = i < 2 ? 0.08f : (i < 4 ? 0.16f : 0.46f);
        nook_add(objs, &n, M_FLAME, flames[i][0], flames[i][1], flames[i][2], 0, (float)i * 0.8f, 0,
                 scx, scy, scx, r, g, b, 1.0f, g * 0.80f, b * 0.70f, MAT_GLOW, 2.4f + 0.15f * (float)i, 1.0f);
        objs[n - 1].bob_amp = 0.035f;
        objs[n - 1].bob_phase = (float)i * 1.1f;
        tick.flame_phase[i] = (float)i * 1.2f;
        tick.flame_scale[i] = scy;
    }
    /* ember glints */
    static const float embers[4][2] = { { fx - 0.22f, -2.76f }, { fx + 0.18f, -2.74f }, { fx - 0.04f, -2.72f }, { fx + 0.32f, -2.78f } };
    for (int i = 0; i < 4; ++i)
        nook_add(objs, &n, M_MOTE, embers[i][0], 0.20f, embers[i][1], 0, 0, 0, 0.80f, 0.80f, 0.80f,
                 1.0f, 0.52f, 0.16f, 1.0f, 0.36f, 0.12f, MAT_GLOW, 2.4f, 1.0f);

    /* mantel candles */
    static const float candles[2][2] = { { 0.36f, -2.86f }, { 0.62f, -2.90f } };
    for (int i = 0; i < 2; ++i) {
        float ch = i ? 0.20f : 0.27f;
        nook_add(objs, &n, M_CYL, candles[i][0], 2.26f, candles[i][1], 0, 0, 0, 0.10f, ch, 0.10f,
                 0.94f, 0.88f, 0.72f, 0.62f, 0.52f, 0.42f, MAT_SOLID, 0.18f, 0.95f);
        nook_add(objs, &n, M_FLAME, candles[i][0], 2.26f + ch, candles[i][1], 0, 0, 0,
                 0.30f, 0.34f, 0.30f, 1.0f, 0.86f, 0.44f, 1.0f, 0.68f, 0.26f, MAT_GLOW, 2.5f, 1.0f);
        objs[n - 1].bob_amp = 0.012f; objs[n - 1].bob_phase = (float)i * 1.7f;
    }
    /* framed little picture above the mantel */
    nook_add(objs, &n, M_BOX, fx, 2.96f, -3.22f, 0, 0, 0, 0.80f, 0.64f, 0.10f,
             0.34f, 0.21f, 0.14f, 0.19f, 0.12f, 0.15f, MAT_SOLID, 0.14f, 0.95f);
    nook_add(objs, &n, M_BOX, fx, 2.96f, -3.15f, 0, 0, 0, 0.64f, 0.48f, 0.04f,
             0.86f, 0.58f, 0.34f, 0.56f, 0.34f, 0.28f, MAT_SOLID, 0.10f, 0.95f);
    nook_add(objs, &n, M_BALL, fx + 0.12f, 3.06f, -3.12f, 0, 0, 0, 0.075f, 0.075f, 0.02f,
             1.0f, 0.86f, 0.48f, 1.0f, 0.68f, 0.30f, MAT_GLOW, 2.0f, 1.0f);

    /* mantel fairy lights */
    for (int i = 0; i < 9; ++i) {
        float t = ((float)i + 0.5f) / 9.0f;
        float lx = fx - 1.42f + t * 2.84f;
        float ly = 2.24f - 0.11f * sinf(t * MU_PI);
        float sc = (i & 1) ? 0.85f : 1.05f;
        nook_add(objs, &n, M_MOTE, lx, ly, -2.52f, 0, 0, 0, sc * 1.8f, sc * 1.8f, sc * 1.8f,
                 1.0f, 0.82f, 0.44f, 1.0f, 0.64f, 0.24f, MAT_GLOW, 2.8f, 1.0f);
    }

    /* ---------------- rug ---------------- */
    nook_add(objs, &n, M_BOX, 0.25f, 0.045f, 1.15f, 0, 0, 0, 5.10f, 0.07f, 3.50f,
             0.66f, 0.25f, 0.22f, 0.42f, 0.16f, 0.20f, MAT_SOLID, 0.08f, 0.96f);
    nook_add(objs, &n, M_BOX, 0.25f, 0.085f, 1.15f, 0, 0, 0, 3.55f, 0.035f, 2.15f,
             0.86f, 0.72f, 0.50f, 0.56f, 0.44f, 0.36f, MAT_SOLID, 0.08f, 0.96f);

    /* ---------------- armchair & throw ---------------- */
    const float chx = -1.55f, chz = 0.55f, chyaw = 0.32f;
    nook_add(objs, &n, M_BOX, chx, 0.055f, chz, 0, chyaw, 0, 1.38f, 0.11f, 1.16f,
             0.28f, 0.17f, 0.12f, 0.16f, 0.10f, 0.12f, MAT_SOLID, 0.14f, 0.9f);
    nook_add(objs, &n, M_CHAIR, chx, 0.0f, chz, 0, chyaw, 0, 1.0f, 1.0f, 1.0f,
             0.78f, 0.40f, 0.24f, 0.48f, 0.22f, 0.22f, MAT_SOLID, 0.18f, 0.95f);
    /* lighter seat cushion */
    nook_add(objs, &n, M_CUSHION, chx + 0.038f, 0.86f, chz + 0.114f, 0, chyaw, 0, 1.0f, 1.0f, 1.0f,
             0.86f, 0.58f, 0.32f, 0.56f, 0.36f, 0.26f, MAT_SOLID, 0.16f, 0.96f);
    /* cream throw over the left arm */
    nook_add(objs, &n, M_BOX, chx - 0.847f, 1.22f, chz + 0.302f, 0, chyaw, 0, 0.40f, 0.10f, 1.02f,
             0.92f, 0.86f, 0.74f, 0.60f, 0.52f, 0.46f, MAT_SOLID, 0.10f, 0.95f);
    nook_add(objs, &n, M_BOX, chx - 1.006f, 0.94f, chz + 0.460f, 0, chyaw, 0.04f, 0.12f, 0.50f, 0.74f,
             0.88f, 0.82f, 0.70f, 0.56f, 0.48f, 0.44f, MAT_SOLID, 0.10f, 0.95f);
    /* dusty-teal scatter pillow */
    nook_add(objs, &n, M_BOX, chx - 0.335f, 1.10f, chz - 0.121f, 0, chyaw, 0.20f, 0.48f, 0.44f, 0.18f,
             0.32f, 0.58f, 0.56f, 0.20f, 0.34f, 0.38f, MAT_SOLID, 0.14f, 0.95f);

    /* slippers by the chair */
    nook_add(objs, &n, M_BALL, chx + 0.15f, 0.075f, chz + 1.15f, 0, 0.2f, 0, 0.36f, 0.09f, 0.20f,
             0.88f, 0.68f, 0.56f, 0.54f, 0.38f, 0.36f, MAT_SOLID, 0.12f, 0.95f);
    nook_add(objs, &n, M_BALL, chx + 0.62f, 0.075f, chz + 1.20f, 0, -0.15f, 0, 0.36f, 0.09f, 0.20f,
             0.88f, 0.68f, 0.56f, 0.54f, 0.38f, 0.36f, MAT_SOLID, 0.12f, 0.95f);

    /* ---------------- floor lamp ---------------- */
    const float lx = -3.15f, lz = 1.45f;
    nook_add(objs, &n, M_CYL, lx, 0.0f, lz, 0, 0, 0, 0.46f, 0.08f, 0.46f,
             0.32f, 0.22f, 0.16f, 0.18f, 0.12f, 0.14f, MAT_SOLID, 0.25f, 0.95f);
    nook_add(objs, &n, M_CYL, lx, 0.08f, lz, 0, 0, 0, 0.085f, 2.30f, 0.085f,
             0.44f, 0.30f, 0.18f, 0.24f, 0.16f, 0.14f, MAT_SOLID, 0.35f, 0.95f);
    nook_add(objs, &n, M_SHADE, lx, 2.18f, lz, 0, 0, 0, 1.0f, 1.0f, 1.0f,
             1.0f, 0.84f, 0.54f, 1.0f, 0.68f, 0.30f, MAT_GLOW, 1.95f, 1.0f);
    nook_add(objs, &n, M_BALL, lx, 2.82f, lz, 0, 0, 0, 0.085f, 0.09f, 0.085f,
             0.36f, 0.24f, 0.16f, 0.20f, 0.13f, 0.13f, MAT_SOLID, 0.25f, 0.95f);

    /* ---------------- coffee table & mug ---------------- */
    const float tx = 0.75f, tz = 1.85f;
    nook_add(objs, &n, M_BOX, tx, 0.68f, tz, 0, 0, 0, 1.65f, 0.12f, 0.95f,
             0.52f, 0.34f, 0.22f, 0.30f, 0.19f, 0.18f, MAT_SOLID, 0.18f, 0.95f);
    static const float legs[4][2] = { { -0.66f, -0.33f }, { 0.66f, -0.33f }, { -0.66f, 0.33f }, { 0.66f, 0.33f } };
    for (int i = 0; i < 4; ++i)
        nook_add(objs, &n, M_CYL, tx + legs[i][0], 0.02f, tz + legs[i][1], 0, 0, 0, 0.11f, 0.60f, 0.11f,
                 0.34f, 0.22f, 0.16f, 0.19f, 0.12f, 0.14f, MAT_SOLID, 0.14f, 0.93f);
    /* mug + handle */
    nook_add(objs, &n, M_CYL, tx - 0.32f, 0.74f, tz - 0.12f, 0, 0, 0, 0.25f, 0.21f, 0.25f,
             0.34f, 0.62f, 0.58f, 0.20f, 0.36f, 0.38f, MAT_SOLID, 0.42f, 0.95f);
    nook_add(objs, &n, M_TORUS, tx - 0.14f, 0.845f, tz - 0.12f, MU_PI * 0.5f, 0, 0, 0.18f, 0.18f, 0.18f,
             0.34f, 0.62f, 0.58f, 0.20f, 0.36f, 0.38f, MAT_SOLID, 0.42f, 0.95f);
    /* rising steam */
    for (int i = 0; i < 4; ++i)
        nook_add(objs, &n, M_BALL, tx - 0.32f + 0.05f * sinf((float)i * 1.7f), 1.03f + 0.13f * (float)i,
                 tz - 0.12f, 0, 0, 0, 0.065f + 0.018f * (float)i, 0.055f + 0.016f * (float)i,
                 0.06f + 0.018f * (float)i, 0.94f, 0.92f, 0.88f, 0.60f, 0.56f, 0.56f,
                 MAT_SOLID, 0.0f, 1.0f);
    /* small book stack and a cookie plate */
    nook_add(objs, &n, M_BOX, tx + 0.30f, 0.79f, tz + 0.05f, 0, 0.20f, 0, 0.52f, 0.09f, 0.38f,
             0.72f, 0.30f, 0.24f, 0.44f, 0.19f, 0.20f, MAT_SOLID, 0.12f, 0.95f);
    nook_add(objs, &n, M_BOX, tx + 0.33f, 0.87f, tz + 0.02f, 0, -0.10f, 0, 0.47f, 0.07f, 0.33f,
             0.86f, 0.78f, 0.62f, 0.56f, 0.48f, 0.42f, MAT_SOLID, 0.12f, 0.95f);
    nook_add(objs, &n, M_CYL, tx + 0.36f, 0.74f, tz + 0.24f, 0, 0, 0, 0.28f, 0.035f, 0.28f,
             0.88f, 0.84f, 0.74f, 0.56f, 0.50f, 0.44f, MAT_SOLID, 0.30f, 0.95f);
    /* little table candle */
    nook_add(objs, &n, M_CYL, tx - 0.62f, 0.74f, tz + 0.20f, 0, 0, 0, 0.09f, 0.16f, 0.09f,
             0.94f, 0.86f, 0.70f, 0.62f, 0.52f, 0.42f, MAT_SOLID, 0.18f, 0.95f);
    nook_add(objs, &n, M_FLAME, tx - 0.62f, 0.90f, tz + 0.20f, 0, 0, 0, 0.26f, 0.30f, 0.26f,
             1.0f, 0.86f, 0.44f, 1.0f, 0.66f, 0.26f, MAT_GLOW, 2.5f, 1.0f);
    objs[n - 1].bob_amp = 0.012f; objs[n - 1].bob_phase = 2.2f;

    /* ---------------- sleeping cat on the rug ---------------- */
    const float catx = 1.72f, catz = 0.42f;
    nook_add(objs, &n, M_BALL, catx, 0.35f, catz, 0, 0.08f, 0, 0.46f, 0.24f, 0.31f,
             0.94f, 0.74f, 0.50f, 0.62f, 0.42f, 0.34f, MAT_SOLID, 0.14f, 0.95f);
    nook_add(objs, &n, M_BALL, catx - 0.40f, 0.43f, catz + 0.08f, 0, 0, 0, 0.21f, 0.20f, 0.21f,
             0.96f, 0.78f, 0.54f, 0.64f, 0.44f, 0.36f, MAT_SOLID, 0.14f, 0.95f);
    /* ears */
    nook_add(objs, &n, M_CONE, catx - 0.48f, 0.59f, catz + 0.02f, 0, 0, 0, 1.0f, 1.0f, 1.0f,
             0.92f, 0.68f, 0.44f, 0.60f, 0.40f, 0.32f, MAT_SOLID, 0.12f, 0.95f);
    nook_add(objs, &n, M_CONE, catx - 0.33f, 0.60f, catz + 0.02f, 0, 0, 0, 1.0f, 1.0f, 1.0f,
             0.92f, 0.68f, 0.44f, 0.60f, 0.40f, 0.32f, MAT_SOLID, 0.12f, 0.95f);
    /* closed eyes and nose */
    nook_add(objs, &n, M_BOX, catx - 0.46f, 0.46f, catz + 0.275f, 0, 0, 0, 0.055f, 0.014f, 0.02f,
             0.16f, 0.11f, 0.10f, 0.08f, 0.06f, 0.06f, MAT_SOLID, 0.2f, 0.92f);
    nook_add(objs, &n, M_BOX, catx - 0.35f, 0.46f, catz + 0.285f, 0, 0, 0, 0.055f, 0.014f, 0.02f,
             0.16f, 0.11f, 0.10f, 0.08f, 0.06f, 0.06f, MAT_SOLID, 0.2f, 0.92f);
    nook_add(objs, &n, M_BALL, catx - 0.405f, 0.41f, catz + 0.29f, 0, 0, 0, 0.035f, 0.025f, 0.025f,
             0.82f, 0.46f, 0.46f, 0.50f, 0.26f, 0.30f, MAT_SOLID, 0.15f, 0.95f);
    /* tail curled along the rug */
    nook_add(objs, &n, M_BALL, catx + 0.34f, 0.30f, catz + 0.10f, 0, 0.55f, 0, 0.36f, 0.085f, 0.11f,
             0.96f, 0.78f, 0.54f, 0.64f, 0.44f, 0.36f, MAT_SOLID, 0.14f, 0.95f);
    /* darker tabby patches */
    nook_add(objs, &n, M_BALL, catx + 0.02f, 0.56f, catz, 0, 0, 0.1f, 0.16f, 0.045f, 0.19f,
             0.82f, 0.56f, 0.34f, 0.52f, 0.32f, 0.26f, MAT_SOLID, 0.12f, 0.95f);
    nook_add(objs, &n, M_BALL, catx + 0.19f, 0.55f, catz + 0.02f, 0, 0, 0.1f, 0.13f, 0.04f, 0.17f,
             0.82f, 0.56f, 0.34f, 0.52f, 0.32f, 0.26f, MAT_SOLID, 0.12f, 0.95f);

    /* ---------------- potted plant on the right ---------------- */
    const float px = 3.55f, pz = -1.75f;
    nook_add(objs, &n, M_CYL, px, 0.0f, pz, 0, 0, 0, 0.64f, 0.56f, 0.64f,
             0.66f, 0.35f, 0.23f, 0.40f, 0.22f, 0.22f, MAT_SOLID, 0.18f, 0.95f);
    nook_add(objs, &n, M_CYL, px, 0.50f, pz, 0, 0, 0, 0.56f, 0.08f, 0.56f,
             0.26f, 0.20f, 0.14f, 0.15f, 0.12f, 0.12f, MAT_SOLID, 0.10f, 0.9f);
    nook_add(objs, &n, M_CANOPY, px, 1.28f, pz, 0, 0.5f, 0, 1.25f, 1.35f, 1.25f,
             0.30f, 0.56f, 0.36f, 0.18f, 0.34f, 0.28f, MAT_FOLIAGE, 0.16f, 0.95f);
    nook_add(objs, &n, M_CANOPY, px + 0.38f, 1.10f, pz + 0.26f, 0.2f, 1.2f, 0, 0.78f, 0.82f, 0.78f,
             0.34f, 0.60f, 0.38f, 0.20f, 0.36f, 0.30f, MAT_FOLIAGE, 0.16f, 0.95f);

    /* ---------------- firewood stack beside the hearth ---------------- */
    for (int i = 0; i < 3; ++i)
        nook_add(objs, &n, M_CYL, 0.0f, 0.12f + (float)i * 0.11f, -2.85f + (float)(i & 1) * 0.08f,
                 MU_PI * 0.5f, 0, 0, 0.16f, 0.70f, 0.16f,
                 0.36f, 0.24f, 0.16f, 0.21f, 0.14f, 0.14f, MAT_SOLID, 0.1f, 0.9f);

    /* ---------------- floating dust motes ---------------- */
    mu_pcg32 mrng;
    mu_pcg32_init(&mrng, 777u, 5u);
    tick.mote_first = n;
    tick.mote_count = 12;
    for (uint32_t k = 0; k < tick.mote_count; ++k) {
        tick.mote_phase[k] = nook_rng(&mrng, 0.0f, 6.28318f);
        float mx = nook_rng(&mrng, -3.2f, 2.9f);
        float my = nook_rng(&mrng, 0.6f, 2.9f);
        float mz = nook_rng(&mrng, -2.7f, 2.4f);
        float sc = nook_rng(&mrng, 0.75f, 1.35f);
        nook_add(objs, &n, M_MOTE, mx, my, mz, 0, 0, 0, sc, sc, sc,
                 1.0f, 0.86f, 0.58f, 1.0f, 0.68f, 0.34f, MAT_GLOW, 1.8f, 1.0f);
        objs[n - 1].bob_amp = 0.04f; objs[n - 1].bob_phase = tick.mote_phase[k];
    }

    ShowcaseConfig cfg = {
        .title = "mugfx: Hygge Reading Nook", .style_id = STYLE_SOFT3D,
        .orbit_deg = 20.0f, .elev_deg = 14.0f, .distance = 10.8f, .target_y = 1.88f, .shadow_reach = 10.5f,
        .sun_dir = { 0.50f, 0.62f, 0.60f }, .sun_color = { 0.96f, 0.78f, 0.58f },
        .sky_color = { 0.52f, 0.46f, 0.48f },
        .zenith = { 0.04f, 0.05f, 0.14f }, .mid_sky = { 0.16f, 0.13f, 0.28f }, .horizon = { 0.26f, 0.17f, 0.26f },
        .fog_color = { 0.26f, 0.17f, 0.26f }, .fog_density = 0.004f,
        .ink_color = { 0, 0, 0, 0.0f }, .edge_thresh = { 1, 0.1f, 0.4f, 0.2f },
        .grade = { 0.98f, 0.60f, 1.08f, 0.42f }, .paper_strength = 0.0f, .bloom_threshold = 0.80f,
        .dof = { 10.8f, 4.5f, 14.0f, 5.5f },
        .tick = nook_tick, .tick_user = &tick,
    };
    int r = showcase_run(argc, argv, &cfg, shapes, M_COUNT, objs, n);
    for (int i = 0; i < M_COUNT; ++i) mu_shape_free(&shapes[i]);
    return r;
}
