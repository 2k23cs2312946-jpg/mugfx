/* examples/bioluminescent_reef.slang — Bioluminescent Deep-Sea Coral & Abyss shader.
 * Uses mu_lib/mu/shaders/{optics,color_palette,noise,shadows,post,format}.slang. */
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
    float4   base;   /* rgb albedo, a = mat_kind (0=sand/rock,1=coral,2=shell,3=jelly_bell,4=tentacle/crystal) */
    float4   shade;  /* rgb bio_glow, a = gloss */
    float4   extra;  /* x id, y phase, z film_nm, w unused */
};

struct ScenePush
{
    float4x4  view_proj;
    float4x4  light_view_proj;
    float4    camera;     /* xyz, w time */
    float4    sun;        /* xyz dir, w shadow_texel_world */
    float4    sun_color;  /* rgb, w inv_shadow_size */
    float4    sky_color;  /* rgb, w mode (0=abyss,1=opal,2=thermal) */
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
    float4 texel; /* xy bloom src inv, zw frame inv */
    float4 grade; /* x exposure, y bloom, z sat, w mode */
    uint   color_map;
    uint   aux_map;
    uint   bloom_map;
    uint   linear_sampler;
    float  bloom_threshold;
    float  dispersion;
    float2 pad;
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
    float    t    = push.camera.w;
    float3   lp   = v.p;

    if (kind == 3u) {
        /* Jellyfish bell contraction pulse */
        float pulse = sin(t * 2.4 + inst.extra.y);
        float flare = 1.0 + 0.14 * pulse * mu_saturate(1.0 - lp.y * 0.8);
        lp.xz *= flare;
        lp.y  *= (1.0 - 0.08 * pulse);
    } else if (kind == 4u && inst.extra.z < 50.0) {
        /* Swaying tentacle current */
        float w = max(0.0, -lp.y) * 0.18;
        lp.x += sin(t * 2.1 + lp.y * 2.4 + inst.extra.y) * w;
        lp.z += cos(t * 1.7 + lp.y * 2.0 + inst.extra.y) * w;
    }

