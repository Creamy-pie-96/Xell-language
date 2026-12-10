#pragma once

#include <cstdint>
#include <glm/glm.hpp>

namespace HuntEngine {

/**
 * @brief Opaque handle wrapping a Jolt BodyID (index + sequence number).
 */
struct PhysicsBodyHandle
{
    static constexpr uint32_t InvalidId = 0xFFFFFFFFu;
    uint32_t Id = InvalidId;

    bool IsValid() const { return Id != InvalidId; }

    bool operator==(const PhysicsBodyHandle& other) const { return Id == other.Id; }
    bool operator!=(const PhysicsBodyHandle& other) const { return Id != other.Id; }
};

/**
 * @brief Motion behavior for a rigid body.
 */
enum class MotionType : uint8_t
{
    Static = 0,
    Kinematic,
    Dynamic
};

/**
 * @brief Object collision layers mapped to Jolt broad-phase layers.
 */
enum class CollisionLayer : uint16_t
{
    NonMoving = 0,
    Moving = 1,
    Character = 2,
    Trigger = 3,
    Count = 4
};

/**
 * @brief Configuration parameters used to initialize a PhysicsWorld.
 */
struct PhysicsConfig
{
    uint32_t MaxBodies = 65536;
    uint32_t NumBodyMutexes = 0; // 0 = Jolt default auto-selection
    uint32_t MaxBodyPairs = 65536;
    uint32_t MaxContactConstraints = 10240;
    uint32_t TempAllocatorSizeBytes = 10 * 1024 * 1024;
    glm::vec3 Gravity = glm::vec3(0.0f, -9.81f, 0.0f);
};

/**
 * @brief Settings controlling which Jolt debug primitives are emitted by PhysicsWorld::DrawDebug.
 */
struct PhysicsDebugDrawSettings
{
    bool DrawShapes = true;
    bool DrawWireframe = true;
    bool DrawBoundingBoxes = false;
    bool DrawVelocity = false;
    bool DrawCenterOfMass = false;
};

/**
 * @brief Result returned by PhysicsWorld::Raycast.
 */
struct RaycastHit
{
    bool Hit = false;
    PhysicsBodyHandle BodyHandle{};
    uint64_t UserData = 0;
    glm::vec3 Point = glm::vec3(0.0f);
    glm::vec3 Normal = glm::vec3(0.0f, 1.0f, 0.0f);
    float Fraction = 1.0f;
    float Distance = 0.0f;
};

} // namespace HuntEngine
