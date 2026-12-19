#pragma once

/* lab_app.h — lightweight desktop Vulkan 1.3 runner for procedural/compute/
 * raymarch shader demos (demos 31–40 + voxel diorama).
 * Supports: orbit camera, optional compute ping-pong state, optional 4-mip
 * Karis bloom, Nuklear UI overlay, --shot PNG readback, and --record video. */

#include "../../mu_lib/mu/mu_macros.h"
#include "../../mu_lib/mu/mu_common.h"
#include "../../mu_lib/mu/mu_math.h"
#include "../../mu_lib/mu/mu_input.h"
#include "../../mu_lib/mu/mu_log.h"
#include "../../mu_lib/mu/mu_time.h"

#include "../platform.h"
#include "../fg.h"
#include "../nk_ui.h"
#include "../video.h"
#include "shaders_lab_post.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../external/glfw/deps/stb_image_write.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct LabPush {
    float    res[4];    /* x width, y height, z inv_w, w inv_h */
    float    time[4];   /* x time_s, y dt, z frame_idx, w mode */
    float    cam[4];    /* xyz eye, w orbit_rad */
    float    target[4]; /* xyz target, w dist */
    float    params[4]; /* user / audio params */
    float    extra[4];  /* x bloom_amt, y bloom_thresh, z exposure, w vignette */
    uint32_t tex0;
    uint32_t tex1;
    uint32_t samp_lin;
    uint32_t samp_near;
    uint32_t st_src;
    uint32_t st_dst;
    uint32_t st_w;
    uint32_t st_h;
    uint32_t flags;
    uint32_t pad0;
    uint32_t pad1;
    uint32_t pad2;
} LabPush;

typedef struct LabConfig {
    const char      *title;
    const ShaderBlob *frag_blob;
    const ShaderBlob *cs_init_blob; /* optional compute init kernel */
    const ShaderBlob *cs_step_blob; /* optional compute ping-pong step kernel */
    uint32_t         state_w;       /* 0 = no ping-pong state */
    uint32_t         state_h;
    uint32_t         state_wg;      /* workgroup size X/Y (default 8) */
    uint32_t         warmup_steps;  /* extra steps before frame 0 (for RD/trails) */
    uint32_t         steps_per_frame;
    uint32_t         shot_frames;   /* default headless frame count when --shot used */
    float            orbit_deg;
    float            elev_deg;
    float            distance;
    float            target_y;
    float            exposure;
    float            bloom_amt;
    float            bloom_thresh;
    float            vignette;
    float            params[4];
    void           (*tick)(float t_sec, float dt, uint32_t frame, LabPush *pc, void *user);
    void            *tick_user;
} LabConfig;

