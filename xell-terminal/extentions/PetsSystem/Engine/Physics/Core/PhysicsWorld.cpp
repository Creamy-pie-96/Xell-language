#include <Jolt/Jolt.h>

#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>

#include "Physics/Core/PhysicsWorld.hpp"
#include "Physics/Components/PhysicsComponents.hpp"
#include "Physics/Debug/PhysicsDebugRenderer.hpp"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <thread>

JPH_SUPPRESS_WARNINGS

namespace HuntEngine {

namespace {

std::mutex s_JoltRuntimeMutex;
uint32_t s_JoltRuntimeRefCount = 0;

void JoltTraceImpl(const char* inFMT, ...)
{
    va_list list;
    va_start(list, inFMT);
    char buffer[1024];
    std::vsnprintf(buffer, sizeof(buffer), inFMT, list);
    va_end(list);

    std::cout << "[Jolt] " << buffer << '\n';
}

#ifdef JPH_ENABLE_ASSERTS
bool JoltAssertFailedImpl(const char* inExpression, const char* inMessage, const char* inFile, JPH::uint inLine)
{
    std::cerr << "[Jolt Assert] " << inFile << ':' << inLine << ": (" << inExpression << ") "
              << (inMessage != nullptr ? inMessage : "") << '\n';
    return true;
}
#endif

namespace Layers {
    static constexpr JPH::ObjectLayer NON_MOVING = static_cast<JPH::ObjectLayer>(CollisionLayer::NonMoving);
    static constexpr JPH::ObjectLayer MOVING     = static_cast<JPH::ObjectLayer>(CollisionLayer::Moving);
    static constexpr JPH::ObjectLayer CHARACTER  = static_cast<JPH::ObjectLayer>(CollisionLayer::Character);
    static constexpr JPH::ObjectLayer TRIGGER    = static_cast<JPH::ObjectLayer>(CollisionLayer::Trigger);
    static constexpr JPH::ObjectLayer NUM_LAYERS = static_cast<JPH::ObjectLayer>(CollisionLayer::Count);
}

namespace BroadPhaseLayers {
    static constexpr JPH::BroadPhaseLayer NON_MOVING(0);
    static constexpr JPH::BroadPhaseLayer MOVING(1);
    static constexpr JPH::uint NUM_LAYERS(2);
}

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter
{
public:
    bool ShouldCollide(JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2) const override
    {
        switch (inObject1)
        {
        case Layers::NON_MOVING:
            return inObject2 == Layers::MOVING || inObject2 == Layers::CHARACTER;
        case Layers::MOVING:
        case Layers::CHARACTER:
            return inObject2 != Layers::TRIGGER || inObject1 == Layers::MOVING || inObject1 == Layers::CHARACTER;
        case Layers::TRIGGER:
            return inObject2 == Layers::MOVING || inObject2 == Layers::CHARACTER;
        default:
            return false;
        }
    }
};

class LayerMaskObjectLayerFilter final : public JPH::ObjectLayerFilter
{
public:
    explicit LayerMaskObjectLayerFilter(uint32_t layerMask)
        : m_LayerMask(layerMask)
    {
    }

    bool ShouldCollide(JPH::ObjectLayer inLayer) const override
    {
        const uint32_t bitIndex = static_cast<uint32_t>(inLayer);
        if (bitIndex >= 32u)
        {
            return false;
        }
        return (m_LayerMask & (1u << bitIndex)) != 0u;
    }

private:
    uint32_t m_LayerMask = 0xFFFFFFFFu;
};

class BPLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface
{
public:
    BPLayerInterfaceImpl()
    {
        m_ObjectToBroadPhase[Layers::NON_MOVING] = BroadPhaseLayers::NON_MOVING;
        m_ObjectToBroadPhase[Layers::MOVING]     = BroadPhaseLayers::MOVING;
        m_ObjectToBroadPhase[Layers::CHARACTER]  = BroadPhaseLayers::MOVING;
        m_ObjectToBroadPhase[Layers::TRIGGER]    = BroadPhaseLayers::MOVING;
    }

