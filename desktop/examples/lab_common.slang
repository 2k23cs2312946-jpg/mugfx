/* examples/lab_common.slang — shared ABI and bindless declarations for lab demos. */
#ifndef LAB_COMMON_SLANG
#define LAB_COMMON_SLANG

#include "../../mu_lib/mu/shaders/common.slang"
#include "../../mu_lib/mu/shaders/dispatch.slang"
#include "../../mu_lib/mu/shaders/post.slang"

[[vk::binding(0, 0)]] Texture2D<float4>   g_textures[];
[[vk::binding(1, 0)]] SamplerState        g_samplers[];
[[vk::binding(2, 0)]] RWTexture2D<float4> g_storage[];
[[vk::binding(3, 0)]] ByteAddressBuffer   g_data;

struct LabPush
{
    float4 res;      /* x width, y height, z inv_w, w inv_h */
    float4 time;     /* x time_s, y dt, z frame_idx, w mode */
    float4 cam;      /* xyz eye, w orbit_rad */
    float4 target;   /* xyz target, w dist */
    float4 params;   /* demo-specific params / audio bands */
    float4 extra;    /* extra demo params */
    uint   tex0;
    uint   tex1;
    uint   samp_lin;
    uint   samp_near;
    uint   st_src;
    uint   st_dst;
    uint   st_w;
    uint   st_h;
    uint   flags;
    uint   pad0;
    uint   pad1;
    uint   pad2;
};

struct LabVsOut
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

/* Construct a right-handed camera ray matching mugfx's negative-Y viewport. */
float3 lab_camera_ray(float2 uv, float3 eye, float3 target, float aspect, float tan_half_fov)
{
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    float3 fwd = mu_safe_normalize(target - eye);
    float3 right = mu_safe_normalize(cross(fwd, float3(0.0, 1.0, 0.0)));
    float3 up = cross(right, fwd);
    return mu_safe_normalize(fwd + right * (ndc.x * aspect * tan_half_fov) + up * (ndc.y * tan_half_fov));
}

/* Display-encoded sRGB output for 8-bit UNORM swapchain. */
float3 lab_encode_display(float3 hdr, float exposure)
{
    float3 mapped = mu_tonemap_aces_fitted(max(hdr * exposure, float3(0.0)));
    return mu_linear_to_srgb_fast(mu_saturate(mapped));
}

#endif /* LAB_COMMON_SLANG */
