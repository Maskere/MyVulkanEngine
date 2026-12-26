#pragma once

#include "scene.h"

// Optional gameplay/debug response that demonstrates collision event transitions.
// Kept outside VulkanEngine so the collision backbone does not own this behavior.
class CollisionColorDebugListener final : public CollisionEventListener {
public:
    explicit CollisionColorDebugListener(SceneManager* sceneManager = nullptr)
        : _sceneManager(sceneManager) {}

    void bind(SceneManager* sceneManager) { _sceneManager = sceneManager; }
    void arm_despawn_on_next_enter(EntityId entity) { _despawnOnEnter = entity; }
    bool requires_contact_data(CollisionEventType, const CollisionPair&) const override { return false; }

    void on_collision_event(const CollisionEvent& event) override {
        if (!_sceneManager) return;
        CollisionDebugColor color = CollisionDebugColor::Blue;
        if (event.type == CollisionEventType::Enter) color = CollisionDebugColor::Green;
        else if (event.type == CollisionEventType::Stay) color = CollisionDebugColor::Red;
        _sceneManager->set_collision_debug_color(event.pair.first, color);
        _sceneManager->set_collision_debug_color(event.pair.second, color);
        if (event.type == CollisionEventType::Enter && _despawnOnEnter &&
            ((event.pair.first.index == _despawnOnEnter.index &&
              event.pair.first.generation == _despawnOnEnter.generation) ||
             (event.pair.second.index == _despawnOnEnter.index &&
              event.pair.second.generation == _despawnOnEnter.generation))) {
            _sceneManager->defer_despawn(_despawnOnEnter);
            _despawnOnEnter = {};
        }
    }

private:
    SceneManager* _sceneManager = nullptr;
    EntityId _despawnOnEnter{};
};
