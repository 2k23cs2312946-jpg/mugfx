/* ghibli_windmill.c — Ghibli Windmill Hill & Drifting Cloudsea showcase.
 * Standalone desktop demo using vk.h + fg.h + platform.h + mu_shapes.h + nilo_toon + proc_clouds.
 *
 * Controls:
 *   Left-drag / Wheel : orbit & zoom camera
 *   1..3              : switch mode (noon, golden, twilight)
 *   Space             : pause/resume animation
 *   Tab               : toggle Video Recorder UI
 *   F9                : toggle video recording
 *   CLI: --shot <png> --mode <noon|golden|twilight> --frames <n> */

#include "../../mu_lib/mu/mu_macros.h"
#include "../../mu_lib/mu/mu_common.h"
#include "../../mu_lib/mu/mu_math.h"
#include "../../mu_lib/mu/mu_noise_math.h"
#define MU_NOISE_MATH_H
#include "../../mu_lib/mu/mu_shapes.h"
#include "../../mu_lib/mu/mu_input.h"
#include "../../mu_lib/mu/mu_log.h"
#include "../../mu_lib/mu/mu_time.h"

#include "../platform.h"
#include "../fg.h"
#include "../nk_ui.h"
#include "../video.h"
#include "shaders_ghibli_windmill.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../external/glfw/deps/stb_image_write.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum GhiMode { MODE_NOON = 0, MODE_GOLDEN = 1, MODE_TWILIGHT = 2, MODE_COUNT = 3 } GhiMode;
static const char *MODE_NAMES[MODE_COUNT] = { "noon", "golden", "twilight" };

typedef struct {
    mu_mat4 model;
    mu_vec4 base;
    mu_vec4 shade;
    mu_vec4 extra;
} GhiInstance;

typedef struct {
    mu_mat4  view_proj;
    mu_mat4  light_view_proj;
    mu_vec4  camera;
    float    sun[4];
    mu_vec4  sun_color;
    mu_vec4  sky_color;
    mu_vec4  fog_params;
    uint64_t instances;
    uint32_t vertex_offset;
    uint32_t index_offset;
    uint32_t shadow_map;
    uint32_t shadow_sampler;
} GhiScenePush;

typedef struct {
    mu_mat4 inv_view_proj;
    mu_vec4 camera;
    mu_vec4 sun;
    mu_vec4 zenith;
    mu_vec4 mid_sky;
    mu_vec4 horizon;
    mu_vec4 cloud_tint;
} GhiSkyPush;

typedef struct {
    mu_vec4  texel;
    mu_vec4  ink;
    mu_vec4  grade;
    uint32_t color_map;
    uint32_t aux_map;
    uint32_t id_map;
    uint32_t bloom_map;
    uint32_t linear_sampler;
    float    bloom_threshold;
    float    pad[2];
} GhiPostPush;

typedef struct {
    uint32_t mesh;
    mu_vec3  pos;
    mu_vec3  rot;
    mu_vec3  scale;
    float    albedo[3];
    float    shade[3];
    uint8_t  mat_kind;
    float    ink_weight;
    float    ao;
    float    phase;
    bool     two_sided;
    int      blade_idx; /* >= 0 if rotating rotor blade / spar */
} GhiObj;

static void make_model(mu_mat4 out, const mu_vec3 pos, const mu_vec3 rot, const mu_vec3 sc)
{
    mu_mat4 t, rx, ry, rz, rxy, r, s, tr;
    mu_mat4_translate(t, pos);
    mu_mat4_rotate(rx, (mu_vec3){ 1, 0, 0 }, rot[0]);
    mu_mat4_rotate(ry, (mu_vec3){ 0, 1, 0 }, rot[1]);
    mu_mat4_rotate(rz, (mu_vec3){ 0, 0, 1 }, rot[2]);
    mu_mat4_mul(ry, rx, rxy);
    mu_mat4_mul(rxy, rz, r);
    mu_mat4_scale(s, sc);
    mu_mat4_mul(t, r, tr);
    mu_mat4_mul(tr, s, out);
}

/* Rotor blade helper: pivot around hub center (0, 3.85, 1.38) */
static void make_rotor_model(mu_mat4 out, float hub_y, float hub_z, float z_angle,
                             float local_y, float local_z, const mu_vec3 sc)
{
    mu_mat4 th, rz, tl, s, r_tl, rs, m1;
    mu_mat4_translate(th, (mu_vec3){ 0.0f, hub_y, hub_z });
    mu_mat4_rotate(rz, (mu_vec3){ 0.0f, 0.0f, 1.0f }, z_angle);
    mu_mat4_translate(tl, (mu_vec3){ 0.0f, local_y, local_z });
    mu_mat4_scale(s, sc);
    mu_mat4_mul(tl, s, rs);
    mu_mat4_mul(rz, rs, r_tl);
    mu_mat4_mul(th, r_tl, m1);
    memcpy(out, m1, sizeof(mu_mat4));
}

