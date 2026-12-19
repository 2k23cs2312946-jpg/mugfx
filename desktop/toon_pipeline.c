/* toon_pipeline.c — reusable NiloCat-grade toon/cel-shading pipeline. */
#include "toon_pipeline.h"
#include "shaders_toon_pipeline.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct ToonAddLightGpu {
    float pos_range[4];
    float color_int[4];
} ToonAddLightGpu;

typedef struct ToonFrameGpu {
    mu_mat4         view_proj;
    mu_mat4         inv_view_proj;
    mu_mat4         view;
    mu_mat4         light_view_proj;
    float           camera[4];
    float           viewport[4];
    float           depth_cfg[4];
    float           sun_dir[4];
    float           sun_color[4];
    float           sky_gi[4];
    float           ground_gi[4];
    float           sky_top[4];
    float           sky_mid[4];
    float           sky_hor[4];
    float           fog_col[4];
    ToonAddLightGpu lights[8];
} ToonFrameGpu;

typedef struct ToonInstanceGpu {
    mu_mat4  model;
    float    base_mid[4];
    float    shadow_soft[4];
    float    mid_width[4];
    float    spec_str[4];
    float    rim_str[4];
    float    sss_str[4];
    float    emis_recv[4];
    float    outline_cw[4];
    float    p0[4];
    float    p1[4];
    float    p2[4];
    float    p3[4];
    float    face_fwd[4];
    float    face_right[4];
    uint32_t tex_ids[4];
} ToonInstanceGpu;

typedef struct ToonDrawPush {
    uint64_t frame_addr;
    uint64_t inst_addr;
    uint32_t vertex_offset;
    uint32_t index_offset;
    uint32_t shadow_map;
    uint32_t shadow_sampler;
} ToonDrawPush;

typedef struct ToonPostPush {
    float    texel[4];
    float    ink[4];
    float    edges[4];
    float    grade[4];
    float    art[4];
    float    split_sh[4];
    float    split_hi[4];
    uint32_t color_map;
    uint32_t aux_map;
    uint32_t id_map;
    uint32_t bloom_map;
    uint32_t linear_sampler;
    uint32_t pad0;
    uint32_t pad1;
    uint32_t pad2;
} ToonPostPush;

_Static_assert(sizeof(ToonVertex) == 48u, "ToonVertex must match Slang 48-byte stride");
_Static_assert(sizeof(ToonDrawPush) <= 256u, "ToonDrawPush exceeds Vulkan push limit");
_Static_assert(sizeof(ToonPostPush) <= 256u, "ToonPostPush exceeds Vulkan push limit");

struct ToonPipeline {
    Gpu     *gpu;
    uint32_t msaa;
    uint32_t shadow_res;

    Pipe p_shadow;
    Pipe p_toon;
    Pipe p_outline;
    Pipe p_sky;
    Pipe p_bloom_pre;
    Pipe p_bloom_dn;
    Pipe p_bloom_up;
    Pipe p_composite;

    Sampler linear;
    Sampler nearest;

    Image shadow_map;
    Image ms_col, ms_aux, ms_id;
    Image col, aux, id;
    Image depth;
    Image bloom;

    DrawState st_shadow;
    DrawState st_shadow_2sided;
    DrawState st_opaque;
    DrawState st_2sided;
    DrawState st_outline;
    DrawState st_sky;
    DrawState st_add;
};

/* ----------------------------------------------------------- defaults */
ToonSettings toon_settings_default(void)
{
    return (ToonSettings){
        .msaa                 = 4u,
        .shadow_res           = 2048u,
        .outline_mode         = TOON_OUTLINE_HYBRID,
        .outline_global_scale = 1.0f,
        .screen_edge_opacity  = 0.55f,
        .screen_edge_radius   = 1.0f,
        .screen_depth_thresh  = 0.12f,
        .screen_normal_thresh = 0.44f,
        .screen_id_thresh     = 0.22f,
        .screen_ink_color     = { 0.08f, 0.06f, 0.10f },
        .global_z_offset      = 0.0f,
        .gi_scale             = 1.0f,
        .light_band_mix       = 0.72f,
        .exposure             = 0.86f,
        .bloom_strength       = 0.08f,
        .bloom_threshold      = 1.25f,
        .bloom_knee           = 0.35f,
        .saturation           = 1.10f,
        .vignette_radius      = 0.90f,
        .halftone_strength    = 0.0f,
        .paper_grain          = 0.0f,
        .split_tone_strength  = 0.10f,
        .split_shadow         = { 0.44f, 0.46f, 0.64f },
        .split_highlight      = { 0.58f, 0.52f, 0.44f },
        .fog_color            = { 0.28f, 0.36f, 0.54f },
        .fog_density          = 0.008f,
    };
}

