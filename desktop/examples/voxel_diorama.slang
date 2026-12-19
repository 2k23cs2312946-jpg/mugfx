/* examples/voxel_diorama.slang — Procedural 3D DDA voxel floating island diorama. */
#include "lab_common.slang"
#include "../../mu_lib/mu/shaders/noise.slang"

/* Voxel material IDs:
 * 0=air, 1=grass, 2=dirt, 3=stone, 4=water, 5=wood, 6=roof, 7=leaves_green,
 * 8=leaves_blossom, 9=window_glow, 10=stone_path */
int vx_sample(int3 p)
{
    /* Island bounds */
    if (abs(p.x) > 12 || abs(p.z) > 12 || p.y < -10 || p.y > 16) return 0;

    /* Undulating floating island base (cone underneath + terraced top) */
    float r = length(float2(p.x, p.z));
    float edge = 9.5 + 1.8 * sin(atan2(float(p.z), float(p.x)) * 3.0 + 0.5);
    float top_h = 1.0 + select(p.x < -2 && p.z < 1, 2.0, 0.0) + select(p.x < -5 && p.z < -2, 1.0, 0.0);
    float bot_h = -max(0.0, (edge - r) * 0.85) - 0.5 * sin(float(p.x) * 0.9) * cos(float(p.z) * 0.9);

    /* River & waterfall carving through right-front corner */
    bool in_river = (p.z >= 1 && p.z <= 3 && p.x >= -1 && p.x <= 10);
    bool in_fall  = (p.x >= 9 && p.x <= 10 && p.z >= 1 && p.z <= 3 && p.y <= 0 && p.y >= -8);
    if (in_fall) return 4;

    if (r < edge && float(p.y) <= top_h && float(p.y) >= bot_h)
    {
        if (in_river && p.y >= 0) return select(p.y == 0, 4, 0);
        if (p.y == int(top_h))
        {
            /* Cobble path to cottage door */
            if (p.x >= -1 && p.x <= 1 && p.z >= -1 && p.z <= 5) return 10;
            return 1;
        }
        if (p.y >= int(top_h) - 2) return 2;
        return 3;
    }

    /* Cozy timber cottage on the left-back terrace */
    if (p.x >= -5 && p.x <= 0 && p.z >= -5 && p.z <= -1 && p.y >= 2 && p.y <= 5)
    {
        if (p.y == 5 && (p.x == -5 || p.x == 0)) return 0;
        bool wall = (p.x == -5 || p.x == 0 || p.z == -5 || p.z == -1);
        if (wall && p.y == 3 && ((p.x == 0 && p.z == -3) || (p.x == -2 && p.z == -1))) return 9;
        if (wall) return 5;
        return 0;
    }
    /* Pitched terracotta roof */
    int roof_span = 5 - p.y;
    if (p.y >= 5 && p.y <= 7 && p.x >= -6 && p.x <= 1 && abs(p.z + 3) <= (7 - p.y + 1))
    {
        return 6;
    }
    /* Stone chimney */
    if (p.x == -4 && p.z == -4 && p.y >= 6 && p.y <= 9) return 3;

    /* Stylized voxel pine tree (back-right) */
    if (p.x == 5 && p.z == -4 && p.y >= 2 && p.y <= 5) return 5;
    if (p.y >= 4 && p.y <= 9)
    {
        int rad = (9 - p.y) / 2 + 1;
        if (p.y == 9) rad = 0;
        if (abs(p.x - 5) <= rad && abs(p.z + 4) <= rad && !(p.y == 4 && abs(p.x - 5) == rad && abs(p.z + 4) == rad))
            return 7;
    }

    /* Cherry blossom voxel tree (front-left) */
    if (p.x == -5 && p.z == 4 && p.y >= 2 && p.y <= 4) return 5;
    float d_bl = length(float3(p.x + 5, p.y - 5.5, p.z - 4));
    if (d_bl <= 2.35 && p.y >= 4) return 8;

    return 0;
}

float3 vx_albedo(int id, int3 p)
{
    float jitter = (mu_hash01(uint3(p + 32)) - 0.5) * 0.08;
    float3 c = float3(0.5);
    if (id == 1) c = float3(0.30, 0.62, 0.25);
    else if (id == 2) c = float3(0.45, 0.29, 0.17);
    else if (id == 3) c = float3(0.48, 0.50, 0.53);
    else if (id == 4) c = float3(0.18, 0.66, 0.85);
    else if (id == 5) c = float3(0.54, 0.36, 0.20);
    else if (id == 6) c = float3(0.76, 0.30, 0.24);
    else if (id == 7) c = float3(0.18, 0.48, 0.24);
    else if (id == 8) c = float3(0.95, 0.62, 0.72);
    else if (id == 9) c = float3(2.40, 1.55, 0.55);
    else if (id == 10) c = float3(0.68, 0.64, 0.56);
    return max(c + jitter, float3(0.01));
}

