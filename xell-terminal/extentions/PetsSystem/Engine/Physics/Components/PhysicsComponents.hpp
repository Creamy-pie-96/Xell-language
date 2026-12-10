#pragma once

#include "Physics/Core/PhysicsTypes.hpp"
#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace HuntEngine {

/**
 * @brief Supported primitive collider shapes.
 */
enum class ColliderShapeType : uint8_t
{
    Box = 0,
    Sphere,
    Capsule
};

/**
 * @brief Collision shape description attached to an entity.
 */
struct ColliderComponent
{
    ColliderShapeType ShapeType = ColliderShapeType::Box;
    glm::vec3 HalfExtents = glm::vec3(0.5f);
    float Radius = 0.5f;
    float HalfHeight = 0.5f;
    glm::vec3 Offset = glm::vec3(0.0f);
};

/**
 * @brief Rigid body simulation parameters and runtime pose interpolation state.
 */
struct RigidBodyComponent
{
    MotionType Type = MotionType::Dynamic;
    CollisionLayer Layer = CollisionLayer::Moving;
    float Mass = 1.0f;
    float Friction = 0.5f;
    float Restitution = 0.1f;
    float LinearDamping = 0.05f;
    float AngularDamping = 0.05f;
    float GravityFactor = 1.0f;
    bool ContinuousCollision = false;
    bool AllowSleeping = true;

    // Runtime sync state managed by Scene::StepPhysics
    PhysicsBodyHandle BodyHandle{};
    glm::vec3 PrevPosition = glm::vec3(0.0f);
    glm::quat PrevRotation = glm::identity<glm::quat>();
    glm::vec3 CurrPosition = glm::vec3(0.0f);
    glm::quat CurrRotation = glm::identity<glm::quat>();
    bool HasSyncedPose = false;
};

} // namespace HuntEngine
