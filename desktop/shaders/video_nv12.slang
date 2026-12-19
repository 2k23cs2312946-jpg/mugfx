/* shaders/video_nv12.slang — RGBA/BGRA -> NV12 (BT.709 limited-range) via BDA.
 * Each thread converts a 4x2 pixel tile into two 32-bit Y words and one 32-bit UV word. */
[[vk::binding(0, 0)]] Texture2D g_textures[];

struct VideoNv12Push
{
    uint64_t y_bda;
    uint64_t uv_bda;
    uint     src_id;
    uint     src_w;
    uint     src_h;
    uint     padded_w;
    uint     padded_h;
    uint     swap_rb;
};
[[vk::push_constant]] VideoNv12Push push;

float3 load_rgb(uint x, uint y)
{
    int2 clamped = int2(int(min(x, push.src_w - 1u)), int(min(y, push.src_h - 1u)));
    float4 c = g_textures[NonUniformResourceIndex(push.src_id)].Load(int3(clamped, 0));
    return push.swap_rb != 0u ? c.bgr : c.rgb;
}

uint quant_y(float3 rgb)
{
    float y = (0.2126 * rgb.r + 0.7152 * rgb.g + 0.0722 * rgb.b) * 219.0 + 16.0;
    return uint(clamp(y + 0.5, 0.0, 255.0));
}

uint quant_uv_pair(float3 rgb)
{
    float cb = (-0.114572 * rgb.r - 0.385428 * rgb.g + 0.5 * rgb.b) * 224.0 + 128.0;
    float cr = ( 0.5 * rgb.r - 0.454153 * rgb.g - 0.045847 * rgb.b) * 224.0 + 128.0;
    uint  u  = uint(clamp(cb + 0.5, 0.0, 255.0));
    uint  v  = uint(clamp(cr + 0.5, 0.0, 255.0));
    return u | (v << 8u);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void cs_rgba_to_nv12(uint3 id : SV_DispatchThreadID)
{
    uint px = id.x * 4u;
    uint py = id.y * 2u;
    if (px >= push.padded_w || py >= push.padded_h)
        return;

    float3 c00 = load_rgb(px + 0u, py + 0u);
    float3 c10 = load_rgb(px + 1u, py + 0u);
    float3 c20 = load_rgb(px + 2u, py + 0u);
    float3 c30 = load_rgb(px + 3u, py + 0u);

    float3 c01 = load_rgb(px + 0u, py + 1u);
    float3 c11 = load_rgb(px + 1u, py + 1u);
    float3 c21 = load_rgb(px + 2u, py + 1u);
    float3 c31 = load_rgb(px + 3u, py + 1u);

    uint y_row0 = quant_y(c00) | (quant_y(c10) << 8u) | (quant_y(c20) << 16u) | (quant_y(c30) << 24u);
    uint y_row1 = quant_y(c01) | (quant_y(c11) << 8u) | (quant_y(c21) << 16u) | (quant_y(c31) << 24u);

    uint uv0 = quant_uv_pair((c00 + c10 + c01 + c11) * 0.25);
    uint uv1 = quant_uv_pair((c20 + c30 + c21 + c31) * 0.25);

    uint *y_words  = (uint *)push.y_bda;
    uint *uv_words = (uint *)push.uv_bda;

    y_words[( py       * push.padded_w + px) >> 2u] = y_row0;
    y_words[((py + 1u) * push.padded_w + px) >> 2u] = y_row1;
    uv_words[((py >> 1u) * push.padded_w + px) >> 2u] = uv0 | (uv1 << 16u);
}
