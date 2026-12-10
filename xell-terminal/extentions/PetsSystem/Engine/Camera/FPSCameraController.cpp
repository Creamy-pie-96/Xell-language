#include "FPSCameraController.hpp"
#include <iostream>

namespace HuntEngine {
FPSCameraController::FPSCameraController(std::shared_ptr<Camera> camera, std::shared_ptr<InputActionMap> actionMap, std::shared_ptr<Window> window)
    : m_Camera(camera), m_ActionMap(actionMap), m_Window(window)
{
    m_InitialOrientation = m_Camera->getOrientation();
}

void FPSCameraController::ConnectSignals()
{
    m_Window->WindowResized.Connect(shared_from_this(), &FPSCameraController::OnWindowResized);
}

void FPSCameraController::OnWindowResized(int width, int height)
{
    m_Camera->setAspectRatio(static_cast<float>(width) / std::max(height, 1));
}

void FPSCameraController::Update(float deltaTime)
{
    // movement: axes give -1..+1, translateLocal moves along the camera's OWN axes
    float forwardAxis = m_ActionMap->GetAxisValue("MoveForward");
    float rightAxis    = m_ActionMap->GetAxisValue("MoveRight");

    glm::vec3 moveDir(rightAxis, 0.0f, -forwardAxis); // -Z is "forward" in local space
    if (glm::length(moveDir) > 0.0f)
        m_Camera->translateLocal(glm::normalize(moveDir) * m_MoveSpeed * deltaTime);

    // look: yaw around world-up, pitch around the camera's own current right axis
    float lookRight = m_ActionMap->GetAxisValue("LookRight");
    float lookUp    = m_ActionMap->GetAxisValue("LookUp");

    float yawDelta   = -lookRight * m_MouseSensitivity;
    float pitchDelta = -lookUp * m_MouseSensitivity;

    m_Yaw += yawDelta;
    m_Pitch += pitchDelta;
    
    m_Pitch = glm::clamp(m_Pitch, -89.0f, 89.0f);
    
    // Construct orientation from yaw and pitch
    glm::quat pitchQuat = glm::angleAxis(glm::radians(m_Pitch), glm::vec3(1.0f, 0.0f, 0.0f));
    glm::quat yawQuat = glm::angleAxis(glm::radians(m_Yaw), glm::vec3(0.0f, 1.0f, 0.0f));
    
    // Apply pitch around the local X axis of the initial orientation, and yaw around the world Y axis
    glm::quat orientation = glm::normalize(yawQuat * m_InitialOrientation * pitchQuat);
    m_Camera->setOrientation(orientation);
}
} // namespace HuntEngine
