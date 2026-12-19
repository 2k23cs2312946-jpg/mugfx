/* shaders/nilo_toon_pass.slang — production NiloCat toon multi-pass pipeline.
 * ============================================================================
 *  Passes:
 *    1. vs_toon_shadow   : 2048x2048 D32F shadow map depth pass
 *    2. vs_toon / fs_toon: 4x MSAA forward NiloCat lit pass (HDR + Aux + ID)
 *    3. vs_toon_outline / fs_toon_outline: 4x MSAA inverted-hull outline pass
 *       (CULL_FRONT, smooth-normal extrusion, FOV/dist fix, reverse-Z Z-offset)
 *    4. vs_toon_sky / fs_toon_sky: stylized sky dome gradient + sun halo
 *    5. vs_toon_screen / fs_toon_bloom_* / fs_toon_composite: Karis bloom +
 *       hybrid Roberts-cross outlines + halftone/paper grain + split-tone + sRGB
 * ==========================================================================*/
#include "../../mu_lib/mu/shaders/common.slang"
#include "../../mu_lib/mu/shaders/dispatch.slang"
#include "../../mu_lib/mu/shaders/nilo_toon.slang"
#include "../../mu_lib/mu/shaders/shadows.slang"
#include "../../mu_lib/mu/shaders/post.slang"
#include "../../mu_lib/mu/shaders/halftone.slang"
#include "../../mu_lib/mu/shaders/color_palette.slang"
#include "../../mu_lib/mu/shaders/format.slang"

[[vk::binding(0, 0)]] Texture2D<float4> g_textures[];
[[vk::binding(1, 0)]] SamplerState      g_samplers[];
[[vk::binding(3, 0)]] ByteAddressBuffer g_data;

struct ToonVertex
{
    float3 pos;
    float3 normal;
    float3 smooth_normal;
    float2 uv;
    float  pad;
};

struct ToonAddLightGpu
{
    float4 pos_range; /* xyz world pos, w inv_range */
    float4 color_int; /* rgb linear color, w intensity */
};

struct ToonFrameGpu
{
    float4x4 view_proj;
    float4x4 inv_view_proj;
    float4x4 view;
    float4x4 light_view_proj;
    float4   camera;      /* xyz eye, w fov_deg */
    float4   viewport;    /* x width, y height, z inv_aspect, w time */
    float4   depth_cfg;   /* x near_p, y far_p, z reverse_z, w shadow_inv_res */
    float4   sun_dir;     /* xyz to-sun, w shadow_texel_world */
    float4   sun_color;   /* rgb radiance, w additional_light_count */
    float4   sky_gi;      /* rgb sky ambient, w gi_scale */
    float4   ground_gi;   /* rgb ground ambient, w global_outline_scale */
    float4   sky_top;     /* rgb zenith, w fog_density */
    float4   sky_mid;     /* rgb mid, w light_band_mix */
    float4   sky_hor;     /* rgb horizon, w global_z_offset */
    float4   fog_col;     /* rgb fog color, w pad */
    ToonAddLightGpu lights[8];
};

struct ToonInstanceGpu
{
    float4x4 model;
    float4   base_mid;      /* rgb base color, w cel_midpoint */
    float4   shadow_soft;   /* rgb shadow tint, w cel_softness */
    float4   mid_width;     /* rgb midtone tint, w midtone_width */
    float4   spec_str;      /* rgb spec color, w spec_strength */
    float4   rim_str;       /* rgb rim color, w rim_strength */
    float4   sss_str;       /* rgb sss color, w sss_strength */
    float4   emis_recv;     /* rgb emission, w receive_shadow */
    float4   outline_cw;    /* rgb outline ink color, w outline_width */
    float4   p0;            /* x spec_thresh, y spec_soft, z spec_shift, w rim_thresh */
    float4   p1;            /* x rim_soft, y rim_lit_gate, z shadow_desat, w occlusion */
    float4   p2;            /* x hatch_str, y z_offset, z outline_albedo_mix, w outline_id */
    float4   p3;            /* x gi_min, y gi_max, z light_clamp, w flags_float */
    float4   face_fwd;      /* xyz head forward, w matcap_mix */
    float4   face_right;    /* xyz head right, w outline_screen_weight */
    uint4    tex_ids;       /* x albedo, y sdf_face, z matcap, w sampler */
};