    SceneVaryings o;
    o.world    = mul(inst.model, float4(lp, 1.0)).xyz;
    o.local    = lp;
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

float water_caustics(float3 p, float t)
{
    float2 uv1 = p.xz * 0.55 + float2(t * 0.22, -t * 0.16);
    float2 uv2 = p.xz * 0.72 + float2(-t * 0.18, t * 0.25);
    float w1 = abs(sin(uv1.x * 3.1 + sin(uv1.y * 2.7)) + cos(uv1.y * 2.9));
    float w2 = abs(cos(uv2.x * 3.4 - cos(uv2.y * 3.1)) + sin(uv2.y * 2.6));
    float c  = pow(mu_saturate(1.0 - min(w1, w2) * 0.55), 5.0);
    return c * mu_saturate(0.3 + 0.7 * smoothstep(-1.5, 4.5, p.y + 1.5));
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
    float    NoV  = mu_saturate(dot(N, V));
    float    t    = push.camera.w;

    float3 alb = inst.base.rgb;
    float3 bio = inst.shade.rgb;
    float  ndl = mu_saturate(dot(N, L));
    float  caustic = water_caustics(i.world, t) * (0.35 + 0.65 * vis) * mu_saturate(N.y * 0.6 + 0.4);

    float3 col = float3(0.0);
    if (kind == 3u) {
        /* Bioluminescent translucent jellyfish bell with Airy thin-film soap interference */
        float thick = inst.extra.z + 110.0 * sin(i.uv.y * 12.0 - t * 2.2);
        float3 irid = mu_thin_film_soap(NoV, thick, 1.38, 1.8);
        float pulse = 0.65 + 0.35 * sin(t * 2.4 + inst.extra.y - i.uv.y * 4.0);
        float3 cos_glow = mu_cosine_palette(i.uv.y + t * 0.15, float3(0.5), float3(0.5), float3(1.0), float3(0.0, 0.33, 0.67));
        col = lerp(alb * 0.28, irid * 1.65 + bio * pulse, 0.55 + 0.45 * (1.0 - NoV)) + cos_glow * bio * (0.45 * pulse);
    } else if (kind == 4u) {
        /* Glowing vent crystals or trailing tentacles */
        float wave = 0.55 + 0.45 * sin(t * 2.8 - i.local.y * 3.5 + inst.extra.y);
        float rim = mu_fresnel_rim_power(NoV, 2.2);
        col = alb * (0.25 + 0.75 * ndl * vis) + bio * (0.75 + 1.15 * wave) + bio * rim * 0.9;
    } else {
        /* Seabed sand / karst coral arch / spiral shell with bioluminescent veins & caustics */
        float3 amb = lerp(float3(0.03, 0.08, 0.16), push.sky_color.rgb * 0.45, N.y * 0.5 + 0.5);
        col = alb * (push.sun_color.rgb * (ndl * vis * 0.85) + amb);
        col += push.sun_color.rgb * caustic * ((mode == 1u) ? 0.85 : 0.48);

        if (kind == 1u) {
            /* Coral polyps & glow veins via cosine palette */
            float vein = smoothstep(0.62, 0.88, sin(i.world.x * 5.2 + i.world.z * 4.8 + t * 1.4));
            col += bio * vein * (0.85 + 0.45 * (1.0 - NoV));
        } else if (kind == 2u) {
            /* Mother-of-pearl / nautilus iridescent sheen */
            float3 irid = mu_thin_film_airy(NoV, inst.extra.z + i.uv.x * 160.0, 1.48);
            col = lerp(col, col + irid * 0.65, 0.4 + 0.5 * (1.0 - NoV));
        }
        /* Local crystal / anemone point glow contribution */
        float vent1 = exp2(-length(i.world - float3(-2.6, 0.6,  1.2)) * 0.65);
        float vent2 = exp2(-length(i.world - float3( 2.8, 0.7, -1.0)) * 0.65);
        col += float3(0.18, 0.95, 0.88) * vent1 * 0.45 + float3(0.95, 0.32, 0.78) * vent2 * 0.45;
    }

    float view_dist = length(push.camera.xyz - i.world);
    float fog_f = 1.0 - exp(-max(view_dist - 4.0, 0.0) * push.fog_params.w);
    col = lerp(col, push.fog_params.rgb, mu_saturate(fog_f));

    if (mode == 2u) {
        /* Thermal / sonar abyssal visualization */
        col = mu_ramp_thermal(mu_saturate(mu_luma709(col) * 1.25));
    }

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
    uint   mode = uint(push.mode_info.x + 0.5);
    float  t    = push.camera.w;

    float  h = clamp(dir.y * 0.5 + 0.5, 0.0, 1.0);
    float3 sky = lerp(push.horizon.rgb, push.mid_sky.rgb, smoothstep(0.32, 0.62, h));
    sky = lerp(sky, push.zenith.rgb, smoothstep(0.58, 0.96, h));

    /* Underwater godrays shimmering down from water surface */
    float az = atan2(dir.x, dir.z);
    float rays = pow(mu_saturate(0.5 + 0.5 * sin(az * 7.0 + t * 0.45) * cos(az * 5.0 - t * 0.3)), 3.0);
    sky += float3(0.14, 0.42, 0.55) * rays * smoothstep(0.35, 0.95, h) * 0.42;
    if (mode == 2u) sky = mu_ramp_thermal(mu_luma709(sky));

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
    MuDispersionUV disp = mu_schlick_dispersion_uv(i.uv, float2(0.5, 0.5), push.dispersion, 0.35);
    float r = col_m.SampleLevel(s, disp.r, 0.0).r;
    float g = col_m.SampleLevel(s, disp.g, 0.0).g;
    float b = col_m.SampleLevel(s, disp.b, 0.0).b;
    float3 col = float3(r, g, b);
    float3 bloom = g_textures[NonUniformResourceIndex(push.bloom_map)].SampleLevel(s, i.uv, 0.0).rgb;

    col += bloom * push.grade.y;
    col = mu_tonemap_aces(col * push.grade.x);
    col = mu_saturation(col, push.grade.z);
    col = mu_vignette(col, i.uv, 0.28, 0.42);
    return float4(mu_linear_to_srgb_fast(mu_saturate(col)), 1.0);
}
