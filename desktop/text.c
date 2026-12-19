#include "text.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wstrict-prototypes"
#pragma GCC diagnostic ignored "-Wmissing-prototypes"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#define STB_TRUETYPE_IMPLEMENTATION
#include "../third_party/kb/stb_truetype.h"
#pragma GCC diagnostic pop

#define TEXT_FIRST_CHAR  32u
#define TEXT_NUM_CHARS   95u /* ASCII 32..126 */
#define TEXT_SDF_PAD     6
#define TEXT_SDF_ONEDGE  128u

typedef struct GlyphMetric {
    float u0, v0, u1, v1;
    float xoff, yoff; /* normalized to bake scale = 1.0 (in atlas px) */
    float w, h;       /* glyph bitmap size in atlas px */
    float advance;    /* advance in atlas px */
} GlyphMetric;

typedef struct GlyphInst {
    float rect[4];  /* xy top-left px, zw size px */
    float uv[4];    /* xy uv0, zw uv1 */
    float color[4]; /* rgba */
    float extra[4]; /* x = px_size */
} GlyphInst;

typedef struct TextPush {
    uint64_t glyphs;
    float    screen_w;
    float    screen_h;
    uint32_t atlas_id;
    uint32_t sampler_id;
} TextPush;

struct TextRenderer {
    Image       atlas;
    Sampler     samp;
    Pipe        pipe;
    uint32_t    atlas_id;
    uint32_t    sampler_id;
    DrawState   state;

    float       bake_px;
    float       ascent;     /* atlas px above baseline */
    float       descent;    /* atlas px below baseline (negative) */
    float       line_gap;
    float       cap_height; /* atlas px height of 'H' */

    GlyphMetric metrics[TEXT_NUM_CHARS];
    float       kern[TEXT_NUM_CHARS * TEXT_NUM_CHARS];

    GlyphInst  *queue;
    uint32_t    count;
    uint32_t    cap;
};

static const char *const k_fallback_fonts[] = {
    "/usr/share/fonts/noto/NotoSans-Medium.ttf",
    "/usr/share/fonts/noto/NotoSans-Regular.ttf",
    "/usr/share/fonts/liberation/LiberationSans-Regular.ttf",
    "/usr/share/fonts/TTF/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
};

static uint8_t *read_file_bytes(const char *path, uint32_t *out_bytes) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz <= 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *out_bytes = (uint32_t)sz;
    return buf;
}

