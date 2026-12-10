#pragma once

#include "InputManager/InputActionMap.hpp"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <memory>
#include <type_traits>
#include <utility>

namespace HuntEngine {

class Camera
{
public:
    Camera(const glm::vec3& position = glm::vec3(0.0f, 0.0f,0.0f), const glm::quat& orientation = glm::quat(1,0,0,0), const float FoV = 45.0f, const float aspectRatio = 1.0f, const float Near = 0.1f, const float Far = 100.0f);

    // getters
    glm::vec3 getPosition() const;
    glm::quat getOrientation() const;

    glm::vec3 getForward() const;
    glm::vec3 getRight() const;
    glm::vec3 getUp() const;

    glm::mat4 getViewMatrix() const;
    glm::mat4 getProjectionMatrix() const;
    glm::mat4 getViewProjectionMatrix() const;

    float getFoV() const;
    float getAspectRatio() const;
    float getNear() const;
    float getFar() const;

    // setters
    void setPosition(const glm::vec3& position);
    void setOrientation(const glm::quat& orientation);

    void setFoV(float FoV); // expects degrees
    void setAspectRatio(float aspectRatio);
    void setNear(float Near);
    void setFar(float Far);

    // Utilities
    void translate(const glm::vec3& deltaPos);
    void rotate(const glm::quat& deltaRot);
    void rotate(float angleDegrees, const glm::vec3& axis);

    // Moves camera along its own local axes
    void translateLocal(const glm::vec3& deltaPos);
    void rotateLocal(const glm::quat& deltaRot);
    void rotateLocal(float angleDegrees, const glm::vec3& axis); // expects degrees

    void lookAt(const glm::vec3& target);
    
private:
    glm::vec3 m_Position;
    glm::quat m_Orientation;
    float m_FoV, m_AspectRatio, m_Near, m_Far;
};
    

class CameraController
{
public:
    virtual ~CameraController() = default;  
    virtual void Update(float deltaTime) = 0;
};

template <typename T, typename... Args>
std::shared_ptr<T> CreateCameraController(Args&&... args)
{
    static_assert(std::is_base_of_v<CameraController, T>, "T must derive from CameraController");
    return std::make_shared<T>(std::forward<Args>(args)...);
}

} // namespace HuntEngine