# 01 — MRT `LOAD_DISCARD` + Partial Sky Writes Leave Stale Ghost Trails

## Symptom
- Moving the camera leaves dust-like speckling or faint dark object traces in the background sky.
- Only triggers in modes that read auxiliary MRT targets (e.g., `TOON_OUTLINE_HYBRID` / `TOON_OUTLINE_SCREEN_EDGE` reading `aux` and `id`), while `TOON_OUTLINE_INVERTED_HULL` looks completely clean.
- Stationary headless `--shot` runs or software rasterizers may hide the bug completely.

## Root Cause
1. In `desktop/toon_pipeline.c`, the main scene pass attached `ms_col`, `ms_aux`, and `ms_id` using `rt_msaa_dc(...)` (`LOAD_DISCARD` / `VK_ATTACHMENT_LOAD_OP_DONT_CARE`).
2. In `desktop/shaders/nilo_toon_pass.slang`, `fs_toon_sky` only declared `float4 : SV_Target0` (`color`), leaving `SV_Target1` (`aux`: normal + `view_z`) and `SV_Target2` (`id`) unwritten on sky pixels.
3. On hardware GPUs, `LOAD_DISCARD` retains prior-frame / aliased attachment memory. Because the sky shader never overwrote `aux` or `id`, previous-frame object normals, depths, and IDs remained in sky regions and were inked by Roberts-cross edge detection in `fs_toon_composite`.

## Bad vs Good

**Bad**:
```c
.colors = { rt_msaa_dc(fg_msc, fg_col),
            rt_msaa_dc(fg_msa, fg_aux),
            rt_msaa_dc(fg_msi, fg_id) }
```
```hlsl
float4 fs_toon_sky(SkyVaryings i) : SV_Target0 { return float4(col, 1.0); }
```

**Good**:
```c
.colors = { rt_msaa(fg_msc, fg_col, 0.0f, 0.0f, 0.0f, 1.0f),
            rt_msaa(fg_msa, fg_aux, 0.0f, 0.0f, 0.0f, 0.0f),
            rt_msaa(fg_msi, fg_id,  0.0f, 0.0f, 0.0f, 0.0f) }
```
```hlsl
ToonTargets fs_toon_sky(SkyVaryings i)
{
    ToonTargets o;
    o.color = float4(col, 1.0);
    o.aux   = float4(0.0, 0.0, 0.0, 0.0);
    o.id    = float4(0.0, 0.0, 0.0, 0.0);
    return o;
}
```

## How to Validate
- Audit every `rt_msaa_dc` / `LOAD_DISCARD` pass: either **every** pixel of **every** attachment is guaranteed to be written by a fullscreen pass (like bloom mip downsamples), OR use `rt_msaa` / `LOAD_CLEAR`.
- Ensure sky/background shaders inside an MRT pass output explicit neutral values for every `SV_Target` slot in the pass.
