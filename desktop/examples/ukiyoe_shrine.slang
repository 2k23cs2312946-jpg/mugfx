/* examples/ukiyoe_shrine.slang — Ukiyo-e Woodblock & Sumi-e Shrine shader.
 * Uses mu_lib/mu/shaders/{npr_ink,color_palette,stylized,shadows,noise,post,format}.slang. */
#include "../../mu_lib/mu/shaders/common.slang"
#include "../../mu_lib/mu/shaders/dispatch.slang"
#include "../../mu_lib/mu/shaders/toon.slang"
#include "../../mu_lib/mu/shaders/npr_ink.slang"
#include "../../mu_lib/mu/shaders/color_palette.slang"
#include "../../mu_lib/mu/shaders/stylized.slang"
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
    float4   base;   /* rgb albedo, a = mat_kind (0=stone,1=foliage,2=water,3=lantern,4=vermilion) */
    float4   shade;  /* rgb shadow tint, a = gloss */
    float4   extra;  /* x id, y ink_weight, z ao, w unused */
};

struct ScenePush
{
    float4x4  view_proj;
    float4x4  light_view_proj;
    float4    camera;     /* xyz, w time */
    float4    sun;        /* xyz dir, w shadow_texel_world */
    float4    sun_color;  /* rgb, w inv_shadow_size */
    float4    sky_color;  /* rgb, w mode (0=ukiyoe,1=sumi,2=dusk) */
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
    float4   mode_info; /* x mode */
};

struct PostPush
{
    float4 texel; /* xy bloom src inv, zw frame inv */
    float4 ink;   /* rgb ink, a opacity */
    float4 paper; /* rgb paper tint, a hatch_strength */
    float4 grade; /* x exposure, y bloom, z sat, w mode */
    uint   color_map;
    uint   aux_map;
    uint   id_map;
    uint   bloom_map;
    uint   linear_sampler;
    uint   nearest_sampler;
    float  bloom_threshold;
    float  pad;
};

struct SceneVaryings
{
    float4 clip   : SV_Position;
    float3 world  : POSITION0;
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
    float    t    = push.camera.w;

    SceneVaryings o;
    o.world  = mul(inst.model, float4(v.p, 1.0)).xyz;
    o.normal = cross(cols[1], cols[2]) * v.n.x
             + cross(cols[2], cols[0]) * v.n.y
             + cross(cols[0], cols[1]) * v.n.z;
    if (kind == 1u) {
        float breeze = max(0.0, v.p.y) * 0.035 * sin(t * 1.4 + o.world.x * 0.8 + o.world.z * 0.6);
        o.world.x += breeze;
    } else if (kind == 2u) {
        float r = length(o.world.xz);
        o.world.y += sin(r * 2.2 - t * 2.1) * 0.025 + cos(o.world.x * 1.7 + t * 1.5) * 0.015;
    }
    o.uv       = v.uv;
    o.clip     = mul(push.view_proj, float4(o.world, 1.0));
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
    uint     mode = uint(push.sky_color.w + 0.5);
    float3   N    = mu_safe_normalize(i.normal);
    float3   L    = mu_safe_normalize(push.sun.xyz);
    float3   V    = mu_safe_normalize(push.camera.xyz - i.world);
    float    vis  = shadow_vis(push, i.world, N);
    float    ndl  = dot(N, L);
    float    diff = ndl * 0.5 + 0.5;
    float    lit_val = min(smoothstep(0.36, 0.44, diff), vis);

    float3 alb = inst.base.rgb;
    float3 shd = inst.shade.rgb;
    /* Subtle carved woodblock grain on stone/bridge/torii */
    float wood_wave = sin(i.world.y * 14.0 + mu_fbm4(i.world.xz * 2.5, 2.0, 0.5) * 4.5);
    float grain_band = smoothstep(0.2, 0.9, wood_wave) * 0.06;

