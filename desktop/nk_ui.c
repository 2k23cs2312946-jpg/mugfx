/*
 * nk_ui.c — Nuklear overlay renderer on desktop/fg.h + desktop/vk.h + desktop/platform.h.
 */

#include "../mu_lib/mu/mu_macros.h"
#include "../mu_lib/mu/mu_input.h"

#include "nk_ui.h"
#include "shaders/nuklear_spv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NK_VERT_ARENA_BYTES (512u * 1024u)
#define NK_IDX_ARENA_BYTES  (128u * 1024u)

typedef struct NkVertex {
    float    pos[2];
    float    uv[2];
    uint32_t col;
} NkVertex;

_Static_assert(sizeof(NkVertex) == 20, "NkVertex must match shaders/nuklear.slang");

typedef struct NkPush {
    uint64_t vertices;
    uint64_t indices;
    uint32_t index_base;
    uint32_t tex_id;
    uint32_t sampler_id;
    float    inv_w;
    float    inv_h;
} NkPush;

struct NkUi {
    Gpu                   *g;
    Platform              *platform;
    struct nk_context      ctx;
    struct nk_font_atlas   atlas;
    struct nk_buffer       cmds;
    struct nk_draw_null_texture null_tex;
    Image                  font_img;
    Sampler                sampler;
    ShaderId               vs;
    ShaderId               fs;
    Pipe                   pipe;
    DrawState              state;

    bool                   converted;
    uint64_t               verts_bda;
    uint64_t               indices_bda;
};

NkUi *nk_ui_create(Gpu *g, Platform *platform)
{
    NkUi *ui = (NkUi *)calloc(1, sizeof *ui);
    ui->g        = g;
    ui->platform = platform;

    nk_init_default(&ui->ctx, NULL);
    nk_buffer_init_default(&ui->cmds);

    nk_font_atlas_init_default(&ui->atlas);
    nk_font_atlas_begin(&ui->atlas);
    struct nk_font *font = nk_font_atlas_add_default(&ui->atlas, 15.0f, NULL);
    int w = 0, h = 0;
    const void *pixels = nk_font_atlas_bake(&ui->atlas, &w, &h, NK_FONT_ATLAS_RGBA32);
    ui->font_img = image_from_bytes(g, (uint32_t)w, (uint32_t)h, FMT_RGBA8_UNORM, pixels, (uint64_t)w * (uint64_t)h * 4u);
    nk_font_atlas_end(&ui->atlas, nk_handle_id((int)image_sampled_id(g, ui->font_img)), &ui->null_tex);
    if (font)
        nk_style_set_font(&ui->ctx, &font->handle);

    ui->sampler = sampler_linear_clamp(g);

    FILE *sh_f = fopen("shaders/nuklear.slang", "rb");
    if (sh_f)
    {
        fclose(sh_f);
        ui->vs = shader_load(g, &(ShaderDesc){ .path = "shaders/nuklear.slang", .entry = "vs_main", .stage = STAGE_VERTEX });
        ui->fs = shader_load(g, &(ShaderDesc){ .path = "shaders/nuklear.slang", .entry = "fs_main", .stage = STAGE_FRAGMENT });
    }
    else
    {
        ui->vs = shader_load(g, &(ShaderDesc){ .code = { NUKLEAR_VS_SPV, (uint32_t)sizeof NUKLEAR_VS_SPV }, .entry = "vs_main", .stage = STAGE_VERTEX });
        ui->fs = shader_load(g, &(ShaderDesc){ .code = { NUKLEAR_FS_SPV, (uint32_t)sizeof NUKLEAR_FS_SPV }, .entry = "fs_main", .stage = STAGE_FRAGMENT });
    }
    ui->pipe = pipe_graphics(g, ui->vs, ui->fs);
    ui->state = (DrawState){
        .samples       = SC_1,
        .blend         = BLEND_ALPHA,
        .depth_compare = CMP_ALWAYS,
        .depth_write   = 0,
        .cull          = CULL_NONE,
        .topology      = TOPO_TRI,
        .write_mask    = 0xffffu,
    };

    return ui;
}

