/* nilo_toon_showcase.c — comprehensive showcase of desktop/toon_pipeline.h
 * reproducing and expanding ColinLeung-NiloCat/UnityURPToonLitShaderExample.
 *
 * Controls:
 *   Left-drag / Wheel : orbit & zoom camera
 *   Space             : pause/resume light & prop animation
 *   F1                : toggle full Nuklear toon inspector
 *   Tab               : toggle Video Recorder GUI
 *   F9                : toggle video recording
 *   1..6              : switch style preset (Nilo, Pastel, Comic, Golden, Cyber, Hull)
 *   CLI: --shot <png> --mode <nilo|pastel|comic|golden|cyber|hull> --frames <n> */

#include "../toon_pipeline.h"
#include "../platform.h"
#include "../nk_ui.h"
#include "../video.h"
#include "../../mu_lib/mu/mu_input.h"
#include "../../mu_lib/mu/mu_log.h"
#include "../../mu_lib/mu/mu_time.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../external/glfw/deps/stb_image_write.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum DemoMode {
    MODE_NILO = 0,
    MODE_PASTEL,
    MODE_COMIC,
    MODE_GOLDEN,
    MODE_CYBER,
    MODE_HULL,
    MODE_COUNT
} DemoMode;

static const char *MODE_NAMES[MODE_COUNT] = {
    "nilo", "pastel", "comic", "golden", "cyber", "hull"
};

typedef struct DemoEnv {
    float sun_dir[3];
    float sun_color[3];
    float sky_gi[3];
    float ground_gi[3];
    float sky_top[3];
    float sky_mid[3];
    float sky_hor[3];
    float add_boost;
} DemoEnv;