struct ToonDrawPush
{
    ToonFrameGpu    *frame;
    ToonInstanceGpu *inst;
    uint             vertex_offset;
    uint             index_offset;
    uint             shadow_map;
    uint             shadow_sampler;
};
[[vk::push_constant]] ToonDrawPush draw_pc;

struct ToonPostPush
{
    float4 texel;        /* xy src inv, zw frame inv */
    float4 ink;          /* rgb screen ink, w screen_edge_opacity */
    float4 edges;        /* x radius_px, y depth_th, z normal_th, w id_th */
    float4 grade;        /* x exposure, y bloom_amt, z sat, w vignette */
    float4 art;          /* x halftone_str, y paper_grain, z split_str, w bloom_thresh */
    float4 split_sh;     /* rgb shadow split tint, w bloom_knee */
    float4 split_hi;     /* rgb highlight split tint, w pad */
    uint   color_map;
    uint   aux_map;
    uint   id_map;
    uint   bloom_map;
    uint   linear_sampler;
    uint   pad0;
    uint   pad1;
    uint   pad2;
};
[[vk::push_constant]] ToonPostPush post_pc;

ToonVertex load_toon_vertex(uint vertex_id)
{
    uint idx = g_data.Load<uint>(draw_pc.index_offset + vertex_id * 4u);
    return g_data.Load<ToonVertex>(draw_pc.vertex_offset + idx * 48u);
}

/* ----------------------------------------------------- 1. shadow pass */
[shader("vertex")]
float4 vs_toon_shadow(uint vid : SV_VertexID) : SV_Position
{
    ToonVertex v = load_toon_vertex(vid);
    float3 world = mul(draw_pc.inst.model, float4(v.pos, 1.0)).xyz;
    return mul(draw_pc.frame.light_view_proj, float4(world, 1.0));
}

/* ------------------------------------------------ 2. forward toon pass */
struct ToonVaryings
{
    float4 clip    : SV_Position;
    float3 world   : POSITION0;
    float3 normal  : NORMAL0;
    float3 snormal : NORMAL1;
    float2 uv      : TEXCOORD0;
    float  view_z  : DEPTH0;
};

struct ToonTargets
{
    float4 color : SV_Target0;
    float4 aux   : SV_Target1;
    float4 id    : SV_Target2;
};

[shader("vertex")]
ToonVaryings vs_toon(uint vid : SV_VertexID)
{
    ToonVertex v = load_toon_vertex(vid);
    ToonInstanceGpu inst = draw_pc.inst[0];
    ToonFrameGpu fr = draw_pc.frame[0];

    float3x3 cols = transpose((float3x3)inst.model);
    float3 n_ws = cross(cols[1], cols[2]) * v.normal.x
                + cross(cols[2], cols[0]) * v.normal.y
                + cross(cols[0], cols[1]) * v.normal.z;
    float3 sn_ws = cross(cols[1], cols[2]) * v.smooth_normal.x
                 + cross(cols[2], cols[0]) * v.smooth_normal.y
                 + cross(cols[0], cols[1]) * v.smooth_normal.z;

    ToonVaryings o;
    o.world   = mul(inst.model, float4(v.pos, 1.0)).xyz;
    o.normal  = n_ws;
    o.snormal = sn_ws;
    o.uv      = v.uv;
    float4 cp = mul(fr.view_proj, float4(o.world, 1.0));
    float z_off = inst.p2.y + fr.sky_hor.w;
    cp = mu_nilo_z_offset_clip(cp, cp.w, z_off, fr.depth_cfg.x, fr.depth_cfg.y, fr.depth_cfg.z > 0.5);
    o.clip   = cp;
    o.view_z = cp.w;
    return o;
}

