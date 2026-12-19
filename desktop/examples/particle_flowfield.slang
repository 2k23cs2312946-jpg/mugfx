/* examples/particle_flowfield.slang — 35. Strange-attractor / curl-noise flowfield. */
#include "lab_common.slang"
#include "../../mu_lib/mu/shaders/proc_flowmap.slang"
#include "../../mu_lib/mu/shaders/color_palette.slang"

/* Advect/decay persistent trail buffer along divergence-free curl-noise ribbons. */
[shader("compute")]
[numthreads(8, 8, 1)]
void cs_flow_init(uint3 tid : SV_DispatchThreadID, uniform LabPush pc)
{
    if (tid.x >= pc.st_w || tid.y >= pc.st_h) return;
    RWTexture2D<float4> dst = g_storage[pc.st_dst];
    dst[tid.xy] = float4(0.0, 0.0, 0.0, 1.0);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void cs_flow_step(uint3 tid : SV_DispatchThreadID, uniform LabPush pc)
{
    if (tid.x >= pc.st_w || tid.y >= pc.st_h) return;
    RWTexture2D<float4> src = g_storage[pc.st_src];
    RWTexture2D<float4> dst = g_storage[pc.st_dst];
    float2 dims = float2(pc.st_w, pc.st_h);
    float2 uv = (float2(tid.xy) + 0.5) / dims;
    float t = pc.time.x + pc.time.w * 0.018;

    /* Divergence-free flow vector from proc_flowmap.slang */
    float2 p = (uv - 0.5) * float2(dims.x / dims.y, 1.0) * 3.0;
    float2 flow = mu_flow_noise2(p, 0.85, t * 0.35, 19u);
    /* Back-trace UV with 4-tap bilinear fetch for silky ribbon advection + gentle decay */
    float2 prev_uv = mu_flow_advect(uv, -flow * float2(0.0038, 0.0068), 1.0);
    float2 pf = prev_uv * dims - 0.5;
    int2 p0 = int2(floor(pf));
    float2 f = frac(pf);
    int2 mx = int2(pc.st_w - 1, pc.st_h - 1);
    float3 c00 = src[clamp(p0 + int2(0, 0), int2(0), mx)].rgb;
    float3 c10 = src[clamp(p0 + int2(1, 0), int2(0), mx)].rgb;
    float3 c01 = src[clamp(p0 + int2(0, 1), int2(0), mx)].rgb;
    float3 c11 = src[clamp(p0 + int2(1, 1), int2(0), mx)].rgb;
    float3 trail = lerp(lerp(c00, c10, f.x), lerp(c01, c11, f.x), f.y) * 0.968;

    /* Emit glowing ribbon emitters orbiting a Thomas/Lissajous-like attractor path */
    float3 emit = float3(0.0);
    [ForceUnroll]
    for (int i = 0; i < 18; ++i)
    {
        float fi = float(i);
        float ph = t * (0.65 + 0.04 * fi) + fi * 0.3490658;
        float2 ep = float2(
            sin(ph * 1.13 + cos(ph * 0.41)) * 0.95 + cos(ph * 2.11) * 0.30,
            sin(ph * 0.89 - sin(ph * 1.47)) * 0.68 + sin(ph * 1.73) * 0.25);
        ep += flow * 0.08;
        float d = length(p - ep);
        float glow = exp2(-d * d * 950.0);
        float3 col = mu_cosine_palette(fi / 18.0 + t * 0.08,
                                       float3(0.50, 0.50, 0.55),
                                       float3(0.50, 0.45, 0.50),
                                       float3(1.0, 1.0, 1.0),
                                       float3(0.00, 0.33, 0.67));
        emit += col * glow * 1.45;
    }

    dst[tid.xy] = float4(min(trail + emit, float3(8.0)), 1.0);
}

[shader("fragment")]
float4 fs_particle_flowfield(LabVsOut inp, uniform LabPush pc) : SV_Target0
{
    Texture2D<float4> trail_tex = g_textures[pc.tex0];
    SamplerState s = g_samplers[pc.samp_lin];
    float3 trail = trail_tex.SampleLevel(s, inp.uv, 0).rgb;

    /* Subtle dark indigo cosmos backdrop + vector streamline shimmer */
    float2 p = (inp.uv - 0.5) * float2(pc.res.x * pc.res.w, 1.0) * 3.0;
    float2 f = mu_flow_noise2(p, 0.85, pc.time.x * 0.35, 19u);
    float mag = length(f);
    float3 bg = float3(0.008, 0.011, 0.026) + float3(0.008, 0.018, 0.042) * mu_saturate(mag * 0.35);

    /* Slight radial glow boost around high-energy ribbons */
    float3 out_c = bg + trail * 1.15;
    return float4(out_c, 1.0);
}
