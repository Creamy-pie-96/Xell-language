#pragma once
#include <entt/entt.hpp>
#include "Camera/Camera.hpp"
#include "Renderer/Renderer.hpp"
#include "Renderer/RenderCommand.hpp"
#include "Environment/EnvironmentSystem.hpp"
#include "Physics/Core/PhysicsWorld.hpp"
#include <string>
#include <memory>

namespace HuntEngine {

class BuoyancySystem;
class GameObject;

/**
 * @brief Fixed-timestep configuration for Scene physics simulation.
 */
struct PhysicsStepSettings
{
    float FixedDt = 1.0f / 60.0f;
    int MaxSubsteps = 4;
};

class Scene
{
public:
    Scene();
    ~Scene();

    // Entity management
    GameObject CreateGameObject(const std::string& name = "GameObject");
    void DestroyGameObject(GameObject object);
    void Clear();

    // Clone scene (used by Editor Play mode for isolated runtime simulation)
    static std::unique_ptr<Scene> Clone(const Scene& source);

    // Relationship Management
    void SetEntityParent(GameObject child, GameObject parent);

    // Rendering
    void Update(float deltaTime);
    void Render(const Camera& camera, float deltaTime = 0.0f);

    // ECS
    entt::registry& GetRegistry() { return m_Registry; }
    
    // Transform Hierarchy System
    void UpdateTransforms();

    // Skybox
    void SetSkyboxMaterial(std::shared_ptr<Material> skyboxMat) { m_SkyboxMaterial = std::move(skyboxMat); }
    std::shared_ptr<Material> GetSkyboxMaterial() const { return m_SkyboxMaterial; }

    // Environment
    void SetEnvironment(std::unique_ptr<EnvironmentSystem> env) { m_Environment = std::move(env); }
    EnvironmentSystem* GetEnvironment() const { return m_Environment.get(); }

    // Physics
    PhysicsWorld* GetPhysicsWorld() const { return m_PhysicsWorld.get(); }
    BuoyancySystem* GetBuoyancySystem() const { return m_BuoyancySystem.get(); }
    PhysicsStepSettings& GetPhysicsSettings() { return m_PhysicsSettings; }
    const PhysicsStepSettings& GetPhysicsSettings() const { return m_PhysicsSettings; }

private:
    void StepPhysics(float deltaTime);
    void UpdateTransformHierarchy(entt::entity entity, const glm::mat4& parentTransform, bool dirty);

    entt::registry m_Registry;
    std::shared_ptr<Material> m_SkyboxMaterial;
    std::unique_ptr<EnvironmentSystem> m_Environment;
    std::unique_ptr<PhysicsWorld> m_PhysicsWorld;
    std::unique_ptr<BuoyancySystem> m_BuoyancySystem;
    PhysicsStepSettings m_PhysicsSettings;
    float m_PhysicsAccumulator = 0.0f;
};

} // namespace HuntEngine