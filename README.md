Following the official vkguide

Current progression:
2.4 - Setting up IMGUI

highlights:
make sure to change to the swapchain creation to support dynamic rendering and required color format
# Blender FBX import

The model importer accepts `.fbx`, `.gltf`, and `.glb` files. FBX support uses
the Autodesk FBX SDK and is enabled when CMake is configured with
`FBXSDK_ROOT` pointing to the installed SDK directory. For example:

```powershell
cmake -S . -B build_fbx -G "Visual Studio 17 2022" -A x64 `
  -DFBXSDK_ROOT="C:/Program Files/Autodesk/FBX/FBX SDK/2020.3.11"
cmake --build build_fbx --config Release --target engine
```

The SDK provides MSVC libraries, so configure this build with Visual Studio
rather than the project's existing MinGW build directory. The FBX SDK runtime
DLL is copied beside the built executable automatically. The engine executable
is placed at `build_fbx/bin/Release/engine.exe`.
Without the SDK, `.gltf` and `.glb` remain available and attempting `.fbx`
returns a setup message. In Blender, export via **File > Export > FBX**, then
enter the resulting file path in the engine's **Import 3D Model** window.
Current FBX import covers static triangle geometry, vertex normals, UVs, and
diffuse material colors; it converts FBX scene units to meters and does not
import animation or texture images.
