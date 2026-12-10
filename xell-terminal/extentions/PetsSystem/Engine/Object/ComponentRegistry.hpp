#pragma once

#include "Object/Components.hpp"
#include "Object/WaterComponents.hpp"
#include "Physics/Components/PhysicsComponents.hpp"
#include <entt/entt.hpp>
#include <type_traits>
#include <unordered_map>

namespace HuntEngine {

template <typename... Ts>
struct ComponentGroup {};

// Single centralized list of all ECS components managed by Scene::Clone
using AllSceneComponents = ComponentGroup<
    TagComponent,
    TransformComponent,
    MeshRendererComponent,
    LightComponent,
    RigidBodyComponent,
    ColliderComponent,
    WaterBodyComponent,
    WaterSurfaceComponent,
    WaveProfileComponent,
    BuoyancyComponent,
    RiverSplineComponent,
    WaterfallComponent
>;

template <typename T>
void CopyComponentForClone(const entt::registry& src,
                           entt::registry& dst,
                           const std::unordered_map<entt::entity, entt::entity>& entityMap)
{
    auto view = src.view<const T>();
    for (auto srcEntity : view) {
        auto it = entityMap.find(srcEntity);
        if (it == entityMap.end()) continue;

        T copy = view.template get<const T>(srcEntity);

        if constexpr (std::is_same_v<T, RigidBodyComponent>) {
            // Fresh PhysicsWorld in the cloned scene will create its own Jolt bodies.
            copy.BodyHandle = {};
            copy.HasSyncedPose = false;
        } else if constexpr (std::is_same_v<T, TransformComponent>) {
            copy.IsDirty = true;
        }

        dst.emplace_or_replace<T>(it->second, std::move(copy));
    }
}

template <typename... Ts>
void CopyComponentGroupForClone(ComponentGroup<Ts...>,
                                const entt::registry& src,
                                entt::registry& dst,
                                const std::unordered_map<entt::entity, entt::entity>& entityMap)
{
    (CopyComponentForClone<Ts>(src, dst, entityMap), ...);
}

} // namespace HuntEngine
