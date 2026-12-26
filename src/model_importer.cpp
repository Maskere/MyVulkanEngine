#include "model_importer.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <functional>
#include <unordered_map>
#include <unordered_set>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtx/quaternion.hpp>

#include <fastgltf/parser.hpp>
#include <fastgltf/tools.hpp>
#include <fastgltf/types.hpp>
#include <fastgltf/glm_element_traits.hpp>

#ifdef VULKAN_ENGINE_HAS_FBX_SDK
#include <fbxsdk.h>
#endif

namespace {
    struct MeshInstance {
        size_t meshIndex;
        glm::mat4 transform{1.0f};
    };

    glm::mat4 node_transform(const fastgltf::Node& node) {
        if (const auto* trs = std::get_if<fastgltf::Node::TRS>(&node.transform)) {
            const glm::vec3 translation(trs->translation[0], trs->translation[1], trs->translation[2]);
            const glm::quat rotation(trs->rotation[3], trs->rotation[0],
                                     trs->rotation[1], trs->rotation[2]);
            const glm::vec3 scale(trs->scale[0], trs->scale[1], trs->scale[2]);
            return glm::translate(glm::mat4(1.0f), translation) * glm::mat4_cast(rotation) *
                   glm::scale(glm::mat4(1.0f), scale);
        }

        glm::mat4 transform(1.0f);
        if (const auto* matrix = std::get_if<fastgltf::Node::TransformMatrix>(&node.transform)) {
            for (size_t column = 0; column < 4; ++column)
                for (size_t row = 0; row < 4; ++row)
                    transform[column][row] = static_cast<float>((*matrix)[column * 4 + row]);
        }
        return transform;
    }

    std::vector<MeshInstance> active_mesh_instances(const fastgltf::Asset& asset) {
        std::vector<MeshInstance> instances;
        if (asset.nodes.empty()) {
            for (size_t i = 0; i < asset.meshes.size(); ++i)
                instances.push_back({i, glm::mat4(1.0f)});
            return instances;
        }

        std::function<void(size_t, const glm::mat4&)> visitNode;
        visitNode = [&](size_t nodeIndex, const glm::mat4& parentTransform) {
            const auto& node = asset.nodes[nodeIndex];
            const glm::mat4 worldTransform = parentTransform * node_transform(node);
            if (node.meshIndex) instances.push_back({*node.meshIndex, worldTransform});
            for (size_t child : node.children) visitNode(child, worldTransform);
        };

        if (!asset.scenes.empty()) {
            const size_t sceneIndex = asset.defaultScene ? *asset.defaultScene : 0;
            if (sceneIndex < asset.scenes.size()) {
                for (size_t rootNode : asset.scenes[sceneIndex].nodeIndices)
                    visitNode(rootNode, glm::mat4(1.0f));
            }
        } else {
            std::unordered_set<size_t> childNodes;
            for (const auto& node : asset.nodes)
                for (size_t child : node.children) childNodes.insert(child);
            for (size_t i = 0; i < asset.nodes.size(); ++i)
                if (!childNodes.contains(i)) visitNode(i, glm::mat4(1.0f));
        }

        // Some mesh-only glTF files have no scene graph at all.
        if (instances.empty()) {
            for (size_t i = 0; i < asset.meshes.size(); ++i)
                instances.push_back({i, glm::mat4(1.0f)});
        }
        return instances;
    }

    template<class T>
    bool read_attribute(const fastgltf::Asset& asset, const fastgltf::Primitive& primitive,
                        std::string_view semantic, std::vector<T>& values) {
        const auto attribute = primitive.findAttribute(semantic);
        if (attribute == primitive.attributes.end()) return false;
        const auto& accessor = asset.accessors[attribute->second];
        values.reserve(accessor.count);
        fastgltf::iterateAccessor<T>(asset, accessor, [&](T value) { values.push_back(value); });
        return true;
    }
}

