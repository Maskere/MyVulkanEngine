#pragma once

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <vk_types.h>

class Camera {
public:
    Camera();

    const glm::vec3& position() const { return _position; }
    glm::vec3 forward() const;
    glm::mat4 view_matrix() const;
    glm::mat4 projection_matrix(VkExtent2D extent) const;

    void orbit(float mouseDeltaX, float mouseDeltaY);
    void pan_pixels(float mouseDeltaX, float mouseDeltaY, uint32_t viewportHeight);
    void zoom(float wheelDelta);
    void move_target(const glm::vec3& offset);
    void focus(const glm::vec3& target, float boundingRadius);

private:
    void update_position();

    glm::vec3 _position{0.0f, 2.0f, -5.0f};
    glm::vec3 _orbitTarget{0.0f};
    float _yaw = 0.0f;
    float _pitch = -0.3f;
    float _orbitDistance = 5.0f;
    float _verticalFovDegrees = 60.0f;
};
