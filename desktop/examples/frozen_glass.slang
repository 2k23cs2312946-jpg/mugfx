/* examples/frozen_glass.slang — 33. Frozen glass / frost crystals (proc_ca.slang + proc_voronoi.slang). */
#include "lab_common.slang"
#include "../../mu_lib/mu/shaders/proc_voronoi.slang"
#include "../../mu_lib/mu/shaders/proc_ca.slang"
#include "../../mu_lib/mu/shaders/optics.slang"

/* Compute CA seed: frost nucleation sites along the window corners & borders. */
[shader("compute")]
[numthreads(8, 8, 1)]
void cs_frost_init(uint3 tid : SV_DispatchThreadID, uniform LabPush pc)
{
    if (tid.x >= pc.st_w || tid.y >= pc.st_h) return;
    RWTexture2D<float4> dst = g_storage[pc.st_dst];
    float2 uv = (float2(tid.xy) + 0.5) / float2(pc.st_w, pc.st_h);
    float edge = min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y));
    float corner = min(min(length(uv), length(uv - float2(1.0, 0.0))),
                       min(length(uv - float2(0.0, 1.0)), length(uv - float2(1.0, 1.0))));
    float h = mu_hash01(uint3(tid.xy, 911u));
    float seed = select(edge < 0.035 || corner < 0.14, select(h > 0.65, 1.0, 0.25), 0.0);
    /* x = cyclic CA state [0..5], y = frost thickness [0..1] */
    float st = select(seed > 0.5, floor(h * 6.0), 0.0);
    dst[tid.xy] = float4(st, seed, 0.0, 1.0);
}

/* Compute step: creeping frost growth driven by mu_ca_cyclic + Voronoi anisotropy. */
[shader("compute")]
[numthreads(8, 8, 1)]
void cs_frost_step(uint3 tid : SV_DispatchThreadID, uniform LabPush pc)
{
    if (tid.x >= pc.st_w || tid.y >= pc.st_h) return;
    RWTexture2D<float4> src = g_storage[pc.st_src];
    RWTexture2D<float4> dst = g_storage[pc.st_dst];
    int2 dims = int2(pc.st_w, pc.st_h);
    int2 g = int2(tid.xy);
    float4 c = src[g];

    int2 n0 = clamp(g + int2( 1,  0), int2(0), dims - 1);
    int2 n1 = clamp(g + int2(-1,  0), int2(0), dims - 1);
    int2 n2 = clamp(g + int2( 0,  1), int2(0), dims - 1);
    int2 n3 = clamp(g + int2( 0, -1), int2(0), dims - 1);
    float4 s0 = src[n0], s1 = src[n1], s2 = src[n2], s3 = src[n3];

    int next_st = mu_ca_cyclic(int(c.x), 6, int(s0.x), int(s1.x), int(s2.x), int(s3.x));
    float max_nb = max(max(s0.y, s1.y), max(s2.y, s3.y));
    float avg_nb = 0.25 * (s0.y + s1.y + s2.y + s3.y);

    float2 uv = (float2(g) + 0.5) / float2(dims);
    float crystal = mu_worley2_edge(uv * 9.0, 1.0, 77u);
    float branch_bias = smoothstep(0.0, 0.35, 1.0 - crystal);
    float h = mu_hash01(uint3(g, uint(pc.time.z + pc.time.w * 13.0)));
    float grow = (avg_nb * 0.16 + max_nb * 0.08) * (0.55 + 0.9 * branch_bias) * select(h > 0.30, 1.0, 0.25);
    float frost = mu_saturate(max(c.y, c.y + grow));
    dst[g] = float4(float(next_st), frost, branch_bias, 1.0);
}

/* Soft winter twilight pine & cabin bokeh behind the frosted pane. */
float3 fg_backdrop(float2 uv, float t)
{
    float h = mu_saturate(1.0 - uv.y);
    float3 sky = lerp(float3(0.025, 0.055, 0.135), float3(0.16, 0.28, 0.48), smoothstep(0.0, 0.85, h));
    /* Warm low winter sun glow */
    float2 sun_p = float2(0.54, 0.44);
    float sun_d = length((uv - sun_p) * float2(1.6, 1.0));
    sky += float3(1.15, 0.72, 0.36) * exp2(-sun_d * 6.5);
    sky += float3(0.38, 0.22, 0.18) * exp2(-sun_d * 2.4);

    /* Distant frosted pine silhouettes */
    float ridge = 0.72 - 0.07 * mu_fbm4(float2(uv.x * 5.5, 1.2), 2.0, 0.5)
                - 0.04 * abs(sin(uv.x * 28.0));
    float trees = smoothstep(ridge - 0.02, ridge + 0.03, uv.y);
    sky = lerp(sky, float3(0.03, 0.06, 0.12), trees);

    /* Warm distant lantern bokeh orbs */
    float2 orbs[4];
    orbs[0] = float2(0.24, 0.66);
    orbs[1] = float2(0.76, 0.62);
    orbs[2] = float2(0.36, 0.58);
    orbs[3] = float2(0.68, 0.70);
    [ForceUnroll]
    for (int i = 0; i < 4; ++i)
    {
        float d = length((uv - orbs[i]) * float2(1.6, 1.0));
        float pulse = 0.85 + 0.15 * sin(t * 1.3 + float(i) * 2.1);
        sky += float3(1.9, 1.05, 0.42) * smoothstep(0.075, 0.015, d) * 0.55 * pulse;
    }
    return sky;
}

