#include "GameObject.hpp"
#include "Scene.hpp"

namespace HuntEngine {

GameObject::GameObject(entt::entity handle, Scene* scene)
    : m_EntityHandle(handle), m_Scene(scene)
{
}

bool GameObject::IsValid() const
{
    if (m_Scene == nullptr) return false;
    return m_Scene->GetRegistry().valid(m_EntityHandle);
}

TransformComponent& GameObject::GetTransform()
{
    return GetComponent<TransformComponent>();
}

std::string& GameObject::GetName()
{
    return GetComponent<TagComponent>().Name;
}

void GameObject::Destroy()
{
    if (m_Scene) m_Scene->DestroyGameObject(*this);
}

void GameObject::SetParent(GameObject parent)
{
    if (m_Scene) m_Scene->SetEntityParent(*this, parent);
}

void GameObject::AddChild(GameObject child)
{
    if (m_Scene) m_Scene->SetEntityParent(child, *this);
}

GameObject GameObject::GetParent() const
{
    if (!HasComponent<RelationshipComponent>()) return {};
    auto& rel = GetComponent<RelationshipComponent>();
    if (rel.Parent != entt::null)
        return GameObject(rel.Parent, m_Scene);
    return {};
}

std::vector<GameObject> GameObject::GetChildren() const
{
    std::vector<GameObject> children;
    if (!HasComponent<RelationshipComponent>()) return children;
    
    auto& rel = GetComponent<RelationshipComponent>();
    entt::entity current = rel.FirstChild;
    while (current != entt::null)
    {
        children.push_back(GameObject(current, m_Scene));
        auto& childRel = m_Scene->GetRegistry().get<RelationshipComponent>(current);
        current = childRel.NextSibling;
    }
    return children;
}

entt::registry& GameObject::GetRegistry() const
{
    return m_Scene->GetRegistry();
}

} // namespace HuntEngine
