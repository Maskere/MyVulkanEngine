#pragma once

#include "scene.h"
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

struct HistoryAction {
    std::string label;
    std::function<void()> undo;
    std::function<void()> redo;
};

class ActionHistory {
public:
    void record(std::string label, std::function<void()> undo, std::function<void()> redo);
    bool undo();
    bool redo();
    const std::vector<HistoryAction>& actions() const { return _actions; }
    size_t cursor() const { return _cursor; }

private:
    std::vector<HistoryAction> _actions;
    size_t _cursor = 0;
};

struct GuiContext {
    SceneManager& sceneManager;
    EntityId& selectedEntity;
    bool& mouseOverGuiWindow;
    ActionHistory& history;
    glm::vec3 cameraPosition;
    glm::vec3 cameraForward;
    VkExtent2D renderSize;
    CollisionStats collisionStats;
    VkDescriptorSet sceneTexture;
    bool& sceneViewportClicked;
    glm::vec2& sceneViewportClick;
    bool& sceneViewportHovered;
    float deltaTime;
    bool& animateScene;
    std::function<EntityId(glm::vec3)> spawnCube;
    std::function<void(EntityId)> armCollisionDespawn;
    std::function<bool(const std::string&, glm::vec3, glm::vec3, std::string&)> importModel;
    std::filesystem::path assetDirectory;
    std::vector<std::string>& droppedFiles;
};

class IGuiWindow {
public:
    virtual ~IGuiWindow() = default;
    virtual const char* title() const = 0;
    virtual bool is_open() const = 0;
    virtual void set_open(bool open) = 0;
    virtual void render(GuiContext& context) = 0;
};

class GuiWindow : public IGuiWindow {
public:
    explicit GuiWindow(const char* title) : _title(title) {}
    const char* title() const final { return _title; }
    bool is_open() const final { return _open; }
    void set_open(bool open) final { _open = open; }
    void render(GuiContext& context) final;

protected:
    virtual void draw_contents(GuiContext& context) = 0;

private:
    const char* _title;
    bool _open = true;
};

class ImGuiWorker {
public:
    ImGuiWorker();
    void add_window(std::unique_ptr<IGuiWindow> window);
    void render(GuiContext& context);
    void queue_dropped_file(std::string path);
    std::vector<std::string>& dropped_files() { return _droppedFiles; }
    ActionHistory& history() { return _history; }

private:
    ActionHistory _history;
    std::vector<std::unique_ptr<IGuiWindow>> _windows;
    std::vector<std::string> _droppedFiles;
};
