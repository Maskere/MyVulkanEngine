#pragma once
#include <glm/glm.hpp>
#include <array>
#include <cstdint>
#include <cstddef>
#include <vector>
#include <utility>
#include "vk_types.h"
#include "components.h"

constexpr uint32_t MAX_ENTITIES = 4096;
constexpr uint32_t MAX_MESHES = 256;
constexpr uint32_t MAX_MATERIALS = 256;
constexpr uint32_t MAX_COLLIDERS = MAX_ENTITIES;

enum class ColliderType : uint8_t { Sphere, Aabb };
enum class CollisionDebugColor : uint8_t { None, Green, Red, Blue };

struct EntityId {
    uint32_t index = MAX_ENTITIES;
    uint32_t generation = 0;

    explicit operator bool() const { return index < MAX_ENTITIES && generation != 0; }
};

struct CollisionPair {
    EntityId first;
    EntityId second;
};

enum class CollisionEventType : uint8_t { Enter, Stay, Exit };

struct CollisionContact {
    // Normal points from CollisionEvent::pair.first toward pair.second.
    // Point is a representative single contact point, not a clipped contact manifold.
    glm::vec3 point{0.0f};
    glm::vec3 normal{0.0f};
    float penetrationDepth = 0.0f;
};

struct CollisionEvent {
    CollisionEventType type = CollisionEventType::Enter;
    CollisionPair pair;
    CollisionContact contact;
    // False for Exit events, listeners that did not request contact data, or stale pairs.
    bool hasContact = false;
};

class CollisionEventListener {
public:
    virtual ~CollisionEventListener() = default;
    // Contact generation costs an additional narrow-phase evaluation per emitted event.
    virtual bool requires_contact_data(CollisionEventType, const CollisionPair&) const { return false; }
    virtual void on_collision_event(const CollisionEvent& event) = 0;
};

struct RayQuery {
    glm::vec3 origin{0.0f};
    glm::vec3 direction{0.0f, 0.0f, 1.0f};
    float maxDistance = 100.0f;
    uint32_t maskBits = 0xFFFFFFFFu;
};

struct RayHit {
    EntityId entity{};
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f};
    float distance = 0.0f;
};

struct CollisionStats {
    uint32_t colliderCount = 0;
    uint32_t candidatePairs = 0;
    uint32_t filteredPairs = 0;
    uint32_t narrowPhaseTests = 0;
    uint32_t pairCount = 0;
    uint32_t cachedStaticPairCount = 0;
    uint32_t staticRebuildFilteredPairs = 0;
    uint32_t enterEvents = 0;
    uint32_t stayEvents = 0;
    uint32_t exitEvents = 0;
    uint32_t staticRebuildCandidates = 0;
    uint32_t staticRebuildNarrowPhaseTests = 0;
    uint32_t broadPhaseNodeVisits = 0;
    uint32_t dynamicLeavesRefit = 0;
    bool dynamicTreeRebuilt = false;
    double broadPhaseMilliseconds = 0.0;
    double narrowPhaseMilliseconds = 0.0;
    bool bruteForceFallback = false;
};

struct EntityTransform {
    glm::vec3 position{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 scale{1.0f};
};

struct EntitySnapshot {
    EntityTransform transform;
    uint32_t meshIndex = 0;
    uint32_t materialIndex = 0;
    bool hasCollider = false;
    bool colliderStatic = false;
    ColliderType colliderType = ColliderType::Aabb;
    glm::vec3 colliderLocalCenter{0.0f};
    glm::vec3 colliderLocalHalfExtents{0.0f};
    float colliderRadius = 0.0f;
    uint32_t colliderCategoryBits = 1;
    uint32_t colliderMaskBits = 0xFFFFFFFFu;
    CollisionDebugColor collisionDebugColor = CollisionDebugColor::None;
};

struct Scene {
    // Component data is packed by dense index for cache-friendly iteration.
    alignas(64) glm::vec3 positions[MAX_ENTITIES];
    alignas(64) glm::quat rotations[MAX_ENTITIES];
    alignas(64) glm::vec3 scales[MAX_ENTITIES];
    alignas(64) uint8_t meshIdx[MAX_ENTITIES];
    alignas(64) uint8_t matIdx[MAX_ENTITIES];
    alignas(64) uint8_t collisionDebugColors[MAX_ENTITIES];
    uint32_t entityIndexByDense[MAX_ENTITIES]{};

