/* examples/lab_post.slang — shared fullscreen triangle & Karis bloom post passes. */
#include "lab_common.slang"

[shader("vertex")]
LabVsOut vs_lab_screen(uint vid : SV_VertexID)
{
    LabVsOut o;
    o.pos = mu_fullscreen_triangle_pos(vid);
    o.uv  = mu_fullscreen_triangle_uv(vid);
    return o;
}

[shader("fragment")]
float4 fs_lab_bloom_pre(LabVsOut i, uniform LabPush pc) : SV_Target0
{
    Texture2D<float4> img = g_textures[pc.tex0];
    SamplerState s = g_samplers[pc.samp_lin];
    float2 px = pc.res.zw;
    float3 c = img.SampleLevel(s, i.uv, 0).rgb * 0.4
             + img.SampleLevel(s, i.uv + float2( px.x,  px.y), 0).rgb * 0.15
             + img.SampleLevel(s, i.uv + float2(-px.x,  px.y), 0).rgb * 0.15
             + img.SampleLevel(s, i.uv + float2( px.x, -px.y), 0).rgb * 0.15
             + img.SampleLevel(s, i.uv + float2(-px.x, -px.y), 0).rgb * 0.15;
    float thr = max(pc.extra.y, 0.05);
    c = mu_bloom_threshold(c, thr, thr * 0.5) * mu_karis_weight(c);
    return float4(max(c, float3(0.0)), 1.0);
}

[shader("fragment")]
float4 fs_lab_bloom_dn(LabVsOut i, uniform LabPush pc) : SV_Target0
{
    Texture2D<float4> img = g_textures[pc.tex0];
    SamplerState s = g_samplers[pc.samp_lin];
    float2 e = pc.res.zw;
    float3 a = img.SampleLevel(s, i.uv + float2(-2.0, -2.0) * e, 0).rgb;
    float3 b = img.SampleLevel(s, i.uv + float2( 0.0, -2.0) * e, 0).rgb;
    float3 c = img.SampleLevel(s, i.uv + float2( 2.0, -2.0) * e, 0).rgb;
    float3 d = img.SampleLevel(s, i.uv + float2(-2.0,  0.0) * e, 0).rgb;
    float3 m = img.SampleLevel(s, i.uv, 0).rgb;
    float3 f = img.SampleLevel(s, i.uv + float2( 2.0,  0.0) * e, 0).rgb;
    float3 g = img.SampleLevel(s, i.uv + float2(-2.0,  2.0) * e, 0).rgb;
    float3 h = img.SampleLevel(s, i.uv + float2( 0.0,  2.0) * e, 0).rgb;
    float3 k = img.SampleLevel(s, i.uv + float2( 2.0,  2.0) * e, 0).rgb;
    float3 j = img.SampleLevel(s, i.uv + float2(-1.0, -1.0) * e, 0).rgb;
    float3 l = img.SampleLevel(s, i.uv + float2( 1.0, -1.0) * e, 0).rgb;
    float3 n = img.SampleLevel(s, i.uv + float2(-1.0,  1.0) * e, 0).rgb;
    float3 o = img.SampleLevel(s, i.uv + float2( 1.0,  1.0) * e, 0).rgb;
    return float4(mu_bloom_downsample13(a, b, c, d, m, f, g, h, k, j, l, n, o), 1.0);
}

[shader("fragment")]
float4 fs_lab_bloom_up(LabVsOut i, uniform LabPush pc) : SV_Target0
{
    Texture2D<float4> img = g_textures[pc.tex0];
    SamplerState s = g_samplers[pc.samp_lin];
    float2 e = pc.res.zw * 1.25;
    float3 s0 = img.SampleLevel(s, i.uv + float2(-e.x, -e.y), 0).rgb;
    float3 s1 = img.SampleLevel(s, i.uv + float2( 0.0, -e.y), 0).rgb;
    float3 s2 = img.SampleLevel(s, i.uv + float2( e.x, -e.y), 0).rgb;
    float3 s3 = img.SampleLevel(s, i.uv + float2(-e.x,  0.0), 0).rgb;
    float3 s4 = img.SampleLevel(s, i.uv, 0).rgb;
    float3 s5 = img.SampleLevel(s, i.uv + float2( e.x,  0.0), 0).rgb;
    float3 s6 = img.SampleLevel(s, i.uv + float2(-e.x,  e.y), 0).rgb;
    float3 s7 = img.SampleLevel(s, i.uv + float2( 0.0,  e.y), 0).rgb;
    float3 s8 = img.SampleLevel(s, i.uv + float2( e.x,  e.y), 0).rgb;
    return float4(mu_bloom_upsample9(s0, s1, s2, s3, s4, s5, s6, s7, s8), 1.0);
}

[shader("fragment")]
float4 fs_lab_composite(LabVsOut i, uniform LabPush pc) : SV_Target0
{
    Texture2D<float4> col_tex = g_textures[pc.tex0];
    Texture2D<float4> blm_tex = g_textures[pc.tex1];
    SamplerState s = g_samplers[pc.samp_lin];
    float3 hdr = col_tex.SampleLevel(s, i.uv, 0).rgb;
    float3 blm = blm_tex.SampleLevel(s, i.uv, 0).rgb;
    float bloom_amt = pc.extra.x;
    float exposure  = max(pc.extra.z, 0.1);
    float vig_amt   = pc.extra.w;
    float3 c = hdr + blm * bloom_amt;
    c = mu_vignette(c, i.uv, 0.78, 0.45 * max(vig_amt, 0.01));
    float3 out_c = lab_encode_display(c, exposure);
    out_c = mu_dither_ign(out_c, i.pos.xy, 0.65 / 255.0);
    return float4(out_c, 1.0);
}
