/* examples/kinetic_gallery.slang — Kinetic Iridescent Sculpture Hall shader.
 * Uses mu_lib/mu/shaders/{optics,color_palette,shadows,noise,post,format}.slang. */
#include "../../mu_lib/mu/shaders/common.slang"
#include "../../mu_lib/mu/shaders/dispatch.slang"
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
    float4   base;   /* rgb albedo, a = mat_kind (0=marble_floor,1=pedestal/arch,2=irid_sculpture,3=brass) */
    float4   shade;  /* rgb film tint, a = roughness */
    float4   extra;  /* x id, y film_nm, z ao, w unused */
};

struct ScenePush
{
    float4x4  view_proj;
    float4x4  light_view_proj;
    float4    camera;     /* xyz, w time */
    float4    sun;        /* xyz dir, w shadow_texel_world */
    float4    sun_color;  /* rgb, w inv_shadow_size */
    float4    sky_color;  /* rgb, w mode (0=bismuth,1=opal,2=chrome) */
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
    float  bloom_threshold;
    float3 pad;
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
    SceneVaryings o;
    o.world    = mul(inst.model, float4(v.p, 1.0)).xyz;
    o.local    = v.p;
    o.normal   = cross(cols[1], cols[2]) * v.n.x
               + cross(cols[2], cols[0]) * v.n.y
               + cross(cols[0], cols[1]) * v.n.z;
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

float3 studio_env(float3 R, float3 zenith, float3 hor)
{
    float h = R.y * 0.5 + 0.5;
    float3 env = lerp(hor * 0.45, zenith, smoothstep(0.35, 0.85, h));
    /* Crisp overhead gallery skylight strips */
    float sky_strip = smoothstep(0.72, 0.88, R.y) * smoothstep(0.15, 0.45, abs(sin(atan2(R.x, R.z) * 3.0)));
    env += float3(1.15, 1.12, 1.08) * sky_strip * 0.85;
    return env;
}

[shader("fragment")]
SceneTargets fs_scene(SceneVaryings i, uniform ScenePush push, bool is_front : SV_IsFrontFace)
{
    Instance inst = push.instances[i.instance];
    uint     kind = uint(inst.base.a + 0.5);
    uint     mode = uint(push.sky_color.w + 0.5);
    float3   N    = mu_safe_normalize(i.normal) * (is_front ? 1.0 : -1.0);
    float3   L    = mu_safe_normalize(push.sun.xyz);
    float3   V    = mu_safe_normalize(push.camera.xyz - i.world);
    float3   H    = mu_safe_normalize(L + V);
    float3   R    = reflect(-V, N);
    float    vis  = shadow_vis(push, i.world, N);
    float    NoV  = mu_saturate(dot(N, V));
    float    NoL  = mu_saturate(dot(N, L));
    float    t    = push.camera.w;

    float3 env_col = studio_env(R, push.sky_color.rgb * 1.4, push.fog_params.rgb);
    float3 col;

    if (kind == 2u) {
        /* Dichroic / bismuth thin-film iridescent sculpture */
        float wave_nm = inst.extra.y + 180.0 * sin(i.uv.x * 12.566 + i.uv.y * 6.283 + t * 0.65);
        float ior = (mode == 1u) ? 1.38 : 1.52;
        float3 irid = mu_thin_film_airy(NoV, wave_nm, ior);
        float3 base_metal = (mode == 1u) ? lerp(float3(0.86, 0.84, 0.88), irid, 0.82)
                          : (mode == 2u) ? lerp(float3(0.75, 0.78, 0.84), irid, 0.35)
                                         : lerp(float3(0.16, 0.16, 0.22), irid * 1.35, 0.92);
        float  rough = clamp(inst.shade.a, 0.08, 0.45);
        float3 F     = mu_fresnel_roughness(NoV, base_metal, rough);
        float  spec  = pow(mu_saturate(dot(N, H)), lerp(140.0, 24.0, rough)) * vis;
        col = base_metal * (0.28 + 0.72 * NoL * vis) * push.sun_color.rgb
            + F * env_col * 0.95
            + push.sun_color.rgb * lerp(float3(1.0), irid, 0.65) * spec * 1.25;
    } else if (kind == 3u) {
        /* Polished warm brass / gold kinetic frame */
        float3 F = mu_fresnel_roughness(NoV, inst.base.rgb, 0.14);
        float  spec = pow(mu_saturate(dot(N, H)), 96.0) * vis;
        col = inst.base.rgb * (0.25 + 0.75 * NoL * vis) * push.sun_color.rgb + F * env_col + push.sun_color.rgb * spec * 1.1;
    } else {
        /* Museum floor (with subtle concentric terrazzo seams + sheen) & travertine pedestals */
        float3 alb = inst.base.rgb;
        if (kind == 0u) {
            float rad = length(i.world.xz);
            float rings = smoothstep(0.02, 0.05, abs(frac(rad * 0.35) - 0.5));
            float vein  = mu_fbm4(i.world.xz * 0.45, 2.0, 0.5) * 0.10;
            alb *= lerp(0.84, 1.0, rings) * (0.94 + vein);
        }
        float3 fres = mu_fresnel_roughness(NoV, float3(0.04), inst.shade.a);
        float  spec = pow(mu_saturate(dot(N, H)), lerp(72.0, 14.0, inst.shade.a)) * vis;
        float3 amb  = lerp(inst.shade.rgb, push.sky_color.rgb * 0.45, N.y * 0.5 + 0.5);
        col = alb * (push.sun_color.rgb * (NoL * vis) + amb) + fres * env_col * ((kind == 0u) ? 0.85 : 0.25) + push.sun_color.rgb * spec * 0.35;
        col *= lerp(0.65, 1.0, inst.extra.z);
    }

    float view_dist = length(push.camera.xyz - i.world);
    float fog_f = 1.0 - exp(-max(view_dist - 14.0, 0.0) * push.fog_params.w);
    col = lerp(col, push.fog_params.rgb, mu_saturate(fog_f * 0.6));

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
    float  h   = mu_saturate(dir.y * 0.5 + 0.5);
    float3 sky = lerp(push.horizon.rgb, push.mid_sky.rgb, smoothstep(0.30, 0.62, h));
    sky = lerp(sky, push.zenith.rgb, smoothstep(0.58, 0.96, h));
    /* Oculus skylight halo overhead */
    float oculus = smoothstep(0.84, 0.94, dir.y);
    sky += float3(0.45, 0.44, 0.42) * oculus;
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
    float3 col   = g_textures[NonUniformResourceIndex(push.color_map)].SampleLevel(s, i.uv, 0.0).rgb;
    float3 bloom = g_textures[NonUniformResourceIndex(push.bloom_map)].SampleLevel(s, i.uv, 0.0).rgb;

    col += bloom * push.grade.y;
    col = mu_film_stock(col * push.grade.x, 0.16, 0.10, 1.55);
    col = mu_saturation(col, push.grade.z);
    col = mu_vignette(col, i.uv, 0.22, 0.40);
    return float4(mu_linear_to_srgb_fast(mu_saturate(col)), 1.0);
}