void nk_ui_destroy(NkUi *ui)
{
    if (!ui)
        return;
    nk_font_atlas_clear(&ui->atlas);
    nk_buffer_free(&ui->cmds);
    nk_free(&ui->ctx);
    free(ui);
}

struct nk_context *nk_ui_begin(NkUi *ui, float dt)
{
    MuInputState *in = platform_input(ui->platform);
    nk_clear(&ui->ctx);
    ui->converted = false;
    ui->ctx.delta_time_seconds = dt > 0.0f ? dt : (1.0f / 60.0f);

    nk_input_begin(&ui->ctx);
    nk_input_motion(&ui->ctx, (int)in->mouse_x, (int)in->mouse_y);
    nk_input_button(&ui->ctx, NK_BUTTON_LEFT, (int)in->mouse_x, (int)in->mouse_y, mu_input_mouse_down(in, MU_MOUSE_LEFT));
    nk_input_button(&ui->ctx, NK_BUTTON_RIGHT, (int)in->mouse_x, (int)in->mouse_y, mu_input_mouse_down(in, MU_MOUSE_RIGHT));
    nk_input_button(&ui->ctx, NK_BUTTON_MIDDLE, (int)in->mouse_x, (int)in->mouse_y, mu_input_mouse_down(in, MU_MOUSE_MIDDLE));
    nk_input_scroll(&ui->ctx, nk_vec2(in->wheel_x, in->wheel_y));

    uint32_t cps[32];
    uint32_t n = platform_text_input(ui->platform, cps, 32u);
    for (uint32_t i = 0; i < n; ++i)
        nk_input_unicode(&ui->ctx, cps[i]);

    bool ctrl  = mu_input_key_down(in, MU_KEY_LEFT_CTRL) || mu_input_key_down(in, MU_KEY_RIGHT_CTRL);
    bool shift = mu_input_key_down(in, MU_KEY_LEFT_SHIFT) || mu_input_key_down(in, MU_KEY_RIGHT_SHIFT);
    nk_input_key(&ui->ctx, NK_KEY_SHIFT, shift);
    nk_input_key(&ui->ctx, NK_KEY_CTRL, ctrl);
    nk_input_key(&ui->ctx, NK_KEY_DEL, mu_input_key_down(in, MU_KEY_DELETE));
    nk_input_key(&ui->ctx, NK_KEY_ENTER, mu_input_key_down(in, MU_KEY_ENTER));
    nk_input_key(&ui->ctx, NK_KEY_TAB, mu_input_key_down(in, MU_KEY_TAB));
    nk_input_key(&ui->ctx, NK_KEY_BACKSPACE, mu_input_key_down(in, MU_KEY_BACKSPACE));
    nk_input_key(&ui->ctx, NK_KEY_UP, mu_input_key_down(in, MU_KEY_UP));
    nk_input_key(&ui->ctx, NK_KEY_DOWN, mu_input_key_down(in, MU_KEY_DOWN));
    nk_input_key(&ui->ctx, NK_KEY_LEFT, mu_input_key_down(in, MU_KEY_LEFT));
    nk_input_key(&ui->ctx, NK_KEY_RIGHT, mu_input_key_down(in, MU_KEY_RIGHT));
    nk_input_key(&ui->ctx, NK_KEY_TEXT_LINE_START, mu_input_key_down(in, MU_KEY_HOME));
    nk_input_key(&ui->ctx, NK_KEY_TEXT_LINE_END, mu_input_key_down(in, MU_KEY_END));
    nk_input_key(&ui->ctx, NK_KEY_TEXT_SELECT_ALL, ctrl && mu_input_key_pressed(in, MU_KEY_A));
    nk_input_key(&ui->ctx, NK_KEY_COPY, ctrl && mu_input_key_pressed(in, MU_KEY_C));
    nk_input_key(&ui->ctx, NK_KEY_PASTE, ctrl && mu_input_key_pressed(in, MU_KEY_V));
    nk_input_key(&ui->ctx, NK_KEY_CUT, ctrl && mu_input_key_pressed(in, MU_KEY_X));
    nk_input_end(&ui->ctx);

    return &ui->ctx;
}