bool import_gltf_model(const std::filesystem::path& path, ImportedModel& outModel,
                       std::string& outError) {
    outModel = {};
    outError.clear();

    fastgltf::GltfDataBuffer data;
    if (!data.loadFromFile(path)) {
        outError = std::format("Could not read model file: {}", path.string());
        return false;
    }

    fastgltf::Parser parser;
    constexpr auto options = fastgltf::Options::LoadGLBBuffers |
                             fastgltf::Options::LoadExternalBuffers;
    auto parsed = fastgltf::determineGltfFileType(&data) == fastgltf::GltfType::glTF
        ? parser.loadGLTF(&data, path.parent_path(), options)
        : parser.loadBinaryGLTF(&data, path.parent_path(), options);
    if (parsed.error() != fastgltf::Error::None) {
        outError = std::format("Could not parse {}: {}", path.string(),
                               fastgltf::getErrorMessage(parsed.error()));
        return false;
    }
    auto& asset = parsed.get();

    outModel.materials.reserve(asset.materials.size() + 1);
    // glTF's implicit default material is white.
    outModel.materials.emplace_back();
    for (const auto& source : asset.materials) {
        ImportedMaterial material;
        material.name = source.name;
        material.baseColor = source.pbrData.baseColorFactor;
        if (source.pbrData.baseColorTexture) {
            material.baseColorTexture = static_cast<int>(source.pbrData.baseColorTexture->textureIndex);
        }
        outModel.materials.push_back(std::move(material));
    }

    for (const MeshInstance& instance : active_mesh_instances(asset)) {
        if (instance.meshIndex >= asset.meshes.size()) continue;
        const auto& sourceMesh = asset.meshes[instance.meshIndex];
        const glm::mat3 linearTransform(instance.transform);
        const float determinant = glm::determinant(linearTransform);
        const glm::mat3 normalTransform = std::abs(determinant) > 1.0e-8f
            ? glm::transpose(glm::inverse(linearTransform)) : linearTransform;
        for (const auto& sourcePrimitive : sourceMesh.primitives) {
            if (sourcePrimitive.type != fastgltf::PrimitiveType::Triangles) continue;

            std::vector<glm::vec3> positions, normals;
            std::vector<glm::vec2> texCoords;
            if (!read_attribute(asset, sourcePrimitive, "POSITION", positions) || positions.empty()) {
                outError = std::format("Mesh '{}' has a triangle primitive without POSITION data.",
                                       sourceMesh.name);
                outModel = {};
                return false;
            }
            read_attribute(asset, sourcePrimitive, "NORMAL", normals);
            read_attribute(asset, sourcePrimitive, "TEXCOORD_0", texCoords);

            ImportedPrimitive primitive;
            primitive.name = sourceMesh.name;
            primitive.vertices.resize(positions.size());
            for (size_t i = 0; i < positions.size(); ++i) {
                const glm::vec4 transformedPosition = instance.transform * glm::vec4(positions[i], 1.0f);
                primitive.vertices[i].position = glm::vec3(transformedPosition) /
                    (std::abs(transformedPosition.w) > 1.0e-8f ? transformedPosition.w : 1.0f);
                if (i < normals.size()) {
                    const glm::vec3 transformedNormal = normalTransform * normals[i];
                    if (glm::dot(transformedNormal, transformedNormal) > 1.0e-12f)
                        primitive.vertices[i].normal = glm::normalize(transformedNormal);
                }
                if (i < texCoords.size()) primitive.vertices[i].texCoord = texCoords[i];
            }

            if (sourcePrimitive.indicesAccessor) {
                const auto& accessor = asset.accessors[*sourcePrimitive.indicesAccessor];
                primitive.indices.reserve(accessor.count);
                fastgltf::iterateAccessor<uint32_t>(asset, accessor,
                    [&](uint32_t index) { primitive.indices.push_back(index); });
            } else {
                primitive.indices.resize(primitive.vertices.size());
                for (uint32_t i = 0; i < primitive.indices.size(); ++i) primitive.indices[i] = i;
            }
            if (primitive.indices.size() % 3 != 0 ||
                std::ranges::any_of(primitive.indices, [&](uint32_t i) { return i >= primitive.vertices.size(); })) {
                outError = std::format("Mesh '{}' has invalid triangle indices.", sourceMesh.name);
                outModel = {};
                return false;
            }
            if (determinant < 0.0f) {
                for (size_t i = 0; i < primitive.indices.size(); i += 3)
                    std::swap(primitive.indices[i + 1], primitive.indices[i + 2]);
            }

            if (sourcePrimitive.materialIndex)
                primitive.materialIndex = static_cast<uint32_t>(*sourcePrimitive.materialIndex + 1);
            outModel.primitives.push_back(std::move(primitive));
        }
    }

    if (outModel.primitives.empty()) {
        outError = std::format("No triangle meshes found in {}.", path.string());
        return false;
    }
    return true;
}

