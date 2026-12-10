#include "Physics/Buoyancy/BuoyancySystem.hpp"

#include "Environment/WaterSystem.hpp"
#include "Object/Components.hpp"
#include "Object/Scene.hpp"
#include "Object/WaterComponents.hpp"
#include "Physics/Components/PhysicsComponents.hpp"
#include "Physics/Core/PhysicsWorld.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace HuntEngine {

namespace {

void DefaultWaterSampler(
    const glm::vec2* worldXZ,
    FluidSurfaceSample* out,
    size_t count,
    float time,
    const uint64_t* queryKeys)
{
    if (count == 0 || !worldXZ || !out)
    {
        return;
    }

    std::vector<WaterSystem::WaterSurfaceSample> waterSamples(count);
    WaterSystem::QueryWaterSurface(worldXZ, waterSamples.data(), count, time, queryKeys);

    for (size_t i = 0; i < count; ++i)
    {
        out[i].Height = waterSamples[i].Height;
        out[i].Normal = waterSamples[i].Normal;
        out[i].FlowVelocity = waterSamples[i].FlowVelocity;
        out[i].BodyIndex = waterSamples[i].BodyIndex;
        out[i].Valid = waterSamples[i].Valid;
    }
}

struct EntityProbeSlice
{
    entt::entity Entity = entt::null;
    size_t StartIndex = 0;
    size_t Count = 0;
};

struct BodyGroupAccum
{
    int BodyIndex = -1;
    int Count = 0;
    float SumX = 0.0f;
    float SumY = 0.0f;
    float SumZ = 0.0f;
    glm::vec3 SumNormal = glm::vec3(0.0f);
    glm::vec2 SumFlow = glm::vec2(0.0f);
};

} // namespace

BuoyancySystem::BuoyancySystem()
{
    ResetToDefaultWaterSampler();
}

void BuoyancySystem::SetSurfaceSampler(FluidSurfaceQueryFn fn)
{
    if (fn)
    {
        m_SurfaceSampler = std::move(fn);
    }
    else
    {
        ResetToDefaultWaterSampler();
    }
}

void BuoyancySystem::ResetToDefaultWaterSampler()
{
    m_SurfaceSampler = DefaultWaterSampler;
}

void BuoyancySystem::SampleFrameWater(Scene& scene)
{
    SampleFrameWater(scene, WaterSystem::GetTime());
}

