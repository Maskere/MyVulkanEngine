### 1. **SDL (Simple DirectMedia Layer)**
**SDL** is a cross-platform library designed to make it easier to develop multimedia applications such as games and video players.
It provides functionality for handling input, graphics, sound, and networking. In the context of a Vulkan graphics engine:

- **Initialization**: SDL is initialized to handle video functionalities.
- **Window Creation**: SDL creates a window where the Vulkan application will render its graphics.

```cpp
SDL_Init(SDL_INIT_VIDEO);
SDL_WindowFlags window_flags = (SDL_WindowFlags)(SDL_WINDOW_VULKAN);
_window = SDL_CreateWindow(
    "3D viewerr",
    SDL_WINDOWPOS_UNDEFINED,
    SDL_WINDOWPOS_UNDEFINED,
    _windowExtent.width,
    _windowExtent.height,
    window_flags
);
```

### 2. **Vulkan Instance**
The **Vulkan instance** is the starting point for any Vulkan application. It represents an application’s connection to the Vulkan
library and allows the application to select physical devices and enumerate available extensions and layers.

- **Creation**: An instance is created with the desired application and engine names, and it requests the necessary Vulkan
extensions and validation layers.
- **Surface Creation**: A Vulkan surface is created from the SDL window to facilitate communication between SDL and Vulkan.

```cpp
vkb::InstanceBuilder builder;
auto inst_ret = builder.set_app_name("Example Vulkan Application")
    .request_validation_layers(bUseValidationLayers)
    .use_default_debug_messenger()
    .require_api_version(1, 3, 0)
    .build();
vkb::Instance vkb_inst = inst_ret.value();
_instance = vkb_inst.instance;
_debug_messenger = vkb_inst.debug_messenger;
SDL_Vulkan_CreateSurface(_window, _instance, &_surface);
```

### 3. **Swapchain**
The **swapchain** is a collection of images that are used for rendering and presenting graphics to the screen. It is essential for
managing the backbuffer images that are rendered off-screen and then swapped with the front buffer to display the rendered image.

- **Creation**: A swapchain is created with the desired format, present mode, and extent (width and height). It is associated with
the Vulkan surface.
- **ImageView Creation**: Image views are created for each image in the swapchain, which are required for rendering.

```cpp
void VulkanEngine::create_swapchain(uint32_t width, uint32_t height) {
    vkb::SwapchainBuilder SwapchainBuilder {_chosenGPU, _device, _surface};
    vkb::Swapchain vkbSwapchain = SwapchainBuilder
        .set_desired_format(VkSurfaceFormatKHR{ .format = VK_FORMAT_B8G8R8A8_UNORM, .colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR
})
        .set_desired_present_mode(VK_PRESENT_MODE_FIFO_KHR)
        .set_desired_extent(width, height)
        .add_image_usage_flags(VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)
        .build()
        .value();
    // ... swapchain extent, images, and image views initialization ...
}
```

### 4. **Command Buffers**
**Command buffers** are used to record commands that Vulkan will execute. They are essential for rendering and managing GPU
operations.

- **Command Pool Creation**: Command pools are created to manage command buffer allocation and deallocation.
- **Command Buffer Allocation**: Command buffers are allocated from command pools. Immediate command buffers are used for quick
one-time submissions, while per-frame command buffers are used for regular rendering.

```cpp
void VulkanEngine::init_commands() {
    VkCommandPoolCreateInfo commandPoolInfo = vkinit::command_pool_create_info(_graphicsQueueFamily,
VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT);
    VK_CHECK(vkCreateCommandPool(_device, &commandPoolInfo, nullptr, &_immCommandPool));
    // ... immediate command buffer allocation ...
    for(int i = 0; i < FRAME_OVERLAP; i++) {
        // ... per-frame command pool and command buffer allocation ...
    }
}
```

### 5. **Synchronization Primitives**
**Synchronization primitives** like **semaphores** and **fences** are used to manage dependencies between GPU operations and to
ensure proper ordering of operations.

- **Semaphore and Fence Creation**: Semaphores and fences are created to synchronize between different stages of rendering, such as
swapchain image acquisition and presentation.

```cpp
void VulkanEngine::init_sync_structures() {
    VkFenceCreateInfo fenceCreateInfo = vkinit::fence_create_info(VK_FENCE_CREATE_SIGNALED_BIT);
    VkSemaphoreCreateInfo semaphoreCreateInfo = vkinit::semaphore_create_info();
    for(int i = 0; i < FRAME_OVERLAP; i++) {
        VK_CHECK(vkCreateFence(_device, &fenceCreateInfo, nullptr, &_frames[i]._renderFence));
        VK_CHECK(vkCreateSemaphore(_device, &semaphoreCreateInfo, nullptr, &_frames[i]._swapchainSemaphore));
    }
    // ... immediate fence creation ...
}
```

### 6. **Descriptors**
**Descriptors** are used to describe resources (like buffers and images) that are accessed by shaders. They are part of descriptor
sets, which are bound to pipelines during rendering.

