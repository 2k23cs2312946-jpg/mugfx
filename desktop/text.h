#ifndef MU_DESKTOP_TEXT_H
#define MU_DESKTOP_TEXT_H

/* text.h — reusable SDF text renderer for desktop/vk.h (single R8 atlas +
 * bindless sampling + ARENA_TRANSIENT BDA instanced batch, zero per-frame
 * allocations). Uses the vendored third_party/kb/stb_truetype.h baker.
 *
 * Typical frame:
 *   text_begin(tr);
 *   text_draw(tr, 24, 20, 28, 0x2B303Au, 1.0f, "PATCH");
 *   text_draw_center(tr, cx, cy, 16, 0xFFFFFFu, 1.0f, "PLAY");
 *   // inside FG_PASS / GPU_GFX:
 *   text_flush(tr, g, pass, screen_w, screen_h);
 */

#include <stdint.h>
#include "vk.h"

typedef struct TextRenderer TextRenderer;

typedef struct TextDesc {
    const char *ttf_path;    /* TTF/OTF file path; NULL falls back to common system sans fonts */
    const void *ttf_data;    /* optional in-memory TTF/OTF bytes (overrides ttf_path if non-NULL) */
    uint32_t    ttf_bytes;
    const char *shader_path; /* NULL defaults to "shaders/text.slang" */
    float       atlas_px;    /* baked SDF pixel height (0 -> 48.0f) */
    uint32_t    atlas_size;  /* square R8 atlas dimension in px (0 -> 512u) */
    uint32_t    max_glyphs;  /* max queued glyph quads per frame (0 -> 4096u) */
} TextDesc;

TextRenderer *text_create(Gpu *g, const TextDesc *desc);
void          text_destroy(Gpu *g, TextRenderer *tr);

float         text_measure(const TextRenderer *tr, const char *s, float px_size);
float         text_line_height(const TextRenderer *tr, float px_size);

void          text_begin(TextRenderer *tr);
void          text_draw(TextRenderer *tr, float x, float y, float px_size, uint32_t rgb, float alpha, const char *s);
void          text_draw_center(TextRenderer *tr, float cx, float cy, float px_size, uint32_t rgb, float alpha, const char *s);
void          text_draw_right(TextRenderer *tr, float rx, float y, float px_size, uint32_t rgb, float alpha, const char *s);
void          text_flush(TextRenderer *tr, Gpu *g, Pass *p, float screen_w, float screen_h);

#endif