static void nk_ui_prepare(NkUi *ui)
{
    if (ui->converted)
        return;

    static const struct nk_draw_vertex_layout_element VERT_LAYOUT[] = {
        { NK_VERTEX_POSITION, NK_FORMAT_FLOAT, NK_OFFSETOF(NkVertex, pos) },
        { NK_VERTEX_TEXCOORD, NK_FORMAT_FLOAT, NK_OFFSETOF(NkVertex, uv) },
        { NK_VERTEX_COLOR, NK_FORMAT_R8G8B8A8, NK_OFFSETOF(NkVertex, col) },
        { NK_VERTEX_LAYOUT_END }
    };

    Range vr = arena_alloc(ui->g, ARENA_TRANSIENT, NK_VERT_ARENA_BYTES, 16u);
    Range ir = arena_alloc(ui->g, ARENA_TRANSIENT, NK_IDX_ARENA_BYTES, 16u);
    BufferInfo vbi = buffer_info(ui->g, vr.buffer);
    BufferInfo ibi = buffer_info(ui->g, ir.buffer);
    void *vp = (uint8_t *)vbi.mapped + vr.offset;
    void *ip = (uint8_t *)ibi.mapped + ir.offset;
    memset(ip, 0, 16u);

    struct nk_buffer vbuf, ibuf;
    nk_buffer_init_fixed(&vbuf, vp, NK_VERT_ARENA_BYTES);
    nk_buffer_init_fixed(&ibuf, ip, NK_IDX_ARENA_BYTES);
    nk_buffer_clear(&ui->cmds);

    struct nk_convert_config cfg = {
        .vertex_layout        = VERT_LAYOUT,
        .vertex_size          = sizeof(NkVertex),
        .vertex_alignment     = 4u,
        .tex_null             = ui->null_tex,
        .circle_segment_count = 22u,
        .curve_segment_count  = 22u,
        .arc_segment_count    = 22u,
        .global_alpha         = 1.0f,
        .shape_AA             = NK_ANTI_ALIASING_ON,
        .line_AA              = NK_ANTI_ALIASING_ON,
    };
    nk_convert(&ui->ctx, &ui->cmds, &vbuf, &ibuf, &cfg);

    ui->verts_bda   = vbi.address + vr.offset;
    ui->indices_bda = ibi.address + ir.offset;
    ui->converted   = true;
}

void nk_ui_render(NkUi *ui, Fg *fg, FgImage target)
{
    nk_ui_prepare(ui);

    GpuInfo info = gpu_info(ui->g);
    if (!info.width || !info.height)
        return;

    FgImage  fg_font = fg_import(fg, ui->font_img);
    uint32_t samp_id = sampler_id(ui->g, ui->sampler);
    float    inv_w   = 1.0f / (float)info.width;
    float    inv_h   = 1.0f / (float)info.height;

    FG_PASS(fg, p, .name = "nuklear_ui", .pipe = ui->pipe, .state = ui->state,
            .colors = { rt_load(target) }, .images = { tex(fg_font) }, .has_side_effects = true)
    {
        const struct nk_draw_command *cmd;
        uint32_t idx_offset = 0u;
        nk_draw_foreach(cmd, &ui->ctx, &ui->cmds)
        {
            if (cmd->elem_count > 0u)
            {
                int32_t x0 = (int32_t)cmd->clip_rect.x;
                int32_t y0 = (int32_t)cmd->clip_rect.y;
                int32_t x1 = (int32_t)(cmd->clip_rect.x + cmd->clip_rect.w);
                int32_t y1 = (int32_t)(cmd->clip_rect.y + cmd->clip_rect.h);
                if (x0 < 0) x0 = 0;
                if (y0 < 0) y0 = 0;
                if (x1 > (int32_t)info.width)  x1 = (int32_t)info.width;
                if (y1 > (int32_t)info.height) y1 = (int32_t)info.height;
                if (x1 > x0 && y1 > y0)
                {
                    set_scissor(p, x0, y0, (uint32_t)(x1 - x0), (uint32_t)(y1 - y0));
                    NkPush push = {
                        .vertices   = ui->verts_bda,
                        .indices    = ui->indices_bda,
                        .index_base = idx_offset,
                        .tex_id     = (uint32_t)cmd->texture.id,
                        .sampler_id = samp_id,
                        .inv_w      = inv_w,
                        .inv_h      = inv_h,
                    };
                    draw_push(p, push, cmd->elem_count, 1u);
                }
            }
            idx_offset += cmd->elem_count;
        }
    }
}

