#include "Transform.hpp"

namespace HuntEngine {

Transform::Transform()
    : m_Position(0.0f), m_Rotation(glm::identity<glm::quat>()), m_Scale(1.0f)
{
}

Transform::Transform(const glm::vec3& position, const glm::quat& rotation, const glm::vec3& scale)
    : m_Position(position), m_Rotation(rotation), m_Scale(scale)
{
}

void Transform::SetPosition(const glm::vec3& position)
{
    m_IsDirty = true;
    m_Position = position;
}

void Transform::SetRotation(const glm::quat& rotation)
{
    m_IsDirty = true;
    m_Rotation = glm::normalize(rotation);
}

void Transform::SetScale(const glm::vec3& scale)
{
    m_IsDirty = true;
    m_Scale = scale;
}

void Transform::Translate(const glm::vec3& delta)
{
    m_IsDirty = true;
    m_Position += delta;
}

void Transform::Rotate(const glm::quat& delta)
{
    m_IsDirty = true;
    m_Rotation = glm::normalize(delta * m_Rotation);
}

void Transform::Rotate(float angleDegrees, const glm::vec3& axis)
{
    m_IsDirty = true;
    glm::quat delta = glm::angleAxis(glm::radians(angleDegrees), glm::normalize(axis));
    m_Rotation = glm::normalize(delta * m_Rotation);
}

void Transform::Scale(const glm::vec3& value)
{
    m_IsDirty = true;
    m_Scale *= value;
}

void Transform::AddScale(const glm::vec3& delta)
{
    m_IsDirty = true;
    m_Scale += delta;
}

void Transform::SetRotationEuler(const glm::vec3& eulerDegrees)
{
    m_IsDirty = true;
    m_Rotation = glm::quat(glm::radians(eulerDegrees));
}

glm::vec3 Transform::GetRotationEuler() const
{
    return glm::degrees(glm::eulerAngles(m_Rotation));
}

glm::mat4 Transform::GetLocalMatrix() const
{
    if (m_IsDirty) {
        glm::mat4 transform = glm::translate(glm::mat4(1.0f), m_Position);
        transform = transform * glm::mat4_cast(m_Rotation);
        transform = glm::scale(transform, m_Scale);
        m_LocalMatrix = transform;
        m_IsDirty = false;
    }
    return m_LocalMatrix;
}

glm::vec3 Transform::GetForward() const
{
    return glm::normalize(m_Rotation * glm::vec3(0.0f, 0.0f, -1.0f));
}

glm::vec3 Transform::GetRight() const
{
    return glm::normalize(m_Rotation * glm::vec3(1.0f, 0.0f, 0.0f));
}

glm::vec3 Transform::GetUp() const
{
    return glm::normalize(m_Rotation * glm::vec3(0.0f, 1.0f, 0.0f));
}

} // namespace HuntEngine