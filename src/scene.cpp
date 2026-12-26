#include "scene.h"
#include "glm/ext/matrix_transform.hpp"
#include "glm/ext/quaternion_trigonometric.hpp"
#include "glm/gtx/quaternion.hpp"
#include "vk_engine.h"
#include <cstdint>
#include <cmath>
#include <chrono>
#include <numeric>
#include <algorithm>
#include <limits>

namespace {
struct ObjectPushConstants {
    glm::mat4 model;
    glm::vec4 collisionTint;
    glm::vec4 baseColor;
};
static_assert(sizeof(ObjectPushConstants) == 96);

glm::vec4 collision_tint(uint8_t color) {
    switch (static_cast<CollisionDebugColor>(color)) {
        case CollisionDebugColor::Green: return {0.05f, 1.0f, 0.08f, 1.0f};
        case CollisionDebugColor::Red: return {1.0f, 0.04f, 0.03f, 1.0f};
        case CollisionDebugColor::Blue: return {0.04f, 0.2f, 1.0f, 1.0f};
        default: return {1.0f, 1.0f, 1.0f, 0.0f};
    }
}
}

namespace {
bool finite_vec3(glm::vec3 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool finite_quat(glm::quat q) {
    return std::isfinite(q.w) && std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z);
}

bool pair_less(const CollisionPair& lhs, const CollisionPair& rhs) {
    if (lhs.first.index != rhs.first.index) return lhs.first.index < rhs.first.index;
    if (lhs.first.generation != rhs.first.generation) return lhs.first.generation < rhs.first.generation;
    if (lhs.second.index != rhs.second.index) return lhs.second.index < rhs.second.index;
    return lhs.second.generation < rhs.second.generation;
}

bool same_pair(const CollisionPair& lhs, const CollisionPair& rhs) {
    return lhs.first.index == rhs.first.index && lhs.first.generation == rhs.first.generation &&
           lhs.second.index == rhs.second.index && lhs.second.generation == rhs.second.generation;
}

CollisionPair canonical_pair(EntityId first, EntityId second) {
    if (first.index > second.index || (first.index == second.index && first.generation > second.generation)) {
        std::swap(first, second);
    }
    return {first, second};
}

bool valid_transform(const EntityTransform& transform) {
    const float rotationLengthSquared = glm::dot(transform.rotation, transform.rotation);
    return finite_vec3(transform.position) && finite_vec3(transform.scale) &&
           finite_quat(transform.rotation) && std::isfinite(rotationLengthSquared) &&
           rotationLengthSquared > 1.0e-12f;
}

float max_abs_component(glm::vec3 v) {
    return glm::max(glm::abs(v.x), glm::max(glm::abs(v.y), glm::abs(v.z)));
}

bool overlaps_sphere_sphere(glm::vec3 a, float ar, glm::vec3 b, float br) {
    const glm::vec3 delta = a - b;
    const float radius = ar + br;
    return glm::dot(delta, delta) <= radius * radius;
}

bool overlaps_aabb_aabb(glm::vec3 a, glm::vec3 ah, glm::vec3 b, glm::vec3 bh) {
    const glm::vec3 delta = glm::abs(a - b);
    return delta.x <= ah.x + bh.x && delta.y <= ah.y + bh.y && delta.z <= ah.z + bh.z;
}

bool overlaps_sphere_aabb(glm::vec3 sphere, float radius, glm::vec3 box, glm::vec3 half) {
    const glm::vec3 closest = glm::clamp(sphere, box - half, box + half);
    const glm::vec3 delta = sphere - closest;
    return glm::dot(delta, delta) <= radius * radius;
}

bool overlaps_obb_obb(glm::vec3 centerA, glm::vec3 halfA, glm::quat rotationA,
                      glm::vec3 centerB, glm::vec3 halfB, glm::quat rotationB) {
    const glm::vec3 axisA[3] = {
        rotationA * glm::vec3(1, 0, 0), rotationA * glm::vec3(0, 1, 0), rotationA * glm::vec3(0, 0, 1)
    };
    const glm::vec3 axisB[3] = {
        rotationB * glm::vec3(1, 0, 0), rotationB * glm::vec3(0, 1, 0), rotationB * glm::vec3(0, 0, 1)
    };
    float rotation[3][3];
    float absoluteRotation[3][3];
    constexpr float epsilon = 1.0e-5f;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            rotation[i][j] = glm::dot(axisA[i], axisB[j]);
            absoluteRotation[i][j] = std::abs(rotation[i][j]) + epsilon;
        }
    }

    const glm::vec3 delta = centerB - centerA;
    const float translation[3] = {
        glm::dot(delta, axisA[0]), glm::dot(delta, axisA[1]), glm::dot(delta, axisA[2])
    };
    const float a[3] = { halfA.x, halfA.y, halfA.z };
    const float b[3] = { halfB.x, halfB.y, halfB.z };

    for (int i = 0; i < 3; ++i) {
        const float radiusA = a[i];
        const float radiusB = b[0] * absoluteRotation[i][0] + b[1] * absoluteRotation[i][1] + b[2] * absoluteRotation[i][2];
        if (std::abs(translation[i]) > radiusA + radiusB) return false;
    }
    for (int j = 0; j < 3; ++j) {
        const float projected = std::abs(translation[0] * rotation[0][j] + translation[1] * rotation[1][j] + translation[2] * rotation[2][j]);
        const float radiusA = a[0] * absoluteRotation[0][j] + a[1] * absoluteRotation[1][j] + a[2] * absoluteRotation[2][j];
        if (projected > radiusA + b[j]) return false;
    }
    for (int i = 0; i < 3; ++i) {
        const int i1 = (i + 1) % 3, i2 = (i + 2) % 3;
        for (int j = 0; j < 3; ++j) {
            const int j1 = (j + 1) % 3, j2 = (j + 2) % 3;
            const float projected = std::abs(translation[i2] * rotation[i1][j] - translation[i1] * rotation[i2][j]);
            const float radiusA = a[i1] * absoluteRotation[i2][j] + a[i2] * absoluteRotation[i1][j];
            const float radiusB = b[j1] * absoluteRotation[i][j2] + b[j2] * absoluteRotation[i][j1];
            if (projected > radiusA + radiusB) return false;
        }
    }
    return true;
}

bool overlaps_sphere_obb(glm::vec3 sphere, float radius, glm::vec3 box, glm::vec3 half,
                         glm::quat boxRotation) {
    const glm::vec3 localSphere = glm::conjugate(boxRotation) * (sphere - box);
    const glm::vec3 closest = glm::clamp(localSphere, -half, half);
    const glm::vec3 delta = localSphere - closest;
    return glm::dot(delta, delta) <= radius * radius;
}

glm::vec3 obb_support_point(glm::vec3 center, glm::vec3 half, glm::quat rotation,
                           glm::vec3 direction) {
    const glm::vec3 axes[3] = {
        rotation * glm::vec3(1.0f, 0.0f, 0.0f),
        rotation * glm::vec3(0.0f, 1.0f, 0.0f),
        rotation * glm::vec3(0.0f, 0.0f, 1.0f)
    };
    glm::vec3 point = center;
    for (int axis = 0; axis < 3; ++axis) {
        const float extent = axis == 0 ? half.x : (axis == 1 ? half.y : half.z);
        point += axes[axis] * extent * (glm::dot(axes[axis], direction) < 0.0f ? -1.0f : 1.0f);
    }
    return point;
}

void sphere_obb_contact(glm::vec3 sphereCenter, float sphereRadius, glm::vec3 boxCenter,
                        glm::vec3 boxHalf, glm::quat boxRotation, CollisionContact& contact) {
    const glm::vec3 localSphere = glm::conjugate(boxRotation) * (sphereCenter - boxCenter);
    glm::vec3 closest = glm::clamp(localSphere, -boxHalf, boxHalf);
    glm::vec3 localDelta = closest - localSphere;
    const float distanceSquared = glm::dot(localDelta, localDelta);
    glm::vec3 normal;
    if (distanceSquared > 1.0e-12f) {
        const float distance = std::sqrt(distanceSquared);
        normal = boxRotation * (localDelta / distance);
        contact.penetrationDepth = std::max(0.0f, sphereRadius - distance);
    } else {
        const float faceDistances[3] = {
            boxHalf.x - std::abs(localSphere.x),
            boxHalf.y - std::abs(localSphere.y),
            boxHalf.z - std::abs(localSphere.z)
        };
        int axis = faceDistances[1] < faceDistances[0] ? 1 : 0;
        if (faceDistances[2] < faceDistances[axis]) axis = 2;
        const float coordinate = axis == 0 ? localSphere.x : (axis == 1 ? localSphere.y : localSphere.z);
        const float extent = axis == 0 ? boxHalf.x : (axis == 1 ? boxHalf.y : boxHalf.z);
        const float sign = coordinate < 0.0f ? -1.0f : 1.0f;
        normal = boxRotation * (axis == 0 ? glm::vec3(sign, 0.0f, 0.0f) :
                                (axis == 1 ? glm::vec3(0.0f, sign, 0.0f) : glm::vec3(0.0f, 0.0f, sign)));
        if (axis == 0) closest.x = sign * extent;
        else if (axis == 1) closest.y = sign * extent;
        else closest.z = sign * extent;
        contact.penetrationDepth = sphereRadius + faceDistances[axis];
    }
    const glm::vec3 boxPoint = boxCenter + boxRotation * closest;
    const glm::vec3 spherePoint = sphereCenter + normal * sphereRadius;
    contact.normal = normal;
    contact.point = (spherePoint + boxPoint) * 0.5f;
}

