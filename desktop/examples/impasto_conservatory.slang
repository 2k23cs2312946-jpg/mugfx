/* examples/impasto_conservatory.slang — Oil-Impasto Conservatory (Anisotropic Kuwahara).
 * Uses mu_lib/mu/shaders/{kuwahara,color_palette,lighting,shadows,noise,post,format}.slang. */
#include "../../mu_lib/mu/shaders/common.slang"
#include "../../mu_lib/mu/shaders/dispatch.slang"
#include "../../mu_lib/mu/shaders/kuwahara.slang"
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
    float4   base;   /* rgb albedo, a = mat_kind (0=stone/wood,1=foliage,2=water,3=lantern,4=terracotta) */
    float4   shade;  /* rgb bounce tint, a = gloss */
    float4   extra;  /* x id, y phase, z ao, w unused */
};

struct ScenePush
{
    float4x4  view_proj;
    float4x4  light_view_proj;
    float4    camera;     /* xyz, w time */
    float4    sun;        /* xyz dir, w shadow_texel_world */
    float4    sun_color;  /* rgb, w inv_shadow_size */
    float4    sky_color;  /* rgb, w mode (0=oil,1=pastel,2=gouache) */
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
};

struct PostPush
{
    float4 texel; /* xy src inv, zw frame inv */
    float4 brush; /* x radius, y anisotropy, z sharpness, w impasto_spec */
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
        o.world.x += max(0.0, v.p.y) * 0.03 * sin(t * 1.5 + o.world.z * 0.8 + inst.extra.y);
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
    float3   N    = mu_safe_normalize(i.normal);
    float3   L    = mu_safe_normalize(push.sun.xyz);
    float3   V    = mu_safe_normalize(push.camera.xyz - i.world);
    float3   H    = mu_safe_normalize(L + V);
    float    vis  = shadow_vis(push, i.world, N);
    float    ndl  = mu_saturate(dot(N, L));
    float    t    = push.camera.w;

    float3 alb = inst.base.rgb;
    float3 shd = inst.shade.rgb;
    /* Rich painterly pigment variation for Kuwahara brush clustering */
    float stroke_mottle = mu_fbm4(i.world.xz * 2.2 + float2(i.world.y * 1.4, -i.world.y), 2.0, 0.5);
    alb *= lerp(0.82, 1.18, stroke_mottle);
    if (kind == 4u) {
        float2 cell = floor(i.world.xz * 1.4);
        float h = mu_hash01(uint3(uint2(cell + 100.0), 7u));
        float tile_edge = smoothstep(0.02, 0.06, min(frac(i.world.x * 1.4), frac(i.world.z * 1.4)));
        alb *= lerp(0.74, 1.16, h) * lerp(0.68, 1.0, tile_edge);
    }

    float3 col;
    if (kind == 3u) {
        col = alb * 2.1;
    } else {
        float wrap = mu_saturate((dot(N, L) + 0.35) / 1.35);
        float3 direct = push.sun_color.rgb * (ndl * vis);
        float3 amb = lerp(shd * 0.75, push.sky_color.rgb * 0.55 + alb * 0.35, N.y * 0.5 + 0.5);
        float spec = pow(mu_saturate(dot(N, H)), mix_exp(inst.shade.a)) * vis;
        col = alb * (direct + amb * wrap) + push.sun_color.rgb * spec * inst.shade.a;
        if (kind == 1u) {
            /* Subsurface botanical leaf translucency */
            float sss = pow(mu_saturate(dot(V, -L)), 2.5) * 0.35;
            col += float3(0.45, 0.72, 0.20) * sss * alb;
        } else if (kind == 2u) {
            float rip = sin(length(i.world.xz) * 9.0 - t * 3.8) * 0.5 + 0.5;
            float fres = mu_pow5(1.0 - mu_saturate(dot(N, V)));
            col = lerp(shd, alb, 0.45 + rip * 0.35) + push.sky_color.rgb * fres * 0.55 + push.sun_color.rgb * pow(rip, 4.0) * 0.35;
        }
        /* Warm overhead lantern fill glow near pillars */
        float l1 = exp2(-length(i.world - float3(-3.0, 2.7,  1.2)) * 0.55);
        float l2 = exp2(-length(i.world - float3( 3.0, 2.7,  1.2)) * 0.55);
        float l3 = exp2(-length(i.world - float3( 0.0, 3.2, -3.2)) * 0.50);
        col += float3(1.0, 0.68, 0.30) * (l1 + l2 + l3) * 0.24;
        col *= lerp(0.65, 1.0, inst.extra.z);
    }

    float view_dist = length(push.camera.xyz - i.world);
    float fog_f = 1.0 - exp(-max(view_dist - 12.0, 0.0) * push.fog_params.w);
    col = lerp(col, push.fog_params.rgb, mu_saturate(fog_f * 0.55));

    float id_h = inst.extra.x;
    SceneTargets out;
    out.color = float4(col, 1.0);
    out.aux   = float4(N * 0.5 + 0.5, i.depth);
    out.id    = float4(frac(id_h * 0.1031), frac(id_h * 0.1030), frac(id_h * 0.0973), 1.0);
    return out;
}

