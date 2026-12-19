/* shaders/text.slang — screen-space anti-aliased SDF text renderer. */

struct GlyphInst
{
    float4 rect;  /* xy = top-left px, zw = size px */
    float4 uv;    /* xy = uv0, zw = uv1 */
    float4 color; /* rgba (display-encoded) */
    float4 extra; /* x = px_size, yzw reserved */
};

struct TextPush
{
    GlyphInst *glyphs;
    float2     screen;
    uint       atlas_id;
    uint       sampler_id;
};

[[vk::push_constant]] TextPush push;
[[vk::binding(0, 0)]] Texture2D         g_textures[];
[[vk::binding(1, 0)]] SamplerState      g_samplers[];
[[vk::binding(2, 0)]] RWTexture2D<float4> g_storage[];
[[vk::binding(3, 0)]] ByteAddressBuffer g_data;

struct TextOut
{
    float4 pos   : SV_Position;
    float2 uv    : TEXCOORD0;
    nointerpolation uint id : INSTANCE0;
};

[shader("vertex")]
TextOut text_vs(uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
    static const float2 kCorners[6] = {
        float2(0.0, 0.0), float2(1.0, 0.0), float2(1.0, 1.0),
        float2(0.0, 0.0), float2(1.0, 1.0), float2(0.0, 1.0),
    };
    GlyphInst g = push.glyphs[iid];
    float2 c = kCorners[vid];
    float2 px = g.rect.xy + c * g.rect.zw;
    float2 uv_scr = px / max(push.screen, float2(1.0, 1.0));

    TextOut o;
    o.pos = float4(uv_scr.x * 2.0 - 1.0, 1.0 - uv_scr.y * 2.0, 0.5, 1.0);
    o.uv  = lerp(g.uv.xy, g.uv.zw, c);
    o.id  = iid;
    return o;
}

[shader("fragment")]
float4 text_fs(TextOut i) : SV_Target0
{
    GlyphInst g = push.glyphs[i.id];
    float d = g_textures[NonUniformResourceIndex(push.atlas_id)]
                  .Sample(g_samplers[NonUniformResourceIndex(push.sampler_id)], i.uv).r;

    /* Mild optical threshold shift keeps small UI text crisp without bloating headlines. */
    float px_sz = g.extra.x;
    float edge = lerp(0.475, 0.50, smoothstep(11.0, 26.0, px_sz));
    float w = clamp(fwidth(d) * 0.62, 0.012, 0.18);
    float cov = smoothstep(edge - w, edge + w, d);
    if (cov <= 0.004) discard;
    return float4(g.color.rgb, g.color.a * cov);
}