- **Descriptor Pool Creation**: Descriptor pools are created to manage the allocation of descriptor sets.
- **Descriptor Set Layout Creation**: Descriptor set layouts define the types and numbers of resources that a descriptor set will
manage.
- **Descriptor Set Allocation**: Descriptor sets are allocated from descriptor pools and updated with resource bindings.

```cpp
void VulkanEngine::init_descriptors() {
    std::vector<DescriptorAllocator::PoolSizeRatio> sizes = {
        { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1 }
    };
    globalDescriptorAllocator.init_pool(_device, 10, sizes);
    // ... descriptor set layout and descriptor set creation ...
}
```

### 7. **Pipelines**
**Pipelines** are collections of state and resources used to perform rendering operations. They include shaders, input assembly
state, rasterization state, and more.

- **Pipeline Layout Creation**: Pipeline layouts define the descriptor set layouts and push constant ranges used by pipelines.
- **Shader Module Loading**: Shader modules are loaded from SPIR-V files.
- **Pipeline Creation**: Pipelines are created using the loaded shader modules and pipeline layouts.

```cpp
void VulkanEngine::init_pipelines() {
    init_background_pipelines();
    // ... other pipeline initializations ...
}

void VulkanEngine::init_background_pipelines() {
    VkPipelineLayoutCreateInfo computeLayout{};
    computeLayout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    computeLayout.pNext = nullptr;
    computeLayout.pSetLayouts = &_drawImageDescriptorLayout;
    computeLayout.setLayoutCount = 1;
    VK_CHECK(vkCreatePipelineLayout(_device, &computeLayout, nullptr, &_gradientPipelineLayout));
    // ... compute shader module loading and pipeline creation ...
}
```

### 8. **ImGui (Immediate Mode GUI)**
**ImGui** is a popular library for creating simple and efficient GUIs in applications. It is often used in Vulkan applications for
debugging and user interfaces.

- **Initialization**: ImGui is initialized to work with Vulkan, including creating necessary descriptor pools and render passes.

```cpp
void VulkanEngine::init_imgui() {
    VkDescriptorPoolSize pool_sizes[] = {
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1000 },
        // ... other descriptor types ...
    };
    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = 1000;
    pool_info.poolSizeCount = (uint32_t)std::size(pool_sizes);
    pool_info.pPoolSizes = pool_sizes;
    pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    VkDescriptorPool imguiPool;
    VK_CHECK(vkCreateDescriptorPool(_device, &pool_info, nullptr, &imguiPool));
    // ... ImGui initialization ...
}
```

### 9. **Scene Initialization**
**Scene initialization** involves setting up the resources and objects needed to render the scene, such as vertex and index buffers,
uniform buffers, and images.

- **Resource Creation**: Resources like vertex and index buffers, uniform buffers, and images are created and initialized.
- **Descriptor Set Update**: Descriptor sets are updated with the created resources.
- **Pipeline and Material Creation**: Pipelines and materials are created for rendering the scene.

```cpp
void VulkanEngine::init_scene() {
    // ... vertex buffer, index buffer, and uniform buffer creation ...
    // ... descriptor set update ...
    // ... pipeline and material creation ...
}
```

### 10. **Render Loop**
The **render loop** is the main loop of the application where it handles events, updates the scene, and renders the scene to the
screen.

- **Event Handling**: SDL events like window resizing and quitting are handled.
- **Input Handling**: User input is processed to update the scene state.
- **Drawing Commands**: Drawing commands are recorded into command buffers and submitted for execution.
- **Presentation**: The rendered swapchain image is presented to the screen.

```cpp
void VulkanEngine::run() {
    SDL_Event e;
    bool bQuit = false;
    auto lastTime = std::chrono::steady_clock::now();
    while(!bQuit) {
        // ... event handling, input handling, drawing commands, and presentation ...
    }
}
```

### 11. **Cleanup**
**Cleanup** involves destroying all Vulkan resources to free up memory and other system resources.

- **Resource Destruction**: All Vulkan resources like command buffers, semaphores, fences, descriptor sets, and the Vulkan instance
are destroyed.

```cpp
void VulkanEngine::cleanup() {
    vkDeviceWaitIdle(_device);
    // ... ImGui shutdown ...
    // ... resource destruction ...
}
```

### Summary of Components
- **SDL**: Handles window creation and input.
- **Vulkan Instance**: Represents the application's connection to Vulkan.
- **Swapchain**: Manages images used for rendering and presenting.
- **Command Buffers**: Record and execute rendering commands.
- **Synchronization Primitives**: Manage dependencies between GPU operations.
- **Descriptors**: Describe resources accessed by shaders.
- **Pipelines**: Define rendering state and resources.
- **ImGui**: Provides a simple GUI for debugging and user interfaces.
- **Scene Initialization**: Set up scene resources and pipelines.
- **Render Loop**: Main loop for handling events, updating the scene, and rendering.
- **Cleanup**: Destroy all Vulkan resources.

By understanding each component and its role, you can effectively set up and manage a Vulkan graphics engine.
