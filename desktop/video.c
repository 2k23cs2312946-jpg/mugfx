/*
 * video.c — VK_KHR_video_encode_h264 + async readback FFmpeg pipe fallback.
 */

#include "../mu_lib/mu/mu_macros.h" /* first: owns POSIX feature test */
#include "../mu_lib/mu/mu_common.h"

#include "external/volk/volk.h"

#define MU_ESCAPE
#include "video.h"
#include "shaders/video_nv12_spv.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define VIDEO_READBACK_SLOTS 3u
#define VIDEO_DPB_SLOTS      2u
#define VIDEO_BITSTREAM_BYTES (4u * 1024u * 1024u)

#define VK_CHECK(call)                                                                           \
    do {                                                                                         \
        VkResult r_ = (call);                                                                    \
        if (r_ != VK_SUCCESS) {                                                                  \
            snprintf(v->error, sizeof v->error, "Vulkan video error %d", (int)r_);               \
            return false;                                                                        \
        }                                                                                        \
    } while (0)

typedef struct ReadbackSlot {
    Readback *rb;
    uint8_t  *pixels;
    uint32_t  cap_bytes;
    uint32_t  img_w;
    uint32_t  img_h;
} ReadbackSlot;

typedef struct VkVideoState {
    VkDevice                       dev;
    VkPhysicalDevice               phys;
    uint32_t                       enc_family;
    VkQueue                        enc_queue;
    uint32_t                       padded_w;
    uint32_t                       padded_h;
    bool                           swap_rb;

    /* Compute RGBA -> NV12 staging in vk.h */
    ShaderId                       cs;
    Pipe                           pipe;
    Buffer                         nv12_buf;
    uint64_t                       y_bytes;
    uint64_t                       uv_bytes;

    /* Vulkan Video session & resources */
    VkVideoSessionKHR              session;
    VkVideoSessionParametersKHR    params;
    VkDeviceMemory                 session_mem[16];
    uint32_t                       session_mem_count;

    VkImage                        src_img;
    VkDeviceMemory                 src_mem;
    VkImageView                    src_view;

    VkImage                        dpb_imgs[VIDEO_DPB_SLOTS];
    VkDeviceMemory                 dpb_mems[VIDEO_DPB_SLOTS];
    VkImageView                    dpb_views[VIDEO_DPB_SLOTS];

    VkBuffer                       bs_buf;
    VkDeviceMemory                 bs_mem;
    void                          *bs_mapped;

    VkQueryPool                    query_pool;
    VkCommandPool                  cmd_pool;
    VkCommandBuffer                cmd;
    VkFence                        fence;

    /* Encoded SPS/PPS header bytes from driver */
    uint8_t                       *hdr_bytes;
    size_t                         hdr_size;
    uint32_t                       dpb_idx;
    uint32_t                       idr_period;
    bool                           src_initialized;
    bool                           dpb_initialized[VIDEO_DPB_SLOTS];
    bool                           session_reset;
} VkVideoState;

struct Video {
    Gpu          *g;
    VideoDesc     desc;
    VideoBackend  active_backend;
    uint32_t      width;
    uint32_t      height;
    uint32_t      fps;
    uint32_t      frames;
    bool          active;
    char          error[256];

    /* Child ffmpeg process (used by FFmpeg pipe OR for container muxing in Vulkan mode) */
    FILE         *pipe_fp;
    pid_t         pipe_pid;
    FILE         *raw_fp; /* direct .h264 output in Vulkan mode */

    /* FFmpeg async readback ring */
    ReadbackSlot  slots[VIDEO_READBACK_SLOTS];
    uint32_t      slot_idx;
    uint8_t      *frame_scratch;

    /* Vulkan H.264 encode state */
    VkVideoState  vk;
};

static bool has_ext_ci(const char *path, const char *ext)
{
    size_t plen = strlen(path);
    size_t elen = strlen(ext);
    if (plen < elen)
        return false;
    const char *p = path + plen - elen;
    for (size_t i = 0; i < elen; ++i)
    {
        char a = p[i];
        char b = ext[i];
        if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
        if (b >= 'A' && b <= 'Z') b += 'a' - 'A';
        if (a != b) return false;
    }
    return true;
}

static uint32_t find_mem_type(const VkPhysicalDeviceMemoryProperties *mp, uint32_t type_bits,
                              VkMemoryPropertyFlags req, VkMemoryPropertyFlags pref)
{
    VkMemoryPropertyFlags wanted[2] = { req | pref, req };
    for (int pass = 0; pass < 2; ++pass)
        for (uint32_t i = 0; i < mp->memoryTypeCount; ++i)
            if ((type_bits & (1u << i)) && (mp->memoryTypes[i].propertyFlags & wanted[pass]) == wanted[pass])
                return i;
    return UINT32_MAX;
}

