/* examples/ghibli_windmill.slang — Ghibli Windmill Hill & Drifting Cloudsea shader.
 * Uses mu_lib/mu/shaders/{nilo_toon,proc_clouds,stylized,color_palette,shadows,post,format}.slang. */
#include "../../mu_lib/mu/shaders/common.slang"
#include "../../mu_lib/mu/shaders/dispatch.slang"
#include "../../mu_lib/mu/shaders/nilo_toon.slang"
#include "../../mu_lib/mu/shaders/proc_clouds.slang"
#include "../../mu_lib/mu/shaders/stylized.slang"
#include "../../mu_lib/mu/shaders/color_palette.slang"
#include "../../mu_lib/mu/shaders/shadows.slang"
#include "../../mu_lib/mu/shaders/post.slang"
#include "../../mu_lib/mu/shaders/format.slang"

[[vk::binding(0, 0)]] Texture2D         g_textures[];
[[vk::binding(1, 0)]] SamplerState      g_samplers[];
[[vk::binding(3, 0)]] ByteAddressBuffer g_data;

struct Vertex { float3 p; float3 n; float2 uv; };

struct Instance
{
    float4x4 model;
    float4   base;   /* rgb albedo, a = mat_kind (0=stone/wood,1=meadow/canopy,2=water,3=warm_win,4=sail_cloth) */
    float4   shade;  /* rgb shadow tint, a = gloss */
    float4   extra;  /* x id, y ink_weight, z ao, w phase */
};

struct ScenePush
{
    float4x4  view_proj;
    float4x4  light_view_proj;
    float4    camera;     /* xyz, w time */
    float4    sun;        /* xyz dir, w shadow_texel_world */
    float4    sun_color;  /* rgb, w inv_shadow_size */
    float4    sky_color;  /* rgb, w mode (0=noon,1=golden,2=twilight) */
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
    float4   cloud_tint; /* rgb sunlit cloud, a mode */
};

