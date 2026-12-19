/* examples/quasicrystal_temple.slang — 37. Kaleidoscope / quasicrystal temple. */
#include "lab_common.slang"
#include "../../mu_lib/mu/shaders/proc_patterns.slang"
#include "../../mu_lib/mu/shaders/sdf.slang"
#include "../../mu_lib/mu/shaders/color_palette.slang"
#include "../../mu_lib/mu/shaders/optics.slang"

float qt_map(float3 p, float t, out float pat_val)
{
    /* Polar 7-fold kaleidoscope fold around Y axis */
    float2 polar = mu_sd_polar(p.xz, 7.0);
    float2 folded = float2(cos(polar.y), sin(polar.y)) * polar.x;
    float3 q = float3(folded.x, p.y, folded.y);

    /* Quasicrystal surface relief from proc_patterns.slang */
    float qc5 = mu_quasicrystal5(p.xz, 2.6, t * 0.08);
    float qc7 = mu_quasicrystal7(float2(p.x, p.z + p.y * 0.35), 2.1, -t * 0.05);
    pat_val = 0.5 + 0.5 * (qc5 * 0.6 + qc7 * 0.4);

    /* Central levitating quasicrystal core */
    float core = mu_sd_octahedron(p - float3(0.0, 0.9 + 0.14 * sin(t * 1.1), 0.0), 0.72) - 0.06 * qc5;

    /* Ring of 7 carved temple pillars */
    float3 col_p = q - float3(3.15, 0.0, 0.0);
    float pillar = mu_sd_box(col_p, float3(0.28, 2.4, 0.28)) - 0.045 * sin(col_p.y * 9.0);

    /* Overhead radial arch ribs */
    float arch = mu_sd_torus(float3(q.x - 1.65, q.y - 2.35, q.z), float2(1.5, 0.16));
    float temple = min(pillar, arch);

    /* Carved stepped floor inlaid with quasicrystal height pattern */
    float floor_d = p.y + 1.25 - 0.10 * qc5 - 0.05 * smoothstep(2.2, 4.0, length(p.xz));

    return min(core, min(temple, floor_d)) * 0.72;
}

float3 qt_normal(float3 p, float t)
{
    float pv;
    float2 e = float2(0.003, -0.003);
    return mu_safe_normalize(
        e.xyy * qt_map(p + e.xyy, t, pv) +
        e.yyx * qt_map(p + e.yyx, t, pv) +
        e.yxy * qt_map(p + e.yxy, t, pv) +
        e.xxx * qt_map(p + e.xxx, t, pv));
}

[shader("fragment")]
float4 fs_quasicrystal_temple(LabVsOut inp, uniform LabPush pc) : SV_Target0
{
    float t = pc.time.x;
    float aspect = pc.res.x * pc.res.w;
    float3 ro = pc.cam.xyz;
    float3 rd = lab_camera_ray(inp.uv, ro, pc.target.xyz, aspect, 0.52);

    float3 bg = lerp(float3(0.015, 0.012, 0.032), float3(0.075, 0.035, 0.105), mu_saturate(rd.y * 0.5 + 0.5));
    float3 col = bg;

    float dist = 0.0, pv = 0.0;
    bool hit = false;
    for (int i = 0; i < 96; ++i)
    {
        float3 p = ro + rd * dist;
        float d = qt_map(p, t, pv);
        if (d < 0.002) { hit = true; break; }
        dist += d;
        if (dist > 34.0) break;
    }

    if (hit)
    {
        float3 p = ro + rd * dist;
        float3 N = qt_normal(p, t);
        float3 V = -rd;
        float3 L1 = mu_safe_normalize(float3( 0.55, 0.78,  0.42));
        float3 L2 = mu_safe_normalize(float3(-0.65, 0.35, -0.58));
        float NoV = mu_saturate(dot(N, V));
        float fres = mu_fresnel_schlick_scalar(NoV, 0.25);

        float3 metal = mu_cosine_palette(pv * 0.85 + 0.08 * p.y + t * 0.04,
                                         float3(0.30, 0.22, 0.14),
                                         float3(0.28, 0.21, 0.16),
                                         float3(1.0, 0.9, 0.8),
                                         float3(0.02, 0.14, 0.34));
        float is_floor = smoothstep(-1.05, -1.25, p.y);
        metal = lerp(metal, float3(0.06, 0.05, 0.08), is_floor * 0.82);
        float3 R = reflect(-V, N);
        float spec1 = mu_pow8(mu_saturate(dot(R, L1))) * 2.1;
        float spec2 = mu_pow8(mu_saturate(dot(R, L2))) * 1.1;
        float rim = mu_fresnel_rim_power(NoV, 2.8);

        /* Warm emissive veins along quasicrystal crests */
        float vein = smoothstep(0.68, 0.82, pv);
        float core_glow = exp2(-length(p - float3(0.0, 0.9, 0.0)) * 1.4);

        col = metal * (0.14 + 0.82 * mu_saturate(dot(N, L1)) + 0.42 * mu_saturate(dot(N, L2)))
            + metal * (spec1 + spec2) * fres
            + float3(1.25, 0.62, 0.20) * (vein * 0.55 + rim * 0.30)
            + float3(1.1, 0.82, 0.45) * core_glow * 0.45;

        float fog = 1.0 - exp2(-dist * 0.062);
        col = lerp(col, bg, fog);
    }

    /* Central temple beacon glow */
    float3 to_core = float3(0.0, 0.9, 0.0) - ro;
    float proj = max(dot(to_core, rd), 0.0);
    float d_ray = length(to_core - rd * proj);
    col += float3(1.6, 0.95, 0.42) * exp2(-d_ray * 3.8) * 0.45;
    return float4(col, 1.0);
}