    // Stable entity slots map to the current dense component-data slot.
    uint32_t denseIndexByEntity[MAX_ENTITIES]{};
    uint32_t generations[MAX_ENTITIES]{};
    uint32_t freeEntityIndices[MAX_ENTITIES]{};
    uint32_t nextEntityIndex = 0;
    uint32_t freeCount = 0;
    uint32_t count = 0;

    Mesh meshes[MAX_MESHES];
    Material materials[MAX_MATERIALS];
    uint32_t meshCount = 0;
    uint32_t matCount = 0;

    // Collider data is densely packed independently from render components.
    alignas(64) glm::vec3 colliderLocalCenters[MAX_COLLIDERS];
    alignas(64) glm::vec3 colliderLocalHalfExtents[MAX_COLLIDERS];
    alignas(64) glm::vec3 colliderWorldCenters[MAX_COLLIDERS];
    alignas(64) glm::vec3 colliderWorldHalfExtents[MAX_COLLIDERS];
    alignas(64) float colliderRadii[MAX_COLLIDERS];
    alignas(64) uint8_t colliderTypes[MAX_COLLIDERS];
    alignas(64) uint8_t colliderIsStatic[MAX_COLLIDERS];
    alignas(64) uint8_t colliderBoundsDirty[MAX_COLLIDERS];
    alignas(64) uint32_t colliderCategoryBits[MAX_COLLIDERS];
    alignas(64) uint32_t colliderMaskBits[MAX_COLLIDERS];
    uint32_t colliderEntityIndexByDense[MAX_COLLIDERS]{};
    uint32_t colliderDenseIndexByEntity[MAX_ENTITIES]{};
    uint32_t colliderCount = 0;
};

struct BroadPhaseNode {
    glm::vec3 minimum{0.0f};
    glm::vec3 maximum{0.0f};
    uint32_t left = 0;
    uint32_t right = 0;
    uint32_t colliderDense = MAX_COLLIDERS;
    uint32_t parent = 0xFFFFFFFFu;
};

class SceneManager {
public:
    SceneManager() : _scene(nullptr){}
    void init(Scene* s);
    explicit SceneManager(Scene* scene) : _scene(nullptr) { init(scene); }

    uint32_t add_mesh (Mesh mesh);
    uint32_t add_material (Material material);

    EntityId spawn(glm::vec3 pos, glm::quat rot = {1.0f,0.0f,0.0f,0.0f},
                   glm::vec3 scale = {1.0f,1.0f,1.0f},
                   uint32_t mesh = 0, uint32_t material = 0);
    bool is_alive(EntityId id) const;
    EntityId entity_at_dense(uint32_t denseIndex) const;
    bool get_transform(EntityId id, EntityTransform& outTransform) const;
    bool get_up_vectors(EntityId id, glm::vec3& outWorldUp, glm::vec3& outLocalUp) const;
    bool set_transform(EntityId id, const EntityTransform& transform);
    bool get_snapshot(EntityId id, EntitySnapshot& outSnapshot) const;
    bool restore_entity(EntityId id, const EntitySnapshot& snapshot);
    void despawn(EntityId id);