bool compute_collision_contact(const Scene& scene, EntityId first, EntityId second,
                               CollisionContact& contact) {
    if (!first || !second || first.index >= MAX_ENTITIES || second.index >= MAX_ENTITIES ||
        scene.generations[first.index] != first.generation ||
        scene.generations[second.index] != second.generation) return false;
    const uint32_t transformA = scene.denseIndexByEntity[first.index];
    const uint32_t transformB = scene.denseIndexByEntity[second.index];
    if (transformA >= scene.count || transformB >= scene.count ||
        scene.entityIndexByDense[transformA] != first.index ||
        scene.entityIndexByDense[transformB] != second.index) return false;
    const uint32_t colliderA = scene.colliderDenseIndexByEntity[first.index];
    const uint32_t colliderB = scene.colliderDenseIndexByEntity[second.index];
    if (colliderA >= scene.colliderCount || colliderB >= scene.colliderCount ||
        scene.colliderEntityIndexByDense[colliderA] != first.index ||
        scene.colliderEntityIndexByDense[colliderB] != second.index) return false;

    const ColliderType typeA = static_cast<ColliderType>(scene.colliderTypes[colliderA]);
    const ColliderType typeB = static_cast<ColliderType>(scene.colliderTypes[colliderB]);
    const glm::vec3 centerA = scene.colliderWorldCenters[colliderA];
    const glm::vec3 centerB = scene.colliderWorldCenters[colliderB];
    const glm::quat rotationA = glm::normalize(scene.rotations[transformA]);
    const glm::quat rotationB = glm::normalize(scene.rotations[transformB]);
    const glm::vec3 halfA = scene.colliderLocalHalfExtents[colliderA] * glm::abs(scene.scales[transformA]);
    const glm::vec3 halfB = scene.colliderLocalHalfExtents[colliderB] * glm::abs(scene.scales[transformB]);
    const float radiusA = scene.colliderRadii[colliderA] * max_abs_component(glm::abs(scene.scales[transformA]));
    const float radiusB = scene.colliderRadii[colliderB] * max_abs_component(glm::abs(scene.scales[transformB]));

    if (typeA == ColliderType::Sphere && typeB == ColliderType::Sphere) {
        const glm::vec3 delta = centerB - centerA;
        const float distance = glm::length(delta);
        contact.normal = distance > 1.0e-6f ? delta / distance : glm::vec3(1.0f, 0.0f, 0.0f);
        contact.penetrationDepth = std::max(0.0f, radiusA + radiusB - distance);
        const glm::vec3 pointA = centerA + contact.normal * radiusA;
        const glm::vec3 pointB = centerB - contact.normal * radiusB;
        contact.point = (pointA + pointB) * 0.5f;
        return true;
    }

    if (typeA == ColliderType::Sphere) {
        sphere_obb_contact(centerA, radiusA, centerB, halfB, rotationB, contact);
        return true;
    }
    if (typeB == ColliderType::Sphere) {
        sphere_obb_contact(centerB, radiusB, centerA, halfA, rotationA, contact);
        contact.normal = -contact.normal;
        return true;
    }

    const glm::vec3 axesA[3] = {
        rotationA * glm::vec3(1.0f, 0.0f, 0.0f),
        rotationA * glm::vec3(0.0f, 1.0f, 0.0f),
        rotationA * glm::vec3(0.0f, 0.0f, 1.0f)
    };
    const glm::vec3 axesB[3] = {
        rotationB * glm::vec3(1.0f, 0.0f, 0.0f),
        rotationB * glm::vec3(0.0f, 1.0f, 0.0f),
        rotationB * glm::vec3(0.0f, 0.0f, 1.0f)
    };
    const glm::vec3 delta = centerB - centerA;
    float minimumOverlap = std::numeric_limits<float>::max();
    glm::vec3 minimumAxis(1.0f, 0.0f, 0.0f);
    auto testAxis = [&](glm::vec3 axis) {
        const float lengthSquared = glm::dot(axis, axis);
        if (lengthSquared < 1.0e-10f) return true;
        axis /= std::sqrt(lengthSquared);
        const float radiusOnA = halfA.x * std::abs(glm::dot(axesA[0], axis)) +
                                halfA.y * std::abs(glm::dot(axesA[1], axis)) +
                                halfA.z * std::abs(glm::dot(axesA[2], axis));
        const float radiusOnB = halfB.x * std::abs(glm::dot(axesB[0], axis)) +
                                halfB.y * std::abs(glm::dot(axesB[1], axis)) +
                                halfB.z * std::abs(glm::dot(axesB[2], axis));
        const float signedDistance = glm::dot(delta, axis);
        const float overlap = radiusOnA + radiusOnB - std::abs(signedDistance);
        if (overlap < -1.0e-5f) return false;
        if (overlap < minimumOverlap) {
            minimumOverlap = overlap;
            minimumAxis = signedDistance < 0.0f ? -axis : axis;
        }
        return true;
    };
    for (glm::vec3 axis : axesA) if (!testAxis(axis)) return false;
    for (glm::vec3 axis : axesB) if (!testAxis(axis)) return false;
    for (glm::vec3 axisA : axesA)
        for (glm::vec3 axisB : axesB)
            if (!testAxis(glm::cross(axisA, axisB))) return false;

    contact.normal = minimumAxis;
    contact.penetrationDepth = std::max(0.0f, minimumOverlap);
    const glm::vec3 pointA = obb_support_point(centerA, halfA, rotationA, contact.normal);
    const glm::vec3 pointB = obb_support_point(centerB, halfB, rotationB, -contact.normal);
    contact.point = (pointA + pointB) * 0.5f;
    return true;
}

struct AabbBounds { glm::vec3 minimum; glm::vec3 maximum; };

AabbBounds collider_bounds(const Scene& scene, uint32_t colliderDense) {
    const uint32_t entity = scene.colliderEntityIndexByDense[colliderDense];
    const uint32_t transform = scene.denseIndexByEntity[entity];
    glm::vec3 halfExtents;
    if (static_cast<ColliderType>(scene.colliderTypes[colliderDense]) == ColliderType::Sphere) {
        const float radius = scene.colliderRadii[colliderDense] * max_abs_component(glm::abs(scene.scales[transform]));
        halfExtents = glm::vec3(radius);
    } else {
        halfExtents = scene.colliderWorldHalfExtents[colliderDense];
    }
    const glm::vec3 center = scene.colliderWorldCenters[colliderDense];
    return {center - halfExtents, center + halfExtents};
}

bool bounds_overlap(const AabbBounds& lhs, const AabbBounds& rhs) {
    return lhs.minimum.x <= rhs.maximum.x && lhs.maximum.x >= rhs.minimum.x &&
           lhs.minimum.y <= rhs.maximum.y && lhs.maximum.y >= rhs.minimum.y &&
           lhs.minimum.z <= rhs.maximum.z && lhs.maximum.z >= rhs.minimum.z;
}

AabbBounds node_bounds(const BroadPhaseNode& node) {
    return {node.minimum, node.maximum};
}

