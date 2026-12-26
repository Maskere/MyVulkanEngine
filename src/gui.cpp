#include "gui.h"
#include "imgui.h"
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <format>
#include <system_error>
#include <string_view>

void ActionHistory::record(std::string label,
                           std::function<void()> undoAction,
                           std::function<void()> redoAction) {
    _actions.erase(_actions.begin() + static_cast<std::ptrdiff_t>(_cursor), _actions.end());
    _actions.push_back({std::move(label), std::move(undoAction), std::move(redoAction)});
    _cursor = _actions.size();

    constexpr size_t maxActions = 128;
    if (_actions.size() > maxActions) {
        _actions.erase(_actions.begin());
        --_cursor;
    }
}

bool ActionHistory::undo() {
    if (_cursor == 0) return false;
    _actions[--_cursor].undo();
    return true;
}

bool ActionHistory::redo() {
    if (_cursor >= _actions.size()) return false;
    _actions[_cursor++].redo();
    return true;
}

namespace {
bool same_entity(EntityId lhs, EntityId rhs) {
    return lhs.index == rhs.index && lhs.generation == rhs.generation;
}

class SceneViewportWindow final : public GuiWindow {
public:
    SceneViewportWindow() : GuiWindow("Scene") {}

private:
    void draw_contents(GuiContext& context) override {
        if (!context.sceneTexture || context.renderSize.width == 0 || context.renderSize.height == 0) {
            ImGui::TextUnformatted("Scene texture is not available.");
            return;
        }
        const ImVec2 available = ImGui::GetContentRegionAvail();
        if (available.x <= 0.0f || available.y <= 0.0f) return;
        const float imageAspect = static_cast<float>(context.renderSize.width) / static_cast<float>(context.renderSize.height);
        const float availableAspect = available.x / available.y;
        ImVec2 imageSize = available;
        if (availableAspect > imageAspect) imageSize.x = available.y * imageAspect;
        else imageSize.y = available.x / imageAspect;
        const ImVec2 cursor = ImGui::GetCursorPos();
        ImGui::SetCursorPos(ImVec2(cursor.x + (available.x - imageSize.x) * 0.5f, cursor.y + (available.y - imageSize.y) * 0.5f));
        const auto textureId = static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(context.sceneTexture));
        ImGui::Image(ImTextureRef(textureId), imageSize);
        context.sceneViewportHovered = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
            const ImVec2 imageMin = ImGui::GetItemRectMin();
            const ImVec2 mouse = ImGui::GetMousePos();
            context.sceneViewportClick = glm::vec2((mouse.x - imageMin.x) / imageSize.x, (mouse.y - imageMin.y) / imageSize.y);
            context.sceneViewportClicked = true;
        }
    }
};