struct PostPush
{
    float4 texel;
    float4 ink;   /* rgb, a opacity */
    float4 grade; /* x exposure, y bloom, z sat, w mode */
    uint   color_map;
    uint   aux_map;
    uint   id_map;
    uint   bloom_map;
    uint   linear_sampler;
    float  bloom_threshold;
    float2 pad;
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
        float sway = max(0.0, v.p.y) * 0.045 * sin(t * 2.2 + o.world.x * 0.6 + o.world.z * 0.4 + inst.extra.w);
        o.world.x += sway;
    } else if (kind == 4u) {
        /* Gentle sail cloth billow */
        float billow = sin(t * 3.8 + v.p.y * 2.2) * 0.04 * smoothstep(0.1, 0.9, abs(v.p.y));
        o.world.z += billow;
    } else if (kind == 2u) {
        o.world.y += sin(o.world.x * 1.4 + t * 1.9) * 0.025 + cos(o.world.z * 1.6 - t * 1.5) * 0.02;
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
    float3   H    = mu_safe_normalize(L + V);
    float    vis  = shadow_vis(push, i.world, N);
    float    ndl  = dot(N, L);
    float    t    = push.camera.w;

    float3 alb = inst.base.rgb;
    float3 shd = inst.shade.rgb;
    float3 col;

    if (kind == 3u) {
        float g = (mode == 2u) ? 2.4 : 1.15;
        col = alb * g;
    } else if (kind == 2u) {
        /* Ghibli mirror-sky meadow river */
        float3 n_w  = mu_safe_normalize(N + float3(sin(i.world.x * 3.1 + t * 2.2) * 0.04, 0.0, cos(i.world.z * 2.8 - t * 1.9) * 0.04));
        float  fres = mu_pow5(1.0 - mu_saturate(dot(n_w, V)));
        float  spec = pow(mu_saturate(dot(n_w, H)), 64.0) * vis;
        float3 sky_refl = lerp(push.sky_color.rgb * 1.25, push.sun_color.rgb * 0.85, fres);
        col = lerp(shd, alb, 0.55) * (0.45 + 0.55 * vis) + sky_refl * (0.28 + 0.65 * fres) + push.sun_color.rgb * spec * 0.75;
    } else {
        /* Painted Ghibli stylized cel ramp + warm/cool hemisphere GI */
        float cel = smoothstep(-0.08, 0.14, ndl) * vis;
        float3 lit_col = alb * push.sun_color.rgb * 0.95;
        float3 shd_col = lerp(shd, alb * push.sky_color.rgb * 0.58, 0.42);
        col = lerp(shd_col, lit_col, cel);

        if (kind == 1u) {
            /* Sunlit meadow clover/dandelion dapple + backlit grass rim */
            float mottle = smoothstep(0.45, 0.78, mu_fbm4(i.world.xz * 0.75, 2.0, 0.5));
            col = lerp(col, col * float3(1.08, 1.12, 0.86), mottle * cel * 0.45);
            float back = pow(mu_saturate(dot(V, -L)), 2.5) * 0.25 * vis;
            col += float3(0.55, 0.78, 0.24) * back;
        }
        float rim = smoothstep(0.42, 0.72, 1.0 - mu_saturate(dot(N, V))) * max(0.2, cel);
        col += push.sun_color.rgb * rim * 0.22;
        if (mode == 2u) {
            float win = exp2(-length(i.world - float3(0.0, 1.35, 1.45)) * 0.55);
            col += float3(1.0, 0.66, 0.25) * win * 0.38;
        }
        col *= lerp(0.66, 1.0, inst.extra.z);
    }

    float view_dist = length(push.camera.xyz - i.world);
    float fog_f = 1.0 - exp(-max(view_dist - 12.0, 0.0) * push.fog_params.w);
    col = lerp(col, push.fog_params.rgb, mu_saturate(fog_f * 0.65));

    float id_h = inst.extra.x;
    SceneTargets out;
    out.color = float4(col, 1.0);
    out.aux   = float4(N * 0.5 + 0.5, i.depth);
    out.id    = float4(frac(id_h * 0.1031), frac(id_h * 0.1030), frac(id_h * 0.0973), inst.extra.y);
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
    float  t   = push.camera.w;

    float h = mu_saturate(dir.y);
    float3 sky = lerp(push.horizon.rgb, push.mid_sky.rgb, smoothstep(0.0, 0.28, h));
    sky = lerp(sky, push.zenith.rgb, smoothstep(0.24, 0.85, h));

    /* Multi-bank Ghibli painted cumulus castles + stratus + cirrus across horizon */
    float sky_y = max(dir.y, 0.04);
    float2 cloud_p = dir.xz / (sky_y * 2.2 + 0.28);
    float c1 = mu_cloud_cumulus((cloud_p - float2(-0.45, -1.05)) * 0.65, t * 0.15, 2.2, 11u);
    float c2 = mu_cloud_cumulus((cloud_p - float2( 0.55, -1.15)) * 0.70, t * 0.12, 2.0, 23u);
    float c3 = mu_cloud_cumulus((cloud_p - float2( 0.05, -1.45)) * 0.55, t * 0.10, 1.8, 37u);
    float stratus = mu_cloud_stratus(cloud_p * 0.45, t * 0.18, 2.1, 17u);
    float cirrus  = mu_cloud_cirrus(cloud_p * 0.28, t * 0.08, 1.6, 0.9, 0.3, 29u);
    float horizon_fade = smoothstep(0.03, 0.20, dir.y);
    float raw_cloud = max(max(c1, c2), c3) * 1.35 + stratus * 0.45 + cirrus * 0.25;
    float puff = smoothstep(0.14, 0.48, raw_cloud) * horizon_fade;
    float3 cl_shad = lerp(push.mid_sky.rgb, push.horizon.rgb, 0.35) * 0.74;
    float3 cl_col  = lerp(cl_shad, push.cloud_tint.rgb, smoothstep(0.18, 0.62, raw_cloud + dir.y * 0.35));
    sky = lerp(sky, cl_col, puff * 0.95);

    /* Distant atmospheric mountain silhouettes along horizon */
    float az = atan2(dir.x, dir.z);
    float m_h = 0.035 + 0.028 * sin(az * 3.0 + 0.6) + 0.016 * cos(az * 7.0 - 0.4);
    if (dir.y > -0.02 && dir.y < m_h) {
        sky = lerp(push.horizon.rgb, push.mid_sky.rgb * 0.65, 0.45);
    }

    /* Warm sun halo */
    float sd = mu_saturate(dot(dir, mu_safe_normalize(push.sun.xyz)));
    sky += push.cloud_tint.rgb * pow(sd, 24.0) * 0.55;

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
    SamplerState s = g_samplers[NonUniformResourceIndex(push.linear_sampler)];
    Texture2D col_m = g_textures[NonUniformResourceIndex(push.color_map)];
    Texture2D aux_m = g_textures[NonUniformResourceIndex(push.aux_map)];
    Texture2D id_m  = g_textures[NonUniformResourceIndex(push.id_map)];

    float3 col   = col_m.SampleLevel(s, i.uv, 0.0).rgb;
    float4 ac    = aux_m.SampleLevel(s, i.uv, 0.0);
    float3 bloom = g_textures[NonUniformResourceIndex(push.bloom_map)].SampleLevel(s, i.uv, 0.0).rgb;

    if (push.ink.a > 0.001 && ac.w > 0.05) {
        float2 px = push.texel.zw * 1.1;
        float4 a00 = aux_m.SampleLevel(s, i.uv + float2(-px.x,-px.y), 0.0);
        float4 a11 = aux_m.SampleLevel(s, i.uv + float2( px.x, px.y), 0.0);
        float4 a01 = aux_m.SampleLevel(s, i.uv + float2(-px.x, px.y), 0.0);
        float4 a10 = aux_m.SampleLevel(s, i.uv + float2( px.x,-px.y), 0.0);
        float4 idc = id_m.SampleLevel(s, i.uv, 0.0);
        float dg = mu_edge_roberts_depth(a00.w, a11.w, a01.w, a10.w, ac.w, 0.14);
        float ng = mu_edge_roberts_normal(a00.xyz * 2.0 - 1.0, a11.xyz * 2.0 - 1.0, a01.xyz * 2.0 - 1.0, a10.xyz * 2.0 - 1.0, 0.85);
        float min_w = min(step(0.05, a00.w), min(step(0.05, a11.w), min(step(0.05, a01.w), step(0.05, a10.w))));
        float ink = max(dg, ng * 0.45 * min_w) * idc.a * push.ink.a;
        col = lerp(col, push.ink.rgb, mu_saturate(ink));
    }

    col += bloom * push.grade.y;
    col = mu_film_stock(col * push.grade.x, 0.24, 0.14, 1.45);
    col = mu_saturation(col, push.grade.z);
    col = mu_vignette(col, i.uv, 0.14, 0.36);
    return float4(mu_linear_to_srgb_fast(mu_saturate(col)), 1.0);
}
