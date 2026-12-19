/* examples/retro_lighthouse.slang — PS1 / CRT / VHS Coastal Lighthouse Cove shader.
 * Uses mu_lib/mu/shaders/{retro,optics,color_palette,shadows,noise,post,format}.slang. */
#include "../../mu_lib/mu/shaders/common.slang"
#include "../../mu_lib/mu/shaders/dispatch.slang"
#include "../../mu_lib/mu/shaders/retro.slang"
#include "../../mu_lib/mu/shaders/optics.slang"
#include "../../mu_lib/mu/shaders/color_palette.slang"
#include "../../mu_lib/mu/shaders/shadows.slang"
#include "../../mu_lib/mu/shaders/noise.slang"
#include "../../mu_lib/mu/shaders/post.slang"
#include "../../mu_lib/mu/shaders/format.slang"

[[vk::binding(0, 0)]] Texture2D         g_textures[];
[[vk::binding(1, 0)]] SamplerState      g_samplers[];
[[vk::binding(3, 0)]] ByteAddressBuffer g_data;

struct Vertex { float3 p; float3 n; float2 uv; };

struct Instance
{
    float4x4 model;
    float4   base;   /* rgb albedo, a = mat_kind (0=rock/wood,1=lighthouse_striped,2=ocean,3=lantern_glow,4=beam) */
    float4   shade;  /* rgb shade/stripe2, a = phase */
    float4   extra;  /* x id, y beam_angle, z ao, w unused */
};

struct ScenePush
{
    float4x4  view_proj;
    float4x4  light_view_proj;
    float4    camera;     /* xyz, w time */
    float4    sun;        /* xyz dir, w shadow_texel_world */
    float4    sun_color;  /* rgb, w inv_shadow_size */
    float4    sky_color;  /* rgb, w mode (0=ps1,1=crt,2=vhs) */
    float4    fog_params; /* rgb fog, w density */
    Instance *instances;
    uint      vertex_offset;
    uint      index_offset;
    uint      shadow_map;
    uint      shadow_sampler;
};

struct SkyPush
{
    float4x4 inv_view_proj;
    float4   camera;
    float4   sun;
    float4   zenith;
    float4   mid_sky;
    float4   horizon;
    float4   mode_info;
};

struct PostPush
{
    float4 texel;
    float4 grade; /* x exposure, y bloom, z sat, w mode */
    uint   color_map;
    uint   aux_map;
    uint   bloom_map;
    uint   linear_sampler;
    uint   nearest_sampler;
    float  bloom_threshold;
    float  time;
    float  pad;
};

struct SceneVaryings
{
    float4 clip   : SV_Position;
    float3 world  : POSITION0;
    float3 local  : POSITION1;
    float3 normal : NORMAL0;
    float2 uv     : TEXCOORD0;
    float  depth  : DEPTH0;
    nointerpolation uint instance : INSTANCE0;
};

struct ScreenVaryings
{
    float4 clip : SV_Position;
    float2 uv   : TEXCOORD0;
};

struct SceneTargets
{
    float4 color : SV_Target0;
    float4 aux   : SV_Target1;
    float4 id    : SV_Target2;
};

[shader("vertex")]
SceneVaryings vs_scene(uint vertex_id : SV_VertexID, uint instance_id : SV_InstanceID,
                       uniform ScenePush push)
{
    uint     idx  = g_data.Load<uint>(push.index_offset + vertex_id * 4u);
    Vertex   v    = g_data.Load<Vertex>(push.vertex_offset + idx * 32u);
    Instance inst = push.instances[instance_id];
    float3x3 cols = transpose((float3x3)inst.model);
    uint     kind = uint(inst.base.a + 0.5);
    uint     mode = uint(push.sky_color.w + 0.5);
    float    t    = push.camera.w;

    SceneVaryings o;
    o.world  = mul(inst.model, float4(v.p, 1.0)).xyz;
    o.local  = v.p;
    o.normal = cross(cols[1], cols[2]) * v.n.x
             + cross(cols[2], cols[0]) * v.n.y
             + cross(cols[0], cols[1]) * v.n.z;
    if (kind == 2u) {
        o.world.y += sin(o.world.x * 1.3 + t * 2.2) * 0.14 + cos(o.world.z * 1.5 - t * 1.8) * 0.10;
    }
    o.uv   = v.uv;
    o.clip = mul(push.view_proj, float4(o.world, 1.0));
    if (mode == 0u && kind != 4u) {
        o.clip = mu_ps1_snap_clip(o.clip, float2(160.0, 90.0));
    }
    o.depth    = o.clip.w;
    o.instance = instance_id;
    return o;
}