ToonMaterial toon_material_preset(ToonPreset preset)
{
    ToonMaterial m = {
        .base_color            = { 0.85f, 0.85f, 0.85f },
        .shadow_tint           = { 0.54f, 0.50f, 0.66f },
        .midtone_tint          = { 0.82f, 0.78f, 0.84f },
        .spec_color            = { 1.00f, 0.98f, 0.95f },
        .rim_color             = { 0.92f, 0.96f, 1.00f },
        .sss_color             = { 1.00f, 0.48f, 0.36f },
        .emission              = { 0.00f, 0.00f, 0.00f },
        .outline_color         = { 0.10f, 0.07f, 0.11f },
        .cel_midpoint          = 0.04f,
        .cel_softness          = 0.045f,
        .midtone_width         = 0.0f,
        .receive_shadow        = 0.85f,
        .shadow_desat          = 0.12f,
        .occlusion             = 1.0f,
        .spec_strength         = 0.30f,
        .spec_threshold        = 0.82f,
        .spec_softness         = 0.04f,
        .spec_shift            = 0.18f,
        .rim_strength          = 0.55f,
        .rim_threshold         = 0.68f,
        .rim_softness          = 0.08f,
        .rim_lit_gate          = 0.75f,
        .sss_strength          = 0.18f,
        .hatch_strength        = 0.0f,
        .matcap_mix            = 0.0f,
        .outline_width         = 0.0048f,
        .outline_albedo_mix    = 0.45f,
        .outline_screen_weight = 0.85f,
        .z_offset              = 0.0f,
        .gi_min                = 0.06f,
        .gi_max                = 0.42f,
        .light_clamp           = 1.25f,
    };

    switch (preset)
    {
    case TOON_PRESET_ANIME_SKIN:
        m.base_color[0] = 0.86f; m.base_color[1] = 0.54f; m.base_color[2] = 0.42f;
        m.shadow_tint[0] = 0.58f; m.shadow_tint[1] = 0.26f; m.shadow_tint[2] = 0.28f;
        m.sss_color[0] = 1.00f; m.sss_color[1] = 0.22f; m.sss_color[2] = 0.16f;
        m.sss_strength = 0.45f; m.cel_midpoint = -0.02f; m.cel_softness = 0.05f;
        m.spec_strength = 0.08f; m.rim_strength = 0.42f; m.outline_width = 0.0042f;
        m.outline_color[0] = 0.14f; m.outline_color[1] = 0.04f; m.outline_color[2] = 0.04f;
        break;
    case TOON_PRESET_ANIME_FACE:
        m.base_color[0] = 0.88f; m.base_color[1] = 0.58f; m.base_color[2] = 0.46f;
        m.shadow_tint[0] = 0.60f; m.shadow_tint[1] = 0.32f; m.shadow_tint[2] = 0.34f;
        m.sss_strength = 0.22f; m.cel_midpoint = 0.02f; m.cel_softness = 0.04f;
        m.receive_shadow = 0.25f; m.spec_strength = 0.0f; m.rim_strength = 0.22f;
        m.outline_width = 0.0038f; m.z_offset = 0.004f;
        m.outline_color[0] = 0.15f; m.outline_color[1] = 0.05f; m.outline_color[2] = 0.05f;
        m.flags = TOON_MAT_IS_FACE;
        break;
    case TOON_PRESET_ANIME_HAIR:
        m.base_color[0] = 0.055f; m.base_color[1] = 0.105f; m.base_color[2] = 0.38f;
        m.shadow_tint[0] = 0.30f; m.shadow_tint[1] = 0.24f; m.shadow_tint[2] = 0.54f;
        m.midtone_tint[0] = 0.66f; m.midtone_tint[1] = 0.64f; m.midtone_tint[2] = 0.88f;
        m.midtone_width = 0.12f;
        m.spec_color[0] = 0.68f; m.spec_color[1] = 0.82f; m.spec_color[2] = 1.25f;
        m.spec_strength = 0.50f; m.spec_threshold = 0.86f; m.spec_softness = 0.030f; m.spec_shift = 0.24f;
        m.rim_strength = 0.42f; m.outline_width = 0.0046f;
        m.outline_color[0] = 0.02f; m.outline_color[1] = 0.03f; m.outline_color[2] = 0.09f;
        m.flags = TOON_MAT_HAIR_SPEC;
        break;
    case TOON_PRESET_CEL_CLOTH:
        m.base_color[0] = 0.58f; m.base_color[1] = 0.07f; m.base_color[2] = 0.09f;
        m.shadow_tint[0] = 0.32f; m.shadow_tint[1] = 0.18f; m.shadow_tint[2] = 0.36f;
        m.midtone_tint[0] = 0.68f; m.midtone_tint[1] = 0.50f; m.midtone_tint[2] = 0.60f;
        m.midtone_width = 0.12f;
        m.spec_strength = 0.04f; m.sss_strength = 0.16f; m.rim_strength = 0.32f;
        m.hatch_strength = 0.14f; m.flags = TOON_MAT_SHADOW_HATCH;
        break;
    case TOON_PRESET_METALLIC_ARMOR:
        m.base_color[0] = 0.52f; m.base_color[1] = 0.31f; m.base_color[2] = 0.07f;
        m.shadow_tint[0] = 0.24f; m.shadow_tint[1] = 0.15f; m.shadow_tint[2] = 0.26f;
        m.spec_color[0] = 1.25f; m.spec_color[1] = 1.02f; m.spec_color[2] = 0.58f;
        m.spec_strength = 0.85f; m.spec_threshold = 0.78f; m.spec_softness = 0.03f;
        m.rim_strength = 0.45f; m.rim_threshold = 0.64f; m.matcap_mix = 0.36f;
        m.cel_softness = 0.025f; m.outline_width = 0.0048f;
        m.flags = TOON_MAT_METAL | TOON_MAT_MATCAP;
        break;
    case TOON_PRESET_CHIBI_PLASTIC:
        m.base_color[0] = 0.07f; m.base_color[1] = 0.42f; m.base_color[2] = 0.64f;
        m.shadow_tint[0] = 0.26f; m.shadow_tint[1] = 0.30f; m.shadow_tint[2] = 0.58f;
        m.spec_strength = 0.88f; m.spec_threshold = 0.78f; m.spec_softness = 0.025f;
        m.rim_strength = 0.44f; m.rim_threshold = 0.66f; m.outline_width = 0.0050f;
        break;
    case TOON_PRESET_FOLIAGE:
        m.base_color[0] = 0.085f; m.base_color[1] = 0.36f; m.base_color[2] = 0.10f;
        m.shadow_tint[0] = 0.18f; m.shadow_tint[1] = 0.34f; m.shadow_tint[2] = 0.36f;
        m.sss_color[0] = 0.58f; m.sss_color[1] = 0.86f; m.sss_color[2] = 0.16f;
        m.sss_strength = 0.42f; m.cel_midpoint = -0.04f; m.cel_softness = 0.06f;
        m.spec_strength = 0.0f; m.rim_strength = 0.26f; m.outline_width = 0.0040f;
        m.flags = TOON_MAT_FOLIAGE_SSS;
        break;
    case TOON_PRESET_INK_COMIC:
        m.base_color[0] = 0.74f; m.base_color[1] = 0.58f; m.base_color[2] = 0.38f;
        m.shadow_tint[0] = 0.24f; m.shadow_tint[1] = 0.26f; m.shadow_tint[2] = 0.38f;
        m.cel_softness = 0.02f; m.spec_strength = 0.55f; m.spec_softness = 0.02f;
        m.hatch_strength = 0.48f; m.outline_width = 0.0060f; m.outline_albedo_mix = 0.14f;
        m.flags = TOON_MAT_HALFTONE;
        break;
    default:
        break;
    }
    return m;
}

