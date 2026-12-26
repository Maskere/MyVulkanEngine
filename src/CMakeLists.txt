
# Add source to this project's executable.
add_executable (engine 
  main.cpp
  vk_types.h
  vk_initializers.cpp
  vk_initializers.h
  vk_images.h
  vk_images.cpp 
  vk_descriptors.h
  vk_descriptors.cpp
  vk_pipelines.h
  vk_pipelines.cpp
  vk_engine.h
  vk_engine.cpp
  vk_loader.h
  vk_loader.cpp
  camera.cpp
  camera.h
  components.h
  model_importer.h
  model_importer.cpp
  systems.h
  systems.cpp
  scene.h
  scene.cpp
  collision_color_debug_listener.h
  script_system.h
  script_system.cpp
  player_controller.h
  gui.h
  gui.cpp
)

set_property(TARGET engine PROPERTY CXX_STANDARD 20)
target_compile_definitions(engine PUBLIC GLM_FORCE_DEPTH_ZERO_TO_ONE)
target_compile_definitions(engine PRIVATE 
SHADERS_PATH="${CMAKE_CURRENT_SOURCE_DIR}/shaders/"
ASSETS_PATH="${PROJECT_SOURCE_DIR}/assets/"
)
target_include_directories(
engine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(engine PUBLIC
vma
glm
Vulkan::Vulkan
fmt::fmt
stb_image
SDL2::SDL2
vkbootstrap
imgui
fastgltf::fastgltf
entt
)

# Optional Autodesk FBX SDK support. Install the SDK and configure with
# -DFBXSDK_ROOT="C:/Program Files/Autodesk/FBX/FBX SDK/2020.3.11".
if(FBXSDK_ROOT)
  find_path(FBXSDK_INCLUDE_DIR fbxsdk.h HINTS "${FBXSDK_ROOT}/include")
  find_library(FBXSDK_STATIC_LIBRARY_RELEASE NAMES libfbxsdk-md fbxsdk-md libfbxsdk-mt fbxsdk-mt
    HINTS "${FBXSDK_ROOT}/lib/x64/release" "${FBXSDK_ROOT}/lib/vs2022/x64/release"
          "${FBXSDK_ROOT}/lib/vs2019/x64/release" "${FBXSDK_ROOT}/lib")
  find_library(FBXSDK_STATIC_LIBRARY_DEBUG NAMES libfbxsdk-md fbxsdk-md libfbxsdk-mt fbxsdk-mt
    HINTS "${FBXSDK_ROOT}/lib/x64/debug" "${FBXSDK_ROOT}/lib/vs2022/x64/debug"
          "${FBXSDK_ROOT}/lib/vs2019/x64/debug" "${FBXSDK_ROOT}/lib")
  if(NOT FBXSDK_INCLUDE_DIR OR NOT FBXSDK_STATIC_LIBRARY_RELEASE)
    message(FATAL_ERROR "FBXSDK_ROOT must point to an Autodesk FBX SDK installation with headers and libraries.")
  endif()
  if(NOT FBXSDK_STATIC_LIBRARY_DEBUG)
    set(FBXSDK_STATIC_LIBRARY_DEBUG "${FBXSDK_STATIC_LIBRARY_RELEASE}")
  endif()
  target_include_directories(engine PRIVATE "${FBXSDK_INCLUDE_DIR}")
  target_link_libraries(engine PRIVATE optimized "${FBXSDK_STATIC_LIBRARY_RELEASE}"
                                       debug "${FBXSDK_STATIC_LIBRARY_DEBUG}")
  target_compile_definitions(engine PRIVATE VULKAN_ENGINE_HAS_FBX_SDK=1 NOMINMAX)
  if(WIN32)
    target_link_libraries(engine PRIVATE bcrypt)
    foreach(FBXSDK_DEPENDENCY libxml2-md zlib-md libxml2 zlib)
      find_library(FBXSDK_${FBXSDK_DEPENDENCY}_RELEASE NAMES ${FBXSDK_DEPENDENCY}
        HINTS "${FBXSDK_ROOT}/lib/x64/release" "${FBXSDK_ROOT}/lib/vs2022/x64/release"
              "${FBXSDK_ROOT}/lib/vs2019/x64/release")
      find_library(FBXSDK_${FBXSDK_DEPENDENCY}_DEBUG NAMES ${FBXSDK_DEPENDENCY}
        HINTS "${FBXSDK_ROOT}/lib/x64/debug" "${FBXSDK_ROOT}/lib/vs2022/x64/debug"
              "${FBXSDK_ROOT}/lib/vs2019/x64/debug")
      if(FBXSDK_${FBXSDK_DEPENDENCY}_RELEASE)
        if(NOT FBXSDK_${FBXSDK_DEPENDENCY}_DEBUG)
          set(FBXSDK_${FBXSDK_DEPENDENCY}_DEBUG "${FBXSDK_${FBXSDK_DEPENDENCY}_RELEASE}")
        endif()
        target_link_libraries(engine PRIVATE optimized "${FBXSDK_${FBXSDK_DEPENDENCY}_RELEASE}"
                                             debug "${FBXSDK_${FBXSDK_DEPENDENCY}_DEBUG}")
      endif()
    endforeach()
    set(FBXSDK_DLL_RELEASE "${FBXSDK_ROOT}/lib/x64/release/libfbxsdk.dll")
    set(FBXSDK_DLL_DEBUG "${FBXSDK_ROOT}/lib/x64/debug/libfbxsdk.dll")
    if(EXISTS "${FBXSDK_DLL_RELEASE}")
      if(NOT EXISTS "${FBXSDK_DLL_DEBUG}")
        set(FBXSDK_DLL_DEBUG "${FBXSDK_DLL_RELEASE}")
      endif()
      add_custom_command(TARGET engine POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "$<IF:$<CONFIG:Debug>,${FBXSDK_DLL_DEBUG},${FBXSDK_DLL_RELEASE}>"
          "$<TARGET_FILE_DIR:engine>")
    endif()
  endif()
endif()

target_precompile_headers(engine PUBLIC <optional> <vector> <memory> <string> <vector> <unordered_map> <glm/mat4x4.hpp>  <glm/vec4.hpp> <vulkan/vulkan.h>)

if(WIN32)
  add_custom_command(TARGET engine POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_RUNTIME_DLLS:engine> $<TARGET_FILE_DIR:engine>
    COMMAND_EXPAND_LISTS
    )
endif()