float toon_shadow_vis(float3 world, float3 normal, ToonFrameGpu fr)
{
    Texture2D<float4> smap = g_textures[NonUniformResourceIndex(draw_pc.shadow_map)];
    SamplerState      ss   = g_samplers[NonUniformResourceIndex(draw_pc.shadow_sampler)];
    float3 p = mu_normal_offset(world, normal, fr.sun_dir.xyz, fr.sun_dir.w, 1.5);
    float4 c = mul(fr.light_view_proj, float4(p, 1.0));
    float2 uv = mu_mad(c.xy, MU_NDC_TO_UV, float2(0.5));
    float  ref = c.z - 0.0012;
    float  o = fr.depth_cfg.w * 1.35;
    /* Portable radial-tent 5-Gather PCF (uniform weights per quad -> vendor-independent) */
    float4 g_c  = mu_shadow_compare4(smap.GatherRed(ss, uv), ref, 1.0) * 2.0;
    float4 g_00 = mu_shadow_compare4(smap.GatherRed(ss, uv + float2(-o, -o)), ref, 1.0);
    float4 g_10 = mu_shadow_compare4(smap.GatherRed(ss, uv + float2( o, -o)), ref, 1.0);
    float4 g_01 = mu_shadow_compare4(smap.GatherRed(ss, uv + float2(-o,  o)), ref, 1.0);
    float4 g_11 = mu_shadow_compare4(smap.GatherRed(ss, uv + float2( o,  o)), ref, 1.0);
    float4 lit  = g_c + g_00 + g_10 + g_01 + g_11;
    return lerp(1.0, (lit.x + lit.y + lit.z + lit.w) * (1.0 / 24.0), mu_shadow_in_bounds(uv, c.z));
}

/* Smooth anti-aliased diagonal ink hatch (replaces hard step() aliasing). */
float toon_hatch_aa(float2 pixel, float coverage)
{
    float p1 = frac((pixel.x + pixel.y) * 0.065);
    float p2 = frac((pixel.x - pixel.y) * 0.065);
    float w = 0.14;
    float aa = 0.045;
    float h1 = 1.0 - smoothstep(w - aa, w + aa, abs(p1 - 0.5) * 2.0);
    float h2 = (1.0 - smoothstep(w - aa, w + aa, abs(p2 - 0.5) * 2.0)) * step(0.45, coverage);
    return max(h1, h2 * 0.75);
}

