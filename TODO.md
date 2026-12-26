# TODO.md

```markdown
# VulkanEngine — TODO

> Ordered by dependency. Check items off as they land.
> Each item: **what → why → done-when**.

## Phase 0 — Fix Latent Bugs (do first, ~30 min)

- [ ] **Index buffer usage flag**
  What: Change `bci.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT` → `VK_BUFFER_USAGE_INDEX_BUFFER_BIT` in the index-buffer block of
`init_scene()`.
  Why: Currently works by luck (driver is permissive). Will break on stricter drivers.
  Done-when: Index buffer created with correct usage flag; cube still renders.

- [ ] **Uniform buffer double-assignment**
  What: Remove the line `ubi.usage = VMA_MEMORY_USAGE_CPU_TO_GPU;` from the `VkBufferCreateInfo` block. Keep it only in
`VmaAllocationCreateInfo aci`.
  Why: Overwrites the valid `VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT` with an unrelated enum value.
  Done-when: `VkBufferCreateInfo.usage` is `VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT`; scene still renders.

- [ ] **`VK_CHECK` on `vkAcquireNextImageKHR` / `vkQueuePresentKHR`**
  What: Wrap both calls in `VK_CHECK`.
  Why: Currently unchecked; silent failure = black screen with no error.
  Done-when: Both calls go through `VK_CHECK`; timeout / no-space errors are visible.

- [ ] **Enable validation layers for one debug session**
  What: Set `bUseValidationLayers = true`, run, fix any warnings, set back to `false`.
  Why: Catch the index-buffer and other latent issues the driver is silently accepting.
  Done-when: Zero validation-layer warnings in the console.

---

## Phase 1 — DeletionQueue Rewrite (~1 hr)

- [ ] **Implement flat `DestroyRecord` ring** (see NOTES §9)
  What:
  - Define `enum class DestroyType`, `struct DestroyRecord` (16 bytes), `class DeletionQueue` with `push()` / `flush(VkDevice,
VmaAllocator)`.
  - Replace `std::deque<std::function<void()>>` in both `FrameData` and `VulkanEngine::_mainDeletionQueue`.
  - Update every `_mainDeletetionQueue.push_function([...])` call site to `_mainDeletionQueue.push(DestroyType::X, handle,
handle2)`.
  - Update every `_frames[i]._deletionQueue.flush()` call to pass `(_device, _allocator)`.
  - Update `cleanup()` to pass `(device, allocator)` to the main queue flush.
  Why: Eliminates all heap allocations from teardown; flush is a single sequential scan.
  Done-when:
  - `grep -r "std::function" src/` returns zero hits in engine code.
  - `grep -r "std::deque" src/` returns zero hits in engine code.
  - App starts, renders, and shuts down cleanly (no crash, no leak per `vmaCalculateStatistics`).
  - `sizeof(DestroyRecord)` is 16 (verified with `static_assert`).

- [ ] **Add `static_assert` on record size**
  What: `static_assert(sizeof(DestroyRecord) == 16, "cache-line alignment");`
  Why: Guarantees 2 records per 32-byte line; catches accidental padding changes.
  Done-when: Compile fails if struct grows beyond 16 bytes.

---

## Phase 2 — Camera Orbit (~1–2 hr)

- [ ] **Mouse-drag orbit + scroll zoom**
  What:
  - Track `_cameraOrbitYaw`, `_cameraOrbitPitch`, `_cameraDistance` (floats).
  - In the SDL event loop: `SDL_MOUSEBUTTONDOWN/DRAG` → update yaw/pitch; `SDL_MOUSEWHEEL` → update distance (clamped to [0.5,
20.0]).
  - In `draw()`, compute `_cameraPos` from spherical coords:
    ```cpp
    _cameraPos = {
        _cameraDistance * cosf(pitch) * sinf(yaw),
        _cameraDistance * sinf(pitch),
        _cameraDistance * cosf(pitch) * cosf(yaw)
    };
    ```
  - Remove the `sin(_frameNumber)` bob from `_model` (or keep it as a separate per-object anim).
  Why: Usable 3D view; prerequisite for all visual work.
  Done-when:
  - Left-drag rotates camera around origin.
  - Scroll wheel zooms in/out (smooth, clamped).
  - Cube remains centred in view at any zoom.

- [ ] **Optional: smooth interpolation (lerp)**
  What: Store target vs. current yaw/pitch/dist; lerp at 0.15 per frame in `draw()`.
  Why: Feels polished.
  Done-when: Camera moves smoothly, no snapping.

---

## Phase 3 — DrawBatch SoA + Per-Object UBO (~3 hr)

> **This is the main DoD refactor.** Prerequisite for multiple objects.

- [ ] **Define `DrawBatch` struct** (see NOTES §10)
  What:
  ```cpp
  struct DrawBatch {
      struct Entry { VkBuffer vbuf; VkBuffer ibuf; uint32_t idxCount; uint32_t vtxOffset; };
      std::vector<Entry> entries;
      std::vector<glm::mat4> models;  // CPU mirror
      VkDescriptorSet descSet;
      VkPipeline pipeline;
  };
  ```
  Why: SoA layout; one contiguous entry array; one descriptor set per batch.
  Done-when: Struct compiles; `sizeof(Entry)` is 24.

- [ ] **Create per-object UBO**
  What:
  - Allocate a `VkBuffer` of `maxObjects * sizeof(glm::mat4)` (start with 64 objects = 4096 bytes).
  - Usage: `VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT`.
  - `VmaAllocationCreateInfo.usage = VMA_MEMORY_USAGE_CPU_TO_GPU`.
  - Update `vkCmdUpdateBuffer` in `draw_scene()` to write `models.data()` of size `count * 64`.
  Why: One upload for all model matrices; GPU reads `perObject[i].model`.
  Done-when: UBO exists; descriptor set updated to bind it at binding 1.

- [ ] **Update descriptor set layout**
  What:
  - Binding 0: `VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER` (per-frame: view, proj, cameraPos).
  - Binding 1: `VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC` **or** `VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER` (per-object array).
  - If using dynamic: pass offset per draw call. If static: one buffer, shader indexes by `aObjIdx`.
  Why: Separates per-frame from per-object data.
  Done-when: Layout has 2 bindings; descriptor set written with both buffers.

- [ ] **Update vertex shader**
  What:
  - Add `layout(location=2) in uint aObjIdx;` (or derive from `gl_VertexIndex` if objects are concatenated into one buffer).
  - Add `layout(binding=1) uniform PerObjectArr { mat4 model; } perObject[];`
  - Replace `u.model * vec4(aPos,1)` with `perObject[aObjIdx].model * vec4(aPos,1)`.
  - Recompile: `glslangValidator -V shaders/scene.vert -o shaders/scene.vert.spv`
  Why: Each vertex knows which object's model matrix to use.
  Done-when: Shader compiles; cube still renders with correct rotation.

- [ ] **Update vertex format**
  What:
  - Add `uint32_t objIdx;` to `SceneVertex` (now 28 bytes → pad to 32).
  - OR: concatenate all geometry into one vertex buffer and compute `objIdx` from `gl_VertexIndex` ranges (avoids per-vertex
attribute).
  - Update `VkVertexInputAttributeDescription` array and `sizeof(SceneVertex)` in pipeline creation.
  Why: Shader needs to know which object each vertex belongs to.
  Done-when: Pipeline created with new format; cube renders.

- [ ] **Refactor `init_scene()` to build a `DrawBatch`**
  What:
  - Instead of `_vertexBuffer`, `_indexBuffer`, `_indexCount` as flat members, build a `DrawBatch` with one entry (the cube).
  - Store the per-object model matrix in `batch.models[0]`.
  - `draw_scene()` iterates `batch.entries` (currently 1 element).
  Why: The loop is already there; adding a second object is `entries.push_back(...)`.
  Done-when: Single cube renders identically; `batch.entries.size() == 1`.

- [ ] **Add a second object (ground plane or second cube)**
  What:
  - Define a quad (4 verts, 6 indices) or copy the cube at a different position.
  - Upload as a separate VMA buffer (or append to the existing vertex/index buffers and set `vtxOffset`).
  - `batch.entries.push_back({newVBuf, newIBuf, 6, 0});`
  - `batch.models.push_back(glm::mat4(1.0f));` // identity or translated
  - Update per-object UBO size if needed.
  Why: Proves the SoA path scales.
  Done-when: Two objects visible; camera orbit works; no z-fighting (check depth).

---

## Phase 4 — Resize Support (~1 hr)

- [ ] **`resize(uint32_t w, uint32_t h)` method**
  What:
  - `vkDeviceWaitIdle`.
  - Destroy old swapchain, offscreen `_drawImage`, `_sceneDepthImage`.
  - Recreate all three at new extent.
  - Recreate `_proj` matrix with new aspect ratio.
  - Recreate ImGui font texture if needed (usually not).
  Why: Window resize currently crashes / shows stale pixels.
  Done-when:
  - Resize window → scene re-renders at new resolution.
  - No GPU memory leak (`vmaCalculateStatistics` stable after 10 resizes).

- [ ] **Call `resize()` from SDL `WINDOWEVENT_SIZE_CHANGED`**
  What: In the event loop, on `SDL_WINDOWEVENT_SIZE_CHANGED`, call `resize(e.window.data1, e.window.data2)`.
  Why: Automatic.
  Done-when: Works end-to-end.

---

## Phase 5 — Shader Upgrades (~2–4 hr each)

- [ ] **PBR / Cook-Torrance in fragment shader**
  What:
  - Add `u.lightPos` (vec3), `u.lightColor` (vec3), `u.albedo` (vec3), `u.roughness` (float), `u.metallic` (float) to per-object UBO
or per-frame UBO.
  - Implement `DistributionGGX`, `GeometrySmith`, `FresnelSchlick`.
  - Add simple ambient (hemisphere or constant).
  Why: Flat normal-colour shading looks like a wireframe demo.
  Done-when: Cube shows specular highlight that moves with camera; roughness/metallic sliders in ImGui change appearance.

- [ ] **Tone-mapping pass (HDR → LDR)**
  What:
  - After the 3D scene pass, before the blit: dispatch a compute shader (or add to the blit) that applies Reinhard / ACES to
`_drawImage` (`R16G16B16A16_SFLOAT`).
  - OR: tone-map in the fragment shader and output to a separate LDR image, then blit that.
  Why: HDR buffer is 16-bit float; swapping it straight to 8-bit swapchain clips highlights.
  Done-when: Bright specular highlights roll off smoothly instead of clipping to white.

- [ ] **Shadow mapping (depth-only offscreen pass from light POV)**
  What:
  - Create `_shadowDepthImage` (`D32_SFLOAT`, same size as `_drawImage`).
  - New pipeline: vertex shader uses `lightView * lightProj * model`, fragment writes depth.
  - Record pass 1: `vkCmdBeginRendering` (depth = shadow) → draw all objects → end.
  - Pass 2: existing scene pass; fragment shader samples shadow map for shadow factor.
  - Add `VK_IMAGE_USAGE_SAMPLED_BIT` to shadow image; create a `VkSampler` (compare mode `LESS`).
  Why: Shadows are the single biggest visual upgrade.
  Done-when: Cube casts a shadow on the ground plane; shadow shape matches light direction.

---

## Phase 6 — Performance / Scale

- [ ] **`vkCmdDrawMultiIndexedIndirect` for 16+ objects**
  What:
  - Build a `VkDrawIndexedIndirectCommand` array (CPU→GPU, 20 bytes each).
  - Use `vkCmdDrawMultiIndexedIndirect` instead of the CPU loop.
  - Requires `VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT` on the command buffer.
  Why: CPU cost drops to O(1) per batch regardless of object count.
  Done-when: 100 objects render at the same CPU cost as 10.

- [ ] **Instancing (`vkCmdDrawIndexed` with `instanceCount > 1`)**
  What:
  - For repeated geometry (cubes, spheres): one vertex/index buffer, `instanceCount = N`, per-instance data in a UBO /
`push_constant`.
  Why: 1 draw call for N identical meshes.
  Done-when: 1000 cubes at 60 fps (single draw call).

- [ ] **`VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE` for vertex/index buffers**
  What: Change `aci.usage` from `CPU_TO_GPU` to `AUTO_PREFER_DEVICE` for geometry buffers (uploaded once, never read by CPU again).
  Why: Avoids reserving CPU-visible memory for GPU-resident data.
  Done-when: Buffers created; `vmaCalculateStatistics` shows them in device-local segment.

- [ ] **Batch `DeletionQueue` → raw handle vectors** (if Phase 1 ring is overkill for your use case)
  What: For the engine-lifetime queue only, store `std::vector<VkPipeline>`, `std::vector<VkBuffer>`, etc. and loop-destroy in
`cleanup()`.
  Why: Even simpler than the typed ring for the main queue; the per-frame ring (Phase 1) is the one that benefits from the typed
approach.
  Done-when: `cleanup()` is a flat list of `for (auto h : vec) vkDestroyX(...)`.

---

## Phase 7 — Content / Modularity

- [ ] **Model loading (Assimp or custom OBJ loader)**
  What:
  - Parse a `.obj` / `.gltf` file → extract position, normal, index arrays → pack into `SceneVertex` format.
  - Upload to a `DrawBatch` entry.
  - Support multiple sub-meshes (one `Entry` per sub-mesh).
  Why: Real geometry instead of a hardcoded cube.
  Done-when: Load a `.gltf` (e.g., Duck) via file path; renders with PBR shading.

- [ ] **File / path helpers**
  What: `vkutil::load_mesh("assets/models/duck.glb") → DrawBatch` (or a raw mesh struct that gets uploaded).
  Why: Keeps `init_scene()` clean.
  Done-when: One-liner to add a model to the scene.

- [ ] **Subsystem split** (see NOTES §15)
  What:
  - Extract `SwapchainMgr` (swapchain + offscreen + depth + blit + resize).
  - Extract `SceneManager` (batches + pipelines + per-object UBO + draw).
  - `VulkanEngine` becomes a thin coordinator (~100 lines).
  Why: Each subsystem is independently testable; adding a second render target (e.g., screen-space reflections) doesn't touch
swapchain code.
  Done-when: `vk_engine.cpp` < 400 lines; `swapchain_mgr.cpp` and `scene_mgr.cpp` exist.

---

## Phase 8 — Polish / Quality

- [ ] **ImGui scene controls**
  What: Sliders for light position, roughness, metallic, rotation speed; checkbox for shadows; combo for tone-map mode.
  Why: Quick iteration on shader work.
  Done-when: All shader parameters adjustable live.

- [ ] **FPS counter in ImGui overlay**
  What: Track `steady_clock` delta per frame; display as smoothed FPS.
  Why: Know when a change costs performance.
  Done-when: FPS visible top-left of window.

- [ ] **`vmaCalculateStatistics` debug print**
  What: In ImGui (debug panel), print VMA stats: total memory, allocation count, free/used per segment.
  Why: Catch leaks during development.
  Done-when: Stats visible; stable across 1000 frames.

- [ ] **CI / pre-commit shader compile**
  What: A Makefile target or script that compiles all `.vert`/`.frag`/`.comp` to `.spv` and fails on error.
  Why: Catch GLSL errors before runtime.
  Done-when: `make shaders` or `./scripts/compile_shaders.sh` exits non-zero on bad GLSL.

---

## Backlog / Ideas (no priority yet)

- [ ] Compute-shader particle system (SoA: `struct Particle { float3 pos; float3 vel; float life; }` in a SSBO, dispatch 64× per
frame)
- [ ] Screen-space reflections (second offscreen render + blur)
- [ ] GPU-driven culling (compute shader → visible list → `vkCmdDrawIndexedIndirect`)
- [ ] `VK_EXT_mesh_shader` for meshlet-based rendering (if you go high-poly)
- [ ] Multi-GPU / multi-queue (transfer queue for uploads, async)
- [ ] Profiling with `VK_EXT_validation_flags` + `vkCreatePerformanceQueryPool`
- [ ] MSAA (2× or 4×) on the offscreen target
- [ ] Anti-aliasing: TAA or FXAA post-process pass
```

---