[shader("vertex")]
float4 vs_shadow(uint vertex_id : SV_VertexID, uint instance_id : SV_InstanceID,
                 uniform ScenePush push) : SV_Position
{
    uint     idx   = g_data.Load<uint>(push.index_offset + vertex_id * 4u);
    Vertex   v     = g_data.Load<Vertex>(push.vertex_offset + idx * 32u);
    Instance inst  = push.instances[instance_id];
    float3   world = mul(inst.model, float4(v.p, 1.0)).xyz;
    return mul(push.light_view_proj, float4(world, 1.0));
}

float shadow_vis(ScenePush push, float3 world, float3 N)
{
    Texture2D    map  = g_textures[NonUniformResourceIndex(push.shadow_map)];
    SamplerState samp = g_samplers[NonUniformResourceIndex(push.shadow_sampler)];
    float3       p    = mu_normal_offset(world, N, push.sun.xyz, push.sun.w, 1.6);
    float4       clip = mul(push.light_view_proj, float4(p, 1.0));
    float2       uv   = mu_mad(clip.xy, MU_NDC_TO_UV, float2(0.5));
    float        ref  = clip.z - 0.0012;
    float        o    = push.sun_color.w;
    float4       lit  = mu_shadow_compare4(map.GatherRed(samp, uv + float2(-o, -o)), ref, 1.0)
                      + mu_shadow_compare4(map.GatherRed(samp, uv + float2( o, -o)), ref, 1.0)
                      + mu_shadow_compare4(map.GatherRed(samp, uv + float2(-o,  o)), ref, 1.0)
                      + mu_shadow_compare4(map.GatherRed(samp, uv + float2( o,  o)), ref, 1.0);
    return (lit.x + lit.y + lit.z + lit.w) * 0.0625;
}

[shader("fragment")]
SceneTargets fs_scene(SceneVaryings i, uniform ScenePush push)
{
    Instance inst = push.instances[i.instance];
    uint     kind = uint(inst.base.a + 0.5);
    float3   N    = mu_safe_normalize(i.normal);
    float3   L    = mu_safe_normalize(push.sun.xyz);
    float3   V    = mu_safe_normalize(push.camera.xyz - i.world);
    float    vis  = shadow_vis(push, i.world, N);
    float    ndl  = mu_saturate(dot(N, L));
    float    t    = push.camera.w;

    float3 col;
    if (kind == 4u) {
        /* Translucent sweeping volumetric lighthouse beam */
        float fade = smoothstep(-2.4, 2.2, i.local.y);
        float rim  = pow(mu_saturate(abs(dot(N, V))), 1.4);
        col = inst.base.rgb * (0.45 * fade * rim);
    } else if (kind == 3u) {
        col = inst.base.rgb * 2.8;
    } else {
        float3 alb = inst.base.rgb;
        if (kind == 1u) {
            /* Crisp horizontal lighthouse warning stripes */
            float band = step(0.5, frac(i.uv.y * 4.5));
            alb = lerp(inst.base.rgb, inst.shade.rgb, band);
        }
        /* Lighthouse beam sweep hitting rocks, house & waves */
        float3 beam_origin = float3(0.0, 4.95, 0.0);
        float3 beam_dir = float3(cos(inst.extra.y), -0.18, sin(inst.extra.y));
        float3 to_pt = i.world - beam_origin;
        float  along = max(dot(to_pt, beam_dir), 0.0);
        float  perp  = length(to_pt - beam_dir * along);
        float  spot  = smoothstep(0.45 + along * 0.34, 0.05 + along * 0.14, perp) * exp(-along * 0.065) * step(1.2, along);

        float3 moon_lit = push.sun_color.rgb * (ndl * vis);
        float3 amb = lerp(float3(0.04, 0.06, 0.14), push.sky_color.rgb * 0.45, N.y * 0.5 + 0.5);
        col = alb * (moon_lit + amb) + alb * float3(1.5, 1.32, 0.85) * spot * (0.45 + 0.55 * mu_saturate(dot(N, -beam_dir)));

        if (kind == 2u) {
            float fres = mu_pow5(1.0 - mu_saturate(dot(N, V)));
            float foam = smoothstep(0.09, 0.18, i.world.y);
            col = lerp(col, float3(0.52, 0.72, 0.88), fres * 0.45 + foam * 0.32);
        }
        /* Warm keeper's cottage window spill */
        float win_glow = exp2(-length(i.world - float3(1.9, 1.25, 0.4)) * 0.85);
        col += float3(1.1, 0.65, 0.22) * win_glow * 0.35;
        col *= lerp(0.65, 1.0, inst.extra.z);
    }

    float view_dist = length(push.camera.xyz - i.world);
    float fog_f = 1.0 - exp(-max(view_dist - 10.0, 0.0) * push.fog_params.w);
    if (kind != 4u)
        col = lerp(col, push.fog_params.rgb, mu_saturate(fog_f * 0.75));

    float id_h = inst.extra.x;
    SceneTargets out;
    out.color = float4(col, 1.0);
    out.aux   = float4(N * 0.5 + 0.5, i.depth);
    out.id    = float4(frac(id_h * 0.1031), frac(id_h * 0.1030), frac(id_h * 0.0973), 1.0);
    return out;
}

