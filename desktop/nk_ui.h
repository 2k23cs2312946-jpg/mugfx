#ifndef MU_NK_UI_H
#define MU_NK_UI_H

/*
 * nk_ui.h — Nuklear immediate-mode UI overlay for mugfx (fg.h + vk.h + platform.h)
 *           plus a ready-to-use Video Recorder UI panel.
 */

#include "fg.h"
#include "nk_cfg.h"
#include "platform.h"
#include "video.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NkUi NkUi;

NkUi *nk_ui_create(Gpu *g, Platform *platform);
void  nk_ui_destroy(NkUi *ui);

/* Begins a Nuklear frame, feeding MuInputState + text input into ctx. */
struct nk_context *nk_ui_begin(NkUi *ui, float dt);

/* Renders the current frame's Nuklear draw list onto `target` (LOAD_KEEP).
 * Safe to call multiple times in one frame (e.g. swapchain + capture target). */
void nk_ui_render(NkUi *ui, Fg *fg, FgImage target);

bool nk_ui_wants_mouse(const NkUi *ui);
bool nk_ui_wants_keyboard(const NkUi *ui);
struct nk_context *nk_ui_ctx(NkUi *ui);

/* ---- Ready-made Video Recorder UI state & panel -------------------------- */

typedef struct NkVideoUi {
    Video   *video;
    char     path[256];
    int      fps;
    int      backend;      /* VideoBackend: 0=Auto, 1=Vulkan H264, 2=FFmpeg */
    int      crf;
    int      bitrate_kbps;
    int      max_seconds;  /* 0 = manual stop */
    bool     record_ui;    /* include Nuklear UI in recorded video (default true) */
    bool     fixed_dt;     /* lock step dt = 1/fps while recording (default true) */
    bool     visible;      /* panel visible (default false; toggle with Tab) */
    char     status[256];
    uint32_t last_frames;
    double   last_sec;
} NkVideoUi;

void nk_video_ui_init(NkVideoUi *vui, const char *default_path);
void nk_video_ui_init_from_cli(NkVideoUi *vui, const char *default_path, const VideoCli *cli);
void nk_video_ui_shutdown(NkVideoUi *vui);

/* Starts/stops recording cleanly (e.g. bind to F9). Returns true if active. */
bool nk_video_ui_toggle(NkVideoUi *vui, Gpu *g);

/* Draws a standalone "Video Recorder" Nuklear window when vui->visible is true. */
void nk_video_ui_window(NkUi *ui, Gpu *g, NkVideoUi *vui);

/* Draws the recorder widgets inside an already-open nk_begin() window. */
void nk_video_ui_widgets(NkUi *ui, Gpu *g, NkVideoUi *vui);

/* Captures one frame after frame_end(g) if recording is active, and stops when max_seconds is reached. */
void nk_video_ui_capture(NkVideoUi *vui, Image src_image);

#ifdef __cplusplus
}
#endif

#endif /* MU_NK_UI_H */
