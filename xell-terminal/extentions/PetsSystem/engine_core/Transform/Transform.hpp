#pragma once
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace HuntEngine {

class Transform
{
public:
    Transform();
    Transform(const glm::vec3& position, const glm::quat& rotation = glm::identity<glm::quat>(), 
              const glm::vec3& scale = glm::vec3(1.0f));

    // Getters
    glm::vec3 GetPosition() const { return m_Position; }
    glm::quat GetRotation() const { return m_Rotation; }
    glm::vec3 GetScale() const { return m_Scale; }
    glm::vec3 GetRotationEuler() const;

    // Setters
    void SetPosition(const glm::vec3& position);
    void SetRotation(const glm::quat& rotation);
    void SetRotationEuler(const glm::vec3& eulerDegrees);
    void SetScale(const glm::vec3& scale);

    // Transform operations
    void Translate(const glm::vec3& delta);
    void Rotate(const glm::quat& delta);
    void Rotate(float angleDegrees, const glm::vec3& axis);
    void Scale(const glm::vec3& value);
    void AddScale(const glm::vec3& delta);

    // Compute matrices
    glm::mat4 GetLocalMatrix() const;

    // Direction vectors
    glm::vec3 GetForward() const;
    glm::vec3 GetRight() const;
    glm::vec3 GetUp() const;

private:
    glm::vec3 m_Position = glm::vec3(0.0f);
    glm::quat m_Rotation = glm::identity<glm::quat>();
    glm::vec3 m_Scale = glm::vec3(1.0f);
    mutable bool m_IsDirty = true;
    mutable glm::mat4 m_LocalMatrix = glm::mat4(1.0f);
};

} // end of namespace HuntEngine