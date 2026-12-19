/* examples/kintsugi_ceramic.slang — 32. Kintsugi ceramic (proc_voronoi.slang). */
#include "lab_common.slang"
#include "../../mu_lib/mu/shaders/proc_voronoi.slang"
#include "../../mu_lib/mu/shaders/sdf.slang"
#include "../../mu_lib/mu/shaders/lighting.slang"
#include "../../mu_lib/mu/shaders/optics.slang"

float kc_vase_sd(float3 p)
{
    /* Turned ceramic tea-bowl / vase profile via radial lathe */
    float y = p.y;
    float r_profile = 0.68 + 0.36 * sin(y * 1.42 + 0.52) - 0.16 * y * y;
    r_profile = max(r_profile, 0.28);
    float d_outer = length(p.xz) - r_profile;
    float body = max(d_outer, max(y - 1.06, -1.10 - y));
    float foot = mu_sd_cylinder(p - float3(0.0, -1.15, 0.0), 0.56, 0.11);
    float d = mu_sd_smin(body, foot, 0.08);
    /* Hollow rim cavity inside top opening */
    float rim_cut = max(length(p.xz) - (r_profile - 0.09), 0.72 - y);
    return max(d, -rim_cut) * 0.85;
}

float kc_map(float3 p, out float mat_id)
{
    float d_vase = kc_vase_sd(p);
    float d_floor = p.y + 1.26;
    mat_id = select(d_vase < d_floor, 1.0, 0.0);
    return min(d_vase, d_floor);
}

float3 kc_normal(float3 p)
{
    float m;
    float2 e = float2(0.002, -0.002);
    return mu_safe_normalize(
        e.xyy * kc_map(p + e.xyy, m) +
        e.yyx * kc_map(p + e.yyx, m) +
        e.yxy * kc_map(p + e.yxy, m) +
        e.xxx * kc_map(p + e.xxx, m));
}

/* Cylindrical crack coordinates using proc_voronoi.slang mu_worley2_edge. */
float kc_crack(float3 p, out float cell_h)
{
    float ang = atan2(p.z, p.x);
    float2 uv = float2(ang * 1.15, p.y * 1.35);
    /* Organic warp so cracks feel fractured instead of straight polygons */
    float2 warp = float2(mu_fbm4(uv * 2.4, 2.0, 0.5),
                         mu_fbm4(uv * 2.4 + float2(7.3, 4.1), 2.0, 0.5)) - 0.5;
    float2 q = uv + warp * 0.32;
    float e1 = mu_worley2_edge(q, 0.65, 17u);
    float e2 = mu_worley2_edge(q + float2(2.1, 1.3), 0.38, 53u);
    float crack_main = 1.0 - smoothstep(0.018, 0.082, e1);
    float crack_sub  = (1.0 - smoothstep(0.010, 0.044, e2)) * 0.82 * smoothstep(0.18, 0.72, mu_value_noise2(q * 1.6));
    cell_h = mu_worley2_cellid(q, 0.65, 17u);
    return max(crack_main, crack_sub);
}

