/* shaders/nuklear.slang — pulled-geometry 2D overlay shader for Nuklear UI. */
[[vk::binding(0, 0)]] Texture2D    g_textures[];
[[vk::binding(1, 0)]] SamplerState g_samplers[];

struct NkPush
{
    uint64_t vertices;
    uint64_t indices;
    uint     index_base;
    uint     tex_id;
    uint     sampler_id;
    float    inv_w;
    float    inv_h;
};
[[vk::push_constant]] NkPush push;

struct VsOut
{
    float4 clip : SV_Position;
    float2 uv   : TEXCOORD0;
    float4 col  : COLOR0;
};

[shader("vertex")]
VsOut vs_main(uint vid : SV_VertexID)
{
    uint *idx_words = (uint *)push.indices;
    uint  g_idx     = push.index_base + vid;
    uint  packed    = idx_words[g_idx >> 1u];
    uint  v_idx     = (packed >> ((g_idx & 1u) * 16u)) & 0xffffu;

    uint *verts = (uint *)push.vertices;
    uint  base  = v_idx * 5u;
    float2 pos  = float2(asfloat(verts[base + 0u]), asfloat(verts[base + 1u]));
    float2 uv   = float2(asfloat(verts[base + 2u]), asfloat(verts[base + 3u]));
    uint   rgba = verts[base + 4u];

    VsOut o;
    /* Negative-height viewport in vk.c: clip +Y is up, screen (0,0) is top-left. */
    o.clip = float4(pos.x * push.inv_w * 2.0 - 1.0, 1.0 - pos.y * push.inv_h * 2.0, 0.0, 1.0);
    o.uv   = uv;
    o.col  = float4(
        float((rgba >> 0u)  & 0xffu) / 255.0,
        float((rgba >> 8u)  & 0xffu) / 255.0,
        float((rgba >> 16u) & 0xffu) / 255.0,
        float((rgba >> 24u) & 0xffu) / 255.0
    );
    return o;
}

[shader("fragment")]
float4 fs_main(VsOut i) : SV_Target
{
    float4 tex = g_textures[NonUniformResourceIndex(push.tex_id)].Sample(g_samplers[push.sampler_id], i.uv);
    return tex * i.col;
}
