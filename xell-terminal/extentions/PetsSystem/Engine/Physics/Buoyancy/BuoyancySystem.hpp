#pragma once

#include <cstddef>
#include <cstdint>
#include <entt/entt.hpp>
#include <functional>
#include <glm/glm.hpp>
#include <unordered_map>

namespace HuntEngine {

class PhysicsWorld;
class Scene;

/**
 * @brief Decoupled fluid surface sample passed between WaterSystem (or test mocks) and BuoyancySystem.
 */
struct FluidSurfaceSample
{
    float Height = 0.0f;
    glm::vec3 Normal = glm::vec3(0.0f, 1.0f, 0.0f);
    glm::vec2 FlowVelocity = glm::vec2(0.0f);
    int BodyIndex = -1;
    bool Valid = false;
};

using FluidSurfaceQueryFn = std::function<void(
    const glm::vec2* worldXZ,
    FluidSurfaceSample* out,
    size_t count,
    float time,
    const uint64_t* queryKeys)>;

/**
 * @brief Cached per-entity water surface plane computed once per frame for fixed-step buoyancy impulses.
 */
struct CachedBuoyancyPlane
{
    int BodyIndex = -1;
    glm::vec3 SurfacePos = glm::vec3(0.0f);
    glm::vec3 SurfaceNormal = glm::vec3(0.0f, 1.0f, 0.0f);
    glm::vec2 FluidVelocity = glm::vec2(0.0f);
    bool Valid = false;
};

/**
 * @brief Bridges water surface queries (WaterSystem or custom callback) to Jolt PhysicsWorld::ApplyBuoyancyImpulse.
 */
class BuoyancySystem
{
public:
    BuoyancySystem();

    void SetSurfaceSampler(FluidSurfaceQueryFn fn);
    void ResetToDefaultWaterSampler();

    void SetLookaheadTime(float seconds) { m_LookaheadTime = seconds; }
    float GetLookaheadTime() const { return m_LookaheadTime; }

    /**
     * @brief Queries water surface for all entities with Transform, RigidBody, and Buoyancy components at WaterSystem::GetTime().
     */
    void SampleFrameWater(Scene& scene);

    /**
     * @brief Queries water surface in one batched call at (time + m_LookaheadTime) and caches per-entity buoyancy planes.
     */
    void SampleFrameWater(Scene& scene, float time);

    /**
     * @brief Applies Jolt buoyancy impulses for each cached valid plane during a fixed physics substep.
     */
    void ApplyFixedStep(Scene& scene, PhysicsWorld& physicsWorld, float fixedDt);

    void ClearCache() { m_CachedPlanes.clear(); }

    const CachedBuoyancyPlane* GetCachedPlane(entt::entity entity) const;

private:
    FluidSurfaceQueryFn m_SurfaceSampler;
    float m_LookaheadTime = 0.0f;
    std::unordered_map<entt::entity, CachedBuoyancyPlane> m_CachedPlanes;
};

} // namespace HuntEngine
