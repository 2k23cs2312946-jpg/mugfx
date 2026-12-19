/* examples/sdf_garden.slang — 36. SDF morphing garden / metaballs (sdf.slang). */
#include "lab_common.slang"
#include "../../mu_lib/mu/shaders/sdf.slang"
#include "../../mu_lib/mu/shaders/color_palette.slang"
#include "../../mu_lib/mu/shaders/optics.slang"

float sg_map(float3 p, float t, out float mat_id)
{
    /* Morphing organic metaball cluster using mu_sd_smin */
    float3 b0 = float3( 0.0,  0.55 + 0.25 * sin(t * 1.1), 0.0);
    float3 b1 = float3( 0.95 * cos(t * 0.7), 0.75 + 0.28 * sin(t * 1.3 + 1.0), 0.75 * sin(t * 0.7));
    float3 b2 = float3(-0.90 * cos(t * 0.6 + 0.8), 0.48 + 0.22 * cos(t * 1.2), 0.85 * sin(t * 0.8 + 1.2));
    float3 b3 = float3( 0.45 * sin(t * 0.9), 1.35 + 0.20 * cos(t * 0.95), -0.42 * cos(t * 0.8));
    float3 b4 = float3(-0.55 * sin(t * 0.8), 0.15 + 0.18 * sin(t * 1.4), -0.65 * cos(t * 0.7));

    float blobs = mu_sd_sphere(p - b0, 0.70);
    blobs = mu_sd_smin(blobs, mu_sd_sphere(p - b1, 0.46), 0.55);
    blobs = mu_sd_smin(blobs, mu_sd_sphere(p - b2, 0.42), 0.55);
    blobs = mu_sd_smin(blobs, mu_sd_sphere(p - b3, 0.36), 0.50);
    blobs = mu_sd_smin(blobs, mu_sd_sphere(p - b4, 0.40), 0.55);

    /* Gently tilted morphing torus halo */
    float2 rot_yz = mu_sd_rotate2_cs(p.yz - float2(0.75, 0.0), mu_sincos(0.55 + 0.25 * sin(t * 0.4)));
    float3 tp = float3(p.x, rot_yz.x, rot_yz.y);
    float ring = mu_sd_torus(tp, float2(1.48, 0.13 + 0.03 * sin(t * 1.5)));
    float morph = mu_sd_smin(blobs, ring, 0.32);

    /* Sculpted stepping stones around the pool */
    float stones = 1e6;
    [ForceUnroll]
    for (int i = 0; i < 6; ++i)
    {
        float a = float(i) * (MU_2PI / 6.0) + 0.25;
        float3 sp = float3(cos(a) * 2.65, -0.78 + 0.06 * sin(float(i) * 1.9), sin(a) * 2.65);
        float st = mu_sd_cylinder(p - sp, 0.42 + 0.08 * sin(float(i) * 2.3), 0.22);
        stones = min(stones, mu_sd_round(st, 0.08));
    }

    float pond = p.y + 0.88 - 0.018 * sin(length(p.xz) * 7.0 - t * 2.6);

    float d = min(morph, min(stones, pond));
    mat_id = select(morph <= min(stones, pond), 2.0, select(stones <= pond, 1.0, 0.0));
    return d;
}

float3 sg_normal(float3 p, float t)
{
    float m;
    float2 e = float2(0.0025, -0.0025);
    return mu_safe_normalize(
        e.xyy * sg_map(p + e.xyy, t, m) +
        e.yyx * sg_map(p + e.yyx, t, m) +
        e.yxy * sg_map(p + e.yxy, t, m) +
        e.xxx * sg_map(p + e.xxx, t, m));
}

float sg_soft_shadow(float3 ro, float3 rd, float t)
{
    float res = 1.0, dist = 0.04, m;
    for (int i = 0; i < 28; ++i)
    {
        float h = sg_map(ro + rd * dist, t, m);
        res = min(res, 10.0 * h / max(dist, 0.02));
        dist += clamp(h, 0.03, 0.35);
        if (res < 0.01 || dist > 12.0) break;
    }
    return mu_saturate(res);
}

