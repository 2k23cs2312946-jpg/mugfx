---
name: mugfx-desktop
description: >
  Build or extend desktop Vulkan 1.3 work in the mugfx repo: desktop/vk.h + vk.c
  (Vulkan 1.3 dynamic rendering, sync2, timeline semaphores, BDA, bindless
  descriptor indexing, pulled geometry, arenas), desktop/fg.h + fg.c
  (bindless-first frame graph with transient heap aliasing and plan cache),
  desktop/platform.h + platform.c (X11/Wayland GLFW + MuInputState), Slang
  shaders, and mu_audio on desktop. Note: mui uses vk_mobile +
  mui_platform_glfw (not desktop/vk.h). Triggers: desktop/vk.h, desktop/fg.h,
  platform.h, FG_PASS, GPU_GFX, GPU_COMP, ARENA_DEVICE, ARENA_TRANSIENT,
  ARENA_STAGING, shader_load, mu_audio on desktop.
---

# Skill: mugfx desktop (Vulkan 1.3 vk.h + fg.h + platform.h + mu_audio, all C)

## Loading protocol (token discipline)

- Read `mugfx/AGENTS.md` router first, then `mu_lib/AGENTS.md` §0–§1 only.
  Never read `mu_lib/AGENTS.md` or `mu_lib/docs/DOD_REFERENCE.md` whole; grep
  headings, read line ranges.
- Desktop reference map:
  - `desktop/README.md`: conventions, sync, pipeline cache, frame-sized images, tested scope.
  - `desktop/vk.h`: handles, arenas, shaders/pipes, Sync2 HAL (`GPU_GFX`/`GPU_COMP`), commands, profiling.
  - `desktop/fg.h`: `Fg`, `FG_PASS`, `FgSchedMode`, attachment/resource helpers.
  - `desktop/platform.h`: `Platform`, `MuInputState`, `platform_size`, surface, headless mode.
  - `desktop/examples/showcase_app.h`: full multi-pass `fg.h` + `platform.h` + `--shot` readback pattern.
  - `desktop/tests/smoke.c` + `desktop/tests/fg_test.c`: every HAL and frame-graph entry point.
- Audio: `mu_lib/docs/audio.md`; load `dod-performance` for DSP/hot loops.
- UI (`mui`): `mui` builds on `vk_mobile` + `mui_platform_glfw`, **not** `desktop/vk.h` (see `mui/README.md` / `mugfx-mobile`).

## First task: clone a working app, don't scaffold from scratch

1. **Full 3D / post-processing app:** copy `desktop/examples/ligne_claire.c` +
   `desktop/examples/showcase_app.h` (or `desktop/main.c` for the toon demo).
2. **Minimal compute / HAL / frame-graph harness:** copy `desktop/tests/fg_test.c`
   (shows both manual `GPU_COMP`/`GPU_GFX` + `GpuEvent` and `FG_PASS`).
3. **Verify:** `make -C mugfx check` (runs `smoke` twice to test pipeline cache),
   `make -C mugfx shot` (headless PNG), `make -C mugfx run` (window; add `WAYLAND=1` for Wayland).

### File map — where things live

| Need | File |
|---|---|
| GPU device, swapchain, bindless, arenas, Sync2 HAL, commands | `desktop/vk.h`, `desktop/vk.c` |
| Frame graph (`Fg`, `FG_PASS`, barriers, wave batching, heap aliasing) | `desktop/fg.h`, `desktop/fg.c` |
| Window, `MuInputState`, pixel size, `VkSurfaceKHR`, headless | `desktop/platform.h`, `desktop/platform.c` |
| Build targets (`toon`, `smoke`, `fg_test`, `examples`, `WAYLAND=1`) | `desktop/Makefile` |
| Shader ABI (`g_textures[]`, `g_samplers[]`, `g_data`, `screen_triangle`) | `desktop/shaders/shared.slang` |
| Audio (`mu_audio_context`, voices, buses, capture) | `mu_lib/mu/mu_audio.h`, `mu_lib/docs/audio.md` |
| Containers/allocators (`mu_lib/AGENTS.md` §3 matrix) | `mu_lib/mu.h` |