    float3 col;
    if (kind == 3u) {
        /* Glowing paper lantern chamber */
        float glow = (mode == 2u) ? 2.4 : 1.35;
        col = alb * glow;
    } else if (kind == 2u) {
        /* Pond water with stylized Hokusai wave bands + lantern reflections */
        float t = push.camera.w;
        float dist_center = length(i.world.xz);
        float ripples = sin(dist_center * 5.2 - t * 2.4 + mu_fbm4(i.world.xz * 0.9, 2.0, 0.5) * 3.0);
        float crest = smoothstep(0.72, 0.88, ripples);
        float3 R = reflect(-V, mu_safe_normalize(N + float3(ripples * 0.04, 0.0, ripples * 0.04)));
        float sky_fres = mu_pow5(1.0 - mu_saturate(dot(N, V)));
        float3 base_w = lerp(shd, alb, smoothstep(-0.3, 0.5, ripples));
        float3 spec_foam = (mode == 2u) ? float3(1.10, 0.72, 0.34) : float3(0.95, 0.96, 0.92);
        col = lerp(base_w, spec_foam * 0.82, crest * 0.55 + sky_fres * 0.25);
        /* Warm lantern reflection pools on dusk water */
        float l1 = exp2(-length(i.world.xz - float2(-2.2, 2.3)) * 1.15);
        float l2 = exp2(-length(i.world.xz - float2( 2.2, 2.3)) * 1.15);
        col += float3(1.0, 0.55, 0.18) * (l1 + l2) * ((mode == 2u) ? 0.65 : 0.18);
    } else {
        /* Woodblock 3-step print shading */
        float b1 = smoothstep(0.28, 0.34, diff * lerp(0.55, 1.0, vis));
        float b2 = smoothstep(0.62, 0.68, diff * lerp(0.45, 1.0, vis));
        float3 mid = lerp(shd, alb, 0.68);
        col = lerp(shd, mid, b1);
        col = lerp(col, alb * push.sun_color.rgb, b2);
        col *= 1.0 - grain_band * ((kind == 4u) ? 0.6 : 1.0);

        float rim = pow(1.0 - mu_saturate(dot(N, V)), 3.2) * lit_val;
        col += push.sun_color.rgb * rim * 0.18;
        col *= lerp(0.62, 1.0, inst.extra.z);
    }

    if (mode == 1u) {
        /* Sumi-e ink wash: sculptural monochrome + cross-hatching, preserving vermilion torii seal */
        float luma = mu_luma709(col);
        float curvature = length(fwidth(N));
        float hatch = mu_hatch_weighted(i.clip.xy * 0.08, luma, curvature * 0.45, 1.6, 0.85);
        float3 paper = float3(0.95, 0.91, 0.82);
        float3 ink   = float3(0.08, 0.08, 0.09);
        float3 mono  = lerp(ink, paper, smoothstep(0.05, 0.88, luma));
        mono = lerp(mono, ink, hatch * (1.0 - lit_val * 0.7) * 0.42);
        col = (kind == 4u) ? lerp(mono, col * 1.15, 0.82) : mono;
    }

    float view_dist = length(push.camera.xyz - i.world);
    float fog_f = 1.0 - exp(-max(view_dist - 10.0, 0.0) * push.fog_params.w);
    col = lerp(col, push.fog_params.rgb, mu_saturate(fog_f * 0.65));

    float id_h = inst.extra.x;
    float3 enc_id = float3(frac(id_h * 0.1031), frac(id_h * 0.1030), frac(id_h * 0.0973));
    SceneTargets out;
    out.color = float4(col, 1.0);
    out.aux   = float4(N * 0.5 + 0.5, i.depth);
    out.id    = float4(enc_id, inst.extra.y);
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
    uint   mode = uint(push.mode_info.x + 0.5);

    float h = mu_saturate(dir.y);
    float3 sky = lerp(push.horizon.rgb, push.mid_sky.rgb, smoothstep(0.0, 0.28, h));
    sky = lerp(sky, push.zenith.rgb, smoothstep(0.24, 0.85, h));

    /* Woodblock sunrise/moon disc */
    float3 L = mu_safe_normalize(push.sun.xyz);
    float  sd = dot(dir, L);
    float  sun_disc = smoothstep(0.9965, 0.9975, sd);
    float3 disc_col = (mode == 2u) ? float3(1.15, 0.95, 0.72) : float3(0.96, 0.34, 0.20);
    sky = lerp(sky, disc_col, sun_disc * 0.85);

