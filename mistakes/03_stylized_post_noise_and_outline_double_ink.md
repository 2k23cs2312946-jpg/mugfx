# 03 — Stylized Post Noise, Double-Inked Outlines, and Specular Blowout

## Pitfalls Caught

### 1. Screen Dust from Grain / Dither / Unguarded Halftone
- **Double grain**: `mu_paper_grain` adds `(mu_ign - 0.5) * amt + (mu_bayer4 - 0.5) * amt`. Combined with `mu_dither_ign`, it creates a visible 4x4 grid + pixel dust on clean cel gradients and sky domes.
- **Luma-only post halftone leaking into sky**: In `comic` mode, dark blue sky (`sky_top = (0.03, 0.10, 0.34)`, linear luma ~`0.10`) fell below `smoothstep(0.42, 0.10, lum)`, putting halftone dots onto the sky. Fix: mask post halftone with `step(0.05, aux.w)` so only geometry receives it.
- **Aliased hatching**: `mu_hatch4` uses un-antialiased `step()`, causing stair-stepped bands in shadows; use `smoothstep`-antialiased hatch lines.

### 2. Double-Inked / Jagged Hybrid Outlines
- Taking `max(ic.w, i00.w, i11.w, i01.w, i10.w)` lets inverted-hull pixels (`id.w == 0`) inherit `w > 0` from adjacent lit pixels, drawing aliased 1x Roberts-cross ink right on top of smooth 4x MSAA hulls.
- Sampling `aux.w == 0` on sky pixels inside `mu_edge_roberts_depth` (`rcp(max(d, 1e-4))`) spikes depth gradients along every sky silhouette.
- **Inherited `outline_screen_weight`**: `m_eye_*` and `m_floor` inherited `outline_screen_weight = 0.85` from presets even with `draw_outline = false`, producing grey edge rings around eyes.
- **Fix**: When inverted hulls are active (`hull_on`), gate Roberts-cross depth/ID edges with `min_w * step(0.05, min_d)` so screen edges only draw interior creases/seams, and explicitly zero `outline_screen_weight` on unoutlined overlays/floors.

### 3. Hair / Metal Blowout & Shadow Washout
- Broad `pow4` secondary bands in `mu_nilo_hair_angel_ring` and `met_spec` (`mu_lib/mu/shaders/nilo_toon.slang`) turned dark navy hair and gold armor nearly solid white/cream.
- Strong wide-range additional point lights (`range 6..7`, `intensity 0.65..0.95`) filled in cel shadow bands and bleached the ground.
- `st_shadow.cull = CULL_FRONT` caused light leaks on open/thin meshes; `CULL_BACK` (plus `CULL_NONE` for `two_sided` casters and `cast_shadow = false` on the ground) gives watertight shadows.

## How to Validate
- Compute a 3x3 high-pass `std` on flat sky and floor regions of `--shot` PNGs to catch invisible-at-a-glance dither/halftone/grain pollution.
- Inspect zoomed crops of eyes, hair highlights, silhouettes, and shadow boundaries across all style presets (`nilo`, `pastel`, `comic`, `golden`, `cyber`, `hull`).