static void apply_mode(DemoMode mode, ToonSettings *st, DemoEnv *env)
{
    *st = toon_settings_default();
    *env = (DemoEnv){
        .sun_dir   = { 0.58f, 0.56f, 0.62f },
        .sun_color = { 1.08f, 1.02f, 0.92f },
        .sky_gi    = { 0.16f, 0.24f, 0.42f },
        .ground_gi = { 0.09f, 0.08f, 0.13f },
        .sky_top   = { 0.04f, 0.14f, 0.44f },
        .sky_mid   = { 0.16f, 0.34f, 0.62f },
        .sky_hor   = { 0.52f, 0.50f, 0.56f },
        .add_boost = 0.42f,
    };

    switch (mode)
    {
    case MODE_PASTEL:
        st->outline_mode = TOON_OUTLINE_HYBRID;
        st->outline_global_scale = 0.85f;
        st->screen_edge_opacity = 0.45f;
        st->screen_ink_color[0] = 0.16f; st->screen_ink_color[1] = 0.07f; st->screen_ink_color[2] = 0.10f;
        st->saturation = 0.94f; st->bloom_strength = 0.12f; st->paper_grain = 0.0f;
        st->split_tone_strength = 0.20f;
        st->split_shadow[0] = 0.58f; st->split_shadow[1] = 0.46f; st->split_shadow[2] = 0.64f;
        st->split_highlight[0] = 0.66f; st->split_highlight[1] = 0.54f; st->split_highlight[2] = 0.52f;
        env->sky_top[0] = 0.22f; env->sky_top[1] = 0.34f; env->sky_top[2] = 0.68f;
        env->sky_mid[0] = 0.58f; env->sky_mid[1] = 0.44f; env->sky_mid[2] = 0.64f;
        env->sky_hor[0] = 0.86f; env->sky_hor[1] = 0.62f; env->sky_hor[2] = 0.58f;
        break;
    case MODE_COMIC:
        st->outline_mode = TOON_OUTLINE_HYBRID;
        st->outline_global_scale = 1.35f;
        st->screen_edge_opacity = 0.85f;
        st->screen_edge_radius = 1.15f;
        st->halftone_strength = 0.14f;
        st->paper_grain = 0.0f;
        st->bloom_strength = 0.04f;
        st->saturation = 1.20f;
        st->exposure = 0.92f;
        env->sky_top[0] = 0.03f; env->sky_top[1] = 0.10f; env->sky_top[2] = 0.34f;
        env->sky_mid[0] = 0.14f; env->sky_mid[1] = 0.34f; env->sky_mid[2] = 0.56f;
        env->sky_hor[0] = 0.72f; env->sky_hor[1] = 0.60f; env->sky_hor[2] = 0.34f;
        break;
    case MODE_GOLDEN:
        st->outline_global_scale = 1.0f;
        st->screen_edge_opacity = 0.68f;
        st->bloom_strength = 0.22f; st->bloom_threshold = 0.92f;
        st->split_tone_strength = 0.28f;
        st->split_shadow[0] = 0.38f; st->split_shadow[1] = 0.32f; st->split_shadow[2] = 0.62f;
        st->split_highlight[0] = 0.74f; st->split_highlight[1] = 0.48f; st->split_highlight[2] = 0.28f;
        env->sun_dir[0] = 0.84f; env->sun_dir[1] = 0.28f; env->sun_dir[2] = 0.46f;
        env->sun_color[0] = 1.55f; env->sun_color[1] = 0.82f; env->sun_color[2] = 0.36f;
        env->sky_gi[0] = 0.26f; env->sky_gi[1] = 0.16f; env->sky_gi[2] = 0.34f;
        env->ground_gi[0] = 0.16f; env->ground_gi[1] = 0.07f; env->ground_gi[2] = 0.08f;
        env->sky_top[0] = 0.03f; env->sky_top[1] = 0.05f; env->sky_top[2] = 0.20f;
        env->sky_mid[0] = 0.34f; env->sky_mid[1] = 0.14f; env->sky_mid[2] = 0.18f;
        env->sky_hor[0] = 0.82f; env->sky_hor[1] = 0.32f; env->sky_hor[2] = 0.12f;
        st->fog_color[0] = 0.54f; st->fog_color[1] = 0.22f; st->fog_color[2] = 0.12f;
        st->fog_density = 0.014f;
        break;
    case MODE_CYBER:
        st->outline_mode = TOON_OUTLINE_HYBRID;
        st->outline_global_scale = 1.15f;
        st->screen_ink_color[0] = 0.01f; st->screen_ink_color[1] = 0.01f; st->screen_ink_color[2] = 0.04f;
        st->bloom_strength = 0.36f; st->bloom_threshold = 0.72f;
        st->saturation = 1.28f;
        env->sun_dir[0] = -0.35f; env->sun_dir[1] = 0.42f; env->sun_dir[2] = 0.84f;
        env->sun_color[0] = 0.24f; env->sun_color[1] = 0.34f; env->sun_color[2] = 0.78f;
        env->sky_gi[0] = 0.06f; env->sky_gi[1] = 0.08f; env->sky_gi[2] = 0.20f;
        env->ground_gi[0] = 0.10f; env->ground_gi[1] = 0.03f; env->ground_gi[2] = 0.14f;
        env->sky_top[0] = 0.008f; env->sky_top[1] = 0.012f; env->sky_top[2] = 0.045f;
        env->sky_mid[0] = 0.03f; env->sky_mid[1] = 0.02f; env->sky_mid[2] = 0.095f;
        env->sky_hor[0] = 0.16f; env->sky_hor[1] = 0.025f; env->sky_hor[2] = 0.18f;
        st->fog_color[0] = 0.04f; st->fog_color[1] = 0.018f; st->fog_color[2] = 0.08f;
        env->add_boost = 2.8f;
        break;
    case MODE_HULL:
        st->outline_mode = TOON_OUTLINE_INVERTED_HULL;
        st->outline_global_scale = 1.25f;
        st->screen_edge_opacity = 0.0f;
        st->paper_grain = 0.0f;
        break;
    case MODE_NILO:
    default:
        break;
    }
}

static void mk_model(mu_mat4 out, float px, float py, float pz, float rx, float ry, float rz, float sx, float sy, float sz)
{
    mu_mat4 t, mx, my, mz, rxy, r, s, tr;
    mu_mat4_translate(t, (mu_vec3){ px, py, pz });
    mu_mat4_rotate(mx, (mu_vec3){ 1, 0, 0 }, rx);
    mu_mat4_rotate(my, (mu_vec3){ 0, 1, 0 }, ry);
    mu_mat4_rotate(mz, (mu_vec3){ 0, 0, 1 }, rz);
    mu_mat4_mul(my, mx, rxy);
    mu_mat4_mul(rxy, mz, r);
    mu_mat4_scale(s, (mu_vec3){ sx, sy, sz });
    mu_mat4_mul(t, r, tr);
    mu_mat4_mul(tr, s, out);
}