[shader("vertex")]
ScreenVaryings vs_sky(uint id : SV_VertexID)
{
    ScreenVaryings o;
    o.clip = float4(mu_fullscreen_triangle_pos(id).xy, 0.0, 1.0);
    o.uv   = mu_fullscreen_triangle_uv(id);
    return o;
}

[shader("fragment")]
SceneTargets fs_sky(ScreenVaryings i, uniform SkyPush push)
{
    float2 ndc = float2(i.uv.x * 2.0 - 1.0, 1.0 - i.uv.y * 2.0);
    float4 wp  = mul(push.inv_view_proj, float4(ndc, 0.0, 1.0));
    float3 dir = mu_safe_normalize(wp.xyz / wp.w - push.camera.xyz);
    float  h   = mu_saturate(dir.y);
    float3 sky = lerp(push.horizon.rgb, push.mid_sky.rgb, smoothstep(0.0, 0.32, h));
    sky = lerp(sky, push.zenith.rgb, smoothstep(0.28, 0.85, h));

    /* Full moon + crisp retro star grid in upper sky */
    float3 L = mu_safe_normalize(push.sun.xyz);
    float  moon = smoothstep(0.9965, 0.9978, dot(dir, L));
    float  halo = pow(mu_saturate(dot(dir, L)), 18.0);
    sky += float3(0.75, 0.84, 1.0) * halo * 0.35 + float3(1.1, 1.12, 1.08) * moon;

    float2 star_cell = floor(float2(atan2(dir.x, dir.z) * 48.0, dir.y * 64.0));
    float  sh = mu_hash01(uint3(uint2(star_cell + 256.0), 19u));
    sky += float3(0.75, 0.82, 0.95) * step(0.992, sh) * smoothstep(0.12, 0.45, dir.y);

    SceneTargets out;
    out.color = float4(sky, 1.0);
    out.aux   = float4(0.0, 0.0, 0.0, 0.0);
    out.id    = float4(0.0, 0.0, 0.0, 0.0);
    return out;
}

[shader("vertex")]
ScreenVaryings vs_screen(uint id : SV_VertexID)
{
    ScreenVaryings o;
    o.clip = float4(mu_fullscreen_triangle_pos(id).xy, 0.0, 1.0);
    o.uv   = mu_fullscreen_triangle_uv(id);
    return o;
}

float3 tap_col(PostPush push, float2 uv, float2 off)
{
    return g_textures[NonUniformResourceIndex(push.color_map)].SampleLevel(
        g_samplers[NonUniformResourceIndex(push.linear_sampler)], uv + off * push.texel.xy, 0.0).rgb;
}

float3 down13(PostPush push, float2 uv, bool prefilter)
{
    float3 t[13];
    t[0]  = tap_col(push, uv, float2(-2,-2)); t[1]  = tap_col(push, uv, float2(0,-2)); t[2]  = tap_col(push, uv, float2(2,-2));
    t[3]  = tap_col(push, uv, float2(-2, 0)); t[4]  = tap_col(push, uv, float2(0, 0)); t[5]  = tap_col(push, uv, float2(2, 0));
    t[6]  = tap_col(push, uv, float2(-2, 2)); t[7]  = tap_col(push, uv, float2(0, 2)); t[8]  = tap_col(push, uv, float2(2, 2));
    t[9]  = tap_col(push, uv, float2(-1,-1)); t[10] = tap_col(push, uv, float2(1,-1));
    t[11] = tap_col(push, uv, float2(-1, 1)); t[12] = tap_col(push, uv, float2(1, 1));
    [ForceUnroll]
    for (int k = 0; k < 13; ++k)
        t[k] = select(prefilter, mu_karis_weight(mu_bloom_threshold(t[k], push.bloom_threshold, 0.5)), t[k]);
    return mu_bloom_downsample13(t[0], t[1], t[2], t[3], t[4], t[5], t[6], t[7], t[8], t[9], t[10], t[11], t[12]);
}

[shader("fragment")] float4 fs_bloom_pre(ScreenVaryings i, uniform PostPush push) : SV_Target0 { return float4(down13(push, i.uv, true), 1.0); }
[shader("fragment")] float4 fs_bloom_dn(ScreenVaryings i, uniform PostPush push) : SV_Target0 { return float4(down13(push, i.uv, false), 1.0); }

