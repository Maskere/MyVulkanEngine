# Windows Desktop App for a Custom Vulkan Engine

## TL;DR

Use **SDL3** for window/input/event-loop + **Vulkan** for rendering. Build with **CMake + MSVC**. Set `WIN32_EXECUTABLE ON` for a
no-console `.exe`. Add an `.rc` for the icon and a `.manifest` for DPI awareness.

---

## Table of Contents

1. [Choosing a Windowing Layer](#1-choosing-a-windowing-layer)
2. [Prerequisites](#2-prerequisites)
3. [Project Layout](#3-project-layout)
4. [CMake](#4-cmake)
5. [Entry Point & Main Loop](#5-entry-point--main-loop)
6. [Vulkan Init via SDL3](#6-vulkan-init-via-sdl3)
7. [Icon & Version Resource](#7-icon--version-resource)
8. [DPI Manifest](#8-dpi-manifest)
9. [Build & Run](#9-build--run)
10. [Static vs Dynamic SDL3](#10-static-vs-dynamic-sdl3)
11. [Optional: Packaging](#11-optional-packaging)
12. [SDL3 vs SDL2 API Notes](#12-sdl3-vs-sdl2-api-notes)
13. [Common Pitfalls](#13-common-pitfalls)

---

## 1. Choosing a Windowing Layer

| Option | Language | Weight | Notes |
|---|---|---|---|
| **Raw Win32** | C/C++ | Zero deps | Full control, verbose (~400 lines boilerplate) |
| **GLFW** | C/C++ | Tiny | "Just a window + input", de-facto standard |
| **SDL 3** | C/C++ | Small | Audio, gamepad, clipboard if needed later |
| **winit** | Rust | Small | `winit` + `ash`/`vulkano`, safe event loop |
| **Qt** | C++ | Heavy | Rich UI alongside 3D viewport, ~50 MB runtime |
| **Dear ImGui** | C/C++ | Overlay | Debug HUD / profiler panel, pair with any of the above |

**Chosen: SDL 3** — already in the engine, gives window + input + Vulkan surface creation.

---

## 2. Prerequisites

- **MSVC Build Tools** — VS Installer → "Desktop development with C++"
- **Vulkan SDK** — <https://vulkan.lunarg.com/sdk> → gives `vulkan-1.lib`, `VkSurfaceKHR` Win32 backend
- **SDL 3 dev package** — one of:
  - **vcpkg**: `vcpkg install sdl3`
  - **Prebuilt zip**: <https://libsdl.org/release/SDL3-devel.zip>
  - **From source**: `cmake -DSDL_STATIC_LIBS=ON -DSDL_SHARED=ON`
- **CMake ≥ 3.25**

---

## 3. Project Layout

```
my-engine/
├── CMakeLists.txt
├── app/
│   ├── main.cpp          # wWinMain entry, SDL + Vulkan init, main loop
│   ├── app.rc            # icon + version string table
│   └── app.manifest      # Per-Monitor V2 DPI awareness
├── src/
│   ├── engine.h / engine.cpp
│   ├── renderer.h / renderer.cpp   # Vulkan device, swapchain, render pass
│   └── ...
└── third_party/
    └── (vma, glad, stb, ...)
```

---

## 4. CMake

```cmake
cmake_minimum_required(VERSION 3.25)
project(MyEngine LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---- deps ----
find_package(SDL3 REQUIRED)
find_package(Vulkan REQUIRED)

# ---- target ----
add_executable(my-engine
    app/main.cpp
    app/app.rc
    src/engine.cpp
    src/renderer.cpp
    # ...
)

target_link_libraries(my-engine PRIVATE
    SDL3::SDL3
    Vulkan::Vulkan
)

target_compile_definitions(my-engine PRIVATE
    UNICODE _UNICODE
)

# ---- Windows ----
if(WIN32)
    set_target_properties(my-engine PROPERTIES
        WIN32_EXECUTABLE ON
    )
    set_property(TARGET my-engine APPEND PROPERTY
        LINK_DEPENDS app/app.manifest
    )
endif()
```

> `WIN32_EXECUTABLE ON` → adds `/SUBSYSTEM:WINDOWS`, entry point becomes `wWinMain` (or `WinMain`), **no console window**.

---

## 5. Entry Point & Main Loop

```cpp
// app/main.cpp
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>
#include <cstdio>

#include "engine.h"

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int)
{
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        wprintf(L"SDL_Init failed: %ls\n", SDL_GetError());
        return 1;
    }
    SDL_Startup();

    SDL_Window* win = SDL_CreateWindow(
        L"My Engine",
        1280, 720,
        SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE
    );
    if (!win) {
        wprintf(L"CreateWindow failed: %ls\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    // Get Vulkan surface (see §6)
    VkInstance   instance;
    VkSurfaceKHR surface;
    if (!createInstanceAndSurface(win, instance, surface)) {
        wprintf(L"Vulkan init failed: %ls\n", SDL_GetError());
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }

    Engine engine;
    if (engine.init(instance, surface, win) != 0)
        return 1;

    // ---- main loop ----
    bool running = true;
    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
                case SDL_EVENT_QUIT:
                    running = false;
                    break;
                case SDL_EVENT_KEY_DOWN:
                    if (e.key.key == SDL_SCANCODE_ESCAPE)
                        running = false;
                    break;
                default:
                    break;
            }
            engine.handleEvent(e);
        }
        engine.frame();
    }

    engine.shutdown();
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
```

---

## 6. Vulkan Init via SDL3

```cpp
bool createInstanceAndSurface(
    SDL_Window* win,
    VkInstance& instance,
    VkSurfaceKHR& surface)
{
    // SDL3 gives you the required extension count + names
    char** exts = nullptr;
    uint32_t extCount = 0;
    SDL_Vulkan_GetInstanceExtensions(win, &extCount, nullptr);
    exts = new char*[extCount];
    SDL_Vulkan_GetInstanceExtensions(win, &extCount, exts);

    VkApplicationInfo appInfo{};
    appInfo.sType         = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "My Engine";
    appInfo.apiVersion     = VK_API_VERSION_1_3;

    VkInstanceCreateInfo ci{};
    ci.sType                   = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo        = &appInfo;
    ci.enabledExtensionCount   = extCount;
    ci.ppEnabledExtensionNames = exts;

    VkResult res = vkCreateInstance(&ci, nullptr, &instance);
    delete[] exts;
    if (res != VK_SUCCESS) return false;

    res = SDL_Vulkan_CreateSurface(win, instance, &surface);
    return res == VK_SUCCESS;
}
```

SDL3 handles the `VK_KHR_surface` + `VK_KHR_win32_surface` extension list for you. You then create the physical device, logical
device, swapchain, and render pass in your engine as usual.

---

## 7. Icon & Version Resource

`app/app.rc`:

```rc
#include <winver.h>

IDI_ICON1 ICON "myengine.ico"

VS_VERSION_INFO VERSIONINFO
FILEVERSION    1,0,0,0
PRODUCTVERSION 1,0,0,0
FILEOS 0x40004
BEGIN
  BEGIN
    VALUE "FileDescription", "My Engine"
    VALUE "ProductName",     "My Engine"
    VALUE "FileVersion",     "1.0.0.0"
    VALUE "LegalCopyright",  "© You"
  END
END
```

- Make the `.ico` with any image editor or [icotool](https://github.com/KhronosGroup/ICOTool).
- `rc.exe` (part of MSVC) compiles it into the `.exe` automatically via CMake.

---

## 8. DPI Manifest

`app/app.manifest`:

```xml
<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
  <application xmlns="urn:schemas-microsoft-com:asm.v3">
    <windowsSettings>
      <dpiAwareness
          xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">
        PerMonitorV2
      </dpiAwareness>
    </windowsSettings>
  </application>
</assembly>
```

- Tells Windows **before** the process starts that you handle scaling.
- SDL3 reads the DPI scale factor for window sizing; the manifest prevents the default "render at 96 dpi then bitmap-stretch" path.
- CMake links it via the `LINK_DEPENDS` property (see §4).

---

## 9. Build & Run

```bat
:: One-time: integrate vcpkg with CMake
vcpkg integrate install

:: Configure
cmake -B build ^
  -DCMAKE_TOOLCHAIN_FILE=%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake ^
  -DCMAKE_BUILD_TYPE=Release

:: Build
cmake --build build --config Release

:: Run — no console window
build\Release\my-engine.exe
```

If using the prebuilt SDL3 zip instead of vcpkg:

```bat
cmake -B build ^
  -DCMAKE_PREFIX_PATH=C:\dev\SDL3-devel-3.x.x ^
  -DCMAKE_BUILD_TYPE=Release
```

---

## 10. Static vs Dynamic SDL3

| | Dynamic (default) | Static |
|---|---|---|
| CMake target | `SDL3::SDL3` | `SDL3::SDL3-static` |
| Output | `my-engine.exe` + `SDL3.dll` | single `my-engine.exe` |
| Extra link deps | none | `dwmapi shell32 ole32` (usually) |
| Size | small exe + ~2 MB DLL | ~6 MB exe |

```cmake
# Static variant
target_link_libraries(my-engine PRIVATE
    SDL3::SDL3-static
    dwmapi shell32 ole32
    Vulkan::Vulkan
)
```

> vcpkg's CMake config usually resolves the transitive system libs for you; add them manually only if the linker complains.

---

## 11. Optional: Packaging

| Goal | Tool |
|---|---|
| Distributable folder (exe + DLLs) | Just copy `build/Release/` |
| Start-Menu shortcut + uninstaller | [Inno Setup](https://jrsoftware.org/isinfo.php) (free, `.iss` script) |
| Single self-contained exe | Static-link everything (see §10) |
| Auto-updates | Roll a tiny updater, or use MSIX / WinAppSDK packaging |

Minimal Inno Setup sketch:

```iss
[Files]
Source: "build\Release\my-engine.exe"; DestDir: "{app}"
Source: "build\Release\SDL3.dll";    DestDir: "{app}"   ; only if dynamic

[Icons]
Name: "{commonprograms}\My Engine"; Filename: "{app}\my-engine.exe"
```

---

## 12. SDL3 vs SDL2 API Notes

| What changed in SDL3 | SDL2 equivalent |
|---|---|
| `SDL_Init()` returns `bool` | returned `int` (0 on success) |
| `SDL_Startup()` / `SDL_Quit()` | single `SDL_Init` / `SDL_Quit` |
| Events: `SDL_EVENT_QUIT`, `SDL_EVENT_KEY_DOWN` | `SDL_QUIT`, `SDL_KEYDOWN` |
| `e.key.key` is `SDL_Scancode` | `e.key.keysym.sym` is `SDL_Keycode` |
| `SDL_Vulkan_GetInstanceExtensions` (note `Get` not `Get` — same name but signature cleaner) | same name |
| `SDL_Vulkan_CreateSurface` same | same |
| Window flags: `SDL_WINDOW_VULKAN` same | same |
| `SDL_GetError()` same | same |
| Property system replaces some `SDL_Get*` getters | — |

The Vulkan surface path is essentially unchanged between SDL2 and SDL3.

---

## 13. Common Pitfalls

| Pitfall | Fix |
|---|---|
| Console window flashes before the game window | Ensure `WIN32_EXECUTABLE ON` (CMake) or `/SUBSYSTEM:WINDOWS` (linker). Do **not**
use `main()`, use `wWinMain`. |
| Blurry / scaled window at 150 %+ DPI | Add the `app.manifest` with `PerMonitorV2`. Also call `SDL_SetWindowPosition` after resize
if needed. |
| `SDL3.dll` not found at runtime | Ship it next to the `.exe`, or static-link (§10). |
| Vulkan validation layers not showing up | Set `VK_LAYER_PATH` env var to the SDK's `layers` folder, and enable
`VK_EXT_debug_utils` or `VK_LAYER_KHRONOS_validation` in `VkInstanceCreateInfo`. |
| Swapchain recreation not triggered on resize | Listen for `SDL_EVENT_WINDOW_SIZE_CHANGED`, call `vkDestroySwapchain` → recreate.
SDL3 does **not** do this for you. |
| `wWinMain` not found | You need `#include <windows.h>` before any SDL include, or define `WIN32_LEAN_AND_MEAN` to reduce bloat.
CMake's `WIN32_EXECUTABLE` sets the entry point to `wWinMain` when `UNICODE` is defined. |
| Multiple monitors + window move | SDL3 handles the HWND move; your swapchain is bound to the surface which tracks the HWND. No
extra work unless you use per-monitor GPU scheduling. |
| MSVC `/W4` noise from SDL3 headers | `#pragma warning(push)` / `#pragma warning(pop)` around the `#include <SDL3/SDL.h>` line, or
add `/external:I` to the SDL3 include path in CMake. |

---

## Quick-Start Checklist

- [ ] `SDL_Init` + `SDL_CreateWindow(..., SDL_WINDOW_VULKAN, ...)`
- [ ] `SDL_Vulkan_GetInstanceExtensions` → `vkCreateInstance`
- [ ] `SDL_Vulkan_CreateSurface`
- [ ] Pick physical device, create logical device, swapchain, render pass, pipelines
- [ ] Main loop: `SDL_PollEvent` → `engine.frame()` → `vkQueuePresentKHR`
- [ ] `WIN32_EXECUTABLE ON` → no console
- [ ] `app.rc` → icon in taskbar
- [ ] `app.manifest` → Per-Monitor V2 DPI
- [ ] Resize handler destroys + recreates swapchain
- [ ] Build Release, copy `.exe` (+ `SDL3.dll` if dynamic), run

---

*Reference — generated from conversation on Windows + SDL3 + Vulkan desktop app setup.*
