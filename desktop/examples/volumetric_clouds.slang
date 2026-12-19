/* examples/volumetric_clouds.slang — 39. Volumetric cumulus clouds & god-rays. */
#include "lab_common.slang"
#include "../../mu_lib/mu/shaders/proc_clouds.slang"
#include "../../mu_lib/mu/shaders/noise.slang"

float vc_density(float3 p, float t)
{
    /* Cloud slab between y = 1.6 and y = 4.6 */
    float h = mu_saturate((p.y - 1.6) / 3.0);
    if (h <= 0.0 || h >= 1.0) return 0.0;
    float shape = smoothstep(0.0, 0.25, h) * smoothstep(1.0, 0.28, h);
    float2 q = p.xz * 0.22 + float2(t * 0.04, -t * 0.015);
    float n1 = mu_fbm4(q * 1.45, 2.05, 0.52);
    float n2 = mu_value_noise3(p * 0.72 + float3(t * 0.06, 0.0, -t * 0.03));
    /* Slightly carve an opening near the sun so crisp god-rays stream through */
    float d_base = n1 * 0.65 + n2 * 0.35;
    float d = d_base * shape - 0.18;
    return mu_saturate(d * 3.8);
}

float3 vc_sky(float3 rd, float3 sun_d)
{
    float h = mu_saturate(rd.y);
    float3 zenith  = float3(0.025, 0.085, 0.28);
    float3 mid     = float3(0.095, 0.22, 0.46);
    float3 horizon = float3(0.58, 0.26, 0.13);
    float3 sky = lerp(horizon, lerp(mid, zenith, smoothstep(0.18, 0.85, h)), smoothstep(0.0, 0.35, h));
    float sun_dot = mu_saturate(dot(rd, sun_d));
    sky += float3(1.5, 0.92, 0.45) * mu_pow8(mu_pow8(sun_dot));
    sky += float3(0.45, 0.24, 0.12) * mu_pow8(sun_dot) * 0.65;
    return sky;
}

[shader("fragment")]
float4 fs_volumetric_clouds(LabVsOut inp, uniform LabPush pc) : SV_Target0
{
    float t = pc.time.x;
    float aspect = pc.res.x * pc.res.w;
    float3 ro = float3(0.0, 0.25, 0.0);
    float3 rd = lab_camera_ray(inp.uv, ro, float3(0.0, 1.4, 10.0), aspect, 0.52);
    float3 sun_d = mu_safe_normalize(float3(0.28, 0.22, 0.93));

    float3 sky = vc_sky(rd, sun_d);
    float3 col = sky;

    /* High-altitude wispy cirrus streaks via proc_clouds.slang */
    if (rd.y > 0.04)
    {
        float2 cp = rd.xz / max(rd.y, 0.08) * 0.28;
        float cirrus = mu_cloud_cirrus(cp, t * 0.15, 1.4, 1.0, 0.25, 7u);
        col = lerp(col, float3(1.25, 0.92, 0.72), cirrus * smoothstep(0.04, 0.32, rd.y) * 0.38);
    }

    /* Raymarched volumetric cumulus layer with forward Mie silver lining */
    float trans = 1.0;
    float3 scatter = float3(0.0);
    if (rd.y > 0.01)
    {
        float t0 = (1.6 - ro.y) / rd.y;
        float t1 = (4.6 - ro.y) / rd.y;
        t0 = max(t0, 0.0);
        t1 = min(t1, 32.0);
        float steps = 36.0;
        float dt = (t1 - t0) / steps;
        float jitter = mu_ign(inp.pos.xy) * dt;
        float cos_theta = dot(rd, sun_d);
        float hg = 0.45 + 1.15 * mu_pow6(mu_saturate(cos_theta));
        float3 sun_col = float3(1.65, 1.05, 0.58);
        float3 amb_col = float3(0.08, 0.12, 0.24);

        for (int i = 0; i < 36; ++i)
        {
            if (trans < 0.02) break;
            float dist = t0 + dt * float(i) + jitter;
            float3 p = ro + rd * dist;
            float dens = vc_density(p, t);
            if (dens > 0.005)
            {
                /* 3-tap directional sun self-shadow march */
                float sh_d = 0.0;
                sh_d += vc_density(p + sun_d * 0.45, t);
                sh_d += vc_density(p + sun_d * 1.10, t);
                sh_d += vc_density(p + sun_d * 2.00, t);
                float light_t = exp2(-sh_d * 3.1);
                float height_lit = mu_saturate((p.y - 1.6) / 3.0);
                float3 lit = lerp(amb_col, sun_col * (0.25 + 0.75 * light_t) * hg, light_t * 0.85 + 0.15 * height_lit);
                float alpha = 1.0 - exp2(-dens * dt * 1.85);
                scatter += lit * alpha * trans;
                trans *= 1.0 - alpha;
            }
        }
        float horizon_fade = smoothstep(0.01, 0.11, rd.y);
        col = lerp(sky, scatter + sky * trans, horizon_fade);
    }
    else
    {
        /* Calm golden ocean reflection below horizon */
        float tp = (-0.5 - ro.y) / min(rd.y, -0.01);
        float2 wp = rd.xz * tp;
        float w = mu_fbm4(wp * 0.4 + float2(0.0, t * 0.4), 2.0, 0.5);
        float3 wn = mu_safe_normalize(float3((w - 0.5) * 0.18, 1.0, (w - 0.5) * 0.12));
        float3 R = reflect(rd, wn);
        float3 refl = vc_sky(R, sun_d);
        col = lerp(float3(0.03, 0.09, 0.17), refl, 0.55 + 0.45 * mu_pow4(1.0 - mu_saturate(dot(wn, -rd))));
    }

    /* Screen-space crepuscular god-ray shafts radiating from the sun */
    float2 sun_uv = float2(0.64, 0.62);
    float2 delta = (inp.uv - sun_uv) / 20.0;
    float2 sample_uv = inp.uv;
    float shafts = 0.0;
    float w_ray = 1.0;
    [ForceUnroll]
    for (int i = 0; i < 20; ++i)
    {
        sample_uv -= delta;
        float3 srd = lab_camera_ray(mu_saturate(sample_uv), ro, float3(0.0, 1.4, 10.0), aspect, 0.52);
        float occ = 1.0;
        if (srd.y > 0.02)
            occ = 1.0 - mu_saturate(vc_density(ro + srd * 12.0, t) * 1.4);
        shafts += occ * w_ray * smoothstep(0.55, 0.0, length(sample_uv - sun_uv));
        w_ray *= 0.91;
    }
    col += float3(0.85, 0.52, 0.24) * (shafts / 20.0) * 0.24;
    return float4(col, 1.0);
}
