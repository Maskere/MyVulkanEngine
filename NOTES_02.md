# Project Notes — Vulkan Gradient + 3D Scene

## Stack

| Component | Choice |
|-----------|--------|
| API | Vulkan 1.3 (dynamic rendering, sync2) |
| Window | SDL2 |
| GPU allocation | VMA (Vulkan Memory Allocator) |
| Init helper | Vulkan Bootstrap (`vkb`) |
| Math | GLM (right-handed, `GLM_FORCE_DEPTH_ZERO_TO_ONE`) |
| ECS | EnTT |
| UI overlay | Dear ImGui (SDL2 + Vulkan backends) |
| Shaders | GLSL → SPIR-V (`glslc`) |
| Platform | Windows |

---

## Architecture

```
VulkanEngine (singleton)
├── _instance / _device / _surface
├── _swapchain + _swapchainImages / _swapchainImageViews
├── _drawImage          ← offscreen R16G16B16A16 (scene target)
├── _sceneDepthImage    ← D24_UNORM_S8_UINT
├── _frames[2]          ← double-buffered (pool, cmd buffer, semaphores, fence, DeletionQueue)
├── _immCommandBuffer   ← immediate-mode submit (one-shot GPU ops)
├── _reg (entt::registry)
│   ├── Transform { position, rotation, scale }
│   ├── Mesh      { vertexBuffer, indexBuffer, indexCount }
│   └── Material  { pipeline, descSet }
├── Pipelines
│   ├── _gradientPipeline  (compute → _drawImage)
│   └── _scenePipeline     (graphics → _drawImage, depth → _sceneDepthImage)
├── _imguiRenderPass       (render pass targeting swapchain, B8G8R8A8)
└── Descriptors
    ├── _drawImageDescriptors   (storage image, compute)
    └── _sceneDescriptorSet    (uniform buffer: view, proj, cameraPos)
```

### Frame flow (`draw()`)

1. Wait fence → flush DeletionQueue → reset fence
2. Acquire swapchain image
3. Begin command buffer
4. **`draw_scene(cmd)`** — sets viewport/scissor, updates uniforms, `vkCmdBeginRendering` → ECS system draws all cubes →
`vkCmdEndRendering`
5. Transition `_drawImage` → `TRANSFER_SRC`
6. Transition swapchain → `TRANSFER_DST`
7. `vkCmdCopyImage` (_drawImage → swapchain)
8. Transition swapchain → `COLOR_ATTACHMENT_OPTIMAL`
9. **`draw_imgui(cmd, idx)`** — `vkCmdBeginRenderPass` (ImGui render pass) → ImGui draw → `vkCmdEndRenderPass`
10. Transition swapchain → `PRESENT_SRC_KHR`
11. End command buffer
12. Submit (wait swapchain semaphore, signal render semaphore, fence)
13. Present

---

## Key design decisions

- **DeletionQueue** — flat array of `{type, handle, handle2}` records flushed in reverse order each frame. Replaces `std::function`
lambdas. `static_assert(sizeof == 24)`.
- **Offscreen render target** — scene renders into `_drawImage` (float), then blits to swapchain. Decouples scene from ImGui.
- **Dynamic rendering** — no render pass for the 3D scene. Viewport/scissor set as dynamic state.
- **ImGui uses a classic render pass** — because ImGui's Vulkan backend doesn't support dynamic rendering in the version used.
Render pass targets swapchain format `B8G8R8A8_UNORM`.
- **ECS-driven draw** — `ecs::render()` iterates `Mesh` view, binds pipeline + descriptor set + vertex/index buffers per entity.
- **Immediate submit** — `_immCommandBuffer` + `_immFence` for one-shot GPU operations (e.g. clearing the image at startup).

---

## Shaders

| File | Entry | Purpose |
|------|-------|---------|
| `shaders/gradient.comp` | `main` | Writes a vertical gradient into the storage image |
| `shaders/scene.vert` | `main` | MVP transform (view·proj from uniform, model from push constant) |
| `shaders/scene.frag` | `main` | Simple flat color (or normal-based lighting) |

### Vertex layout

```
location 0: vec3 pos   (R32G32B32_SFLOAT)
location 1: vec3 nrm   (R32G32B32_SFLOAT)
```

### Uniform buffer (`SceneUniforms`)

```
mat4  view
mat4  proj
vec3  cameraPos
```

Model matrix is passed as a **push constant** (16 × 4 = 64 bytes) per entity.

---

## Resource ownership / cleanup

| Resource | Owned by | Destroyed by |
|----------|----------|--------------|
| Swapchain + images + views | Engine | `destroy_swapchain()` |
| `_drawImage`, `_sceneDepthImage` | Engine | `_mainDeletionQueue` |
| Vertex / index / uniform buffers | Scene | `_mainDeletionQueue` |
| Descriptor pools + layouts | Scene + global | `_mainDeletionQueue` |
| Pipelines + layouts | Scene + gradient | `_mainDeletionQueue` |
| Per-frame: pool, cmd, semaphores, fence | `_frames[i]` | `cleanup()` + per-frame `_deletionQueue` |
| ImGui pool, render pass, framebuffers | Engine | `_mainDeletionQueue` |
| VMA allocator | Engine | `cleanup()` (after all queues flushed) |
| Instance, device, surface | Engine | `cleanup()` |

---

## Bugs fixed (log)

| # | Symptom | Root cause | Fix |
|---|---------|-----------|-----|
| 1 | `Hello` instead of `Hello world` | `fmt::print` interpreted `"o"` as `{}` format specifier | Escape braces or use `std::cout`
|
| 2 | `SDL_Vulkan_GetInstanceExtensions` → `-1` | SDL video subsystem not initialised; window not Vulkan-capable |
`SDL_Init(SDL_INIT_VIDEO)` + `SDL_WINDOW_VULKAN` flag before window creation |
| 3 | Swapchain creation: `INCOMPATIBLE` | Missing `VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT` on swapchain images | Added usage flag to
`add_image_usage_flags` |
| 4 | ImGui pipeline creation failed (error 2) | ImGui created its own render pass with a *dummy* `D24_UNORM_S8_UINT` depth format
in the color attachment slot | Use our pre-built render pass (format = `B8G8R8A8_UNORM`); pass `ii.RenderPass = _imguiRenderPass`;
remove `UseDynamicRendering` |
| 5 | Cubes render inside-out (back faces visible) | Winding mismatch: viewport Y-flip reverses apparent winding relative to the
pipeline's `frontFace` setting | Set `rs.frontFace = VK_FRONT_FACE_CW` (or ensure consistent CW winding in vertex data) |

---

## Open items / TODOs

- [ ] Confirm winding convention is consistent across all imported meshes (Blender exports CCW; we're using CW)
- [ ] Add proper camera controls (WASD + mouse look) wired into `_cameraPos`, `_yaw`, `_pitch`
- [ ] Per-entity model matrix update in `ecs::update_transforms` (currently identity)
- [ ] Multiple materials / descriptor sets per entity
- [ ] Frustum culling in `ecs::render`
- [ ] Triangle strip topology option (saves 2 indices per quad)
- [ ] MSAA for the offscreen target
- [ ] Tone-mapping / sRGB output when blitting to swapchain
- [ ] `DeletionQueue` growth: currently `emplace_back` per slot; consider `reserve()` at init
- [ ] Validation
