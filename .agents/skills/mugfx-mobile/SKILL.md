---
name: mugfx-mobile
description: >
  Build or extend Android/mobile work in the mugfx repo: vk_mobile (Vulkan 1.1
  GPU layer + fg_mobile frame graph), mui retained-mode UI on Android, and
  mu_audio (miniaudio/AAudio) sound. NativeActivity is legacy; new apps use the
  GameActivity prefab glue behind the same MuiPlatform/android_main seam.
  Use for mobile builds, Android packaging/lifecycle, mui-on-Android work,
  and audio apps in this stack (e.g. mui UI + mu_audio playback + tuner
  capture). Triggers: vk_mobile, fg_mobile, AndroidApp, Gpu, pipe_warm,
  mui, MuiCtx, MuiPlatform, android_main, NativeActivity, GameActivity,
  mu_audio on Android. Desktop-only Vulkan work uses the
  desktop rules in mu_lib/AGENTS.md instead.
---

# Skill: mugfx mobile (vk_mobile + mui + mu_audio, all C)

## Loading protocol (token discipline)

- Read `/home/lk/mygames/mugfx/AGENTS.md` router first. Always: `mu_lib/AGENTS.md`
  §0–§1 only. Then only the section the task needs — never read
  `mu_lib/AGENTS.md`, `dodnotes.txt`, or `mobile/API_GUIDE.md` whole; grep
  headings, read line ranges.
- API_GUIDE map: build/link §2 · manifest §3 · startup glue §4 · GPU model §5 ·
  frame loop §6 · fg_mobile passes §7 · buffers §9 · pitfalls §13+.
- mui: `mui/DESIGN.md` by heading (input §6, layout §7, text §9, platform §0.3);
  `mui/README.md` for frame loop and build commands.
- Audio: `mu_lib/docs/audio.md`; consider loading `dod-performance` for DSP code.

## First task: clone a working app, don't scaffold from scratch

1. **Raw Vulkan app:** copy `mobile/examples/android_triangle.c` (full working
   `android_main` in API_GUIDE §4.1). Package/run:
   `bash mugfx/mobile/examples/run_android_triangle.sh --min-sdk 30`
   (discovers NDK, compiles shaders, installs APK). Replace the triangle pass.
2. **mui app:** copy `mui/examples/gallery.c` — its `android_main` variant is
   identical from `mui_create()` down; only the platform line differs
   (`mui_platform_android(native_app)` vs `mui_platform_glfw(win)`).
3. **Audio:** one implementation TU (see Audio below); pre-render PCM assets
   at init, never decode in the callback.
4. Verify host-side first (`make -C mugfx/mobile syntax`, `make -C mugfx/mui test`),
   then device. Report device vs host-only honestly (see Pitfalls).

### File map — where things live

| Need | File |
|---|---|
| GPU device, swapchain, pipelines (`Gpu`, `gpu_create`, `pipe_*`, `frame_begin/end`) | `mobile/vk_mobile.h` |
| Frame graph (`Fg`, `FG_PASS`, barriers) | `mobile/fg_mobile.h` (API_GUIDE §7) |
| Android lifecycle/input/assets glue (`AndroidApp`, `app_start/poll/begin/end/quit`) | `mobile/optional/android_app.h` |
| UI API (`MuiCtx`, widgets, paint) | `mui/include/mui/mui.h` (+ `mui_kit.h` widgets) |
| Platform seam (`MuiPlatform` vtable) | `mui/include/mui/mui_platform.h` |
| Android platform backend (current) | `mui/src/platform/mui_android.c` |
| Audio (`mu_audio_context`, voices, buses) | `mu_lib/mu/mu_audio.h`, contract in `mu_lib/docs/audio.md` |
| Containers/allocators for app code | `mu_lib/mu.h` umbrella (§13.1 matrix in mu_lib AGENTS) |

## Copy-paste loops (exact signatures)

Minimal AndroidApp + fg_mobile app (`android_main`):

```c
#include "android_app.h"

void android_main(struct android_app *native) {
    AndroidApp app = {0};
    if (!app_start(&app, native, "myapp")) return;

    Pipe tri_pipe = pipe_gfx(app.gpu,
        app_shader(app.gpu, native, "shaders/triangle.vert.spv", STAGE_VERTEX),
        app_shader(app.gpu, native, "shaders/triangle.frag.spv", STAGE_FRAGMENT),
        frame_format(app.gpu));

    while (app_poll(&app)) {
        if (!app_begin(&app)) continue;
        fg_begin(app.fg);
        FG_PASS(app.fg, p, .name = "triangle", .pipe = tri_pipe,
                .colors = { rt_clear(fg_swapchain(app.fg, frame_image(app.gpu)),
                                    0.08f, 0.09f, 0.12f, 1.0f) }) {
            draw_n(p, 3);
        }
        FgStats stats = {0};
        if (!fg_execute(app.fg, &stats)) break; /* gpu_error(app.gpu) says why */
        app_end(&app);
    }
    if (app.gpu) pipe_destroy(app.gpu, tri_pipe);
    app_quit(&app);
}
```