class SceneWindow final : public GuiWindow {
public:
    SceneWindow() : GuiWindow("Hierarchy") {}

private:
    void draw_contents(GuiContext& context) override {
        const Scene* scene = context.sceneManager.raw();
        if (!scene) {
            ImGui::TextUnformatted("No scene is available.");
            return;
        }

        ImGui::Text("Objects: %u / %u", scene->count, MAX_ENTITIES);
        ImGui::Text("Meshes: %u / %u", scene->meshCount, MAX_MESHES);
        ImGui::Text("Materials: %u / %u", scene->matCount, MAX_MATERIALS);
        ImGui::Separator();

        if (ImGui::Button("Add cube") && context.spawnCube) {
            const glm::vec3 position = context.cameraPosition + context.cameraForward * 5.0f;
            const EntityId createdEntity = context.spawnCube(position);
            if (createdEntity) {
                context.selectedEntity = createdEntity;
                auto entity = std::make_shared<EntityId>(createdEntity);
                SceneManager* sceneManager = &context.sceneManager;
                EntityId* selectedEntity = &context.selectedEntity;
                const auto spawnCube = context.spawnCube;

                context.history.record(
                    "Create cube " + std::to_string(createdEntity.index),
                    [sceneManager, selectedEntity, entity] {
                        sceneManager->despawn(*entity);
                        if (same_entity(*selectedEntity, *entity)) *selectedEntity = {};
                    },
                    [selectedEntity, entity, spawnCube, position] {
                        *entity = spawnCube(position);
                        *selectedEntity = *entity;
                    });
            }
        }

        if (ImGui::Button("Despawn selected on next Enter") &&
            context.armCollisionDespawn && context.sceneManager.is_alive(context.selectedEntity)) {
            context.armCollisionDespawn(context.selectedEntity);
        }

        if (ImGui::BeginChild("Object list", ImVec2(0.0f, 150.0f), true)) {
            for (uint32_t denseIndex = 0; denseIndex < scene->count; ++denseIndex) {
                const EntityId id = context.sceneManager.entity_at_dense(denseIndex);
                ImGui::PushID(static_cast<int>(id.index));
                ImGui::PushID(static_cast<int>(id.generation));

                const bool selected = id.index == context.selectedEntity.index &&
                                      id.generation == context.selectedEntity.generation;
                if (ImGui::Selectable("Object", selected)) {
                    context.selectedEntity = id;
                }
                ImGui::SameLine();
                ImGui::Text("ID %u / generation %u", id.index, id.generation);

                ImGui::PopID();
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
    }
};

class InspectorWindow final : public GuiWindow {
public:
    InspectorWindow() : GuiWindow("Inspector") {}

private:
    void draw_contents(GuiContext& context) override {
        EntityTransform transform;
        if (!context.sceneManager.get_transform(context.selectedEntity, transform)) {
            ImGui::TextUnformatted("Select an object in the Hierarchy window.");
            return;
        }

        ImGui::Text("Selected ID: %u / generation %u",
                    context.selectedEntity.index, context.selectedEntity.generation);
        ImGui::Separator();

        glm::vec3 worldUp;
        glm::vec3 localUp;
        if (context.sceneManager.get_up_vectors(context.selectedEntity, worldUp, localUp)) {
            ImGui::Text("WorldUp: %.2f, %.2f, %.2f", worldUp.x, worldUp.y, worldUp.z);
            ImGui::Text("LocalUp: %.2f, %.2f, %.2f", localUp.x, localUp.y, localUp.z);
        }
        ImGui::Separator();

        bool isStaticCollider = false;
        if (context.sceneManager.get_collider_static(context.selectedEntity, isStaticCollider) &&
            ImGui::Checkbox("Static collider", &isStaticCollider)) {
            context.sceneManager.set_collider_static(context.selectedEntity, isStaticCollider);
        }
        uint32_t categoryBits = 0, maskBits = 0;
        if (context.sceneManager.get_collision_filter(context.selectedEntity, categoryBits, maskBits)) {
            if (ImGui::InputScalar("Collision category bits", ImGuiDataType_U32, &categoryBits))
                context.sceneManager.set_collision_filter(context.selectedEntity, categoryBits, maskBits);
            if (ImGui::InputScalar("Collision mask bits", ImGuiDataType_U32, &maskBits))
                context.sceneManager.set_collision_filter(context.selectedEntity, categoryBits, maskBits);
        }

        float position[3] = {
            transform.position.x, transform.position.y, transform.position.z
        };
        const glm::vec3 rotationEuler = glm::degrees(glm::eulerAngles(transform.rotation));
        float rotationDegrees[3] = {
            rotationEuler.x, rotationEuler.y, rotationEuler.z
        };
        float scale[3] = { transform.scale.x, transform.scale.y, transform.scale.z };

        edit_vector(context, "Position", position, transform,
                    [](EntityTransform& edited, const float* values) {
                        edited.position = glm::vec3(values[0], values[1], values[2]);
                    });
        edit_vector(context, "Rotation (degrees)", rotationDegrees, transform,
                    [](EntityTransform& edited, const float* values) {
                        edited.rotation = glm::normalize(glm::quat(glm::radians(glm::vec3(
                            values[0], values[1], values[2]))));
                    });
        edit_vector(context, "Scale", scale, transform,
                    [](EntityTransform& edited, const float* values) {
                        edited.scale = glm::vec3(values[0], values[1], values[2]);
                    });

        if (ImGui::Button("Delete selected")) {
            EntitySnapshot snapshot;
            const EntityId deletedEntity = context.selectedEntity;
            if (context.sceneManager.get_snapshot(deletedEntity, snapshot)) {
                context.sceneManager.despawn(deletedEntity);
                context.selectedEntity = {};

                auto entity = std::make_shared<EntityId>(deletedEntity);
                SceneManager* sceneManager = &context.sceneManager;
                EntityId* selectedEntity = &context.selectedEntity;
                context.history.record(
                    "Delete entity " + std::to_string(deletedEntity.index),
                    [sceneManager, selectedEntity, entity, snapshot] {
                        if (sceneManager->restore_entity(*entity, snapshot)) {
                            *selectedEntity = *entity;
                        }
                    },
                    [sceneManager, selectedEntity, entity] {
                        sceneManager->despawn(*entity);
                        if (same_entity(*selectedEntity, *entity)) *selectedEntity = {};
                    });
            }
        }
    }

    template<typename ApplyValues>
    void edit_vector(GuiContext& context, const char* label, float values[3],
                     const EntityTransform& currentTransform, ApplyValues applyValues) {
        const bool changed = ImGui::InputFloat3(label, values);
        const bool activated = ImGui::IsItemActivated();
        const bool deactivatedAfterEdit = ImGui::IsItemDeactivatedAfterEdit();

        if (activated) {
            _editEntity = context.selectedEntity;
            _editBefore = currentTransform;
            _editStarted = true;
        }

        if (changed) {
            EntityTransform edited;
            if (context.sceneManager.get_transform(context.selectedEntity, edited)) {
                applyValues(edited, values);
                context.sceneManager.set_transform(context.selectedEntity, edited);
            }
        }

        if (deactivatedAfterEdit && _editStarted) {
            EntityTransform after;
            if (context.sceneManager.get_transform(_editEntity, after)) {
                const EntityTransform before = _editBefore;
                const EntityId editedEntity = _editEntity;
                SceneManager* sceneManager = &context.sceneManager;
                context.history.record(
                    "Edit transform " + std::to_string(editedEntity.index),
                    [sceneManager, editedEntity, before] {
                        sceneManager->set_transform(editedEntity, before);
                    },
                    [sceneManager, editedEntity, after] {
                        sceneManager->set_transform(editedEntity, after);
                    });
            }
            _editStarted = false;
        }
    }

    EntityId _editEntity{};
    EntityTransform _editBefore{};
    bool _editStarted = false;
};

class StatsWindow final : public GuiWindow {
public:
    StatsWindow() : GuiWindow("Stats") {}

private:
    void draw_contents(GuiContext& context) override {
        const float frameRate = ImGui::GetIO().Framerate;
        ImGui::Text("Frame rate: %.1f FPS (%.2f ms)", frameRate,
                    context.deltaTime * 1000.0f);
        ImGui::Text("Render size: %u x %u",
                    context.renderSize.width, context.renderSize.height);
        ImGui::Text("Colliders: %u", context.collisionStats.colliderCount);
        ImGui::Text("Collision pairs: %u (%u cached static)",
                    context.collisionStats.pairCount,
                    context.collisionStats.cachedStaticPairCount);
        ImGui::Text("Broad-phase candidates: %u", context.collisionStats.candidatePairs);
        ImGui::Text("Filtered before narrow phase: %u", context.collisionStats.filteredPairs);
        ImGui::Text("Narrow-phase tests: %u", context.collisionStats.narrowPhaseTests);
        ImGui::Text("Events: %u enter / %u stay / %u exit",
                    context.collisionStats.enterEvents, context.collisionStats.stayEvents,
                    context.collisionStats.exitEvents);
        bool stayEventsEnabled = context.sceneManager.stay_events_enabled();
        if (ImGui::Checkbox("Emit Stay events", &stayEventsEnabled))
            context.sceneManager.set_stay_events_enabled(stayEventsEnabled);
        ImGui::Text("Broad-phase mode: %s",
                    context.collisionStats.bruteForceFallback ? "dense fallback" : "BVH");
        ImGui::Text("Broad phase: %.3f ms (%u node visits)",
                    context.collisionStats.broadPhaseMilliseconds,
                    context.collisionStats.broadPhaseNodeVisits);
        const char* dynamicTreeState = context.collisionStats.dynamicTreeRebuilt ? "rebuilt" :
            (context.collisionStats.dynamicLeavesRefit > 0 ? "refit" : "unchanged");
        ImGui::Text("Dynamic BVH: %s, %u leaves refit",
                    dynamicTreeState,
                    context.collisionStats.dynamicLeavesRefit);
        ImGui::Text("Narrow phase: %.3f ms", context.collisionStats.narrowPhaseMilliseconds);
        ImGui::Text("Static rebuild: %u candidates / %u exact tests",
                    context.collisionStats.staticRebuildCandidates,
                    context.collisionStats.staticRebuildNarrowPhaseTests);
        ImGui::Text("Static rebuild filtered: %u",
                    context.collisionStats.staticRebuildFilteredPairs);
        ImGui::Text("Camera: %.2f, %.2f, %.2f",
                    context.cameraPosition.x, context.cameraPosition.y,
                    context.cameraPosition.z);
        ImGui::Checkbox("Animate scene", &context.animateScene);
    }
};

class HistoryWindow final : public GuiWindow {
public:
    HistoryWindow() : GuiWindow("History") {}

private:
    void draw_contents(GuiContext& context) override {
        if (ImGui::Button("Undo")) context.history.undo();
        ImGui::SameLine();
        if (ImGui::Button("Redo")) context.history.redo();
        ImGui::Separator();

        const auto& actions = context.history.actions();
        if (actions.empty()) {
            ImGui::TextUnformatted("No actions yet.");
            return;
        }

        const size_t firstVisible = actions.size() > 32 ? actions.size() - 32 : 0;
        for (size_t i = firstVisible; i < actions.size(); ++i) {
            const char* state = i < context.history.cursor() ? "[done]" : "[undone]";
            ImGui::Text("%s %s", state, actions[i].label.c_str());
        }
    }
};

class AssetBrowserWindow final : public GuiWindow {
public:
    AssetBrowserWindow() : GuiWindow("Asset Browser") {}

private:
    std::filesystem::path _directory;
    std::filesystem::path _selectedAsset;
    std::string _message;
    glm::vec3 _position{0.0f};
    glm::vec3 _scale{1.0f};

    static bool is_model_file(const std::filesystem::path& path) {
        std::string extension = path.extension().string();
        for (char& c : extension) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return extension == ".fbx" || extension == ".gltf" || extension == ".glb";
    }

    void copy_dropped_files(GuiContext& context) {
        for (const std::string& dropped : context.droppedFiles) {
            std::error_code ec;
            const std::filesystem::path source = std::filesystem::weakly_canonical(dropped, ec);
            if (ec || !std::filesystem::is_regular_file(source, ec) || !is_model_file(source)) {
                _message = "Drop a .fbx, .gltf, or .glb model into the asset folder.";
                continue;
            }
            const auto destination = _directory / source.filename();
            if (source == std::filesystem::weakly_canonical(destination, ec)) {
                _message = "That asset is already in this folder.";
                continue;
            }
            std::filesystem::copy_file(source, destination, ec);
            _message = ec ? "Could not add dropped asset: " + ec.message()
                          : "Added " + source.filename().string() + " to the asset folder.";
        }
        context.droppedFiles.clear();
    }

    void draw_contents(GuiContext& context) override {
        std::error_code rootError;
        std::filesystem::create_directories(context.assetDirectory, rootError);
        const auto root = std::filesystem::weakly_canonical(context.assetDirectory, rootError);
        if (_directory.empty() || !std::filesystem::exists(_directory)) _directory = root;
        if (ImGui::Button("Asset root")) _directory = root;
        ImGui::SameLine();
        if (_directory != root && ImGui::Button("Up one folder")) _directory = _directory.parent_path();
        ImGui::TextWrapped("%s", _directory.string().c_str());
        ImGui::Separator();

        if (ImGui::BeginChild("AssetDropArea", ImVec2(0.0f, -100.0f), true)) {
            if (ImGui::BeginTable("AssetEntries", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
                ImGui::TableSetupColumn("Name");
                ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 90.0f);
                ImGui::TableHeadersRow();
                std::error_code ec;
                for (std::filesystem::directory_iterator it(_directory, ec), end; !ec && it != end; it.increment(ec)) {
                    const auto path = it->path();
                    const bool directory = it->is_directory(ec);
                    if (ec) { ec.clear(); continue; }
                    ImGui::TableNextRow(); ImGui::TableSetColumnIndex(0);
                    const std::string label = std::string(directory ? "[Folder] " : "") + path.filename().string();
                    ImGui::PushID(path.string().c_str());
                    if (ImGui::Selectable(label.c_str(), _selectedAsset == path,
                                          ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick)) {
                        if (directory && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) _directory = path;
                        else if (!directory && is_model_file(path)) _selectedAsset = path;
                    }
                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextUnformatted(directory ? "Folder" : (is_model_file(path) ? "3D model" : "File"));
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            ImGui::Dummy(ImVec2(0, 12));
            ImGui::TextUnformatted("Drop .fbx, .gltf, or .glb files here to add them to this folder.");
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("ASSET_FILE_PATH")) {
                    const char* path = static_cast<const char*>(payload->Data);
                    size_t length = static_cast<size_t>(payload->DataSize);
                    if (length > 0 && path[length - 1] == '\0') --length;
                    context.droppedFiles.emplace_back(path, length);
                }
                ImGui::EndDragDropTarget();
            }
        }
        ImGui::EndChild();

        copy_dropped_files(context);
        if (!_selectedAsset.empty()) ImGui::TextWrapped("Selected: %s", _selectedAsset.filename().string().c_str());
        ImGui::DragFloat3("Spawn position", &_position.x, 0.1f);
        ImGui::DragFloat3("Scale", &_scale.x, 0.05f, 0.001f, 1000.0f);
        ImGui::BeginDisabled(_selectedAsset.empty() || !context.importModel);
        if (ImGui::Button("Import selected model")) {
            if (context.importModel(_selectedAsset.string(), _position, _scale, _message))
                _message = "Model imported into the scene.";
        }
        ImGui::EndDisabled();
        if (!_message.empty()) ImGui::TextWrapped("%s", _message.c_str());
    }

};
}

void GuiWindow::render(GuiContext& context) {
    if (!_open) return;

    const bool contentsVisible = ImGui::Begin(_title, &_open);
    context.mouseOverGuiWindow = context.mouseOverGuiWindow ||
        ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
    if (contentsVisible) draw_contents(context);
    ImGui::End();
}

ImGuiWorker::ImGuiWorker() {
    add_window(std::make_unique<SceneViewportWindow>());
    add_window(std::make_unique<SceneWindow>());
    add_window(std::make_unique<InspectorWindow>());
    add_window(std::make_unique<StatsWindow>());
    add_window(std::make_unique<HistoryWindow>());
    add_window(std::make_unique<AssetBrowserWindow>());
}

void ImGuiWorker::queue_dropped_file(std::string path) {
    if (!path.empty()) _droppedFiles.push_back(std::move(path));
    for (const auto& window : _windows)
        if (std::string_view(window->title()) == "Asset Browser") window->set_open(true);
}

void ImGuiWorker::add_window(std::unique_ptr<IGuiWindow> window) {
    if (window) _windows.push_back(std::move(window));
}

void ImGuiWorker::render(GuiContext& context) {
    context.sceneViewportHovered = false;
    ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl && !io.WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
            if (io.KeyShift) _history.redo();
            else _history.undo();
        } else if (ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
            _history.redo();
        }
    }

    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("Windows")) {
            for (const auto& window : _windows) {
                bool open = window->is_open();
                if (ImGui::MenuItem(window->title(), nullptr, &open)) {
                    window->set_open(open);
                }
            }
            ImGui::EndMenu();
        }
        ImGui::EndMainMenuBar();
    }

    // Reserve a real toolbar strip, then make the dockspace start underneath it.
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float toolbarHeight = ImGui::GetFrameHeight() + 8.0f;
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(ImVec2(viewport->WorkSize.x, toolbarHeight));
    constexpr ImGuiWindowFlags toolbarFlags = ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    if (ImGui::Begin("Editor Tools", nullptr, toolbarFlags)) {
        if (ImGui::Button("Import Assets")) {
            for (const auto& window : _windows)
                if (std::string_view(window->title()) == "Asset Browser") window->set_open(true);
        }
        ImGui::SameLine();
        ImGui::TextUnformatted("Asset Browser: browse, drop, and import 3D models");
    }
    ImGui::End();

    const ImVec2 dockPos(viewport->WorkPos.x, viewport->WorkPos.y + toolbarHeight);
    const ImVec2 dockSize(viewport->WorkSize.x, std::max(0.0f, viewport->WorkSize.y - toolbarHeight));
    ImGui::SetNextWindowPos(dockPos);
    ImGui::SetNextWindowSize(dockSize);
    ImGui::SetNextWindowViewport(viewport->ID);
    constexpr ImGuiWindowFlags dockHostFlags = ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBackground |
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoSavedSettings;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    const std::string dockHostName = std::format("WindowOverViewport_{:08X}", viewport->ID);
    if (ImGui::Begin(dockHostName.c_str(), nullptr, dockHostFlags)) {
        // Keep the previous DockSpaceOverViewport ID so saved dock layouts remain intact.
        ImGui::DockSpace(0, ImVec2(0.0f, 0.0f),
                         ImGuiDockNodeFlags_PassthruCentralNode);
    }
    ImGui::End();
    ImGui::PopStyleVar(3);

    for (const auto& window : _windows) {
        window->render(context);
    }
}