uint32_t build_bvh_node(const Scene& scene, std::vector<BroadPhaseNode>& nodes,
                        std::vector<uint32_t>& colliderIndices, size_t begin, size_t end,
                        uint32_t parent = 0xFFFFFFFFu) {
    const uint32_t nodeIndex = static_cast<uint32_t>(nodes.size());
    nodes.emplace_back();
    nodes[nodeIndex].parent = parent;
    AabbBounds bounds = collider_bounds(scene, colliderIndices[begin]);
    glm::vec3 centroidMinimum = (bounds.minimum + bounds.maximum) * 0.5f;
    glm::vec3 centroidMaximum = centroidMinimum;
    for (size_t i = begin + 1; i < end; ++i) {
        const AabbBounds item = collider_bounds(scene, colliderIndices[i]);
        bounds.minimum = glm::min(bounds.minimum, item.minimum);
        bounds.maximum = glm::max(bounds.maximum, item.maximum);
        const glm::vec3 centroid = (item.minimum + item.maximum) * 0.5f;
        centroidMinimum = glm::min(centroidMinimum, centroid);
        centroidMaximum = glm::max(centroidMaximum, centroid);
    }
    nodes[nodeIndex].minimum = bounds.minimum;
    nodes[nodeIndex].maximum = bounds.maximum;
    if (end - begin == 1) {
        nodes[nodeIndex].colliderDense = colliderIndices[begin];
        return nodeIndex;
    }

    const glm::vec3 spread = centroidMaximum - centroidMinimum;
    const int axis = spread.y > spread.x && spread.y >= spread.z ? 1 : (spread.z > spread.x ? 2 : 0);
    const size_t middle = begin + (end - begin) / 2;
    auto coordinate = [axis](glm::vec3 point) { return axis == 0 ? point.x : (axis == 1 ? point.y : point.z); };
    std::nth_element(colliderIndices.begin() + begin, colliderIndices.begin() + middle,
                     colliderIndices.begin() + end, [&](uint32_t lhs, uint32_t rhs) {
        const AabbBounds lhsBounds = collider_bounds(scene, lhs);
        const AabbBounds rhsBounds = collider_bounds(scene, rhs);
        return coordinate((lhsBounds.minimum + lhsBounds.maximum) * 0.5f) <
               coordinate((rhsBounds.minimum + rhsBounds.maximum) * 0.5f);
    });
    const uint32_t left = build_bvh_node(scene, nodes, colliderIndices, begin, middle, nodeIndex);
    const uint32_t right = build_bvh_node(scene, nodes, colliderIndices, middle, end, nodeIndex);
    nodes[nodeIndex].left = left;
    nodes[nodeIndex].right = right;
    return nodeIndex;
}

void build_bvh(const Scene& scene, std::vector<BroadPhaseNode>& nodes,
               std::vector<uint32_t>& colliderIndices) {
    nodes.clear();
    if (colliderIndices.empty()) return;
    nodes.reserve(colliderIndices.size() * 2 - 1);
    build_bvh_node(scene, nodes, colliderIndices, 0, colliderIndices.size());
}

bool refit_bvh_leaf(const Scene& scene, std::vector<BroadPhaseNode>& nodes,
                    const std::vector<uint32_t>& leafNodeByCollider, uint32_t colliderDense) {
    if (colliderDense >= leafNodeByCollider.size()) return false;
    uint32_t nodeIndex = leafNodeByCollider[colliderDense];
    if (nodeIndex == 0xFFFFFFFFu || nodeIndex >= nodes.size()) return false;
    const AabbBounds leafBounds = collider_bounds(scene, colliderDense);
    nodes[nodeIndex].minimum = leafBounds.minimum;
    nodes[nodeIndex].maximum = leafBounds.maximum;
    nodeIndex = nodes[nodeIndex].parent;
    while (nodeIndex != 0xFFFFFFFFu) {
        const uint32_t left = nodes[nodeIndex].left;
        const uint32_t right = nodes[nodeIndex].right;
        nodes[nodeIndex].minimum = glm::min(nodes[left].minimum, nodes[right].minimum);
        nodes[nodeIndex].maximum = glm::max(nodes[left].maximum, nodes[right].maximum);
        nodeIndex = nodes[nodeIndex].parent;
    }
    return true;
}

template<typename Callback>
void query_bvh(const std::vector<BroadPhaseNode>& nodes, const AabbBounds& query,
               uint32_t& nodeVisits, Callback&& callback) {
    if (nodes.empty()) return;
    std::array<uint32_t, 64> stack{};
    size_t stackSize = 1;
    stack[0] = 0;
    while (stackSize != 0) {
        const BroadPhaseNode& node = nodes[stack[--stackSize]];
        ++nodeVisits;
        if (!bounds_overlap(node_bounds(node), query)) continue;
        if (node.colliderDense != MAX_COLLIDERS) callback(node.colliderDense);
        else {
            stack[stackSize++] = node.left;
            stack[stackSize++] = node.right;
        }
    }
}

bool ray_intersects_aabb(glm::vec3 origin, glm::vec3 direction, const AabbBounds& bounds,
                         float maxDistance, float& nearDistance, float& farDistance,
                         glm::vec3* nearNormal = nullptr, glm::vec3* farNormal = nullptr) {
    nearDistance = 0.0f;
    farDistance = maxDistance;
    glm::vec3 enterNormal(0.0f);
    glm::vec3 exitNormal(0.0f);
    for (int axis = 0; axis < 3; ++axis) {
        const float o = axis == 0 ? origin.x : (axis == 1 ? origin.y : origin.z);
        const float d = axis == 0 ? direction.x : (axis == 1 ? direction.y : direction.z);
        const float low = axis == 0 ? bounds.minimum.x : (axis == 1 ? bounds.minimum.y : bounds.minimum.z);
        const float high = axis == 0 ? bounds.maximum.x : (axis == 1 ? bounds.maximum.y : bounds.maximum.z);
        if (std::abs(d) < 1.0e-8f) {
            if (o < low || o > high) return false;
            continue;
        }
        float first = (low - o) / d;
        float second = (high - o) / d;
        glm::vec3 firstNormal(0.0f), secondNormal(0.0f);
        if (axis == 0) { firstNormal.x = -1.0f; secondNormal.x = 1.0f; }
        if (axis == 1) { firstNormal.y = -1.0f; secondNormal.y = 1.0f; }
        if (axis == 2) { firstNormal.z = -1.0f; secondNormal.z = 1.0f; }
        if (first > second) {
            std::swap(first, second);
            std::swap(firstNormal, secondNormal);
        }
        if (first > nearDistance) {
            nearDistance = first;
            enterNormal = firstNormal;
        }
        if (second < farDistance) {
            farDistance = second;
            exitNormal = secondNormal;
        }
        if (nearDistance > farDistance) return false;
    }
    if (farDistance < 0.0f || nearDistance > maxDistance) return false;
    if (nearNormal) *nearNormal = enterNormal;
    if (farNormal) *farNormal = exitNormal;
    return true;
}

bool ray_intersects_sphere(glm::vec3 origin, glm::vec3 direction, glm::vec3 center,
                           float radius, float maxDistance, float& distance, glm::vec3& normal) {
    const glm::vec3 offset = origin - center;
    const float b = glm::dot(offset, direction);
    const float c = glm::dot(offset, offset) - radius * radius;
    const float discriminant = b * b - c;
    if (discriminant < 0.0f) return false;
    const float root = std::sqrt(discriminant);
    distance = -b - root;
    if (distance < 0.0f) distance = -b + root;
    if (distance < 0.0f || distance > maxDistance) return false;
    const glm::vec3 hitPosition = origin + direction * distance;
    normal = glm::normalize(hitPosition - center);
    return true;
}
}

void SceneManager::init(Scene* s) {
    if (_dispatchingCollisionEvents) return;
    _scene = s;
    _staticCollisionPairs.clear();
    _previousDynamicCollisionPairs.clear();
    _currentDynamicCollisionPairs.clear();
    _pendingCollisionEvents.clear();
    _deferredCommands.clear();
    _pendingCollisionEvents.reserve(64);
    _deferredCommands.reserve(32);
    _staticCollisionPairsDirty = true;
    _staticTree.clear();
    _dynamicTree.clear();
    _dynamicLeafNodeByCollider.assign(MAX_COLLIDERS, 0xFFFFFFFFu);
    _staticColliderIndices.clear();
    _dynamicColliderIndices.clear();
    _candidatePairs.clear();
    _collisionStats = {};
    _lastStaticRebuildCandidates = 0;
    _lastStaticRebuildFilteredPairs = 0;
    _lastStaticRebuildNarrowPhaseTests = 0;
    _useBruteForceBroadPhase = false;
    _dynamicTreeStructureDirty = true;
    _dynamicTreeBoundsDirty = true;
    _dynamicTreeUpdateCounter = 0;
    if (!_scene) return;
    for (uint32_t i = 0; i < MAX_ENTITIES; ++i) {
        _scene->colliderDenseIndexByEntity[i] = MAX_COLLIDERS;
    }
}