[shader("fragment")]
float4 fs_frozen_glass(LabVsOut inp, uniform LabPush pc) : SV_Target0
{
    Texture2D<float4> ca_tex = g_textures[pc.tex0];
    SamplerState s = g_samplers[pc.samp_lin];
    float2 uv = inp.uv;
    float t = pc.time.x;

    float2 ca = ca_tex.SampleLevel(s, uv, 0).xy;
    /* Radial windowpane mask + multi-scale crystalline Voronoi facets */
    float2 c_uv = uv - 0.5;
    float radial = length(c_uv * float2(1.25, 1.0));
    float edge_frost = smoothstep(0.18, 0.68, radial);

    float v1 = mu_worley2_edge(uv * 11.0, 1.0, 13u);
    float v2 = mu_worley2_edge(uv * 27.0 + 0.4, 1.0, 41u);
    float v3 = mu_worley2_edge(uv * 56.0 + 1.1, 1.0, 89u);
    float fern = mu_fbm4(uv * 8.0 + float2(v1 * 1.2, v2 * 0.9), 2.2, 0.55);

    float frost_mask = mu_saturate(max(ca.y * 0.75, edge_frost * (0.35 + 0.82 * fern)));
    float crystals = mu_saturate((1.0 - smoothstep(0.0, 0.14, v1)) * 0.72
                               + (1.0 - smoothstep(0.0, 0.11, v2)) * 0.55
                               + (1.0 - smoothstep(0.0, 0.09, v3)) * 0.38);

    /* Crystalline normal from Voronoi gradient */
    float e = 0.004;
    float hx = mu_worley2_edge((uv + float2(e, 0.0)) * 27.0 + 0.4, 1.0, 41u) - v2;
    float hy = mu_worley2_edge((uv + float2(0.0, e)) * 27.0 + 0.4, 1.0, 41u) - v2;
    float3 N = mu_safe_normalize(float3(-hx * 16.0 * frost_mask, -hy * 16.0 * frost_mask, 1.0));

    /* Chromatic refractive distortion through frozen pane */
    float2 refract_off = N.xy * (0.012 + 0.018 * frost_mask);
    MuDispersionUV disp = mu_schlick_dispersion_uv(uv + refract_off, float2(0.5), 0.008 * frost_mask, 0.25);
    float3 bg = float3(
        fg_backdrop(disp.r, t).r,
        fg_backdrop(disp.g, t).g,
        fg_backdrop(disp.b, t).b);

    /* Multi-tap frost scatter blur when thick */
    float3 blur = bg * 0.4;
    float b = 0.010 * frost_mask;
    blur += fg_backdrop(uv + refract_off + float2( b,  0.0), t) * 0.15;
    blur += fg_backdrop(uv + refract_off + float2(-b,  0.0), t) * 0.15;
    blur += fg_backdrop(uv + refract_off + float2( 0.0,  b), t) * 0.15;
    blur += fg_backdrop(uv + refract_off + float2( 0.0, -b), t) * 0.15;

    float3 ice_tint = lerp(float3(0.58, 0.76, 0.96), float3(0.86, 0.94, 1.05), crystals);
    float3 col = lerp(bg, blur * ice_tint + ice_tint * 0.14 * frost_mask * crystals, frost_mask * 0.78);

    /* Crisp crystalline specular glints + faint iridescent frost edge */
    float3 L = mu_safe_normalize(float3(0.35, 0.45, 0.82));
    float3 V = float3(0.0, 0.0, 1.0);
    float glint = mu_pow8(mu_pow4(mu_saturate(dot(N, mu_safe_normalize(L + V)))));
    float sparkle = select(mu_hash01(uint3(uint2(inp.pos.xy), 33u)) > 0.992, 1.0, 0.0) * frost_mask;
    col += float3(1.15, 1.45, 1.85) * (glint * 0.75 + sparkle * 0.85);
    col += mu_thin_film_airy(mu_saturate(dot(N, V)), 380.0 + crystals * 220.0, 1.31) * crystals * frost_mask * 0.22;

    /* Dark wooden window mullion frame for grounded composition */
    float frame = step(0.485, abs(uv.x - 0.5)) + step(0.475, abs(uv.y - 0.5));
    float cross_bar = step(abs(uv.x - 0.5), 0.009) + step(abs(uv.y - 0.5), 0.014);
    col = lerp(col, float3(0.035, 0.028, 0.024), mu_saturate(frame + cross_bar));
    return float4(col, 1.0);
}