void BuoyancySystem::SampleFrameWater(Scene& scene, float time)
{
    m_CachedPlanes.clear();

    if (!m_SurfaceSampler)
    {
        return;
    }

    // Ensure WorldMatrix is current for all entities (even in headless scenes without Render()).
    scene.UpdateTransforms();

    auto& registry = scene.GetRegistry();
    auto view = registry.view<TransformComponent, RigidBodyComponent, BuoyancyComponent>();

    std::vector<EntityProbeSlice> slices;
    std::vector<glm::vec2> probeXZ;
    std::vector<uint64_t> queryKeys;

    for (auto entity : view)
    {
        const auto& transform = view.get<TransformComponent>(entity);
        const auto& buoyancy = view.get<BuoyancyComponent>(entity);
        if (buoyancy.ProbePoints.empty())
        {
            continue;
        }

        const size_t start = probeXZ.size();
        const uint32_t entityId = static_cast<uint32_t>(entity);

        for (size_t probeIdx = 0; probeIdx < buoyancy.ProbePoints.size(); ++probeIdx)
        {
            const glm::vec3 worldPt = glm::vec3(transform.WorldMatrix * glm::vec4(buoyancy.ProbePoints[probeIdx], 1.0f));
            probeXZ.emplace_back(worldPt.x, worldPt.z);
            queryKeys.push_back((static_cast<uint64_t>(entityId) << 32) | static_cast<uint64_t>(probeIdx));
        }

        slices.push_back(EntityProbeSlice{ entity, start, buoyancy.ProbePoints.size() });
    }

    if (probeXZ.empty())
    {
        return;
    }

    std::vector<FluidSurfaceSample> samples(probeXZ.size());
    const float queryTime = time + m_LookaheadTime;
    m_SurfaceSampler(probeXZ.data(), samples.data(), probeXZ.size(), queryTime, queryKeys.data());

    std::vector<BodyGroupAccum> groups;
    for (const auto& slice : slices)
    {
        groups.clear();

        for (size_t i = 0; i < slice.Count; ++i)
        {
            const size_t idx = slice.StartIndex + i;
            const FluidSurfaceSample& s = samples[idx];
            if (!s.Valid)
            {
                continue;
            }

            BodyGroupAccum* group = nullptr;
            for (auto& g : groups)
            {
                if (g.BodyIndex == s.BodyIndex)
                {
                    group = &g;
                    break;
                }
            }
            if (!group)
            {
                groups.push_back(BodyGroupAccum{ .BodyIndex = s.BodyIndex });
                group = &groups.back();
            }

            group->Count += 1;
            group->SumX += probeXZ[idx].x;
            group->SumY += s.Height;
            group->SumZ += probeXZ[idx].y;
            group->SumNormal += s.Normal;
            group->SumFlow += s.FlowVelocity;
        }

        CachedBuoyancyPlane plane;
        if (groups.empty())
        {
            plane.Valid = false;
            m_CachedPlanes.emplace(slice.Entity, plane);
            continue;
        }

        // Dominant BodyIndex: most valid probes, tie-break by lowest BodyIndex.
        const BodyGroupAccum* best = &groups[0];
        for (size_t gIdx = 1; gIdx < groups.size(); ++gIdx)
        {
            const BodyGroupAccum& cand = groups[gIdx];
            if (cand.Count > best->Count || (cand.Count == best->Count && cand.BodyIndex < best->BodyIndex))
            {
                best = &cand;
            }
        }

        const float invCount = 1.0f / static_cast<float>(best->Count);
        const float normalLenSq = glm::dot(best->SumNormal, best->SumNormal);
        if (normalLenSq <= 1e-6f)
        {
            // Never fake a normal when surface data is degenerate.
            plane.Valid = false;
            m_CachedPlanes.emplace(slice.Entity, plane);
            continue;
        }

        glm::vec3 avgNormal = best->SumNormal / std::sqrt(normalLenSq);
        if (avgNormal.y < 0.0f)
        {
            avgNormal = -avgNormal;
        }

        plane.BodyIndex = best->BodyIndex;
        plane.SurfacePos = glm::vec3(best->SumX * invCount, best->SumY * invCount, best->SumZ * invCount);
        plane.SurfaceNormal = avgNormal;
        plane.FluidVelocity = best->SumFlow * invCount;
        plane.Valid = true;

        m_CachedPlanes.emplace(slice.Entity, plane);
    }
}

void BuoyancySystem::ApplyFixedStep(Scene& scene, PhysicsWorld& physicsWorld, float fixedDt)
{
    if (!physicsWorld.IsInitialized() || fixedDt <= 0.0f)
    {
        return;
    }

    auto& registry = scene.GetRegistry();
    auto view = registry.view<RigidBodyComponent, BuoyancyComponent>();

    for (auto entity : view)
    {
        const auto& rb = view.get<RigidBodyComponent>(entity);
        if (!rb.BodyHandle.IsValid() || rb.Type != MotionType::Dynamic)
        {
            continue;
        }

        const auto it = m_CachedPlanes.find(entity);
        if (it == m_CachedPlanes.end() || !it->second.Valid)
        {
            continue;
        }

        const CachedBuoyancyPlane& plane = it->second;
        const auto& buoyancy = view.get<BuoyancyComponent>(entity);

        const float effectiveMass = (rb.Mass > 0.0f) ? rb.Mass : buoyancy.Mass;
        const float buoyancyRatio = (buoyancy.WaterDensity * buoyancy.Volume) / std::max(effectiveMass, 0.001f);

        physicsWorld.ApplyBuoyancyImpulse(
            rb.BodyHandle,
            plane.SurfacePos,
            plane.SurfaceNormal,
            buoyancyRatio,
            buoyancy.LinearDrag,
            buoyancy.AngularDrag,
            glm::vec3(plane.FluidVelocity.x, 0.0f, plane.FluidVelocity.y),
            fixedDt
        );
    }
}

const CachedBuoyancyPlane* BuoyancySystem::GetCachedPlane(entt::entity entity) const
{
    const auto it = m_CachedPlanes.find(entity);
    return (it != m_CachedPlanes.end()) ? &it->second : nullptr;
}

} // namespace HuntEngine