[shader("fragment")]
float4 fs_kintsugi_ceramic(LabVsOut inp, uniform LabPush pc) : SV_Target0
{
    float t = pc.time.x;
    float aspect = pc.res.x * pc.res.w;
    float3 ro = pc.cam.xyz;
    float3 rd = lab_camera_ray(inp.uv, ro, pc.target.xyz, aspect, 0.44);

    /* Warm museum gallery backdrop */
    float bg_g = mu_saturate(rd.y * 0.5 + 0.5);
    float3 col = lerp(float3(0.035, 0.032, 0.030), float3(0.11, 0.095, 0.085), bg_g);

    float dist = 0.0, mat = 0.0;
    bool hit = false;
    for (int i = 0; i < 96; ++i)
    {
        float3 p = ro + rd * dist;
        float d = kc_map(p, mat);
        if (d < 0.0015) { hit = true; break; }
        dist += d;
        if (dist > 28.0) break;
    }

    if (hit)
    {
        float3 p = ro + rd * dist;
        float3 N = kc_normal(p);
        float3 V = -rd;
        float3 L1 = mu_safe_normalize(float3(0.70, 0.82, 0.55));
        float3 L2 = mu_safe_normalize(float3(-0.75, 0.35, -0.45));

        if (mat > 0.5)
        {
            float cell_id;
            float seam = kc_crack(p, cell_id);
            float seam_ridge = smoothstep(0.15, 0.72, seam);
            /* Perturb normal slightly along the raised lacquer-gold ridge */
            float ch;
            float eps = 0.01;
            float sx = kc_crack(p + float3(eps, 0.0, 0.0), ch) - seam;
            float sy = kc_crack(p + float3(0.0, eps, 0.0), ch) - seam;
            float3 Ng = mu_safe_normalize(N - float3(sx, sy, 0.0) * 14.0);
            N = mu_safe_normalize(lerp(N, Ng, seam_ridge * 0.85));

            /* Subtle per-shard celadon/ivory stoneware tint */
            float glaze_var = frac(cell_id * 11.37);
            float speckle = mu_value_noise2(float2(atan2(p.z, p.x) * 40.0, p.y * 40.0));
            float3 ceramic = lerp(float3(0.22, 0.25, 0.28), float3(0.12, 0.16, 0.18), glaze_var * 0.65);
            ceramic *= 0.88 + 0.18 * speckle;
            ceramic = lerp(ceramic, float3(0.10, 0.08, 0.07), smoothstep(-0.98, -1.16, p.y) * 0.75);

            /* Warm 24k metallic gold seam */
            float gold_grain = mu_value_noise2(float2(atan2(p.z, p.x) * 90.0, p.y * 90.0));
            float3 gold_f0 = lerp(float3(1.00, 0.72, 0.22), float3(1.12, 0.90, 0.44), gold_grain);
            float3 albedo = lerp(ceramic, gold_f0, seam_ridge);
            float3 f0     = lerp(float3(0.05), gold_f0, seam_ridge);
            float rough   = lerp(0.22, 0.14 + 0.08 * gold_grain, seam_ridge);
            MuSurface surf = mu_surface(albedo, N, V, rough, seam_ridge);

            float3 direct = mu_pbr_direct(surf, L1, float3(2.8, 2.5, 2.05))
                          + mu_pbr_direct(surf, L2, float3(0.65, 0.82, 1.15));

            /* Analytic studio reflection for glossy gold & glazed ceramic */
            float3 R = reflect(-V, N);
            float strip = smoothstep(0.35, 0.95, dot(R, L1)) * 2.6
                        + smoothstep(0.45, 0.95, dot(R, L2)) * 1.1;
            float3 F = mu_fresnel_roughness(mu_saturate(dot(N, V)), f0, rough);
            float3 env = (float3(0.16, 0.14, 0.12) + float3(1.0, 0.92, 0.78) * strip) * F;

            /* Subtle red-lacquer urushi edge halo around gold seams */
            float urushi = smoothstep(0.02, 0.25, seam) * (1.0 - smoothstep(0.35, 0.65, seam));
            col = lerp(direct + env, float3(0.32, 0.07, 0.04), urushi * 0.34);
        }
        else
        {
            /* Dark oiled walnut tabletop */
            float grain = mu_fbm4(p.xz * float2(2.0, 9.0), 2.0, 0.5);
            float3 wood = lerp(float3(0.055, 0.036, 0.024), float3(0.11, 0.072, 0.046), grain);
            float ao = smoothstep(0.42, 1.45, length(p.xz));
            float NoL = mu_saturate(dot(N, L1));
            float3 R = reflect(-V, N);
            float spec = mu_pow8(mu_saturate(dot(R, L1))) * 0.18;
            col = wood * (0.28 + 1.15 * NoL) * (0.30 + 0.70 * ao) + float3(1.0, 0.88, 0.72) * spec;
        }
        float fog = 1.0 - exp2(-dist * 0.05);
        col = lerp(col, float3(0.045, 0.04, 0.038), fog);
    }
    return float4(col, 1.0);
}