mui app (after `gpu_create` + `gpu_set_surface`):

```c
MuiPlatform plat = mui_platform_android(native_app); /* or mui_platform_glfw(win) */
MuiCtx *ui = mui_create(gpu, &plat, &(MuiConfig){
    .max_nodes = 8192, .render_damage = MUI_RENDER_FULL });
build_ui(ui); /* your retained tree */

while (running) {
    mui_new_frame(ui, dt);
    mui_layout(ui);            /* no-op unless dirty */
    mui_paint(ui);             /* no-op unless dirty */
    if (frame_begin(gpu)) { mui_render(ui); frame_end(gpu); }
    mui_end_frame(ui);
}
mui_destroy(ui);   /* BEFORE gpu_destroy: mui owns its GPU objects */
```

Audio lifecycle (`mu_audio`):

```c
static mu_audio_context audio; /* large: static/heap storage, never small stack */
mu_audio_config cfg = { 48000u };
mu_audio_init(&audio, &cfg);
mu_audio_asset_load_pcm(&audio, pcm, frames, 48000u, 1u, &asset_handle);
mu_audio_start_device(&audio);
/* control thread only: */
mu_audio_play_desc desc = { asset_handle, 0.7f, 0.0f, 1.0f, 0u, 0u, 64u };
mu_audio_play(&audio, &desc, &voice);
/* capture (mic -> SPSC ring -> worker thread): */
static float cap_ring[16384];
static mu_audio_capture cap;
mu_audio_capture_config ccfg = { 48000u, 1u, MU_AUDIO_INPUT_UNPROCESSED, 8.0f };
mu_audio_capture_init_static(&cap, &ccfg, cap_ring, 16384u);
mu_audio_capture_start(&cap);
uint32_t n = mu_audio_capture_read(&cap, buf, 1024u);
/* shutdown: */ mu_audio_capture_shutdown(&cap); mu_audio_shutdown(&audio);
```

## Stack

```
android_native_app_glue (GameActivity prefab preferred, see Platform seam)
        |
        v
AndroidApp (optional, mobile/optional) -- surface, lifecycle, input, assets
        |
        v
Gpu / vk_mobile -- Vulkan 1.1 device, swapchain, passes, buffers (single queue)
        |
        v
Fg / fg_mobile -- frame graph: records passes, inserts barriers, submits
        |
        v
mui (retained UI, mui_render) + your app + mu_audio (separate audio thread)
```

Desktop is Vulkan 1.3/GLFW; **mobile is the Vulkan 1.1 baseline** — never use
1.2+ features (dynamic rendering, timeline semaphores, descriptor indexing)
in mobile code. `minSdk 30`.

## vk_mobile rules (from API_GUIDE §1 — these bite)

1. Pipelines are precompiled: `pipe_create` compiles one `(DrawState,
   PassFormat)` variant; `pipe_warm` compiles every variant you will use at
   load. `bind_pipe`/`set_state` only look up. Missing variant = runtime failure.
2. The frame graph never compiles pipelines — it records, schedules, barriers, submits.
3. Only viewport/scissor are dynamic; blend/depth/cull/topology/samples/write-mask
   are static pipeline key.
4. Bindful only — fixed descriptor sets, no bindless indexing.
5. Single graphics queue: a `Gpu` is externally synchronized. Touch it from one
   thread or lock it.
6. Swapchain ≠ window: `gpu_info().width/height` is the swapchain; window/input
   dims may differ under output scaling.

Frame loop (mui apps):

```c
mui_new_frame(ui, dt);
app_update(ui);
mui_layout(ui);   /* no-op unless dirty */
mui_paint(ui);    /* no-op unless dirty */
if (frame_begin(gpu)) { mui_render(ui); frame_end(gpu); }
mui_end_frame(ui);
```

## Builds

```sh
make -C mugfx/mobile syntax                  # compile-only check, -Werror (see mugfx/AGENTS.md targets)
make -C mugfx/mobile test                   # host pass-cache self-test, no device
make -C mugfx/mui syntax                    # mui desktop check, -Werror
make -C mugfx/mui test                      # mui host test suites (Vulkan)
make -C mugfx/mobile android-lib ANDROID_API=30  # arm64-v8a static archive
```

Authoritative commands + link flags: `mugfx/AGENTS.md` (Targets) and
`mobile/API_GUIDE.md` §2 (direct-source build is recommended; do not add
legacy `pass_cache.c` to new code).

## Platform seam: GameActivity preferred, NativeActivity legacy

`android.app.NativeActivity` is **deprecated**: frozen, no Fragments, commit-only
IME text input, unmaintained glue (`android_native_app_glue.c`). Deprecated is
not removed — existing NativeActivity apps still run — but new work should not
build on it.

Preferred seam for new Android apps (the C code barely changes):

- One tiny Kotlin/Java file subclasses `GameActivity`
  (`com.google.androidgamesdk.GameActivity`, AGDK prefab). It is the launcher
  activity and owns runtime permissions (e.g. `RECORD_AUDIO`), IME, clipboard.