static bool spawn_child_pipe(char *const argv[], FILE **out_fp, pid_t *out_pid, char *err, size_t err_cap)
{
    int fds[2];
    if (pipe(fds) != 0)
    {
        snprintf(err, err_cap, "pipe() failed: %s", strerror(errno));
        return false;
    }
    pid_t pid = fork();
    if (pid < 0)
    {
        close(fds[0]);
        close(fds[1]);
        snprintf(err, err_cap, "fork() failed: %s", strerror(errno));
        return false;
    }
    if (pid == 0)
    {
        dup2(fds[0], STDIN_FILENO);
        close(fds[0]);
        close(fds[1]);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(fds[0]);
    FILE *fp = fdopen(fds[1], "wb");
    if (!fp)
    {
        close(fds[1]);
        waitpid(pid, NULL, 0);
        snprintf(err, err_cap, "fdopen() failed: %s", strerror(errno));
        return false;
    }
    *out_fp  = fp;
    *out_pid = pid;
    return true;
}

static void close_child_pipe(Video *v)
{
    if (v->pipe_fp)
    {
        fflush(v->pipe_fp);
        fclose(v->pipe_fp);
        v->pipe_fp = NULL;
    }
    if (v->pipe_pid > 0)
    {
        int status = 0;
        waitpid(v->pipe_pid, &status, 0);
        if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        {
            if (!v->error[0])
                snprintf(v->error, sizeof v->error, "ffmpeg exited with status %d (is ffmpeg installed?)",
                         WIFEXITED(status) ? WEXITSTATUS(status) : -1);
        }
        v->pipe_pid = -1;
    }
    if (v->raw_fp)
    {
        fflush(v->raw_fp);
        fclose(v->raw_fp);
        v->raw_fp = NULL;
    }
}

/* ============================================================================
 * FFmpeg pipe backend
 * ==========================================================================*/

static bool ffmpeg_init(Video *v)
{
    char size_arg[32], fps_arg[16], crf_arg[16];
    const char *pix_fmt = (v->desc.format == FMT_BGRA8_UNORM || v->desc.format == FMT_BGRA8_SRGB) ? "bgra" : "rgba";
    uint32_t crf = v->desc.crf ? v->desc.crf : 18u;

    snprintf(size_arg, sizeof size_arg, "%ux%u", v->width, v->height);
    snprintf(fps_arg, sizeof fps_arg, "%u", v->fps);
    snprintf(crf_arg, sizeof crf_arg, "%u", crf);

    char *argv[28];
    int n = 0;
    argv[n++] = "ffmpeg";
    argv[n++] = "-y";
    argv[n++] = "-loglevel";
    argv[n++] = "error";
    argv[n++] = "-f";
    argv[n++] = "rawvideo";
    argv[n++] = "-pix_fmt";
    argv[n++] = (char *)pix_fmt;
    argv[n++] = "-s";
    argv[n++] = size_arg;
    argv[n++] = "-r";
    argv[n++] = fps_arg;
    argv[n++] = "-i";
    argv[n++] = "pipe:0";

    if (has_ext_ci(v->desc.path, ".webm"))
    {
        argv[n++] = "-c:v";
        argv[n++] = "libvpx-vp9";
        argv[n++] = "-crf";
        argv[n++] = crf_arg;
        argv[n++] = "-b:v";
        argv[n++] = "0";
        argv[n++] = "-pix_fmt";
        argv[n++] = "yuv420p";
    }
    else if (has_ext_ci(v->desc.path, ".gif"))
    {
        argv[n++] = "-vf";
        argv[n++] = "split[s0][s1];[s0]palettegen[p];[s1][p]paletteuse";
    }
    else if (has_ext_ci(v->desc.path, ".h264") || has_ext_ci(v->desc.path, ".264"))
    {
        argv[n++] = "-vf";
        argv[n++] = "pad=ceil(iw/2)*2:ceil(ih/2)*2";
        argv[n++] = "-c:v";
        argv[n++] = "libx264";
        argv[n++] = "-preset";
        argv[n++] = "fast";
        argv[n++] = "-crf";
        argv[n++] = crf_arg;
        argv[n++] = "-pix_fmt";
        argv[n++] = "yuv420p";
        argv[n++] = "-f";
        argv[n++] = "h264";
    }
    else
    {
        argv[n++] = "-vf";
        argv[n++] = "pad=ceil(iw/2)*2:ceil(ih/2)*2";
        argv[n++] = "-c:v";
        argv[n++] = "libx264";
        argv[n++] = "-preset";
        argv[n++] = "fast";
        argv[n++] = "-crf";
        argv[n++] = crf_arg;
        argv[n++] = "-pix_fmt";
        argv[n++] = "yuv420p";
        if (has_ext_ci(v->desc.path, ".mp4") || has_ext_ci(v->desc.path, ".mov"))
        {
            argv[n++] = "-movflags";
            argv[n++] = "+faststart";
        }
    }
    argv[n++] = (char *)v->desc.path;
    argv[n]   = NULL;

    return spawn_child_pipe(argv, &v->pipe_fp, &v->pipe_pid, v->error, sizeof v->error);
}

static bool ffmpeg_write_slot(Video *v, ReadbackSlot *s)
{
    if (!s->rb)
        return true;
    readback_ready(v->g, s->rb, true);
    readback_release(v->g, s->rb);
    s->rb = NULL;

    if (!v->pipe_fp || !v->active)
        return false;

    const uint8_t *out_ptr = s->pixels;
    uint32_t target_bytes  = v->width * v->height * 4u;
    if (s->img_w != v->width || s->img_h != v->height)
    {
        if (!v->frame_scratch)
            v->frame_scratch = (uint8_t *)malloc(target_bytes);
        if (!v->frame_scratch)
            return false;
        memset(v->frame_scratch, 0, target_bytes);
        uint32_t copy_w = MU_MIN(s->img_w, v->width);
        uint32_t copy_h = MU_MIN(s->img_h, v->height);
        for (uint32_t y = 0; y < copy_h; ++y)
            memcpy(v->frame_scratch + (size_t)y * v->width * 4u,
                   s->pixels + (size_t)y * s->img_w * 4u,
                   (size_t)copy_w * 4u);
        out_ptr = v->frame_scratch;
    }

    if (fwrite(out_ptr, 1, target_bytes, v->pipe_fp) != target_bytes)
    {
        snprintf(v->error, sizeof v->error, "ffmpeg pipe write failed");
        v->active = false;
        return false;
    }
    return true;
}

static bool ffmpeg_capture(Video *v, Image src_image)
{
    ReadbackSlot *s = &v->slots[v->slot_idx];
    if (s->rb && !ffmpeg_write_slot(v, s))
        return false;

    GpuInfo  info      = gpu_info(v->g);
    uint32_t img_w     = info.width;
    uint32_t img_h     = info.height;
    uint32_t need_size = img_w * img_h * 4u;
    if (need_size > s->cap_bytes)
    {
        uint8_t *np = (uint8_t *)realloc(s->pixels, need_size);
        if (!np)
        {
            snprintf(v->error, sizeof v->error, "out of memory for readback");
            return false;
        }
        s->pixels    = np;
        s->cap_bytes = need_size;
    }
    s->img_w    = img_w;
    s->img_h    = img_h;
    s->rb       = readback_image(v->g, SUB(src_image), (DataSpan){ s->pixels, need_size });
    v->slot_idx = (v->slot_idx + 1u) % VIDEO_READBACK_SLOTS;
    v->frames++;
    return true;
}

static void ffmpeg_shutdown(Video *v)
{
    for (uint32_t i = 0; i < VIDEO_READBACK_SLOTS; ++i)
    {
        uint32_t idx = (v->slot_idx + i) % VIDEO_READBACK_SLOTS;
        if (v->slots[idx].rb)
            ffmpeg_write_slot(v, &v->slots[idx]);
        free(v->slots[idx].pixels);
        v->slots[idx] = (ReadbackSlot){ 0 };
    }
    free(v->frame_scratch);
    v->frame_scratch = NULL;
    close_child_pipe(v);
}

/* ============================================================================
 * VK_KHR_video_encode_h264 backend
 * ==========================================================================*/

static bool vk_video_write_bytes(Video *v, const void *data, size_t size)
{
    FILE *dst = v->raw_fp ? v->raw_fp : v->pipe_fp;
    if (!dst || !size)
        return dst != NULL;
    if (fwrite(data, 1, size, dst) != size)
    {
        snprintf(v->error, sizeof v->error, "video bitstream write failed");
        v->active = false;
        return false;
    }
    return true;
}

static bool vk_video_alloc_image(VkVideoState *vs, const VkPhysicalDeviceMemoryProperties *mp,
                                 const VkVideoProfileListInfoKHR *prof_list,
                                 VkImageUsageFlags usage, VkImage *out_img, VkDeviceMemory *out_mem, VkImageView *out_view)
{
    VkImageCreateInfo ici = {
        .sType                 = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .pNext                 = prof_list,
        .imageType             = VK_IMAGE_TYPE_2D,
        .format                = VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
        .extent                = { vs->padded_w, vs->padded_h, 1u },
        .mipLevels             = 1u,
        .arrayLayers           = 1u,
        .samples               = VK_SAMPLE_COUNT_1_BIT,
        .tiling                = VK_IMAGE_TILING_OPTIMAL,
        .usage                 = usage,
        .sharingMode           = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout         = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    if (vkCreateImage(vs->dev, &ici, NULL, out_img) != VK_SUCCESS)
        return false;

    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vs->dev, *out_img, &req);
    uint32_t mt = find_mem_type(mp, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    if (mt == UINT32_MAX)
        return false;
    VkMemoryAllocateInfo mai = {
        .sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize  = req.size,
        .memoryTypeIndex = mt,
    };
    if (vkAllocateMemory(vs->dev, &mai, NULL, out_mem) != VK_SUCCESS)
        return false;
    if (vkBindImageMemory(vs->dev, *out_img, *out_mem, 0) != VK_SUCCESS)
        return false;

    VkImageViewCreateInfo ivci = {
        .sType            = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image            = *out_img,
        .viewType         = VK_IMAGE_VIEW_TYPE_2D,
        .format           = VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
        .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
    };
    return vkCreateImageView(vs->dev, &ivci, NULL, out_view) == VK_SUCCESS;
}

static void vk_video_cleanup(Video *v)
{
    VkVideoState *vs = &v->vk;
    if (!vs->dev)
        return;

    vkDeviceWaitIdle(vs->dev);

    if (vs->fence)      vkDestroyFence(vs->dev, vs->fence, NULL);
    if (vs->cmd_pool)   vkDestroyCommandPool(vs->dev, vs->cmd_pool, NULL);
    if (vs->query_pool) vkDestroyQueryPool(vs->dev, vs->query_pool, NULL);
    if (vs->bs_mapped)  vkUnmapMemory(vs->dev, vs->bs_mem);
    if (vs->bs_buf)     vkDestroyBuffer(vs->dev, vs->bs_buf, NULL);
    if (vs->bs_mem)     vkFreeMemory(vs->dev, vs->bs_mem, NULL);
    if (vs->src_view)   vkDestroyImageView(vs->dev, vs->src_view, NULL);
    if (vs->src_img)    vkDestroyImage(vs->dev, vs->src_img, NULL);
    if (vs->src_mem)    vkFreeMemory(vs->dev, vs->src_mem, NULL);
    for (uint32_t i = 0; i < VIDEO_DPB_SLOTS; ++i)
    {
        if (vs->dpb_views[i]) vkDestroyImageView(vs->dev, vs->dpb_views[i], NULL);
        if (vs->dpb_imgs[i])  vkDestroyImage(vs->dev, vs->dpb_imgs[i], NULL);
        if (vs->dpb_mems[i])  vkFreeMemory(vs->dev, vs->dpb_mems[i], NULL);
    }
    if (vs->params)  vkDestroyVideoSessionParametersKHR(vs->dev, vs->params, NULL);
    if (vs->session) vkDestroyVideoSessionKHR(vs->dev, vs->session, NULL);
    for (uint32_t i = 0; i < vs->session_mem_count; ++i)
        if (vs->session_mem[i])
            vkFreeMemory(vs->dev, vs->session_mem[i], NULL);

    if (HANDLE_VALID(vs->pipe))     pipe_destroy(v->g, vs->pipe);
    if (HANDLE_VALID(vs->nv12_buf)) buffer_destroy(v->g, vs->nv12_buf);
    free(vs->hdr_bytes);
    memset(vs, 0, sizeof *vs);
    close_child_pipe(v);
}

static bool vk_video_init(Video *v)
{
    if (!gpu_has_video_encode_h264(v->g))
    {
        snprintf(v->error, sizeof v->error, "VK_KHR_video_encode_h264 is not supported by this GPU/driver");
        return false;
    }
    if (has_ext_ci(v->desc.path, ".webm") || has_ext_ci(v->desc.path, ".gif"))
    {
        snprintf(v->error, sizeof v->error, "Vulkan H.264 backend outputs H.264 (.mp4/.mkv/.mov/.h264), not .webm/.gif");
        return false;
    }

    VkVideoState *vs = &v->vk;
    vs->dev        = gpu_raw_device(v->g);
    vs->phys       = gpu_raw_physical_device(v->g);
    vs->enc_family = gpu_video_encode_queue_family(v->g);
    vs->enc_queue  = gpu_video_encode_queue(v->g);
    vs->swap_rb    = (v->desc.format == FMT_BGRA8_UNORM || v->desc.format == FMT_BGRA8_SRGB);
    vs->idr_period = v->fps; /* 1 keyframe per second */

    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(vs->phys, &mp);

    VkVideoEncodeH264ProfileInfoKHR h264_profile = {
        .sType         = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_PROFILE_INFO_KHR,
        .stdProfileIdc = STD_VIDEO_H264_PROFILE_IDC_MAIN,
    };
    VkVideoEncodeUsageInfoKHR usage_info = {
        .sType             = VK_STRUCTURE_TYPE_VIDEO_ENCODE_USAGE_INFO_KHR,
        .pNext             = &h264_profile,
        .videoUsageHints   = VK_VIDEO_ENCODE_USAGE_RECORDING_BIT_KHR,
        .videoContentHints = VK_VIDEO_ENCODE_CONTENT_RENDERED_BIT_KHR,
        .tuningMode        = VK_VIDEO_ENCODE_TUNING_MODE_DEFAULT_KHR,
    };
    VkVideoProfileInfoKHR profile = {
        .sType               = VK_STRUCTURE_TYPE_VIDEO_PROFILE_INFO_KHR,
        .pNext               = &usage_info,
        .videoCodecOperation = VK_VIDEO_CODEC_OPERATION_ENCODE_H264_BIT_KHR,
        .chromaSubsampling   = VK_VIDEO_CHROMA_SUBSAMPLING_420_BIT_KHR,
        .lumaBitDepth        = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR,
        .chromaBitDepth      = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR,
    };
    VkVideoProfileListInfoKHR prof_list = {
        .sType        = VK_STRUCTURE_TYPE_VIDEO_PROFILE_LIST_INFO_KHR,
        .profileCount = 1u,
        .pProfiles    = &profile,
    };

    VkVideoEncodeH264CapabilitiesKHR h264_caps = { .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_CAPABILITIES_KHR };
    VkVideoEncodeCapabilitiesKHR     enc_caps  = { .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_CAPABILITIES_KHR, .pNext = &h264_caps };
    VkVideoCapabilitiesKHR           vid_caps  = { .sType = VK_STRUCTURE_TYPE_VIDEO_CAPABILITIES_KHR, .pNext = &enc_caps };
    if (vkGetPhysicalDeviceVideoCapabilitiesKHR(vs->phys, &profile, &vid_caps) != VK_SUCCESS)
    {
        snprintf(v->error, sizeof v->error, "vkGetPhysicalDeviceVideoCapabilitiesKHR failed for H.264 Main");
        goto fail;
    }

    uint32_t gran_w = MU_MAX(vid_caps.pictureAccessGranularity.width, 16u);
    uint32_t gran_h = MU_MAX(vid_caps.pictureAccessGranularity.height, 16u);
    vs->padded_w    = (v->width + gran_w - 1u) & ~(gran_w - 1u);
    vs->padded_h    = (v->height + gran_h - 1u) & ~(gran_h - 1u);
    if (vs->padded_w < vid_caps.minCodedExtent.width || vs->padded_h < vid_caps.minCodedExtent.height
        || vs->padded_w > vid_caps.maxCodedExtent.width || vs->padded_h > vid_caps.maxCodedExtent.height)
    {
        snprintf(v->error, sizeof v->error, "video dimensions %ux%u outside Vulkan Video limits", vs->padded_w, vs->padded_h);
        goto fail;
    }

    VkExtensionProperties std_ver = {
        .extensionName = VK_STD_VULKAN_VIDEO_CODEC_H264_ENCODE_EXTENSION_NAME,
        .specVersion   = VK_STD_VULKAN_VIDEO_CODEC_H264_ENCODE_API_VERSION_1_0_0,
    };
    VkVideoEncodeH264SessionCreateInfoKHR h264_sci = {
        .sType          = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_SESSION_CREATE_INFO_KHR,
        .useMaxLevelIdc = VK_FALSE,
    };
    VkVideoSessionCreateInfoKHR sci = {
        .sType                      = VK_STRUCTURE_TYPE_VIDEO_SESSION_CREATE_INFO_KHR,
        .pNext                      = &h264_sci,
        .queueFamilyIndex           = vs->enc_family,
        .pVideoProfile              = &profile,
        .pictureFormat              = VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
        .maxCodedExtent             = { vs->padded_w, vs->padded_h },
        .referencePictureFormat     = VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
        .maxDpbSlots                = VIDEO_DPB_SLOTS,
        .maxActiveReferencePictures = 1u,
        .pStdHeaderVersion          = &std_ver,
    };
    if (vkCreateVideoSessionKHR(vs->dev, &sci, NULL, &vs->session) != VK_SUCCESS)
    {
        snprintf(v->error, sizeof v->error, "vkCreateVideoSessionKHR failed");
        goto fail;
    }

    uint32_t mem_req_n = 16u;
    VkVideoSessionMemoryRequirementsKHR mem_reqs[16];
    for (uint32_t i = 0; i < 16u; ++i)
        mem_reqs[i] = (VkVideoSessionMemoryRequirementsKHR){ .sType = VK_STRUCTURE_TYPE_VIDEO_SESSION_MEMORY_REQUIREMENTS_KHR };
    if (vkGetVideoSessionMemoryRequirementsKHR(vs->dev, vs->session, &mem_req_n, mem_reqs) != VK_SUCCESS)
    {
        snprintf(v->error, sizeof v->error, "vkGetVideoSessionMemoryRequirementsKHR failed");
        goto fail;
    }
    VkBindVideoSessionMemoryInfoKHR binds[16];
    for (uint32_t i = 0; i < mem_req_n; ++i)
    {
        uint32_t mt = find_mem_type(&mp, mem_reqs[i].memoryRequirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
        if (mt == UINT32_MAX)
            mt = find_mem_type(&mp, mem_reqs[i].memoryRequirements.memoryTypeBits, 0, 0);
        if (mt == UINT32_MAX)
        {
            snprintf(v->error, sizeof v->error, "no memory type for Vulkan video session");
            goto fail;
        }
        VkMemoryAllocateInfo mai = {
            .sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize  = mem_reqs[i].memoryRequirements.size,
            .memoryTypeIndex = mt,
        };
        if (vkAllocateMemory(vs->dev, &mai, NULL, &vs->session_mem[i]) != VK_SUCCESS)
            goto fail;
        vs->session_mem_count++;
        binds[i] = (VkBindVideoSessionMemoryInfoKHR){
            .sType           = VK_STRUCTURE_TYPE_BIND_VIDEO_SESSION_MEMORY_INFO_KHR,
            .memoryBindIndex = mem_reqs[i].memoryBindIndex,
            .memory          = vs->session_mem[i],
            .memoryOffset    = 0,
            .memorySize      = mem_reqs[i].memoryRequirements.size,
        };
    }
    if (mem_req_n && vkBindVideoSessionMemoryKHR(vs->dev, vs->session, mem_req_n, binds) != VK_SUCCESS)
    {
        snprintf(v->error, sizeof v->error, "vkBindVideoSessionMemoryKHR failed");
        goto fail;
    }

    uint32_t crop_r = (vs->padded_w - v->width) >> 1u;
    uint32_t crop_b = (vs->padded_h - v->height) >> 1u;
    StdVideoH264SequenceParameterSetVui vui = {
        .flags = { .timing_info_present_flag = 1, .fixed_frame_rate_flag = 1 },
        .num_units_in_tick = 1u,
        .time_scale        = v->fps * 2u,
    };
    StdVideoH264SequenceParameterSet sps = {
        .flags = {
            .direct_8x8_inference_flag = 1,
            .frame_mbs_only_flag       = 1,
            .frame_cropping_flag       = (crop_r || crop_b) ? 1u : 0u,
            .vui_parameters_present_flag = 1,
        },
        .profile_idc                        = STD_VIDEO_H264_PROFILE_IDC_MAIN,
        .level_idc                          = STD_VIDEO_H264_LEVEL_IDC_4_1,
        .chroma_format_idc                  = STD_VIDEO_H264_CHROMA_FORMAT_IDC_420,
        .log2_max_frame_num_minus4          = 4,
        .pic_order_cnt_type                 = STD_VIDEO_H264_POC_TYPE_0,
        .log2_max_pic_order_cnt_lsb_minus4  = 4,
        .max_num_ref_frames                 = 1,
        .pic_width_in_mbs_minus1            = (vs->padded_w / 16u) - 1u,
        .pic_height_in_map_units_minus1     = (vs->padded_h / 16u) - 1u,
        .frame_crop_right_offset            = crop_r,
        .frame_crop_bottom_offset           = crop_b,
        .pSequenceParameterSetVui           = &vui,
    };
    StdVideoH264PictureParameterSet pps = {
        .flags = {
            .deblocking_filter_control_present_flag = 1,
            .entropy_coding_mode_flag               = (h264_caps.stdSyntaxFlags & VK_VIDEO_ENCODE_H264_STD_ENTROPY_CODING_MODE_FLAG_SET_BIT_KHR) ? 1u : 0u,
        },
        .pic_init_qp_minus26 = 0,
    };
    VkVideoEncodeH264SessionParametersAddInfoKHR add_info = {
        .sType       = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_SESSION_PARAMETERS_ADD_INFO_KHR,
        .stdSPSCount = 1u,
        .pStdSPSs    = &sps,
        .stdPPSCount = 1u,
        .pStdPPSs    = &pps,
    };
    VkVideoEncodeH264SessionParametersCreateInfoKHR h264_spci = {
        .sType              = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_SESSION_PARAMETERS_CREATE_INFO_KHR,
        .maxStdSPSCount     = 1u,
        .maxStdPPSCount     = 1u,
        .pParametersAddInfo = &add_info,
    };
    VkVideoSessionParametersCreateInfoKHR spci = {
        .sType        = VK_STRUCTURE_TYPE_VIDEO_SESSION_PARAMETERS_CREATE_INFO_KHR,
        .pNext        = &h264_spci,
        .videoSession = vs->session,
    };
    if (vkCreateVideoSessionParametersKHR(vs->dev, &spci, NULL, &vs->params) != VK_SUCCESS)
    {
        snprintf(v->error, sizeof v->error, "vkCreateVideoSessionParametersKHR failed");
        goto fail;
    }

    VkVideoEncodeH264SessionParametersGetInfoKHR h264_get = {
        .sType       = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_SESSION_PARAMETERS_GET_INFO_KHR,
        .writeStdSPS = VK_TRUE,
        .writeStdPPS = VK_TRUE,
    };
    VkVideoEncodeSessionParametersGetInfoKHR get_info = {
        .sType                  = VK_STRUCTURE_TYPE_VIDEO_ENCODE_SESSION_PARAMETERS_GET_INFO_KHR,
        .pNext                  = &h264_get,
        .videoSessionParameters = vs->params,
    };
    VkVideoEncodeSessionParametersFeedbackInfoKHR fb = {
        .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_SESSION_PARAMETERS_FEEDBACK_INFO_KHR,
    };
    if (vkGetEncodedVideoSessionParametersKHR(vs->dev, &get_info, &fb, &vs->hdr_size, NULL) == VK_SUCCESS && vs->hdr_size > 0)
    {
        vs->hdr_bytes = (uint8_t *)malloc(vs->hdr_size);
        if (!vs->hdr_bytes || vkGetEncodedVideoSessionParametersKHR(vs->dev, &get_info, &fb, &vs->hdr_size, vs->hdr_bytes) != VK_SUCCESS)
        {
            snprintf(v->error, sizeof v->error, "vkGetEncodedVideoSessionParametersKHR failed");
            goto fail;
        }
    }

    if (!vk_video_alloc_image(vs, &mp, &prof_list,
                              VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                              &vs->src_img, &vs->src_mem, &vs->src_view))
    {
        snprintf(v->error, sizeof v->error, "failed to allocate Vulkan video input NV12 image");
        goto fail;
    }
    for (uint32_t i = 0; i < VIDEO_DPB_SLOTS; ++i)
    {
        if (!vk_video_alloc_image(vs, &mp, &prof_list,
                                  VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR,
                                  &vs->dpb_imgs[i], &vs->dpb_mems[i], &vs->dpb_views[i]))
        {
            snprintf(v->error, sizeof v->error, "failed to allocate Vulkan video DPB image");
            goto fail;
        }
    }

    VkBufferCreateInfo bci = {
        .sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .pNext       = &prof_list,
        .size        = VIDEO_BITSTREAM_BYTES,
        .usage       = VK_BUFFER_USAGE_VIDEO_ENCODE_DST_BIT_KHR,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    if (vkCreateBuffer(vs->dev, &bci, NULL, &vs->bs_buf) != VK_SUCCESS)
        goto fail;
    VkMemoryRequirements bs_req;
    vkGetBufferMemoryRequirements(vs->dev, vs->bs_buf, &bs_req);
    uint32_t bs_mt = find_mem_type(&mp, bs_req.memoryTypeBits,
                                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
    if (bs_mt == UINT32_MAX)
        goto fail;
    VkMemoryAllocateInfo bs_mai = {
        .sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize  = bs_req.size,
        .memoryTypeIndex = bs_mt,
    };
    if (vkAllocateMemory(vs->dev, &bs_mai, NULL, &vs->bs_mem) != VK_SUCCESS
        || vkBindBufferMemory(vs->dev, vs->bs_buf, vs->bs_mem, 0) != VK_SUCCESS
        || vkMapMemory(vs->dev, vs->bs_mem, 0, VIDEO_BITSTREAM_BYTES, 0, &vs->bs_mapped) != VK_SUCCESS)
        goto fail;

    VkQueryPoolVideoEncodeFeedbackCreateInfoKHR qfb = {
        .sType               = VK_STRUCTURE_TYPE_QUERY_POOL_VIDEO_ENCODE_FEEDBACK_CREATE_INFO_KHR,
        .pNext               = &profile,
        .encodeFeedbackFlags = VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_BUFFER_OFFSET_BIT_KHR
                               | VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_BYTES_WRITTEN_BIT_KHR,
    };
    VkQueryPoolCreateInfo qpci = {
        .sType      = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
        .pNext      = &qfb,
        .queryType  = VK_QUERY_TYPE_VIDEO_ENCODE_FEEDBACK_KHR,
        .queryCount = 1u,
    };
    if (vkCreateQueryPool(vs->dev, &qpci, NULL, &vs->query_pool) != VK_SUCCESS)
        goto fail;

    VkCommandPoolCreateInfo cpci = {
        .sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags            = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = vs->enc_family,
    };
    VkCommandBufferAllocateInfo cbai = {
        .sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1u,
    };
    VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    if (vkCreateCommandPool(vs->dev, &cpci, NULL, &vs->cmd_pool) != VK_SUCCESS)
        goto fail;
    cbai.commandPool = vs->cmd_pool;
    if (vkAllocateCommandBuffers(vs->dev, &cbai, &vs->cmd) != VK_SUCCESS
        || vkCreateFence(vs->dev, &fci, NULL, &vs->fence) != VK_SUCCESS)
        goto fail;

    /* Load compute shader (file when present in cwd, embedded SPIR-V fallback otherwise) */
    FILE *sh_f = fopen("shaders/video_nv12.slang", "rb");
    if (sh_f)
    {
        fclose(sh_f);
        vs->cs = shader_load(v->g, &(ShaderDesc){ .path = "shaders/video_nv12.slang", .entry = "cs_rgba_to_nv12", .stage = STAGE_COMPUTE });
    }
    else
    {
        vs->cs = shader_load(v->g, &(ShaderDesc){
            .code  = { VIDEO_NV12_CS_SPV, (uint32_t)sizeof VIDEO_NV12_CS_SPV },
            .entry = "cs_rgba_to_nv12",
            .stage = STAGE_COMPUTE,
        });
    }
    vs->pipe     = pipe_compute(v->g, vs->cs);
    vs->y_bytes  = (uint64_t)vs->padded_w * vs->padded_h;
    vs->uv_bytes = vs->y_bytes / 2u;
    vs->nv12_buf = buffer_create(v->g, &(BufferDesc){
        .name  = "video_nv12_staging",
        .size  = vs->y_bytes + vs->uv_bytes,
        .usage = BUF_DEVICE | BUF_XFER_SRC,
    });

    /* Output sink: raw .h264 file or ffmpeg container muxer */
    if (has_ext_ci(v->desc.path, ".h264") || has_ext_ci(v->desc.path, ".264"))
    {
        v->raw_fp = fopen(v->desc.path, "wb");
        if (!v->raw_fp)
        {
            snprintf(v->error, sizeof v->error, "cannot open %s for writing", v->desc.path);
            goto fail;
        }
    }
    else
    {
        char fps_arg[16];
        snprintf(fps_arg, sizeof fps_arg, "%u", v->fps);
        char *argv[16];
        int n = 0;
        argv[n++] = "ffmpeg";
        argv[n++] = "-y";
        argv[n++] = "-loglevel";
        argv[n++] = "error";
        argv[n++] = "-r";
        argv[n++] = fps_arg;
        argv[n++] = "-f";
        argv[n++] = "h264";
        argv[n++] = "-i";
        argv[n++] = "pipe:0";
        argv[n++] = "-c:v";
        argv[n++] = "copy";
        if (has_ext_ci(v->desc.path, ".mp4") || has_ext_ci(v->desc.path, ".mov"))
        {
            argv[n++] = "-movflags";
            argv[n++] = "+faststart";
        }
        argv[n++] = (char *)v->desc.path;
        argv[n]   = NULL;
        if (!spawn_child_pipe(argv, &v->pipe_fp, &v->pipe_pid, v->error, sizeof v->error))
            goto fail;
    }

    return true;

fail:
    vk_video_cleanup(v);
    return false;
}

typedef struct VideoNv12Push {
    uint64_t y_bda;
    uint64_t uv_bda;
    uint32_t src_id;
    uint32_t src_w;
    uint32_t src_h;
    uint32_t padded_w;
    uint32_t padded_h;
    uint32_t swap_rb;
} VideoNv12Push;

static bool vk_video_capture(Video *v, Image src_image)
{
    VkVideoState *vs  = &v->vk;
    GpuInfo       gi  = gpu_info(v->g);
    BufferInfo    bi  = buffer_info(v->g, vs->nv12_buf);
    VideoNv12Push pc  = {
        .y_bda    = bi.address,
        .uv_bda   = bi.address + vs->y_bytes,
        .src_id   = image_sampled_id(v->g, src_image),
        .src_w    = MU_MIN(gi.width, v->width),
        .src_h    = MU_MIN(gi.height, v->height),
        .padded_w = vs->padded_w,
        .padded_h = vs->padded_h,
        .swap_rb  = vs->swap_rb ? 1u : 0u,
    };

    /* 1. Convert RGBA/BGRA image -> packed NV12 buffer on the graphics/compute queue */
    GpuCmd *gcmd = gpu_cmd_begin(v->g);
    GPU_COMP(gcmd, p, .name = "video_nv12", .pipe = vs->pipe,
             .img_barriers = {
                 gpu_img_barrier(src_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                 VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                                 VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT),
             }) {
        dispatch_push(p, pc, (vs->padded_w + 31u) / 32u, (vs->padded_h + 15u) / 16u, 1u);
    }
    GpuBufBarrier bbar = gpu_buf_barrier(vs->nv12_buf,
                                         VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                                         VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    gpu_cmd_barriers(gcmd, NULL, 0, &bbar, 1u);

    /* Copy packed Y and UV planes into the Vulkan Video NV12 input image */
    VkCommandBuffer raw_gcmd = gpu_cmd_raw(gcmd);
    VkImageMemoryBarrier2 pre_copy = {
        .sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask        = vs->src_initialized ? VK_PIPELINE_STAGE_2_VIDEO_ENCODE_BIT_KHR : VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
        .srcAccessMask       = 0,
        .dstStageMask        = VK_PIPELINE_STAGE_2_COPY_BIT,
        .dstAccessMask       = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .oldLayout           = vs->src_initialized ? VK_IMAGE_LAYOUT_VIDEO_ENCODE_SRC_KHR : VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout           = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image               = vs->src_img,
        .subresourceRange    = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
    };
    VkDependencyInfo pre_dep = { .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1u, .pImageMemoryBarriers = &pre_copy };
    vkCmdPipelineBarrier2(raw_gcmd, &pre_dep);

    VkBufferImageCopy regions[2] = {
        {
            .bufferOffset     = 0,
            .imageSubresource = { VK_IMAGE_ASPECT_PLANE_0_BIT, 0, 0, 1 },
            .imageExtent      = { vs->padded_w, vs->padded_h, 1u },
        },
        {
            .bufferOffset     = vs->y_bytes,
            .imageSubresource = { VK_IMAGE_ASPECT_PLANE_1_BIT, 0, 0, 1 },
            .imageExtent      = { vs->padded_w / 2u, vs->padded_h / 2u, 1u },
        },
    };
    vkCmdCopyBufferToImage(raw_gcmd, gpu_raw_buffer(v->g, vs->nv12_buf), vs->src_img,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 2u, regions);

    VkImageMemoryBarrier2 post_copy = {
        .sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask        = VK_PIPELINE_STAGE_2_COPY_BIT,
        .srcAccessMask       = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .dstStageMask        = VK_PIPELINE_STAGE_2_VIDEO_ENCODE_BIT_KHR,
        .dstAccessMask       = VK_ACCESS_2_VIDEO_ENCODE_READ_BIT_KHR,
        .oldLayout           = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .newLayout           = VK_IMAGE_LAYOUT_VIDEO_ENCODE_SRC_KHR,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image               = vs->src_img,
        .subresourceRange    = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
    };
    VkDependencyInfo post_dep = { .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1u, .pImageMemoryBarriers = &post_copy };
    vkCmdPipelineBarrier2(raw_gcmd, &post_dep);
    gpu_cmd_end_and_submit(v->g, gcmd);
    gpu_wait_idle(v->g);
    vs->src_initialized = true;

    /* 2. Record & submit H.264 encode on the video encode queue */
    uint32_t frame_num = v->frames;
    bool     is_idr    = (frame_num % vs->idr_period) == 0u;
    uint32_t cur_dpb   = vs->dpb_idx;
    uint32_t ref_dpb   = 1u - cur_dpb;

    if (is_idr && vs->hdr_bytes && !vk_video_write_bytes(v, vs->hdr_bytes, vs->hdr_size))
        return false;

    VK_CHECK(vkResetCommandBuffer(vs->cmd, 0));
    VkCommandBufferBeginInfo cbi = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    VK_CHECK(vkBeginCommandBuffer(vs->cmd, &cbi));
    vkCmdResetQueryPool(vs->cmd, vs->query_pool, 0, 1u);

    if (!vs->dpb_initialized[cur_dpb])
    {
        VkImageMemoryBarrier2 dpb_bar = {
            .sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask        = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
            .dstStageMask        = VK_PIPELINE_STAGE_2_VIDEO_ENCODE_BIT_KHR,
            .dstAccessMask       = VK_ACCESS_2_VIDEO_ENCODE_WRITE_BIT_KHR,
            .oldLayout           = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout           = VK_IMAGE_LAYOUT_VIDEO_ENCODE_DPB_KHR,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image               = vs->dpb_imgs[cur_dpb],
            .subresourceRange    = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
        };
        VkDependencyInfo dep = { .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1u, .pImageMemoryBarriers = &dpb_bar };
        vkCmdPipelineBarrier2(vs->cmd, &dep);
        vs->dpb_initialized[cur_dpb] = true;
    }

    VkVideoPictureResourceInfoKHR dpb_res[2] = {
        { .sType = VK_STRUCTURE_TYPE_VIDEO_PICTURE_RESOURCE_INFO_KHR, .codedExtent = { vs->padded_w, vs->padded_h }, .imageViewBinding = vs->dpb_views[cur_dpb] },
        { .sType = VK_STRUCTURE_TYPE_VIDEO_PICTURE_RESOURCE_INFO_KHR, .codedExtent = { vs->padded_w, vs->padded_h }, .imageViewBinding = vs->dpb_views[ref_dpb] },
    };
    StdVideoEncodeH264ReferenceInfo ref_std[2] = {
        { .primary_pic_type = is_idr ? STD_VIDEO_H264_PICTURE_TYPE_IDR : STD_VIDEO_H264_PICTURE_TYPE_P, .FrameNum = frame_num, .PicOrderCnt = (int32_t)(frame_num * 2u) },
        { .primary_pic_type = STD_VIDEO_H264_PICTURE_TYPE_P, .FrameNum = frame_num - 1u, .PicOrderCnt = (int32_t)((frame_num - 1u) * 2u) },
    };
    VkVideoEncodeH264DpbSlotInfoKHR dpb_h264[2] = {
        { .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_DPB_SLOT_INFO_KHR, .pStdReferenceInfo = &ref_std[0] },
        { .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_DPB_SLOT_INFO_KHR, .pStdReferenceInfo = &ref_std[1] },
    };
    VkVideoReferenceSlotInfoKHR ref_slots[2] = {
        { .sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR, .pNext = &dpb_h264[0], .slotIndex = (int32_t)cur_dpb, .pPictureResource = &dpb_res[0] },
        { .sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR, .pNext = &dpb_h264[1], .slotIndex = (int32_t)ref_dpb, .pPictureResource = &dpb_res[1] },
    };

    VkVideoBeginCodingInfoKHR begin_coding = {
        .sType                  = VK_STRUCTURE_TYPE_VIDEO_BEGIN_CODING_INFO_KHR,
        .videoSession           = vs->session,
        .videoSessionParameters = vs->params,
        .referenceSlotCount     = is_idr ? 1u : 2u,
        .pReferenceSlots        = ref_slots,
    };
    vkCmdBeginVideoCodingKHR(vs->cmd, &begin_coding);

    if (!vs->session_reset)
    {
        uint32_t bps = (v->desc.bitrate_kbps ? v->desc.bitrate_kbps : 8000u) * 1000u;
        VkVideoEncodeH264RateControlLayerInfoKHR h264_rc_layer = {
            .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_RATE_CONTROL_LAYER_INFO_KHR,
        };
        VkVideoEncodeRateControlLayerInfoKHR rc_layer = {
            .sType                = VK_STRUCTURE_TYPE_VIDEO_ENCODE_RATE_CONTROL_LAYER_INFO_KHR,
            .pNext                = &h264_rc_layer,
            .averageBitrate       = bps,
            .maxBitrate           = bps * 2u,
            .frameRateNumerator   = v->fps,
            .frameRateDenominator = 1u,
        };
        VkVideoEncodeH264RateControlInfoKHR h264_rc = {
            .sType         = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_RATE_CONTROL_INFO_KHR,
            .flags         = VK_VIDEO_ENCODE_H264_RATE_CONTROL_REGULAR_GOP_BIT_KHR,
            .gopFrameCount = vs->idr_period,
            .idrPeriod     = vs->idr_period,
        };
        VkVideoEncodeRateControlInfoKHR rc_info = {
            .sType           = VK_STRUCTURE_TYPE_VIDEO_ENCODE_RATE_CONTROL_INFO_KHR,
            .pNext           = &h264_rc,
            .rateControlMode = VK_VIDEO_ENCODE_RATE_CONTROL_MODE_VBR_BIT_KHR,
            .layerCount      = 1u,
            .pLayers         = &rc_layer,
        };
        VkVideoCodingControlInfoKHR ctrl = {
            .sType = VK_STRUCTURE_TYPE_VIDEO_CODING_CONTROL_INFO_KHR,
            .pNext = &rc_info,
            .flags = VK_VIDEO_CODING_CONTROL_RESET_BIT_KHR | VK_VIDEO_CODING_CONTROL_ENCODE_RATE_CONTROL_BIT_KHR,
        };
        vkCmdControlVideoCodingKHR(vs->cmd, &ctrl);
        vs->session_reset = true;
    }

    StdVideoEncodeH264ReferenceListsInfo ref_lists = {
        .num_ref_idx_l0_active_minus1 = 0,
        .RefPicList0                  = { (uint8_t)ref_dpb },
    };
    StdVideoEncodeH264PictureInfo std_pic = {
        .flags = { .IdrPicFlag = is_idr ? 1u : 0u, .is_reference = 1u },
        .primary_pic_type = is_idr ? STD_VIDEO_H264_PICTURE_TYPE_IDR : STD_VIDEO_H264_PICTURE_TYPE_P,
        .frame_num        = frame_num,
        .PicOrderCnt      = (int32_t)(frame_num * 2u),
        .pRefLists        = is_idr ? NULL : &ref_lists,
    };
    StdVideoEncodeH264SliceHeader std_slice = {
        .slice_type = is_idr ? STD_VIDEO_H264_SLICE_TYPE_I : STD_VIDEO_H264_SLICE_TYPE_P,
    };
    VkVideoEncodeH264NaluSliceInfoKHR slice_info = {
        .sType           = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_NALU_SLICE_INFO_KHR,
        .pStdSliceHeader = &std_slice,
    };
    VkVideoEncodeH264PictureInfoKHR h264_pic = {
        .sType               = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_PICTURE_INFO_KHR,
        .naluSliceEntryCount = 1u,
        .pNaluSliceEntries   = &slice_info,
        .pStdPictureInfo     = &std_pic,
    };
    VkVideoReferenceSlotInfoKHR setup_slot = ref_slots[0];
    setup_slot.slotIndex = (int32_t)cur_dpb;

    VkVideoEncodeInfoKHR enc_info = {
        .sType               = VK_STRUCTURE_TYPE_VIDEO_ENCODE_INFO_KHR,
        .pNext               = &h264_pic,
        .dstBuffer           = vs->bs_buf,
        .dstBufferOffset     = 0,
        .dstBufferRange      = VIDEO_BITSTREAM_BYTES,
        .srcPictureResource  = {
            .sType            = VK_STRUCTURE_TYPE_VIDEO_PICTURE_RESOURCE_INFO_KHR,
            .codedExtent      = { vs->padded_w, vs->padded_h },
            .imageViewBinding = vs->src_view,
        },
        .pSetupReferenceSlot = &setup_slot,
        .referenceSlotCount  = is_idr ? 0u : 1u,
        .pReferenceSlots     = is_idr ? NULL : &ref_slots[1],
    };

    vkCmdBeginQuery(vs->cmd, vs->query_pool, 0, 0);
    vkCmdEncodeVideoKHR(vs->cmd, &enc_info);
    vkCmdEndQuery(vs->cmd, vs->query_pool, 0);

    VkVideoEndCodingInfoKHR end_coding = { .sType = VK_STRUCTURE_TYPE_VIDEO_END_CODING_INFO_KHR };
    vkCmdEndVideoCodingKHR(vs->cmd, &end_coding);
    VK_CHECK(vkEndCommandBuffer(vs->cmd));

    VK_CHECK(vkResetFences(vs->dev, 1u, &vs->fence));
    VkSubmitInfo submit = {
        .sType              = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 1u,
        .pCommandBuffers    = &vs->cmd,
    };
    VK_CHECK(vkQueueSubmit(vs->enc_queue, 1u, &submit, vs->fence));
    VK_CHECK(vkWaitForFences(vs->dev, 1u, &vs->fence, VK_TRUE, UINT64_MAX));

    uint32_t qres[3] = { 0, 0, 0 };
    VK_CHECK(vkGetQueryPoolResults(vs->dev, vs->query_pool, 0, 1u, sizeof qres, qres, sizeof qres,
                                   VK_QUERY_RESULT_WAIT_BIT | VK_QUERY_RESULT_WITH_STATUS_BIT_KHR));
    if (qres[2] == 0)
    {
        snprintf(v->error, sizeof v->error, "Vulkan video encode query failed");
        return false;
    }

    const uint8_t *bs = (const uint8_t *)vs->bs_mapped + qres[0];
    if (!vk_video_write_bytes(v, bs, qres[1]))
        return false;

    vs->dpb_idx = 1u - vs->dpb_idx;
    v->frames++;
    return true;
}

/* ============================================================================
 * Public API
 * ==========================================================================*/

bool video_vulkan_supported(const Gpu *g)
{
    return g && gpu_has_video_encode_h264(g);
}

Video *video_create(Gpu *g, const VideoDesc *desc, char *out_err, size_t out_err_bytes)
{
    if (!g || !desc || !desc->path || !desc->path[0])
    {
        if (out_err && out_err_bytes)
            snprintf(out_err, out_err_bytes, "invalid video path");
        return NULL;
    }

    signal(SIGPIPE, SIG_IGN);

    Video  *v    = (Video *)calloc(1, sizeof *v);
    GpuInfo info = gpu_info(g);
    v->g         = g;
    v->desc      = *desc;
    v->width     = desc->width ? desc->width : info.width;
    v->height    = desc->height ? desc->height : info.height;
    v->fps       = desc->fps ? desc->fps : 60u;
    v->pipe_pid  = -1;
    v->active    = true;

    if (desc->backend == VIDEO_BACKEND_VULKAN)
    {
        if (!vk_video_init(v))
        {
            if (out_err && out_err_bytes)
                snprintf(out_err, out_err_bytes, "%s", v->error);
            free(v);
            return NULL;
        }
        v->active_backend = VIDEO_BACKEND_VULKAN;
        return v;
    }

    if (desc->backend == VIDEO_BACKEND_AUTO && gpu_has_video_encode_h264(g)
        && !has_ext_ci(desc->path, ".webm") && !has_ext_ci(desc->path, ".gif"))
    {
        if (vk_video_init(v))
        {
            v->active_backend = VIDEO_BACKEND_VULKAN;
            return v;
        }
        v->error[0] = '\0';
    }

    if (!ffmpeg_init(v))
    {
        if (out_err && out_err_bytes)
            snprintf(out_err, out_err_bytes, "%s", v->error);
        free(v);
        return NULL;
    }
    v->active_backend = VIDEO_BACKEND_FFMPEG;
    return v;
}

void video_destroy(Video *v)
{
    if (!v)
        return;
    if (v->active_backend == VIDEO_BACKEND_VULKAN)
        vk_video_cleanup(v);
    else
        ffmpeg_shutdown(v);
    free(v);
}

bool video_capture_frame(Video *v, Image src_image)
{
    if (!v || !v->active)
        return false;
    if (v->active_backend == VIDEO_BACKEND_VULKAN)
        return vk_video_capture(v, src_image);
    return ffmpeg_capture(v, src_image);
}

bool video_is_active(const Video *v)
{
    return v && v->active;
}

const char *video_backend_name(const Video *v)
{
    if (!v) return "none";
    return v->active_backend == VIDEO_BACKEND_VULKAN ? "vulkan-h264" : "ffmpeg";
}

uint32_t video_frame_count(const Video *v)
{
    return v ? v->frames : 0u;
}

double video_elapsed_sec(const Video *v)
{
    return v && v->fps ? (double)v->frames / (double)v->fps : 0.0;
}

const char *video_error(const Video *v)
{
    return v ? v->error : "";
}

/* ============================================================================
 * Shared CLI helper
 * ==========================================================================*/

VideoCli video_cli_defaults(void)
{
    return (VideoCli){
        .fps     = 60u,
        .backend = VIDEO_BACKEND_AUTO,
    };
}

bool video_cli_parse(VideoCli *cli, int argc, char **argv, int *index)
{
    int i = *index;
    if (i + 1 >= argc)
        return false;

    const char *flag = argv[i];
    const char *val  = argv[i + 1];
    if (!strcmp(flag, "--video"))
        cli->path = val;
    else if (!strcmp(flag, "--fps"))
        cli->fps = (uint32_t)MU_CLAMP(atoi(val), 1, 240);
    else if (!strcmp(flag, "--duration"))
        cli->duration = atof(val) > 0.0 ? atof(val) : 0.0;
    else if (!strcmp(flag, "--video-crf"))
        cli->crf = (uint32_t)MU_CLAMP(atoi(val), 0, 51);
    else if (!strcmp(flag, "--video-bitrate"))
        cli->bitrate_kbps = (uint32_t)MU_CLAMP(atoi(val), 100, 200000);
    else if (!strcmp(flag, "--video-ui"))
        cli->include_ui = atoi(val) != 0;
    else if (!strcmp(flag, "--video-backend"))
    {
        if (!strcmp(val, "vulkan"))      cli->backend = VIDEO_BACKEND_VULKAN;
        else if (!strcmp(val, "ffmpeg")) cli->backend = VIDEO_BACKEND_FFMPEG;
        else                             cli->backend = VIDEO_BACKEND_AUTO;
    }
    else
        return false;

    *index = i + 1;
    return true;
}

uint32_t video_cli_frame_limit(const VideoCli *cli, uint32_t explicit_frames)
{
    if (explicit_frames > 0u)
        return explicit_frames;
    if (!cli->path)
        return 0u;
    double secs = cli->duration > 0.0 ? cli->duration : 3.0;
    uint32_t fps = cli->fps ? cli->fps : 60u;
    uint32_t n   = (uint32_t)(secs * (double)fps + 0.5);
    return n ? n : 1u;
}

const char *video_cli_usage(void)
{
    return "[--video out.mp4] [--fps N] [--duration S] [--video-backend auto|vulkan|ffmpeg] [--video-crf N] [--video-bitrate KBPS] [--video-ui 0|1]";
}