[shader("fragment")]
ToonTargets fs_toon(ToonVaryings i, bool front : SV_IsFrontFace)
{
    ToonInstanceGpu inst = draw_pc.inst[0];
    ToonFrameGpu    fr   = draw_pc.frame[0];

    float3 N = mu_safe_normalize(i.normal) * select(front, 1.0, -1.0);
    float3 V = mu_safe_normalize(fr.camera.xyz - i.world);
    float3 T = mu_safe_normalize(cross(N, float3(1.0, 0.0, 0.0)));
    uint   flags = uint(inst.p3.w + 0.5);

    /* Base albedo (optional bindless texture multiplication) */
    float3 base = inst.base_mid.rgb;
    if (inst.tex_ids.x != 0u)
    {
        SamplerState s = g_samplers[NonUniformResourceIndex(inst.tex_ids.w)];
        base *= g_textures[NonUniformResourceIndex(inst.tex_ids.x)].Sample(s, i.uv).rgb;
    }

    /* Populate mu_lib/mu/shaders/nilo_toon.slang material bundle */
    MuToonMat m;
    m.base_color     = base;
    m.shadow_tint    = inst.shadow_soft.rgb;
    m.midtone_tint   = inst.mid_width.rgb;
    m.spec_color     = inst.spec_str.rgb;
    m.rim_color      = inst.rim_str.rgb;
    m.sss_color      = inst.sss_str.rgb;
    m.emission       = inst.emis_recv.rgb;
    m.cel_midpoint   = inst.base_mid.w;
    m.cel_softness   = inst.shadow_soft.w;
    m.midtone_width  = inst.mid_width.w;
    m.receive_shadow = inst.emis_recv.w;
    m.shadow_desat   = inst.p1.z;
    m.occlusion      = inst.p1.w;
    m.spec_strength  = inst.spec_str.w;
    m.spec_threshold = inst.p0.x;
    m.spec_softness  = inst.p0.y;
    m.spec_shift     = inst.p0.z;
    m.rim_strength   = inst.rim_str.w;
    m.rim_threshold  = inst.p0.w;
    m.rim_softness   = inst.p1.x;
    m.rim_lit_gate   = inst.p1.y;
    m.sss_strength   = inst.sss_str.w;
    m.hatch_strength = inst.p2.x;
    m.indirect_min   = inst.p3.x;
    m.indirect_max   = inst.p3.y;
    m.light_clamp    = inst.p3.z;
    m.flags          = flags;

    /* Shadow-map visibility */
    float sh_vis = toon_shadow_vis(i.world, N, fr);

    /* Face SDF shadow (textured if tex_ids.y != 0, else analytic procedural SDF) */
    float face_sdf = 1.0;
    if ((flags & MU_TOON_FLAG_IS_FACE) != 0u)
    {
        if (inst.tex_ids.y != 0u)
        {
            SamplerState s = g_samplers[NonUniformResourceIndex(inst.tex_ids.w)];
            float sr = g_textures[NonUniformResourceIndex(inst.tex_ids.y)].Sample(s, i.uv).r;
            float sl = g_textures[NonUniformResourceIndex(inst.tex_ids.y)].Sample(s, float2(1.0 - i.uv.x, i.uv.y)).r;
            face_sdf = mu_nilo_face_sdf_eval(sr, sl, inst.face_fwd.xyz, inst.face_right.xyz, fr.sun_dir.xyz, m.cel_softness);
        }
        else
        {
            face_sdf = mu_nilo_face_sdf_procedural(i.uv, inst.face_fwd.xyz, inst.face_right.xyz, fr.sun_dir.xyz, max(m.cel_softness, 0.03));
        }
    }

    /* Optional anti-aliased shadow hatch or clean AM halftone dot pattern */
    float pat = 0.0;
    if ((flags & MU_TOON_FLAG_HALFTONE) != 0u)
    {
        float2 sc = mu_sincos(0.52);
        pat = mu_halftone_dot(i.clip.xy, 0.095, sc.y, sc.x, 0.36, 0.14);
    }
    else if ((flags & MU_TOON_FLAG_SHADOW_HATCH) != 0u && m.hatch_strength > 0.001)
    {
        pat = toon_hatch_aa(i.clip.xy, 0.35);
    }

    /* Stylized hair tangent flows vertically around scalp */
    float3 hair_t = mu_safe_normalize(float3(0.0, 1.0, 0.0) - N * N.y);
    bool is_hair_custom = (flags & MU_TOON_FLAG_HAIR_SPEC) != 0u;
    bool is_metal_custom = (flags & MU_TOON_FLAG_METAL) != 0u;
    if (is_hair_custom) m.flags &= ~MU_TOON_FLAG_HAIR_SPEC;
    if (is_metal_custom) m.flags &= ~MU_TOON_FLAG_METAL;
    float orig_spec_str = m.spec_strength;
    if (is_hair_custom || is_metal_custom) m.spec_strength = 0.0;

    MuToonLight key;
    key.dir = fr.sun_dir.xyz;
    key.color = fr.sun_color.rgb;
    key.attenuation = 1.0;

    float3 col = mu_nilo_shade_main(m, N, V, hair_t, key,
                                    fr.sky_gi.rgb * fr.sky_gi.w,
                                    fr.ground_gi.rgb * fr.sky_gi.w,
                                    sh_vis, face_sdf, pat, 0.0);

    /* Restore spec strength for additional lights and custom crisp highlights */
    m.spec_strength = orig_spec_str;
    float3 key_rad_c = min(key.color, float3(m.light_clamp));
    float lit_gate_c = mu_nilo_cel_mask(dot(N, key.dir), sh_vis, m.cel_midpoint,
                                        m.cel_softness, m.receive_shadow, m.occlusion);

    /* Crisp narrow dual-band anime hair angel-ring (avoids broad white blowout) */
    if (is_hair_custom && orig_spec_str > 0.001)
    {
        float3 H  = mu_safe_normalize(key.dir + V);
        float3 t1 = mu_safe_normalize(hair_t + N * m.spec_shift);
        float3 t2 = mu_safe_normalize(hair_t + N * (m.spec_shift - 0.14));
        float  s1 = sqrt(max(1.0 - mu_pow2(dot(t1, H)), 0.0));
        float  s2 = sqrt(max(1.0 - mu_pow2(dot(t2, H)), 0.0));
        float  r1 = smoothstep(m.spec_threshold - m.spec_softness,
                               m.spec_threshold + m.spec_softness, mu_pow8(mu_pow2(s1)));
        float  r2 = smoothstep(m.spec_threshold - 0.08 - m.spec_softness,
                               m.spec_threshold - 0.08 + m.spec_softness, mu_pow8(mu_pow4(s2))) * 0.35;
        float  hg = smoothstep(-0.1, 0.25, dot(N, key.dir)) * (0.3 + 0.7 * lit_gate_c);
        col += m.spec_color * ((r1 + r2) * hg * orig_spec_str) * key_rad_c;
    }

    /* Crisp anime metallic cel highlight (avoids chalky cream blowout) */
    if (is_metal_custom && orig_spec_str > 0.001)
    {
        float3 H   = mu_safe_normalize(key.dir + V);
        float  NoH = mu_saturate(dot(N, H));
        float  hi  = smoothstep(m.spec_threshold - m.spec_softness,
                                m.spec_threshold + m.spec_softness, mu_pow8(mu_pow2(NoH)));
        float  mid = smoothstep(0.45, 0.50, mu_pow8(NoH)) * 0.28;
        col += m.spec_color * ((hi + mid) * (0.25 + 0.75 * lit_gate_c) * orig_spec_str) * key_rad_c;
    }

    /* Procedural metallic sheen / matcap approximation when FLAG_MATCAP set */
    if ((flags & MU_TOON_FLAG_MATCAP) != 0u)
    {
        float3 n_vs = mu_safe_normalize(mul((float3x3)fr.view, N));
        float2 muv = mu_nilo_matcap_uv(n_vs);
        float  band_m = smoothstep(0.38, 0.48, 1.0 - abs(muv.y * 2.0 - 1.0 - 0.22))
                      * (0.35 + 0.65 * smoothstep(0.20, 0.85, muv.x));
        col += m.spec_color * (band_m * inst.face_fwd.w * 0.24);
    }

    /* NiloCat additional point lights (quantized cel falloff) */
    uint nl = min(uint(fr.sun_color.w + 0.5), 8u);
    for (uint li = 0u; li < nl; ++li)
    {
        float3 to_l = fr.lights[li].pos_range.xyz - i.world;
        float  d2   = dot(to_l, to_l);
        float  d    = sqrt(max(d2, 1e-5));
        float  fall = mu_saturate(1.0 - d * fr.lights[li].pos_range.w);
        MuToonLight al;
        al.dir = to_l * mu_rcp(d);
        al.color = fr.lights[li].color_int.rgb * fr.lights[li].color_int.w;
        al.attenuation = fall * fall;
        col += mu_nilo_shade_additional(m, N, V, al, fr.sky_mid.w);
    }

    /* Soft atmospheric distance fog */
    float fog = 1.0 - exp2(-i.view_z * fr.sky_top.w);
    col = lerp(col, fr.fog_col.rgb, mu_saturate(fog));

    /* Encode crisp deterministic ID RGB for Roberts-cross outline detection */
    float id_f = inst.p2.w;
    float3 id_rgb = float3(frac(id_f * 0.37), frac(id_f * 0.61 + 0.2), frac(id_f * 0.83 + 0.45));

    ToonTargets o;
    o.color = float4(max(col, float3(0.0)), 1.0);
    o.aux   = float4(N, i.view_z);
    o.id    = float4(id_rgb, inst.face_right.w);
    return o;
}