[shader("fragment")]
float4 fs_bloom_up(ScreenVaryings i, uniform PostPush push) : SV_Target0
{
    SamplerState s = g_samplers[NonUniformResourceIndex(push.linear_sampler)];
    Texture2D m = g_textures[NonUniformResourceIndex(push.color_map)];
    float2 o = push.texel.xy;
    return float4(mu_bloom_upsample9(
        m.SampleLevel(s, i.uv + float2(-o.x,-o.y), 0.0).rgb, m.SampleLevel(s, i.uv + float2(0,-o.y), 0.0).rgb, m.SampleLevel(s, i.uv + float2(o.x,-o.y), 0.0).rgb,
        m.SampleLevel(s, i.uv + float2(-o.x, 0.0), 0.0).rgb, m.SampleLevel(s, i.uv, 0.0).rgb,                      m.SampleLevel(s, i.uv + float2(o.x, 0.0), 0.0).rgb,
        m.SampleLevel(s, i.uv + float2(-o.x, o.y), 0.0).rgb, m.SampleLevel(s, i.uv + float2(0, o.y), 0.0).rgb, m.SampleLevel(s, i.uv + float2(o.x, o.y), 0.0).rgb), 1.0);
}

[shader("fragment")]
float4 fs_composite(ScreenVaryings i, uniform PostPush push) : SV_Target0
{
    SamplerState lin_s  = g_samplers[NonUniformResourceIndex(push.linear_sampler)];
    SamplerState near_s = g_samplers[NonUniformResourceIndex(push.nearest_sampler)];
    Texture2D    col_m  = g_textures[NonUniformResourceIndex(push.color_map)];
    Texture2D    blm_m  = g_textures[NonUniformResourceIndex(push.bloom_map)];
    uint         mode   = uint(push.grade.w + 0.5);

    float3 col;
    float  bezel = 1.0;

    if (mode == 0u) {
        /* PS1 low-res nearest grid + RGB555 Bayer bit-crush */
        float2 ps1_res = float2(320.0, 180.0);
        float2 suv = mu_ps1_texel_snap(i.uv, ps1_res);
        col = col_m.SampleLevel(near_s, suv, 0.0).rgb + blm_m.SampleLevel(lin_s, suv, 0.0).rgb * push.grade.y;
        col = mu_tonemap_neutral(col * push.grade.x);
        col = mu_saturation(col, push.grade.z);
        col = mu_rgb555_dither(mu_linear_to_srgb_fast(mu_saturate(col)), suv * ps1_res, 0.85);
        return float4(col, 1.0);
    } else if (mode == 1u) {
        /* Curved Trinitron CRT tube + scanlines + RGB aperture grille */
        float2 cuv = mu_crt_barrel_uv(i.uv, 0.14);
        bezel = mu_crt_mask_bounds(cuv);
        col = col_m.SampleLevel(lin_s, cuv, 0.0).rgb + blm_m.SampleLevel(lin_s, cuv, 0.0).rgb * (push.grade.y * 1.35);
        col = mu_tonemap_neutral(col * push.grade.x);
        col = mu_saturation(col, push.grade.z);
        col *= mu_crt_scanline(cuv, 240.0, 0.28, 1.25);
        col *= mu_crt_aperture_grille(i.clip.xy, 0.35);
        col *= bezel;
    } else {
        /* VHS camcorder tracking tear, chroma lag & rolling hum bar */
        float2 uv_j = mu_vhs_uv_jitter(i.uv, push.time, 0.0022, 0.72, 0.012);
        float2 uv_c = mu_vhs_chroma_shift(uv_j, push.time, 3.2, push.texel.z);
        float r = col_m.SampleLevel(lin_s, uv_c, 0.0).r;
        float g = col_m.SampleLevel(lin_s, uv_j, 0.0).g;
        float b = col_m.SampleLevel(lin_s, uv_j - (uv_c - uv_j), 0.0).b;
        col = float3(r, g, b) + blm_m.SampleLevel(lin_s, uv_j, 0.0).rgb * push.grade.y;
        col *= mu_vhs_rolling_bar(uv_j.y, push.time, 0.18, 0.09, 0.16);
        col = mu_tonemap_neutral(col * push.grade.x);
        col = mu_saturation(col, push.grade.z * 0.92);
        float lum = mu_luma709(col);
        float n_lum = mu_vhs_noise_luma(lum, i.clip.xy, push.time, 0.035);
        col *= (n_lum * mu_safe_rcp(max(lum, 1e-3)));
    }

    col = mu_vignette(col, i.uv, 0.25, 0.40);
    return float4(mu_linear_to_srgb_fast(mu_saturate(col)), 1.0);
}
