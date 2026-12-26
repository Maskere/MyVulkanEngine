#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

// CPU-side representation of the static-mesh subset currently consumed by the
// renderer. A glTF primitive is kept separate because each primitive may use a
// different material.
struct ImportedVertex {
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec2 texCoord{0.0f};
};

struct ImportedMaterial {
    std::string name;
    std::array<float, 4> baseColor{1.0f, 1.0f, 1.0f, 1.0f};
    int baseColorTexture = -1;
};

struct ImportedPrimitive {
    std::string name;
    std::vector<ImportedVertex> vertices;
    std::vector<uint32_t> indices;
    uint32_t materialIndex = 0;
};

struct ImportedModel {
    std::vector<ImportedMaterial> materials;
    std::vector<ImportedPrimitive> primitives;
};

// Imports triangle primitives from .gltf/.glb. This first iteration imports
// geometry/material metadata; Vulkan resource creation is handled by the engine.
bool import_gltf_model(const std::filesystem::path& path, ImportedModel& outModel,
                       std::string& outError);

// FBX support is enabled when the Autodesk FBX SDK is configured at build time.
bool import_fbx_model(const std::filesystem::path& path, ImportedModel& outModel,
                      std::string& outError);

// Selects an importer from the file extension (.fbx, .gltf, or .glb).
bool import_model_file(const std::filesystem::path& path, ImportedModel& outModel,
                       std::string& outError);
