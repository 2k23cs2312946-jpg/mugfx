#pragma once

/* toon_pipeline.h — reusable NiloCat-grade toon/cel-shading renderer for mugfx.
 * ============================================================================
 *  Reproduces and expands ColinLeung-NiloCat/UnityURPToonLitShaderExample:
 *    - Dual-edge / 3-band cel ramp, chromatic shadows, clamped indirect GI
 *    - Analytic & textured rotation-invariant Anime Face SDF shadows
 *    - Dual-band anisotropic hair "angel-ring" specular highlight
 *    - Stylized Fresnel rim (key-light gated) + warm terminator SSS
 *    - Quantized additional point lights (up to 8 dynamic lights)
 *    - Inverted-hull outlines with CPU-baked smooth normals, FOV & distance
 *      invariant width, smart albedo tinting, and reverse-Z Z-offset
 *    - Hybrid screen-space Roberts-cross depth/normal/ID outlines
 *    - Shadow cross-hatch, AM halftone overlay, Karis bloom, split-tone grade
 * ==========================================================================*/

#include "fg.h"
#include "../mu_lib/mu/mu_math.h"
#include "../mu_lib/mu/mu_shapes.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Material flag bits — mirror MU_TOON_FLAG_* in mu_lib/mu/shaders/nilo_toon.slang */
enum {
    TOON_MAT_IS_FACE      = 1u << 0,
    TOON_MAT_HAIR_SPEC    = 1u << 1,
    TOON_MAT_METAL        = 1u << 2,
    TOON_MAT_FOLIAGE_SSS  = 1u << 3,
    TOON_MAT_SHADOW_HATCH = 1u << 4,
    TOON_MAT_HALFTONE     = 1u << 5,
    TOON_MAT_MATCAP       = 1u << 6,
    TOON_MAT_UNLIT        = 1u << 7
};

typedef enum ToonOutlineMode {
    TOON_OUTLINE_OFF           = 0,
    TOON_OUTLINE_INVERTED_HULL = 1,
    TOON_OUTLINE_SCREEN_EDGE   = 2,
    TOON_OUTLINE_HYBRID        = 3
} ToonOutlineMode;

typedef enum ToonPreset {
    TOON_PRESET_ANIME_SKIN = 0,
    TOON_PRESET_ANIME_FACE,
    TOON_PRESET_ANIME_HAIR,
    TOON_PRESET_CEL_CLOTH,
    TOON_PRESET_METALLIC_ARMOR,
    TOON_PRESET_CHIBI_PLASTIC,
    TOON_PRESET_FOLIAGE,
    TOON_PRESET_INK_COMIC,
    TOON_PRESET_COUNT
} ToonPreset;

/* 48-byte pulled geometry vertex with baked position-averaged smooth normal */
typedef struct ToonVertex {
    float pos[3];
    float normal[3];
    float smooth_normal[3];
    float uv[2];
    float pad;
} ToonVertex;

typedef struct ToonMeshGpu {
    Range    verts;
    Range    indices;
    uint32_t index_count;
} ToonMeshGpu;

typedef struct ToonMaterial {
    float base_color[3];
    float shadow_tint[3];
    float midtone_tint[3];
    float spec_color[3];
    float rim_color[3];
    float sss_color[3];
    float emission[3];
    float outline_color[3];

    float cel_midpoint;
    float cel_softness;
    float midtone_width;
    float receive_shadow;
    float shadow_desat;
    float occlusion;

    float spec_strength;
    float spec_threshold;
    float spec_softness;
    float spec_shift;

    float rim_strength;
    float rim_threshold;
    float rim_softness;
    float rim_lit_gate;

    float sss_strength;
    float hatch_strength;
    float matcap_mix;
    float outline_width;
    float outline_albedo_mix;
    float outline_screen_weight;
    float z_offset;
    float gi_min;
    float gi_max;
    float light_clamp;

    uint32_t flags;
    uint32_t albedo_tex_id;   /* bindless image_sampled_id or 0 */
    uint32_t sdf_face_tex_id; /* bindless image_sampled_id or 0 (uses analytic SDF) */
    uint32_t sampler_id;
} ToonMaterial;