uint32_t SceneManager::add_mesh(Mesh mesh){
    uint32_t id = _scene->meshCount++;
    _scene->meshes[id] = mesh;
    return id;
}

uint32_t SceneManager::add_material(Material material){
    uint32_t id = _scene->matCount++;
    _scene->materials[id] = material;
    return id;
}

EntityId SceneManager::spawn(glm::vec3 pos, glm::quat rot,
                             glm::vec3 scale, uint32_t mesh, uint32_t material){
    if (_dispatchingCollisionEvents || !_scene || _scene->count >= MAX_ENTITIES ||
        mesh >= _scene->meshCount || material >= _scene->matCount ||
        !finite_vec3(pos) || !finite_vec3(scale) || !finite_quat(rot) ||
        !std::isfinite(glm::dot(rot, rot)) || glm::dot(rot, rot) <= 1.0e-12f) {
        return {};
    }

    uint32_t entityIndex;
    if (_scene->freeCount > 0) {
        entityIndex = _scene->freeEntityIndices[--_scene->freeCount];
    } else {
        if (_scene->nextEntityIndex >= MAX_ENTITIES) return {};
        entityIndex = _scene->nextEntityIndex++;
    }

    const uint32_t denseIndex = _scene->count++;
    if (_scene->generations[entityIndex] == 0) {
        _scene->generations[entityIndex] = 1;
    }

    _scene->positions[denseIndex] = pos;
    _scene->rotations[denseIndex] = glm::normalize(rot);
    _scene->scales[denseIndex] = scale;
    _scene->meshIdx[denseIndex] = static_cast<uint8_t>(mesh);
    _scene->matIdx[denseIndex] = static_cast<uint8_t>(material);
    _scene->collisionDebugColors[denseIndex] = static_cast<uint8_t>(CollisionDebugColor::None);
    _scene->entityIndexByDense[denseIndex] = entityIndex;
    _scene->denseIndexByEntity[entityIndex] = denseIndex;

    return {entityIndex, _scene->generations[entityIndex]};
}

bool SceneManager::is_alive(EntityId id) const {
    if (!_scene || !id || id.index >= _scene->nextEntityIndex ||
        _scene->generations[id.index] != id.generation) {
        return false;
    }

    const uint32_t denseIndex = _scene->denseIndexByEntity[id.index];
    return denseIndex < _scene->count &&
           _scene->entityIndexByDense[denseIndex] == id.index;
}

EntityId SceneManager::entity_at_dense(uint32_t denseIndex) const {
    if (!_scene || denseIndex >= _scene->count) return {};
    const uint32_t entityIndex = _scene->entityIndexByDense[denseIndex];
    return {entityIndex, _scene->generations[entityIndex]};
}

bool SceneManager::get_transform(EntityId id, EntityTransform& outTransform) const {
    if (!is_alive(id)) return false;
    const uint32_t denseIndex = _scene->denseIndexByEntity[id.index];
    outTransform.position = _scene->positions[denseIndex];
    outTransform.rotation = _scene->rotations[denseIndex];
    outTransform.scale = _scene->scales[denseIndex];
    return true;
}

bool SceneManager::get_up_vectors(EntityId id, glm::vec3& outWorldUp, glm::vec3& outLocalUp) const {
    if (!is_alive(id)) return false;
    const uint32_t denseIndex = _scene->denseIndexByEntity[id.index];
    outWorldUp = WorldUp;
    outLocalUp = glm::normalize(_scene->rotations[denseIndex] * outWorldUp);
    return true;
}
bool SceneManager::set_transform(EntityId id, const EntityTransform& transform) {
    if (_dispatchingCollisionEvents || !is_alive(id) || !valid_transform(transform)) return false;

    const uint32_t denseIndex = _scene->denseIndexByEntity[id.index];
    _scene->positions[denseIndex] = transform.position;
    _scene->rotations[denseIndex] = glm::normalize(transform.rotation);
    _scene->scales[denseIndex] = transform.scale;
    const uint32_t colliderDense = _scene->colliderDenseIndexByEntity[id.index];
    if (colliderDense < _scene->colliderCount && _scene->colliderEntityIndexByDense[colliderDense] == id.index) {
        _scene->colliderBoundsDirty[colliderDense] = 1;
        if (_scene->colliderIsStatic[colliderDense]) _staticCollisionPairsDirty = true;
        else _dynamicTreeBoundsDirty = true;
    }
    return true;
}

bool SceneManager::get_snapshot(EntityId id, EntitySnapshot& outSnapshot) const {
    if (!get_transform(id, outSnapshot.transform)) return false;

    const uint32_t denseIndex = _scene->denseIndexByEntity[id.index];
    outSnapshot.meshIndex = _scene->meshIdx[denseIndex];
    outSnapshot.materialIndex = _scene->matIdx[denseIndex];
    outSnapshot.collisionDebugColor = static_cast<CollisionDebugColor>(_scene->collisionDebugColors[denseIndex]);
    const uint32_t colliderDense = _scene->colliderDenseIndexByEntity[id.index];
    outSnapshot.hasCollider = colliderDense < _scene->colliderCount &&
        _scene->colliderEntityIndexByDense[colliderDense] == id.index;
    if (outSnapshot.hasCollider) {
        outSnapshot.colliderStatic = _scene->colliderIsStatic[colliderDense] != 0;
        outSnapshot.colliderCategoryBits = _scene->colliderCategoryBits[colliderDense];
        outSnapshot.colliderMaskBits = _scene->colliderMaskBits[colliderDense];
        outSnapshot.colliderType = static_cast<ColliderType>(_scene->colliderTypes[colliderDense]);
        outSnapshot.colliderLocalCenter = _scene->colliderLocalCenters[colliderDense];
        outSnapshot.colliderLocalHalfExtents = _scene->colliderLocalHalfExtents[colliderDense];
        outSnapshot.colliderRadius = _scene->colliderRadii[colliderDense];
    }
    return true;
}

bool SceneManager::restore_entity(EntityId id, const EntitySnapshot& snapshot) {
    if (_dispatchingCollisionEvents || !_scene || !id || id.index >= _scene->nextEntityIndex ||
        _scene->count >= MAX_ENTITIES || snapshot.meshIndex >= _scene->meshCount ||
        snapshot.materialIndex >= _scene->matCount || !valid_transform(snapshot.transform)) {
        return false;
    }

    uint32_t expectedGeneration = id.generation + 1;
    if (expectedGeneration == 0) ++expectedGeneration;
    if (_scene->generations[id.index] != expectedGeneration) return false;

    uint32_t freeSlot = _scene->freeCount;
    for (uint32_t i = 0; i < _scene->freeCount; ++i) {
        if (_scene->freeEntityIndices[i] == id.index) {
            freeSlot = i;
            break;
        }
    }
    if (freeSlot == _scene->freeCount) return false;

    for (uint32_t i = 0; i < _scene->count; ++i) {
        if (_scene->entityIndexByDense[i] == id.index) return false;
    }

    for (uint32_t i = freeSlot + 1; i < _scene->freeCount; ++i) {
        _scene->freeEntityIndices[i - 1] = _scene->freeEntityIndices[i];
    }
    --_scene->freeCount;

    const uint32_t denseIndex = _scene->count++;
    _scene->generations[id.index] = id.generation;
    _scene->positions[denseIndex] = snapshot.transform.position;
    _scene->rotations[denseIndex] = glm::normalize(snapshot.transform.rotation);
    _scene->scales[denseIndex] = snapshot.transform.scale;
    _scene->meshIdx[denseIndex] = static_cast<uint8_t>(snapshot.meshIndex);
    _scene->matIdx[denseIndex] = static_cast<uint8_t>(snapshot.materialIndex);
    _scene->collisionDebugColors[denseIndex] = static_cast<uint8_t>(snapshot.collisionDebugColor);
    _scene->entityIndexByDense[denseIndex] = id.index;
    _scene->denseIndexByEntity[id.index] = denseIndex;
    if (snapshot.hasCollider) {
        bool colliderRestored = false;
        if (snapshot.colliderType == ColliderType::Sphere) {
            colliderRestored = add_sphere_collider(id, snapshot.colliderRadius, snapshot.colliderLocalCenter,
                snapshot.colliderStatic, snapshot.colliderCategoryBits, snapshot.colliderMaskBits);
        } else if (snapshot.colliderType == ColliderType::Aabb) {
            colliderRestored = add_aabb_collider(id, snapshot.colliderLocalHalfExtents, snapshot.colliderLocalCenter,
                snapshot.colliderStatic, snapshot.colliderCategoryBits, snapshot.colliderMaskBits);
        }
        if (!colliderRestored) {
            --_scene->count;
            _scene->generations[id.index] = expectedGeneration;
            _scene->freeEntityIndices[_scene->freeCount++] = id.index;
            return false;
        }
    }
    return true;
}

