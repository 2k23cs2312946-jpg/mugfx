# AGENTS.md — working in `mugfx`

`mugfx` is a small C Vulkan rendering library with two backends and an optional
retained-mode UI toolkit. Applications live in their own repositories; this
repo ships no Android app, launcher or app-specific assets. Little Garden is the
reference launcher and consumes `mugfx` as a submodule.

## Code rules: one source

All C style, Data-Oriented Design and `mu`/`mu_lib` rules live in
**[`mu_lib/AGENTS.md`](mu_lib/AGENTS.md)** (the short normative contract) and its
long reference manual **[`mu_lib/docs/DOD_REFERENCE.md`](mu_lib/docs/DOD_REFERENCE.md)**.
Nothing here duplicates them.

**Load it in two steps. Do not read the long manual whole.**

1. **Always:** `mu_lib/AGENTS.md` (the ~95-line contract: §1 rules, build
   profiles, matrix, checklist).
2. **Then only the `mu_lib/docs/DOD_REFERENCE.md` section the task needs:**

| Task | `DOD_REFERENCE.md` section |
|------|----------------------------|
| Data layout, SoA/AoS, structs, ECS | §3 |
| Flags, enums, sparse or optional state | §4 |
| Branches, division, bitstreams, interpreters | §5 |
| Cache, aliasing, prefetch, false sharing | §6 |
| SIMD, vectorization, ISA details | §7 |
| Allocation, arenas, handles | §9 |
| Search, sort, hash tables | §10 |
| Style, APIs, naming, comments | §12 |
| Picking a `mu_*` container or allocator | §13 |
| Before calling it "done" | §15 |
| Multithreading | Part II, after single-core work |

Grep the manual for the rule you need instead of loading it. The reference
sections (§2–§11, §16–§19, Part II) are theory and evidence, plus a few
subsystem-only rules marked in place: open a section when the task needs it,
never as required background.

- If a rule needs to change, change it in `mu_lib`. It is a pinned submodule:
  make the change upstream, then bump the pin here. Do not restate the rule in
  this file or in a subdirectory.
- Project-specific invariants belong below, not a copy of the rules.

## Token/cache discipline (ponytail + caveman for agents)

- **Grep headings, read line ranges.** Never cat/read
  `mu_lib/docs/DOD_REFERENCE.md` (~45K tokens), `dodnotes.txt` (~34K) or
  `PERF_PROOFS.md` whole. `mu_lib/AGENTS.md` is the short (~2.5K token)
  contract and may be read in full.
- **Batch independent reads/tool calls in one block;** do not re-read a
  loaded section per subtask. Keep the static core (this file's router plus
  the short contract) early and unchanged so prompt caching hits; volatile
  numbers and logs go last in reports, never pasted into instruction files.
- **Minimal diffs, terse reports.** Output tokens cost the most: completion
  line only (§15 PROCESS), no prose replay of docs already loaded.

## Project-specific invariants

- **Desktop** is Vulkan 1.3 with the X11/Wayland GLFW platform layer.
- **Mobile** keeps the Vulkan 1.1 baseline, the single-queue and bindful-first
  defaults, and existing public behaviour unless a change explicitly says
  otherwise.
- **No device claims.** Android hardware is not available in this environment.
  Host, Xvfb and lavapipe results do not establish Android correctness or
  performance; do not claim either without measurements on a device.

## Targets and builds

| Target | Directory | What it is | Build |
|--------|-----------|------------|-------|
| desktop | `desktop/` | Vulkan 1.3 layer (`vk.h`/`vk.c`), GLFW platform, toon demo | `make` → `desktop/build/toon` |
| mobile | `mobile/` | `vk_mobile`, a mobile-first Vulkan API plus regression tests | `make TARGET=mobile` → `mobile/build/libvk_mobile.a` |
| UI toolkit | `mui/` | Retained-mode UI on `vk_mobile`, gallery and tests | `make -C mui` |

```sh
git submodule update --init --recursive   # once

make                 # desktop, X11
make WAYLAND=1       # desktop, Wayland only
make run             # open a window
make shot            # render to a file, no window or display
make check           # headless end-to-end test of vk.c

make TARGET=mobile             # mobile/build/libvk_mobile.a
make -C mobile syntax          # compile with -Werror, no link
make -C mobile test            # pass-cache self-test, no device
make -C mobile smoke           # vk_mobile smoke test (needs a Vulkan device)
bash mobile/tests/run_all.sh   # full regression suite (needs a Vulkan device)

make -C mui                    # build/libmui.a + gallery (in mui/build/)
make -C mui test               # subsystem and Vulkan validation suites
make -C mui syntax             # headers and all translation units with -Werror
```

## Documentation map

| Document | Read it for |
|----------|-------------|
| [`README.md`](README.md) | Overview, layout, using `mugfx` from another project. |
| [`desktop/README.md`](desktop/README.md) | Desktop backend and the toon demo. |
| [`mobile/API_GUIDE.md`](mobile/API_GUIDE.md) | **Start here for Android work**: lifecycle, `fg_mobile` passes, resources, shaders/pipelines, input scaling, profiling, pitfalls. |
| [`mobile/VK_MOBILE_BACKEND.md`](mobile/VK_MOBILE_BACKEND.md) | Execution model, async frames, validation coverage, limitations. |
| [`mui/README.md`](mui/README.md) | UI toolkit API and examples. |
| [`DESIGN_OVERHAUL.md`](DESIGN_OVERHAUL.md) | Design notes for the current structure. |
| [`todo.md`](todo.md) | Mobile backend checklist and open work. |
| [`mu_lib/AGENTS.md`](mu_lib/AGENTS.md) | Short C/DOD contract, build profiles, `mu` module matrix, review checklist. |
| [`mu_lib/docs/DOD_REFERENCE.md`](mu_lib/docs/DOD_REFERENCE.md) | Long-form DOD reference manual (all detailed `§X` citations). |

## Layout

```
desktop/   vk.h/vk.c, platform.c, toon example, shaders, tests
mobile/    vk_mobile.h/vk_mobile.c, pass_cache.c, tests, bench, docs
mui/       retained-mode UI toolkit, gallery example, tests
mu_lib/    vendored submodule: mu primitives, the short contract, and docs/
```

Vendored build-time dependencies stay under `desktop/external/` and
`mobile/external/`. `mobile/experimental/` holds earlier, non-shipped work and
is not part of the library build.