bool import_fbx_model(const std::filesystem::path& path, ImportedModel& outModel,
                      std::string& outError) {
    outModel = {};
    outError.clear();
#ifndef VULKAN_ENGINE_HAS_FBX_SDK
    outError = "FBX import requires the Autodesk FBX SDK. Set FBXSDK_ROOT when configuring CMake.";
    return false;
#else
    FbxManager* manager = FbxManager::Create();
    if (!manager) { outError = "Could not create the FBX SDK manager."; return false; }
    FbxIOSettings* ioSettings = FbxIOSettings::Create(manager, IOSROOT);
    manager->SetIOSettings(ioSettings);
    FbxImporter* importer = FbxImporter::Create(manager, "");
    FbxScene* scene = FbxScene::Create(manager, "ImportedScene");
    if (!importer->Initialize(path.string().c_str(), -1, manager->GetIOSettings()) ||
        !importer->Import(scene)) {
        outError = std::format("Could not read FBX '{}': {}", path.string(), importer->GetStatus().GetErrorString());
        importer->Destroy(); manager->Destroy(); return false;
    }
    importer->Destroy();

    // The engine uses meters for world-space distances. FBX files may encode
    // centimeters or another system unit, so normalize the scene before reading
    // node transforms and vertices.
    FbxSystemUnit::m.ConvertScene(scene);

    FbxGeometryConverter converter(manager);
    converter.Triangulate(scene, true);

    outModel.materials.emplace_back(); // Engine default material at index zero.
    std::unordered_map<const FbxSurfaceMaterial*, uint32_t> materialIndices;
    auto registerMaterial = [&](FbxSurfaceMaterial* source) {
        if (!source) return uint32_t{0};
        if (auto it = materialIndices.find(source); it != materialIndices.end()) return it->second;
        ImportedMaterial material; material.name = source->GetName();
        FbxDouble3 color(1.0, 1.0, 1.0);
        const FbxProperty diffuse = source->FindProperty("Diffuse");
        if (diffuse.IsValid()) color = diffuse.Get<FbxDouble3>();
        material.baseColor = {static_cast<float>(color[0]), static_cast<float>(color[1]),
                              static_cast<float>(color[2]), 1.0f};
        const uint32_t index = static_cast<uint32_t>(outModel.materials.size());
        outModel.materials.push_back(std::move(material)); materialIndices.emplace(source, index);
        return index;
    };
    // FBX SDK scenes may expose one Blender object as many mesh nodes/parts.
    // The engine currently stores static geometry without a source hierarchy,
    // so combine all of those parts by material after baking node transforms.
    std::unordered_map<uint32_t, size_t> primitiveByMaterial;
    std::function<void(FbxNode*)> visit = [&](FbxNode* node) {
        if (FbxMesh* mesh = node->GetMesh()) {
            const FbxAMatrix transform = node->EvaluateGlobalTransform();
            FbxGeometryElementUV* uvElement = mesh->GetElementUV(0);
            FbxGeometryElementMaterial* matElement = mesh->GetElementMaterial(0);
            for (int polygon = 0; polygon < mesh->GetPolygonCount(); ++polygon) {
                if (mesh->GetPolygonSize(polygon) != 3) continue;
                const int matSlot = matElement ? matElement->GetIndexArray().GetAt(polygon) : -1;
                const uint32_t materialIndex = matSlot >= 0 && matSlot < node->GetMaterialCount()
                    ? registerMaterial(node->GetMaterial(matSlot)) : 0;
                auto [primitiveIt, inserted] = primitiveByMaterial.try_emplace(
                    materialIndex, outModel.primitives.size());
                if (inserted) {
                    ImportedPrimitive primitive;
                    primitive.name = node->GetName();
                    primitive.materialIndex = materialIndex;
                    outModel.primitives.push_back(std::move(primitive));
                }
                ImportedPrimitive& primitive = outModel.primitives[primitiveIt->second];
                for (int corner = 0; corner < 3; ++corner) {
                    const int controlPoint = mesh->GetPolygonVertex(polygon, corner);
                    const FbxVector4 p = transform.MultT(mesh->GetControlPointAt(controlPoint));
                    ImportedVertex vertex; vertex.position = {float(p[0]), float(p[1]), float(p[2])};
                    FbxVector4 n;
                    if (mesh->GetPolygonVertexNormal(polygon, corner, n) && n.Length() > 1e-8) {
                        n = transform.MultT(n) - transform.MultT(FbxVector4(0, 0, 0, 1));
                        if (n.Length() > 1e-8) {
                            n.Normalize(); vertex.normal = {float(n[0]), float(n[1]), float(n[2])};
                        }
                    }
                    if (uvElement) {
                        FbxVector2 uv; bool unmapped = false;
                        if (mesh->GetPolygonVertexUV(polygon, corner, uvElement->GetName(), uv, unmapped) && !unmapped)
                            vertex.texCoord = {float(uv[0]), float(uv[1])};
                    }
                    primitive.indices.push_back(static_cast<uint32_t>(primitive.vertices.size()));
                    primitive.vertices.push_back(vertex);
                }
            }
        }
        for (int i = 0; i < node->GetChildCount(); ++i) visit(node->GetChild(i));
    };
    visit(scene->GetRootNode());
    manager->Destroy();
    if (outModel.primitives.empty()) {
        outError = std::format("No triangle meshes found in {}.", path.string()); outModel = {}; return false;
    }
    return true;
#endif
}

bool import_model_file(const std::filesystem::path& path, ImportedModel& outModel,
                       std::string& outError) {
    std::string extension = path.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (extension == ".fbx") return import_fbx_model(path, outModel, outError);
    if (extension == ".gltf" || extension == ".glb") return import_gltf_model(path, outModel, outError);
    outModel = {};
    outError = "Unsupported model format. Choose .fbx, .gltf, or .glb.";
    return false;
}