typedef struct ToonAddLight {
    float pos[3];
    float range;
    float color[3];
    float intensity;
} ToonAddLight;

typedef struct ToonObject {
    ToonMeshGpu  mesh;
    mu_mat4      model;
    ToonMaterial mat;
    float        face_fwd[3];
    float        face_right[3];
    uint32_t     outline_id;
    bool         two_sided;
    bool         cast_shadow;
    bool         draw_outline;
} ToonObject;

typedef struct ToonSettings {
    uint32_t        msaa;                 /* 1 or 4 (default 4) */
    uint32_t        shadow_res;           /* default 2048 */
    ToonOutlineMode outline_mode;         /* default TOON_OUTLINE_HYBRID */
    float           outline_global_scale; /* default 1.0 */
    float           screen_edge_opacity;  /* default 0.72 */
    float           screen_edge_radius;   /* default 1.15 px */
    float           screen_depth_thresh;  /* default 0.08 */
    float           screen_normal_thresh; /* default 0.34 */
    float           screen_id_thresh;     /* default 0.14 */
    float           screen_ink_color[3];
    float           global_z_offset;      /* default 0.0 */
    float           gi_scale;             /* default 1.0 */
    float           light_band_mix;       /* additional-light cel banding 0..1 */
    float           exposure;             /* default 1.0 */
    float           bloom_strength;       /* default 0.18 */
    float           bloom_threshold;      /* default 1.05 */
    float           bloom_knee;           /* default 0.45 */
    float           saturation;           /* default 1.06 */
    float           vignette_radius;      /* default 0.85 */
    float           halftone_strength;    /* global post halftone 0..1 */
    float           paper_grain;          /* subtle paper tooth 0..0.08 */
    float           split_tone_strength;  /* 0..1 */
    float           split_shadow[3];
    float           split_highlight[3];
    float           fog_color[3];
    float           fog_density;
} ToonSettings;

typedef struct ToonFrameDesc {
    mu_mat4             view;
    mu_mat4             proj;
    mu_vec3             eye;
    float               fov_deg;
    float               near_p;
    float               far_p;
    float               time_s;
    float               shadow_reach;
    float               sun_dir[3];
    float               sun_color[3];
    float               sky_gi[3];
    float               ground_gi[3];
    float               sky_top[3];
    float               sky_mid[3];
    float               sky_horizon[3];
    const ToonAddLight *add_lights;
    uint32_t            add_light_count;
    const ToonObject   *objects;
    uint32_t            object_count;
    Buffer              geom_buffer;
} ToonFrameDesc;

typedef struct ToonPipeline ToonPipeline;

/* Populate sensible production defaults. */
ToonSettings toon_settings_default(void);
ToonMaterial toon_material_preset(ToonPreset preset);

/* Compute position-averaged smooth normals for gap-free inverted-hull outlines. */
void toon_compute_smooth_normals(const mu_shape *src, mu_vec3 *out_smooth);

/* Pack and upload a mu_shape as ToonVertex[] + uint32_t[] into ARENA_DEVICE. */
ToonMeshGpu toon_upload_shape(Gpu *g, Upload *up, Buffer arena_buf, size_t *cursor, const mu_shape *shape);
size_t      toon_shape_byte_size(const mu_shape *shape);

/* Create/destroy pipeline resources (targets, shaders, samplers, pipes). */
ToonPipeline *toon_pipeline_create(Gpu *g, const ToonSettings *settings);
void          toon_pipeline_destroy(ToonPipeline *tp);

/* Record all passes (shadow, forward toon, inverted-hull outline, sky, bloom, composite). */
void toon_pipeline_render(ToonPipeline *tp, Fg *fg, const ToonSettings *settings,
                          const ToonFrameDesc *frame, Image target_out,
                          Image optional_shot, FgImage *out_fg_primary, FgImage *out_fg_shot);

#ifdef __cplusplus
}
#endif