/* ------------------------------------------- 3. inverted-hull outline */
struct OutlineVaryings
{
    float4 clip   : SV_Position;
    float3 color  : COLOR0;
    float3 normal : NORMAL0;
    float  view_z : DEPTH0;
    float  id_w   : TEXCOORD0;
};

[shader("vertex")]
OutlineVaryings vs_toon_outline(uint vid : SV_VertexID)
{
    ToonVertex v = load_toon_vertex(vid);
    ToonInstanceGpu inst = draw_pc.inst[0];
    ToonFrameGpu    fr   = draw_pc.frame[0];

    float3x3 cols = transpose((float3x3)inst.model);
    float3 sn_ws = mu_safe_normalize(
        cross(cols[1], cols[2]) * v.smooth_normal.x +
        cross(cols[2], cols[0]) * v.smooth_normal.y +
        cross(cols[0], cols[1]) * v.smooth_normal.z);

    float3 world = mul(inst.model, float4(v.pos, 1.0)).xyz;
    float4 cp = mul(fr.view_proj, float4(world, 1.0));
    float3 sn_clip = mul((float3x3)fr.view_proj, sn_ws);

    /* NiloCat FOV & distance-invariant screen-space outline extrusion */
    float width = inst.outline_cw.w * fr.ground_gi.w;
    cp = mu_nilo_outline_extrude_clip(cp, sn_clip, width, cp.w,
                                      fr.camera.w, fr.viewport.z, 0.8, 12.0);
    /* NiloCat Z-offset pushes outline cleanly behind its own front face */
    float z_off = inst.p2.y + fr.sky_hor.w - 0.015;
    cp = mu_nilo_z_offset_clip(cp, cp.w, z_off, fr.depth_cfg.x, fr.depth_cfg.y, fr.depth_cfg.z > 0.5);

    OutlineVaryings o;
    o.clip   = cp;
    o.color  = mu_nilo_outline_color(inst.base_mid.rgb, inst.outline_cw.rgb, inst.p2.z, 0.42);
    o.normal = -sn_ws;
    o.view_z = cp.w;
    o.id_w   = inst.p2.w;
    return o;
}

