# 02 — Procedural Mesh Inverted Winding and Independent Per-Facet RNG Seams

## Symptoms
- **Inverted winding (`mu_shape_arch`)**: Curved surfaces drop out under `CULL_BACK` shadow maps, lose `CULL_FRONT` inverted-hull outlines, or force callers into `two_sided = true` workarounds.
- **Independent per-facet RNG (`mu_shape_crystal`)**: A supposedly closed solid has `boundary_edges > 0` (`36` open edges for a 6-sided crystal) and invalid Euler characteristic / genus (`euler -4`, `genus -1`).

## Root Causes
1. `mu_shape_arch` (`mu_lib/mu/mu_shapes.h`) emitted outward normals (`n_f`, `n_b`, `n_o*`, `n_i*`) on its 4 curved quad strips, but passed vertex indices to `mu_shape_add_quad()` in clockwise order (`128/152` triangles opposed their own vertex normals and produced negative signed volume), while its vertical legs reused CCW `mu_shape_cube`.
2. `mu_shape_crystal` sampled `r0` and `r1` independently inside the `for (i = 0; i < s; ++i)` facet loop, so adjacent facets had mismatched radii along shared edges.
3. Neither generator was wired into `mu_lib/perf_test/test_shapes.c`.

## Bad vs Good

**Per-facet RNG seam (bad -> good)**:
```c
// Bad: r0/r1 sampled separately every side -> cracked edges
float r0 = radius * (0.85f + 0.3f * mu_shape__randf(&rng));
float r1 = radius * (0.85f + 0.3f * mu_shape__randf(&rng));

// Good: carry r_prev forward and wrap last side to r_first
float r_first = radius * (0.85f + 0.3f * mu_shape__randf(&rng));
float r_prev = r_first;
for (i = 0; i < s; ++i) {
    float r0 = r_prev;
    float r1 = (i + 1 < s) ? (radius * (0.85f + 0.3f * mu_shape__randf(&rng))) : r_first;
    r_prev = r1;
    ...
}
```

## How to Validate
- Never rely on "looks okay with `two_sided` or `compute_normals_flat`". Note that `mu_shape_compute_normals_flat` recomputes normals *from* triangle winding, masking inside-out faces unless you also check `volume > 0`.
- Run `mu_lib/perf_test/test_shapes.c` (`check_winding()`, `expect_solid()`, `mu_shape_stats_compute()`):
  - `check_winding`: `dot((p1 - p0) x (p2 - p0), n0 + n1 + n2) >= 0` catches CW quads even on open or multi-part meshes.
  - `expect_solid`: asserts `boundary_edges == 0`, `nonmanifold_edges == 0`, `inconsistent_edges == 0`, `watertight == 1`, `volume > 0`, and expected `euler`/`genus`.
