# mugfx audit against `vulkan-rendering-expert-skill`

Audited against `oahc09/vulkan-rendering-expert-skill` main branch (`SKILL.md` v1.0.22).
Relevant skill documents used: `00_expert_entry/hard_rules.md`,
`performance_priority.md`, `accuracy_check.md`, `verification_gate.md`,
`02_core_mental_model/modern_patterns.md`, `common_misconceptions.md`, the
`07_optimization` workflows, and the performance-symptom playbooks.

The original pass was a **read-only source audit**. The findings below were
then fixed in `mobile/vk_mobile.c`, `mobile/vk_mobile.h`, `desktop/vk.c`, and
`desktop/vk.h`; see **Post-fix verification** at the end for the checks that
were run. Performance findings still need measurement on target hardware. Per
`AGENTS.md`, nothing here establishes Android correctness or performance.

## Verdict

`mugfx` already follows much of the skill, particularly on desktop (Vulkan 1.3
features) and in the mobile TBDR-oriented design (render-pass fusion, transient
attachments, aliasing, load/store choices, pre-rotation). The main weaknesses
are:

1. Mobile's default frame path serializes CPU and GPU.
2. Mobile's Vulkan 1.1 barrier fallback creates over-broad dependencies.
3. Mobile render passes always include an overly broad external dependency.
4. Mobile splits indirect multi-draw into per-draw calls in the common case.
5. Mobile vertex attribute layouts are not fully validated.
6. Mobile allocates all buffers from host-visible memory.
7. Mobile image upload/copy/mip transfers wait for the queue.
8. Mobile creates/destroys a prototype render pass per pipeline compile.
9. Desktop uses dedicated `vkAllocateMemory` per buffer/image outside arenas.
10. Desktop buffer barriers cover the whole buffer.
11. Desktop creates graphics pipeline variants lazily during frame recording.
12. Desktop swapchain recreation synchronously waits for queue idle.

---

## High-priority findings

### 1. Mobile default frame loop stalls CPU every frame

**Where:** `mobile/vk_mobile.c`

- `frame_begin()` around lines 5167-5186
- `frame_end()` around lines 5334-5343

`enable_async_frames` defaults to false. In that default path:

1. `frame_begin()` submits an empty-ish submission whose only job is to wait on
   the swapchain acquire semaphore with `VK_PIPELINE_STAGE_ALL_COMMANDS_BIT`.
2. It immediately calls `vkQueueWaitIdle()` on that submission.
3. Recording proceeds.
4. `frame_end()` submits the frame command buffer, presents, and calls
   `vkQueueWaitIdle()` again.
5. The per-frame command buffer is freed after the wait.

This removes all GPU/CPU overlap and adds two full queue-idle points per frame.
The skill flags this under CPU-bound/frames-in-flight and the performance
playbook's `vkQueueWaitIdle` per-submit pattern.

**Why it is less performant:** The CPU cannot record frame N+1 while the GPU is
still consuming frame N. Queue idle also serializes presentation. On a real
device this can cap frame rate at CPU+GPU time instead of max(CPU, GPU), and it
adds a full submit per frame just to consume the acquire semaphore.

**Fix direction:**

- Fold the acquire wait into the real render submit at the actual first consumer
  stage (`COLOR_ATTACHMENT_OUTPUT`), matching desktop's `cmd_submit()`.
- Retire frames using fences or the timeline semaphore instead of waiting after
  every submit.
- Remove the wait-only submission.
- Keep at least 2-3 frame slots in flight by default, or clearly document the
  synchronous mode as a debug/compatibility choice.

---

### 2. Mobile Vulkan 1.1 barrier fallback cross-joins all barriers

**Where:** `mobile/vk_mobile.c` `pipeline_barrier()` around lines 647-683.

When `vkCmdPipelineBarrier2` is not available, the fallback converts all
memory, buffer, and image barriers in one `VkDependencyInfo` batch into a single
legacy `vkCmdPipelineBarrier()` call. It ORs all `srcStageMask` and
`dstStageMask` values and all access masks into that one call.

Consequences:

- A producer stage for one resource becomes a dependency source for every
  resource in the batch.
- Every consumer in the batch waits on every producer in the batch.
- Access masks become the union of all accesses.
- Layout transitions and range hazards become more conservative than the
  per-barrier declarations.

The skill explicitly warns against broad barriers (`ALL_COMMANDS`,
`MEMORY_READ/WRITE`, conservative stage masks) in the barrier optimization
workflow and barrier/draw-call stall playbook.

**Boundary:** most `mugfx` passes batch barriers to keep temporary storage
bounded. With synchronization2 available, the declarations are preserved;
this issue primarily affects the Vulkan 1.1 fallback path, which is the mobile
baseline the project explicitly supports.

**Fix direction:**

- Emit separate legacy barriers per distinct `(srcStage, dstStage, srcAccess,
  dstAccess)` group instead of merging everything.
- Or enable `VK_KHR_synchronization2` when the device provides it and keep the
  legacy path only as a true fallback.

---

### 3. Mobile render passes always carry a broad external dependency

**Where:** `mobile/vk_mobile.c` `graphics_external_dependency()` around lines
3830-3839.

Every graphics render pass includes a subpass dependency with:

```c
.dstStageMask  = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
```

The skill lists `ALL_COMMANDS` and `MEMORY_READ/WRITE` as barrier red flags.
This dependency is attached to each pass in addition to the explicit pass and
wave barrier batches. It can make every render pass end/start boundary
conservatively ordered against all commands and all memory accesses.

**Fix direction:**

- Replace the broad destination with only the stages/accesses that consume the
  attachments after the pass.
- Prefer concrete attachment write/read masks.
- Let the frame graph's explicit barrier batches express cross-pass hazards.

---

### 4. Mobile splits indirect multi-draw into one call per draw unless the shader uses `DrawIndex`

**Where:** `mobile/vk_mobile.c` `draw_indirect()` and
`draw_indexed_indirect()` around lines 4654-4692.

The current logic uses a real multi-draw only if `count > 1` **and** the pipeline
shader uses `DrawIndex`:

```c
if (count > 1 && p->gpu->pipe_hot[p->pipe.index].draw_index) {
    if (p->graphics_storage_write || !p->gpu->multi_draw_indirect) { ... }
    if (!graphics_prepare_draw(p, push)) return;
    vkCmdDrawIndirect(p->command, buffer->buffer, range.offset, count, stride);
    p->draws += count;
    return;
}
for (uint32_t i = 0; i < count; ++i) {
    if (!graphics_prepare_draw(p, push)) return;
    vkCmdDrawIndirect(p->command, buffer->buffer,
                      range.offset + (uint64_t)i * stride, 1, stride);
    ++p->draws;
}
```

When the shader does **not** use `DrawIndex`, which is the common multi-draw
case, a batch of `count` indirect draws becomes `count` separate
`vkCmdDraw*Indirect` calls, even when `multiDrawIndirect` is enabled.

Splitting is needed when `DrawIndex` semantics matter: a split changes
`DrawIndex` to zero for each individual draw and breaks the shader's per-draw
index. But when the shader does not use `DrawIndex`, the split is semantically
unnecessary and directly increases CPU command recording and GPU command
processor overhead.

The skill's draw-call bottleneck playbook specifically recommends multi-draw /
indirect drawing for large batches.

**Fix direction:**

- Issue one multi-draw whenever `count > 1` and `multiDrawIndirect` is supported,
  unless another feature genuinely requires splitting.
- Keep the current `DrawIndex` guard as the reason not to split, not as the only
  case that uses multi-draw.

---

### 5. Mobile does not validate vertex attribute layouts fully

**Where:** `mobile/vk_mobile.c` `create_graphics_pipeline()` around lines
4113-4126 and `vertex_format()` around lines 3811-3817.

The pipeline checks:

- attribute binding index is valid
- binding stride is non-zero
- format enum maps to a known `VkFormat`
- vertex locations are unique
- attribute count is within the limit

It does **not** check:

- whether the selected format supports `VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT`
- whether `attribute.offset + format_byte_size <= binding.stride`
- whether the shader input matches the attribute format/size beyond the optional
  reflection path

The skill's Hard Rule 12 specifically requires joint validation of
`VkVertexInputAttributeDescription.format/offset`, binding stride, actual data
layout, shader input, vertex-buffer format support, and the legacy
`vertexAttributeAccessBeyondStride` constraint.

**Risk:** A caller can build a pipeline that is invalid or
driver-dependent at pipeline creation or draw time, and validation may catch it
only in debug builds. This is an API-legality gap (G1).

**Fix direction:**

- Query/cache `vkGetPhysicalDeviceFormatProperties` for each vertex format and
  reject formats without `VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT`.
- Validate `offset + format_size <= stride` when targeting portability/devices
  where that constraint applies.
- Cross-check against reflected shader input location/type/size when
  `VK_MOBILE_WITH_SPIRV_REFLECT` is available.

---

### 6. Mobile allocates all buffers from host-visible memory

**Where:** `mobile/vk_mobile.c`

- `memory_type()` around lines 1497-1514
- `buffer_create()` around lines 1689-1735
- allocator comment around line 1496

`buffer_create()` calls `memory_type()` unconditionally. `memory_type()` skips
every memory type that is not `VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT`. It also
passes `needs_map = true` for every buffer, including `BUF_DEVICE` buffers whose
`host_visible` flag is false.

On Android UMA hardware, host-visible + device-local + coherent is often the
right choice, and the comment says this is intentionally UMA-first. The problem
is portability:

- On a discrete/non-UMA Vulkan implementation, a device-only buffer may land in
  host-visible system memory rather than dedicated device-local memory.
- The entire 16 MiB allocator pool is persistently mapped, even when only a few
  buffers need CPU access.
- Memory-type selection cannot distinguish "device-local host-visible" from
  "generic host-visible" when no UMA type exists.

The skill's memory-allocation and modern-patterns guidance (VMA or a custom
allocator) expects GPU-only resources to prefer device-local memory and to avoid
unnecessary host mapping.

**Fix direction:**

- For `host_visible == false`, select a device-local memory type first,
  independent of host visibility.
- Only require mapping/coherency when the buffer actually needs CPU access.
- Keep the UMA fast path, but add an explicit capability boundary/fallback for
  non-UMA implementations.

---

## Medium-priority findings

### 7. Mobile image upload/copy/mip transfers wait for the queue

**Where:** `mobile/vk_mobile.c` `transfer_submit()` around lines 3444-3456 and
the image transfer path around lines 3338-3618.

Async buffer upload tickets exist, but image upload, image copy, and mip
generation still submit and immediately call `vkQueueWaitIdle()`. That is
acceptable during loading, but runtime streaming textures or frequent texture
updates would become CPU-bound and synchronization-bound.

**Fix direction:** extend the ticket/queue approach to image transfers only if a
real streaming workload justifies it; keep the existing synchronous path as the
safe default until ownership, layout, and lifetime contracts are defined.

---

### 8. Mobile creates and destroys a prototype render pass per pipeline compile

**Where:** `mobile/vk_mobile.c`

- `graphics_prototype()` / `create_graphics_pipeline()` around lines
  4038-4065 and 4202-4205

Every `vkCreateGraphicsPipelines` call creates a compatibility `VkRenderPass`
and immediately destroys it. The backend already caches render passes for
runtime passes, but not these prototype/compatibility render passes used during
pipeline creation.

The skill's pipeline-creation-stutter workflow recommends minimizing runtime
compile work and persisting `VkPipelineCache` data. Mobile exposes cache
import/export functions (`gpu_merge_pipeline_cache`, save helper) but does not
ship the disk persistence helper; apps must implement validation and atomic file
replacement themselves.

**Fix direction:**

- Cache compatibility render-pass prototypes keyed by `PassFormat`/sample count,
  or reuse the existing render-pass cache.
- Provide an optional app-side persisted pipeline-cache helper, matching
  desktop's validation/hash/atomic-write behavior.

---

### 9. Mobile dynamic state is intentionally minimal