## Copy-paste loops (exact signatures)

### 1. Windowed or headless `fg.h` + `platform.h` loop

```c
#include "platform.h"
#include "fg.h"

Gpu *g = gpu_create(&(GpuDesc){
    .name = "myapp", .width = 1280, .height = 720,
    .enable_validation = true, .vsync = true,
});
Platform *win = platform_create(&(PlatformDesc){
    .title = "myapp", .width = 1280, .height = 720, .headless = false,
});
MuInputState *input = platform_input(win);
gpu_set_surface(g, platform_create_surface(win, gpu_raw_instance(g)));

Fg *fg = fg_create(g);
/* load shaders, pipes, samplers, frame-sized images (.width = 0, .height = 0) */

while (platform_poll(win)) {
    if (mu_input_key_pressed(input, MU_KEY_ESCAPE)) break;
    uint32_t ww = 0, wh = 0;
    platform_size(win, &ww, &wh);
    gpu_resize(g, ww, wh); /* required on Wayland; no-op on X11 */

    if (!frame_begin(g)) { mu_sleep_ms(16); continue; } /* resets ARENA_TRANSIENT */

    fg_begin(fg);
    FgImage fg_out = fg_swapchain(fg, frame_image(g));
    FG_PASS(fg, p, .name = "main", .pipe = pipe,
            .colors = { rt_clear(fg_out, 0.08f, 0.09f, 0.12f, 1.0f) },
            .has_side_effects = true) {
        draw_push(p, pc, 3, 1);
    }
    if (!fg_execute(fg, NULL)) break; /* gpu_error(g) says why */
    frame_end(g);
}

gpu_wait_idle(g);
fg_destroy(fg);
/* destroy pipes/images/samplers if desired; gpu_destroy cleans up and saves pipeline cache */
gpu_destroy(g);      /* before platform_destroy: surface belongs to Gpu */
platform_destroy(win);
```

### 2. Manual explicit HAL (headless / compute / custom barriers, no `fg`)

```c
GpuEvent ev = gpu_event_create(g);
GpuCmd *cmd = gpu_cmd_begin(g);

GPU_COMP(cmd, p, .name = "comp", .pipe = comp_pipe,
         .img_barriers = { gpu_bar_to_storage_write(pat, STAGE_COMPUTE) }) {
    dispatch_push(p, cp, w / 8, h / 8, 1);
}

GpuImgBarrier bar = gpu_bar_storage_to_sampled_region(pat, STAGE_COMPUTE, STAGE_FRAGMENT);
gpu_cmd_signal_event(cmd, ev, &bar, 1, NULL, 0);
gpu_cmd_wait_event(cmd, ev, &bar, 1, NULL, 0);

GPU_GFX(cmd, p, .name = "blit", .pipe = gfx_pipe,
        .colors = { gpu_attach_clear(out_img, 0, 0, 0, 1) },
        .img_barriers = { gpu_bar_undefined_to_color(out_img) }) {
    draw_push(p, gp, 3, 1);
}
gpu_cmd_end_and_submit(g, cmd);
```

### 3. Pulled geometry + per-frame transient instances + push constants