bool vx_trace(float3 ro, float3 rd, int max_steps, out int hit_id, out int3 hit_cell, out float3 hit_n, out float hit_t)
{
    int3 map_p = int3(floor(ro));
    float3 inv_rd = 1.0 / select(abs(rd) > 1e-5, rd, float3(1e-5));
    float3 delta_d = abs(inv_rd);
    int3 step_v = int3(select(rd >= 0.0, float3(1.0), float3(-1.0)));
    float3 side_d = (select(rd >= 0.0, float3(map_p + 1) - ro, ro - float3(map_p))) * delta_d;
    hit_id = 0; hit_cell = map_p; hit_n = float3(0.0, 1.0, 0.0); hit_t = 0.0;

    for (int i = 0; i < max_steps; ++i)
    {
        int id = vx_sample(map_p);
        if (id != 0)
        {
            hit_id = id;
            hit_cell = map_p;
            return true;
        }
        if (side_d.x < side_d.y && side_d.x < side_d.z)
        {
            hit_t = side_d.x; side_d.x += delta_d.x; map_p.x += step_v.x; hit_n = float3(-step_v.x, 0, 0);
        }
        else if (side_d.y < side_d.z)
        {
            hit_t = side_d.y; side_d.y += delta_d.y; map_p.y += step_v.y; hit_n = float3(0, -step_v.y, 0);
        }
        else
        {
            hit_t = side_d.z; side_d.z += delta_d.z; map_p.z += step_v.z; hit_n = float3(0, 0, -step_v.z);
        }
    }
    return false;
}

float vx_ao_sample(int3 hit_cell, float3 hit_n, float3 hit_pos)
{
    int3 base = hit_cell + int3(round(hit_n));
    int occ = 0;
    float3 f = frac(hit_pos);
    int3 ox = select(abs(hit_n.x) < 0.5, int3(select(f.x > 0.5, 1, -1), 0, 0), int3(0));
    int3 oy = select(abs(hit_n.y) < 0.5, int3(0, select(f.y > 0.5, 1, -1), 0), int3(0));
    int3 oz = select(abs(hit_n.z) < 0.5, int3(0, 0, select(f.z > 0.5, 1, -1)), int3(0));
    occ += select(vx_sample(base + ox) != 0, 1, 0);
    occ += select(vx_sample(base + oy) != 0, 1, 0);
    occ += select(vx_sample(base + oz) != 0, 1, 0);
    occ += select(vx_sample(base + ox + oy + oz) != 0, 1, 0);
    return 1.0 - float(occ) * 0.14;
}

[shader("fragment")]
float4 fs_voxel_diorama(LabVsOut inp, uniform LabPush pc) : SV_Target0
{
    float aspect = pc.res.x * pc.res.w;
    float3 ro = pc.cam.xyz;
    float3 rd = lab_camera_ray(inp.uv, ro, pc.target.xyz, aspect, 0.42);
    float3 L = mu_safe_normalize(float3(0.62, 0.72, 0.34));

    float sky_t = mu_saturate(rd.y * 0.5 + 0.5);
    float3 col = lerp(float3(0.76, 0.52, 0.36), float3(0.18, 0.44, 0.82), smoothstep(0.28, 0.90, sky_t));
    col += float3(1.2, 0.95, 0.65) * mu_pow8(mu_saturate(dot(rd, L))) * 0.45;

    /* Advance ray to island bounding box for fast DDA */
    float3 bmin = float3(-13.0, -11.0, -13.0), bmax = float3(13.0, 17.0, 13.0);
    float3 inv_rd = 1.0 / select(abs(rd) > 1e-5, rd, float3(1e-5));
    float3 t0v = (bmin - ro) * inv_rd;
    float3 t1v = (bmax - ro) * inv_rd;
    float tmin = max(max(min(t0v.x, t1v.x), min(t0v.y, t1v.y)), max(min(t0v.z, t1v.z), 0.0));
    float tmax = min(min(max(t0v.x, t1v.x), max(t0v.y, t1v.y)), max(t0v.z, t1v.z));

    if (tmax > tmin)
    {
        float3 start = ro + rd * (tmin + 0.001);
        int hid; int3 hcell; float3 hn; float ht;
        if (vx_trace(start, rd, 96, hid, hcell, hn, ht))
        {
            float3 hpos = start + rd * ht;
            float3 albedo = vx_albedo(hid, hcell);
            if (hid == 9)
            {
                col = albedo; /* Glowing cottage window */
            }
            else
            {
                int sh_id; int3 sh_cell; float3 sh_n; float sh_t;
                bool occluded = vx_trace(hpos + hn * 0.02, L, 36, sh_id, sh_cell, sh_n, sh_t);
                float sh = select(occluded, 0.32, 1.0);
                float ao = vx_ao_sample(hcell, hn, hpos);
                float NoL = mu_saturate(dot(hn, L));
                float hemi = hn.y * 0.5 + 0.5;
                float3 amb = lerp(float3(0.14, 0.18, 0.28), float3(0.36, 0.52, 0.75), hemi);
                col = albedo * (amb * 0.52 * ao + float3(1.18, 1.04, 0.84) * NoL * sh * 1.10);
                if (hid == 4)
                {
                    float shimmer = 0.5 + 0.5 * sin(hpos.y * 5.0 + pc.time.x * 4.0 + hpos.x * 3.0);
                    col += float3(0.18, 0.42, 0.52) * shimmer * 0.35;
                }
            }
        }
    }
    return float4(col, 1.0);
}
