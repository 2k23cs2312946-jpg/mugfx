#ifndef MU_VIDEO_H
#define MU_VIDEO_H

/*
 * video.h — desktop video recording helper for mugfx demos, examples, and games.
 *
 * Backends:
 *   - VIDEO_BACKEND_VULKAN: hardware H.264 encode via VK_KHR_video_encode_h264
 *     (+ GPU RGBA->NV12 compute + ffmpeg container muxing for .mp4/.mkv/.mov).
 *   - VIDEO_BACKEND_FFMPEG: async multi-slot GPU readback piped to ffmpeg
 *     (works on every Vulkan device including headless and llvmpipe).
 *   - VIDEO_BACKEND_AUTO: uses Vulkan H.264 when supported by the device/output
 *     container, otherwise falls back to FFmpeg pipe.
 */

#include "vk.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Video Video;

typedef enum VideoBackend {
    VIDEO_BACKEND_AUTO = 0,
    VIDEO_BACKEND_VULKAN,
    VIDEO_BACKEND_FFMPEG
} VideoBackend;

typedef struct VideoDesc {
    const char  *path;          /* output path (.mp4, .mkv, .mov, .webm, .gif, .h264) */
    uint32_t     width;         /* 0 = gpu_info(g).width */
    uint32_t     height;        /* 0 = gpu_info(g).height */
    uint32_t     fps;           /* 0 = 60 */
    uint32_t     crf;           /* 0 = 18 (FFmpeg) */
    uint32_t     bitrate_kbps;  /* 0 = 8000 (Vulkan H.264) */
    Format       format;        /* 0 = FMT_RGBA8_UNORM (or FMT_BGRA8_UNORM) */
    VideoBackend backend;       /* VIDEO_BACKEND_AUTO */
} VideoDesc;

/* Start a recording session. Returns NULL on failure (check out_err if non-NULL). */
Video *video_create(Gpu *g, const VideoDesc *desc, char *out_err, size_t out_err_bytes);

/* Flush pending async frames/streams, close file/muxer, and free resources. */
void video_destroy(Video *v);

/* Capture one frame from src_image (must have IMG_XFER_SRC, and IMG_SAMPLED for Vulkan backend).
 * Call after frame_end(g). Returns false if encoding/piping failed. */
bool video_capture_frame(Video *v, Image src_image);

bool        video_is_active(const Video *v);
bool        video_vulkan_supported(const Gpu *g);
const char *video_backend_name(const Video *v);
uint32_t    video_frame_count(const Video *v);
double      video_elapsed_sec(const Video *v);
const char *video_error(const Video *v);

/* Shared CLI helper so demos/examples/games expose uniform flags without duplicating parser code. */
typedef struct VideoCli {
    const char  *path;          /* --video <path> */
    uint32_t     fps;           /* --fps <N> */
    double       duration;      /* --duration <S> */
    uint32_t     crf;           /* --video-crf <N> */
    uint32_t     bitrate_kbps;  /* --video-bitrate <N> */
    VideoBackend backend;       /* --video-backend auto|vulkan|ffmpeg */
    bool         include_ui;    /* --video-ui 0|1 */
} VideoCli;

VideoCli    video_cli_defaults(void);
bool        video_cli_parse(VideoCli *cli, int argc, char **argv, int *index);
uint32_t    video_cli_frame_limit(const VideoCli *cli, uint32_t explicit_frames);
const char *video_cli_usage(void);

#ifdef __cplusplus
}
#endif

#endif /* MU_VIDEO_H */