TextRenderer *text_create(Gpu *g, const TextDesc *desc) {
    TextDesc d = desc ? *desc : (TextDesc){0};
    float    bake_px   = d.atlas_px   > 0.0f ? d.atlas_px   : 48.0f;
    uint32_t atlas_sz  = d.atlas_size > 0u   ? d.atlas_size : 512u;
    uint32_t max_glyph = d.max_glyphs > 0u   ? d.max_glyphs : 4096u;
    const char *sh_path = d.shader_path ? d.shader_path : "shaders/text.slang";

    uint8_t *owned_ttf = NULL;
    const uint8_t *ttf_ptr = NULL;
    if (d.ttf_data && d.ttf_bytes > 0u) {
        ttf_ptr = (const uint8_t *)d.ttf_data;
    } else if (d.ttf_path) {
        uint32_t n = 0u;
        owned_ttf = read_file_bytes(d.ttf_path, &n);
        ttf_ptr = owned_ttf;
    } else {
        for (size_t i = 0u; i < sizeof(k_fallback_fonts) / sizeof(k_fallback_fonts[0]); ++i) {
            uint32_t n = 0u;
            owned_ttf = read_file_bytes(k_fallback_fonts[i], &n);
            if (owned_ttf) { ttf_ptr = owned_ttf; break; }
        }
    }
    if (!ttf_ptr) {
        fprintf(stderr, "text_create: no font found\n");
        return NULL;
    }

    stbtt_fontinfo info;
    if (!stbtt_InitFont(&info, ttf_ptr, stbtt_GetFontOffsetForIndex(ttf_ptr, 0))) {
        fprintf(stderr, "text_create: stbtt_InitFont failed\n");
        free(owned_ttf);
        return NULL;
    }

    TextRenderer *tr = (TextRenderer *)calloc(1, sizeof(TextRenderer));
    if (!tr) {
        free(owned_ttf);
        return NULL;
    }
    tr->bake_px = bake_px;
    tr->cap     = max_glyph;
    tr->queue   = (GlyphInst *)malloc(sizeof(GlyphInst) * max_glyph);
    if (!tr->queue) {
        free(tr);
        free(owned_ttf);
        return NULL;
    }

    uint8_t *atlas_pixels = (uint8_t *)calloc((size_t)atlas_sz * (size_t)atlas_sz, 1u);
    if (!atlas_pixels) {
        free(tr->queue);
        free(tr);
        free(owned_ttf);
        return NULL;
    }

    float scale = stbtt_ScaleForPixelHeight(&info, bake_px);
    int asc = 0, desc_i = 0, gap = 0;
    stbtt_GetFontVMetrics(&info, &asc, &desc_i, &gap);
    tr->ascent   = (float)asc * scale;
    tr->descent  = (float)desc_i * scale;
    tr->line_gap = (float)gap * scale;

    int hx0 = 0, hy0 = 0, hx1 = 0, hy1 = 0;
    stbtt_GetCodepointBitmapBox(&info, 'H', scale, scale, &hx0, &hy0, &hx1, &hy1);
    tr->cap_height = (float)(hy1 - hy0) > 1.0f ? (float)(hy1 - hy0) : tr->ascent * 0.72f;

    float pixel_dist_scale = (float)TEXT_SDF_ONEDGE / (float)TEXT_SDF_PAD;
    uint32_t pen_x = 2u, pen_y = 2u, row_h = 0u;
    float inv_sz = 1.0f / (float)atlas_sz;

    for (uint32_t i = 0u; i < TEXT_NUM_CHARS; ++i) {
        int cp = (int)(TEXT_FIRST_CHAR + i);
        int adv = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&info, cp, &adv, &lsb);

        int gw = 0, gh = 0, xoff = 0, yoff = 0;
        unsigned char *bmp = stbtt_GetCodepointSDF(
            &info, scale, cp, TEXT_SDF_PAD, (unsigned char)TEXT_SDF_ONEDGE,
            pixel_dist_scale, &gw, &gh, &xoff, &yoff);

        GlyphMetric *m = &tr->metrics[i];
        m->advance = (float)adv * scale;
        if (bmp && gw > 0 && gh > 0) {
            if (pen_x + (uint32_t)gw + 2u >= atlas_sz) {
                pen_x = 2u;
                pen_y += row_h + 2u;
                row_h = 0u;
            }
            if (pen_y + (uint32_t)gh + 2u < atlas_sz) {
                for (int r = 0; r < gh; ++r) {
                    memcpy(atlas_pixels + (size_t)(pen_y + (uint32_t)r) * atlas_sz + pen_x,
                           bmp + (size_t)r * (uint32_t)gw,
                           (size_t)gw);
                }
                m->u0 = (float)pen_x * inv_sz;
                m->v0 = (float)pen_y * inv_sz;
                m->u1 = (float)(pen_x + (uint32_t)gw) * inv_sz;
                m->v1 = (float)(pen_y + (uint32_t)gh) * inv_sz;
                m->w  = (float)gw;
                m->h  = (float)gh;
                m->xoff = (float)xoff;
                m->yoff = (float)yoff;
                pen_x += (uint32_t)gw + 2u;
                if ((uint32_t)gh > row_h) row_h = (uint32_t)gh;
            }
        }
        if (bmp) stbtt_FreeSDF(bmp, NULL);
    }

    for (uint32_t a = 0u; a < TEXT_NUM_CHARS; ++a) {
        for (uint32_t b = 0u; b < TEXT_NUM_CHARS; ++b) {
            int k = stbtt_GetCodepointKernAdvance(
                &info, (int)(TEXT_FIRST_CHAR + a), (int)(TEXT_FIRST_CHAR + b));
            tr->kern[a * TEXT_NUM_CHARS + b] = (float)k * scale;
        }
    }
    free(owned_ttf);

    tr->atlas = image_create(g, &(ImageDesc){
        .name   = "text_sdf_atlas",
        .format = FMT_R8_UNORM,
        .width  = atlas_sz,
        .height = atlas_sz,
        .usage  = IMG_SAMPLED | IMG_XFER_DST,
    });
    Upload *up = upload_begin(g);
    upload_image(up, SUB(tr->atlas), (DataSpan){ atlas_pixels, atlas_sz * atlas_sz });
    upload_end(g, up);
    free(atlas_pixels);

    tr->samp = sampler_linear_clamp(g);
    tr->atlas_id   = image_sampled_id(g, tr->atlas);
    tr->sampler_id = sampler_id(g, tr->samp);

    ShaderId vs = shader_load(g, &(ShaderDesc){
        .path = sh_path, .entry = "text_vs", .stage = STAGE_VERTEX,
    });
    ShaderId fs = shader_load(g, &(ShaderDesc){
        .path = sh_path, .entry = "text_fs", .stage = STAGE_FRAGMENT,
    });
    tr->pipe = pipe_create(g, &(PipeDesc){
        .name = "text_sdf", .vertex = vs, .fragment = fs,
    });
    tr->state = (DrawState){
        .samples = 1u, .blend = BLEND_ALPHA, .depth_compare = CMP_ALWAYS,
        .depth_write = 0u, .cull = CULL_NONE, .topology = TOPO_TRI, .write_mask = 0xffffu,
    };
    return tr;
}

void text_destroy(Gpu *g, TextRenderer *tr) {
    if (!tr) return;
    if (HANDLE_VALID(tr->pipe))  pipe_destroy(g, tr->pipe);
    if (HANDLE_VALID(tr->samp))  sampler_destroy(g, tr->samp);
    if (HANDLE_VALID(tr->atlas)) image_destroy(g, tr->atlas);
    free(tr->queue);
    free(tr);
}

