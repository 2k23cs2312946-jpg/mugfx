/* examples/spirograph_laser.slang — 40. Spirograph / kinetic laser plot. */
#include "lab_common.slang"
#include "../../mu_lib/mu/shaders/proc_curves.slang"
#include "../../mu_lib/mu/shaders/color_palette.slang"
#include "../../mu_lib/mu/shaders/optics.slang"

[shader("compute")]
[numthreads(8, 8, 1)]
void cs_laser_init(uint3 tid : SV_DispatchThreadID, uniform LabPush pc)
{
    if (tid.x >= pc.st_w || tid.y >= pc.st_h) return;
    g_storage[pc.st_dst][tid.xy] = float4(0.0, 0.0, 0.0, 1.0);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void cs_laser_step(uint3 tid : SV_DispatchThreadID, uniform LabPush pc)
{
    if (tid.x >= pc.st_w || tid.y >= pc.st_h) return;
    RWTexture2D<float4> src = g_storage[pc.st_src];
    RWTexture2D<float4> dst = g_storage[pc.st_dst];

    float2 dims = float2(pc.st_w, pc.st_h);
    float2 uv = (float2(tid.xy) + 0.5) / dims;
    float2 p = (uv - 0.5) * float2(dims.x / dims.y, 1.0) * 2.35;

    /* Exponential phosphor decay */
    float3 trail = src[tid.xy].rgb * 0.988;

    /* Accumulate sweeping hypotrochoid + Lissajous laser beam heads */
    float t0 = (pc.time.x + pc.time.w * 0.025) * 1.65;
    float3 emit = float3(0.0);
    [ForceUnroll]
    for (int i = 0; i < 6; ++i)
    {
        float tt = t0 - float(i) * 0.015;
        /* Classic harmonic spirograph (hypotrochoid R=0.82, r=0.29, d=0.46) */
        float R = 0.82, r = 0.29, d = 0.46;
        float k = (R - r) / r;
        float2 c1 = float2((R - r) * cos(tt) + d * cos(k * tt),
                           (R - r) * sin(tt) - d * sin(k * tt));
        float d1 = length(p - c1);

        /* Second harmonic rose/epitrochoid laser */
        float th = tt * 1.35 + 1.1;
        float rr = 0.52 + 0.34 * cos(5.0 * th * 0.6);
        float2 c2 = float2(rr * cos(th), rr * sin(th));
        float d2 = length(p - c2);

        float3 col1 = mu_cosine_palette(tt * 0.07,
                                        float3(0.35, 0.72, 0.65),
                                        float3(0.35, 0.28, 0.35),
                                        float3(1.0, 1.0, 1.0),
                                        float3(0.15, 0.35, 0.55));
        float3 col2 = float3(1.0, 0.48, 0.16);

        emit += col1 * exp2(-d1 * d1 * 2800.0) * 0.75;
        emit += col2 * exp2(-d2 * d2 * 3200.0) * 0.55;
    }

    dst[tid.xy] = float4(min(trail + emit, float3(8.0)), 1.0);
}

[shader("fragment")]
float4 fs_spirograph_laser(LabVsOut inp, uniform LabPush pc) : SV_Target0
{
    Texture2D<float4> trail_tex = g_textures[pc.tex0];
    SamplerState s = g_samplers[pc.samp_lin];
    float2 uv = mu_crt_barrel_uv(inp.uv, 0.10);
    float bounds = mu_crt_mask_bounds(uv);

    float2 p = (uv - 0.5) * float2(pc.res.x * pc.res.w, 1.0) * 2.35;
    /* Subtle phosphor oscilloscope graticule */
    float gx = smoothstep(0.014, 0.002, abs(frac(p.x * 2.0 + 0.5) - 0.5));
    float gy = smoothstep(0.014, 0.002, abs(frac(p.y * 2.0 + 0.5) - 0.5));
    float axis = smoothstep(0.008, 0.001, min(abs(p.x), abs(p.y)));
    float3 bg = float3(0.006, 0.014, 0.018) + float3(0.012, 0.045, 0.042) * max(max(gx, gy) * 0.5, axis);

    /* Subtle reference hypotrochoid curve outline from proc_curves.slang */
    float ref_d = mu_sd_rose2(p * 1.15, 5, 2, 0.008, 16);
    bg += float3(0.02, 0.07, 0.08) * smoothstep(0.05, 0.0, ref_d);

    float3 trail = trail_tex.SampleLevel(s, uv, 0).rgb;
    float3 col = (bg + trail * 1.35) * bounds;
    col *= mu_crt_scanline(uv, pc.res.y * 0.5, 0.12, 1.2);
    col *= mu_crt_aperture_grille(inp.pos.xy, 0.10);
    return float4(col, 1.0);
}
