#include "Camera.hpp"

namespace HuntEngine { 
Camera::Camera(const glm::vec3& position, const glm::quat& orientation, const float FoV, const float aspectRatio, const float Near, const float Far):
    m_Position(position),
    m_Orientation(orientation),
    m_FoV(FoV),
    m_AspectRatio(aspectRatio),
    m_Near(Near),
    m_Far(Far)
{
}

glm::vec3 Camera::getPosition() const
{
    return m_Position;
}

glm::quat Camera::getOrientation() const
{
    return m_Orientation;
}

float Camera::getFoV() const
{
    return m_FoV;
}

float Camera::getAspectRatio() const
{
    return m_AspectRatio;
}

float Camera::getNear() const
{
    return m_Near;
}

float Camera::getFar() const
{
    return m_Far;
}

void Camera::setPosition(const glm::vec3& position)
{
    m_Position = position;
}

void Camera::setOrientation(const glm::quat& orientation)
{
    m_Orientation = orientation;
}

void Camera::setFoV(const float fov)
{
    m_FoV = fov;
}

void Camera::setAspectRatio(const float aspectRatio)
{
    m_AspectRatio = aspectRatio;
}

void Camera::setNear(const float Near)
{
    m_Near = Near;
}

void Camera::setFar(const float Far)
{
    m_Far = Far;
}

glm::mat4 Camera::getViewMatrix() const
{
    return glm::lookAt(m_Position, m_Position + m_Orientation * glm::vec3(0,0,-1), m_Orientation * glm::vec3(0,1,0));
}

glm::mat4 Camera::getProjectionMatrix() const
{
    return glm::perspective(glm::radians(m_FoV), m_AspectRatio, m_Near, m_Far);
}

glm::mat4 Camera::getViewProjectionMatrix() const
{
    return getProjectionMatrix() * getViewMatrix();
}


void Camera::translate(const glm::vec3& deltaPos)
{
    m_Position += deltaPos;
}

void Camera::rotate(const glm::quat& deltaRot)
{
    m_Orientation = glm::normalize(deltaRot * m_Orientation);   // world-space
}

void Camera::rotate(float angleDegrees, const glm::vec3& axis)
{
    glm::quat delta = glm::angleAxis(glm::radians(angleDegrees), glm::normalize(axis));
    m_Orientation = glm::normalize(delta * m_Orientation);      // world-space
}



void Camera::translateLocal(const glm::vec3& deltaPos)
{
    m_Position += m_Orientation * deltaPos;   // quat * vec3 rotates the vector into world space
}

void Camera::rotateLocal(const glm::quat& deltaRot)
{
    m_Orientation = glm::normalize(m_Orientation * deltaRot);   // local-space
}

void Camera::rotateLocal(float angleDegrees, const glm::vec3& axis)
{
    glm::quat delta = glm::angleAxis(glm::radians(angleDegrees), glm::normalize(axis));
    m_Orientation = glm::normalize(m_Orientation * delta);      // local-space
}

void Camera::lookAt(const glm::vec3& target)
{
    glm::mat4 view = glm::lookAt(m_Position, target, glm::vec3(0, 1, 0));
    m_Orientation = glm::normalize(glm::quat_cast(glm::inverse(view)));
}

glm::vec3 Camera::getForward() const
{
    return glm::normalize(m_Orientation * glm::vec3(0, 0, -1));
}

glm::vec3 Camera::getRight() const
{
    return glm::normalize(m_Orientation * glm::vec3(1, 0, 0));
}

glm::vec3 Camera::getUp() const
{
    return glm::normalize(m_Orientation * glm::vec3(0, 1, 0));
}

} // namespace HuntEngine
