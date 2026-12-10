#pragma once

#include "Transform/Transform.hpp"
#include "Mesh/Mesh.hpp"
#include "Materials/Material.hpp"
#include "Lighting/Light.hpp"
#include "Renderer/Renderer.hpp"
#include <entt/entt.hpp>
#include <string>
#include <memory>
#include <glm/glm.hpp>

namespace HuntEngine {

struct TagComponent
{
    std::string Name = "Entity";

    TagComponent() = default;
    TagComponent(const TagComponent&) = default;
    TagComponent(const std::string& name) : Name(name) {}
};

struct TransformComponent
{
    Transform LocalTransform;
    glm::mat4 WorldMatrix = glm::mat4(1.0f);
    glm::mat4 PrevWorldMatrix = glm::mat4(1.0f);
    bool IsDirty = true;

    TransformComponent() = default;
    TransformComponent(const TransformComponent&) = default;
    TransformComponent(const Transform& transform) : LocalTransform(transform) {}
};

struct MeshRendererComponent
{
    std::shared_ptr<Mesh> MeshData;
    std::shared_ptr<Material> MaterialData;
    bool Active = true;
    bool ExcludeFromSceneAABB = false;
    bool ExcludeFromWaterDepth = false;
    uint32_t MaterialIndex = (uint32_t)-1;

    MeshRendererComponent() = default;
    MeshRendererComponent(const MeshRendererComponent&) = default;
    MeshRendererComponent(std::shared_ptr<Mesh> mesh, std::shared_ptr<Material> material)
        : MeshData(mesh), MaterialData(material) {
        if (material && !material->IsTransparent()) {
            // Auto-register material to get a stable index for the SSBO
            MaterialIndex = Renderer::RegisterMaterial(material);
        }
    }
};

struct LightComponent
{
    std::shared_ptr<Light> LightData;

    LightComponent() = default;
    LightComponent(const LightComponent&) = default;
    LightComponent(std::shared_ptr<Light> light) : LightData(light) {}
};

// Intrusive linked-list relationship for hierarchy
struct RelationshipComponent
{
    std::size_t ChildrenCount = 0;
    entt::entity Parent = entt::null;
    entt::entity FirstChild = entt::null;
    entt::entity PrevSibling = entt::null;
    entt::entity NextSibling = entt::null;

    RelationshipComponent() = default;
    RelationshipComponent(const RelationshipComponent&) = default;
};

} // namespace HuntEngine
