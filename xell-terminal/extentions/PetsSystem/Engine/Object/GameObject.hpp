#pragma once
#include <entt/entt.hpp>
#include <memory>
#include <string>
#include <vector>
#include "Components.hpp"
#include "Scene.hpp"

namespace HuntEngine {

class Scene;

class GameObject
{
public:
    GameObject() = default;
    GameObject(entt::entity handle, Scene* scene);
    GameObject(const GameObject& other) = default;

    template<typename T, typename... Args>
    T& AddComponent(Args&&... args)
    {
        return m_Scene->GetRegistry().emplace<T>(m_EntityHandle, std::forward<Args>(args)...);
    }

    template<typename T, typename... Args>
    T& AddOrReplaceComponent(Args&&... args)
    {
        return m_Scene->GetRegistry().emplace_or_replace<T>(m_EntityHandle, std::forward<Args>(args)...);
    }

    template<typename T>
    T& GetComponent()
    {
        return m_Scene->GetRegistry().get<T>(m_EntityHandle);
    }

    template<typename T>
    const T& GetComponent() const
    {
        return m_Scene->GetRegistry().get<T>(m_EntityHandle);
    }

    template<typename T>
    bool HasComponent() const
    {
        return m_Scene->GetRegistry().all_of<T>(m_EntityHandle);
    }

    template<typename T>
    void RemoveComponent()
    {
        m_Scene->GetRegistry().remove<T>(m_EntityHandle);
    }

    operator bool() const { return m_EntityHandle != entt::null && m_Scene != nullptr; }
    operator entt::entity() const { return m_EntityHandle; }
    
    bool operator==(const GameObject& other) const {
        return m_EntityHandle == other.m_EntityHandle && m_Scene == other.m_Scene;
    }

    bool operator!=(const GameObject& other) const {
        return !(*this == other);
    }
    
    bool IsValid() const;

    // Helper functions that map to components
    TransformComponent& GetTransform();
    std::string& GetName();
    
    // Relationship helpers
    void AddChild(GameObject child);
    void SetParent(GameObject parent);
    GameObject GetParent() const;
    std::vector<GameObject> GetChildren() const;

    // Remove from scene wrapper
    void Destroy();

    Scene* GetScene() const { return m_Scene; }
    entt::registry& GetRegistry() const;

private:
    entt::entity m_EntityHandle{ entt::null };
    Scene* m_Scene = nullptr;
};

} // namespace HuntEngine