/* examples/audio_visualizer.slang — 38. Audio-reactive FFT & terrain visualizer. */
#include "lab_common.slang"
#include "../../mu_lib/mu/shaders/color_palette.slang"
#include "../../mu_lib/mu/shaders/optics.slang"

/* Smooth synthetic FFT band energy (0..1) driven by live bass/mid/high/beat. */
float av_fft_band(float x01, float t, float4 bands)
{
    float bass = bands.x, mid = bands.y, high = bands.z, beat = bands.w;
    float low_env  = exp2(-x01 * 5.2) * (0.45 + 0.85 * bass + 0.35 * beat);
    float mid_env  = exp2(-mu_pow2((x01 - 0.38) * 4.2)) * (0.35 + 0.90 * mid);
    float high_env = exp2(-mu_pow2((x01 - 0.78) * 4.5)) * (0.28 + 0.80 * high);
    float ripple   = 0.55 + 0.45 * sin(x01 * 48.0 - t * 6.5) * cos(x01 * 19.0 + t * 3.1);
    return mu_saturate((low_env + mid_env + high_env) * (0.62 + 0.58 * ripple));
}

[shader("fragment")]
float4 fs_audio_visualizer(LabVsOut inp, uniform LabPush pc) : SV_Target0
{
    float2 uv = inp.uv;
    float t = pc.time.x;
    float4 bands = pc.params;
    float bass = bands.x, mid = bands.y, beat = bands.w;
    float horizon = 0.46;

    /* Deep dusk sky gradient + reactive pulsing sun disc */
    float sky_t = mu_saturate((horizon - uv.y) / horizon);
    float3 col = lerp(float3(0.18, 0.04, 0.24), float3(0.015, 0.02, 0.07), smoothstep(0.0, 0.95, sky_t));

    float aspect = pc.res.x * pc.res.w;
    float2 sun_uv = float2((uv.x - 0.5) * aspect, uv.y - (horizon - 0.14));
    float sun_r = 0.15 + 0.018 * bass;
    float sun_d = length(sun_uv);
    float sun_mask = smoothstep(sun_r + 0.006, sun_r - 0.004, sun_d);
    float stripes = smoothstep(0.18, 0.45, sin((uv.y + 0.05) * 145.0 - t * 2.2) + (horizon - uv.y) * 5.0);
    float3 sun_col = lerp(float3(2.4, 0.35, 0.85), float3(2.6, 1.95, 0.45), mu_saturate((horizon - uv.y) * 3.8));
    col = lerp(col, sun_col, sun_mask * stripes);
    col += float3(1.2, 0.25, 0.72) * exp2(-sun_d * 6.5) * (0.35 + 0.35 * beat);

    /* Radial spectrum ring around the sun */
    float ang = atan2(sun_uv.y, sun_uv.x);
    float a01 = abs(ang) / MU_PI;
    float ring_amp = av_fft_band(a01, t, bands) * 0.11;
    float ring = smoothstep(0.012, 0.002, abs(sun_d - (sun_r + 0.045 + ring_amp)));
    col += mu_ramp_spectral(a01 + t * 0.08) * ring * 1.9;

    /* 3D-projected displaced spectrum terrain grid below horizon */
    if (uv.y > horizon)
    {
        float dy = max(uv.y - horizon, 0.003);
        float z = 0.28 / dy;
        float x = (uv.x - 0.5) * aspect * z;
        float gz = z + t * 3.8;
        float gx = abs(frac(x * 0.65) - 0.5);
        float gz_line = abs(frac(gz * 0.55) - 0.5);
        float ridge = av_fft_band(mu_saturate(abs(x) * 0.22), t + z * 0.08, bands);
        float grid = max(smoothstep(0.045, 0.008, gx), smoothstep(0.055, 0.010, gz_line));
        float fade = exp2(-z * 0.14);
        float3 gcol = lerp(float3(0.02, 0.01, 0.05),
                           mu_ramp_thermal(ridge * 0.85 + 0.15) * (0.65 + 1.15 * ridge),
                           grid * fade);
        col = lerp(gcol, float3(0.28, 0.06, 0.36), exp2(-dy * 18.0) * 0.75);
    }

    /* Foreground symmetric FFT equalizer monolith bars */
    float n_bars = 48.0;
    float bar_x = uv.x * n_bars;
    float bar_id = floor(bar_x);
    float bar_f = frac(bar_x);
    float bar_u = abs((bar_id + 0.5) / n_bars - 0.5) * 2.0;
    float bar_h = av_fft_band(bar_u, t, bands) * 0.29;
    float gap = step(0.14, bar_f) * step(bar_f, 0.86);
    float seg = smoothstep(0.12, 0.28, frac((horizon - uv.y) * 58.0));
    float in_bar = step(uv.y, horizon) * step(horizon - bar_h, uv.y) * gap * seg;
    float height_t = mu_saturate((horizon - uv.y) / max(bar_h, 0.01));
    float3 bar_col = mu_cosine_palette(bar_u * 0.65 + height_t * 0.45 + t * 0.06,
                                       float3(0.55, 0.50, 0.58),
                                       float3(0.45, 0.45, 0.42),
                                       float3(1.0, 1.0, 1.0),
                                       float3(0.00, 0.28, 0.62));
    col = lerp(col, bar_col * (1.25 + 1.35 * height_t), in_bar);

    /* Crisp stereo oscilloscope waveform ribbon */
    float wx = uv.x * 16.0;
    float wave = (sin(wx * 2.1 + t * 8.0) * (0.026 + 0.032 * bass)
                + sin(wx * 5.7 - t * 12.5) * (0.015 + 0.025 * mid)
                + cos(wx * 11.3 + t * 17.0) * 0.008) * (1.0 - mu_pow2(uv.x * 2.0 - 1.0));
    float wy = abs(uv.y - (0.78 + wave));
    col += float3(0.45, 1.85, 2.35) * exp2(-wy * 240.0);

    /* Subtle CRT scanline texture from optics.slang */
    col *= mu_crt_scanline(uv, pc.res.y * 0.5, 0.16, 1.4);
    return float4(col, 1.0);
}