float sg_ao(float3 p, float3 n, float t)
{
    float occ = 0.0, w = 1.0, m;
    for (int i = 1; i <= 5; ++i)
    {
        float h = 0.08 * float(i);
        float d = sg_map(p + n * h, t, m);
        occ += (h - d) * w;
        w *= 0.65;
    }
    return mu_saturate(1.0 - 1.9 * occ);
}

[shader("fragment")]
float4 fs_sdf_garden(LabVsOut inp, uniform LabPush pc) : SV_Target0
{
    float t = pc.time.x;
    float aspect = pc.res.x * pc.res.w;
    float3 ro = pc.cam.xyz;
    float3 rd = lab_camera_ray(inp.uv, ro, pc.target.xyz, aspect, 0.48);

    float3 L = mu_safe_normalize(float3(0.58, 0.66, 0.48));
    float sky_h = mu_saturate(rd.y * 0.5 + 0.5);
    float3 sky = lerp(float3(0.76, 0.50, 0.42), float3(0.16, 0.34, 0.62), smoothstep(0.32, 0.95, sky_h));
    sky += float3(1.2, 0.85, 0.55) * mu_pow8(mu_saturate(dot(rd, L))) * 0.7;
    float3 col = sky;

    float dist = 0.0, mat = 0.0;
    bool hit = false;
    for (int i = 0; i < 96; ++i)
    {
        float3 p = ro + rd * dist;
        float d = sg_map(p, t, mat);
        if (d < 0.002) { hit = true; break; }
        dist += d;
        if (dist > 32.0) break;
    }

    if (hit)
    {
        float3 p = ro + rd * dist;
        float3 N = sg_normal(p, t);
        float3 V = -rd;
        float sh = sg_soft_shadow(p + N * 0.02, L, t);
        float ao = sg_ao(p, N, t);
        float NoL = mu_saturate(dot(N, L));
        float NoV = mu_saturate(dot(N, V));
        float fres = mu_fresnel_schlick_scalar(NoV, 0.05);

        if (mat > 1.5)
        {
            /* Iridescent botanical metaball glaze */
            float3 base = mu_cosine_palette(p.y * 0.38 + sin(p.x * 0.8 + t * 0.2) * 0.15,
                                            float3(0.62, 0.56, 0.60),
                                            float3(0.36, 0.32, 0.28),
                                            float3(1.0, 1.0, 1.0),
                                            float3(0.10, 0.42, 0.65));
            float3 irid = mu_thin_film_airy(NoV, 360.0 + p.y * 120.0, 1.42);
            float sss = mu_pow3(mu_saturate(dot(V, -L) * 0.5 + 0.5)) * (1.0 - NoV);
            float spec = mu_pow8(mu_pow2(mu_saturate(dot(N, mu_safe_normalize(L + V)))));
            col = base * (0.30 * ao + NoL * sh * 1.15)
                + float3(1.0, 0.55, 0.42) * sss * 0.45
                + lerp(sky, irid, 0.55) * fres * 0.72
                + float3(1.4, 1.3, 1.1) * spec * 0.9;
        }
        else if (mat > 0.5)
        {
            /* Warm mossy stepping stones */
            float moss = smoothstep(0.65, 0.92, N.y);
            float3 stone = lerp(float3(0.54, 0.50, 0.46), float3(0.26, 0.46, 0.28), moss * 0.7);
            col = stone * (0.28 * ao + NoL * sh * 1.05);
        }
        else
        {
            /* Shallow mirror pond reflecting sky and garden */
            float3 R = reflect(rd, N);
            float3 refl = lerp(float3(0.76, 0.50, 0.42), float3(0.16, 0.34, 0.62), smoothstep(0.0, 0.65, R.y));
            float3 deep = float3(0.03, 0.14, 0.22);
            col = lerp(deep * (0.35 + 0.65 * ao * sh), refl, mu_saturate(fres * 1.15 + 0.12));
        }

        float fog = 1.0 - exp2(-dist * 0.048);
        col = lerp(col, float3(0.55, 0.46, 0.48), fog);
    }
    return float4(col, 1.0);
}
