# VulkanEngine — NOTES

## Project Layout

```
src/
  vk_engine.h          — engine class, all members public
  vk_engine.cpp        — impl (VMA_IMPLEMENTATION defined here)
  vk_types.h           — AllocatedImage, VK_CHECK, glm includes
  vk_descriptors.h     — DescriptorAllocator, DescriptorLayoutBuilder
  vk_pipelines.h       — pipeline helpers
  vk_initializers.h    — vkinit:: helpers (image_create_info, attachment_info, etc.)
  vk_utils.h           — vkutil:: (transition_image, copy_image_to_image, load_shader_module, etc.)
  vk_imgui.cpp         — ImGui init/draw (dynamic rendering)
shaders/
  gradient.comp        — compute shader (original background)
  scene.vert(.spv)     — 3D vertex shader
  scene.frag(.spv)     — 3D fragment shader
third_party/
  VMA, ImGui, SDL, glm
```

## Key Types

### `AllocatedImage` (vk_types.h)
```cpp
struct AllocatedImage {
    VkImage       image;
    VkImageView   imageView;
    VmaAllocation allocation;
    VkExtent3D    imageExtent;
    VkFormat      imageFormat;
};
```

### `DescriptorAllocator` (vk_descriptors.h)
```cpp
void init_pool(VkDevice, uint32_t maxSets, std::span<PoolSizeRatio>);
VkDescriptorSet allocate(VkDevice, VkDescriptorSetLayout);
void destroy_pool(VkDevice);
void clear_descriptors(VkDevice);
// PoolSizeRatio = { VkDescriptorType type, float ratio }
```

### `DescriptorLayoutBuilder`
```cpp
void add_binding(uint32_t binding, VkDescriptorType type);
void clear();
VkDescriptorSetLayout build(VkDevice, VkShaderStageFlags, void* pNext = nullptr, flags = 0);
```

### `DeletionQueue`
- `std::deque<std::function<void()>>`
- `flush()` runs in **reverse** push order (LIFO) — last pushed runs first
- Per-frame queue in `FrameData`, plus a `_mainDeletetionQueue` for engine-lifetime resources

### `FrameData`
```cpp
struct FrameData {
    VkCommandPool   _commandPool;
    VkCommandBuffer _mainCommandBuffer;
    VkSemaphore     _swapchainSemaphore, _renderSemaphore;
    VkFence         _renderFence;
    DeletionQueue   _deletionQueue;
};
// FRAME_OVERLAP = 2
```

## Vulkan Setup

- **API**: Vulkan 1.3
- **Device features enabled**: `dynamicRendering`, `synchronization2`
- **Swapchain**: `VK_PRESENT_MODE_FIFO_KHR`
- **Offscreen target**: `AllocatedImage _drawImage`, `R16G16B16A16_SFLOAT`, usage =
TRANSFER_SRC|TRANSFER_DST|STORAGE|COLOR_ATTACHMENT
- **Depth target**: `AllocatedImage _sceneDepthImage`, `D24_UNORM_S8_UINT`, usage = DEPTH_STENCIL_ATTACHMENT
- **Blit flow**: offscreen → `vkCmdCopyImage` → swapchain → ImGui on top
- **Immediate submit**: `_immCommandBuffer` + `_immCommandPool` + `_immFence` for one-off uploads

## 3D Scene Architecture (added)

### Render flow per frame
```
wait fence → acquire swapchain → begin cmd buffer
  → vkCmdBeginRendering (color=_drawImage, depth=_sceneDepthImage, both CLEAR)
    → vkCmdSetViewport / vkCmdSetScissor (dynamic state)
    → vkCmdBindPipeline (graphics)
    → vkCmdBindVertexBuffers / vkCmdBindIndexBuffer
    → vkCmdBindDescriptorSets (uniform buffer)
    → vkCmdDrawIndexed
  → vkCmdEndRendering
  → transition _drawImage COLOR_ATTACHMENT → TRANSFER_SRC
  → transition swapchain UNDEFINED → TRANSFER_DST
  → vkCmdCopyImage (_drawImage → swapchain)
  → transition swapchain → COLOR_ATTACHMENT
  → draw_imgui (separate dynamic rendering pass)
  → transition swapchain → PRESENT_SRC
  → end cmd buffer → submit → present
```

### SceneVertex
```cpp
struct SceneVertex { glm::vec3 pos; glm::vec3 nrm; };  // 24 bytes
```

### SceneUniforms (binding 0, VERTEX + FRAGMENT)
```cpp
struct SceneUniforms {
    glm::mat4 model;
    glm::mat4 view;
    glm::mat4 proj;
    glm::vec3 cameraPos;
};  // 208 bytes, updated per-frame via vkCmdUpdateBuffer
```

### Pipeline dynamic states
```cpp
VkPipelineDynamicStateCreateInfo dyn{};
dyn.dynamicStateCount = 2;
dyn.pDynamicStates = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
// gpci.pDynamicState = &dyn;
// viewport/scissor set per-frame with vkCmdSetViewport / vkCmdSetScissor
```