```c
PUSH(ScenePush,
    mu_mat4  view_proj;
    uint64_t instances;      /* BDA from ARENA_TRANSIENT */
    uint32_t vertex_offset;  /* byte offset in ARENA_DEVICE (binding 3) */
    uint32_t index_offset;
    uint32_t texture_id;
    uint32_t sampler_id;
);

/* Init: upload static meshes into ARENA_DEVICE (aligned 16) */
Range geom = arena_alloc(g, ARENA_DEVICE, total_bytes, 16);
Upload *up = upload_begin(g);
upload_buffer(up, RANGE_AT(geom.buffer, geom.offset + v_off, vb), (DataSpan){ verts, vb });
upload_buffer(up, RANGE_AT(geom.buffer, geom.offset + i_off, ib), (DataSpan){ tris, ib });
upload_end(g, up);

/* Per frame (inside frame_begin..frame_end): */
Range inst_r = arena_alloc(g, ARENA_TRANSIENT, count * sizeof(Instance), 16);
Instance *dst = (Instance *)((uint8_t *)buffer_info(g, inst_r.buffer).mapped + inst_r.offset);
uint64_t inst_addr = buffer_info(g, inst_r.buffer).address + inst_r.offset;
```

### 4. Audio lifecycle (`mu_audio` on desktop)

- One TU defines `#define MU_AUDIO_IMPLEMENTATION` before `#include "mu/mu_audio.h"`; others include plain (or define `MU_AUDIO_EXTERNAL_MINIAUDIO` if miniaudio is in a separate TU). Link `-lm -ldl -lpthread`.
- Declare `static mu_audio_context audio;` (large storage, never small stack).
- Control thread only: `mu_audio_init` -> `mu_audio_asset_load_pcm` / `_load_file` (short sounds) -> `mu_audio_start_device` -> `mu_audio_play` -> `mu_audio_collect` regularly after `_unload` -> `mu_audio_shutdown`. Audio callback never allocates, logs, blocks, or does file IO.

## Stack & shader ABI

```
platform.c (GLFW: X11 or WAYLAND=1, emits MuInputState + VkSurfaceKHR)
        |
        v
vk.h / vk.c -- Vulkan 1.3 (dynamic rendering, sync2, timeline semaphores, BDA,
               descriptor indexing, 256 B push constants, optional EDS3)
        |
        v
fg.h / fg.c (or manual GpuCmd HAL) -- passes, Sync2 wave barriers, heap aliasing, plan cache
        |
        v
app (pulled geometry, Slang shaders) + mu_audio (separate audio thread)
```

One descriptor set (set 0) bound once:
- `binding 0` (`BIND_SAMPLED_IMAGES`): sampled images (`MAX_BINDLESS_TEXTURES` = 65536) via `image_sampled_id` / `image_sub_sampled_id` / `fg_id` / `fg_sub_id`.
- `binding 1` (`BIND_SAMPLERS`): samplers (`MAX_BINDLESS_SAMPLERS` = 256) via `sampler_id`.
- `binding 2` (`BIND_STORAGE_IMAGES`): storage images (`MAX_BINDLESS_STORAGE` = 16384) via `image_storage_id` / `image_sub_storage_id` / `fg_storage_id` / `fg_sub_storage_id`.
- `binding 3` (`BIND_STORAGE_BUFFER`): whole `ARENA_DEVICE` `ByteAddressBuffer` for pulled vertex/index loads.
- Index `0` of image/sampler arrays is a 1x1 white dummy.

## Desktop rules (these bite)

