#pragma once

#include <memory>
#include <glm/glm.hpp>

namespace JPH {
class DebugRenderer;
} // namespace JPH

namespace HuntEngine {

/**
 * @brief Bridges Jolt's DebugRendererSimple to HuntEngine::DebugDraw.
 *
 * Uses Pimpl to keep Jolt headers strictly inside PhysicsDebugRenderer.cpp.
 */
class PhysicsDebugRenderer
{
public:
    PhysicsDebugRenderer();
    ~PhysicsDebugRenderer();

    PhysicsDebugRenderer(const PhysicsDebugRenderer&) = delete;
    PhysicsDebugRenderer& operator=(const PhysicsDebugRenderer&) = delete;

    /**
     * @brief Updates the camera position used by Jolt for debug LOD selection.
     */
    void SetCameraPos(const glm::vec3& cameraPos);

    /**
     * @brief Returns the underlying Jolt DebugRenderer pointer for PhysicsSystem::DrawBodies.
     */
    JPH::DebugRenderer* GetJoltRenderer();

private:
    struct Impl;
    std::unique_ptr<Impl> m_Impl;
};

} // namespace HuntEngine