    /* Distant Mt. Fuji woodblock cone + snow cap along -Z framed within sky horizon */
    float az = atan2(dir.x, -dir.z);
    float fuji_x = az * 1.95 - 0.12;
    float fuji_h = max(-0.08, 0.135 * exp(-fuji_x * fuji_x * 6.5) - 0.015);
    float foot_h = 0.018 + 0.014 * sin(az * 4.0 + 0.5) + 0.008 * cos(az * 9.0);
    if (dir.y > -0.10 && dir.y < fuji_h) {
        float snow = smoothstep(fuji_h - 0.042, fuji_h - 0.015, dir.y + 0.007 * sin(az * 28.0));
        float3 mtn = (mode == 1u) ? float3(0.32, 0.32, 0.33) : lerp(float3(0.14, 0.22, 0.38), push.horizon.rgb, 0.32);
        float3 cap = (mode == 1u) ? float3(0.94, 0.91, 0.84) : float3(0.95, 0.93, 0.90);
        sky = lerp(mtn, cap, snow);
    } else if (dir.y > -0.10 && dir.y < foot_h) {
        float3 ridge = (mode == 1u) ? float3(0.45, 0.44, 0.42) : lerp(push.horizon.rgb, float3(0.18, 0.24, 0.36), 0.45);
        sky = ridge;
    }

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
    SamplerState near_s = g_samplers[NonUniformResourceIndex(push.nearest_sampler)];
    SamplerState lin_s  = g_samplers[NonUniformResourceIndex(push.linear_sampler)];
    Texture2D col_map = g_textures[NonUniformResourceIndex(push.color_map)];
    Texture2D aux_map = g_textures[NonUniformResourceIndex(push.aux_map)];
    Texture2D id_map  = g_textures[NonUniformResourceIndex(push.id_map)];

    float3 col   = col_map.SampleLevel(lin_s, i.uv, 0.0).rgb;
    float3 bloom = g_textures[NonUniformResourceIndex(push.bloom_map)].SampleLevel(lin_s, i.uv, 0.0).rgb;
    float2 px    = push.texel.zw * 1.15;

    float4 ac  = aux_map.SampleLevel(near_s, i.uv, 0.0);
    float4 idc = id_map.SampleLevel(near_s, i.uv, 0.0);

    float4 a_tl = aux_map.SampleLevel(near_s, i.uv + float2(-px.x,-px.y), 0.0);
    float4 a_tc = aux_map.SampleLevel(near_s, i.uv + float2(  0.0,-px.y), 0.0);
    float4 a_tr = aux_map.SampleLevel(near_s, i.uv + float2( px.x,-px.y), 0.0);
    float4 a_ml = aux_map.SampleLevel(near_s, i.uv + float2(-px.x,  0.0), 0.0);
    float4 a_mr = aux_map.SampleLevel(near_s, i.uv + float2( px.x,  0.0), 0.0);
    float4 a_bl = aux_map.SampleLevel(near_s, i.uv + float2(-px.x, px.y), 0.0);
    float4 a_bc = aux_map.SampleLevel(near_s, i.uv + float2(  0.0, px.y), 0.0);
    float4 a_br = aux_map.SampleLevel(near_s, i.uv + float2( px.x, px.y), 0.0);

    float sobel = mu_edge_depth_normal_sobel(
        a_tl.w, a_tc.w, a_tr.w, a_ml.w, ac.w, a_mr.w, a_bl.w, a_bc.w, a_br.w,
        a_tl.xyz * 2.0 - 1.0, a_tc.xyz * 2.0 - 1.0, a_tr.xyz * 2.0 - 1.0,
        a_ml.xyz * 2.0 - 1.0,                       a_mr.xyz * 2.0 - 1.0,
        a_bl.xyz * 2.0 - 1.0, a_bc.xyz * 2.0 - 1.0, a_br.xyz * 2.0 - 1.0,
        0.18, 1.35);

    /* Restrict ink & pigment pooling strictly to geometry or immediate silhouette edge */
    float geo_hit = max(step(0.05, ac.w), max(step(0.05, a_tc.w), max(step(0.05, a_bc.w), max(step(0.05, a_ml.w), step(0.05, a_mr.w)))));
    float weight = idc.a * geo_hit;
    float edge_ring = mu_woodblock_edge_ring(sobel, step(0.05, ac.w), 0.24);
    col *= edge_ring;
    col = lerp(col, push.ink.rgb, mu_saturate(sobel * weight * push.ink.a));

    col += bloom * push.grade.y;
    col = mu_tonemap_neutral(col * push.grade.x);
    col = mu_saturation(col, push.grade.z);

    /* Washi paper warmth without grainy speckle noise */
    col = lerp(col, col * push.paper.rgb, 0.28);
    col = mu_vignette(col, i.uv, 0.16, 0.38);
    return float4(mu_linear_to_srgb_fast(mu_saturate(col)), 1.0);
}