    JPH::uint GetNumBroadPhaseLayers() const override
    {
        return BroadPhaseLayers::NUM_LAYERS;
    }

    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override
    {
        JPH_ASSERT(inLayer < Layers::NUM_LAYERS);
        return m_ObjectToBroadPhase[inLayer];
    }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const override
    {
        switch (static_cast<JPH::BroadPhaseLayer::Type>(inLayer))
        {
        case static_cast<JPH::BroadPhaseLayer::Type>(BroadPhaseLayers::NON_MOVING): return "NON_MOVING";
        case static_cast<JPH::BroadPhaseLayer::Type>(BroadPhaseLayers::MOVING):     return "MOVING";
        default:                                                                    return "INVALID";
        }
    }
#endif

private:
    JPH::BroadPhaseLayer m_ObjectToBroadPhase[Layers::NUM_LAYERS];
};

class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter
{
public:
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const override
    {
        switch (inLayer1)
        {
        case Layers::NON_MOVING:
            return inLayer2 == BroadPhaseLayers::MOVING;
        case Layers::MOVING:
        case Layers::CHARACTER:
        case Layers::TRIGGER:
            return true;
        default:
            return false;
        }
    }
};

void AcquireJoltRuntime()
{
    std::lock_guard<std::mutex> lock(s_JoltRuntimeMutex);
    if (s_JoltRuntimeRefCount == 0)
    {
        JPH::RegisterDefaultAllocator();
        JPH::Trace = JoltTraceImpl;
        JPH_IF_ENABLE_ASSERTS(JPH::AssertFailed = JoltAssertFailedImpl;)

        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    }
    ++s_JoltRuntimeRefCount;
}

void ReleaseJoltRuntime()
{
    std::lock_guard<std::mutex> lock(s_JoltRuntimeMutex);
    if (s_JoltRuntimeRefCount == 0)
    {
        return;
    }

    --s_JoltRuntimeRefCount;
    if (s_JoltRuntimeRefCount == 0)
    {
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance = nullptr;
    }
}

JPH::Vec3 ToJoltVec3(const glm::vec3& v)
{
    return JPH::Vec3(v.x, v.y, v.z);
}

glm::vec3 ToGlmVec3(const JPH::Vec3& v)
{
    return glm::vec3(v.GetX(), v.GetY(), v.GetZ());
}

JPH::Quat ToJoltQuat(const glm::quat& q)
{
    const float lenSq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (lenSq <= 1e-12f)
    {
        return JPH::Quat::sIdentity();
    }
    return JPH::Quat(q.x, q.y, q.z, q.w).Normalized();
}

glm::quat ToGlmQuat(const JPH::Quat& q)
{
    return glm::quat(q.GetW(), q.GetX(), q.GetY(), q.GetZ());
}

JPH::EMotionType ToJoltMotionType(MotionType type)
{
    switch (type)
    {
    case MotionType::Static:    return JPH::EMotionType::Static;
    case MotionType::Kinematic: return JPH::EMotionType::Kinematic;
    case MotionType::Dynamic:   return JPH::EMotionType::Dynamic;
    default:                    return JPH::EMotionType::Dynamic;
    }
}

JPH::ObjectLayer ToJoltObjectLayer(CollisionLayer layer)
{
    const auto raw = static_cast<uint16_t>(layer);
    if (raw >= static_cast<uint16_t>(CollisionLayer::Count))
    {
        return Layers::MOVING;
    }
    return static_cast<JPH::ObjectLayer>(raw);
}

} // namespace

struct PhysicsWorld::Impl
{
    BPLayerInterfaceImpl BroadPhaseLayerInterface;
    ObjectVsBroadPhaseLayerFilterImpl ObjectVsBroadPhaseLayerFilter;
    ObjectLayerPairFilterImpl ObjectVsObjectLayerFilter;

    std::unique_ptr<JPH::TempAllocatorImpl> TempAllocator;
    std::unique_ptr<JPH::JobSystemThreadPool> JobSystem;
    std::unique_ptr<JPH::PhysicsSystem> PhysicsSystem;
    std::unique_ptr<PhysicsDebugRenderer> DebugRenderer;