static void add_obj(ToonObject *objs, uint32_t *n, ToonMeshGpu mesh, ToonMaterial mat,
                    float px, float py, float pz, float rx, float ry, float rz,
                    float sx, float sy, float sz, uint32_t oid, bool outline)
{
    ToonObject *o = &objs[(*n)++];
    memset(o, 0, sizeof(*o));
    o->mesh = mesh;
    mk_model(o->model, px, py, pz, rx, ry, rz, sx, sy, sz);
    o->mat = mat;
    o->face_fwd[0] = 0.0f; o->face_fwd[1] = 0.0f; o->face_fwd[2] = 1.0f;
    o->face_right[0] = 1.0f; o->face_right[1] = 0.0f; o->face_right[2] = 0.0f;
    o->outline_id = oid;
    o->cast_shadow = true;
    o->draw_outline = outline;
}

int main(int argc, char **argv)
{
    const char *shot_path = NULL;
    VideoCli vcli = video_cli_defaults();
    DemoMode mode = MODE_NILO;
    int width = 1280, height = 720, frame_limit = 0, validate = 1;
    for (int a = 1; a < argc; ++a)
    {
        if (!strcmp(argv[a], "--shot") && a + 1 < argc) shot_path = argv[++a];
        else if (!strcmp(argv[a], "--mode") && a + 1 < argc)
        {
            const char *mname = argv[++a];
            for (int m = 0; m < MODE_COUNT; ++m)
                if (!strcmp(mname, MODE_NAMES[m])) mode = (DemoMode)m;
        }
        else if (video_cli_parse(&vcli, argc, argv, &a)) {}
        else if (!strcmp(argv[a], "--width") && a + 1 < argc) width = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--height") && a + 1 < argc) height = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--frames") && a + 1 < argc) frame_limit = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--validate") && a + 1 < argc) validate = atoi(argv[++a]);
    }
    bool headless = shot_path != NULL || vcli.path != NULL;
    if (vcli.path) frame_limit = (int)video_cli_frame_limit(&vcli, (uint32_t)frame_limit);
    else frame_limit = frame_limit ? frame_limit : (shot_path ? 6 : INT32_MAX);

    ToonSettings st;
    DemoEnv env;
    apply_mode(mode, &st, &env);

    Gpu *g = gpu_create(&(GpuDesc){
        .name = "mugfx NiloCat Toon System", .width = (uint32_t)width, .height = (uint32_t)height,
        .enable_validation = validate != 0, .vsync = true,
    });
    Platform *win = platform_create(&(PlatformDesc){
        .title = "mugfx: NiloCat-grade Toon Rendering System", .width = (uint32_t)width, .height = (uint32_t)height,
        .headless = headless,
    });
    MuInputState *input = platform_input(win);
    if (!headless)
        gpu_set_surface(g, platform_create_surface(win, gpu_raw_instance(g)));

    enum {
        M_FLOOR, M_HEAD, M_HAIR_CAP, M_HAIR_LOCK, M_EYE, M_TORSO,
        M_PAULDRON, M_CROWN, M_PLINTH, M_CRYSTAL, M_ARCH, M_CANOPY,
        M_TRUNK, M_ORB, M_COUNT
    };
    mu_shape shapes[M_COUNT];
    shapes[M_FLOOR]    = mu_shape_disk(18.0f, 48, 4);
    shapes[M_HEAD]     = mu_shape_sphere(40, 28, 0.86f);
    shapes[M_HAIR_CAP] = mu_shape_sphere(40, 28, 0.94f);
    shapes[M_HAIR_LOCK]= mu_shape_teardrop(0.28f, 1.35f, 20, 12);
    shapes[M_EYE]      = mu_shape_sphere(20, 16, 0.145f);
    shapes[M_TORSO]    = mu_shape_rounded_cylinder(0.68f, 1.55f, 0.22f, 28, 4);
    shapes[M_PAULDRON] = mu_shape_sphere(28, 18, 0.48f);
    shapes[M_CROWN]    = mu_shape_torus(36, 16, 0.52f, 0.085f);
    shapes[M_PLINTH]   = mu_shape_rounded_box_extents(2.2f, 0.55f, 2.2f, 0.06f, 2);
    shapes[M_CRYSTAL]  = mu_shape_crystal(0.45f, 1.55f, 6, 0.12f);
    shapes[M_ARCH]     = mu_shape_arch(6.2f, 5.6f, 0.9f, 0.72f, 20);
    mu_shape_normals_crease(&shapes[M_ARCH], 0.55f);
    shapes[M_CANOPY]   = mu_shape_canopy(12, 1.15f, 404u);
    shapes[M_TRUNK]    = mu_shape_cylinder(16, 4, 0.24f, 1.9f);
    shapes[M_ORB]      = mu_shape_sphere(28, 20, 0.56f);

    size_t total = 0;
    for (int i = 0; i < M_COUNT; ++i) total += toon_shape_byte_size(&shapes[i]);
    Range geom_range = arena_alloc(g, ARENA_DEVICE, total, 16);
    Upload *up = upload_begin(g);
    size_t cursor = 0;
    ToonMeshGpu mg[M_COUNT];
    for (int i = 0; i < M_COUNT; ++i)
        mg[i] = toon_upload_shape(g, up, geom_range.buffer, &cursor, &shapes[i]);
    upload_end(g, up);
    for (int i = 0; i < M_COUNT; ++i) mu_shape_free(&shapes[i]);

    ToonPipeline *tp = toon_pipeline_create(g, &st);
    Image shot_img = image_create(g, &(ImageDesc){
        .name = "toon shot", .format = FMT_RGBA8_UNORM,
        .usage = IMG_ATTACH | IMG_SAMPLED | IMG_XFER_SRC,
    });
    Fg *fg = fg_create(g);
    NkUi *ui = nk_ui_create(g, win);
    NkVideoUi vui;
    nk_video_ui_init_from_cli(&vui, "nilo_toon_showcase.mp4", &vcli);
    if (vcli.path)
    {
        vui.visible = vcli.include_ui;
        if (!nk_video_ui_toggle(&vui, g))
        {
            log_error("video start failed: %s", vui.status);
            return 1;
        }
    }

    /* Interactive shader tweak knobs */
    float sun_yaw_deg = 42.0f;
    float global_soft = 0.045f;
    float global_mid  = 0.04f;
    float rim_scale   = 1.0f;
    float sss_scale   = 1.0f;

    float orbit = -14.0f * (MU_PI / 180.0f);
    float elev  =  10.0f * (MU_PI / 180.0f);
    float dist  =  10.8f;
    float t_sec =  0.0f;
    bool  paused = false;
    bool  show_inspector = !headless;
    bool  ui_drawn_prev = false;
    uint8_t *pixels = NULL;

    for (int frame = 0; frame < frame_limit && platform_poll(win); ++frame)
    {
        bool ui_mouse = !headless && ui_drawn_prev && nk_ui_wants_mouse(ui);
        bool ui_kbd   = !headless && ui_drawn_prev && nk_ui_wants_keyboard(ui);
        if (!headless)
        {
            if (mu_input_key_pressed(input, MU_KEY_ESCAPE)) break;
            if (mu_input_key_pressed(input, MU_KEY_F1)) show_inspector = !show_inspector;
            if (!ui_kbd && mu_input_key_pressed(input, MU_KEY_TAB)) vui.visible = !vui.visible;
            if (mu_input_key_pressed(input, MU_KEY_F9)) nk_video_ui_toggle(&vui, g);
            if (!ui_kbd && mu_input_key_pressed(input, MU_KEY_SPACE)) paused = !paused;
            for (int m = 0; m < MODE_COUNT; ++m)
                if (!ui_kbd && mu_input_key_pressed(input, (MuKey)(MU_KEY_1 + m)))
                {
                    mode = (DemoMode)m;
                    apply_mode(mode, &st, &env);
                }
            if (!ui_mouse && mu_input_mouse_down(input, MU_MOUSE_LEFT))
            {
                orbit -= input->mouse_dx * 0.006f;
                elev = MU_CLAMP(elev + input->mouse_dy * 0.006f, -0.05f, 1.15f);
            }
            if (!ui_mouse) dist = MU_CLAMP(dist - input->wheel_y * 0.8f, 3.2f, 24.0f);
            uint32_t ww = 0, wh = 0;
            platform_size(win, &ww, &wh);
            gpu_resize(g, ww, wh);
        }

        float step_dt = (headless || (vui.video && vui.fixed_dt)) ? (1.0f / (float)vui.fps) : (1.0f / 60.0f);
        if (!paused) t_sec += step_dt;

        bool draw_ui = (!headless && (show_inspector || vui.visible)) || (headless && vcli.include_ui);
        ui_drawn_prev = draw_ui;
        if (draw_ui)
        {
            nk_ui_begin(ui, step_dt);
            struct nk_context *ctx = nk_ui_ctx(ui);
            if (show_inspector && nk_begin(ctx, "NiloCat Toon Inspector (F1)", nk_rect(14, 14, 290, 470),
                         NK_WINDOW_BORDER | NK_WINDOW_MOVABLE | NK_WINDOW_TITLE | NK_WINDOW_SCALABLE))
            {
                nk_layout_row_dynamic(ctx, 22, 3);
                for (int m = 0; m < MODE_COUNT; ++m)
                    if (nk_button_label(ctx, MODE_NAMES[m]))
                    {
                        mode = (DemoMode)m;
                        apply_mode(mode, &st, &env);
                    }
                nk_layout_row_dynamic(ctx, 20, 1);
                nk_property_float(ctx, "Sun Yaw", -180.0f, &sun_yaw_deg, 180.0f, 2.0f, 1.0f);
                nk_property_float(ctx, "Cel Mid", -0.5f, &global_mid, 0.5f, 0.01f, 0.005f);
                nk_property_float(ctx, "Cel Soft", 0.005f, &global_soft, 0.35f, 0.005f, 0.002f);
                nk_property_float(ctx, "Rim Scale", 0.0f, &rim_scale, 2.5f, 0.05f, 0.02f);
                nk_property_float(ctx, "SSS Scale", 0.0f, &sss_scale, 2.5f, 0.05f, 0.02f);
                int om = (int)st.outline_mode;
                nk_layout_row_dynamic(ctx, 20, 2);
                if (nk_option_label(ctx, "Hybrid", om == TOON_OUTLINE_HYBRID)) st.outline_mode = TOON_OUTLINE_HYBRID;
                if (nk_option_label(ctx, "Hull Only", om == TOON_OUTLINE_INVERTED_HULL)) st.outline_mode = TOON_OUTLINE_INVERTED_HULL;
                if (nk_option_label(ctx, "Screen Only", om == TOON_OUTLINE_SCREEN_EDGE)) st.outline_mode = TOON_OUTLINE_SCREEN_EDGE;
                if (nk_option_label(ctx, "Off", om == TOON_OUTLINE_OFF)) st.outline_mode = TOON_OUTLINE_OFF;
                nk_layout_row_dynamic(ctx, 20, 1);
                nk_property_float(ctx, "Hull Width", 0.0f, &st.outline_global_scale, 3.0f, 0.05f, 0.02f);
                nk_property_float(ctx, "Screen Ink", 0.0f, &st.screen_edge_opacity, 1.0f, 0.02f, 0.01f);
                nk_property_float(ctx, "Halftone", 0.0f, &st.halftone_strength, 0.8f, 0.02f, 0.01f);
                nk_property_float(ctx, "Paper Tooth", 0.0f, &st.paper_grain, 0.1f, 0.005f, 0.002f);
                nk_property_float(ctx, "Bloom", 0.0f, &st.bloom_strength, 1.0f, 0.02f, 0.01f);
                nk_property_float(ctx, "Exposure", 0.3f, &st.exposure, 2.0f, 0.05f, 0.02f);
            }
            if (show_inspector) nk_end(ctx);
            nk_video_ui_window(ui, g, &vui);
        }

        if (!frame_begin(g)) { mu_sleep_ms(16); continue; }
        GpuInfo info = gpu_info(g);
        bool capture = (shot_path && frame == frame_limit - 1);

        mu_vec3 eye, target = { 0.0f, 2.05f, 0.0f }, up = { 0.0f, 1.0f, 0.0f };
        eye[0] = dist * cosf(elev) * sinf(orbit);
        eye[1] = target[1] + dist * sinf(elev);
        eye[2] = dist * cosf(elev) * cosf(orbit);

        mu_mat4 view, proj;
        mu_mat4_look_at(view, eye, target, up);
        mu_mat4_perspective_zo(proj, 42.0f * (MU_PI / 180.0f), (float)info.width / (float)info.height, 140.0f, 0.35f);

        float sun_d[3] = { env.sun_dir[0], env.sun_dir[1], env.sun_dir[2] };
        if (mode == MODE_NILO || mode == MODE_PASTEL || mode == MODE_COMIC || mode == MODE_HULL)
        {
            float rad = sun_yaw_deg * (MU_PI / 180.0f);
            sun_d[0] = sinf(rad) * 0.85f;
            sun_d[1] = 0.56f;
            sun_d[2] = cosf(rad) * 0.85f;
        }

        /* Prepare materials demonstrating every preset (true linear RGB) */
        ToonMaterial m_floor   = toon_material_preset(TOON_PRESET_CEL_CLOTH);
        m_floor.base_color[0]  = 0.26f; m_floor.base_color[1] = 0.27f; m_floor.base_color[2] = 0.30f;
        m_floor.shadow_tint[0] = 0.36f; m_floor.shadow_tint[1] = 0.42f; m_floor.shadow_tint[2] = 0.62f;
        m_floor.hatch_strength = (mode == MODE_COMIC) ? 0.18f : 0.0f;
        m_floor.outline_width  = 0.0f;
        m_floor.outline_screen_weight = 0.0f;
        m_floor.flags          = 0u;

        ToonMaterial m_face    = toon_material_preset(TOON_PRESET_ANIME_FACE);
        ToonMaterial m_skin    = toon_material_preset(TOON_PRESET_ANIME_SKIN);
        ToonMaterial m_hair    = toon_material_preset(TOON_PRESET_ANIME_HAIR);
        ToonMaterial m_cloth   = toon_material_preset(TOON_PRESET_CEL_CLOTH);
        ToonMaterial m_metal   = toon_material_preset(TOON_PRESET_METALLIC_ARMOR);
        ToonMaterial m_foliage = toon_material_preset(TOON_PRESET_FOLIAGE);
        ToonMaterial m_chibi   = toon_material_preset(TOON_PRESET_CHIBI_PLASTIC);
        ToonMaterial m_comic   = toon_material_preset(TOON_PRESET_INK_COMIC);

        ToonMaterial m_eye_w = toon_material_preset(TOON_PRESET_ANIME_SKIN);
        m_eye_w.base_color[0] = 0.96f; m_eye_w.base_color[1] = 0.96f; m_eye_w.base_color[2] = 1.0f;
        m_eye_w.flags = TOON_MAT_UNLIT;
        m_eye_w.outline_screen_weight = 0.0f;
        m_eye_w.z_offset = 0.030f; /* NiloZOffset: never clipped by face mesh */

        ToonMaterial m_eye_i = m_eye_w;
        m_eye_i.base_color[0] = 0.04f; m_eye_i.base_color[1] = 0.14f; m_eye_i.base_color[2] = 0.56f;
        m_eye_i.emission[0] = 0.04f; m_eye_i.emission[1] = 0.12f; m_eye_i.emission[2] = 0.36f;
        m_eye_i.z_offset = 0.046f;

        ToonMaterial m_stone = toon_material_preset(TOON_PRESET_CEL_CLOTH);
        m_stone.base_color[0] = 0.38f; m_stone.base_color[1] = 0.36f; m_stone.base_color[2] = 0.35f;
        m_stone.shadow_tint[0] = 0.32f; m_stone.shadow_tint[1] = 0.34f; m_stone.shadow_tint[2] = 0.52f;
        m_stone.hatch_strength = (mode == MODE_COMIC) ? 0.22f : 0.0f;

        ToonMaterial m_trunk = m_stone;
        m_trunk.base_color[0] = 0.18f; m_trunk.base_color[1] = 0.085f; m_trunk.base_color[2] = 0.045f;

        /* Apply live UI knobs */
        ToonMaterial *tweak[] = { &m_face, &m_skin, &m_hair, &m_cloth, &m_metal, &m_foliage, &m_chibi, &m_comic, &m_stone };
        for (size_t i = 0; i < sizeof(tweak) / sizeof(tweak[0]); ++i)
        {
            tweak[i]->cel_midpoint += (global_mid - 0.04f);
            tweak[i]->cel_softness = (mode == MODE_COMIC) ? 0.015f : global_soft;
            tweak[i]->rim_strength *= rim_scale;
            tweak[i]->sss_strength *= sss_scale;
        }

        ToonObject objs[32];
        uint32_t n = 0;
        uint32_t oid = 1u;

        /* Plaza & plinth (two_sided so ground always receives cast shadows) */
        add_obj(objs, &n, mg[M_FLOOR],  m_floor, 0.0f, 0.0f, 0.0f, 0,0,0, 1,1,1, oid++, false);
        objs[n - 1u].two_sided = true;
        objs[n - 1u].cast_shadow = false;
        add_obj(objs, &n, mg[M_PLINTH], m_stone, 0.0f, 0.28f, 0.0f, 0,0,0, 1,1,1, oid++, true);

        /* Hero Anime Bust seated cleanly on plinth (plinth top = y 0.55) */
        float bob = 0.03f * sinf(t_sec * 1.8f);
        add_obj(objs, &n, mg[M_TORSO],    m_cloth,  0.0f, 0.55f, 0.0f, 0,0,0, 1.04f, 0.92f, 0.88f, oid++, true);
        add_obj(objs, &n, mg[M_PAULDRON], m_metal, -0.86f, 1.72f, 0.0f, 0,0, 0.28f, 1.0f, 0.72f, 0.92f, oid++, true);
        add_obj(objs, &n, mg[M_PAULDRON], m_metal,  0.86f, 1.72f, 0.0f, 0,0,-0.28f, 1.0f, 0.72f, 0.92f, oid++, true);
        add_obj(objs, &n, mg[M_TORSO],    m_skin,   0.0f, 1.98f, 0.0f, 0,0,0, 0.34f, 0.34f, 0.34f, oid++, true);
        add_obj(objs, &n, mg[M_HEAD],     m_face,   0.0f, 2.74f + bob, 0.06f, 0,0,0, 0.96f, 1.04f, 0.94f, oid++, true);
        /* Hair crown lifted & pulled slightly back so eyes & bangs frame cleanly */
        add_obj(objs, &n, mg[M_HAIR_CAP],  m_hair,  0.0f, 3.04f + bob, -0.22f, -0.18f,0,0, 1.04f, 1.00f, 1.06f, oid++, true);
        add_obj(objs, &n, mg[M_HAIR_LOCK], m_hair, -0.78f, 2.30f + bob, 0.22f, 0.10f, 0, -0.14f, 0.88f, 1.08f, 0.85f, oid++, true);
        add_obj(objs, &n, mg[M_HAIR_LOCK], m_hair,  0.78f, 2.30f + bob, 0.22f, 0.10f, 0,  0.14f, 0.88f, 1.08f, 0.85f, oid++, true);
        add_obj(objs, &n, mg[M_HAIR_LOCK], m_hair,  0.0f,  3.78f + bob, 0.16f, 1.15f, 0,  0.18f, 0.48f, 0.65f, 0.48f, oid++, true);
        /* Metallic crescent halo/crown */
        add_obj(objs, &n, mg[M_CROWN], m_metal, 0.0f, 3.68f + bob, -0.18f, 0.35f, 0, 0, 1.05f, 1.05f, 1.05f, oid++, true);
        /* Eyes with NiloCat Z-offset layering */
        add_obj(objs, &n, mg[M_EYE], m_eye_w, -0.32f, 2.66f + bob, 0.77f, 0,0,0, 1.05f, 1.28f, 0.50f, oid++, false);
        add_obj(objs, &n, mg[M_EYE], m_eye_w,  0.32f, 2.66f + bob, 0.77f, 0,0,0, 1.05f, 1.28f, 0.50f, oid++, false);
        add_obj(objs, &n, mg[M_EYE], m_eye_i, -0.31f, 2.64f + bob, 0.82f, 0,0,0, 0.64f, 0.84f, 0.36f, oid++, false);
        add_obj(objs, &n, mg[M_EYE], m_eye_i,  0.31f, 2.64f + bob, 0.82f, 0,0,0, 0.64f, 0.84f, 0.36f, oid++, false);

        /* Surrounding showcase props proving smooth outlines, foliage SSS, halftone & chibi specular */
        add_obj(objs, &n, mg[M_ARCH],    m_stone,    0.0f,  0.0f, -2.85f, 0, 0, 0, 1.15f, 1.15f, 1.15f, oid++, true);
        add_obj(objs, &n, mg[M_CRYSTAL], m_metal,   -2.55f, 0.75f, 0.85f, 0.14f, 0.4f, -0.2f, 1.0f, 1.2f, 1.0f, oid++, true);
        add_obj(objs, &n, mg[M_CRYSTAL], m_chibi,   -2.15f, 0.48f, 1.45f, -0.18f, 1.2f, 0.25f, 0.72f, 0.82f, 0.72f, oid++, true);
        add_obj(objs, &n, mg[M_ORB],     m_chibi,    2.45f, 0.92f + 0.12f * sinf(t_sec * 2.1f), 0.75f, 0,0,0, 1,1,1, oid++, true);
        add_obj(objs, &n, mg[M_ORB],     m_comic,    2.15f, 0.56f, 2.05f, 0,0,0, 0.92f, 0.92f, 0.92f, oid++, true);
        /* Toon foliage trees */
        add_obj(objs, &n, mg[M_TRUNK],   m_trunk,   -4.4f, 0.95f, -2.2f, 0,0,0, 1,1,1, oid++, true);
        add_obj(objs, &n, mg[M_CANOPY],  m_foliage, -4.4f, 2.65f, -2.2f, 0, 0.2f, 0, 1.35f, 1.25f, 1.35f, oid++, true);
        add_obj(objs, &n, mg[M_TRUNK],   m_trunk,    4.3f, 0.95f, -1.8f, 0,0,0, 1,1,1, oid++, true);
        add_obj(objs, &n, mg[M_CANOPY],  m_foliage,  4.3f, 2.65f, -1.8f, 0, 1.4f, 0, 1.25f, 1.35f, 1.25f, oid++, true);

        /* 3 Orbiting colored point lights demonstrating quantized additional-light shading */
        ToonAddLight lights[3] = {
            { { 2.6f * cosf(t_sec * 0.9f), 2.1f, 2.6f * sinf(t_sec * 0.9f) + 0.8f }, 5.2f, { 0.25f, 0.85f, 1.0f }, 0.52f * env.add_boost },
            { { -2.8f, 2.2f + 0.4f * sinf(t_sec * 1.4f), 1.6f }, 4.8f, { 1.0f, 0.48f, 0.28f }, 0.48f * env.add_boost },
            { { 0.0f, 3.8f, -1.8f }, 5.5f, { 0.95f, 0.38f, 0.88f }, 0.38f * env.add_boost },
        };

        ToonFrameDesc fd = {
            .fov_deg = 42.0f, .near_p = 0.35f, .far_p = 140.0f, .time_s = t_sec,
            .shadow_reach = 9.5f,
            .add_lights = lights, .add_light_count = 3u,
            .objects = objs, .object_count = n,
            .geom_buffer = geom_range.buffer,
        };
        memcpy(fd.view, view, sizeof(mu_mat4));
        memcpy(fd.proj, proj, sizeof(mu_mat4));
        memcpy(fd.eye, eye, sizeof(mu_vec3));
        memcpy(fd.sun_dir, sun_d, sizeof(fd.sun_dir));
        memcpy(fd.sun_color, env.sun_color, sizeof(fd.sun_color));
        memcpy(fd.sky_gi, env.sky_gi, sizeof(fd.sky_gi));
        memcpy(fd.ground_gi, env.ground_gi, sizeof(fd.ground_gi));
        memcpy(fd.sky_top, env.sky_top, sizeof(fd.sky_top));
        memcpy(fd.sky_mid, env.sky_mid, sizeof(fd.sky_mid));
        memcpy(fd.sky_horizon, env.sky_hor, sizeof(fd.sky_horizon));

        fg_begin(fg);
        FgImage fg_pri = FG_IMAGE_NIL, fg_sh = FG_IMAGE_NIL;
        bool need_shot = capture || (vui.video != NULL);
        toon_pipeline_render(tp, fg, &st, &fd, frame_image(g),
                             need_shot ? shot_img : (Image){0}, &fg_pri, &fg_sh);
        if (draw_ui)
        {
            nk_ui_render(ui, fg, fg_pri);
            if (need_shot && ((vui.video && vui.record_ui) || (capture && !headless)))
                nk_ui_render(ui, fg, fg_sh);
        }
        if (!fg_execute(fg, NULL))
        {
            log_error("fg_execute failed: %s", gpu_error(g));
            break;
        }
        frame_end(g);

        if (vui.video) nk_video_ui_capture(&vui, shot_img);
        if (capture)
        {
            pixels = (uint8_t *)realloc(pixels, (size_t)info.width * info.height * 4u);
            Readback *rb = readback_image(g, SUB(shot_img), (DataSpan){ pixels, info.width * info.height * 4u });
            readback_ready(g, rb, true);
            readback_release(g, rb);
            stbi_write_png(shot_path, (int)info.width, (int)info.height, 4, pixels, (int)info.width * 4);
            log_info("wrote %s (%ux%u, mode=%s)", shot_path, info.width, info.height, MODE_NAMES[mode]);
        }
    }

    nk_video_ui_shutdown(&vui);
    gpu_wait_idle(g);
    free(pixels);
    toon_pipeline_destroy(tp);
    nk_ui_destroy(ui);
    fg_destroy(fg);
    gpu_destroy(g);
    platform_destroy(win);
    return 0;
}
