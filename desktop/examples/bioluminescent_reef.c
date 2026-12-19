/* bioluminescent_reef.c — Bioluminescent Deep-Sea Coral & Abyss showcase.
 * Standalone desktop demo using vk.h + fg.h + platform.h + mu_shapes.h + optics.slang.
 *
 * Controls:
 *   Left-drag / Wheel : orbit & zoom camera
 *   1..3              : switch mode (abyss, opal, thermal)
 *   Space             : pause/resume animation
 *   Tab               : toggle Video Recorder UI
 *   F9                : toggle video recording
 *   CLI: --shot <png> --mode <abyss|opal|thermal> --frames <n> */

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
#include "shaders_bioluminescent_reef.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../external/glfw/deps/stb_image_write.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum BioMode { MODE_ABYSS = 0, MODE_OPAL = 1, MODE_THERMAL = 2, MODE_COUNT = 3 } BioMode;
static const char *MODE_NAMES[MODE_COUNT] = { "abyss", "opal", "thermal" };

typedef struct {
    mu_mat4 model;
    mu_vec4 base;
    mu_vec4 shade;
    mu_vec4 extra;
} BioInstance;

typedef struct {
    mu_mat4  view_proj;
    mu_mat4  light_view_proj;
    mu_vec4  camera;
    mu_vec4  sun;
    mu_vec4  sun_color;
    mu_vec4  sky_color;
    mu_vec4  fog_params;
    uint64_t instances;
    uint32_t vertex_offset;
    uint32_t index_offset;
    uint32_t shadow_map;
    uint32_t shadow_sampler;
} BioScenePush;

typedef struct {
    mu_mat4 inv_view_proj;
    mu_vec4 camera;
    float   sun[4];
    mu_vec4 zenith;
    mu_vec4 mid_sky;
    mu_vec4 horizon;
    mu_vec4 mode_info;
} BioSkyPush;

typedef struct {
    mu_vec4  texel;
    mu_vec4  grade;
    uint32_t color_map;
    uint32_t aux_map;
    uint32_t bloom_map;
    uint32_t linear_sampler;
    float    bloom_threshold;
    float    dispersion;
    float    pad[2];
} BioPostPush;

typedef struct {
    uint32_t mesh;
    mu_vec3  pos;
    mu_vec3  rot;
    mu_vec3  scale;
    float    albedo[3];
    float    bio[3];
    uint8_t  mat_kind;
    float    phase;
    float    film_nm;
    float    bob_amp;
    bool     two_sided;
} BioObj;

/* Organic perforated coral reef arch SDF for mu_shape_from_sdf */
static float reef_arch_sdf(mu_vec3 p, void *user)
{
    (void)user;
    float rx = sqrtf(p[0] * p[0] * 0.55f + p[2] * p[2]);
    float ring = sqrtf((rx - 2.3f) * (rx - 2.3f) + (p[1] - 0.1f) * (p[1] - 0.1f)) - 0.95f;
    float base_pad = sqrtf(p[0] * p[0] * 0.25f + (p[1] + 0.8f) * (p[1] + 0.8f) * 2.2f + p[2] * p[2] * 0.45f) - 1.45f;
    float d = fminf(ring, base_pad);
    /* Gyroid coral pores carved along surface */
    float g = sinf(p[0] * 2.6f) * cosf(p[1] * 2.6f) + sinf(p[1] * 2.6f) * cosf(p[2] * 2.6f) + sinf(p[2] * 2.6f) * cosf(p[0] * 2.6f);
    return d - 0.16f * sinf(g * 1.4f);
}

static mu_shape make_tentacle(float len, float base_r, uint32_t seed)
{
    enum { N = 14 };
    mu_vec3 path[N];
    float   radii[N];
    for (int i = 0; i < N; ++i) {
        float t = (float)i / (float)(N - 1);
        float a = t * 4.5f + (float)seed * 0.8f;
        path[i][0] = 0.08f * sinf(a) * t;
        path[i][1] = -t * len;
        path[i][2] = 0.08f * cosf(a) * t;
        radii[i]   = base_r * (1.0f - 0.78f * t);
    }
    return mu_shape_tube_radii(path, N, base_r, radii, 8, 0, 1);
}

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