    bool Initialized = false;
};

PhysicsWorld::PhysicsWorld()
    : m_Impl(std::make_unique<Impl>())
{
}

PhysicsWorld::~PhysicsWorld()
{
    Shutdown();
}

bool PhysicsWorld::Init(const PhysicsConfig& config)
{
    if (m_Impl->Initialized)
    {
        return false;
    }

    AcquireJoltRuntime();

    m_Impl->TempAllocator = std::make_unique<JPH::TempAllocatorImpl>(config.TempAllocatorSizeBytes);

    const unsigned int hwThreads = std::thread::hardware_concurrency();
    const int workerThreads = static_cast<int>(hwThreads > 1 ? hwThreads - 1 : 1);
    m_Impl->JobSystem = std::make_unique<JPH::JobSystemThreadPool>(
        JPH::cMaxPhysicsJobs,
        JPH::cMaxPhysicsBarriers,
        workerThreads
    );

    m_Impl->PhysicsSystem = std::make_unique<JPH::PhysicsSystem>();
    m_Impl->PhysicsSystem->Init(
        config.MaxBodies,
        config.NumBodyMutexes,
        config.MaxBodyPairs,
        config.MaxContactConstraints,
        m_Impl->BroadPhaseLayerInterface,
        m_Impl->ObjectVsBroadPhaseLayerFilter,
        m_Impl->ObjectVsObjectLayerFilter
    );

    m_Impl->PhysicsSystem->SetGravity(JPH::Vec3(config.Gravity.x, config.Gravity.y, config.Gravity.z));
    m_Impl->DebugRenderer = std::make_unique<PhysicsDebugRenderer>();
    m_Impl->Initialized = true;
    return true;
}

void PhysicsWorld::Shutdown()
{
    if (!m_Impl || !m_Impl->Initialized)
    {
        return;
    }

    m_Impl->DebugRenderer.reset();
    m_Impl->PhysicsSystem.reset();
    m_Impl->JobSystem.reset();
    m_Impl->TempAllocator.reset();
    m_Impl->Initialized = false;

    ReleaseJoltRuntime();
}

bool PhysicsWorld::IsInitialized() const
{
    return m_Impl && m_Impl->Initialized;
}

PhysicsBodyHandle PhysicsWorld::CreateBody(
    const glm::vec3& position,
    const glm::quat& rotation,
    const glm::vec3& scale,
    const RigidBodyComponent& rb,
    const ColliderComponent& col,
    uint64_t userData)
{
    if (!IsInitialized())
    {
        return {};
    }

    // Clamp baked shape dimensions to avoid zero-extent Jolt asserts.
    constexpr float kMinExtent = 0.005f;
    const glm::vec3 absScale = glm::abs(scale);

    JPH::RefConst<JPH::ShapeSettings> shapeSettings;
    switch (col.ShapeType)
    {
    case ColliderShapeType::Box:
    {
        const glm::vec3 halfExtents = glm::max(glm::abs(col.HalfExtents) * absScale, glm::vec3(kMinExtent));
        shapeSettings = new JPH::BoxShapeSettings(ToJoltVec3(halfExtents));
        break;
    }
    case ColliderShapeType::Sphere:
    {
        const float maxScale = std::max({ absScale.x, absScale.y, absScale.z });
        const float radius = std::max(std::abs(col.Radius) * maxScale, kMinExtent);
        shapeSettings = new JPH::SphereShapeSettings(radius);
        break;
    }
    case ColliderShapeType::Capsule:
    {
        const float radialScale = std::max(absScale.x, absScale.z);
        const float radius = std::max(std::abs(col.Radius) * radialScale, kMinExtent);
        const float halfHeight = std::max(std::abs(col.HalfHeight) * absScale.y, kMinExtent);
        shapeSettings = new JPH::CapsuleShapeSettings(halfHeight, radius);
        break;
    }
    default:
        std::cerr << "[PhysicsWorld] Unsupported ColliderShapeType.\n";
        return {};
    }

    const glm::vec3 scaledOffset = col.Offset * absScale;
    if (glm::length(scaledOffset) > 1e-5f)
    {
        shapeSettings = new JPH::RotatedTranslatedShapeSettings(
            ToJoltVec3(scaledOffset),
            JPH::Quat::sIdentity(),
            shapeSettings
        );
    }

    const JPH::ShapeSettings::ShapeResult shapeResult = shapeSettings->Create();
    if (shapeResult.HasError())
    {
        std::cerr << "[PhysicsWorld] Shape creation failed: " << shapeResult.GetError() << '\n';
        return {};
    }

    JPH::BodyCreationSettings bodySettings(
        shapeResult.Get(),
        ToJoltVec3(position),
        ToJoltQuat(rotation),
        ToJoltMotionType(rb.Type),
        ToJoltObjectLayer(rb.Layer)
    );

    if (rb.Type == MotionType::Dynamic && rb.Mass > 0.0f)
    {
        bodySettings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        bodySettings.mMassPropertiesOverride.mMass = rb.Mass;
    }

    bodySettings.mMotionQuality = rb.ContinuousCollision
        ? JPH::EMotionQuality::LinearCast
        : JPH::EMotionQuality::Discrete;
    bodySettings.mAllowSleeping = rb.AllowSleeping;
    bodySettings.mFriction = rb.Friction;
    bodySettings.mRestitution = rb.Restitution;
    bodySettings.mLinearDamping = rb.LinearDamping;
    bodySettings.mAngularDamping = rb.AngularDamping;
    bodySettings.mGravityFactor = rb.GravityFactor;
    bodySettings.mUserData = userData;

    const JPH::EActivation activation = (rb.Type == MotionType::Static)
        ? JPH::EActivation::DontActivate
        : JPH::EActivation::Activate;

    JPH::BodyInterface& bodyInterface = m_Impl->PhysicsSystem->GetBodyInterface();
    const JPH::BodyID bodyId = bodyInterface.CreateAndAddBody(bodySettings, activation);
    if (bodyId.IsInvalid())
    {
        std::cerr << "[PhysicsWorld] CreateAndAddBody failed (body limit reached?).\n";
        return {};
    }

    return PhysicsBodyHandle{ bodyId.GetIndexAndSequenceNumber() };
}

void PhysicsWorld::DestroyBody(PhysicsBodyHandle handle)
{
    if (!IsInitialized() || !handle.IsValid())
    {
        return;
    }

    JPH::BodyInterface& bodyInterface = m_Impl->PhysicsSystem->GetBodyInterface();
    const JPH::BodyID bodyId(handle.Id);
    if (bodyInterface.IsAdded(bodyId))
    {
        bodyInterface.RemoveBody(bodyId);
    }
    bodyInterface.DestroyBody(bodyId);
}

void PhysicsWorld::OptimizeBroadPhase()
{
    if (!IsInitialized())
    {
        return;
    }
    m_Impl->PhysicsSystem->OptimizeBroadPhase();
}

bool PhysicsWorld::Step(float fixedDt)
{
    if (!IsInitialized() || fixedDt <= 0.0f)
    {
        return false;
    }

    const JPH::EPhysicsUpdateError err = m_Impl->PhysicsSystem->Update(
        fixedDt,
        1,
        m_Impl->TempAllocator.get(),
        m_Impl->JobSystem.get()
    );

    if (err != JPH::EPhysicsUpdateError::None)
    {
        std::cerr << "[PhysicsWorld] PhysicsSystem::Update returned error flags: "
                  << static_cast<uint32_t>(err) << '\n';
        return false;
    }

    return true;
}

bool PhysicsWorld::GetBodyTransform(PhysicsBodyHandle handle, glm::vec3& outPos, glm::quat& outRot) const
{
    if (!IsInitialized() || !handle.IsValid())
    {
        return false;
    }

    const JPH::BodyInterface& bodyInterface = m_Impl->PhysicsSystem->GetBodyInterface();
    const JPH::BodyID bodyId(handle.Id);
    if (!bodyInterface.IsAdded(bodyId))
    {
        return false;
    }

    JPH::RVec3 pos;
    JPH::Quat rot;
    bodyInterface.GetPositionAndRotation(bodyId, pos, rot);
    outPos = ToGlmVec3(pos);
    outRot = ToGlmQuat(rot);
    return true;
}

void PhysicsWorld::SetBodyTransform(PhysicsBodyHandle handle, const glm::vec3& pos, const glm::quat& rot, bool activate)
{
    if (!IsInitialized() || !handle.IsValid())
    {
        return;
    }

    JPH::BodyInterface& bodyInterface = m_Impl->PhysicsSystem->GetBodyInterface();
    const JPH::BodyID bodyId(handle.Id);
    if (!bodyInterface.IsAdded(bodyId))
    {
        return;
    }

    bodyInterface.SetPositionAndRotation(
        bodyId,
        ToJoltVec3(pos),
        ToJoltQuat(rot),
        activate ? JPH::EActivation::Activate : JPH::EActivation::DontActivate
    );
}

void PhysicsWorld::MoveKinematic(PhysicsBodyHandle handle, const glm::vec3& targetPos, const glm::quat& targetRot, float fixedDt)
{
    if (!IsInitialized() || !handle.IsValid() || fixedDt <= 0.0f)
    {
        return;
    }

    JPH::BodyInterface& bodyInterface = m_Impl->PhysicsSystem->GetBodyInterface();
    const JPH::BodyID bodyId(handle.Id);
    if (!bodyInterface.IsAdded(bodyId))
    {
        return;
    }

    bodyInterface.MoveKinematic(bodyId, ToJoltVec3(targetPos), ToJoltQuat(targetRot), fixedDt);
}

void PhysicsWorld::AddForce(PhysicsBodyHandle handle, const glm::vec3& force)
{
    if (!IsInitialized() || !handle.IsValid())
    {
        return;
    }

    JPH::BodyInterface& bodyInterface = m_Impl->PhysicsSystem->GetBodyInterface();
    const JPH::BodyID bodyId(handle.Id);
    if (!bodyInterface.IsAdded(bodyId))
    {
        return;
    }

    bodyInterface.AddForce(bodyId, ToJoltVec3(force));
}

void PhysicsWorld::AddImpulse(PhysicsBodyHandle handle, const glm::vec3& impulse)
{
    if (!IsInitialized() || !handle.IsValid())
    {
        return;
    }

    JPH::BodyInterface& bodyInterface = m_Impl->PhysicsSystem->GetBodyInterface();
    const JPH::BodyID bodyId(handle.Id);
    if (!bodyInterface.IsAdded(bodyId))
    {
        return;
    }

    bodyInterface.AddImpulse(bodyId, ToJoltVec3(impulse));
}

bool PhysicsWorld::ApplyBuoyancyImpulse(
    PhysicsBodyHandle handle,
    const glm::vec3& surfacePosition,
    const glm::vec3& surfaceNormal,
    float buoyancy,
    float linearDrag,
    float angularDrag,
    const glm::vec3& fluidVelocity,
    float deltaTime)
{
    if (!IsInitialized() || !handle.IsValid() || deltaTime <= 0.0f)
    {
        return false;
    }

    JPH::BodyInterface& bodyInterface = m_Impl->PhysicsSystem->GetBodyInterface();
    const JPH::BodyID bodyId(handle.Id);
    if (!bodyInterface.IsAdded(bodyId))
    {
        return false;
    }

    return bodyInterface.ApplyBuoyancyImpulse(
        bodyId,
        ToJoltVec3(surfacePosition),
        ToJoltVec3(surfaceNormal),
        buoyancy,
        linearDrag,
        angularDrag,
        ToJoltVec3(fluidVelocity),
        m_Impl->PhysicsSystem->GetGravity(),
        deltaTime
    );
}

bool PhysicsWorld::IsBodySleeping(PhysicsBodyHandle handle) const
{
    if (!IsInitialized() || !handle.IsValid())
    {
        return false;
    }

    const JPH::BodyInterface& bodyInterface = m_Impl->PhysicsSystem->GetBodyInterface();
    const JPH::BodyID bodyId(handle.Id);
    if (!bodyInterface.IsAdded(bodyId))
    {
        return false;
    }

    return !bodyInterface.IsActive(bodyId);
}

glm::vec3 PhysicsWorld::GetLinearVelocity(PhysicsBodyHandle handle) const
{
    if (!IsInitialized() || !handle.IsValid())
    {
        return glm::vec3(0.0f);
    }

    const JPH::BodyInterface& bodyInterface = m_Impl->PhysicsSystem->GetBodyInterface();
    const JPH::BodyID bodyId(handle.Id);
    if (!bodyInterface.IsAdded(bodyId))
    {
        return glm::vec3(0.0f);
    }

    return ToGlmVec3(bodyInterface.GetLinearVelocity(bodyId));
}

uint32_t PhysicsWorld::GetBodyCount() const
{
    if (!IsInitialized())
    {
        return 0;
    }
    return static_cast<uint32_t>(m_Impl->PhysicsSystem->GetNumBodies());
}

bool PhysicsWorld::Raycast(
    const glm::vec3& origin,
    const glm::vec3& direction,
    float maxDistance,
    RaycastHit& outHit,
    uint32_t layerMask) const
{
    outHit = RaycastHit{};

    if (!IsInitialized() || maxDistance <= 0.0f)
    {
        return false;
    }

    const float dirLength = glm::length(direction);
    if (dirLength < 1e-6f)
    {
        return false;
    }

    const glm::vec3 normalizedDir = direction / dirLength;
    const JPH::RRayCast ray(ToJoltVec3(origin), ToJoltVec3(normalizedDir * maxDistance));
    JPH::RayCastResult hitResult;

    bool hit = false;
    if (layerMask == 0xFFFFFFFFu)
    {
        hit = m_Impl->PhysicsSystem->GetNarrowPhaseQuery().CastRay(ray, hitResult);
    }
    else
    {
        const LayerMaskObjectLayerFilter layerFilter(layerMask);
        hit = m_Impl->PhysicsSystem->GetNarrowPhaseQuery().CastRay(
            ray,
            hitResult,
            JPH::BroadPhaseLayerFilter{},
            layerFilter);
    }

    if (!hit)
    {
        return false;
    }

    const JPH::RVec3 hitPos = ray.GetPointOnRay(hitResult.mFraction);
    JPH::BodyLockRead lock(m_Impl->PhysicsSystem->GetBodyLockInterface(), hitResult.mBodyID);
    if (!lock.Succeeded())
    {
        return false;
    }

    const JPH::Body& body = lock.GetBody();
    const JPH::Vec3 hitNormal = body.GetWorldSpaceSurfaceNormal(hitResult.mSubShapeID2, hitPos);

    outHit.Hit = true;
    outHit.BodyHandle = PhysicsBodyHandle{ hitResult.mBodyID.GetIndexAndSequenceNumber() };
    outHit.UserData = body.GetUserData();
    outHit.Point = ToGlmVec3(hitPos);
    outHit.Normal = ToGlmVec3(hitNormal);
    outHit.Fraction = hitResult.mFraction;
    outHit.Distance = hitResult.mFraction * maxDistance;
    return true;
}

void PhysicsWorld::DrawDebug(const PhysicsDebugDrawSettings& settings) const
{
    if (!IsInitialized() || !m_Impl->DebugRenderer)
    {
        return;
    }

    JPH::BodyManager::DrawSettings drawSettings;
    drawSettings.mDrawShape = settings.DrawShapes;
    drawSettings.mDrawShapeWireframe = settings.DrawWireframe;
    drawSettings.mDrawBoundingBox = settings.DrawBoundingBoxes;
    drawSettings.mDrawVelocity = settings.DrawVelocity;
    drawSettings.mDrawCenterOfMassTransform = settings.DrawCenterOfMass;

    m_Impl->PhysicsSystem->DrawBodies(drawSettings, m_Impl->DebugRenderer->GetJoltRenderer());
}

} // namespace HuntEngine