[shader("fragment")]
ToonTargets fs_toon_outline(OutlineVaryings i)
{
    ToonTargets o;
    o.color = float4(i.color, 1.0);
    o.aux   = float4(mu_safe_normalize(i.normal), i.view_z);
    o.id    = float4(frac(i.id_w * 0.37), frac(i.id_w * 0.61 + 0.2), frac(i.id_w * 0.83 + 0.45), 0.0);
    return o;
}

/* ----------------------------------------------------- 4. sky dome */
struct SkyVaryings
{
    float4 clip : SV_Position;
    float2 uv   : TEXCOORD0;
};

[shader("vertex")]
SkyVaryings vs_toon_sky(uint vid : SV_VertexID)
{
    SkyVaryings o;
    o.uv   = mu_fullscreen_triangle_uv(vid);
    o.clip = mu_fullscreen_triangle_pos(vid);
    o.clip.z = 0.0; /* reverse-Z far plane */
    return o;
}

[shader("fragment")]
ToonTargets fs_toon_sky(SkyVaryings i)
{
    ToonFrameGpu fr = draw_pc.frame[0];
    float2 ndc = float2(i.uv.x * 2.0 - 1.0, 1.0 - i.uv.y * 2.0);
    float4 far_w = mul(fr.inv_view_proj, float4(ndc, 0.0, 1.0));
    float3 rd = mu_safe_normalize(far_w.xyz * mu_rcp(max(abs(far_w.w), 1e-4)) - fr.camera.xyz);

    float h = mu_saturate(rd.y * 0.5 + 0.5);
    float3 col = lerp(fr.sky_hor.rgb,
                      lerp(fr.sky_mid.rgb, fr.sky_top.rgb, smoothstep(0.55, 0.95, h)),
                      smoothstep(0.38, 0.62, h));
    /* Stylized solar disc + soft halo */
    float sun_d = mu_saturate(dot(rd, fr.sun_dir.xyz));
    col += fr.sun_color.rgb * smoothstep(0.996, 0.9985, sun_d) * 1.65;
    col += fr.sun_color.rgb * mu_pow8(mu_pow4(sun_d)) * 0.25;
    ToonTargets o;
    o.color = float4(col, 1.0);
    o.aux   = float4(0.0, 0.0, 0.0, 0.0);
    o.id    = float4(0.0, 0.0, 0.0, 0.0);
    return o;
}