**Where:** `mobile/vk_mobile.c` `create_graphics_pipeline()` around lines
4150-4200; also internal design notes such as `VK_MOBILE_REVIEW.md`.

Mobile uses only viewport/scissor as dynamic state and bakes blend, depth,
cull, topology, write mask, and sample count into the pipeline state object.
The repository's internal review explains this as a deliberate choice for
shader codegen (blend folding, write-mask elimination, sample handling) and
because `VK_EXT_extended_dynamic_state3` availability varies across drivers.

**Assessment:** This is a defensible tradeoff against the skill's "dynamic state
first" pattern. It should remain a documented decision, but the cost is more
pipeline variants and the need to pre-warm them via `pipe_warm()`.

---

### 10. Desktop uses dedicated `vkAllocateMemory` per buffer/image outside the arenas

**Where:** `desktop/vk.c` `memory_allocate()`, `buffer_create()`, and
`image_build()` around lines 1621-1678 and 1906-1965.

Desktop has three arenas for the main device/transient/staging pools, but each
individual buffer and image gets its own `VkDeviceMemory` allocation. The skill's
VMA/modern-patterns recommendation points out that many separate allocations
increase object count, driver overhead, and fragmentation risk for workloads
that create/destroy many images or buffers.

**Boundary:** for a small library this may be acceptable, especially if the
arena path covers most data. Measure allocation counts, device memory objects,
and fragmentation before introducing a general allocator.

**Fix direction:** consider suballocation for non-arena images/buffers, or adopt
an existing allocator such as VMA if the project is willing to take the
dependency.

---

### 11. Desktop buffer barriers cover the whole buffer

**Where:** `desktop/vk.c` `sync_buffer()` around lines 798-838; the source
comment explicitly says buffers are tracked whole.

Any dependency on a subrange of the 64 MiB arena device buffer produces a
barrier covering the entire buffer. The skill's barrier optimization guidance
prefers the narrowest producer/consumer range available. Mobile already has
`BufferSegment` range tracking; desktop does not.

**Fix direction:** track subranges for arena buffers or use `VkBufferMemoryBarrier2`
offset/size for the known requested range when the producer/consumer ranges are
tracked by the API.

---

### 12. Desktop creates graphics pipeline variants lazily during frame recording

**Where:** `desktop/vk.c` `pass_apply()` around lines 2798-2966, with
`vkCreateGraphicsPipelines` around line 2966.

Desktop builds graphics pipeline variants on first use for the current
attachment formats. The disk pipeline cache and creation-feedback tracking
reduce repeat-run stutter, but the first-ever variant for a given
format/state key can compile while the frame is being recorded. The skill's
pipeline-stutter workflow recommends load-time prewarm for known hot variants,
or bounded asynchronous compilation.

**Fix direction:** expose a prewarm API or precompile known hot pipeline variants
during load, while keeping the dynamic fallback for unexpected formats.

---

### 13. Desktop swapchain recreation blocks on `vkQueueWaitIdle`

**Where:** `desktop/vk.c` `swapchain_release()` around lines 2485-2504.

Resize/recreate waits for queue idle and destroys the old swapchain
synchronously. This is correct and infrequent, but less performant than the
skill's swapchain-retirement guidance (present fences, deferred old-swapchain
release). Mobile already has a `swapchain_maintenance1` + present-fence path;
desktop does not.

**Fix direction:** where available, enable `VK_EXT_swapchain_maintenance1` and
retire the old swapchain after present-fence completion instead of blocking the
whole queue.

---

## What `mugfx` does well against the skill

### Desktop

- Vulkan 1.3 with dynamic rendering and `synchronization2`.
- Timeline semaphore for resource retirement and per-frame completion.
- Bindless descriptor set with `PARTIALLY_BOUND`,
  `UPDATE_AFTER_BIND`, `UPDATE_UNUSED_WHILE_PENDING`, and runtime descriptor
  arrays.
- Extended dynamic state 3 where available; state changes are deduplicated.
- Per-mip image transition tracking and batched `vkCmdPipelineBarrier2`.
- Pipeline cache persistence with header/hash validation and atomic write.
- Pipeline creation feedback cache-hit tracking.
- Per-swapchain-image present semaphore ownership.
- One submit per frame.

