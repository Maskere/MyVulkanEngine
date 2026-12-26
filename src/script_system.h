#pragma once

#include "scene.h"
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

struct ScriptInput {
    float moveX = 0.0f;
    float moveZ = 0.0f;
    bool sprint = false;
};

struct ScriptContext {
    SceneManager& scene;
    EntityId entity;
    const ScriptInput& input;
};

class EntityScript {
public:
    virtual ~EntityScript() = default;
    virtual void on_create(ScriptContext&) {}
    virtual void on_update(ScriptContext&, float) {}
    virtual void on_collision_enter(ScriptContext&, const CollisionEvent&) {}
    virtual void on_collision_stay(ScriptContext&, const CollisionEvent&) {}
    virtual void on_collision_exit(ScriptContext&, const CollisionEvent&) {}
    virtual void on_destroy(ScriptContext&) {}
    virtual bool needs_contact_data(CollisionEventType) const { return false; }
};

// OOP behavior is stored only for entities that opt into scripts. Core transform
// and collider data remain in Scene's dense SoA arrays.
class ScriptSystem final : public CollisionEventListener {
public:
    explicit ScriptSystem(SceneManager& scene) : _scene(&scene) {
        _scriptDenseByEntity.fill(InvalidScriptIndex);
    }

    bool attach(EntityId entity, std::unique_ptr<EntityScript> script);
    bool detach(EntityId entity);
    void update(const ScriptInput& input, float deltaTime);
    void set_collision_observer(CollisionEventListener* observer) { _observer = observer; }

    bool requires_contact_data(CollisionEventType type, const CollisionPair& pair) const override;
    void on_collision_event(const CollisionEvent& event) override;
    size_t script_count() const { return _scripts.size(); }

private:
    static constexpr uint32_t InvalidScriptIndex = UINT32_MAX;
    struct ScriptInstance {
        EntityId entity;
        std::unique_ptr<EntityScript> script;
    };

    SceneManager* _scene;
    std::vector<ScriptInstance> _scripts;
    std::array<uint32_t, MAX_ENTITIES> _scriptDenseByEntity{};
    ScriptInput _input{};
    CollisionEventListener* _observer = nullptr;

    uint32_t find_script(EntityId entity) const;
    void remove_script_at(uint32_t denseIndex);
    void prune_dead_scripts();
    void dispatch_to_script(EntityId entity, const CollisionEvent& event);
};