/* ------------------------------------------- CPU smooth normal baker */
typedef struct SmEntry {
    int32_t  kx, ky, kz;
    uint32_t used;
    float    nx, ny, nz;
} SmEntry;

static uint32_t sm_hash(int32_t x, int32_t y, int32_t z)
{
    uint32_t h = (uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ (uint32_t)z * 83492791u;
    h ^= h >> 16; h *= 0x85ebca6bu; h ^= h >> 13;
    return h;
}

void toon_compute_smooth_normals(const mu_shape *src, mu_vec3 *out_smooth)
{
    uint32_t n = src->npoints;
    if (!n) return;

    uint32_t cap = 16u;
    while (cap < n * 2u) cap <<= 1u;
    SmEntry *tab = (SmEntry *)calloc(cap, sizeof(SmEntry));
    uint32_t mask = cap - 1u;

    for (uint32_t i = 0; i < n; ++i)
    {
        int32_t kx = (int32_t)lrintf(src->verts[i].p[0] * 1024.0f);
        int32_t ky = (int32_t)lrintf(src->verts[i].p[1] * 1024.0f);
        int32_t kz = (int32_t)lrintf(src->verts[i].p[2] * 1024.0f);
        uint32_t slot = sm_hash(kx, ky, kz) & mask;
        while (tab[slot].used && !(tab[slot].kx == kx && tab[slot].ky == ky && tab[slot].kz == kz))
            slot = (slot + 1u) & mask;
        tab[slot].kx = kx; tab[slot].ky = ky; tab[slot].kz = kz;
        tab[slot].used = 1u;
        tab[slot].nx += src->verts[i].n[0];
        tab[slot].ny += src->verts[i].n[1];
        tab[slot].nz += src->verts[i].n[2];
    }

    for (uint32_t i = 0; i < n; ++i)
    {
        int32_t kx = (int32_t)lrintf(src->verts[i].p[0] * 1024.0f);
        int32_t ky = (int32_t)lrintf(src->verts[i].p[1] * 1024.0f);
        int32_t kz = (int32_t)lrintf(src->verts[i].p[2] * 1024.0f);
        uint32_t slot = sm_hash(kx, ky, kz) & mask;
        while (!(tab[slot].kx == kx && tab[slot].ky == ky && tab[slot].kz == kz))
            slot = (slot + 1u) & mask;
        float x = tab[slot].nx, y = tab[slot].ny, z = tab[slot].nz;
        float len = sqrtf(x * x + y * y + z * z);
        if (len > 1e-5f) { x /= len; y /= len; z /= len; }
        else { x = src->verts[i].n[0]; y = src->verts[i].n[1]; z = src->verts[i].n[2]; }
        out_smooth[i][0] = x; out_smooth[i][1] = y; out_smooth[i][2] = z;
    }
    free(tab);
}

size_t toon_shape_byte_size(const mu_shape *shape)
{
    return (size_t)shape->npoints * sizeof(ToonVertex) +
           (size_t)shape->ntriangles * 3u * sizeof(uint32_t) + 64u;
}

ToonMeshGpu toon_upload_shape(Gpu *g, Upload *up, Buffer arena_buf, size_t *cursor, const mu_shape *shape)
{
    (void)g;
    ToonMeshGpu out = {0};
    mu_shape tmp = *shape;
    if (tmp.npoints > 0 && mu_vec3_length(tmp.verts[0].n) < 1e-5f)
        mu_shape_compute_normals(&tmp);

    mu_vec3 *smooth = (mu_vec3 *)malloc((size_t)tmp.npoints * sizeof(mu_vec3));
    ToonVertex *tv  = (ToonVertex *)malloc((size_t)tmp.npoints * sizeof(ToonVertex));
    toon_compute_smooth_normals(&tmp, smooth);
    for (uint32_t i = 0; i < tmp.npoints; ++i)
    {
        tv[i].pos[0] = tmp.verts[i].p[0];
        tv[i].pos[1] = tmp.verts[i].p[1];
        tv[i].pos[2] = tmp.verts[i].p[2];
        tv[i].normal[0] = tmp.verts[i].n[0];
        tv[i].normal[1] = tmp.verts[i].n[1];
        tv[i].normal[2] = tmp.verts[i].n[2];
        tv[i].smooth_normal[0] = smooth[i][0];
        tv[i].smooth_normal[1] = smooth[i][1];
        tv[i].smooth_normal[2] = smooth[i][2];
        tv[i].uv[0] = tmp.verts[i].uv[0];
        tv[i].uv[1] = tmp.verts[i].uv[1];
        tv[i].pad = 0.0f;
    }

    size_t vb = (size_t)tmp.npoints * sizeof(ToonVertex);
    size_t ib = (size_t)tmp.ntriangles * 3u * sizeof(uint32_t);
    *cursor = (*cursor + 15u) & ~(size_t)15u;
    out.verts = (Range){ .buffer = arena_buf, .offset = *cursor, .size = vb };
    upload_buffer(up, out.verts, (DataSpan){ tv, (uint32_t)vb });
    *cursor += vb;
    *cursor = (*cursor + 15u) & ~(size_t)15u;
    out.indices = (Range){ .buffer = arena_buf, .offset = *cursor, .size = ib };
    upload_buffer(up, out.indices, (DataSpan){ tmp.triangles, (uint32_t)ib });
    *cursor += ib;
    out.index_count = tmp.ntriangles * 3u;

    /* Note: tv must outlive upload_end? upload_buffer copies into staging immediately. */
    free(smooth);
    free(tv);
    return out;
}

/* --------------------------------------------------- lifecycle */
ToonPipeline *toon_pipeline_create(Gpu *g, const ToonSettings *settings)
{
    ToonPipeline *tp = (ToonPipeline *)calloc(1, sizeof(ToonPipeline));
    tp->gpu = g;
    tp->msaa = (settings && settings->msaa) ? settings->msaa : 4u;
    tp->shadow_res = (settings && settings->shadow_res) ? settings->shadow_res : 2048u;

    ShaderId vs_sh  = shader_load_blob(g, &SH_NILO_TOON_PASS_VS_TOON_SHADOW);
    ShaderId vs_tn  = shader_load_blob(g, &SH_NILO_TOON_PASS_VS_TOON);
    ShaderId fs_tn  = shader_load_blob(g, &SH_NILO_TOON_PASS_FS_TOON);
    ShaderId vs_ol  = shader_load_blob(g, &SH_NILO_TOON_PASS_VS_TOON_OUTLINE);
    ShaderId fs_ol  = shader_load_blob(g, &SH_NILO_TOON_PASS_FS_TOON_OUTLINE);
    ShaderId vs_sky = shader_load_blob(g, &SH_NILO_TOON_PASS_VS_TOON_SKY);
    ShaderId fs_sky = shader_load_blob(g, &SH_NILO_TOON_PASS_FS_TOON_SKY);
    ShaderId vs_scr = shader_load_blob(g, &SH_NILO_TOON_PASS_VS_TOON_SCREEN);
    ShaderId fs_pre = shader_load_blob(g, &SH_NILO_TOON_PASS_FS_TOON_BLOOM_PRE);
    ShaderId fs_dn  = shader_load_blob(g, &SH_NILO_TOON_PASS_FS_TOON_BLOOM_DN);
    ShaderId fs_up  = shader_load_blob(g, &SH_NILO_TOON_PASS_FS_TOON_BLOOM_UP);
    ShaderId fs_cmp = shader_load_blob(g, &SH_NILO_TOON_PASS_FS_TOON_COMPOSITE);

    tp->p_shadow    = pipe_create(g, &(PipeDesc){ .name = "toon shadow",   .vertex = vs_sh });
    tp->p_toon      = pipe_create(g, &(PipeDesc){ .name = "toon lit",      .vertex = vs_tn,  .fragment = fs_tn });
    tp->p_outline   = pipe_create(g, &(PipeDesc){ .name = "toon outline",  .vertex = vs_ol,  .fragment = fs_ol });
    tp->p_sky       = pipe_create(g, &(PipeDesc){ .name = "toon sky",      .vertex = vs_sky, .fragment = fs_sky });
    tp->p_bloom_pre = pipe_create(g, &(PipeDesc){ .name = "toon blm pre",  .vertex = vs_scr, .fragment = fs_pre });
    tp->p_bloom_dn  = pipe_create(g, &(PipeDesc){ .name = "toon blm dn",   .vertex = vs_scr, .fragment = fs_dn });
    tp->p_bloom_up  = pipe_create(g, &(PipeDesc){ .name = "toon blm up",   .vertex = vs_scr, .fragment = fs_up });
    tp->p_composite = pipe_create(g, &(PipeDesc){ .name = "toon comp",     .vertex = vs_scr, .fragment = fs_cmp });

    tp->linear  = sampler_linear_clamp(g);
    tp->nearest = sampler_nearest_clamp(g);

    tp->shadow_map = image_create(g, &(ImageDesc){
        .name = "toon shadow", .width = tp->shadow_res, .height = tp->shadow_res,
        .format = FMT_D32F, .usage = IMG_ATTACH | IMG_SAMPLED
    });

    SampleCount sc = (SampleCount)tp->msaa;
    tp->ms_col = image_create(g, &(ImageDesc){ .name = "toon ms col", .format = FMT_RGBA16F,     .usage = IMG_ATTACH, .samples = sc, .transient = true });
    tp->ms_aux = image_create(g, &(ImageDesc){ .name = "toon ms aux", .format = FMT_RGBA16F,     .usage = IMG_ATTACH, .samples = sc, .transient = true });
    tp->ms_id  = image_create(g, &(ImageDesc){ .name = "toon ms id",  .format = FMT_RGBA8_UNORM, .usage = IMG_ATTACH, .samples = sc, .transient = true });
    tp->depth  = image_create(g, &(ImageDesc){ .name = "toon depth",  .format = FMT_D32F,        .usage = IMG_ATTACH, .samples = sc, .transient = true });

    tp->col    = image_create(g, &(ImageDesc){ .name = "toon col", .format = FMT_RGBA16F,     .usage = IMG_ATTACH | IMG_SAMPLED });
    tp->aux    = image_create(g, &(ImageDesc){ .name = "toon aux", .format = FMT_RGBA16F,     .usage = IMG_ATTACH | IMG_SAMPLED });
    tp->id     = image_create(g, &(ImageDesc){ .name = "toon id",  .format = FMT_RGBA8_UNORM, .usage = IMG_ATTACH | IMG_SAMPLED });
    tp->bloom  = image_create(g, &(ImageDesc){ .name = "toon blm", .frame_shift = 1, .mips = 4, .format = FMT_RGBA16F, .usage = IMG_ATTACH | IMG_SAMPLED });

    tp->st_shadow = draw_state_depth(SC_1);
    tp->st_shadow.depth_compare = CMP_LESS;
    tp->st_shadow.cull = CULL_BACK;
    tp->st_shadow_2sided = tp->st_shadow;
    tp->st_shadow_2sided.cull = CULL_NONE;

    tp->st_opaque  = draw_state_opaque((uint8_t)tp->msaa, CULL_BACK);
    tp->st_2sided  = draw_state_opaque((uint8_t)tp->msaa, CULL_NONE);
    tp->st_outline = draw_state_opaque((uint8_t)tp->msaa, CULL_FRONT);
    tp->st_sky     = draw_state_opaque((uint8_t)tp->msaa, CULL_NONE);
    tp->st_sky.depth_compare = CMP_GEQUAL;
    tp->st_sky.depth_write = 0;
    tp->st_add = (DrawState){ .blend = BLEND_ADD, .write_mask = 0xffff };

    return tp;
}

void toon_pipeline_destroy(ToonPipeline *tp)
{
    free(tp);
}

/* ----------------------------------------------------- render */
void toon_pipeline_render(ToonPipeline *tp, Fg *fg, const ToonSettings *settings,
                          const ToonFrameDesc *frame, Image target_out,
                          Image optional_shot, FgImage *out_fg_primary, FgImage *out_fg_shot)
{
    Gpu *g = tp->gpu;
    GpuInfo info = gpu_info(g);

    mu_mat4 vp, inv_vp, lview, lproj, lvp;
    mu_mat4_mul(frame->proj, frame->view, vp);
    mu_mat4_inverse(vp, inv_vp);

    mu_vec3 sun_d = { frame->sun_dir[0], frame->sun_dir[1], frame->sun_dir[2] };
    mu_vec3_normalize(sun_d, sun_d);
    mu_vec3 target = { 0.0f, 1.0f, 0.0f }, up = { 0.0f, 1.0f, 0.0f };
    mu_vec3 light_eye = { sun_d[0] * 30.0f, sun_d[1] * 30.0f, sun_d[2] * 30.0f };
    mu_mat4_look_at(lview, light_eye, target, up);
    float sr = frame->shadow_reach > 0.0f ? frame->shadow_reach : 12.0f;
    mu_mat4_ortho(lproj, -sr, sr, -sr, sr, 1.0f, 75.0f);
    for (int c = 0; c < 4; ++c)
        lproj[4 * c + 2] = 0.5f * lproj[4 * c + 2] + 0.5f * lproj[4 * c + 3];
    mu_mat4_mul(lproj, lview, lvp);

    /* Upload frame uniform block into ARENA_TRANSIENT */
    Range fr_r = arena_alloc(g, ARENA_TRANSIENT, sizeof(ToonFrameGpu), 16);
    ToonFrameGpu *fgpu = (ToonFrameGpu *)((uint8_t *)buffer_info(g, fr_r.buffer).mapped + fr_r.offset);
    uint64_t fr_addr = buffer_info(g, fr_r.buffer).address + fr_r.offset;

    memcpy(fgpu->view_proj, vp, sizeof(mu_mat4));
    memcpy(fgpu->inv_view_proj, inv_vp, sizeof(mu_mat4));
    memcpy(fgpu->view, frame->view, sizeof(mu_mat4));
    memcpy(fgpu->light_view_proj, lvp, sizeof(mu_mat4));
    mu_vec4_make(fgpu->camera, frame->eye[0], frame->eye[1], frame->eye[2], frame->fov_deg);
    mu_vec4_make(fgpu->viewport, (float)info.width, (float)info.height,
                 (float)info.height / (float)MU_MAX(info.width, 1u), frame->time_s);
    mu_vec4_make(fgpu->depth_cfg, frame->near_p, frame->far_p, 1.0f, 1.0f / (float)tp->shadow_res);
    mu_vec4_make(fgpu->sun_dir, sun_d[0], sun_d[1], sun_d[2], (2.0f * sr) / (float)tp->shadow_res);
    uint32_t n_al = MU_MIN(frame->add_light_count, 8u);
    mu_vec4_make(fgpu->sun_color, frame->sun_color[0], frame->sun_color[1], frame->sun_color[2], (float)n_al);
    mu_vec4_make(fgpu->sky_gi, frame->sky_gi[0], frame->sky_gi[1], frame->sky_gi[2], settings->gi_scale);
    mu_vec4_make(fgpu->ground_gi, frame->ground_gi[0], frame->ground_gi[1], frame->ground_gi[2], settings->outline_global_scale);
    mu_vec4_make(fgpu->sky_top, frame->sky_top[0], frame->sky_top[1], frame->sky_top[2], settings->fog_density);
    mu_vec4_make(fgpu->sky_mid, frame->sky_mid[0], frame->sky_mid[1], frame->sky_mid[2], settings->light_band_mix);
    mu_vec4_make(fgpu->sky_hor, frame->sky_horizon[0], frame->sky_horizon[1], frame->sky_horizon[2], settings->global_z_offset);
    mu_vec4_make(fgpu->fog_col, settings->fog_color[0], settings->fog_color[1], settings->fog_color[2], 0.0f);
    for (uint32_t i = 0; i < n_al; ++i)
    {
        const ToonAddLight *al = &frame->add_lights[i];
        mu_vec4_make(fgpu->lights[i].pos_range, al->pos[0], al->pos[1], al->pos[2], 1.0f / MU_MAX(al->range, 0.01f));
        mu_vec4_make(fgpu->lights[i].color_int, al->color[0], al->color[1], al->color[2], al->intensity);
    }

    /* Upload instance array into ARENA_TRANSIENT */
    uint32_t nobj = frame->object_count;
    Range ir = arena_alloc(g, ARENA_TRANSIENT, (size_t)nobj * sizeof(ToonInstanceGpu), 16);
    ToonInstanceGpu *igpu = (ToonInstanceGpu *)((uint8_t *)buffer_info(g, ir.buffer).mapped + ir.offset);
    uint64_t i_addr = buffer_info(g, ir.buffer).address + ir.offset;

    for (uint32_t i = 0; i < nobj; ++i)
    {
        const ToonObject *obj = &frame->objects[i];
        const ToonMaterial *m = &obj->mat;
        memcpy(igpu[i].model, obj->model, sizeof(mu_mat4));
        mu_vec4_make(igpu[i].base_mid, m->base_color[0], m->base_color[1], m->base_color[2], m->cel_midpoint);
        mu_vec4_make(igpu[i].shadow_soft, m->shadow_tint[0], m->shadow_tint[1], m->shadow_tint[2], m->cel_softness);
        mu_vec4_make(igpu[i].mid_width, m->midtone_tint[0], m->midtone_tint[1], m->midtone_tint[2], m->midtone_width);
        mu_vec4_make(igpu[i].spec_str, m->spec_color[0], m->spec_color[1], m->spec_color[2], m->spec_strength);
        mu_vec4_make(igpu[i].rim_str, m->rim_color[0], m->rim_color[1], m->rim_color[2], m->rim_strength);
        mu_vec4_make(igpu[i].sss_str, m->sss_color[0], m->sss_color[1], m->sss_color[2], m->sss_strength);
        mu_vec4_make(igpu[i].emis_recv, m->emission[0], m->emission[1], m->emission[2], m->receive_shadow);
        mu_vec4_make(igpu[i].outline_cw, m->outline_color[0], m->outline_color[1], m->outline_color[2], m->outline_width);
        mu_vec4_make(igpu[i].p0, m->spec_threshold, m->spec_softness, m->spec_shift, m->rim_threshold);
        mu_vec4_make(igpu[i].p1, m->rim_softness, m->rim_lit_gate, m->shadow_desat, m->occlusion);
        mu_vec4_make(igpu[i].p2, m->hatch_strength, m->z_offset, m->outline_albedo_mix, (float)(obj->outline_id ? obj->outline_id : (i + 1u)));
        mu_vec4_make(igpu[i].p3, m->gi_min, m->gi_max, m->light_clamp, (float)m->flags);
        mu_vec4_make(igpu[i].face_fwd, obj->face_fwd[0], obj->face_fwd[1], obj->face_fwd[2], m->matcap_mix);
        mu_vec4_make(igpu[i].face_right, obj->face_right[0], obj->face_right[1], obj->face_right[2], m->outline_screen_weight);
        igpu[i].tex_ids[0] = m->albedo_tex_id;
        igpu[i].tex_ids[1] = m->sdf_face_tex_id;
        igpu[i].tex_ids[2] = 0u;
        igpu[i].tex_ids[3] = m->sampler_id ? m->sampler_id : sampler_id(g, tp->linear);
    }

    FgImage fg_sh  = fg_import(fg, tp->shadow_map);
    FgImage fg_col = fg_import(fg, tp->col);
    FgImage fg_aux = fg_import(fg, tp->aux);
    FgImage fg_id  = fg_import(fg, tp->id);
    FgImage fg_msc = tp->msaa > 1u ? fg_import_ex(fg, tp->ms_col, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, false) : fg_col;
    FgImage fg_msa = tp->msaa > 1u ? fg_import_ex(fg, tp->ms_aux, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, false) : fg_aux;
    FgImage fg_msi = tp->msaa > 1u ? fg_import_ex(fg, tp->ms_id,  VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, false) : fg_id;
    FgImage fg_dep = fg_import_ex(fg, tp->depth, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, true);
    FgImage fg_blm = fg_import(fg, tp->bloom);
    FgBuffer fg_geom = fg_buf(fg, frame->geom_buffer);

    ToonDrawPush dp = {
        .frame_addr     = fr_addr,
        .shadow_map     = image_sampled_id(g, tp->shadow_map),
        .shadow_sampler = sampler_id(g, tp->nearest),
    };

    /* 1. Shadow depth pass */
    FG_PASS(fg, p, .name = "toon shadow", .pipe = tp->p_shadow,
            .depth = depth_clear(fg_sh, 1.0f),
            .buffers = { ssbo_use(fg_geom, FG_READ_STORAGE, STAGE_VERTEX) }) {
        for (uint32_t i = 0; i < nobj; ++i)
        {
            if (!frame->objects[i].cast_shadow) continue;
            set_state(p, frame->objects[i].two_sided ? tp->st_shadow_2sided : tp->st_shadow);
            dp.inst_addr     = i_addr + (uint64_t)i * sizeof(ToonInstanceGpu);
            dp.vertex_offset = (uint32_t)frame->objects[i].mesh.verts.offset;
            dp.index_offset  = (uint32_t)frame->objects[i].mesh.indices.offset;
            draw_idx_push(p, dp, frame->objects[i].mesh.index_count, 1);
        }
    }

    bool do_hull   = (settings->outline_mode == TOON_OUTLINE_INVERTED_HULL || settings->outline_mode == TOON_OUTLINE_HYBRID);
    bool do_screen = (settings->outline_mode == TOON_OUTLINE_SCREEN_EDGE   || settings->outline_mode == TOON_OUTLINE_HYBRID);

    /* 2. Forward Toon Lit + 3. Inverted-Hull Outline + 4. Sky dome */
    FG_PASS(fg, p, .name = "toon scene", .pipe = tp->p_toon,
            .colors = { rt_msaa(fg_msc, tp->msaa > 1u ? fg_col : FG_IMAGE_NIL, 0.0f, 0.0f, 0.0f, 1.0f),
                        rt_msaa(fg_msa, tp->msaa > 1u ? fg_aux : FG_IMAGE_NIL, 0.0f, 0.0f, 0.0f, 0.0f),
                        rt_msaa(fg_msi, tp->msaa > 1u ? fg_id  : FG_IMAGE_NIL, 0.0f, 0.0f, 0.0f, 0.0f) },
            .depth  = depth_clear(fg_dep, 0.0f),
            .images = { tex(fg_sh) },
            .buffers = { ssbo_use(fg_geom, FG_READ_STORAGE, STAGE_VERTEX) }) {
        for (uint32_t i = 0; i < nobj; ++i)
        {
            dp.inst_addr     = i_addr + (uint64_t)i * sizeof(ToonInstanceGpu);
            dp.vertex_offset = (uint32_t)frame->objects[i].mesh.verts.offset;
            dp.index_offset  = (uint32_t)frame->objects[i].mesh.indices.offset;
            set_state(p, frame->objects[i].two_sided ? tp->st_2sided : tp->st_opaque);
            draw_idx_push(p, dp, frame->objects[i].mesh.index_count, 1);
        }
        if (do_hull && settings->outline_global_scale > 0.001f)
        {
            bind_pipe(p, tp->p_outline);
            set_state(p, tp->st_outline);
            for (uint32_t i = 0; i < nobj; ++i)
            {
                if (!frame->objects[i].draw_outline || frame->objects[i].mat.outline_width <= 0.0f)
                    continue;
                dp.inst_addr     = i_addr + (uint64_t)i * sizeof(ToonInstanceGpu);
                dp.vertex_offset = (uint32_t)frame->objects[i].mesh.verts.offset;
                dp.index_offset  = (uint32_t)frame->objects[i].mesh.indices.offset;
                draw_idx_push(p, dp, frame->objects[i].mesh.index_count, 1);
            }
        }
        bind_pipe(p, tp->p_sky);
        set_state(p, tp->st_sky);
        draw_push(p, dp, 3, 1);
    }

    /* 5. 4-mip Karis bloom */
    ToonPostPush pp = {0};
    pp.linear_sampler = sampler_id(g, tp->linear);
    pp.art[3]         = settings->bloom_threshold;
    pp.split_sh[3]    = settings->bloom_knee;
    for (uint32_t i = 0; i < 4u; ++i)
    {
        ImageSub src = i ? SUB_MIP(tp->bloom, i - 1u, 1u) : SUB(tp->col);
        pp.texel[0] = 1.0f / (float)MU_MAX(info.width >> i, 1u);
        pp.texel[1] = 1.0f / (float)MU_MAX(info.height >> i, 1u);
        pp.color_map = image_sub_sampled_id(g, src);
        FG_PASS(fg, p, .name = i ? "toon blm dn" : "toon blm pre", .pipe = i ? tp->p_bloom_dn : tp->p_bloom_pre,
                .width = MU_MAX(info.width >> (i + 1u), 1u), .height = MU_MAX(info.height >> (i + 1u), 1u),
                .colors = { rt_mip(fg_blm, i, LOAD_DISCARD) },
                .images = { tex_mip(i ? fg_blm : fg_col, i ? i - 1u : 0u, 1u) }) {
            draw_push(p, pp, 3, 1);
        }
    }
    for (uint32_t i = 3u; i > 0u; --i)
    {
        pp.texel[0] = 1.0f / (float)MU_MAX(info.width >> (i + 1u), 1u);
        pp.texel[1] = 1.0f / (float)MU_MAX(info.height >> (i + 1u), 1u);
        pp.color_map = image_sub_sampled_id(g, SUB_MIP(tp->bloom, i, 1u));
        FG_PASS(fg, p, .name = "toon blm up", .pipe = tp->p_bloom_up, .state = tp->st_add,
                .width = MU_MAX(info.width >> i, 1u), .height = MU_MAX(info.height >> i, 1u),
                .colors = { rt_mip(fg_blm, i - 1u, LOAD_KEEP) },
                .images = { tex_mip(fg_blm, i, 1u) }) {
            draw_push(p, pp, 3, 1);
        }
    }

    /* 6. Composite + hybrid Roberts-cross outlines + halftone + split-tone + sRGB */
    mu_vec4_make(pp.texel, 1.0f / (float)info.width, 1.0f / (float)info.height,
                           1.0f / (float)info.width, 1.0f / (float)info.height);
    mu_vec4_make(pp.ink, settings->screen_ink_color[0], settings->screen_ink_color[1], settings->screen_ink_color[2],
                         do_screen ? settings->screen_edge_opacity : 0.0f);
    mu_vec4_make(pp.edges, settings->screen_edge_radius, settings->screen_depth_thresh,
                           settings->screen_normal_thresh, settings->screen_id_thresh);
    mu_vec4_make(pp.grade, settings->exposure, settings->bloom_strength,
                           settings->saturation, settings->vignette_radius);
    mu_vec4_make(pp.art, settings->halftone_strength, settings->paper_grain,
                         settings->split_tone_strength, settings->bloom_threshold);
    mu_vec4_make(pp.split_sh, settings->split_shadow[0], settings->split_shadow[1], settings->split_shadow[2], settings->bloom_knee);
    mu_vec4_make(pp.split_hi, settings->split_highlight[0], settings->split_highlight[1], settings->split_highlight[2],
                              do_hull ? 1.0f : 0.0f);
    pp.color_map = image_sampled_id(g, tp->col);
    pp.aux_map   = image_sampled_id(g, tp->aux);
    pp.id_map    = image_sampled_id(g, tp->id);
    pp.bloom_map = image_sub_sampled_id(g, SUB(tp->bloom));

    FgImage fg_pri = fg_swapchain(fg, target_out);
    FG_PASS(fg, p, .name = "toon comp", .pipe = tp->p_composite,
            .colors = { rt_write(fg_pri) },
            .images = { tex(fg_col), tex(fg_aux), tex(fg_id), tex(fg_blm) },
            .has_side_effects = true) {
        draw_push(p, pp, 3, 1);
    }
    if (out_fg_primary) *out_fg_primary = fg_pri;

    if (optional_shot.index != 0u)
    {
        FgImage fg_sh_out = fg_import_ex(fg, optional_shot, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, false);
        FG_PASS(fg, p, .name = "toon comp shot", .pipe = tp->p_composite,
                .colors = { rt_write(fg_sh_out) },
                .images = { tex(fg_col), tex(fg_aux), tex(fg_id), tex(fg_blm) },
                .has_side_effects = true) {
            draw_push(p, pp, 3, 1);
        }
        if (out_fg_shot) *out_fg_shot = fg_sh_out;
    }
}