void SceneManager::despawn(EntityId id){
    if (_dispatchingCollisionEvents || !is_alive(id)) return;

    remove_collider(id);

    const uint32_t denseIndex = _scene->denseIndexByEntity[id.index];
    const uint32_t lastDenseIndex = _scene->count - 1;

    if (denseIndex != lastDenseIndex) {
        const uint32_t movedEntityIndex = _scene->entityIndexByDense[lastDenseIndex];
        _scene->positions[denseIndex] = _scene->positions[lastDenseIndex];
        _scene->rotations[denseIndex] = _scene->rotations[lastDenseIndex];
        _scene->scales[denseIndex] = _scene->scales[lastDenseIndex];
        _scene->meshIdx[denseIndex] = _scene->meshIdx[lastDenseIndex];
        _scene->matIdx[denseIndex] = _scene->matIdx[lastDenseIndex];
        _scene->collisionDebugColors[denseIndex] = _scene->collisionDebugColors[lastDenseIndex];
        _scene->entityIndexByDense[denseIndex] = movedEntityIndex;
        _scene->denseIndexByEntity[movedEntityIndex] = denseIndex;
    }

    --_scene->count;
    ++_scene->generations[id.index];
    if (_scene->generations[id.index] == 0) {
        ++_scene->generations[id.index];
    }
    _scene->freeEntityIndices[_scene->freeCount++] = id.index;
}

bool SceneManager::add_sphere_collider(EntityId id, float radius, glm::vec3 localCenter, bool isStatic,
                                       uint32_t categoryBits, uint32_t maskBits) {
    if (_dispatchingCollisionEvents || !_scene || !is_alive(id) || !std::isfinite(radius) || radius < 0.0f || !finite_vec3(localCenter)) return false;
    if (!remove_collider(id) && _scene->colliderCount >= MAX_COLLIDERS) return false;
    const uint32_t dense = _scene->colliderCount++;
    _scene->colliderEntityIndexByDense[dense] = id.index;
    _scene->colliderDenseIndexByEntity[id.index] = dense;
    _scene->colliderTypes[dense] = static_cast<uint8_t>(ColliderType::Sphere);
    _scene->colliderLocalCenters[dense] = localCenter;
    _scene->colliderRadii[dense] = radius;
    _scene->colliderIsStatic[dense] = isStatic ? 1 : 0;
    _scene->colliderBoundsDirty[dense] = 1;
    _scene->colliderCategoryBits[dense] = categoryBits;
    _scene->colliderMaskBits[dense] = maskBits;
    _staticCollisionPairsDirty = true;
    _dynamicTreeStructureDirty = true;
    _dynamicTreeBoundsDirty = true;
    return true;
}

bool SceneManager::add_aabb_collider(EntityId id, glm::vec3 halfExtents, glm::vec3 localCenter, bool isStatic,
                                     uint32_t categoryBits, uint32_t maskBits) {
    if (_dispatchingCollisionEvents || !_scene || !is_alive(id) || !finite_vec3(halfExtents) || !finite_vec3(localCenter) ||
        glm::any(glm::lessThan(halfExtents, glm::vec3(0.0f)))) return false;
    if (!remove_collider(id) && _scene->colliderCount >= MAX_COLLIDERS) return false;
    const uint32_t dense = _scene->colliderCount++;
    _scene->colliderEntityIndexByDense[dense] = id.index;
    _scene->colliderDenseIndexByEntity[id.index] = dense;
    _scene->colliderTypes[dense] = static_cast<uint8_t>(ColliderType::Aabb);
    _scene->colliderLocalCenters[dense] = localCenter;
    _scene->colliderLocalHalfExtents[dense] = halfExtents;
    _scene->colliderIsStatic[dense] = isStatic ? 1 : 0;
    _scene->colliderBoundsDirty[dense] = 1;
    _scene->colliderCategoryBits[dense] = categoryBits;
    _scene->colliderMaskBits[dense] = maskBits;
    _staticCollisionPairsDirty = true;
    _dynamicTreeStructureDirty = true;
    _dynamicTreeBoundsDirty = true;
    return true;
}

bool SceneManager::set_collider_static(EntityId id, bool isStatic) {
    if (_dispatchingCollisionEvents || !_scene || !is_alive(id)) return false;
    const uint32_t dense = _scene->colliderDenseIndexByEntity[id.index];
    if (dense >= _scene->colliderCount || _scene->colliderEntityIndexByDense[dense] != id.index) return false;
    const uint8_t value = isStatic ? 1 : 0;
    if (_scene->colliderIsStatic[dense] != value) {
        _scene->colliderIsStatic[dense] = value;
        _scene->colliderBoundsDirty[dense] = 1;
        _staticCollisionPairsDirty = true;
        _dynamicTreeStructureDirty = true;
        _dynamicTreeBoundsDirty = true;
    }
    return true;
}

bool SceneManager::set_collision_filter(EntityId id, uint32_t categoryBits, uint32_t maskBits) {
    if (_dispatchingCollisionEvents || !_scene || !is_alive(id)) return false;
    const uint32_t dense = _scene->colliderDenseIndexByEntity[id.index];
    if (dense >= _scene->colliderCount || _scene->colliderEntityIndexByDense[dense] != id.index) return false;
    if (_scene->colliderCategoryBits[dense] != categoryBits || _scene->colliderMaskBits[dense] != maskBits) {
        _scene->colliderCategoryBits[dense] = categoryBits;
        _scene->colliderMaskBits[dense] = maskBits;
        if (_scene->colliderIsStatic[dense]) _staticCollisionPairsDirty = true;
    }
    return true;
}

bool SceneManager::get_collision_filter(EntityId id, uint32_t& outCategoryBits, uint32_t& outMaskBits) const {
    if (!_scene || !is_alive(id)) return false;
    const uint32_t dense = _scene->colliderDenseIndexByEntity[id.index];
    if (dense >= _scene->colliderCount || _scene->colliderEntityIndexByDense[dense] != id.index) return false;
    outCategoryBits = _scene->colliderCategoryBits[dense];
    outMaskBits = _scene->colliderMaskBits[dense];
    return true;
}

bool SceneManager::set_collision_debug_color(EntityId id, CollisionDebugColor color) {
    if (!is_alive(id)) return false;
    _scene->collisionDebugColors[_scene->denseIndexByEntity[id.index]] = static_cast<uint8_t>(color);
    return true;
}

bool SceneManager::get_collider_static(EntityId id, bool& outIsStatic) const {
    if (!_scene || !is_alive(id)) return false;
    const uint32_t dense = _scene->colliderDenseIndexByEntity[id.index];
    if (dense >= _scene->colliderCount || _scene->colliderEntityIndexByDense[dense] != id.index) return false;
    outIsStatic = _scene->colliderIsStatic[dense] != 0;
    return true;
}

bool SceneManager::remove_collider(EntityId id) {
    if (_dispatchingCollisionEvents || !_scene || !is_alive(id)) return false;
    const uint32_t dense = _scene->colliderDenseIndexByEntity[id.index];
    if (dense >= _scene->colliderCount || _scene->colliderEntityIndexByDense[dense] != id.index) return false;
    const uint32_t last = --_scene->colliderCount;
    _staticCollisionPairsDirty = true;
    _dynamicTreeStructureDirty = true;
    _dynamicTreeBoundsDirty = true;
    if (dense != last) {
        const uint32_t movedEntity = _scene->colliderEntityIndexByDense[last];
        _scene->colliderLocalCenters[dense] = _scene->colliderLocalCenters[last];
        _scene->colliderLocalHalfExtents[dense] = _scene->colliderLocalHalfExtents[last];
        _scene->colliderWorldCenters[dense] = _scene->colliderWorldCenters[last];
        _scene->colliderWorldHalfExtents[dense] = _scene->colliderWorldHalfExtents[last];
        _scene->colliderRadii[dense] = _scene->colliderRadii[last];
        _scene->colliderTypes[dense] = _scene->colliderTypes[last];
        _scene->colliderIsStatic[dense] = _scene->colliderIsStatic[last];
        _scene->colliderBoundsDirty[dense] = _scene->colliderBoundsDirty[last];
        _scene->colliderCategoryBits[dense] = _scene->colliderCategoryBits[last];
        _scene->colliderMaskBits[dense] = _scene->colliderMaskBits[last];
        _scene->colliderEntityIndexByDense[dense] = movedEntity;
        _scene->colliderDenseIndexByEntity[movedEntity] = dense;
    }
    _scene->colliderDenseIndexByEntity[id.index] = MAX_COLLIDERS;
    return true;
}