### Cube geometry
- 24 vertices (4 per face × 6 faces), 36 uint32 indices
- Static data in anonymous namespace, uploaded once via `vmaMapMemory`

## VMA API — Important (this version)

This VMA build uses the **classic** API, not the combined-struct API:

```cpp
// Buffer creation — TWO separate structs:
VkBufferCreateInfo bci{};
bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
bci.size  = size;
bci.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT; // etc.

VmaAllocationCreateInfo aci{};
aci.usage = VMA_MEMORY_USAGE_CPU_TO_GPU; // or GPU_ONLY

vmaCreateBuffer(allocator, &bci, &aci, &buffer, &allocation, nullptr);

// Map / Unmap — NO offset/size args:
vmaMapMemory(allocator, allocation, &data);       // 3 args
vmaUnmapMemory(allocator, allocation);            // 2 args

// Image creation — also two structs:
VkImageCreateInfo ici{};  // format, extent, usage, etc.
VmaAllocationCreateInfo aaci{};  // usage = VMA_MEMORY_USAGE_GPU_ONLY
vmaCreateImage(allocator, &ici, &aaci, &image, &allocation, nullptr);
```

**Do NOT use** `VmaVulkanBufferCreateInfo` — it does not exist in this build.

## Gotchas / Fixes Hit

| Issue | Fix |
|---|---|
| GLSL `out`/`in` vars missing `layout(location=N)` | SPIR-V requires location on **every** user I/O, not just vertex attrs |
| `vp.viewport = VK_DYNAMIC_STATE_VIEWPORT` | No such member. Use `VkPipelineDynamicStateCreateInfo` + `gpci.pDynamicState` |
| `VmaVulkanBufferCreateInfo` not found | Use `VkBufferCreateInfo` + `VmaAllocationCreateInfo` separately |
| `vmaMapMemory` 4 args | This VMA takes 3: `(allocator, allocation, &data)` |
| `vmaUnmapMemory` 3 args | This VMA takes 2: `(allocator, allocation)` |
| `_sceneDesciptorLayout` / `_sceneDesciptorSet` | Typos — missing 'r'. Fixed to `_sceneDescriptorLayout` / `_sceneDescriptorSet` |
| `_indexCounter` | Renamed to `_indexCount` |
| `gcpi` | Typo for `gpci` |
| `u.cameraPos = _cameraPos` type mismatch | `SceneUniforms::cameraPos` was `glm::mat4`, changed to `glm::vec3` |
| Shader load failure silently continues | `if (!vkutil::load_shader_module(...)) { abort(); }` — don't proceed with null handle |

## `vkinit` Helpers Used

```
vkinit::image_create_info(format, usage, extent)
vkinit::imageview_create_info(format, image, aspect)
vkinit::command_pool_create_info(family, flags)
vkinit::command_buffer_allocate_info(pool, count)
vkinit::fence_create_info(flags)
vkinit::semaphore_create_info(flags)
vkinit::command_buffer_begin_info(flags)
vkinit::semaphore_submit_info(stage, semaphore)
vkinit::command_buffer_submit_info(cmd)
vkinit::submit_info(cmd, signal, wait)
vkinit::attachment_info(view, clearValue_or_nullptr, layout)
vkinit::rendering_info(extent, colorAttach, depthAttach_or_nullptr)
```

## `vkutil` Helpers Used

```
vkutil::transition_image(cmd, image, oldLayout, newLayout)
vkutil::copy_image_to_image(cmd, src, dst, srcExtent, dstExtent)
vkutil::load_shader_module(path, device, &module) → bool
vkutil::check_device_extension_support(gpu, name) → bool
```

## Shader Compilation

```bash
glslangValidator -V shaders/scene.vert -o shaders/scene.vert.spv
glslangValidator -V shaders/scene.frag -o shaders/scene.frag.spv
# or: glslc -O shaders/scene.vert -o shaders/scene.vert.spv
```

## TODO / Next Steps

- [ ] Camera orbit (mouse drag + scroll zoom → update `_cameraPos`, `_view`)
- [ ] Multiple objects (ground plane, second cube) — draw loop with per-object model matrix
- [ ] Model loading (Assimp) — extract mesh into `SceneVertex` format
- [ ] PBR / Cook-Torrance BRDF in fragment shader
- [ ] Tone-mapping pass (HDR `R16G16B16A16_SFLOAT` → LDR) before blit
- [ ] Shadow mapping (depth-only offscreen pass from light POV)
- [ ] `resize()` method — recreate offscreen + depth targets, update viewport
- [ ] Batch `DeletionQueue` → store raw handles in vectors, loop-destroy (see header TODO)
- [ ] `VK_CHECK` on `vkAcquireNextImageKHR` / `vkQueuePresentKHR` (currently unchecked)
- [ ] Consider `VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE` instead of hardcoded `CPU_TO_GPU` for perf
```