float text_line_height(const TextRenderer *tr, float px_size) {
    if (!tr || tr->bake_px <= 0.0f) return px_size;
    return (tr->ascent - tr->descent + tr->line_gap) * (px_size / tr->bake_px);
}

float text_measure(const TextRenderer *tr, const char *s, float px_size) {
    if (!tr || !s || tr->bake_px <= 0.0f) return 0.0f;
    float sc = px_size / tr->bake_px;
    float x = 0.0f;
    int prev = -1;
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p) {
        if (*p < TEXT_FIRST_CHAR || *p >= TEXT_FIRST_CHAR + TEXT_NUM_CHARS) { prev = -1; continue; }
        uint32_t idx = (uint32_t)(*p - TEXT_FIRST_CHAR);
        if (prev >= 0) x += tr->kern[(uint32_t)prev * TEXT_NUM_CHARS + idx] * sc;
        x += tr->metrics[idx].advance * sc;
        prev = (int)idx;
    }
    return x;
}

void text_begin(TextRenderer *tr) {
    if (tr) tr->count = 0u;
}

void text_draw(TextRenderer *tr, float x, float y, float px_size, uint32_t rgb, float alpha, const char *s) {
    if (!tr || !s || tr->bake_px <= 0.0f) return;
    float sc = px_size / tr->bake_px;
    float cr = ((rgb >> 16) & 0xFFu) / 255.0f;
    float cg = ((rgb >>  8) & 0xFFu) / 255.0f;
    float cb = ( rgb        & 0xFFu) / 255.0f;

    float pen_x = x;
    float baseline = y + tr->ascent * sc;
    int prev = -1;

    for (const unsigned char *p = (const unsigned char *)s; *p; ++p) {
        if (*p == '\n') {
            pen_x = x;
            baseline += text_line_height(tr, px_size);
            prev = -1;
            continue;
        }
        if (*p < TEXT_FIRST_CHAR || *p >= TEXT_FIRST_CHAR + TEXT_NUM_CHARS) {
            prev = -1;
            continue;
        }
        uint32_t idx = (uint32_t)(*p - TEXT_FIRST_CHAR);
        if (prev >= 0) pen_x += tr->kern[(uint32_t)prev * TEXT_NUM_CHARS + idx] * sc;

        const GlyphMetric *m = &tr->metrics[idx];
        if (m->w > 0.0f && m->h > 0.0f && tr->count < tr->cap) {
            GlyphInst *q = &tr->queue[tr->count++];
            q->rect[0] = pen_x + m->xoff * sc;
            q->rect[1] = baseline + m->yoff * sc;
            q->rect[2] = m->w * sc;
            q->rect[3] = m->h * sc;
            q->uv[0]   = m->u0;
            q->uv[1]   = m->v0;
            q->uv[2]   = m->u1;
            q->uv[3]   = m->v1;
            q->color[0] = cr;
            q->color[1] = cg;
            q->color[2] = cb;
            q->color[3] = alpha;
            q->extra[0] = px_size;
            q->extra[1] = 0.0f;
            q->extra[2] = 0.0f;
            q->extra[3] = 0.0f;
        }
        pen_x += m->advance * sc;
        prev = (int)idx;
    }
}

void text_draw_center(TextRenderer *tr, float cx, float cy, float px_size, uint32_t rgb, float alpha, const char *s) {
    if (!tr || !s || tr->bake_px <= 0.0f) return;
    float sc = px_size / tr->bake_px;
    float w = text_measure(tr, s, px_size);
    /* Align visual cap-height center to cy */
    float top_y = cy + tr->cap_height * 0.5f * sc - tr->ascent * sc;
    text_draw(tr, cx - w * 0.5f, top_y, px_size, rgb, alpha, s);
}

void text_draw_right(TextRenderer *tr, float rx, float y, float px_size, uint32_t rgb, float alpha, const char *s) {
    if (!tr || !s) return;
    float w = text_measure(tr, s, px_size);
    text_draw(tr, rx - w, y, px_size, rgb, alpha, s);
}

void text_flush(TextRenderer *tr, Gpu *g, Pass *p, float screen_w, float screen_h) {
    if (!tr || tr->count == 0u) return;
    size_t bytes = (size_t)tr->count * sizeof(GlyphInst);
    Range r = arena_alloc(g, ARENA_TRANSIENT, bytes, 16u);
    void *dst = (uint8_t *)buffer_info(g, r.buffer).mapped + r.offset;
    memcpy(dst, tr->queue, bytes);

    TextPush pc = {
        .glyphs     = buffer_info(g, r.buffer).address + r.offset,
        .screen_w   = screen_w > 1.0f ? screen_w : 1.0f,
        .screen_h   = screen_h > 1.0f ? screen_h : 1.0f,
        .atlas_id   = tr->atlas_id,
        .sampler_id = tr->sampler_id,
    };
    bind_pipe(p, tr->pipe);
    set_state(p, tr->state);
    draw_push(p, pc, 6u, tr->count);
}