static inline int lab_run(int argc, char **argv, const LabConfig *cfg)
{
    const char *shot_path = NULL;
    VideoCli vcli = video_cli_defaults();
    int width = 1280, height = 720, frame_limit = 0, validate = 1;
    for (int a = 1; a < argc; ++a)
    {
        if (!strcmp(argv[a], "--shot") && a + 1 < argc) shot_path = argv[++a];
        else if (video_cli_parse(&vcli, argc, argv, &a)) {}
        else if (!strcmp(argv[a], "--width") && a + 1 < argc) width = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--height") && a + 1 < argc) height = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--frames") && a + 1 < argc) frame_limit = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--validate") && a + 1 < argc) validate = atoi(argv[++a]);
    }
    bool headless = shot_path != NULL || vcli.path != NULL;
    uint32_t def_shot = cfg->shot_frames ? cfg->shot_frames : 8u;
    if (vcli.path)
        frame_limit = (int)video_cli_frame_limit(&vcli, (uint32_t)frame_limit);
    else
        frame_limit = frame_limit ? frame_limit : (shot_path ? (int)def_shot : INT32_MAX);

    Gpu *g = gpu_create(&(GpuDesc){
        .name = cfg->title, .width = (uint32_t)width, .height = (uint32_t)height,
        .enable_validation = validate != 0,
        .vsync = true,
    });
    Platform *win = platform_create(&(PlatformDesc){
        .title = cfg->title, .width = (uint32_t)width, .height = (uint32_t)height,
        .headless = headless,
    });
    MuInputState *input = platform_input(win);
    if (!headless)
        gpu_set_surface(g, platform_create_surface(win, gpu_raw_instance(g)));

    ShaderId vs_scr  = shader_load_blob(g, &SH_LAB_POST_VS_LAB_SCREEN);
    ShaderId fs_main = shader_load_blob(g, cfg->frag_blob);
    ShaderId fs_pre  = shader_load_blob(g, &SH_LAB_POST_FS_LAB_BLOOM_PRE);
    ShaderId fs_dn   = shader_load_blob(g, &SH_LAB_POST_FS_LAB_BLOOM_DN);
    ShaderId fs_up   = shader_load_blob(g, &SH_LAB_POST_FS_LAB_BLOOM_UP);
    ShaderId fs_cmp  = shader_load_blob(g, &SH_LAB_POST_FS_LAB_COMPOSITE);

    Pipe p_main = pipe_create(g, &(PipeDesc){ .name = "lab main", .vertex = vs_scr, .fragment = fs_main });
    Pipe p_pre  = pipe_create(g, &(PipeDesc){ .name = "bloom pre", .vertex = vs_scr, .fragment = fs_pre });
    Pipe p_dn   = pipe_create(g, &(PipeDesc){ .name = "bloom dn", .vertex = vs_scr, .fragment = fs_dn });
    Pipe p_up   = pipe_create(g, &(PipeDesc){ .name = "bloom up", .vertex = vs_scr, .fragment = fs_up });
    Pipe p_cmp  = pipe_create(g, &(PipeDesc){ .name = "composite", .vertex = vs_scr, .fragment = fs_cmp });

    bool has_cs = (cfg->cs_step_blob != NULL && cfg->state_w > 0 && cfg->state_h > 0);
    Pipe p_init = {0}, p_step = {0};
    Image state[2] = { {0}, {0} };
    if (has_cs)
    {
        if (cfg->cs_init_blob)
            p_init = pipe_compute(g, shader_load_blob(g, cfg->cs_init_blob));
        p_step = pipe_compute(g, shader_load_blob(g, cfg->cs_step_blob));
        for (int i = 0; i < 2; ++i)
            state[i] = image_create(g, &(ImageDesc){
                .name = i ? "lab state B" : "lab state A",
                .width = cfg->state_w, .height = cfg->state_h,
                .format = FMT_RGBA16F,
                .usage = IMG_STORAGE | IMG_SAMPLED,
            });
    }

    Sampler linear  = sampler_linear_clamp(g);
    Sampler nearest = sampler_nearest_clamp(g);

    Image hdr_col = image_create(g, &(ImageDesc){
        .name = "lab hdr", .format = FMT_RGBA16F,
        .usage = IMG_ATTACH | IMG_SAMPLED,
    });
    Image bloom = image_create(g, &(ImageDesc){
        .name = "lab bloom", .frame_shift = 1, .mips = 4,
        .format = FMT_RGBA16F, .usage = IMG_ATTACH | IMG_SAMPLED,
    });
    Image shot_img = image_create(g, &(ImageDesc){
        .name = "lab shot", .format = FMT_RGBA8_UNORM,
        .usage = IMG_ATTACH | IMG_SAMPLED | IMG_XFER_SRC,
    });

    DrawState st_add = { .blend = BLEND_ADD, .write_mask = 0xffff };
    Fg *fg = fg_create(g);
    NkUi *ui = nk_ui_create(g, win);
    NkVideoUi vui;
    char default_vid[128];
    snprintf(default_vid, sizeof default_vid, "%s.mp4", cfg->title ? cfg->title : "lab");
    for (char *c = default_vid; *c; ++c)
        if (*c == ' ') *c = '_';
    nk_video_ui_init_from_cli(&vui, default_vid, &vcli);
    if (vcli.path)
    {
        vui.visible = vcli.include_ui;
        if (!nk_video_ui_toggle(&vui, g))
        {
            log_error("video start failed: %s", vui.status);
            nk_ui_destroy(ui);
            fg_destroy(fg);
            gpu_destroy(g);
            platform_destroy(win);
            return 1;
        }
    }

    uint8_t *pixels = NULL;
    float orbit = cfg->orbit_deg * (MU_PI / 180.0f);
    float elev  = cfg->elev_deg  * (MU_PI / 180.0f);
    float dist  = cfg->distance > 0.0f ? cfg->distance : 5.0f;
    float t_sec = 0.0f;
    bool  paused = false;
    bool  state_inited = false;
    uint32_t ping = 0;
    uint32_t wg = cfg->state_wg ? cfg->state_wg : 8u;
    uint32_t steps_pf = cfg->steps_per_frame ? cfg->steps_per_frame : 1u;

    for (int frame = 0; frame < frame_limit && platform_poll(win); ++frame)
    {
        bool ui_mouse = !headless && vui.visible && nk_ui_wants_mouse(ui);
        bool ui_kbd   = !headless && vui.visible && nk_ui_wants_keyboard(ui);
        if (!headless)
        {
            if (mu_input_key_pressed(input, MU_KEY_ESCAPE)) break;
            if (mu_input_key_pressed(input, MU_KEY_F1) || (!ui_kbd && mu_input_key_pressed(input, MU_KEY_TAB))) vui.visible = !vui.visible;
            if (mu_input_key_pressed(input, MU_KEY_F9)) nk_video_ui_toggle(&vui, g);
            if (!ui_kbd && mu_input_key_pressed(input, MU_KEY_SPACE)) paused = !paused;
            if (!ui_mouse && mu_input_mouse_down(input, MU_MOUSE_LEFT))
            {
                orbit -= input->mouse_dx * 0.006f;
                elev = MU_CLAMP(elev + input->mouse_dy * 0.006f, -1.2f, 1.35f);
            }
            if (!ui_mouse)
                dist = MU_CLAMP(dist - input->wheel_y * 0.6f, 1.2f, 40.0f);
            uint32_t ww = 0, wh = 0;
            platform_size(win, &ww, &wh);
            gpu_resize(g, ww, wh);
        }

        float step_dt = (headless || (vui.video && vui.fixed_dt)) ? (1.0f / (float)vui.fps) : (1.0f / 60.0f);
        if (!paused) t_sec += step_dt;

        bool draw_ui = vui.visible && (!headless || vcli.include_ui);
        if (draw_ui)
        {
            nk_ui_begin(ui, step_dt);
            nk_video_ui_window(ui, g, &vui);
        }

        if (!frame_begin(g)) { mu_sleep_ms(16); continue; }
        GpuInfo info = gpu_info(g);
        bool capture = (shot_path && frame == frame_limit - 1);

        LabPush pc = {0};
        pc.res[0] = (float)info.width;
        pc.res[1] = (float)info.height;
        pc.res[2] = 1.0f / (float)MU_MAX(info.width, 1u);
        pc.res[3] = 1.0f / (float)MU_MAX(info.height, 1u);
        pc.time[0] = t_sec;
        pc.time[1] = step_dt;
        pc.time[2] = (float)frame;
        pc.time[3] = 0.0f;
        pc.cam[0] = dist * cosf(elev) * sinf(orbit);
        pc.cam[1] = cfg->target_y + dist * sinf(elev);
        pc.cam[2] = dist * cosf(elev) * cosf(orbit);
        pc.cam[3] = orbit;
        pc.target[0] = 0.0f;
        pc.target[1] = cfg->target_y;
        pc.target[2] = 0.0f;
        pc.target[3] = dist;
        memcpy(pc.params, cfg->params, sizeof(pc.params));
        pc.extra[0] = cfg->bloom_amt;
        pc.extra[1] = cfg->bloom_thresh > 0.0f ? cfg->bloom_thresh : 0.85f;
        pc.extra[2] = cfg->exposure > 0.0f ? cfg->exposure : 1.0f;
        pc.extra[3] = cfg->vignette;
        pc.samp_lin = sampler_id(g, linear);
        pc.samp_near = sampler_id(g, nearest);
        pc.st_w = cfg->state_w;
        pc.st_h = cfg->state_h;

        if (cfg->tick)
            cfg->tick(t_sec, step_dt, (uint32_t)frame, &pc, cfg->tick_user);

        fg_begin(fg);
        FgImage fg_hdr = fg_import(fg, hdr_col);
        FgImage fg_blm = fg_import(fg, bloom);
        FgImage fg_st[2] = { FG_IMAGE_NIL, FG_IMAGE_NIL };

        if (has_cs)
        {
            VkImageLayout init_l = state_inited ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED;
            fg_st[0] = fg_import_ex(fg, state[0], init_l, VK_IMAGE_LAYOUT_GENERAL, false);
            fg_st[1] = fg_import_ex(fg, state[1], init_l, VK_IMAGE_LAYOUT_GENERAL, false);
            uint32_t gx = (cfg->state_w + wg - 1u) / wg;
            uint32_t gy = (cfg->state_h + wg - 1u) / wg;

            if (!state_inited && cfg->cs_init_blob)
            {
                pc.st_dst = image_storage_id(g, state[0]);
                FG_PASS(fg, p, .name = "cs init0", .pipe = p_init, .images = { img_w(fg_st[0]) }) {
                    dispatch_push(p, pc, gx, gy, 1);
                }
                pc.st_dst = image_storage_id(g, state[1]);
                FG_PASS(fg, p, .name = "cs init1", .pipe = p_init, .images = { img_w(fg_st[1]) }) {
                    dispatch_push(p, pc, gx, gy, 1);
                }
            }

            uint32_t nsteps = paused ? 0u : (state_inited ? steps_pf : (cfg->warmup_steps ? cfg->warmup_steps : steps_pf));
            for (uint32_t s = 0; s < nsteps; ++s)
            {
                uint32_t src = ping;
                uint32_t dst = ping ^ 1u;
                pc.st_src = image_storage_id(g, state[src]);
                pc.st_dst = image_storage_id(g, state[dst]);
                pc.time[3] = (float)s;
                FG_PASS(fg, p, .name = "cs step", .pipe = p_step,
                        .images = { img_r(fg_st[src]), img_w(fg_st[dst]) }) {
                    dispatch_push(p, pc, gx, gy, 1);
                }
                ping = dst;
            }
            state_inited = true;
            pc.tex0 = image_sampled_id(g, state[ping]);
            pc.tex1 = image_sampled_id(g, state[ping ^ 1u]);
            pc.st_src = image_storage_id(g, state[ping]);
            FG_PASS(fg, p, .name = "lab main", .pipe = p_main,
                    .colors = { rt_write(fg_hdr) },
                    .images = { tex(fg_st[ping]) }) {
                draw_push(p, pc, 3, 1);
            }
        }
        else
        {
            FG_PASS(fg, p, .name = "lab main", .pipe = p_main,
                    .colors = { rt_write(fg_hdr) }) {
                draw_push(p, pc, 3, 1);
            }
        }

        LabPush post = pc;
        for (uint32_t i = 0; i < 4; ++i)
        {
            ImageSub src = i ? SUB_MIP(bloom, i - 1, 1) : SUB(hdr_col);
            post.res[2] = 1.0f / (float)MU_MAX(info.width >> i, 1u);
            post.res[3] = 1.0f / (float)MU_MAX(info.height >> i, 1u);
            post.tex0 = image_sub_sampled_id(g, src);
            FG_PASS(fg, p, .name = i ? "bloom dn" : "bloom pre", .pipe = i ? p_dn : p_pre,
                    .width = MU_MAX(info.width >> (i + 1), 1u), .height = MU_MAX(info.height >> (i + 1), 1u),
                    .colors = { rt_mip(fg_blm, i, LOAD_DISCARD) },
                    .images = { tex_mip(i ? fg_blm : fg_hdr, i ? i - 1u : 0u, 1u) }) {
                draw_push(p, post, 3, 1);
            }
        }
        for (uint32_t i = 3; i > 0; --i)
        {
            post.res[2] = 1.0f / (float)MU_MAX(info.width >> (i + 1), 1u);
            post.res[3] = 1.0f / (float)MU_MAX(info.height >> (i + 1), 1u);
            post.tex0 = image_sub_sampled_id(g, SUB_MIP(bloom, i, 1));
            FG_PASS(fg, p, .name = "bloom up", .pipe = p_up, .state = st_add,
                    .width = MU_MAX(info.width >> i, 1u), .height = MU_MAX(info.height >> i, 1u),
                    .colors = { rt_mip(fg_blm, i - 1u, LOAD_KEEP) },
                    .images = { tex_mip(fg_blm, i, 1u) }) {
                draw_push(p, post, 3, 1);
            }
        }

        post.tex0 = image_sampled_id(g, hdr_col);
        post.tex1 = image_sub_sampled_id(g, SUB(bloom));
        bool need_shot = capture || (vui.video != NULL);
        Image outs[2] = { frame_image(g), shot_img };
        uint32_t out_n = 1u + (uint32_t)need_shot;
        FgImage fg_outs[2] = { FG_IMAGE_NIL, FG_IMAGE_NIL };
        for (uint32_t i = 0; i < out_n; ++i)
        {
            fg_outs[i] = (i == 0) ? fg_swapchain(fg, outs[0])
                                  : fg_import_ex(fg, outs[1], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, false);
            FG_PASS(fg, p, .name = "composite", .pipe = p_cmp,
                    .colors = { rt_write(fg_outs[i]) },
                    .images = { tex(fg_hdr), tex(fg_blm) },
                    .has_side_effects = true) {
                draw_push(p, post, 3, 1);
            }
        }
        if (draw_ui)
        {
            nk_ui_render(ui, fg, fg_outs[0]);
            if (need_shot && ((vui.video && vui.record_ui) || (capture && !headless)))
                nk_ui_render(ui, fg, fg_outs[1]);
        }

        if (!fg_execute(fg, NULL))
        {
            log_error("fg_execute failed: %s", gpu_error(g));
            break;
        }
        frame_end(g);

        if (vui.video)
            nk_video_ui_capture(&vui, shot_img);

        if (capture)
        {
            pixels = (uint8_t *)realloc(pixels, (size_t)info.width * info.height * 4u);
            Readback *rb = readback_image(g, SUB(shot_img), (DataSpan){ pixels, info.width * info.height * 4u });
            readback_ready(g, rb, true);
            readback_release(g, rb);
            stbi_write_png(shot_path, (int)info.width, (int)info.height, 4, pixels, (int)info.width * 4);
            log_info("wrote %s (%ux%u)", shot_path, info.width, info.height);
        }
    }

    nk_video_ui_shutdown(&vui);
    gpu_wait_idle(g);
    free(pixels);
    nk_ui_destroy(ui);
    fg_destroy(fg);
    gpu_destroy(g);
    platform_destroy(win);
    return 0;
}
