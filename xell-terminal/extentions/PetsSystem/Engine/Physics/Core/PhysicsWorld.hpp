#pragma once

#include "Physics/Core/PhysicsTypes.hpp"
#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <memory>

namespace HuntEngine {

struct RigidBodyComponent;
struct ColliderComponent;

/**
 * @brief Facade owning the Jolt PhysicsSystem, TempAllocator, and JobSystem.
 *
 * Keeps all Jolt headers and types isolated inside PhysicsWorld.cpp so the rest
 * of HuntEngine remains free of Jolt compile definitions and header dependencies.
 */
class PhysicsWorld
{
public:
    PhysicsWorld();
    ~PhysicsWorld();

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    /**
     * @brief Initializes the Jolt runtime (ref-counted) and creates the PhysicsSystem.
     * @return true on success, false if already initialized or initialization fails.
     */
    bool Init(const PhysicsConfig& config = {});

    /**
     * @brief Shuts down the PhysicsSystem and releases Jolt runtime resources when the last world closes.
     */
    void Shutdown();

    /**
     * @brief Returns true if Init() succeeded and Shutdown() has not been called.
     */
    bool IsInitialized() const;

    /**
     * @brief Creates a Jolt rigid body from component settings and adds it to the simulation.
     */
    PhysicsBodyHandle CreateBody(
        const glm::vec3& position,
        const glm::quat& rotation,
        const glm::vec3& scale,
        const RigidBodyComponent& rb,
        const ColliderComponent& col,
        uint64_t userData = 0);

    /**
     * @brief Removes and destroys a rigid body from the PhysicsSystem.
     */
    void DestroyBody(PhysicsBodyHandle handle);

    /**
     * @brief Optimizes the broad-phase after batch body creation.
     */
    void OptimizeBroadPhase();

    /**
     * @brief Advances the physics simulation by one fixed timestep.
     * @return true on success, false if uninitialized or Jolt reports an update error.
     */
    bool Step(float fixedDt);

    bool GetBodyTransform(PhysicsBodyHandle handle, glm::vec3& outPos, glm::quat& outRot) const;
    void SetBodyTransform(PhysicsBodyHandle handle, const glm::vec3& pos, const glm::quat& rot, bool activate = true);
    void MoveKinematic(PhysicsBodyHandle handle, const glm::vec3& targetPos, const glm::quat& targetRot, float fixedDt);

    void AddForce(PhysicsBodyHandle handle, const glm::vec3& force);
    void AddImpulse(PhysicsBodyHandle handle, const glm::vec3& impulse);
    bool ApplyBuoyancyImpulse(
        PhysicsBodyHandle handle,
        const glm::vec3& surfacePosition,
        const glm::vec3& surfaceNormal,
        float buoyancy,
        float linearDrag,
        float angularDrag,
        const glm::vec3& fluidVelocity,
        float deltaTime);

    bool IsBodySleeping(PhysicsBodyHandle handle) const;
    glm::vec3 GetLinearVelocity(PhysicsBodyHandle handle) const;
    uint32_t GetBodyCount() const;

    /**
     * @brief Casts a ray through the physics world and returns the closest hit.
     * @param origin World-space ray origin.
     * @param direction Ray direction (does not need to be normalized).
     * @param maxDistance Maximum ray distance in world units.
     * @param outHit Populated with hit details on hit, or reset to default on miss.
     * @param layerMask Bitmask of CollisionLayer values to test against (0xFFFFFFFFu = all layers).
     * @return true if a body was hit, false otherwise.
     */
    bool Raycast(
        const glm::vec3& origin,
        const glm::vec3& direction,
        float maxDistance,
        RaycastHit& outHit,
        uint32_t layerMask = 0xFFFFFFFFu) const;

    /**
     * @brief Emits debug visualization lines for all physics bodies into DebugDraw.
     */
    void DrawDebug(const PhysicsDebugDrawSettings& settings = {}) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_Impl;
};

} // namespace HuntEngine