### Mobile

- Render-pass/subpass architecture with fusion and render-pass/framebuffer/view
  caches.
- Transient and lazily allocated attachments.
- Load/store control and `STORE_OP_NONE` when supported.
- Pre-rotation handled in the vertex shader.
- Frame-graph lifetimes, waves, read-after-read barrier skipping, and aliasing
  with hazard inheritance.
- Per-mip/layer image state tracking.
- Pipeline variants pre-warmed via `pipe_warm()` instead of lazy creation.
- Dynamic UBO/SSBO offsets; bindful descriptors by default.
- Optional synchronization2 and swapchain maintenance1 paths.
- Lifecycle guards around surface/swapchain recreate and device-loss-sensitive
  waits.

---

## Verification status (skill Verification Gate)

- **G1 API legality:** Partially reviewed by source. One concrete gap found:
  mobile vertex attribute format/stride validation. No runtime validation.
- **G2 lifecycle:** Source review shows deliberate retirement/fence logic. Not
  runtime-tested; mobile present-fence paths depend on
  `VK_EXT_swapchain_maintenance1` availability.
- **G3 synchronization:** Source review found over-broad barriers in mobile's
  Vulkan 1.1 fallback and render-pass external dependencies. No hazard proof run.
- **G4 Validation Layer:** Not run.
- **G5 RenderDoc / AGI:** Not run.
- **G6 Platform regression:** Not run; no Android hardware or desktop runtime
  validation performed.

Android correctness and performance remain unverified.

---

## Post-fix verification

Fixes were applied for all 13 source findings:

- Mobile now defaults to asynchronous frames, folds the acquire semaphore wait
  into the frame/first explicit submit, and uses fences instead of per-frame
  `vkQueueWaitIdle` in the default path.
- Mobile's Vulkan 1.1 barrier fallback groups dependencies by identical
  stage/access pairs instead of cross-joining a whole batch; render-pass
  external dependencies were narrowed and the render-pass entry dependency is
  explicit.
- Mobile multi-draw uses the multi-draw path whenever the pipeline does not
  require `DrawIndex` or GPU storage writes.
- Mobile validates vertex attribute stride/location/range and selects
  device-local memory for device-only buffers, with mapped/upload/readback
  fallbacks for non-mapped memory.
- Mobile caches prototype render passes and uses fence waits rather than
  `vkQueueWaitIdle` for image transfers; the staging buffer is mapped explicitly
  where CPU access is required.
- Desktop suballocates buffer/image memory from reusable heaps, tracks buffer
  barriers per subrange, exposes `pipe_prewarm()` for load-time pipeline
  variants, and uses `VK_EXT_swapchain_maintenance1` present fences on swapchain
  release where available.

Checks run on this host (not Android):

- `make -C mobile syntax`: pass.
- `make -C mobile test`: pass.
- `make -C mobile smoke`: pass.
- `make`: pass; `make check` (desktop smoke, validation enabled): pass.
- `make shot`: pass.
- Desktop window run with `--validate 1`, including window resizes: no
  validation errors.
- Ad hoc mobile XCB frame loop with Vulkan 1.1 forced: pass, no
  synchronization-validation errors.
- Ad hoc mobile non-mapped device-buffer upload/copy/readback test with
  synchronization validation: pass.
- Mobile `run_async_upload.sh`: pass. Several older mobile regression scripts
  under `mobile/tests/` still compile against removed `begin_pass`/`PassDesc`
  API names and fail to build independently of these changes; Android hardware
  tests and RenderDoc/AGI were not run.
- `make -C mui syntax`: pass. Fixed the unrelated `-Werror=unused-function`
  guard around `shape_face_mono` in `mui_text.c`; `make -C mui test` now compiles
  and runs, but still fails at runtime with pre-existing MUI/mobile issues (a
  sampled-image layout validation error and a `paint_builds` assertion),
  reproduced against unmodified `HEAD` mobile source.