- Native side keeps `void android_main(struct android_app *app)`; include
  GameActivity's glue instead of the NDK's:
  `#include <game-activity/native_app_glue/android_native_app_glue.h>`
  and link the `games-activity` prefab (CMake `prefab`).
- Set motion- and key-event filters to `NULL` inside `android_main` so input
  arrives from all devices.
- Gains over NativeActivity: Fragment support, real `TextInput` IME (vs
  commit-only), maintained glue + lifecycle fixes.

Current repo state: `mui/src/platform/mui_android.c` is the NativeActivity
backend (same `MuiPlatform` seam, same `android_main` shape). When adding a new
Android app, implement the GameActivity variant behind the same seam rather
than forking mui core. Raw-lifecycle alternative (no glue): a custom Activity +
JNI entry points you own — more control, more maintenance.

## Audio: mu_audio rules

- One implementation TU: `#define MU_AUDIO_IMPLEMENTATION` then include
  `mu/mu_audio.h`; every other TU includes it plain. Never compile miniaudio
  twice (`MU_AUDIO_EXTERNAL_MINIAUDIO` for a separate TU). Link what miniaudio
  needs (`-lm` and platform libs; AAudio on Android).
- Context is large fixed storage: declare it `static`/heap, never small stack.
- **One control thread** calls play/stop/params/buses; it publishes through the
  SPSC command ring. The miniaudio callback never allocates, frees, logs,
  blocks, or does file IO. Load/decode PCM on the control thread, once:
  `mu_audio_asset_load_pcm` / `_load_file` (short sounds only), play many times
  via `mu_audio_play` with `mu_weak_handle` voices.
- Unload is deferred: `mu_audio_asset_unload` → `mu_audio_collect` regularly.
  Full command queue returns `MU_AUDIO_COMMAND_QUEUE_FULL` — coalesce, never spin.
- **Capture & Android mic checklist:** Use `mu_audio_capture` (`mu_audio_capture_init_static` / `_start` / `_read` / `_shutdown`), which wraps miniaudio capture + lock-free `mu_spsc`. On Android:
  1. Add `android.permission.RECORD_AUDIO` to `AndroidManifest.xml` AND request it at runtime via JNI (`checkSelfPermission` / `requestPermissions`) when on `NativeActivity`.
  2. Set `.preset = MU_AUDIO_INPUT_UNPROCESSED` for acoustic/musical analysis (avoids OEM speech noise-suppression), and `.gain = 8.0f` (~`+18 dB`) to compensate for Android's uncalibrated ~`-20 dB` unprocessed ADC headroom.
  3. Verify `AudioIn` stream state and `Audio source: 9 (AUDIO_SOURCE_UNPROCESSED)` on-device with `adb shell dumpsys media.audio_flinger`.

### Pattern: audio-centric app

- UI: mui retained tree. Use `mui_insets_dp(ui)` when computing root/edge padding (`mui_root` already pads by `insets`, so don't double-count). For live spectrograms/heatmaps, upload a texture once (`mui_image_from_bytes`), update pixels via `mui_image_update_bytes()`, and paint 1 quad (`mui_paint_image`) + `mui_invalidate(ui, id, MUI_DIRTY_PAINT)`. Theme tokens live in `mui_style.h`: `MUI_T_BG`, `MUI_T_SURFACE`, `MUI_T_SURFACE_VARIANT`, `MUI_T_OUTLINE`, `MUI_T_OUTLINE_SUBTLE`, `MUI_T_PRIMARY`, `MUI_T_ON_PRIMARY`, `MUI_T_ON_SURFACE`, `MUI_T_ON_SURFACE_VARIANT`.
- Sound: pre-render looped/sample PCM assets at init; play/loop via
  mu_audio voices/groups. No decoding or allocation per frame.
- Tuner: capture → SPSC ring → YIN/autocorr worker (mu_lib SIMD/DOD rules) →
  atomic freq/clarity → widget. `RECORD_AUDIO` requested from the
  GameActivity/Java layer.
- Text (non-Latin scripts): bundle a font, `MUI_WITH_SHAPING=1`. The
  built-in 5×7 ASCII font is not enough for complex-script shaping.

## Pitfalls

- **No device claims.** Host/Xvfb/lavapipe results do not establish Android
  correctness or performance. Say so in the completion line.
- Lifecycle: pipelines survive `gpu_suspend/resume`; swapchain images do not.
  Handle resize + pre-rotation via the backend (`handle_surface_pre_rotation`),
  never rotate UI vertices on CPU.
- Warm every pipeline variant at load; a variant compiled lazily on first use
  will hitch (or fail) mid-frame.
- Keep the audio callback and the GPU submit off the UI thread's critical path;
  `Gpu` is single-queue externally synchronized.

## Completion line (required)

`check: <test/bench> | timing: <before -> after, or n/a> | LOC: +N/-M`, plus an
explicit note when a claim is host/lavapipe-only rather than on-device.
