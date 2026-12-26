#include "camera.h"
#include "components.h"

#include <algorithm>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>

namespace {
constexpr float kOrbitSensitivity = 0.005f;
constexpr float kMinimumPitch = -1.52f;
constexpr float kMaximumPitch = 1.52f;
constexpr float kMinimumOrbitDistance = 0.35f;
constexpr float kMaximumOrbitDistance = 100.0f;

glm::vec3 forward_from_angles(float yaw, float pitch) {
    return glm::normalize(glm::vec3(
        std::sin(yaw) * std::cos(pitch),
        std::sin(pitch),
        std::cos(yaw) * std::cos(pitch)));
}
}

Camera::Camera() {
    _orbitTarget = _position + forward() * _orbitDistance;
}

glm::vec3 Camera::forward() const {
    return forward_from_angles(_yaw, _pitch);
}

glm::mat4 Camera::view_matrix() const {
    return glm::lookAt(_position, _orbitTarget, WorldUp);
}

glm::mat4 Camera::projection_matrix(VkExtent2D extent) const {
    const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
    glm::mat4 projection = glm::perspective(glm::radians(_verticalFovDegrees), aspect, 0.1f, 100.0f);
    projection *= glm::mat4(
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, -1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.5f, 0.0f,
        0.0f, 0.0f, 0.5f, 1.0f);
    return projection;
}

void Camera::orbit(float mouseDeltaX, float mouseDeltaY) {
    _yaw += mouseDeltaX * kOrbitSensitivity;
    _pitch = std::clamp(_pitch - mouseDeltaY * kOrbitSensitivity, kMinimumPitch, kMaximumPitch);
    update_position();
}

void Camera::pan_pixels(float mouseDeltaX, float mouseDeltaY, uint32_t viewportHeight) {
    if (viewportHeight == 0) return;
    const glm::vec3 viewDirection = forward();
    const glm::vec3 right = glm::normalize(glm::cross(WorldUp, viewDirection));
    const glm::vec3 up = glm::normalize(glm::cross(viewDirection, right));
    const float unitsPerPixel = 2.0f * _orbitDistance *
        std::tan(glm::radians(_verticalFovDegrees * 0.5f)) / static_cast<float>(viewportHeight);
    _orbitTarget += right * (-mouseDeltaX * unitsPerPixel);
    _orbitTarget += up * (mouseDeltaY * unitsPerPixel);
    update_position();
}

void Camera::zoom(float wheelDelta) {
    _orbitDistance = std::clamp(_orbitDistance * std::exp(-wheelDelta * 0.12f),
                                kMinimumOrbitDistance, kMaximumOrbitDistance);
    update_position();
}

void Camera::move_target(const glm::vec3& offset) {
    _orbitTarget += offset;
    update_position();
}

void Camera::focus(const glm::vec3& target, float boundingRadius) {
    _orbitTarget = target;
    const float halfFovRadians = glm::radians(_verticalFovDegrees * 0.5f);
    const float safeRadius = std::max(boundingRadius, 0.05f);
    _orbitDistance = std::clamp(safeRadius / std::sin(halfFovRadians) * 1.25f,
                                kMinimumOrbitDistance, kMaximumOrbitDistance);
    update_position();
}

void Camera::update_position() {
    _position = _orbitTarget - forward() * _orbitDistance;
}