/* -------------------------------------------- 5. bloom & composite */
struct PostVaryings
{
    float4 clip : SV_Position;
    float2 uv   : TEXCOORD0;
};

[shader("vertex")]
PostVaryings vs_toon_screen(uint vid : SV_VertexID)
{
    PostVaryings o;
    o.uv   = mu_fullscreen_triangle_uv(vid);
    o.clip = mu_fullscreen_triangle_pos(vid);
    return o;
}

float3 post_tap(float2 uv, float2 off)
{
    return g_textures[NonUniformResourceIndex(post_pc.color_map)]
        .SampleLevel(g_samplers[NonUniformResourceIndex(post_pc.linear_sampler)],
                     uv + off * post_pc.texel.xy, 0.0).rgb;
}

float3 post_down13(float2 uv, bool prefilter)
{
    float3 t[13];
    t[0]  = post_tap(uv, float2(-2, -2)); t[1]  = post_tap(uv, float2(0, -2)); t[2]  = post_tap(uv, float2(2, -2));
    t[3]  = post_tap(uv, float2(-2,  0)); t[4]  = post_tap(uv, float2(0,  0)); t[5]  = post_tap(uv, float2(2,  0));
    t[6]  = post_tap(uv, float2(-2,  2)); t[7]  = post_tap(uv, float2(0,  2)); t[8]  = post_tap(uv, float2(2,  2));
    t[9]  = post_tap(uv, float2(-1, -1)); t[10] = post_tap(uv, float2(1, -1));
    t[11] = post_tap(uv, float2(-1,  1)); t[12] = post_tap(uv, float2(1,  1));
    [ForceUnroll]
    for (int k = 0; k < 13; ++k)
        t[k] = select(prefilter, mu_karis_weight(mu_bloom_threshold(t[k], post_pc.art.w, post_pc.split_sh.w)), t[k]);
    return mu_bloom_downsample13(t[0], t[1], t[2], t[3], t[4], t[5], t[6], t[7], t[8], t[9], t[10], t[11], t[12]);
}

[shader("fragment")]
float4 fs_toon_bloom_pre(PostVaryings i) : SV_Target0 { return float4(post_down13(i.uv, true), 1.0); }

[shader("fragment")]
float4 fs_toon_bloom_dn(PostVaryings i) : SV_Target0 { return float4(post_down13(i.uv, false), 1.0); }

[shader("fragment")]
float4 fs_toon_bloom_up(PostVaryings i) : SV_Target0
{
    return float4(mu_bloom_upsample9(
        post_tap(i.uv, float2(-1, -1)), post_tap(i.uv, float2(0, -1)), post_tap(i.uv, float2(1, -1)),
        post_tap(i.uv, float2(-1,  0)), post_tap(i.uv, float2(0,  0)), post_tap(i.uv, float2(1,  0)),
        post_tap(i.uv, float2(-1,  1)), post_tap(i.uv, float2(0,  1)), post_tap(i.uv, float2(1,  1))), 1.0);
}

