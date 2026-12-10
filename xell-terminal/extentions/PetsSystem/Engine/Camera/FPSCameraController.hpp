#pragma once
#include "Window/Window.hpp"
#include "Camera.hpp"
#include "InputManager/InputActionMap.hpp"

namespace HuntEngine {

class FPSCameraController : public CameraController, public std::enable_shared_from_this<FPSCameraController>
{
public:
    FPSCameraController(std::shared_ptr<Camera> camera, std::shared_ptr<InputActionMap> actionMap, std::shared_ptr<Window> window);
    void Update(float deltaTime) override;

    void OnWindowResized(int width, int height);
    void ConnectSignals();
    void SetMoveSpeed(float speed) { m_MoveSpeed = speed; }
    float GetMoveSpeed() const { return m_MoveSpeed; }

private:
    std::shared_ptr<Camera> m_Camera;
    std::shared_ptr<InputActionMap> m_ActionMap;
    std::shared_ptr<Window> m_Window;
    glm::quat m_InitialOrientation;
    float m_MoveSpeed = 5.0f;
    float m_MouseSensitivity = 0.2f; // Increased slightly as degrees are more sensitive
    
    float m_Yaw = 0.0f;
    float m_Pitch = 0.0f;
};

} // namespace HuntEngine