void SceneManager::defer_set_transform(EntityId id, const EntityTransform& transform) {
    DeferredCommand command{};
    command.type = DeferredCommandType::SetTransform;
    command.entity = id;
    command.transform = transform;
    _deferredCommands.push_back(command);
}

void SceneManager::defer_despawn(EntityId id) {
    DeferredCommand command{};
    command.type = DeferredCommandType::Despawn;
    command.entity = id;
    _deferredCommands.push_back(command);
}

void SceneManager::defer_add_sphere_collider(EntityId id, float radius, glm::vec3 localCenter,
                                             bool isStatic, uint32_t categoryBits, uint32_t maskBits) {
    DeferredCommand command{};
    command.type = DeferredCommandType::AddSphereCollider;
    command.entity = id;
    command.radius = radius;
    command.localCenter = localCenter;
    command.isStatic = isStatic;
    command.categoryBits = categoryBits;
    command.maskBits = maskBits;
    _deferredCommands.push_back(command);
}

void SceneManager::defer_add_aabb_collider(EntityId id, glm::vec3 halfExtents, glm::vec3 localCenter,
                                           bool isStatic, uint32_t categoryBits, uint32_t maskBits) {
    DeferredCommand command{};
    command.type = DeferredCommandType::AddAabbCollider;
    command.entity = id;
    command.halfExtents = halfExtents;
    command.localCenter = localCenter;
    command.isStatic = isStatic;
    command.categoryBits = categoryBits;
    command.maskBits = maskBits;
    _deferredCommands.push_back(command);
}

void SceneManager::defer_remove_collider(EntityId id) {
    DeferredCommand command{};
    command.type = DeferredCommandType::RemoveCollider;
    command.entity = id;
    _deferredCommands.push_back(command);
}

void SceneManager::defer_set_collider_static(EntityId id, bool isStatic) {
    DeferredCommand command{};
    command.type = DeferredCommandType::SetColliderStatic;
    command.entity = id;
    command.isStatic = isStatic;
    _deferredCommands.push_back(command);
}

void SceneManager::defer_set_collision_filter(EntityId id, uint32_t categoryBits, uint32_t maskBits) {
    DeferredCommand command{};
    command.type = DeferredCommandType::SetCollisionFilter;
    command.entity = id;
    command.categoryBits = categoryBits;
    command.maskBits = maskBits;
    _deferredCommands.push_back(command);
}

void SceneManager::apply_deferred_commands() {
    if (_dispatchingCollisionEvents) return;
    for (const DeferredCommand& command : _deferredCommands) {
        switch (command.type) {
            case DeferredCommandType::SetTransform:
                set_transform(command.entity, command.transform);
                break;
            case DeferredCommandType::Despawn:
                despawn(command.entity);
                break;
            case DeferredCommandType::AddSphereCollider:
                add_sphere_collider(command.entity, command.radius, command.localCenter,
                                    command.isStatic, command.categoryBits, command.maskBits);
                break;
            case DeferredCommandType::AddAabbCollider:
                add_aabb_collider(command.entity, command.halfExtents, command.localCenter,
                                  command.isStatic, command.categoryBits, command.maskBits);
                break;
            case DeferredCommandType::RemoveCollider:
                remove_collider(command.entity);
                break;
            case DeferredCommandType::SetColliderStatic:
                set_collider_static(command.entity, command.isStatic);
                break;
            case DeferredCommandType::SetCollisionFilter:
                set_collision_filter(command.entity, command.categoryBits, command.maskBits);
                break;
        }
    }
    _deferredCommands.clear();
}

void SceneManager::emit_collision_event(CollisionEventType type, const CollisionPair& pair) {
    switch (type) {
        case CollisionEventType::Enter: ++_collisionStats.enterEvents; break;
        case CollisionEventType::Stay: ++_collisionStats.stayEvents; break;
        case CollisionEventType::Exit: ++_collisionStats.exitEvents; break;
    }
    if (!_collisionListener) return;
    CollisionEvent event{type, pair};
    if (type != CollisionEventType::Exit &&
        _collisionListener->requires_contact_data(type, pair) && _scene)
        event.hasContact = compute_collision_contact(*_scene, pair.first, pair.second, event.contact);
    _pendingCollisionEvents.push_back(event);
}