[shader("fragment")]
float4 fs_toon_composite(PostVaryings i) : SV_Target0
{
    SamplerState s = g_samplers[NonUniformResourceIndex(post_pc.linear_sampler)];
    float3 hdr = g_textures[NonUniformResourceIndex(post_pc.color_map)].SampleLevel(s, i.uv, 0.0).rgb;
    float3 blm = g_textures[NonUniformResourceIndex(post_pc.bloom_map)].SampleLevel(s, i.uv, 0.0).rgb;
    float3 col = hdr + blm * post_pc.grade.y;

    /* Hybrid Roberts-cross screen-space edge ink.
     * When inverted hull is active (split_hi.w > 0.5), restrict screen edges to
     * interior creases and geometry-to-geometry seams so MSAA hulls stay clean
     * with no sky-depth spikes or double-inked silhouettes. */
    if (post_pc.ink.w > 0.001)
    {
        Texture2D<float4> aux_tex = g_textures[NonUniformResourceIndex(post_pc.aux_map)];
        Texture2D<float4> id_tex  = g_textures[NonUniformResourceIndex(post_pc.id_map)];
        float2 r = post_pc.texel.zw * post_pc.edges.x;
        float4 a00 = aux_tex.SampleLevel(s, i.uv + float2(-r.x, -r.y), 0.0);
        float4 a11 = aux_tex.SampleLevel(s, i.uv + float2( r.x,  r.y), 0.0);
        float4 a01 = aux_tex.SampleLevel(s, i.uv + float2(-r.x,  r.y), 0.0);
        float4 a10 = aux_tex.SampleLevel(s, i.uv + float2( r.x, -r.y), 0.0);
        float4 ac  = aux_tex.SampleLevel(s, i.uv, 0.0);
        float4 i00 = id_tex.SampleLevel(s, i.uv + float2(-r.x, -r.y), 0.0);
        float4 i11 = id_tex.SampleLevel(s, i.uv + float2( r.x,  r.y), 0.0);
        float4 i01 = id_tex.SampleLevel(s, i.uv + float2(-r.x,  r.y), 0.0);
        float4 i10 = id_tex.SampleLevel(s, i.uv + float2( r.x, -r.y), 0.0);
        float4 ic  = id_tex.SampleLevel(s, i.uv, 0.0);

        bool hull_on = post_pc.split_hi.w > 0.5;
        float min_d = min(min(a00.w, a11.w), min(a01.w, a10.w));
        float min_w = min(ic.w, min(min(i00.w, i11.w), min(i01.w, i10.w)));
        float max_w = max(ic.w, max(max(i00.w, i11.w), max(i01.w, i10.w)));
        float all_solid = step(0.05, min_d);
        float w = select(hull_on, min_w * all_solid, max_w);

        float d_edge  = mu_edge_roberts_depth(a00.w, a11.w, a01.w, a10.w, max(ac.w, 0.1), post_pc.edges.y) * select(hull_on, all_solid, 1.0);
        float n_edge  = mu_edge_roberts_normal(a00.xyz, a11.xyz, a01.xyz, a10.xyz, post_pc.edges.z);
        float id_edge = mu_edge_roberts_id(i00.rgb, i11.rgb, i01.rgb, i10.rgb, post_pc.edges.w) * select(hull_on, min_w, 1.0);
        float ink_m   = mu_saturate(max(d_edge, max(n_edge * 0.72, id_edge * 0.85)) * post_pc.ink.w * w);
        col = lerp(col, post_pc.ink.rgb, ink_m);
    }

    /* Optional subtle halftone print-shadow texture (geometry shadows only; sky stays clean) */
    if (post_pc.art.x > 0.001)
    {
        float geom = step(0.05, g_textures[NonUniformResourceIndex(post_pc.aux_map)].SampleLevel(s, i.uv, 0.0).w);
        float lum = mu_luma709(col);
        float2 sc = mu_sincos(0.45);
        float dots = mu_halftone_dot(i.clip.xy, 0.11, sc.y, sc.x, mu_saturate(0.85 - lum * 1.45), 0.14);
        col *= 1.0 - dots * post_pc.art.x * smoothstep(0.42, 0.10, lum) * geom;
    }

    /* Exposure, ACES tone map, saturation, split-tone grade, vignette, sRGB, subtle IGN dither */
    col *= post_pc.grade.x;
    col = mu_tonemap_aces_fitted(max(col, float3(0.0)));
    col = mu_saturation(col, post_pc.grade.z);
    if (post_pc.art.z > 0.001)
        col = mu_split_tone(col, post_pc.split_sh.rgb, post_pc.split_hi.rgb, 0.0, post_pc.art.z);
    col = mu_vignette(col, i.uv, post_pc.grade.w, 0.42);
    col = mu_linear_to_srgb_fast(mu_saturate(col));
    return float4(mu_saturate(col), 1.0);
}
