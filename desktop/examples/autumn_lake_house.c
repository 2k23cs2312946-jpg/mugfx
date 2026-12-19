/* autumn_lake_house.c — Golden Hour Tea House on an Autumn Lake.
 *
 * A painterly lakeside diorama: a small cream tea house with terracotta roof
 * and glowing windows, a wooden dock, a rowboat, amber/red autumn trees, warm
 * string lights, floating lanterns, lily pads and drifting leaves.
 */
#include "showcase_app.h"

typedef struct AutumnTick {
    uint32_t smoke_first, smoke_count;
    uint32_t leaf_first, leaf_count;
    float    leaf_phase[64];
    float    leaf_speed[64];
} AutumnTick;

static float autumn_rng(mu_pcg32 *r, float lo, float hi)
{
    return lo + ((float)mu_pcg32_next_u32(r) * (1.0f / 4294967296.0f)) * (hi - lo);
}

static void autumn_add(ScObj *objs, uint32_t *n, uint32_t mesh,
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

static void autumn_tick(float dt, float t_sec, ScObj *objs, uint32_t obj_count, void *user)
{
    AutumnTick *st = (AutumnTick *)user;
    (void)obj_count;

    /* chimney tea steam */
    for (uint32_t k = 0; k < st->smoke_count; ++k) {
        ScObj *o = &objs[st->smoke_first + k];
        o->pos[0] += (0.12f + 0.025f * (float)k) * dt;
        o->pos[1] += (0.085f + 0.012f * (float)k) * dt;
        o->pos[2] -= 0.02f * dt;
        float prog = (o->pos[1] - 4.20f) / 1.45f;
        if (prog >= 1.0f) {
            o->pos[0] = 0.25f;
            o->pos[1] = 4.20f + 0.03f * (float)k;
            o->pos[2] = -1.55f;
            prog = 0.0f;
        }
        float base = 0.19f + 0.055f * (float)k;
        float s = base * (0.55f + 1.35f * prog);
        o->scale[0] = o->scale[1] = o->scale[2] = s;
        o->rot[1] += 0.3f * dt;
    }

    /* tumbling autumn leaves in a gentle warm breeze */
    for (uint32_t k = 0; k < st->leaf_count; ++k) {
        ScObj *o = &objs[st->leaf_first + k];
        float ph = st->leaf_phase[k];
        o->pos[0] += (0.44f + 0.26f * sinf(t_sec * 1.15f + ph)) * dt;
        o->pos[2] += (0.22f + 0.20f * cosf(t_sec * 0.95f + ph * 1.4f)) * dt;
        o->pos[1] -= st->leaf_speed[k] * dt;
        o->rot[0] += 1.25f * dt;
        o->rot[1] += 0.75f * dt;
        o->rot[2] += 0.95f * dt;
        if (o->pos[1] < 0.05f) o->pos[1] += 6.6f;
        if (o->pos[0] > 10.5f) o->pos[0] -= 21.0f;
        if (o->pos[2] > 9.5f)  o->pos[2] -= 19.0f;
    }
}

int main(int argc, char **argv)
{
    enum {
        M_BOX, M_GABLE, M_ISLAND, M_HILL, M_WATER, M_ROCK, M_TREE, M_CANOPY,
        M_BUSH, M_POST, M_SPHERE, M_LANTERN, M_BULB, M_LEAF, M_LOTUS, M_FLOWER,
        M_SMOKE, M_COUNT
    };
    mu_shape shapes[M_COUNT];
    shapes[M_BOX]     = mu_shape_rounded_box_extents(1.0f, 1.0f, 1.0f, 0.065f, 4);
    shapes[M_ISLAND]  = mu_shape_rounded_cylinder(5.8f, 1.0f, 0.42f, 48, 5);
    shapes[M_HILL]    = mu_shape_hemisphere(22, 10, 1.0f);
    shapes[M_WATER]   = mu_shape_plane(72, 72, 76.0f, 76.0f);
    shapes[M_ROCK]    = mu_shape_rock(2, 1.0f, 0.24f, 21u);
    mu_shape_taubin_smooth(&shapes[M_ROCK], 4, 0.5f, -0.53f);
    {
        static const mu_lsystem_config TREE_CFG = {
            .axiom = "FFA", .iterations = 3, .slices = 8, .radius = 0.24f,
            .length = 0.60f, .angle = 30.0f, .radius_shrink = 0.68f, .seed = 19u
        };
        static const char *const TREE_RULES[] = { "A=[&+FA][&-FA][/FA]" };
        shapes[M_TREE] = mu_shape_lsystem(&TREE_CFG, TREE_RULES, 1);
    }
    shapes[M_CANOPY]  = mu_shape_canopy(8, 1.12f, 42u);
    mu_shape_taubin_smooth(&shapes[M_CANOPY], 4, 0.5f, -0.52f);
    shapes[M_BUSH]    = mu_shape_canopy(5, 0.55f, 77u);
    mu_shape_taubin_smooth(&shapes[M_BUSH], 3, 0.5f, -0.52f);
    shapes[M_POST]    = mu_shape_rounded_cylinder(0.085f, 1.0f, 0.03f, 10, 2);
    shapes[M_SPHERE]  = mu_shape_sphere(16, 12, 1.0f);
    shapes[M_LANTERN] = mu_shape_sphere(14, 10, 0.20f);
    shapes[M_BULB]    = mu_shape_icosphere(1, 0.085f);
    shapes[M_LEAF]    = mu_shape_rounded_box_extents(0.17f, 0.03f, 0.095f, 0.014f, 2);
    shapes[M_LOTUS]   = mu_shape_disk(0.52f, 18, 3);
    shapes[M_FLOWER]  = mu_shape_teardrop(0.17f, 0.30f, 12, 8);
    shapes[M_SMOKE]   = mu_shape_icosphere(1, 0.55f);
    {
        mu_vec2 tri[3] = { { -1.8f, 0.0f }, { 1.8f, 0.0f }, { 0.0f, 0.90f } };
        shapes[M_GABLE] = mu_shape_extrude(tri, 3, 2.60f, 0.0f);
        mu_shape_rotate(&shapes[M_GABLE], (mu_vec3){ 1, 0, 0 }, -MU_PI * 0.5f);
    }

    ScObj objs[280];
    uint32_t n = 0;

    /* ---------------- lake & autumn island ---------------- */
    autumn_add(objs, &n, M_WATER, 0.0f, -0.18f, 0.0f, 0, 0, 0, 1, 1, 1,
               0.24f, 0.60f, 0.58f, 0.05f, 0.25f, 0.38f, MAT_SOFT_WATER, 0.85f, 1.0f);
    autumn_add(objs, &n, M_ISLAND, 0.0f, -1.0f, 0.0f, 0, 0, 0, 1.20f, 1.0f, 0.98f,
               0.54f, 0.60f, 0.26f, 0.42f, 0.33f, 0.25f, MAT_GRASS_TERRAIN, 0.15f, 1.0f);
    /* mossy rolling hills behind the house */
    autumn_add(objs, &n, M_HILL, -2.7f, -0.03f, -3.0f, 0, 0.3f, 0, 2.3f, 0.62f, 1.4f,
               0.50f, 0.58f, 0.25f, 0.38f, 0.31f, 0.24f, MAT_GRASS_TERRAIN, 0.15f, 0.95f);
    autumn_add(objs, &n, M_HILL,  2.4f, -0.03f, -3.3f, 0,-0.4f, 0, 2.0f, 0.50f, 1.2f,
               0.54f, 0.58f, 0.27f, 0.40f, 0.32f, 0.25f, MAT_GRASS_TERRAIN, 0.15f, 0.95f);
    autumn_add(objs, &n, M_HILL, -4.4f, -0.05f,  1.1f, 0, 0.8f, 0, 1.3f, 0.40f, 1.1f,
               0.50f, 0.56f, 0.25f, 0.38f, 0.30f, 0.24f, MAT_GRASS_TERRAIN, 0.15f, 0.95f);

    /* ---------------- the tea house ---------------- */
    const float hx = -0.9f, hz = -1.0f;
    autumn_add(objs, &n, M_BOX, hx, 1.18f, hz, 0, 0, 0, 3.6f, 2.25f, 2.8f,
               0.94f, 0.86f, 0.72f, 0.66f, 0.48f, 0.44f, MAT_SOLID, 0.14f, 1.0f);
    autumn_add(objs, &n, M_GABLE, hx, 2.30f, hz, 0, 0, 0, 1.0f, 1.0f, 1.0f,
               0.90f, 0.82f, 0.68f, 0.64f, 0.46f, 0.42f, MAT_SOLID, 0.12f, 1.0f);
    /* terracotta roof slabs, soft rounded ridge beam */
    autumn_add(objs, &n, M_BOX, hx - 1.15f, 2.63f, hz, 0, 0,  0.464f, 2.80f, 0.20f, 3.45f,
               0.66f, 0.27f, 0.20f, 0.44f, 0.17f, 0.22f, MAT_SOLID, 0.18f, 0.90f);
    autumn_add(objs, &n, M_BOX, hx + 1.15f, 2.63f, hz, 0, 0, -0.464f, 2.80f, 0.20f, 3.45f,
               0.66f, 0.27f, 0.20f, 0.44f, 0.17f, 0.22f, MAT_SOLID, 0.18f, 0.90f);
    autumn_add(objs, &n, M_BOX, hx, 3.22f, hz, 0, 0, 0, 0.24f, 0.16f, 3.50f,
               0.56f, 0.22f, 0.17f, 0.36f, 0.14f, 0.20f, MAT_SOLID, 0.16f, 0.95f);

    /* chimney and tea steam */
    autumn_add(objs, &n, M_BOX, hx + 1.05f, 3.22f, hz - 0.55f, 0, 0, 0, 0.55f, 1.65f, 0.55f,
               0.72f, 0.64f, 0.58f, 0.44f, 0.36f, 0.40f, MAT_SOLID, 0.12f, 0.9f);
    autumn_add(objs, &n, M_BOX, hx + 1.05f, 4.10f, hz - 0.55f, 0, 0, 0, 0.72f, 0.14f, 0.72f,
               0.52f, 0.24f, 0.20f, 0.32f, 0.14f, 0.18f, MAT_SOLID, 0.14f, 0.92f);

    /* dark timber corner beams + front trim */
    static const float beams[4][2] = { { -1.76f, -1.36f }, { -1.76f, 0.36f }, { 0.76f, -1.36f }, { 0.76f, 0.36f } };
    for (int i = 0; i < 4; ++i)
        autumn_add(objs, &n, M_BOX, hx + beams[i][0], 1.20f, hz + beams[i][1], 0, 0, 0,
                   0.14f, 2.30f, 0.14f, 0.36f, 0.22f, 0.15f, 0.22f, 0.13f, 0.17f, MAT_SOLID, 0.12f, 0.95f);
    autumn_add(objs, &n, M_BOX, hx, 2.28f, hz + 1.37f, 0, 0, 0, 3.68f, 0.12f, 0.14f,
               0.34f, 0.20f, 0.14f, 0.20f, 0.12f, 0.16f, MAT_SOLID, 0.12f, 0.95f);

    /* front door with a glowing little pane, brass handle */
    const float door_x = hx - 0.22f;
    autumn_add(objs, &n, M_BOX, door_x, 0.86f, hz + 1.46f, 0, 0, 0, 0.78f, 1.32f, 0.12f,
               0.34f, 0.20f, 0.14f, 0.20f, 0.12f, 0.16f, MAT_SOLID, 0.16f, 0.92f);
    autumn_add(objs, &n, M_BOX, door_x, 1.18f, hz + 1.51f, 0, 0, 0, 0.42f, 0.44f, 0.07f,
               1.00f, 0.82f, 0.46f, 1.00f, 0.64f, 0.26f, MAT_GLOW, 2.2f, 1.0f);
    autumn_add(objs, &n, M_SPHERE, door_x + 0.26f, 0.86f, hz + 1.55f, 0, 0, 0, 0.05f, 0.05f, 0.05f,
               1.00f, 0.80f, 0.38f, 1.00f, 0.68f, 0.28f, MAT_GLOW, 1.8f, 1.0f);

    /* glowing front windows + frames */
    static const float wins[2][2] = { { -1.48f, 1.58f }, { 0.64f, 1.58f } };
    for (int w = 0; w < 2; ++w) {
        float wx = hx + wins[w][0], wy = wins[w][1], wz = hz + 1.45f;
        autumn_add(objs, &n, M_BOX, wx, wy, wz, 0, 0, 0, 0.66f, 0.72f, 0.10f,
                   1.00f, 0.81f, 0.44f, 1.00f, 0.62f, 0.24f, MAT_GLOW, 2.6f, 1.0f);
        autumn_add(objs, &n, M_BOX, wx - 0.35f, wy, wz + 0.04f, 0, 0, 0, 0.075f, 0.86f, 0.10f,
                   0.32f, 0.19f, 0.13f, 0.19f, 0.11f, 0.15f, MAT_SOLID, 0.12f, 0.95f);
        autumn_add(objs, &n, M_BOX, wx + 0.35f, wy, wz + 0.04f, 0, 0, 0, 0.075f, 0.86f, 0.10f,
                   0.32f, 0.19f, 0.13f, 0.19f, 0.11f, 0.15f, MAT_SOLID, 0.12f, 0.95f);
        autumn_add(objs, &n, M_BOX, wx, wy + 0.39f, wz + 0.04f, 0, 0, 0, 0.78f, 0.075f, 0.10f,
                   0.32f, 0.19f, 0.13f, 0.19f, 0.11f, 0.15f, MAT_SOLID, 0.12f, 0.95f);
        autumn_add(objs, &n, M_BOX, wx, wy - 0.39f, wz + 0.04f, 0, 0, 0, 0.78f, 0.075f, 0.10f,
                   0.32f, 0.19f, 0.13f, 0.19f, 0.11f, 0.15f, MAT_SOLID, 0.12f, 0.95f);
        autumn_add(objs, &n, M_BOX, wx, wy, wz + 0.055f, 0, 0, 0, 0.055f, 0.74f, 0.08f,
                   0.32f, 0.19f, 0.13f, 0.19f, 0.11f, 0.15f, MAT_SOLID, 0.12f, 0.95f);
    }
    /* side window on the +X wall */
    autumn_add(objs, &n, M_BOX, hx + 1.84f, 1.52f, hz, 0, 0, 0, 0.10f, 0.66f, 0.76f,
               1.00f, 0.81f, 0.44f, 1.00f, 0.62f, 0.24f, MAT_GLOW, 2.3f, 1.0f);
    autumn_add(objs, &n, M_BOX, hx + 1.88f, 1.52f, hz, 0, 0, 0, 0.07f, 0.78f, 0.09f,
               0.32f, 0.19f, 0.13f, 0.19f, 0.11f, 0.15f, MAT_SOLID, 0.12f, 0.95f);

    /* porch deck, step, awning and posts */
    autumn_add(objs, &n, M_BOX, hx, 0.24f, hz + 2.12f, 0, 0, 0, 4.0f, 0.16f, 1.50f,
               0.50f, 0.32f, 0.21f, 0.30f, 0.18f, 0.22f, MAT_SOLID, 0.12f, 0.90f);
    autumn_add(objs, &n, M_BOX, hx, 0.10f, hz + 2.95f, 0, 0, 0, 1.5f, 0.13f, 0.46f,
               0.54f, 0.36f, 0.24f, 0.32f, 0.20f, 0.24f, MAT_SOLID, 0.12f, 0.92f);
    autumn_add(objs, &n, M_BOX, hx, 1.83f, hz + 2.10f, 0, 0, 0, 4.25f, 0.14f, 1.25f,
               0.58f, 0.24f, 0.18f, 0.38f, 0.15f, 0.20f, MAT_SOLID, 0.16f, 0.86f);
    autumn_add(objs, &n, M_POST, hx - 1.88f, 0.30f, hz + 2.60f, 0, 0, 0, 1.0f, 1.45f, 1.0f,
               0.40f, 0.25f, 0.17f, 0.23f, 0.14f, 0.18f, MAT_SOLID, 0.12f, 0.90f);
    autumn_add(objs, &n, M_POST, hx + 1.88f, 0.30f, hz + 2.60f, 0, 0, 0, 1.0f, 1.45f, 1.0f,
               0.40f, 0.25f, 0.17f, 0.23f, 0.14f, 0.18f, MAT_SOLID, 0.12f, 0.90f);
    /* hanging porch lantern */
    autumn_add(objs, &n, M_LANTERN, hx + 1.20f, 1.40f, hz + 2.50f, 0, 0, 0, 0.95f, 0.95f, 0.95f,
               1.00f, 0.80f, 0.42f, 1.00f, 0.64f, 0.24f, MAT_GLOW, 2.6f, 1.0f);
    objs[n - 1].bob_amp = 0.025f; objs[n - 1].bob_phase = 0.3f;

    /* warm pumpkins on and around the porch */
    static const float pumpkins[4][4] = {
        { hx - 1.55f, 0.54f, hz + 2.35f, 0.28f }, { hx - 1.95f, 0.20f, hz + 3.15f, 0.24f },
        { hx + 1.50f, 0.54f, hz + 2.40f, 0.26f }, { hx + 0.95f, 0.18f, hz + 3.10f, 0.20f },
    };
    for (int i = 0; i < 4; ++i) {
        float px = pumpkins[i][0], py = pumpkins[i][1], pz = pumpkins[i][2], r = pumpkins[i][3];
        autumn_add(objs, &n, M_SPHERE, px, py, pz, 0, (float)i * 0.6f, 0, r, r * 0.78f, r,
                   0.98f, 0.50f, 0.14f, 0.62f, 0.26f, 0.13f, MAT_SOLID, 0.30f, 0.95f);
        autumn_add(objs, &n, M_POST, px, py + r * 0.68f, pz, 0, 0, 0, 0.09f, 0.16f, 0.09f,
                   0.32f, 0.42f, 0.18f, 0.18f, 0.25f, 0.14f, MAT_SOLID, 0.12f, 0.95f);
    }

    /* ---------------- dock, lamp post and rowboat ---------------- */
    for (int i = 0; i < 8; ++i) {
        float pz = 1.75f + (float)i * 0.51f;
        float shade = (i & 1) ? 0.94f : 1.0f;
        autumn_add(objs, &n, M_BOX, 1.70f + ((i & 1) ? 0.025f : -0.02f), 0.32f, pz,
                   0, (i & 1) ? 0.025f : -0.02f, 0, 0.96f, 0.10f, 0.43f,
                   0.52f * shade, 0.33f * shade, 0.21f * shade, 0.30f, 0.18f, 0.20f, MAT_SOLID, 0.12f, 0.93f);
    }
    static const float dock_posts[4][2] = { { 1.22f, 2.05f }, { 2.18f, 2.05f }, { 1.22f, 4.70f }, { 2.18f, 4.70f } };
    for (int i = 0; i < 4; ++i)
        autumn_add(objs, &n, M_POST, dock_posts[i][0], -0.78f, dock_posts[i][1], 0, 0, 0, 1.0f, 1.48f, 1.0f,
                   0.38f, 0.24f, 0.17f, 0.22f, 0.13f, 0.17f, MAT_SOLID, 0.12f, 0.90f);
    /* tall lamp post at the end of the dock */
    autumn_add(objs, &n, M_POST, 1.70f, -0.78f, 5.75f, 0, 0, 0, 1.0f, 2.38f, 1.0f,
               0.38f, 0.24f, 0.17f, 0.22f, 0.13f, 0.17f, MAT_SOLID, 0.12f, 0.90f);
    autumn_add(objs, &n, M_LANTERN, 1.70f, 1.72f, 5.75f, 0, 0, 0, 1.05f, 1.05f, 1.05f,
               1.00f, 0.80f, 0.42f, 1.00f, 0.64f, 0.24f, MAT_GLOW, 2.7f, 1.0f);
    objs[n - 1].bob_amp = 0.03f; objs[n - 1].bob_phase = 0.9f;

    /* little rowboat tied beside the dock */
    autumn_add(objs, &n, M_BOX, 2.78f, -0.02f, 4.05f, 0, 0.24f, 0, 2.45f, 0.32f, 0.88f,
               0.66f, 0.25f, 0.17f, 0.40f, 0.15f, 0.18f, MAT_SOLID, 0.20f, 0.92f);
    autumn_add(objs, &n, M_BOX, 2.78f, 0.13f, 4.05f, 0, 0.24f, 0, 1.95f, 0.10f, 0.60f,
               0.30f, 0.18f, 0.14f, 0.18f, 0.11f, 0.15f, MAT_SOLID, 0.12f, 0.88f);
    autumn_add(objs, &n, M_BOX, 2.55f, 0.15f, 4.00f, 0, 0.24f, 0, 0.20f, 0.08f, 0.76f,
               0.56f, 0.36f, 0.23f, 0.32f, 0.20f, 0.22f, MAT_SOLID, 0.12f, 0.92f);
    autumn_add(objs, &n, M_LANTERN, 3.65f, 0.42f, 4.24f, 0, 0, 0, 0.66f, 0.66f, 0.66f,
               1.00f, 0.82f, 0.46f, 1.00f, 0.66f, 0.26f, MAT_GLOW, 2.4f, 1.0f);
    objs[n - 1].bob_amp = 0.025f; objs[n - 1].bob_phase = 1.4f;

    /* ---------------- autumn trees & bushes ---------------- */
    static const float trees[6][5] = {
        { -4.60f, -1.70f, 1.30f, 0.96f, 0.42f },
        {  2.85f, -2.95f, 1.12f, 0.98f, 0.66f },
        { -3.20f,  2.35f, 1.02f, 0.88f, 0.26f },
        {  4.35f, -0.35f, 1.30f, 0.97f, 0.52f },
        { -0.25f, -4.20f, 1.16f, 0.93f, 0.36f },
        { -4.85f,  0.75f, 0.92f, 0.98f, 0.70f },
    };
    static const float leaf_cols[6][3] = {
        { 0.98f, 0.36f, 0.13f }, { 0.99f, 0.64f, 0.16f }, { 0.84f, 0.22f, 0.16f },
        { 0.96f, 0.50f, 0.14f }, { 0.92f, 0.34f, 0.22f }, { 0.98f, 0.60f, 0.20f },
    };
    for (int i = 0; i < 6; ++i) {
        float tx = trees[i][0], tz = trees[i][1], sc = trees[i][2];
        float cr = leaf_cols[i][0], cg = leaf_cols[i][1], cb = leaf_cols[i][2];
        autumn_add(objs, &n, M_TREE, tx, 0.0f, tz, 0, trees[i][4] * 2.2f, 0, sc, sc, sc,
                   0.34f, 0.22f, 0.16f, 0.19f, 0.12f, 0.15f, MAT_SOLID, 0.10f, 0.93f);
        autumn_add(objs, &n, M_CANOPY, tx, 2.30f * sc, tz, 0, trees[i][4], 0,
                   sc * 1.36f, sc * 1.06f, sc * 1.26f,
                   cr, cg, cb, cr * 0.58f, cg * 0.40f, cb * 0.52f, MAT_FOLIAGE, 0.18f, 0.95f);
        /* a smaller companion puff gives the crown a fuller silhouette */
        autumn_add(objs, &n, M_CANOPY,
                   tx + 0.72f * sc * cosf(trees[i][4] * 3.0f), 2.58f * sc,
                   tz + 0.62f * sc * sinf(trees[i][4] * 3.0f), 0.2f, trees[i][4] + 1.0f, 0.1f,
                   sc * 0.82f, sc * 0.70f, sc * 0.80f,
                   cr * 1.05f, cg * 1.04f, cb, cr * 0.62f, cg * 0.44f, cb * 0.54f, MAT_FOLIAGE, 0.18f, 0.95f);
    }
    static const float bushes[6][4] = {
        { -2.55f, 0.18f, 2.85f, 0.78f }, {  2.60f, 0.18f, 2.15f, 0.70f },
        {  4.85f, 0.15f,  1.55f, 0.66f }, { -4.15f, 0.16f, -2.55f, 0.72f },
        {  0.95f, 0.16f, -3.65f, 0.60f }, { -2.10f, 0.15f, -3.55f, 0.55f },
    };
    for (int i = 0; i < 6; ++i)
        autumn_add(objs, &n, M_BUSH, bushes[i][0], bushes[i][1], bushes[i][2], 0, (float)i * 1.1f, 0,
                   bushes[i][3], bushes[i][3] * 0.85f, bushes[i][3],
                   leaf_cols[i % 6][0] * 0.95f, leaf_cols[i % 6][1] * 0.92f, leaf_cols[i % 6][2] * 0.85f,
                   0.42f, 0.24f, 0.20f, MAT_FOLIAGE, 0.15f, 0.95f);

    /* rocks around the shoreline */
    static const float rocks[5][4] = {
        { -5.90f, 0.08f, 2.20f, 0.60f }, {  5.75f, 0.06f, -2.05f, 0.75f },
        { -3.35f, 0.05f,  4.45f, 0.56f }, {  0.75f, 0.06f,  4.75f, 0.48f },
        {  3.20f, 0.04f, -3.55f, 0.54f },
    };
    for (int i = 0; i < 5; ++i)
        autumn_add(objs, &n, M_ROCK, rocks[i][0], rocks[i][1], rocks[i][2], 0, (float)i * 1.3f, 0,
                   rocks[i][3], rocks[i][3] * 0.72f, rocks[i][3],
                   0.76f, 0.72f, 0.66f, 0.46f, 0.40f, 0.42f, MAT_SOLID, 0.12f, 0.92f);

    /* ---------------- distant autumn islands on the lake ---------------- */
    static const float far_land[5][5] = {
        { -11.5f, -0.55f, -12.5f, 5.5f, 2.9f },
        {  10.5f, -0.55f, -13.5f, 6.2f, 3.2f },
        {   0.0f, -0.60f, -19.0f, 7.5f, 3.8f },
        {  16.0f, -0.55f,  -4.0f, 4.2f, 2.4f },
        { -15.0f, -0.55f,   1.0f, 4.8f, 2.2f },
    };
    for (int i = 0; i < 5; ++i) {
        float lx = far_land[i][0], lz = far_land[i][2];
        autumn_add(objs, &n, M_HILL, lx, far_land[i][1], lz, 0, (float)i * 0.8f, 0,
                   far_land[i][3], far_land[i][4], far_land[i][3] * 0.80f,
                   0.42f, 0.46f, 0.23f, 0.34f, 0.27f, 0.22f, MAT_GRASS_TERRAIN, 0.12f, 0.95f);
        const float *c = leaf_cols[i % 6];
        autumn_add(objs, &n, M_CANOPY, lx - far_land[i][3] * 0.20f, far_land[i][1] + far_land[i][4] * 0.92f,
                   lz, 0, (float)i * 1.3f, 0, far_land[i][3] * 0.66f, far_land[i][3] * 0.50f,
                   far_land[i][3] * 0.60f, c[0] * 0.86f, c[1] * 0.84f, c[2] * 0.78f,
                   c[0] * 0.48f, c[1] * 0.34f, c[2] * 0.42f, MAT_FOLIAGE, 0.14f, 0.95f);
        const float *c2 = leaf_cols[(i + 2) % 6];
        autumn_add(objs, &n, M_CANOPY, lx + far_land[i][3] * 0.34f,
                   far_land[i][1] + far_land[i][4] * 0.62f, lz + far_land[i][3] * 0.10f,
                   0, (float)i * 1.3f + 1.0f, 0, far_land[i][3] * 0.46f, far_land[i][3] * 0.38f,
                   far_land[i][3] * 0.44f, c2[0] * 0.84f, c2[1] * 0.82f, c2[2] * 0.76f,
                   c2[0] * 0.46f, c2[1] * 0.33f, c2[2] * 0.40f, MAT_FOLIAGE, 0.14f, 0.95f);
    }

    /* ---------------- warm string lights ---------------- */
    /* porch swag between the two porch posts */
    for (int i = 0; i < 9; ++i) {
        float t = ((float)i + 0.5f) / 9.0f;
        float bx = hx - 1.88f + t * 3.76f;
        float by = 1.68f - 0.20f * sinf(t * MU_PI);
        float bz = hz + 2.64f;
        float s = (i & 1) ? 0.80f : 1.0f;
        autumn_add(objs, &n, M_BULB, bx, by, bz, 0, 0, 0, s, s, s,
                   1.00f, 0.80f, 0.42f, 1.00f, 0.64f, 0.24f, MAT_GLOW, 2.8f, 1.0f);
    }
    /* long swag from the porch to the dock lamp post */
    for (int i = 0; i < 13; ++i) {
        float t = ((float)i + 0.7f) / 13.5f;
        float bx = (hx + 1.88f) + t * (1.70f - (hx + 1.88f));
        float by = 1.66f + t * (1.56f - 1.66f) - 0.58f * sinf(t * MU_PI);
        float bz = (hz + 2.60f) + t * (5.68f - (hz + 2.60f));
        float s = (i % 3 == 0) ? 1.05f : 0.82f;
        autumn_add(objs, &n, M_BULB, bx, by, bz, 0, 0, 0, s, s, s,
                   1.00f, 0.82f, 0.46f, 1.00f, 0.66f, 0.26f, MAT_GLOW, 2.7f, 1.0f);
    }

    /* ---------------- floating lanterns, lily pads & blossoms ---------------- */
    static const float floats[4][2] = {
        { 2.90f, 2.85f }, { -2.55f, 4.20f }, { 4.45f, 0.65f }, { -4.55f, 2.95f },
    };
    for (int i = 0; i < 4; ++i) {
        autumn_add(objs, &n, M_LANTERN, floats[i][0], 0.02f, floats[i][1], 0, 0, 0, 0.78f, 0.78f, 0.78f,
                   1.00f, 0.82f, 0.46f, 1.00f, 0.64f, 0.24f, MAT_GLOW, 2.5f, 1.0f);
        objs[n - 1].bob_amp = 0.035f; objs[n - 1].bob_phase = (float)i * 1.4f;
    }
    static const float pads[7][2] = {
        { -3.40f, 3.35f }, { -2.85f, 3.85f }, { 0.55f, 4.35f }, { 1.05f, 4.65f },
        { 4.75f, 2.55f }, { 5.05f, 2.10f }, { -5.05f, 0.15f },
    };
    for (int i = 0; i < 7; ++i) {
        bool flower = (i % 2) == 0;
        autumn_add(objs, &n, M_LOTUS, pads[i][0], 0.015f, pads[i][1], 0, (float)i * 0.9f, 0,
                   0.82f + 0.12f * (float)(i & 1), 1.0f, 0.82f,
                   0.28f, 0.56f, 0.34f, 0.16f, 0.36f, 0.30f, MAT_FOLIAGE, 0.20f, 0.95f);
        objs[n - 1].bob_amp = 0.025f; objs[n - 1].bob_phase = (float)i * 0.8f;
        if (flower) {
            autumn_add(objs, &n, M_FLOWER, pads[i][0] + 0.10f, 0.09f, pads[i][1] - 0.06f,
                       0, (float)i * 0.7f, 0, 1.0f, 1.0f, 1.0f,
                       1.00f, 0.72f, 0.76f, 0.74f, 0.38f, 0.52f, MAT_FLOWER, 0.30f, 0.95f);
            objs[n - 1].bob_amp = 0.028f; objs[n - 1].bob_phase = (float)i * 0.8f + 0.2f;
        }
    }

    /* ---------------- chimney steam puffs ---------------- */
    AutumnTick tick = {0};
    tick.smoke_first = n;
    tick.smoke_count = 5;
    for (uint32_t k = 0; k < tick.smoke_count; ++k) {
        float base = 0.19f + 0.055f * (float)k;
        autumn_add(objs, &n, M_SMOKE,
                   0.25f + 0.03f * (float)k, 4.20f + 0.03f * (float)k, -1.55f,
                   0, 0.5f * (float)k, 0, base, base, base,
                   0.92f, 0.88f, 0.84f, 0.58f, 0.54f, 0.62f, MAT_SOLID, 0.0f, 1.0f);
    }

    /* ---------------- drifting autumn leaves ---------------- */
    mu_pcg32 rng;
    mu_pcg32_init(&rng, 20261031u, 17u);
    tick.leaf_first = n;
    tick.leaf_count = 42;
    for (uint32_t k = 0; k < tick.leaf_count; ++k) {
        tick.leaf_phase[k] = autumn_rng(&rng, 0.0f, 6.28318f);
        tick.leaf_speed[k] = autumn_rng(&rng, 0.42f, 0.95f);
        const float *c = leaf_cols[k % 6];
        float sc = autumn_rng(&rng, 0.72f, 1.35f);
        autumn_add(objs, &n, M_LEAF,
                   autumn_rng(&rng, -8.5f, 8.5f), autumn_rng(&rng, 0.3f, 6.6f), autumn_rng(&rng, -7.5f, 8.5f),
                   0, 0, 0, sc, sc, sc,
                   c[0], c[1], c[2], c[0] * 0.60f, c[1] * 0.42f, c[2] * 0.50f,
                   MAT_FOLIAGE, 0.15f, 0.95f);
    }

    ShowcaseConfig cfg = {
        .title = "mugfx: Autumn Lake House", .style_id = STYLE_PAINTERLY,
        .orbit_deg = 20.0f, .elev_deg = 16.5f, .distance = 15.0f, .target_y = 1.50f, .shadow_reach = 15.0f,
        .sun_dir = { 0.66f, 0.30f, 0.62f }, .sun_color = { 1.08f, 0.74f, 0.44f },
        .sky_color = { 0.58f, 0.48f, 0.54f },
        .zenith = { 0.05f, 0.07f, 0.22f }, .mid_sky = { 0.30f, 0.18f, 0.34f }, .horizon = { 0.72f, 0.42f, 0.28f },
        .fog_color = { 0.62f, 0.40f, 0.34f }, .fog_density = 0.014f,
        .ink_color = { 0, 0, 0, 0.0f }, .edge_thresh = { 1, 0.1f, 0.4f, 0.2f },
        .grade = { 1.00f, 0.48f, 1.12f, 0.42f }, .paper_strength = 0.012f, .bloom_threshold = 0.85f,
        .dof = { 15.0f, 5.0f, 12.5f, 6.8f },
        .tick = autumn_tick, .tick_user = &tick,
    };
    int r = showcase_run(argc, argv, &cfg, shapes, M_COUNT, objs, n);
    for (int i = 0; i < M_COUNT; ++i) mu_shape_free(&shapes[i]);
    return r;
}