void SceneManager::detect_collisions() {
    if (!_scene || _dispatchingCollisionEvents) return;
    _pendingCollisionEvents.clear();
    using Clock = std::chrono::steady_clock;
    _collisionStats = {};
    _collisionStats.staticRebuildCandidates = _lastStaticRebuildCandidates;
    _collisionStats.staticRebuildFilteredPairs = _lastStaticRebuildFilteredPairs;
    _collisionStats.staticRebuildNarrowPhaseTests = _lastStaticRebuildNarrowPhaseTests;
    const uint32_t count = _scene->colliderCount;
    _collisionStats.colliderCount = count;
    const auto boundsStart = Clock::now();
    for (uint32_t i = 0; i < count; ++i) {
        if (!_scene->colliderBoundsDirty[i]) continue;
        const uint32_t entityA = _scene->colliderEntityIndexByDense[i];
        const uint32_t transformA = _scene->denseIndexByEntity[entityA];
        const glm::quat rotationA = _scene->rotations[transformA];
        const glm::vec3 scaleA = _scene->scales[transformA];
        _scene->colliderWorldCenters[i] = _scene->positions[transformA] + rotationA * (_scene->colliderLocalCenters[i] * scaleA);
        const auto typeA = static_cast<ColliderType>(_scene->colliderTypes[i]);
        if (typeA == ColliderType::Sphere) {
            _scene->colliderRadii[i] = std::abs(_scene->colliderRadii[i]);
            // Radius is local-space; scale is applied during each query below.
        } else {
            const glm::mat3 rotationMatrix = glm::mat3_cast(rotationA);
            const glm::mat3 absoluteRotation(glm::abs(rotationMatrix[0]), glm::abs(rotationMatrix[1]), glm::abs(rotationMatrix[2]));
            const glm::vec3 localHalf = _scene->colliderLocalHalfExtents[i];
            const glm::vec3 scaledHalf = localHalf * glm::abs(scaleA);
            _scene->colliderWorldHalfExtents[i] = absoluteRotation * scaledHalf;
        }
        if (!_scene->colliderIsStatic[i] && !_dynamicTreeStructureDirty) {
            if (refit_bvh_leaf(*_scene, _dynamicTree, _dynamicLeafNodeByCollider, i)) {
                ++_collisionStats.dynamicLeavesRefit;
            } else {
                _dynamicTreeStructureDirty = true;
            }
        }
        _scene->colliderBoundsDirty[i] = 0;
    }
    _collisionStats.broadPhaseMilliseconds = std::chrono::duration<double, std::milli>(Clock::now() - boundsStart).count();

    auto pair_overlaps = [&](uint32_t i, uint32_t j) {
        const uint32_t entityA = _scene->colliderEntityIndexByDense[i];
        const uint32_t entityB = _scene->colliderEntityIndexByDense[j];
        const uint32_t transformA = _scene->denseIndexByEntity[entityA];
        const uint32_t transformB = _scene->denseIndexByEntity[entityB];
        const auto typeA = static_cast<ColliderType>(_scene->colliderTypes[i]);
        const auto typeB = static_cast<ColliderType>(_scene->colliderTypes[j]);
        const float radiusA = _scene->colliderRadii[i] * max_abs_component(glm::abs(_scene->scales[transformA]));
        const float radiusB = _scene->colliderRadii[j] * max_abs_component(glm::abs(_scene->scales[transformB]));
        if (typeA == ColliderType::Sphere && typeB == ColliderType::Sphere) {
            return overlaps_sphere_sphere(_scene->colliderWorldCenters[i], radiusA,
                                          _scene->colliderWorldCenters[j], radiusB);
        }
        if (typeA == ColliderType::Aabb && typeB == ColliderType::Aabb) {
            const glm::vec3 halfA = _scene->colliderLocalHalfExtents[i] * glm::abs(_scene->scales[transformA]);
            const glm::vec3 halfB = _scene->colliderLocalHalfExtents[j] * glm::abs(_scene->scales[transformB]);
            return overlaps_aabb_aabb(_scene->colliderWorldCenters[i], _scene->colliderWorldHalfExtents[i],
                                      _scene->colliderWorldCenters[j], _scene->colliderWorldHalfExtents[j]) &&
                   overlaps_obb_obb(_scene->colliderWorldCenters[i], halfA, _scene->rotations[transformA],
                                    _scene->colliderWorldCenters[j], halfB, _scene->rotations[transformB]);
        }
        if (typeA == ColliderType::Sphere) {
            const glm::vec3 halfB = _scene->colliderLocalHalfExtents[j] * glm::abs(_scene->scales[transformB]);
            return overlaps_sphere_aabb(_scene->colliderWorldCenters[i], radiusA,
                                        _scene->colliderWorldCenters[j], _scene->colliderWorldHalfExtents[j]) &&
                   overlaps_sphere_obb(_scene->colliderWorldCenters[i], radiusA,
                                       _scene->colliderWorldCenters[j], halfB, _scene->rotations[transformB]);
        }
        const glm::vec3 halfA = _scene->colliderLocalHalfExtents[i] * glm::abs(_scene->scales[transformA]);
        return overlaps_sphere_aabb(_scene->colliderWorldCenters[j], radiusB,
                                    _scene->colliderWorldCenters[i], _scene->colliderWorldHalfExtents[i]) &&
               overlaps_sphere_obb(_scene->colliderWorldCenters[j], radiusB,
                                   _scene->colliderWorldCenters[i], halfA, _scene->rotations[transformA]);
    };
    auto pair_filter_allows = [&](uint32_t i, uint32_t j) {
        return (_scene->colliderCategoryBits[i] & _scene->colliderMaskBits[j]) != 0 &&
               (_scene->colliderCategoryBits[j] & _scene->colliderMaskBits[i]) != 0;
    };

    auto append_static_static_candidates = [&](std::vector<CollisionPair>& pairs) {
        uint32_t candidates = 0;
        for (uint32_t i : _staticColliderIndices) {
            const AabbBounds bounds = collider_bounds(*_scene, i);
            query_bvh(_staticTree, bounds, _collisionStats.broadPhaseNodeVisits, [&](uint32_t j) {
                if (j <= i) return;
                ++candidates;
                if (!pair_filter_allows(i, j)) {
                    ++_collisionStats.staticRebuildFilteredPairs;
                    return;
                }
                ++_collisionStats.staticRebuildNarrowPhaseTests;
                if (!pair_overlaps(i, j)) return;
                const uint32_t entityA = _scene->colliderEntityIndexByDense[i];
                const uint32_t entityB = _scene->colliderEntityIndexByDense[j];
                pairs.push_back(canonical_pair(
                    {entityA, _scene->generations[entityA]}, {entityB, _scene->generations[entityB]}));
            });
        }
        _lastStaticRebuildCandidates = candidates;
        _lastStaticRebuildFilteredPairs = _collisionStats.staticRebuildFilteredPairs;
        _lastStaticRebuildNarrowPhaseTests = _collisionStats.staticRebuildNarrowPhaseTests;
        _collisionStats.staticRebuildCandidates = _lastStaticRebuildCandidates;
        _collisionStats.staticRebuildFilteredPairs = _lastStaticRebuildFilteredPairs;
        _collisionStats.staticRebuildNarrowPhaseTests = _lastStaticRebuildNarrowPhaseTests;
        _staticCollisionPairsDirty = false;
    };

    auto emit_pair_diff = [&](const std::vector<CollisionPair>& previous,
                              const std::vector<CollisionPair>& current,
                              bool emitStay) {
        size_t currentIndex = 0, previousIndex = 0;
        while (currentIndex < current.size() || previousIndex < previous.size()) {
            if (previousIndex == previous.size() ||
                (currentIndex < current.size() && pair_less(current[currentIndex], previous[previousIndex]))) {
                emit_collision_event(CollisionEventType::Enter, current[currentIndex++]);
            } else if (currentIndex == current.size() ||
                       pair_less(previous[previousIndex], current[currentIndex])) {
                emit_collision_event(CollisionEventType::Exit, previous[previousIndex++]);
            } else {
                if (emitStay) emit_collision_event(CollisionEventType::Stay, current[currentIndex]);
                ++currentIndex;
                ++previousIndex;
            }
        }
    };

    const auto broadPhaseStart = Clock::now();
    if (_staticCollisionPairsDirty) {
        _collisionStats.staticRebuildCandidates = 0;
        _collisionStats.staticRebuildFilteredPairs = 0;
        _collisionStats.staticRebuildNarrowPhaseTests = 0;
        _staticColliderIndices.clear();
        for (uint32_t i = 0; i < count; ++i) {
            if (_scene->colliderIsStatic[i]) _staticColliderIndices.push_back(i);
        }
        build_bvh(*_scene, _staticTree, _staticColliderIndices);
        std::vector<CollisionPair> rebuiltStaticPairs;
        rebuiltStaticPairs.reserve(_staticCollisionPairs.size());
        append_static_static_candidates(rebuiltStaticPairs);
        std::sort(rebuiltStaticPairs.begin(), rebuiltStaticPairs.end(), pair_less);
        emit_pair_diff(_staticCollisionPairs, rebuiltStaticPairs, false);
        _staticCollisionPairs.swap(rebuiltStaticPairs);
    } else {
        if (_emitStayEvents) {
            for (const CollisionPair& pair : _staticCollisionPairs)
                emit_collision_event(CollisionEventType::Stay, pair);
        }
    }

    const bool periodicRebuild = _dynamicTreeBoundsDirty && ++_dynamicTreeUpdateCounter >= 120;
    if (_dynamicTreeStructureDirty || periodicRebuild) {
        _dynamicColliderIndices.clear();
        for (uint32_t i = 0; i < count; ++i) {
            if (!_scene->colliderIsStatic[i]) _dynamicColliderIndices.push_back(i);
        }
        build_bvh(*_scene, _dynamicTree, _dynamicColliderIndices);
        std::fill(_dynamicLeafNodeByCollider.begin(), _dynamicLeafNodeByCollider.end(), 0xFFFFFFFFu);
        for (uint32_t nodeIndex = 0; nodeIndex < _dynamicTree.size(); ++nodeIndex) {
            const uint32_t colliderDense = _dynamicTree[nodeIndex].colliderDense;
            if (colliderDense != MAX_COLLIDERS) _dynamicLeafNodeByCollider[colliderDense] = nodeIndex;
        }
        _dynamicTreeStructureDirty = false;
        _dynamicTreeUpdateCounter = 0;
        _collisionStats.dynamicTreeRebuilt = true;
    }
    _dynamicTreeBoundsDirty = false;
    _candidatePairs.clear();
    uint32_t rawCandidateCount = 0;
    uint32_t filteredPairCount = 0;
    _collisionStats.bruteForceFallback = _useBruteForceBroadPhase;
    if (_useBruteForceBroadPhase) {
        for (uint32_t i = 0; i < count; ++i) {
            const AabbBounds boundsI = collider_bounds(*_scene, i);
            for (uint32_t j = i + 1; j < count; ++j) {
                if (_scene->colliderIsStatic[i] && _scene->colliderIsStatic[j]) continue;
                if (!bounds_overlap(boundsI, collider_bounds(*_scene, j))) continue;
                ++rawCandidateCount;
                if (pair_filter_allows(i, j)) _candidatePairs.emplace_back(i, j);
                else ++filteredPairCount;
            }
        }
    } else {
        for (uint32_t i : _dynamicColliderIndices) {
            const AabbBounds query = collider_bounds(*_scene, i);
            query_bvh(_staticTree, query, _collisionStats.broadPhaseNodeVisits, [&](uint32_t j) {
                ++rawCandidateCount;
                if (pair_filter_allows(i, j)) _candidatePairs.emplace_back(i, j);
                else ++filteredPairCount;
            });
            query_bvh(_dynamicTree, query, _collisionStats.broadPhaseNodeVisits, [&](uint32_t j) {
                if (j <= i) return;
                ++rawCandidateCount;
                if (pair_filter_allows(i, j)) _candidatePairs.emplace_back(i, j);
                else ++filteredPairCount;
            });
        }
    }
    _collisionStats.broadPhaseMilliseconds +=
        std::chrono::duration<double, std::milli>(Clock::now() - broadPhaseStart).count();
    _collisionStats.candidatePairs = rawCandidateCount;
    _collisionStats.filteredPairs = filteredPairCount;
    _collisionStats.cachedStaticPairCount = static_cast<uint32_t>(_staticCollisionPairs.size());
    const uint64_t possibleMovingPairs = static_cast<uint64_t>(_dynamicColliderIndices.size()) *
        (_staticColliderIndices.size() + (_dynamicColliderIndices.size() - (_dynamicColliderIndices.empty() ? 0 : 1)) / 2);
    if (_useBruteForceBroadPhase) {
        if (possibleMovingPairs == 0 ||
            static_cast<double>(rawCandidateCount) < static_cast<double>(possibleMovingPairs) * 0.20) {
            _useBruteForceBroadPhase = false;
        }
    } else if (possibleMovingPairs >= 64 &&
               static_cast<double>(rawCandidateCount) >= static_cast<double>(possibleMovingPairs) * 0.45) {
        _useBruteForceBroadPhase = true;
    }
    const auto narrowPhaseStart = Clock::now();
    _currentDynamicCollisionPairs.clear();
    _collisionStats.narrowPhaseTests = static_cast<uint32_t>(_candidatePairs.size());
    for (const auto& [i, j] : _candidatePairs) {
        if (!pair_overlaps(i, j)) continue;
        const uint32_t entityA = _scene->colliderEntityIndexByDense[i];
        const uint32_t entityB = _scene->colliderEntityIndexByDense[j];
        _currentDynamicCollisionPairs.push_back(canonical_pair(
            {entityA, _scene->generations[entityA]}, {entityB, _scene->generations[entityB]}));
    }
    _collisionStats.narrowPhaseMilliseconds =
        std::chrono::duration<double, std::milli>(Clock::now() - narrowPhaseStart).count();
    std::sort(_currentDynamicCollisionPairs.begin(), _currentDynamicCollisionPairs.end(), pair_less);
    _currentDynamicCollisionPairs.erase(
        std::unique(_currentDynamicCollisionPairs.begin(), _currentDynamicCollisionPairs.end(), same_pair),
        _currentDynamicCollisionPairs.end());
    emit_pair_diff(_previousDynamicCollisionPairs, _currentDynamicCollisionPairs, _emitStayEvents);
    _collisionStats.pairCount = static_cast<uint32_t>(
        _staticCollisionPairs.size() + _currentDynamicCollisionPairs.size());
    _previousDynamicCollisionPairs.swap(_currentDynamicCollisionPairs);
    _currentDynamicCollisionPairs.clear();

    // Deliver only after broadphase, narrowphase, and pair caches are finalized.
    // Mutating entity/collider state from a callback is rejected until dispatch ends.
    CollisionEventListener* listener = _collisionListener;
    if (listener) {
        _dispatchingCollisionEvents = true;
        try {
            for (const CollisionEvent& event : _pendingCollisionEvents)
                listener->on_collision_event(event);
        } catch (...) {
            _dispatchingCollisionEvents = false;
            _pendingCollisionEvents.clear();
            throw;
        }
        _dispatchingCollisionEvents = false;
    }
    _pendingCollisionEvents.clear();
}

