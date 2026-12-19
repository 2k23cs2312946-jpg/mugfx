# Graphics & Rendering Mistakes Log

Concrete graphics bugs caught in `mugfx` / `mu_lib` so future agents avoid them and know how to validate fixes.

## Index

| ID | Topic | Key Failure Mode | Where Seen |
|---|---|---|---|
| [01](01_mrt_load_discard_stale_history.md) | MRT `LOAD_DISCARD` + partial sky outputs | Ghost trails / dust when moving camera | `desktop/toon_pipeline.c`, `desktop/shaders/nilo_toon_pass.slang` |
| [02](02_procedural_mesh_winding_and_seams.md) | Procedural mesh winding & RNG seams | Broken `CULL_BACK` shadows, missing `CULL_FRONT` hulls, cracked solids | `mu_lib/mu/mu_shapes.h`, `mu_lib/perf_test/test_shapes.c` |
| [03](03_stylized_post_noise_and_outline_double_ink.md) | Stylized post grain, edge ink, and blowout | Screen dust, sky edge spikes, double-inked silhouettes, washed-out cel shading | `desktop/shaders/nilo_toon_pass.slang`, `desktop/toon_pipeline.c`, `desktop/examples/nilo_toon_showcase.c` |

## Agent Validation Checklist (Before Calling Graphics Work Done)

1. **MRT attachment loads & shader outputs**: Every color attachment in a multi-target pass must either be cleared (`rt_msaa` / `LOAD_CLEAR`, never `rt_msaa_dc` / `LOAD_DISCARD`) OR written for every pixel by every pipeline in that pass (including sky/background passes).
2. **Don't trust single-camera headless shots for temporal/memory bugs**: Lavapipe or fresh allocations often zero memory on frame 1; test moving-camera sequences or inspect all `LOAD_DISCARD` attachments manually.
3. **Mesh topology & winding**: Run `mu_shape_validate()`, `mu_shape_stats_compute()` (`boundary_edges == 0`, `volume > 0`, `inconsistent_edges == 0`), and `check_winding()` (`dot((p1-p0)x(p2-p0), navg) >= 0`) on every new or edited procedural generator.
4. **Screen-space edge detectors on sky/hull pixels**: Guard depth/normal/ID edge passes against background pixels (`aux.w == 0`) and inverted-hull pixels (`id.w == 0` when `HYBRID`) to avoid sky spikes and jagged double outlines.
5. **Measure flat-region noise**: Check high-pass `std` on flat sky/ground patches when adding grain, dither, or halftone; gate post effects on geometry when they should not affect the sky.