    bool add_sphere_collider(EntityId id, float radius, glm::vec3 localCenter = glm::vec3(0.0f),
                             bool isStatic = false, uint32_t categoryBits = 1,
                             uint32_t maskBits = 0xFFFFFFFFu);
    bool add_aabb_collider(EntityId id, glm::vec3 halfExtents,
                           glm::vec3 localCenter = glm::vec3(0.0f), bool isStatic = false,
                           uint32_t categoryBits = 1, uint32_t maskBits = 0xFFFFFFFFu);
    bool get_collider_static(EntityId id, bool& outIsStatic) const;
    bool set_collider_static(EntityId id, bool isStatic);
    bool set_collision_filter(EntityId id, uint32_t categoryBits, uint32_t maskBits);
    bool get_collision_filter(EntityId id, uint32_t& outCategoryBits, uint32_t& outMaskBits) const;
    bool set_collision_debug_color(EntityId id, CollisionDebugColor color);
    bool remove_collider(EntityId id);
    // Deferred commands are safe to enqueue from collision callbacks. They are
    // applied after the collision pass by apply_deferred_commands().
    void defer_set_transform(EntityId id, const EntityTransform& transform);
    void defer_despawn(EntityId id);
    void defer_add_sphere_collider(EntityId id, float radius, glm::vec3 localCenter = glm::vec3(0.0f),
                                   bool isStatic = false, uint32_t categoryBits = 1,
                                   uint32_t maskBits = 0xFFFFFFFFu);
    void defer_add_aabb_collider(EntityId id, glm::vec3 halfExtents,
                                 glm::vec3 localCenter = glm::vec3(0.0f), bool isStatic = false,
                                 uint32_t categoryBits = 1, uint32_t maskBits = 0xFFFFFFFFu);
    void defer_remove_collider(EntityId id);
    void defer_set_collider_static(EntityId id, bool isStatic);
    void defer_set_collision_filter(EntityId id, uint32_t categoryBits, uint32_t maskBits);
    void apply_deferred_commands();
    void detect_collisions();
    bool raycast(const RayQuery& ray, RayHit& outHit) const;
    // Listener callbacks run after pair generation. SceneManager mutations that can
    // affect collision data are rejected during callbacks; listeners should record
    // commands and apply them after detect_collisions() returns.
    void set_collision_event_listener(CollisionEventListener* listener) { _collisionListener = listener; }
    void set_stay_events_enabled(bool enabled) { _emitStayEvents = enabled; }
    bool stay_events_enabled() const { return _emitStayEvents; }
    const CollisionStats& collision_stats() const { return _collisionStats; }

    void update_matrices(float dt);
    void render(VkCommandBuffer cmd, VkPipelineLayout layout);

    const Scene* raw() const { return _scene; }
private:
    Scene* _scene;
    std::vector<CollisionPair> _staticCollisionPairs;
    std::vector<CollisionPair> _previousDynamicCollisionPairs;
    std::vector<CollisionPair> _currentDynamicCollisionPairs;
    std::vector<CollisionEvent> _pendingCollisionEvents;
    enum class DeferredCommandType : uint8_t {
        SetTransform, Despawn, AddSphereCollider, AddAabbCollider,
        RemoveCollider, SetColliderStatic, SetCollisionFilter
    };
    struct DeferredCommand {
        DeferredCommandType type = DeferredCommandType::Despawn;
        EntityId entity{};
        EntityTransform transform{};
        glm::vec3 halfExtents{0.0f};
        glm::vec3 localCenter{0.0f};
        float radius = 0.0f;
        uint32_t categoryBits = 1;
        uint32_t maskBits = 0xFFFFFFFFu;
        bool isStatic = false;
    };
    std::vector<DeferredCommand> _deferredCommands;
    std::vector<BroadPhaseNode> _staticTree;
    std::vector<BroadPhaseNode> _dynamicTree;
    std::vector<uint32_t> _dynamicLeafNodeByCollider;
    std::vector<uint32_t> _staticColliderIndices;
    std::vector<uint32_t> _dynamicColliderIndices;
    std::vector<std::pair<uint32_t, uint32_t>> _candidatePairs;
    CollisionStats _collisionStats;
    uint32_t _lastStaticRebuildCandidates = 0;
    uint32_t _lastStaticRebuildFilteredPairs = 0;
    uint32_t _lastStaticRebuildNarrowPhaseTests = 0;
    bool _useBruteForceBroadPhase = false;
    bool _staticCollisionPairsDirty = true;
    bool _dynamicTreeStructureDirty = true;
    bool _dynamicTreeBoundsDirty = true;
    uint32_t _dynamicTreeUpdateCounter = 0;
    CollisionEventListener* _collisionListener = nullptr;
    bool _emitStayEvents = false;
    bool _dispatchingCollisionEvents = false;

    void emit_collision_event(CollisionEventType type, const CollisionPair& pair);
};