bool SceneManager::raycast(const RayQuery& ray, RayHit& outHit) const {
    if (!_scene || !finite_vec3(ray.origin) || !finite_vec3(ray.direction) ||
        !std::isfinite(ray.maxDistance) || ray.maxDistance <= 0.0f) return false;
    const float directionLengthSquared = glm::dot(ray.direction, ray.direction);
    if (!std::isfinite(directionLengthSquared) || directionLengthSquared <= 1.0e-12f) return false;
    const glm::vec3 direction = ray.direction / std::sqrt(directionLengthSquared);

    bool foundHit = false;
    RayHit closestHit{};
    float closestDistance = ray.maxDistance;
    auto traverse = [&](const std::vector<BroadPhaseNode>& tree) {
        if (tree.empty()) return;
        std::array<uint32_t, 64> stack{};
        size_t stackSize = 1;
        stack[0] = 0;
        while (stackSize != 0) {
            const uint32_t nodeIndex = stack[--stackSize];
            const BroadPhaseNode& node = tree[nodeIndex];
            float nodeNear = 0.0f, nodeFar = 0.0f;
            if (!ray_intersects_aabb(ray.origin, direction, node_bounds(node), closestDistance,
                                     nodeNear, nodeFar)) continue;
            if (node.colliderDense == MAX_COLLIDERS) {
                stack[stackSize++] = node.left;
                stack[stackSize++] = node.right;
                continue;
            }

            const uint32_t collider = node.colliderDense;
            if ((_scene->colliderCategoryBits[collider] & ray.maskBits) == 0) continue;
            const uint32_t entity = _scene->colliderEntityIndexByDense[collider];
            if (entity >= MAX_ENTITIES) continue;
            const uint32_t transform = _scene->denseIndexByEntity[entity];
            if (transform >= _scene->count) continue;
            const auto type = static_cast<ColliderType>(_scene->colliderTypes[collider]);
            float distance = 0.0f;
            glm::vec3 normal(0.0f);
            bool hit = false;
            if (type == ColliderType::Sphere) {
                const float radius = _scene->colliderRadii[collider] *
                    max_abs_component(glm::abs(_scene->scales[transform]));
                hit = ray_intersects_sphere(ray.origin, direction, _scene->colliderWorldCenters[collider],
                                            radius, closestDistance, distance, normal);
            } else {
                const glm::quat rotation = glm::normalize(_scene->rotations[transform]);
                const glm::vec3 localOrigin = glm::conjugate(rotation) *
                    (ray.origin - _scene->colliderWorldCenters[collider]);
                const glm::vec3 localDirection = glm::conjugate(rotation) * direction;
                const glm::vec3 half = _scene->colliderLocalHalfExtents[collider] *
                    glm::abs(_scene->scales[transform]);
                float nearDistance = 0.0f, farDistance = 0.0f;
                glm::vec3 nearNormal(0.0f), farNormal(0.0f);
                hit = ray_intersects_aabb(localOrigin, localDirection,
                    {-half, half}, closestDistance, nearDistance, farDistance, &nearNormal, &farNormal);
                if (hit) {
                    if (nearDistance > 1.0e-6f && glm::dot(nearNormal, nearNormal) > 0.0f) {
                        distance = nearDistance;
                        normal = rotation * nearNormal;
                    } else {
                        distance = farDistance;
                        normal = rotation * farNormal;
                    }
                    hit = distance >= 0.0f && distance <= closestDistance;
                }
            }
            if (!hit || distance >= closestDistance) continue;
            foundHit = true;
            closestDistance = distance;
            closestHit.entity = {entity, _scene->generations[entity]};
            closestHit.distance = distance;
            closestHit.position = ray.origin + direction * distance;
            closestHit.normal = normal;
        }
    };

    traverse(_staticTree);
    traverse(_dynamicTree);
    if (foundHit) outHit = closestHit;
    return foundHit;
}

void SceneManager::update_matrices(float dt){
    if (_dispatchingCollisionEvents || !_scene) return;
    glm::quat spin = glm::angleAxis(1.5f * dt, glm::vec3(0.0f,1.0f,0.0f));
    for(uint32_t i = 0; i < _scene->count; ++i){
        const uint32_t entityIndex = _scene->entityIndexByDense[i];
        const uint32_t colliderDense = _scene->colliderDenseIndexByEntity[entityIndex];
        if (colliderDense < _scene->colliderCount &&
            _scene->colliderEntityIndexByDense[colliderDense] == entityIndex &&
            _scene->colliderIsStatic[colliderDense]) continue;
        _scene->rotations[i] = glm::normalize(spin * _scene->rotations[i]);
        if (colliderDense < _scene->colliderCount &&
            _scene->colliderEntityIndexByDense[colliderDense] == entityIndex) {
            _scene->colliderBoundsDirty[colliderDense] = 1;
            _dynamicTreeBoundsDirty = true;
        }
    }
}

void SceneManager::render(VkCommandBuffer cmd, VkPipelineLayout layout){
    auto& scene = *_scene;

    for(uint32_t i = 0; i < scene.count; ++i){
        glm::mat4 model = glm::mat4(1.0f);
        model = glm::translate(model, scene.positions[i]) *
                glm::mat4_cast(scene.rotations[i]) *
                glm::scale(model, scene.scales[i]);

        const Material& material = scene.materials[scene.matIdx[i]];
        const ObjectPushConstants pushConstants{model, collision_tint(scene.collisionDebugColors[i]), material.baseColor};
        vkCmdPushConstants(cmd, layout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(pushConstants), &pushConstants);

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, material.pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1,
                                &material.descSet, 0, nullptr);

        const Mesh& mesh = scene.meshes[scene.meshIdx[i]];
        VkDeviceSize zero = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &mesh.vertexBuffer, &zero);
        vkCmdBindIndexBuffer(cmd, mesh.indexBuffer,0, mesh.indexType);

        vkCmdDrawIndexed(cmd, mesh.indexCount, 1, 0, 0,0);
    }
}
