#include "script_system.h"

uint32_t ScriptSystem::find_script(EntityId entity) const {
    if (!entity || entity.index >= MAX_ENTITIES) return InvalidScriptIndex;
    const uint32_t denseIndex = _scriptDenseByEntity[entity.index];
    if (denseIndex >= _scripts.size()) return InvalidScriptIndex;
    const EntityId storedEntity = _scripts[denseIndex].entity;
    if (storedEntity.index != entity.index || storedEntity.generation != entity.generation)
        return InvalidScriptIndex;
    return denseIndex;
}

bool ScriptSystem::attach(EntityId entity, std::unique_ptr<EntityScript> script) {
    prune_dead_scripts();
    if (!_scene || !_scene->is_alive(entity) || !script || find_script(entity) != InvalidScriptIndex)
        return false;

    const uint32_t denseIndex = static_cast<uint32_t>(_scripts.size());
    _scripts.push_back({entity, std::move(script)});
    _scriptDenseByEntity[entity.index] = denseIndex;
    ScriptContext context{*_scene, entity, _input};
    _scripts.back().script->on_create(context);
    return true;
}

bool ScriptSystem::detach(EntityId entity) {
    const uint32_t denseIndex = find_script(entity);
    if (denseIndex == InvalidScriptIndex) return false;
    remove_script_at(denseIndex);
    return true;
}

void ScriptSystem::remove_script_at(uint32_t denseIndex) {
    const EntityId removedEntity = _scripts[denseIndex].entity;
    ScriptContext context{*_scene, removedEntity, _input};
    _scripts[denseIndex].script->on_destroy(context);
    if (_scriptDenseByEntity[removedEntity.index] == denseIndex)
        _scriptDenseByEntity[removedEntity.index] = InvalidScriptIndex;

    const uint32_t lastIndex = static_cast<uint32_t>(_scripts.size() - 1);
    if (denseIndex != lastIndex) {
        _scripts[denseIndex] = std::move(_scripts[lastIndex]);
        _scriptDenseByEntity[_scripts[denseIndex].entity.index] = denseIndex;
    }
    _scripts.pop_back();
}

void ScriptSystem::prune_dead_scripts() {
    if (!_scene) return;
    uint32_t denseIndex = 0;
    while (denseIndex < _scripts.size()) {
        if (!_scene->is_alive(_scripts[denseIndex].entity)) remove_script_at(denseIndex);
        else ++denseIndex;
    }
}

void ScriptSystem::update(const ScriptInput& input, float deltaTime) {
    if (!_scene) return;
    prune_dead_scripts();
    _input = input;
    for (ScriptInstance& instance : _scripts) {
        if (!_scene->is_alive(instance.entity)) continue;
        ScriptContext context{*_scene, instance.entity, _input};
        instance.script->on_update(context, deltaTime);
    }
}

bool ScriptSystem::requires_contact_data(CollisionEventType type, const CollisionPair& pair) const {
    if (_observer && _observer->requires_contact_data(type, pair)) return true;
    for (EntityId entity : {pair.first, pair.second}) {
        const uint32_t denseIndex = find_script(entity);
        if (denseIndex != InvalidScriptIndex && _scripts[denseIndex].script->needs_contact_data(type))
            return true;
    }
    return false;
}

void ScriptSystem::dispatch_to_script(EntityId entity, const CollisionEvent& event) {
    const uint32_t denseIndex = find_script(entity);
    if (denseIndex == InvalidScriptIndex) return;
    ScriptContext context{*_scene, entity, _input};
    EntityScript& script = *_scripts[denseIndex].script;
    switch (event.type) {
        case CollisionEventType::Enter: script.on_collision_enter(context, event); break;
        case CollisionEventType::Stay: script.on_collision_stay(context, event); break;
        case CollisionEventType::Exit: script.on_collision_exit(context, event); break;
    }
}

void ScriptSystem::on_collision_event(const CollisionEvent& event) {
    if (_observer) _observer->on_collision_event(event);
    dispatch_to_script(event.pair.first, event);
    dispatch_to_script(event.pair.second, event);
}
