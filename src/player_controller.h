#pragma once

#include "script_system.h"
#include <algorithm>

class PlayerController final : public EntityScript {
public:
    explicit PlayerController(float moveSpeed = 3.0f) : _moveSpeed(moveSpeed) {}

    void on_update(ScriptContext& context, float deltaTime) override {
        EntityTransform transform;
        if (!context.scene.get_transform(context.entity, transform)) return;

        const float sprintMultiplier = context.input.sprint ? 2.0f : 1.0f;
        const float step = _moveSpeed * sprintMultiplier * std::clamp(deltaTime, 0.0f, 0.1f);
        transform.position.x += context.input.moveX * step;
        transform.position.z += context.input.moveZ * step;
        context.scene.set_transform(context.entity, transform);
    }

private:
    float _moveSpeed;
};
