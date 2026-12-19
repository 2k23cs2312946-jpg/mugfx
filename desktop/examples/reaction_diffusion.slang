/* examples/reaction_diffusion.slang — 34. Gray-Scott reaction-diffusion sculpture.
 * Uses the exact Gray-Scott PDE from mu_lib/mu/shaders/proc_model.slang rd_step
 * with live compute ping-pong driving raymarched ceramic displacement. */
#include "lab_common.slang"
#include "../../mu_lib/mu/shaders/sdf.slang"
#include "../../mu_lib/mu/shaders/color_palette.slang"
#include "../../mu_lib/mu/shaders/optics.slang"

[shader("compute")]
[numthreads(8, 8, 1)]
void cs_rd_init(uint3 tid : SV_DispatchThreadID, uniform LabPush pc)
{
    if (tid.x >= pc.st_w || tid.y >= pc.st_h) return;
    RWTexture2D<float4> dst = g_storage[pc.st_dst];
    float2 uv = (float2(tid.xy) + 0.5) / float2(pc.st_w, pc.st_h);

    float u = 1.0, v = 0.0;
    /* Dense organic starter grid so coral/labyrinth patterns cover the whole sphere */
    float2 g = frac(uv * 10.0) - 0.5;
    float jitter = mu_hash01(uint3(uint2(floor(uv * 10.0)), 42u));
    if (length(g) < 0.14 + 0.06 * jitter && jitter > 0.15)
    {
        u = 0.50;
        v = 0.28 + 0.08 * mu_hash01(uint3(tid.xy, 9u));
    }
    dst[tid.xy] = float4(u, v, 0.0, 1.0);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void cs_rd_step(uint3 tid : SV_DispatchThreadID, uniform LabPush pc)
{
    if (tid.x >= pc.st_w || tid.y >= pc.st_h) return;
    RWTexture2D<float4> src = g_storage[pc.st_src];
    RWTexture2D<float4> dst = g_storage[pc.st_dst];
    int2 dims = int2(pc.st_w, pc.st_h);
    int2 g = int2(tid.xy);

    float2 c = src[g].xy;
    float u = c.x, v = c.y;

    /* 9-point isotropic Laplacian stencil (toroidal wrap) */
    int xm = (g.x - 1 + dims.x) % dims.x;
    int xp = (g.x + 1) % dims.x;
    int ym = (g.y - 1 + dims.y) % dims.y;
    int yp = (g.y + 1) % dims.y;

    float2 lap = -c
        + 0.20 * (src[int2(xm, g.y)].xy + src[int2(xp, g.y)].xy + src[int2(g.x, ym)].xy + src[int2(g.x, yp)].xy)
        + 0.05 * (src[int2(xm, ym)].xy + src[int2(xp, ym)].xy + src[int2(xm, yp)].xy + src[int2(xp, yp)].xy);

    /* Coral/brain-like Gray-Scott regime */
    float Du = 1.0;
    float Dv = 0.5;
    float F  = pc.params.x;
    float k  = pc.params.y;
    float dt = 1.0;

    float uvv = u * v * v;
    float un = mu_saturate(u + (Du * lap.x - uvv + F * (1.0 - u)) * dt);
    float vn = mu_saturate(v + (Dv * lap.y + uvv - (F + k) * v) * dt);
    dst[g] = float4(un, vn, un - vn, 1.0);
}

float rd_sample_v(Texture2D<float4> tex, SamplerState s, float3 p)
{
    /* Seamless spherical-to-UV projection for sculptural displacement */
    float3 n = mu_safe_normalize(p);
    float2 uv = float2(atan2(n.z, n.x) / MU_2PI + 0.5, asin(clamp(n.y, -1.0, 1.0)) / MU_PI + 0.5);
    return tex.SampleLevel(s, uv, 0).y;
}

float rd_map(float3 p, Texture2D<float4> tex, SamplerState s, out float mat_id, out float v_out)
{
    float v = rd_sample_v(tex, s, p);
    float r = 1.28 + 0.24 * smoothstep(0.08, 0.55, v);
    float d_sculpt = length(p) - r;
    float d_plinth = mu_sd_cylinder(p - float3(0.0, -1.65, 0.0), 1.15, 0.14);
    float d_floor = p.y + 1.79;
    float d = min(d_sculpt, min(d_plinth, d_floor));
    mat_id = select(d_sculpt <= min(d_plinth, d_floor), 2.0, select(d_plinth <= d_floor, 1.0, 0.0));
    v_out = v;
    return d * 0.72;
}

float3 rd_normal(float3 p, Texture2D<float4> tex, SamplerState s)
{
    float m, v;
    float2 e = float2(0.004, -0.004);
    return mu_safe_normalize(
        e.xyy * rd_map(p + e.xyy, tex, s, m, v) +
        e.yyx * rd_map(p + e.yyx, tex, s, m, v) +
        e.yxy * rd_map(p + e.yxy, tex, s, m, v) +
        e.xxx * rd_map(p + e.xxx, tex, s, m, v));
}

[shader("fragment")]
float4 fs_reaction_diffusion(LabVsOut inp, uniform LabPush pc) : SV_Target0
{
    Texture2D<float4> rd_tex = g_textures[pc.tex0];
    SamplerState s = g_samplers[pc.samp_lin];
    float aspect = pc.res.x * pc.res.w;
    float3 ro = pc.cam.xyz;
    float3 rd = lab_camera_ray(inp.uv, ro, pc.target.xyz, aspect, 0.45);

    /* Minimal studio backdrop */
    float bg = mu_saturate(rd.y * 0.5 + 0.5);
    float3 col = lerp(float3(0.04, 0.05, 0.08), float3(0.11, 0.14, 0.19), bg);

    float dist = 0.0, mat = 0.0, vval = 0.0;
    bool hit = false;
    for (int i = 0; i < 88; ++i)
    {
        float3 p = ro + rd * dist;
        float d = rd_map(p, rd_tex, s, mat, vval);
        if (d < 0.002) { hit = true; break; }
        dist += d;
        if (dist > 28.0) break;
    }

    if (hit)
    {
        float3 p = ro + rd * dist;
        float3 N = rd_normal(p, rd_tex, s);
        float3 V = -rd;
        float3 L1 = mu_safe_normalize(float3( 0.68, 0.85,  0.52));
        float3 L2 = mu_safe_normalize(float3(-0.72, 0.35, -0.45));
        float NoL1 = mu_saturate(dot(N, L1));
        float NoL2 = mu_saturate(dot(N, L2));
        float NoV  = mu_saturate(dot(N, V));
        float fres = mu_fresnel_schlick_scalar(NoV, 0.06);

        if (mat > 1.5)
        {
            /* Glossy porcelain sculpture: warm ivory valleys + deep cobalt/teal reaction ridges */
            float ridge = smoothstep(0.10, 0.38, vval);
            float3 ivory = float3(0.92, 0.89, 0.82);
            float3 glaze = mu_cosine_palette(vval * 1.45 + 0.10,
                                             float3(0.08, 0.22, 0.42),
                                             float3(0.16, 0.28, 0.38),
                                             float3(1.0, 0.85, 0.7),
                                             float3(0.58, 0.28, 0.12));
            float3 albedo = lerp(ivory, glaze, ridge);
            float ao = lerp(0.45, 1.0, smoothstep(0.02, 0.26, vval));
            float3 R = reflect(-V, N);
            float spec1 = mu_pow8(mu_pow4(mu_saturate(dot(R, L1)))) * 1.8;
            float spec2 = mu_pow8(mu_saturate(dot(R, L2))) * 0.55;
            float3 env = lerp(float3(0.10, 0.14, 0.18), float3(0.55, 0.68, 0.85), mu_saturate(R.y * 0.5 + 0.5));
            col = albedo * (0.24 * ao + NoL1 * 1.35 + NoL2 * 0.35)
                + env * fres * 0.85
                + float3(1.0, 0.97, 0.92) * spec1
                + float3(0.65, 0.82, 1.0) * spec2;
        }
        else if (mat > 0.5)
        {
            col = float3(0.14, 0.14, 0.16) * (0.35 + NoL1 * 0.95);
        }
        else
        {
            float shadow = smoothstep(0.55, 2.2, length(p.xz));
            col = float3(0.16, 0.18, 0.21) * (0.35 + 0.65 * shadow) * (0.4 + NoL1 * 0.7);
        }
    }
    return float4(col, 1.0);
}