bool nk_ui_wants_mouse(const NkUi *ui)
{
    return ui && nk_window_is_any_hovered((struct nk_context *)&ui->ctx);
}

bool nk_ui_wants_keyboard(const NkUi *ui)
{
    return ui && ui->ctx.active != NULL && nk_item_is_any_active((struct nk_context *)&ui->ctx);
}

struct nk_context *nk_ui_ctx(NkUi *ui)
{
    return &ui->ctx;
}

/* ============================================================================
 * Video Recorder UI panel
 * ==========================================================================*/

void nk_video_ui_init(NkVideoUi *vui, const char *default_path)
{
    memset(vui, 0, sizeof *vui);
    snprintf(vui->path, sizeof vui->path, "%s", (default_path && default_path[0]) ? default_path : "video.mp4");
    vui->fps          = 60;
    vui->backend      = VIDEO_BACKEND_AUTO;
    vui->crf          = 18;
    vui->bitrate_kbps = 8000;
    vui->record_ui    = true;
    vui->fixed_dt     = true;
    vui->visible      = true;
    snprintf(vui->status, sizeof vui->status, "Ready (F9: Rec/Stop, F1: UI)");
}

void nk_video_ui_init_from_cli(NkVideoUi *vui, const char *default_path, const VideoCli *cli)
{
    nk_video_ui_init(vui, (cli && cli->path && cli->path[0]) ? cli->path : default_path);
    if (!cli)
        return;
    if (cli->fps)          vui->fps          = (int)cli->fps;
    if (cli->crf)          vui->crf          = (int)cli->crf;
    if (cli->bitrate_kbps) vui->bitrate_kbps = (int)cli->bitrate_kbps;
    vui->backend = (int)cli->backend;
    if (cli->path)
        vui->record_ui = cli->include_ui;
}

void nk_video_ui_shutdown(NkVideoUi *vui)
{
    if (vui->video)
    {
        vui->last_frames = video_frame_count(vui->video);
        vui->last_sec    = video_elapsed_sec(vui->video);
        const char *err  = video_error(vui->video);
        char err_copy[128] = "";
        if (err && err[0])
            snprintf(err_copy, sizeof err_copy, "%s", err);
        video_destroy(vui->video);
        vui->video = NULL;
        if (err_copy[0])
            snprintf(vui->status, sizeof vui->status, "Error: %s", err_copy);
        else
            snprintf(vui->status, sizeof vui->status, "Saved %u frames (%.2fs) -> %.180s",
                     vui->last_frames, vui->last_sec, vui->path);
    }
}

bool nk_video_ui_toggle(NkVideoUi *vui, Gpu *g)
{
    if (vui->video)
    {
        nk_video_ui_shutdown(vui);
        return false;
    }

    char err[256] = "";
    vui->video = video_create(g, &(VideoDesc){
        .path         = vui->path,
        .fps          = (uint32_t)MU_CLAMP(vui->fps, 1, 240),
        .crf          = (uint32_t)MU_CLAMP(vui->crf, 0, 51),
        .bitrate_kbps = (uint32_t)MU_CLAMP(vui->bitrate_kbps, 100, 200000),
        .backend      = (VideoBackend)vui->backend,
    }, err, sizeof err);

    if (!vui->video)
    {
        snprintf(vui->status, sizeof vui->status, "Start failed: %s", err[0] ? err : "unknown error");
        return false;
    }
    snprintf(vui->status, sizeof vui->status, "Recording [%s] -> %.180s",
             video_backend_name(vui->video), vui->path);
    return true;
}