1. **Geometry is pulled, not bound:** `draw_indexed(pass, push, indices, instances)` draws without bound vertex/index buffers; shaders read `g_data` (`binding 3`) at `vertex_offset`/`index_offset` and read per-frame data by BDA (`buffer_info().address`).
2. **Coordinate & depth conventions:** clip `+Y` is up (negative-height viewport in `vk.c`), UV `(0,0)` is top-left texel, CCW is front. `draw_state_*` presets are reverse-Z (`CMP_GREATER`, clear depth to `0.0f`). Swapchain target is 8-bit UNORM — final pass must write display-encoded color.
3. **Attachment-only `fg_import` trap:** `fg_import()` assumes `VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL` as final layout. MSAA or depth targets without `IMG_SAMPLED` MUST use `fg_import_ex(fg, img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, false)` (or `VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, true`), else `VUID-VkImageMemoryBarrier2-newLayout-01211`. Use `fg_swapchain(fg, frame_image(g))` for the swapchain image.
4. **Frame-sized images:** omit `.width`/`.height` (`0`) and optionally set `.frame_shift` (halves per shift down to 1x1). Rebuilt automatically in `frame_begin()` / `gpu_set_surface()` under the same handle and bindless IDs (prior contents lost; out-of-range mip sub-IDs freed).
5. **Mips & storage views:** `image_sampled_id()` requires all mips readable. When reading mip `A` while rendering/writing mip `B`, sample via `image_sub_sampled_id(g, SUB_MIP(img, A, 1))` / `fg_sub_id(fg, FG_SUB_MIP(...))` + `tex_mip()`. Storage indices expose one mip only (`image_storage_id()` = mip 0; mip `n` = `SUB_MIP(img, n, 1)`).
6. **Wayland resize:** call `platform_size(win, &ww, &wh); gpu_resize(g, ww, wh);` every frame before `frame_begin(g)` (required on Wayland; no-op on X11).
7. **Slang shader loading:** `shader_load()` checks mtimes of all `.slang` files in the source directory against `<stem>.<entry>.spv` and runs `slangc` (`$SLANGC`) with `-matrix-layout-column-major -fvk-use-entrypoint-name`. Checked-in `.spv` runs when `slangc` is absent; set `MU_SHADER_REBUILD=1` to force recompilation.
8. **Pipeline cache & teardown:** pipelines are cached across runs at `$XDG_CACHE_HOME/<sanitized_name>/pipelines-<vendor>-<device>.bin` (or `~/.cache`), written only on `gpu_destroy(g)`. Destroy `Fg` before `gpu_destroy(g)`, and `gpu_destroy(g)` before `platform_destroy(win)`.
9. **Batch & lifetime rules:** `image_create`/`buffer_create` are forbidden while an `Upload` batch or `Pass` is open. Resource destruction is timeline-deferred. `frame_begin(g)` resets `ARENA_TRANSIENT`. `Gpu` is externally synchronized (one thread or locked).
10. **Viewport & scissor:** reset to full pass at pass start; `set_viewport()` / `set_scissor()` use top-left pixel coords, scissor clamps to pass bounds, redundant identical state calls emit nothing.
11. **EDS3 fallback:** `MU_NO_EDS3=1` forces the non-`VK_EXT_extended_dynamic_state3` path for testing.

## Builds

```sh
make -C mugfx                      # desktop/build/toon (X11)
make -C mugfx WAYLAND=1            # Wayland-only (no X11 code, no libdecor)
make -C mugfx check                # builds & runs desktop/build/smoke twice (cold + cached pipelines)
make -C mugfx shot                 # headless render to desktop/toon.png
make -C mugfx run                  # launch desktop/build/toon window
make -C mugfx/desktop fg_test      # build desktop/build/fg_test (run from mugfx/desktop/)
make -C mugfx/desktop examples     # build all showcase examples in desktop/build/examples/
```

Note: run binaries from `mugfx/desktop/` so relative `shaders/*.slang` / `examples/*.slang` paths resolve. Requires X11 headers (or `wayland-scanner`, `wayland-client`, `xkbcommon` for `WAYLAND=1`); volk and GLFW 3.6 are vendored (`-lm -ldl -lpthread`).

## Pitfalls & verification

- **Lavapipe / validation blind spots:** host lavapipe timings do not represent hardware GPUs (and lavapipe scope splits can misattribute work across draws). Synchronization validation checks attachment barriers, **not** bindless sampled-image descriptor reads (`binding 0`) — verify those via rendered output or `readback_image()`.
- **Lazy graphics variants:** `vk.c` compiles `(Pipe, DrawState, attachment formats)` variants on first draw in `pass_apply()`; exercise every variant in warmup/smoke if hitch-free first-frame is required.
- **No unverified runtime claims:** state whether checks ran under lavapipe/Xvfb/headless vs hardware GPU.

## Completion line (required)

`check: <test/bench> | timing: <before -> after, or n/a> | LOC: +N/-M`
