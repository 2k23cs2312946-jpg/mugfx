/* examples/soap_bubble.slang — 31. Iridescent soap bubble / opal demo. */
#include "lab_common.slang"
#include "../../mu_lib/mu/shaders/optics.slang"
#include "../../mu_lib/mu/shaders/noise.slang"
#include "../../mu_lib/mu/shaders/sdf.slang"

float3 sb_env(float3 rd, float t)
{
    float h = mu_saturate(rd.y * 0.5 + 0.5);
    float3 low = float3(0.004, 0.006, 0.016);
    float3 mid = float3(0.010, 0.018, 0.042);
    float3 hi  = float3(0.025, 0.042, 0.088);
    float3 sky = lerp(low, lerp(mid, hi, smoothstep(0.35, 0.95, h)), smoothstep(0.0, 0.55, h));

    /* Crisp studio softboxes for curved reflections on the thin film */
    float3 l1 = mu_safe_normalize(float3( 0.65, 0.72,  0.45));
    float3 l2 = mu_safe_normalize(float3(-0.75, 0.40, -0.30));
    float3 l3 = mu_safe_normalize(float3( 0.10, 0.25, -0.95));
    sky += float3(1.15, 1.05, 0.90) * mu_pow8(mu_pow4(mu_saturate(dot(rd, l1))));
    sky += float3(0.28, 0.62, 0.88) * mu_pow8(mu_pow2(mu_saturate(dot(rd, l2))));
    sky += float3(0.75, 0.28, 0.68) * mu_pow8(mu_pow2(mu_saturate(dot(rd, l3))));

    /* Subtle dark studio floor grid for clear refraction distortion */
    if (rd.y < -0.02)
    {
        float tp = (-1.65) / rd.y;
        if (tp > 0.0 && tp < 40.0)
        {
            float2 fp = rd.xz * tp;
            float check = smoothstep(0.0, 0.08, abs(frac(fp.x * 0.5) - 0.5))
                        * smoothstep(0.0, 0.08, abs(frac(fp.y * 0.5) - 0.5));
            float glow = exp2(-tp * 0.18);
            float3 fl = lerp(float3(0.03, 0.04, 0.07), float3(0.11, 0.15, 0.22), check);
            float ripple = 0.5 + 0.5 * sin(length(fp) * 2.5 - t * 1.4);
            fl += float3(0.04, 0.12, 0.18) * ripple * exp2(-length(fp) * 0.35);
            sky = lerp(sky, fl, glow);
        }
    }
    return sky;
}

/* Returns hit distance and sphere index for a graceful cluster of floating bubbles. */
float2 sb_scene_spheres(float3 ro, float3 rd, float t, out float3 out_center, out float out_radius)
{
    float4 spheres[5];
    spheres[0] = float4( 0.0,  0.25 + 0.08 * sin(t * 0.9),  0.0, 1.28);
    spheres[1] = float4( 1.55, 0.55 + 0.12 * sin(t * 1.1 + 1.0), -0.35, 0.72);
    spheres[2] = float4(-1.45, 0.85 + 0.10 * sin(t * 0.8 + 2.2),  0.30, 0.58);
    spheres[3] = float4( 0.85,-0.55 + 0.09 * sin(t * 1.3 + 4.1),  1.15, 0.44);
    spheres[4] = float4(-0.92,-0.30 + 0.11 * sin(t * 1.0 + 3.1), -1.05, 0.48);

    float best_t = 1e6;
    float best_i = -1.0;
    out_center = float3(0.0);
    out_radius = 1.0;
    [ForceUnroll]
    for (int i = 0; i < 5; ++i)
    {
        float3 oc = ro - spheres[i].xyz;
        float b = dot(oc, rd);
        float c = dot(oc, oc) - spheres[i].w * spheres[i].w;
        float disc = b * b - c;
        if (disc > 0.0)
        {
            float th = -b - sqrt(disc);
            if (th > 0.01 && th < best_t)
            {
                best_t = th;
                best_i = float(i);
                out_center = spheres[i].xyz;
                out_radius = spheres[i].w;
            }
        }
    }
    return float2(best_t, best_i);
}

[shader("fragment")]
float4 fs_soap_bubble(LabVsOut inp, uniform LabPush pc) : SV_Target0
{
    float t = pc.time.x;
    float aspect = pc.res.x * pc.res.w;
    float3 ro = pc.cam.xyz;
    float3 rd = lab_camera_ray(inp.uv, ro, pc.target.xyz, aspect, 0.46);

    float3 col = sb_env(rd, t);
    float3 ctr;
    float rad;
    float2 hit = sb_scene_spheres(ro, rd, t, ctr, rad);
    if (hit.y >= 0.0)
    {
        float3 p = ro + rd * hit.x;
        float3 n0 = mu_safe_normalize(p - ctr);
        /* Gentle aerodynamic wobble on bubble surface normal */
        float wobble = mu_fbm4(n0.xy * 2.2 + float2(t * 0.25, -t * 0.18), 2.0, 0.5);
        float3 N = mu_safe_normalize(n0 + (float3(wobble, -wobble, wobble * 0.5) - 0.25) * 0.08);
        float3 V = -rd;
        float NoV = mu_saturate(dot(N, V));

        /* Swirling soap-film thickness (gravity drainage + fBm flow) */
        float2 flow_p = float2(atan2(n0.z, n0.x) * 1.4, n0.y * 2.4 + t * 0.22);
        float2 warp = mu_domain_warp2(flow_p + hit.y * 1.7, 0.65);
        float film_n = mu_fbm4(warp * 1.6 + float2(0.0, t * 0.12), 2.1, 0.52);
        float drain = lerp(580.0, 240.0, mu_saturate(n0.y * 0.5 + 0.5));
        float thickness = drain + film_n * 380.0 + sin(t * 0.7 + hit.y) * 45.0;

        /* Airy thin-film spectrum + soap rim boost from mu_lib/mu/shaders/optics.slang */
        float3 irid = mu_thin_film_soap(NoV, thickness, 1.38, 1.85);
        float3 irid_raw = mu_thin_film_airy(NoV, thickness * 1.12, 1.44);
        float fres = mu_fresnel_schlick_scalar(NoV, 0.06);

        /* Refractive chromatic distortion looking through the thin-walled opal/bubble */
        float3 refr_r = sb_env(refract(rd, N, 1.0 / 1.05), t);
        float3 refr_g = sb_env(refract(rd, N, 1.0 / 1.09), t);
        float3 refr_b = sb_env(refract(rd, N, 1.0 / 1.13), t);
        float3 refracted = float3(refr_r.r, refr_g.g, refr_b.b);

        /* Opal-core inner sparkle for center hero bubble */
        float opal = select(hit.y < 0.5, 0.36, 0.20);
        float3 refl = sb_env(reflect(rd, N), t);
        float3 inner = refracted * (0.85 + irid_raw * 0.45) + irid_raw * opal * (0.35 + mu_pow2(1.0 - NoV));

        col = lerp(inner, refl * (0.75 + irid * 1.35) + irid * 0.92, mu_saturate(fres * 1.35 + 0.14));

        /* Crisp dual-lobe specular glint */
        float3 l1 = mu_safe_normalize(float3(0.65, 0.72, 0.45));
        float3 h1 = mu_safe_normalize(l1 + V);
        col += float3(2.2, 2.0, 1.8) * mu_pow8(mu_pow8(mu_saturate(dot(N, h1))));
    }
    return float4(col, 1.0);
}