float mix_exp(float gloss) { return lerp(10.0, 64.0, mu_saturate(gloss)); }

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
    float3 sky = lerp(push.horizon.rgb, push.mid_sky.rgb, smoothstep(0.0, 0.35, h));
    sky = lerp(sky, push.zenith.rgb, smoothstep(0.30, 0.88, h));
    float sd = mu_saturate(dot(dir, mu_safe_normalize(push.sun.xyz)));
    sky += float3(1.0, 0.86, 0.58) * pow(sd, 12.0) * 0.45;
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
    SamplerState s   = g_samplers[NonUniformResourceIndex(push.linear_sampler)];
    Texture2D col_m  = g_textures[NonUniformResourceIndex(push.color_map)];
    Texture2D aux_m  = g_textures[NonUniformResourceIndex(push.aux_map)];
    float2    px     = push.texel.zw;
    float     center_depth = aux_m.SampleLevel(s, i.uv, 0.0).w;

    /* 1. Structure-tensor dominant stroke tangent */
    float3 c_tl = col_m.SampleLevel(s, i.uv + float2(-px.x,-px.y), 0.0).rgb;
    float3 c_tc = col_m.SampleLevel(s, i.uv + float2(  0.0,-px.y), 0.0).rgb;
    float3 c_tr = col_m.SampleLevel(s, i.uv + float2( px.x,-px.y), 0.0).rgb;
    float3 c_ml = col_m.SampleLevel(s, i.uv + float2(-px.x,  0.0), 0.0).rgb;
    float3 c_mr = col_m.SampleLevel(s, i.uv + float2( px.x,  0.0), 0.0).rgb;
    float3 c_bl = col_m.SampleLevel(s, i.uv + float2(-px.x, px.y), 0.0).rgb;
    float3 c_bc = col_m.SampleLevel(s, i.uv + float2(  0.0, px.y), 0.0).rgb;
    float3 c_br = col_m.SampleLevel(s, i.uv + float2( px.x, px.y), 0.0).rgb;
    float3 gx   = (c_tr + 2.0 * c_mr + c_br) - (c_tl + 2.0 * c_ml + c_bl);
    float3 gy   = (c_bl + 2.0 * c_bc + c_br) - (c_tl + 2.0 * c_tc + c_tr);
    float3 tens = mu_kuwahara_tensor_dir(gx, gy);
    float2 tangent = tens.xy;
    float  aniso   = push.brush.y * (0.35 + 0.65 * tens.z);

    /* 2. Anisotropic 4-sector Kuwahara brush accumulation (radius R = 3 -> 7x7 kernel) */
    MuKuwaharaSector s0 = mu_kuwahara_sector_init();
    MuKuwaharaSector s1 = mu_kuwahara_sector_init();
    MuKuwaharaSector s2 = mu_kuwahara_sector_init();
    MuKuwaharaSector s3 = mu_kuwahara_sector_init();
    float rad = push.brush.x;
    for (int y = -3; y <= 3; ++y) {
        for (int x = -3; x <= 3; ++x) {
            float2 off = float2((float)x, (float)y);
            float3 tap = col_m.SampleLevel(s, i.uv + off * px * (rad * 1.15), 0.0).rgb;
            float  w   = mu_kuwahara_aniso_weight(off, tangent, aniso, 1.8);
            if (x >= 0 && y >= 0) s0 = mu_kuwahara_sector_add(s0, tap, w);
            if (x <= 0 && y >= 0) s1 = mu_kuwahara_sector_add(s1, tap, w);
            if (x <= 0 && y <= 0) s2 = mu_kuwahara_sector_add(s2, tap, w);
            if (x >= 0 && y <= 0) s3 = mu_kuwahara_sector_add(s3, tap, w);
        }
    }
    float3 paint = mu_kuwahara_blend_4(
        mu_kuwahara_sector_eval(s0), mu_kuwahara_sector_eval(s1),
        mu_kuwahara_sector_eval(s2), mu_kuwahara_sector_eval(s3), push.brush.z);

    /* 3. Subtle oil-impasto ridge height sheen along stroke direction */
    float hc = mu_luma709(paint);
    float hx = mu_luma709(col_m.SampleLevel(s, i.uv + float2(px.x * 2.0, 0.0), 0.0).rgb);
    float hy = mu_luma709(col_m.SampleLevel(s, i.uv + float2(0.0, px.y * 2.0), 0.0).rgb);
    float3 b_n = mu_impasto_brush_normal(hc, hx, hy, 1.35, 1.2);
    float3 imp = mu_impasto_lighting(paint, b_n, mu_safe_normalize(float3(0.5, 0.7, 0.5)), float3(0, 0, 1), push.brush.w);
    float3 col = lerp(paint, imp, step(0.05, center_depth) * 0.72);

    uint mode = uint(push.grade.w + 0.5);
    if (mode == 1u) {
        /* Soft impressionist pastel shift */
        col = mu_split_tone(col, float3(0.46, 0.44, 0.62), float3(0.68, 0.58, 0.46), 0.05, 0.25);
    } else if (mode == 2u) {
        /* Matte gouache */
        col = mu_film_stock(col, 0.25, 0.12, 1.35);
    }

    float3 bloom = g_textures[NonUniformResourceIndex(push.bloom_map)].SampleLevel(s, i.uv, 0.0).rgb;
    col += bloom * push.grade.y;
    col = mu_tonemap_neutral(col * push.grade.x);
    col = mu_saturation(col, push.grade.z);
    col = mu_vignette(col, i.uv, 0.18, 0.36);
    return float4(mu_linear_to_srgb_fast(mu_saturate(col)), 1.0);
}