int main(int argc, char **argv)
{
    const char *shot_path = NULL;
    BioMode mode = MODE_ABYSS;
    VideoCli vcli = video_cli_defaults();
    int width = 1280, height = 720, msaa = 4, frame_limit = 0, validate = 1;
    for (int a = 1; a < argc; ++a)
    {
        if (!strcmp(argv[a], "--shot") && a + 1 < argc) shot_path = argv[++a];
        else if (!strcmp(argv[a], "--mode") && a + 1 < argc) {
            const char *m = argv[++a];
            for (int k = 0; k < MODE_COUNT; ++k) if (!strcmp(m, MODE_NAMES[k])) mode = (BioMode)k;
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
        .name = "bioluminescent_reef", .width = (uint32_t)width, .height = (uint32_t)height,
        .enable_validation = validate != 0, .vsync = true,
    });
    Platform *win = platform_create(&(PlatformDesc){
        .title = "Bioluminescent Deep-Sea Coral & Abyss", .width = (uint32_t)width, .height = (uint32_t)height,
        .headless = headless,
    });
    MuInputState *input = platform_input(win);
    if (!headless)
        gpu_set_surface(g, platform_create_surface(win, gpu_raw_instance(g)));

    enum {
        M_SEABED, M_CORAL_SDF, M_ROCK, M_SHELL, M_ANEMONE, M_BELL, M_TENTACLE, M_CRYSTAL, M_PEARL, M_COUNT
    };
    mu_shape shapes[M_COUNT];
    shapes[M_SEABED]    = mu_shape_disk(24.0f, 52, 10);
    shapes[M_CORAL_SDF] = mu_shape_from_sdf(reef_arch_sdf, NULL, (mu_vec3){ -4.2f, -1.6f, -2.5f }, (mu_vec3){ 4.2f, 2.2f, 2.5f }, 36, 0.0f);
    shapes[M_ROCK]      = mu_shape_facet_rock(2, 1.15f, 99u, 8);
    shapes[M_SHELL]     = mu_shape_seashell(18, 56, 3, 0.34f, 0.16f, 0.22f);
    static const mu_shape_superformula SF_ANEM = { .m1 = 7.0f, .n11 = 0.55f, .n12 = 1.6f, .n13 = 1.6f, .m2 = 7.0f, .n21 = 0.55f, .n22 = 1.6f, .n23 = 1.6f };
    static const mu_shape_superformula SF_BELL = { .m1 = 8.0f, .n11 = 1.4f,  .n12 = 0.85f,.n13 = 1.25f,.m2 = 4.0f, .n21 = 1.2f,  .n22 = 1.0f, .n23 = 1.0f };
    shapes[M_ANEMONE]   = mu_shape_supershape(&SF_ANEM, 36, 20, 0.65f);
    shapes[M_BELL]      = mu_shape_supershape(&SF_BELL, 32, 18, 0.82f);
    shapes[M_TENTACLE]  = make_tentacle(2.15f, 0.048f, 3u);
    shapes[M_CRYSTAL]   = mu_shape_crystal(0.32f, 1.45f, 6, 44u);
    shapes[M_PEARL]     = mu_shape_icosphere(2, 0.24f);

    for (uint32_t i = 0; i < M_COUNT; ++i)
        if (shapes[i].npoints > 0 && mu_vec3_length(shapes[i].verts[0].n) < 1e-5f)
            mu_shape_compute_normals(&shapes[i]);

    BioObj objs[64];
    uint32_t n = 0;
    /* Seabed & SDF coral karst bridge */
    objs[n++] = (BioObj){ M_SEABED,    {0,-0.02f,0}, {0,0,0}, {1,1,1}, {0.10f,0.16f,0.24f}, {0.02f,0.08f,0.14f}, 0, 0, 0, 0.0f, true };
    objs[n++] = (BioObj){ M_CORAL_SDF, {0, 0.95f,-0.5f}, {0, 0.15f, 0}, {1.15f,1.15f,1.15f}, {0.18f,0.24f,0.34f}, {0.08f,0.78f,0.92f}, 1, 0, 0, 0.0f, false };
    objs[n++] = (BioObj){ M_ROCK,      {-4.5f, 0.25f,-2.2f}, {0,0.4f,0}, {1.5f,1.0f,1.3f}, {0.12f,0.16f,0.22f}, {0.04f,0.20f,0.35f}, 0, 0, 0, 0.0f, false };
    objs[n++] = (BioObj){ M_ROCK,      { 4.6f, 0.22f,-2.0f}, {0,-0.6f,0},{1.4f,0.9f,1.2f}, {0.12f,0.16f,0.22f}, {0.04f,0.20f,0.35f}, 0, 0, 0, 0.0f, false };

    /* Nautilus shells & iridescent seabed pearls */
    objs[n++] = (BioObj){ M_SHELL, { -1.6f, 0.35f, 2.2f }, {-0.4f, 0.9f, 0.2f}, {1.25f,1.25f,1.25f}, {0.86f,0.78f,0.68f}, {0.2f,0.7f,0.8f}, 2, 0, 380.0f, 0.0f, true };
    objs[n++] = (BioObj){ M_SHELL, {  2.1f, 0.28f, 2.5f }, {-0.2f,-1.1f,-0.1f},{0.95f,0.95f,0.95f}, {0.90f,0.72f,0.76f}, {0.9f,0.3f,0.7f}, 2, 1.2f, 520.0f, 0.0f, true };
    objs[n++] = (BioObj){ M_PEARL, {  0.1f, 0.22f, 1.3f }, {0,0,0}, {1,1,1}, {0.92f,0.94f,0.98f}, {0.4f,0.9f,1.0f}, 2, 0, 440.0f, 0.0f, false };

    /* Glowing hydrothermal crystals */
    objs[n++] = (BioObj){ M_CRYSTAL, {-2.6f, 0.0f, 1.2f}, { 0.14f, 0.3f,-0.12f}, {1.0f,1.1f,1.0f}, {0.15f,0.65f,0.75f}, {0.18f,1.05f,0.92f}, 4, 0.3f, 220.0f, 0.0f, false };
    objs[n++] = (BioObj){ M_CRYSTAL, {-2.9f, 0.0f, 0.8f}, {-0.18f, 1.1f, 0.16f}, {0.7f,0.75f,0.7f}, {0.20f,0.70f,0.85f}, {0.22f,1.00f,0.95f}, 4, 1.0f, 240.0f, 0.0f, false };
    objs[n++] = (BioObj){ M_CRYSTAL, { 2.8f, 0.0f,-1.0f}, { 0.10f,-0.5f, 0.18f}, {1.1f,1.25f,1.1f}, {0.72f,0.22f,0.62f}, {1.05f,0.28f,0.86f}, 4, 1.7f, 280.0f, 0.0f, false };

    /* Sea anemones perched on reef */
    float ax[4] = { -1.9f, 1.7f, -0.7f, 3.0f };
    float ay[4] = {  1.25f, 1.35f, 0.45f, 0.65f };
    float az[4] = { -0.4f, -0.5f, 1.4f,  0.9f };
    for (int k = 0; k < 4; ++k) {
        objs[n++] = (BioObj){ M_ANEMONE, { ax[k], ay[k], az[k] }, {0, (float)k * 0.9f, 0}, {0.72f,0.58f,0.72f},
                              {0.25f,0.18f,0.42f},
                              { (k & 1) ? 0.15f : 1.05f, (k & 1) ? 1.10f : 0.34f, (k & 1) ? 0.85f : 0.78f },
                              1, (float)k * 1.3f, 360.0f, 0.0f, false };
    }

    /* 3 Floating bioluminescent jellyfish with trailing tentacles */
    mu_vec3 jpos[3] = { { -1.2f, 3.7f, 0.4f }, { 1.8f, 4.1f, -0.2f }, { 0.1f, 4.7f, 1.4f } };
    float   jrad[3] = { 0.92f, 0.72f, 0.62f };
    mu_vec3 jbio[3] = { {0.15f, 0.95f, 1.00f}, {0.96f, 0.28f, 0.85f}, {0.35f, 1.00f, 0.62f} };
    for (int j = 0; j < 3; ++j) {
        objs[n++] = (BioObj){ M_BELL, { jpos[j][0], jpos[j][1], jpos[j][2] }, {0, 0, 0},
                              { jrad[j], jrad[j] * 0.72f, jrad[j] }, {0.2f,0.4f,0.7f}, {jbio[j][0], jbio[j][1], jbio[j][2]}, 3, (float)j * 2.1f, 420.0f + j * 90.0f, 0.24f, true };
        for (int t = 0; t < 4; ++t) {
            float ta = (float)t * (MU_PI * 0.5f) + (float)j * 0.4f;
            float r = jrad[j] * 0.38f;
            objs[n++] = (BioObj){ M_TENTACLE, { jpos[j][0] + r * cosf(ta), jpos[j][1] - 0.12f, jpos[j][2] + r * sinf(ta) },
                                  {0, ta, 0}, {1.0f, jrad[j], 1.0f},
                                  {0.18f,0.28f,0.48f}, {jbio[j][0], jbio[j][1], jbio[j][2]}, 4, (float)j * 2.1f + (float)t * 0.7f, 10.0f, 0.24f, false };
        }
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

    ShaderId vs_sc  = shader_load_blob(g, &SH_BIOLUMINESCENT_REEF_VS_SCENE);
    ShaderId fs_sc  = shader_load_blob(g, &SH_BIOLUMINESCENT_REEF_FS_SCENE);
    ShaderId vs_sh  = shader_load_blob(g, &SH_BIOLUMINESCENT_REEF_VS_SHADOW);
    ShaderId vs_sky = shader_load_blob(g, &SH_BIOLUMINESCENT_REEF_VS_SKY);
    ShaderId fs_sky = shader_load_blob(g, &SH_BIOLUMINESCENT_REEF_FS_SKY);
    ShaderId vs_scr = shader_load_blob(g, &SH_BIOLUMINESCENT_REEF_VS_SCREEN);
    ShaderId fs_pre = shader_load_blob(g, &SH_BIOLUMINESCENT_REEF_FS_BLOOM_PRE);
    ShaderId fs_dn  = shader_load_blob(g, &SH_BIOLUMINESCENT_REEF_FS_BLOOM_DN);
    ShaderId fs_up  = shader_load_blob(g, &SH_BIOLUMINESCENT_REEF_FS_BLOOM_UP);
    ShaderId fs_cmp = shader_load_blob(g, &SH_BIOLUMINESCENT_REEF_FS_COMPOSITE);

    Pipe p_sc  = pipe_create(g, &(PipeDesc){ .name = "bio scene",  .vertex = vs_sc,  .fragment = fs_sc });
    Pipe p_sh  = pipe_create(g, &(PipeDesc){ .name = "bio shadow", .vertex = vs_sh });
    Pipe p_sky = pipe_create(g, &(PipeDesc){ .name = "bio sky",    .vertex = vs_sky, .fragment = fs_sky });
    Pipe p_pre = pipe_create(g, &(PipeDesc){ .name = "bio pre",    .vertex = vs_scr, .fragment = fs_pre });
    Pipe p_dn  = pipe_create(g, &(PipeDesc){ .name = "bio dn",     .vertex = vs_scr, .fragment = fs_dn });
    Pipe p_up  = pipe_create(g, &(PipeDesc){ .name = "bio up",     .vertex = vs_scr, .fragment = fs_up });
    Pipe p_cmp = pipe_create(g, &(PipeDesc){ .name = "bio comp",   .vertex = vs_scr, .fragment = fs_cmp });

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
    nk_video_ui_init_from_cli(&vui, "bioluminescent_reef.mp4", &vcli);
    if (vcli.path) {
        vui.visible = vcli.include_ui;
        if (!nk_video_ui_toggle(&vui, g)) { log_error("video start failed: %s", vui.status); return 1; }
    }

    uint8_t *pixels = NULL;
    float orbit = 0.25f, elev = 0.16f, dist = 10.8f, t_sec = 0.0f;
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
            if (!ui_kbd && mu_input_key_pressed(input, MU_KEY_1)) mode = MODE_ABYSS;
            if (!ui_kbd && mu_input_key_pressed(input, MU_KEY_2)) mode = MODE_OPAL;
            if (!ui_kbd && mu_input_key_pressed(input, MU_KEY_3)) mode = MODE_THERMAL;
            if (!ui_mouse && mu_input_mouse_down(input, MU_MOUSE_LEFT)) {
                orbit -= input->mouse_dx * 0.006f;
                elev = MU_CLAMP(elev + input->mouse_dy * 0.005f, 0.02f, 1.15f);
            }
            if (!ui_mouse) dist = MU_CLAMP(dist - input->wheel_y * 0.8f, 5.0f, 22.0f);
            uint32_t ww = 0, wh = 0; platform_size(win, &ww, &wh); gpu_resize(g, ww, wh);
        }
        float step_dt = (headless || (vui.video && vui.fixed_dt)) ? (1.0f / (float)vui.fps) : (1.0f / 60.0f);
        if (!paused) t_sec += step_dt;
        bool draw_ui = vui.visible && (!headless || vcli.include_ui);
        if (draw_ui) { nk_ui_begin(ui, step_dt); nk_video_ui_window(ui, g, &vui); }

        if (!frame_begin(g)) { mu_sleep_ms(16); continue; }
        GpuInfo info = gpu_info(g);

        bool capture = shot_path && (f == frame_limit - 1);
        mu_vec3 target = { 0.0f, 2.0f, 0.0f }, up = { 0.0f, 1.0f, 0.0f };
        mu_vec3 eye = { dist * cosf(elev) * sinf(orbit), target[1] + dist * sinf(elev), dist * cosf(elev) * cosf(orbit) };
        mu_mat4 view, proj, vp, inv_vp, lview, lproj, lvp;
        mu_mat4_look_at(view, eye, target, up);
        mu_mat4_perspective_zo(proj, 45.0f * (MU_PI / 180.0f), (float)info.width / (float)info.height, 160.0f, 0.4f);
        mu_mat4_mul(proj, view, vp); mu_mat4_inverse(vp, inv_vp);

        mu_vec3 sun_d = { 0.25f, 0.92f, 0.28f };
        mu_vec3_normalize(sun_d, sun_d);
        mu_vec3 light_eye = { sun_d[0] * 30.0f, sun_d[1] * 30.0f, sun_d[2] * 30.0f };
        mu_mat4_look_at(lview, light_eye, target, up);
        mu_mat4_ortho(lproj, -11.0f, 11.0f, -11.0f, 11.0f, 1.0f, 75.0f);
        for (int c = 0; c < 4; ++c) lproj[4 * c + 2] = 0.5f * lproj[4 * c + 2] + 0.5f * lproj[4 * c + 3];
        mu_mat4_mul(lproj, lview, lvp);

        Range inst_r = arena_alloc(g, ARENA_TRANSIENT, (size_t)n * sizeof(BioInstance), 16);
        BioInstance *insts = (BioInstance *)((uint8_t *)buffer_info(g, inst_r.buffer).mapped + inst_r.offset);
        uint64_t inst_addr = buffer_info(g, inst_r.buffer).address + inst_r.offset;
        for (uint32_t i = 0; i < n; ++i) {
            mu_vec3 pos = { objs[i].pos[0], objs[i].pos[1] + objs[i].bob_amp * sinf(t_sec * 1.6f + objs[i].phase), objs[i].pos[2] };
            make_model(insts[i].model, pos, objs[i].rot, objs[i].scale);
            mu_vec4_make(insts[i].base, objs[i].albedo[0], objs[i].albedo[1], objs[i].albedo[2], (float)objs[i].mat_kind);
            mu_vec4_make(insts[i].shade, objs[i].bio[0], objs[i].bio[1], objs[i].bio[2], 0.4f);
            mu_vec4_make(insts[i].extra, (float)(i + 1u), objs[i].phase, objs[i].film_nm, 0.0f);
        }

        BioScenePush sc_push;
        memcpy(sc_push.view_proj, vp, sizeof(mu_mat4));
        memcpy(sc_push.light_view_proj, lvp, sizeof(mu_mat4));
        mu_vec4_make(sc_push.camera, eye[0], eye[1], eye[2], t_sec);
        mu_vec4_make(sc_push.sun, sun_d[0], sun_d[1], sun_d[2], 22.0f / 2048.0f);
        if (mode == MODE_OPAL) {
            mu_vec4_make(sc_push.sun_color, 1.05f, 1.18f, 1.25f, 1.0f / 2048.0f);
            mu_vec4_make(sc_push.sky_color, 0.14f, 0.42f, 0.58f, (float)mode);
            mu_vec4_make(sc_push.fog_params, 0.09f, 0.28f, 0.42f, 0.036f);
        } else {
            mu_vec4_make(sc_push.sun_color, 0.45f, 0.85f, 1.12f, 1.0f / 2048.0f);
            mu_vec4_make(sc_push.sky_color, 0.04f, 0.18f, 0.34f, (float)mode);
            mu_vec4_make(sc_push.fog_params, 0.015f, 0.055f, 0.13f, 0.048f);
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
                sc_push.instances = inst_addr + i * sizeof(BioInstance);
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
                sc_push.instances = inst_addr + i * sizeof(BioInstance);
                sc_push.vertex_offset = (uint32_t)mg[objs[i].mesh].v.offset;
                sc_push.index_offset  = (uint32_t)mg[objs[i].mesh].idx.offset;
                set_state(p, objs[i].two_sided ? st_2sided : st_opaque);
                draw_idx_push(p, sc_push, mg[objs[i].mesh].count, 1);
            }
            BioSkyPush sk;
            memcpy(sk.inv_view_proj, inv_vp, sizeof(mu_mat4));
            mu_vec4_make(sk.camera, eye[0], eye[1], eye[2], t_sec);
            mu_vec4_make(sk.sun, sun_d[0], sun_d[1], sun_d[2], 0.0f);
            if (mode == MODE_OPAL) {
                mu_vec4_make(sk.zenith,  0.14f, 0.48f, 0.68f, 1);
                mu_vec4_make(sk.mid_sky, 0.08f, 0.28f, 0.45f, 1);
                mu_vec4_make(sk.horizon, 0.03f, 0.14f, 0.26f, 1);
            } else {
                mu_vec4_make(sk.zenith,  0.04f, 0.20f, 0.36f, 1);
                mu_vec4_make(sk.mid_sky, 0.02f, 0.08f, 0.18f, 1);
                mu_vec4_make(sk.horizon, 0.01f, 0.03f, 0.08f, 1);
            }
            mu_vec4_make(sk.mode_info, (float)mode, 0, 0, 0);
            bind_pipe(p, p_sky); set_state(p, st_sky);
            draw_push(p, sk, 3, 1);
        }

        BioPostPush post = {0};
        post.linear_sampler  = sampler_id(g, linear);
        post.bloom_threshold = 0.72f;
        post.dispersion      = 0.0045f;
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
        mu_vec4_make(post.grade, 1.15f, 0.48f, 1.18f, (float)mode);
        post.color_map = image_sampled_id(g, targets[T_COL]);
        post.aux_map   = image_sampled_id(g, targets[T_AUX]);
        post.bloom_map = image_sub_sampled_id(g, SUB(bloom));

        bool need_shot = capture || (vui.video != NULL);
        Image outs[2] = { frame_image(g), targets[T_SHOT] };
        uint32_t out_n = 1u + (uint32_t)need_shot;
        FgImage fg_outs[2] = { FG_IMAGE_NIL, FG_IMAGE_NIL };
        for (uint32_t i = 0; i < out_n; ++i) {
            fg_outs[i] = (i == 0) ? fg_swapchain(fg, outs[0])
                                  : fg_import_ex(fg, outs[1], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, false);
            FG_PASS(fg, p, .name = "composite", .pipe = p_cmp, .colors = { rt_write(fg_outs[i]) },
                    .images = { tex(fg_col), tex(fg_aux), tex(fg_blm) }, .has_side_effects = true) {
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