int main(int argc, char **argv)
{
    const char *shot_path = NULL;
    GhiMode mode = MODE_NOON;
    VideoCli vcli = video_cli_defaults();
    int width = 1280, height = 720, msaa = 4, frame_limit = 0, validate = 1;
    for (int a = 1; a < argc; ++a)
    {
        if (!strcmp(argv[a], "--shot") && a + 1 < argc) shot_path = argv[++a];
        else if (!strcmp(argv[a], "--mode") && a + 1 < argc) {
            const char *m = argv[++a];
            for (int k = 0; k < MODE_COUNT; ++k) if (!strcmp(m, MODE_NAMES[k])) mode = (GhiMode)k;
        }
        else if (video_cli_parse(&vcli, argc, argv, &a)) {}
        else if (!strcmp(argv[a], "--width") && a + 1 < argc) width = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--height") && a + 1 < argc) height = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--msaa") && a + 1 < argc) msaa = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--frames") && a + 1 < argc) frame_limit = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--validate") && a + 1 < argc) validate = atoi(argv[++a]);
    }
    bool headless = shot_path != NULL || vcli.path != NULL;
    frame_limit = vcli.path ? (int)video_cli_frame_limit(&vcli, (uint32_t)frame_limit)
                            : (frame_limit ? frame_limit : (shot_path ? 6 : INT32_MAX));

    Gpu *g = gpu_create(&(GpuDesc){
        .name = "ghibli_windmill", .width = (uint32_t)width, .height = (uint32_t)height,
        .enable_validation = validate != 0, .vsync = true,
    });
    Platform *win = platform_create(&(PlatformDesc){
        .title = "Ghibli Windmill Hill & Drifting Cloudsea", .width = (uint32_t)width, .height = (uint32_t)height,
        .headless = headless,
    });
    MuInputState *input = platform_input(win);
    if (!headless)
        gpu_set_surface(g, platform_create_surface(win, gpu_raw_instance(g)));

    enum {
        M_STREAM, M_HILL, M_PLINTH, M_MILL_BODY, M_MILL_ROOF, M_DOOR, M_WIN,
        M_HUB, M_SPAR, M_SAIL, M_BRIDGE, M_TREE, M_CANOPY, M_ROCK, M_PETAL, M_COUNT
    };
    mu_shape shapes[M_COUNT];
    shapes[M_STREAM]    = mu_shape_disk(30.0f, 52, 10);
    shapes[M_HILL]      = mu_shape_hemisphere(28, 14, 4.8f);
    mu_shape_taubin_smooth(&shapes[M_HILL], 2, 0.45f, -0.47f);
    shapes[M_PLINTH]    = mu_shape_rounded_cylinder(1.42f, 0.55f, 0.12f, 24, 3);
    shapes[M_MILL_BODY] = mu_shape_cylinder(22, 3, 1.18f, 2.8f);
    shapes[M_MILL_ROOF] = mu_shape_cone(22, 2, 1.48f, 1.45f);
    shapes[M_DOOR]      = mu_shape_arch(0.95f, 1.15f, 0.36f, 0.22f, 14);
    shapes[M_WIN]       = mu_shape_rounded_box_extents(0.45f, 0.48f, 0.24f, 0.04f, 2);
    shapes[M_HUB]       = mu_shape_rounded_cylinder(0.24f, 0.56f, 0.06f, 16, 2);
    shapes[M_SPAR]      = mu_shape_rounded_box_extents(0.14f, 2.65f, 0.14f, 0.02f, 2);
    shapes[M_SAIL]      = mu_shape_rounded_box_extents(0.68f, 2.10f, 0.04f, 0.015f, 3);
    shapes[M_BRIDGE]    = mu_shape_arch(3.8f, 1.25f, 1.35f, 0.24f, 18);
    static const mu_lsystem_config TREE_CFG = {
        .axiom = "FFA", .iterations = 3, .slices = 7, .radius = 0.20f,
        .length = 0.52f, .angle = 28.0f, .radius_shrink = 0.70f, .seed = 61u
    };
    static const char *const TREE_RULES[] = { "A=[&+FA][&-FA][/FA]" };
    shapes[M_TREE]      = mu_shape_lsystem(&TREE_CFG, TREE_RULES, 1);
    shapes[M_CANOPY]    = mu_shape_canopy(7, 1.05f, 83u);
    shapes[M_ROCK]      = mu_shape_facet_rock(2, 1.0f, 512u, 10);
    shapes[M_PETAL]     = mu_shape_icosphere(1, 0.06f);

    for (uint32_t i = 0; i < M_COUNT; ++i)
        if (shapes[i].npoints > 0 && mu_vec3_length(shapes[i].verts[0].n) < 1e-5f)
            mu_shape_compute_normals(&shapes[i]);

    GhiObj objs[64];
    uint32_t n = 0;
    /* Meadow river + emerald rolling hilltop + secondary bluff */
    objs[n++] = (GhiObj){ M_STREAM, { 0, -0.06f, 0 }, {0,0,0}, {1,1,1}, {0.22f,0.62f,0.78f}, {0.10f,0.34f,0.56f}, 2, 0.0f, 1.0f, 0, true, -1 };
    objs[n++] = (GhiObj){ M_HILL,   { 0, -1.65f,-0.8f}, {0,0,0}, {1.25f,0.66f,1.08f}, {0.36f,0.70f,0.30f}, {0.16f,0.38f,0.34f}, 1, 0.25f, 1.0f, 0, false, -1 };
    objs[n++] = (GhiObj){ M_HILL,   {-4.5f,-1.85f,-1.8f},{0,0.4f,0},{0.78f,0.52f,0.78f},{0.34f,0.66f,0.28f},{0.15f,0.36f,0.33f},1, 0.25f, 0.96f, 0, false, -1 };
    objs[n++] = (GhiObj){ M_BRIDGE, {-0.4f,-0.15f, 4.4f},{0,1.42f,0},{1,1,1}, {0.72f,0.68f,0.60f}, {0.34f,0.36f,0.45f}, 0, 0.65f, 0.95f, 0, false, -1 };

    /* Windmill tower on hilltop (y ~ 1.48 above stream) */
    objs[n++] = (GhiObj){ M_PLINTH,    {0, 1.10f,-0.8f}, {0,0,0}, {1,1,1}, {0.66f,0.63f,0.58f}, {0.30f,0.32f,0.42f}, 0, 0.7f, 0.95f, 0, false, -1 };
    objs[n++] = (GhiObj){ M_MILL_BODY, {0, 2.95f,-0.8f}, {0,0,0}, {1,1,1}, {0.94f,0.90f,0.82f}, {0.42f,0.48f,0.62f}, 0, 0.8f, 0.98f, 0, false, -1 };
    objs[n++] = (GhiObj){ M_MILL_ROOF, {0, 5.00f,-0.8f}, {0,0,0}, {1,1,1}, {0.78f,0.28f,0.22f}, {0.34f,0.14f,0.22f}, 0, 0.85f,0.98f, 0, false, -1 };
    objs[n++] = (GhiObj){ M_DOOR,      {0, 1.48f, 0.28f}, {0,0,0}, {1,1,1}, {0.42f,0.24f,0.16f}, {0.18f,0.12f,0.16f}, 0, 0.85f,0.95f, 0, false, -1 };
    objs[n++] = (GhiObj){ M_WIN,       {-0.76f, 2.75f, 0.14f}, {0,-0.6f,0}, {1,1,1}, {1.00f,0.82f,0.38f}, {0.6f,0.4f,0.2f}, 3, 0.7f, 1.0f, 0, false, -1 };
    objs[n++] = (GhiObj){ M_WIN,       { 0.76f, 2.75f, 0.14f}, {0, 0.6f,0}, {1,1,1}, {1.00f,0.82f,0.38f}, {0.6f,0.4f,0.2f}, 3, 0.7f, 1.0f, 0, false, -1 };

    /* Rotor hub & 4 rotating windmill sails facing +Z at (0, 3.85, 0.48) */
    objs[n++] = (GhiObj){ M_HUB, {0, 3.85f, 0.22f}, {1.5708f,0,0}, {1,1,1}, {0.45f,0.28f,0.16f}, {0.20f,0.14f,0.16f}, 0, 0.8f, 0.95f, 0, false, -1 };
    for (int b = 0; b < 4; ++b) {
        objs[n++] = (GhiObj){ M_SPAR, {0, 3.85f, 0.56f}, {0,0,0}, {1,1,1}, {0.46f,0.28f,0.16f}, {0.20f,0.14f,0.16f}, 0, 0.85f, 0.98f, 0, false, b };
        objs[n++] = (GhiObj){ M_SAIL, {0, 3.85f, 0.62f}, {0,0,0}, {1,1,1}, {0.96f,0.92f,0.82f}, {0.50f,0.54f,0.68f}, 4, 0.80f, 1.0f,  0, false, b };
    }

    /* Broadleaf hill trees, coastal boulders & drifting cherry blossoms */
    objs[n++] = (GhiObj){ M_TREE,   { 2.9f, 0.65f, -1.6f}, {0, 0.5f, 0}, {0.82f,0.82f,0.82f}, {0.36f,0.22f,0.14f}, {0.16f,0.12f,0.14f}, 0, 0.7f, 0.92f, 0, true, -1 };
    objs[n++] = (GhiObj){ M_CANOPY, { 2.9f, 2.75f, -1.6f}, {0, 0.2f, 0}, {1.25f,0.95f,1.25f}, {0.28f,0.64f,0.30f}, {0.12f,0.32f,0.30f}, 1, 0.5f, 0.95f, 0.4f, true, -1 };
    objs[n++] = (GhiObj){ M_CANOPY, { 2.2f, 2.35f, -1.2f}, {0, 1.0f, 0}, {0.95f,0.78f,0.95f}, {0.34f,0.68f,0.32f}, {0.14f,0.34f,0.30f}, 1, 0.5f, 0.95f, 1.2f, true, -1 };

    objs[n++] = (GhiObj){ M_TREE,   {-3.4f, 0.65f, -1.2f}, {0,-1.1f, 0}, {0.75f,0.75f,0.75f}, {0.36f,0.22f,0.14f}, {0.16f,0.12f,0.14f}, 0, 0.7f, 0.92f, 0, true, -1 };
    objs[n++] = (GhiObj){ M_CANOPY, {-3.4f, 2.55f, -1.2f}, {0,-0.4f, 0}, {1.15f,0.88f,1.15f}, {0.92f,0.60f,0.66f}, {0.42f,0.26f,0.44f}, 1, 0.5f, 0.95f, 2.1f, true, -1 };

    objs[n++] = (GhiObj){ M_ROCK, {-4.8f, 0.0f, 2.6f}, {0, 0.5f, 0}, {1.35f,0.85f,1.15f}, {0.52f,0.52f,0.54f}, {0.22f,0.26f,0.36f}, 0, 0.7f, 0.92f, 0, false, -1 };
    objs[n++] = (GhiObj){ M_ROCK, { 4.4f,-0.05f,2.2f}, {0,-0.8f, 0}, {1.20f,0.75f,1.05f}, {0.54f,0.53f,0.55f}, {0.24f,0.27f,0.36f}, 0, 0.7f, 0.92f, 0, false, -1 };

    for (int p = 0; p < 10; ++p) {
        float px = -4.2f + (float)p * 0.92f;
        float py = 1.6f + 1.4f * sinf((float)p * 1.7f);
        float pz = 1.8f + 1.8f * cosf((float)p * 1.3f);
        objs[n++] = (GhiObj){ M_PETAL, { px, py, pz }, {0,0,0}, {1,1,1}, {0.98f,0.82f,0.86f}, {0.55f,0.42f,0.56f}, 1, 0.0f, 1.0f, (float)p * 0.7f, false, -1 };
    }

    typedef struct { Range v, idx; uint32_t count; } MeshGpu;
    MeshGpu *mg = (MeshGpu *)calloc(M_COUNT, sizeof(MeshGpu));
    size_t total_geom = 0;
    for (uint32_t i = 0; i < M_COUNT; ++i)
        total_geom += (size_t)shapes[i].npoints * sizeof(mu_shapes_vertex) + (size_t)shapes[i].ntriangles * 3u * sizeof(uint32_t) + 32u;
    Range geom_range = arena_alloc(g, ARENA_DEVICE, total_geom, 16);
    Upload *up = upload_begin(g);
    size_t cursor = 0;
    for (uint32_t i = 0; i < M_COUNT; ++i) {
        size_t vb = (size_t)shapes[i].npoints * sizeof(mu_shapes_vertex);
        size_t ib = (size_t)shapes[i].ntriangles * 3u * sizeof(uint32_t);
        cursor = (cursor + 15u) & ~(size_t)15u;
        mg[i].v = (Range){ .buffer = geom_range.buffer, .offset = geom_range.offset + cursor, .size = vb };
        upload_buffer(up, mg[i].v, (DataSpan){ shapes[i].verts, (uint32_t)vb });
        cursor += vb;
        cursor = (cursor + 15u) & ~(size_t)15u;
        mg[i].idx = (Range){ .buffer = geom_range.buffer, .offset = geom_range.offset + cursor, .size = ib };
        upload_buffer(up, mg[i].idx, (DataSpan){ shapes[i].triangles, (uint32_t)ib });
        cursor += ib;
        mg[i].count = shapes[i].ntriangles * 3u;
    }
    upload_end(g, up);

    ShaderId vs_sc  = shader_load_blob(g, &SH_GHIBLI_WINDMILL_VS_SCENE);
    ShaderId fs_sc  = shader_load_blob(g, &SH_GHIBLI_WINDMILL_FS_SCENE);
    ShaderId vs_sh  = shader_load_blob(g, &SH_GHIBLI_WINDMILL_VS_SHADOW);
    ShaderId vs_sky = shader_load_blob(g, &SH_GHIBLI_WINDMILL_VS_SKY);
    ShaderId fs_sky = shader_load_blob(g, &SH_GHIBLI_WINDMILL_FS_SKY);
    ShaderId vs_scr = shader_load_blob(g, &SH_GHIBLI_WINDMILL_VS_SCREEN);
    ShaderId fs_pre = shader_load_blob(g, &SH_GHIBLI_WINDMILL_FS_BLOOM_PRE);
    ShaderId fs_dn  = shader_load_blob(g, &SH_GHIBLI_WINDMILL_FS_BLOOM_DN);
    ShaderId fs_up  = shader_load_blob(g, &SH_GHIBLI_WINDMILL_FS_BLOOM_UP);
    ShaderId fs_cmp = shader_load_blob(g, &SH_GHIBLI_WINDMILL_FS_COMPOSITE);

    Pipe p_sc  = pipe_create(g, &(PipeDesc){ .name = "ghi scene",  .vertex = vs_sc,  .fragment = fs_sc });
    Pipe p_sh  = pipe_create(g, &(PipeDesc){ .name = "ghi shadow", .vertex = vs_sh });
    Pipe p_sky = pipe_create(g, &(PipeDesc){ .name = "ghi sky",    .vertex = vs_sky, .fragment = fs_sky });
    Pipe p_pre = pipe_create(g, &(PipeDesc){ .name = "ghi pre",    .vertex = vs_scr, .fragment = fs_pre });
    Pipe p_dn  = pipe_create(g, &(PipeDesc){ .name = "ghi dn",     .vertex = vs_scr, .fragment = fs_dn });
    Pipe p_up  = pipe_create(g, &(PipeDesc){ .name = "ghi up",     .vertex = vs_scr, .fragment = fs_up });
    Pipe p_cmp = pipe_create(g, &(PipeDesc){ .name = "ghi comp",   .vertex = vs_scr, .fragment = fs_cmp });

    Sampler linear  = sampler_linear_clamp(g);
    Sampler nearest = sampler_nearest_clamp(g);
    Image shadow_map = image_create(g, &(ImageDesc){ .name = "shadow", .width = 2048, .height = 2048, .format = FMT_D32F, .usage = IMG_ATTACH | IMG_SAMPLED });

    enum { T_MS_COL, T_MS_AUX, T_MS_ID, T_COL, T_AUX, T_ID, T_DEPTH, T_SHOT, T_COUNT };
    Image targets[T_COUNT];
    const char *tnames[T_COUNT] = { "ms col", "ms aux", "ms id", "col", "aux", "id", "depth", "shot" };
    Format tfmts[T_COUNT] = { FMT_RGBA16F, FMT_RGBA16F, FMT_RGBA8_UNORM, FMT_RGBA16F, FMT_RGBA16F, FMT_RGBA8_UNORM, FMT_D32F, FMT_RGBA8_UNORM };
    for (int i = 0; i < T_COUNT; ++i) {
        bool ms = (i <= T_MS_ID || i == T_DEPTH);
        targets[i] = image_create(g, &(ImageDesc){
            .name = tnames[i], .format = tfmts[i],
            .usage = ms ? IMG_ATTACH : (IMG_ATTACH | IMG_SAMPLED | IMG_XFER_SRC),
            .samples = ms ? (SampleCount)msaa : SC_1, .transient = ms,
        });
    }
    Image bloom = image_create(g, &(ImageDesc){ .name = "bloom", .frame_shift = 1, .mips = 4, .format = FMT_RGBA16F, .usage = IMG_ATTACH | IMG_SAMPLED });

    DrawState st_opaque = draw_state_opaque((uint8_t)msaa, CULL_BACK);
    DrawState st_2sided = draw_state_opaque((uint8_t)msaa, CULL_NONE);
    DrawState st_shadow = draw_state_depth(SC_1); st_shadow.depth_compare = CMP_LESS; st_shadow.cull = CULL_NONE;
    DrawState st_sky    = draw_state_opaque((uint8_t)msaa, CULL_NONE); st_sky.depth_compare = CMP_GEQUAL; st_sky.depth_write = 0;
    DrawState st_add    = { .blend = BLEND_ADD, .write_mask = 0xffff };

    Fg *fg = fg_create(g);
    NkUi *ui = nk_ui_create(g, win);
    NkVideoUi vui;
    nk_video_ui_init_from_cli(&vui, "ghibli_windmill.mp4", &vcli);
    if (vcli.path) {
        vui.visible = vcli.include_ui;
        if (!nk_video_ui_toggle(&vui, g)) { log_error("video start failed: %s", vui.status); return 1; }
    }

    uint8_t *pixels = NULL;
    float orbit = 0.36f, elev = 0.20f, dist = 11.8f, t_sec = 0.0f;
    bool paused = false;

    for (int f = 0; f < frame_limit && platform_poll(win); ++f)
    {
        bool ui_mouse = !headless && vui.visible && nk_ui_wants_mouse(ui);
        bool ui_kbd   = !headless && vui.visible && nk_ui_wants_keyboard(ui);
        if (!headless) {
            if (mu_input_key_pressed(input, MU_KEY_ESCAPE)) break;
            if (!ui_kbd && mu_input_key_pressed(input, MU_KEY_SPACE)) paused = !paused;
            if (mu_input_key_pressed(input, MU_KEY_F1) || (!ui_kbd && mu_input_key_pressed(input, MU_KEY_TAB)))
                vui.visible = !vui.visible;
            if (mu_input_key_pressed(input, MU_KEY_F9)) nk_video_ui_toggle(&vui, g);
            if (!ui_kbd && mu_input_key_pressed(input, MU_KEY_1)) mode = MODE_NOON;
            if (!ui_kbd && mu_input_key_pressed(input, MU_KEY_2)) mode = MODE_GOLDEN;
            if (!ui_kbd && mu_input_key_pressed(input, MU_KEY_3)) mode = MODE_TWILIGHT;
            if (!ui_mouse && mu_input_mouse_down(input, MU_MOUSE_LEFT)) {
                orbit -= input->mouse_dx * 0.006f;
                elev = MU_CLAMP(elev + input->mouse_dy * 0.005f, 0.04f, 1.15f);
            }
            if (!ui_mouse) dist = MU_CLAMP(dist - input->wheel_y * 0.8f, 5.5f, 24.0f);
            uint32_t ww = 0, wh = 0; platform_size(win, &ww, &wh); gpu_resize(g, ww, wh);
        }
        float step_dt = (headless || (vui.video && vui.fixed_dt)) ? (1.0f / (float)vui.fps) : (1.0f / 60.0f);
        if (!paused) t_sec += step_dt;
        bool draw_ui = vui.visible && (!headless || vcli.include_ui);
        if (draw_ui) { nk_ui_begin(ui, step_dt); nk_video_ui_window(ui, g, &vui); }

        if (!frame_begin(g)) { mu_sleep_ms(16); continue; }
        GpuInfo info = gpu_info(g);

        bool capture = shot_path && (f == frame_limit - 1);
        mu_vec3 target = { 0.0f, 2.35f, 0.0f }, up = { 0.0f, 1.0f, 0.0f };
        mu_vec3 eye = { dist * cosf(elev) * sinf(orbit), target[1] + dist * sinf(elev), dist * cosf(elev) * cosf(orbit) };
        mu_mat4 view, proj, vp, inv_vp, lview, lproj, lvp;
        mu_mat4_look_at(view, eye, target, up);
        mu_mat4_perspective_zo(proj, 45.0f * (MU_PI / 180.0f), (float)info.width / (float)info.height, 160.0f, 0.4f);
        mu_mat4_mul(proj, view, vp); mu_mat4_inverse(vp, inv_vp);

        mu_vec3 sun_d = { (mode == MODE_GOLDEN) ? 0.82f : ((mode == MODE_TWILIGHT) ? -0.62f : 0.58f),
                          (mode == MODE_GOLDEN) ? 0.24f : ((mode == MODE_TWILIGHT) ?  0.28f : 0.62f),
                          (mode == MODE_GOLDEN) ? 0.52f : ((mode == MODE_TWILIGHT) ? -0.72f : 0.52f) };
        mu_vec3_normalize(sun_d, sun_d);
        mu_vec3 light_eye = { sun_d[0] * 32.0f, sun_d[1] * 32.0f, sun_d[2] * 32.0f };
        mu_mat4_look_at(lview, light_eye, target, up);
        mu_mat4_ortho(lproj, -12.0f, 12.0f, -12.0f, 12.0f, 1.0f, 75.0f);
        for (int c = 0; c < 4; ++c) lproj[4 * c + 2] = 0.5f * lproj[4 * c + 2] + 0.5f * lproj[4 * c + 3];
        mu_mat4_mul(lproj, lview, lvp);

        Range inst_r = arena_alloc(g, ARENA_TRANSIENT, (size_t)n * sizeof(GhiInstance), 16);
        GhiInstance *insts = (GhiInstance *)((uint8_t *)buffer_info(g, inst_r.buffer).mapped + inst_r.offset);
        uint64_t inst_addr = buffer_info(g, inst_r.buffer).address + inst_r.offset;
        float rotor_base = 0.35f + t_sec * 0.65f;
        for (uint32_t i = 0; i < n; ++i) {
            if (objs[i].blade_idx >= 0) {
                float ba = rotor_base + (float)objs[i].blade_idx * (MU_PI * 0.5f);
                if (objs[i].mesh == M_SPAR) {
                    make_rotor_model(insts[i].model, objs[i].pos[1], objs[i].pos[2], ba, 1.32f, 0.0f, objs[i].scale);
                } else {
                    make_rotor_model(insts[i].model, objs[i].pos[1], objs[i].pos[2], ba, 1.48f, 0.06f, objs[i].scale);
                }
            } else {
                mu_vec3 pos = { objs[i].pos[0], objs[i].pos[1], objs[i].pos[2] };
                if (objs[i].mesh == M_PETAL) {
                    pos[0] += sinf(t_sec * 0.9f + objs[i].phase) * 0.45f;
                    pos[1] += cosf(t_sec * 1.1f + objs[i].phase) * 0.22f;
                }
                make_model(insts[i].model, pos, objs[i].rot, objs[i].scale);
            }
            mu_vec4_make(insts[i].base, objs[i].albedo[0], objs[i].albedo[1], objs[i].albedo[2], (float)objs[i].mat_kind);
            mu_vec4_make(insts[i].shade, objs[i].shade[0], objs[i].shade[1], objs[i].shade[2], 0.2f);
            mu_vec4_make(insts[i].extra, (float)(i + 1u), objs[i].ink_weight, objs[i].ao, objs[i].phase);
        }

        GhiScenePush sc_push;
        memcpy(sc_push.view_proj, vp, sizeof(mu_mat4));
        memcpy(sc_push.light_view_proj, lvp, sizeof(mu_mat4));
        mu_vec4_make(sc_push.camera, eye[0], eye[1], eye[2], t_sec);
        mu_vec4_make(sc_push.sun, sun_d[0], sun_d[1], sun_d[2], 24.0f / 2048.0f);
        if (mode == MODE_GOLDEN) {
            mu_vec4_make(sc_push.sun_color, 1.55f, 0.95f, 0.56f, 1.0f / 2048.0f);
            mu_vec4_make(sc_push.sky_color, 0.52f, 0.44f, 0.68f, (float)mode);
            mu_vec4_make(sc_push.fog_params, 0.88f, 0.56f, 0.36f, 0.015f);
        } else if (mode == MODE_TWILIGHT) {
            mu_vec4_make(sc_push.sun_color, 0.78f, 0.76f, 1.05f, 1.0f / 2048.0f);
            mu_vec4_make(sc_push.sky_color, 0.24f, 0.28f, 0.54f, (float)mode);
            mu_vec4_make(sc_push.fog_params, 0.38f, 0.36f, 0.58f, 0.020f);
        } else {
            mu_vec4_make(sc_push.sun_color, 1.24f, 1.16f, 0.98f, 1.0f / 2048.0f);
            mu_vec4_make(sc_push.sky_color, 0.38f, 0.66f, 0.96f, (float)mode);
            mu_vec4_make(sc_push.fog_params, 0.70f, 0.84f, 0.94f, 0.012f);
        }
        sc_push.shadow_map = image_sampled_id(g, shadow_map);
        sc_push.shadow_sampler = sampler_id(g, nearest);

        fg_begin(fg);
        FgImage fg_sh   = fg_import(fg, shadow_map);
        FgImage fg_col  = fg_import(fg, targets[T_COL]);
        FgImage fg_aux  = fg_import(fg, targets[T_AUX]);
        FgImage fg_id   = fg_import(fg, targets[T_ID]);
        FgImage fg_msc  = msaa > 1 ? fg_import_ex(fg, targets[T_MS_COL], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, false) : fg_col;
        FgImage fg_msa  = msaa > 1 ? fg_import_ex(fg, targets[T_MS_AUX], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, false) : fg_aux;
        FgImage fg_msi  = msaa > 1 ? fg_import_ex(fg, targets[T_MS_ID],  VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, false) : fg_id;
        FgImage fg_dep  = fg_import_ex(fg, targets[T_DEPTH], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, true);
        FgImage fg_blm  = fg_import(fg, bloom);
        FgBuffer fg_geom = fg_buf(fg, geom_range.buffer);

        FG_PASS(fg, p, .name = "shadow", .pipe = p_sh, .depth = depth_clear(fg_sh, 1.0f),
                .buffers = { ssbo_use(fg_geom, FG_READ_STORAGE, STAGE_VERTEX) }) {
            set_state(p, st_shadow);
            for (uint32_t i = 0; i < n; ++i) {
                sc_push.instances = inst_addr + i * sizeof(GhiInstance);
                sc_push.vertex_offset = (uint32_t)mg[objs[i].mesh].v.offset;
                sc_push.index_offset  = (uint32_t)mg[objs[i].mesh].idx.offset;
                draw_idx_push(p, sc_push, mg[objs[i].mesh].count, 1);
            }
        }

        FG_PASS(fg, p, .name = "scene", .pipe = p_sc,
                .colors = { rt_msaa(fg_msc, msaa > 1 ? fg_col : FG_IMAGE_NIL, 0, 0, 0, 0),
                            rt_msaa(fg_msa, msaa > 1 ? fg_aux : FG_IMAGE_NIL, 0, 0, 0, 0),
                            rt_msaa(fg_msi, msaa > 1 ? fg_id  : FG_IMAGE_NIL, 0, 0, 0, 0) },
                .depth  = depth_clear(fg_dep, 0.0f),
                .images = { tex(fg_sh) },
                .buffers = { ssbo_use(fg_geom, FG_READ_STORAGE, STAGE_VERTEX) }) {
            for (uint32_t i = 0; i < n; ++i) {
                sc_push.instances = inst_addr + i * sizeof(GhiInstance);
                sc_push.vertex_offset = (uint32_t)mg[objs[i].mesh].v.offset;
                sc_push.index_offset  = (uint32_t)mg[objs[i].mesh].idx.offset;
                set_state(p, objs[i].two_sided ? st_2sided : st_opaque);
                draw_idx_push(p, sc_push, mg[objs[i].mesh].count, 1);
            }
            GhiSkyPush sk;
            memcpy(sk.inv_view_proj, inv_vp, sizeof(mu_mat4));
            mu_vec4_make(sk.camera, eye[0], eye[1], eye[2], t_sec);
            mu_vec4_make(sk.sun, sun_d[0], sun_d[1], sun_d[2], 0.0f);
            if (mode == MODE_GOLDEN) {
                mu_vec4_make(sk.zenith,     0.14f, 0.24f, 0.56f, 1);
                mu_vec4_make(sk.mid_sky,    0.58f, 0.42f, 0.54f, 1);
                mu_vec4_make(sk.horizon,    0.95f, 0.62f, 0.36f, 1);
                mu_vec4_make(sk.cloud_tint, 1.00f, 0.84f, 0.64f, (float)mode);
            } else if (mode == MODE_TWILIGHT) {
                mu_vec4_make(sk.zenith,     0.06f, 0.10f, 0.28f, 1);
                mu_vec4_make(sk.mid_sky,    0.26f, 0.24f, 0.48f, 1);
                mu_vec4_make(sk.horizon,    0.56f, 0.42f, 0.58f, 1);
                mu_vec4_make(sk.cloud_tint, 0.78f, 0.66f, 0.86f, (float)mode);
            } else {
                mu_vec4_make(sk.zenith,     0.12f, 0.44f, 0.86f, 1);
                mu_vec4_make(sk.mid_sky,    0.42f, 0.72f, 0.94f, 1);
                mu_vec4_make(sk.horizon,    0.78f, 0.90f, 0.96f, 1);
                mu_vec4_make(sk.cloud_tint, 1.00f, 0.98f, 0.94f, (float)mode);
            }
            bind_pipe(p, p_sky); set_state(p, st_sky);
            draw_push(p, sk, 3, 1);
        }

        GhiPostPush post = {0};
        post.linear_sampler  = sampler_id(g, linear);
        post.bloom_threshold = 1.05f;
        for (uint32_t i = 0; i < 4; ++i) {
            ImageSub src = i ? SUB_MIP(bloom, i - 1, 1) : SUB(targets[T_COL]);
            post.texel[0] = 1.0f / (float)MU_MAX(info.width >> i, 1u);
            post.texel[1] = 1.0f / (float)MU_MAX(info.height >> i, 1u);
            post.color_map = image_sub_sampled_id(g, src);
            FG_PASS(fg, p, .name = i ? "bloom dn" : "bloom pre", .pipe = i ? p_dn : p_pre,
                    .width = MU_MAX(info.width >> (i + 1), 1u), .height = MU_MAX(info.height >> (i + 1), 1u),
                    .colors = { rt_mip(fg_blm, i, LOAD_DISCARD) },
                    .images = { tex_mip(i ? fg_blm : fg_col, i ? i - 1u : 0u, 1u) }) { draw_push(p, post, 3, 1); }
        }
        for (uint32_t i = 3; i > 0; --i) {
            post.texel[0] = 1.0f / (float)MU_MAX(info.width >> (i + 1), 1u);
            post.texel[1] = 1.0f / (float)MU_MAX(info.height >> (i + 1), 1u);
            post.color_map = image_sub_sampled_id(g, SUB_MIP(bloom, i, 1));
            FG_PASS(fg, p, .name = "bloom up", .pipe = p_up, .state = st_add,
                    .width = MU_MAX(info.width >> i, 1u), .height = MU_MAX(info.height >> i, 1u),
                    .colors = { rt_mip(fg_blm, i - 1u, LOAD_KEEP) }, .images = { tex_mip(fg_blm, i, 1u) }) { draw_push(p, post, 3, 1); }
        }

        mu_vec4_make(post.texel, 1.0f / (float)info.width, 1.0f / (float)info.height, 1.0f / (float)info.width, 1.0f / (float)info.height);
        mu_vec4_make(post.ink,   0.14f, 0.12f, 0.18f, 0.36f);
        mu_vec4_make(post.grade, 1.08f, 0.16f, 1.15f, (float)mode);
        post.color_map = image_sampled_id(g, targets[T_COL]);
        post.aux_map   = image_sampled_id(g, targets[T_AUX]);
        post.id_map    = image_sampled_id(g, targets[T_ID]);
        post.bloom_map = image_sub_sampled_id(g, SUB(bloom));

        bool need_shot = capture || (vui.video != NULL);
        Image outs[2] = { frame_image(g), targets[T_SHOT] };
        uint32_t out_n = 1u + (uint32_t)need_shot;
        FgImage fg_outs[2] = { FG_IMAGE_NIL, FG_IMAGE_NIL };
        for (uint32_t i = 0; i < out_n; ++i) {
            fg_outs[i] = (i == 0) ? fg_swapchain(fg, outs[0])
                                  : fg_import_ex(fg, outs[1], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, false);
            FG_PASS(fg, p, .name = "composite", .pipe = p_cmp, .colors = { rt_write(fg_outs[i]) },
                    .images = { tex(fg_col), tex(fg_aux), tex(fg_id), tex(fg_blm) }, .has_side_effects = true) {
                draw_push(p, post, 3, 1);
            }
        }
        if (draw_ui) {
            nk_ui_render(ui, fg, fg_outs[0]);
            if (need_shot && ((vui.video && vui.record_ui) || (capture && !headless)))
                nk_ui_render(ui, fg, fg_outs[1]);
        }
        fg_execute(fg, NULL);
        frame_end(g);

        if (vui.video) nk_video_ui_capture(&vui, targets[T_SHOT]);
        if (capture) {
            pixels = (uint8_t *)realloc(pixels, (size_t)info.width * info.height * 4u);
            Readback *rb = readback_image(g, SUB(targets[T_SHOT]), (DataSpan){ pixels, info.width * info.height * 4u });
            readback_ready(g, rb, true); readback_release(g, rb);
            stbi_write_png(shot_path, (int)info.width, (int)info.height, 4, pixels, (int)info.width * 4);
            log_info("wrote %s (%ux%u, mode=%s)", shot_path, info.width, info.height, MODE_NAMES[mode]);
        }
    }

    nk_video_ui_shutdown(&vui);
    gpu_wait_idle(g);
    free(pixels); free(mg);
    for (uint32_t i = 0; i < M_COUNT; ++i) mu_shape_free(&shapes[i]);
    nk_ui_destroy(ui); fg_destroy(fg); gpu_destroy(g); platform_destroy(win);
    return 0;
}