void nk_video_ui_widgets(NkUi *ui, Gpu *g, NkVideoUi *vui)
{
    struct nk_context *ctx       = &ui->ctx;
    bool               recording = vui->video != NULL;
    bool               vk_ok     = video_vulkan_supported(g);

    nk_layout_row_dynamic(ctx, 22, 1);
    nk_labelf(ctx, NK_TEXT_LEFT, "Vulkan Video H.264: %s", vk_ok ? "available" : "no (FFmpeg fallback)");

    nk_layout_row_begin(ctx, NK_DYNAMIC, 25, 2);
    nk_layout_row_push(ctx, 0.24f);
    nk_label(ctx, "Output:", NK_TEXT_LEFT);
    nk_layout_row_push(ctx, 0.76f);
    if (recording)
        nk_label(ctx, vui->path, NK_TEXT_LEFT);
    else
        nk_edit_string_zero_terminated(ctx, NK_EDIT_FIELD, vui->path, sizeof vui->path, nk_filter_default);
    nk_layout_row_end(ctx);

    static const char *BACKENDS[] = { "Auto", "Vulkan H264", "FFmpeg" };
    nk_layout_row_begin(ctx, NK_DYNAMIC, 25, 2);
    nk_layout_row_push(ctx, 0.30f);
    nk_label(ctx, "Backend:", NK_TEXT_LEFT);
    nk_layout_row_push(ctx, 0.70f);
    if (recording)
        nk_label(ctx, video_backend_name(vui->video), NK_TEXT_LEFT);
    else
        vui->backend = nk_combo(ctx, BACKENDS, 3, vui->backend, 24, nk_vec2(180, 100));
    nk_layout_row_end(ctx);

    nk_layout_row_dynamic(ctx, 24, 2);
    if (!recording)
    {
        nk_property_int(ctx, "FPS:", 1, &vui->fps, 240, 1, 1);
        nk_property_int(ctx, "Max s (0=inf):", 0, &vui->max_seconds, 600, 1, 1);
    }
    else
    {
        nk_labelf(ctx, NK_TEXT_LEFT, "Frames: %u", video_frame_count(vui->video));
        nk_labelf(ctx, NK_TEXT_LEFT, "Time: %.2f s", video_elapsed_sec(vui->video));
    }

    nk_layout_row_dynamic(ctx, 24, 2);
    if (!recording)
    {
        nk_property_int(ctx, "CRF (FFmpeg):", 0, &vui->crf, 51, 1, 1);
        nk_property_int(ctx, "kbps (Vk):", 500, &vui->bitrate_kbps, 100000, 500, 250);
    }

    nk_layout_row_dynamic(ctx, 22, 2);
    nk_bool rec_ui = vui->record_ui ? nk_true : nk_false;
    nk_checkbox_label(ctx, "Record UI", &rec_ui);
    vui->record_ui = rec_ui != nk_false;

    nk_bool fix_dt = vui->fixed_dt ? nk_true : nk_false;
    nk_checkbox_label(ctx, "Fixed 1/FPS dt", &fix_dt);
    vui->fixed_dt = fix_dt != nk_false;

    nk_layout_row_dynamic(ctx, 30, 1);
    if (recording)
    {
        if (nk_button_label(ctx, "Stop Recording (F9)"))
            nk_video_ui_toggle(vui, g);
    }
    else
    {
        if (nk_button_label(ctx, "Start Recording (F9)"))
            nk_video_ui_toggle(vui, g);
    }

    nk_layout_row_dynamic(ctx, 38, 1);
    nk_label_wrap(ctx, vui->status);
}

void nk_video_ui_window(NkUi *ui, Gpu *g, NkVideoUi *vui)
{
    if (!vui->visible)
        return;
    if (nk_begin(&ui->ctx, "Video Recorder", nk_rect(16, 16, 360, 295),
                 NK_WINDOW_BORDER | NK_WINDOW_MOVABLE | NK_WINDOW_MINIMIZABLE | NK_WINDOW_TITLE))
    {
        nk_video_ui_widgets(ui, g, vui);
    }
    nk_end(&ui->ctx);
}

void nk_video_ui_capture(NkVideoUi *vui, Image src_image)
{
    if (!vui->video)
        return;
    if (!video_capture_frame(vui->video, src_image))
    {
        nk_video_ui_shutdown(vui);
        return;
    }
    if (vui->max_seconds > 0 && video_frame_count(vui->video) >= (uint32_t)(vui->max_seconds * vui->fps))
        nk_video_ui_shutdown(vui);
}
