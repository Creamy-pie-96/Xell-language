#include "InputManager.hpp"

#include <GLFW/glfw3.h>

namespace HuntEngine {
void InputManager::BeginFrame()
{
    m_KeysPressedThisFrame.fill(false);
    m_KeysReleasedThisFrame.fill(false);
    
    m_MouseButtonsPressedThisFrame.fill(false);
    m_MouseButtonsReleasedThisFrame.fill(false);

    m_JoyPadButtonsPressedThisFrame.fill(false);
    m_JoyPadButtonsReleasedThisFrame.fill(false);

    m_ScrollDelta = { 0.0, 0.0 }; // scroll is a per-frame delta
    m_MouseDelta = { 0.0, 0.0 };  // mouse delta is also per-frame

    // Find the first active gamepad instead of hardcoding GLFW_JOYSTICK_1
    bool gamepadFound = false;
    for (int jid = GLFW_JOYSTICK_1; jid <= GLFW_JOYSTICK_LAST; ++jid) {
        if (glfwJoystickIsGamepad(jid)) {
            PollGamepad(jid);
            gamepadFound = true;
            break;
        }
    }
    
    if (!gamepadFound) {
        m_CurrentJoyPadButtons.fill(false);
        m_CurrentJoyPadAxes.fill(0.0f);
    }
}

void InputManager::HandleKey(Key key, int action)
{
    if (key == Key::Unknown)
        return;

    std::size_t index = static_cast<std::size_t>(key);
    if (index >= MAX_KEYS) return;

    switch (action)
    {
        case GLFW_PRESS:
            m_CurrentKeys[index] = true;
            m_KeysPressedThisFrame[index] = true;
            break;
            
        case GLFW_REPEAT:
            m_CurrentKeys[index] = true;
            break;

        case GLFW_RELEASE:
            m_CurrentKeys[index] = false;
            m_KeysReleasedThisFrame[index] = true;
            break;
    }
}
void InputManager::HandleMouse(MouseKey key, int action)
{

    std::size_t index = static_cast<std::size_t>(key);
    if (index >= MAX_MOUSE_BUTTONS) return;

    switch (action)
    {
        case GLFW_PRESS:
            m_CurrentMouseButtons[index] = true;
            m_MouseButtonsPressedThisFrame[index] = true;
            break;

        case GLFW_RELEASE:
            m_CurrentMouseButtons[index] = false;
            m_MouseButtonsReleasedThisFrame[index] = true;
            break;
    }
}

void InputManager::HandleMouseMove(double x, double y)
{
    glm::dvec2 newPos{ x, y };
    if (m_FirstMouse) {
        m_MousePos = newPos;
        m_FirstMouse = false;
    }
    m_MouseDelta += newPos - m_MousePos;
    m_MousePos = newPos;
}

void InputManager::HandleScroll(double x, double y)
{
    m_ScrollDelta += glm::dvec2(x, y); // accumulate so fast scrolls aren't dropped
}

glm::dvec2 InputManager::GetMousePosition() const { return m_MousePos; }
glm::dvec2 InputManager::GetMouseDelta() const { return m_MouseDelta; }
glm::dvec2 InputManager::GetScrollDelta() const { return m_ScrollDelta; }

void InputManager::SetMousePosition(double x, double y)
{
    m_MousePos = { x, y };
}

bool InputManager::IsKeyPressed(Key key) const
{
    if (key == Key::Unknown)
        return false;

    std::size_t index = static_cast<std::size_t>(key);
    if (index >= MAX_KEYS) return false;

    return m_KeysPressedThisFrame[index];
}

bool InputManager::IsMousePressed(MouseKey key) const
{
    std::size_t index = static_cast<std::size_t>(key);
    if (index >= MAX_MOUSE_BUTTONS) return false;

    return m_MouseButtonsPressedThisFrame[index];
}

bool InputManager::IsKeyReleased(Key key) const
{
    if (key == Key::Unknown)
        return false;

    std::size_t index = static_cast<std::size_t>(key);
    if (index >= MAX_KEYS) return false;

    return m_KeysReleasedThisFrame[index];
}

bool InputManager::IsMouseReleased(MouseKey key) const
{

    std::size_t index = static_cast<std::size_t>(key);
    if (index >= MAX_MOUSE_BUTTONS) return false;

    return m_MouseButtonsReleasedThisFrame[index];
}

bool InputManager::IsKeyHeld(Key key) const
{
    if (key == Key::Unknown)
        return false;

    std::size_t index = static_cast<std::size_t>(key);
    if (index >= MAX_KEYS) return false;

    return m_CurrentKeys[index];
}

bool InputManager::IsMouseHeld(MouseKey key) const
{

    std::size_t index = static_cast<std::size_t>(key);
    if (index >= MAX_MOUSE_BUTTONS) return false;

    return m_CurrentMouseButtons[index];
}

bool InputManager::IsJoyPadButtonPressed(JoyPadButton button) const
{
    std::size_t index = static_cast<std::size_t>(button);
    if (index >= MAX_JOYPAD_BUTTONS) return false;

    return m_JoyPadButtonsPressedThisFrame[index];
}

bool InputManager::IsJoyPadButtonReleased(JoyPadButton button) const
{
    std::size_t index = static_cast<std::size_t>(button);
    if (index >= MAX_JOYPAD_BUTTONS) return false;

    return m_JoyPadButtonsReleasedThisFrame[index];
}

bool InputManager::IsJoyPadButtonHeld(JoyPadButton button) const
{
    std::size_t index = static_cast<std::size_t>(button);
    if (index >= MAX_JOYPAD_BUTTONS) return false;

    return m_CurrentJoyPadButtons[index];
}

float InputManager::GetJoyPadAxis(JoyPadAxis axis) const
{
    std::size_t index = static_cast<std::size_t>(axis);
    if (index >= MAX_JOYPAD_AXES) return 0.0f;

    return m_CurrentJoyPadAxes[index];
}


void InputManager::PollGamepad(int joypadId)
{
    if (joypadId < 0 || joypadId > GLFW_JOYSTICK_LAST)
        return;

    GLFWgamepadstate state;
    if (glfwGetGamepadState(joypadId, &state))
    {
        // buttons
        for (std::size_t i = 0; i < MAX_JOYPAD_BUTTONS; ++i)
        {
            bool isDown = (state.buttons[i] == GLFW_PRESS);
            if (isDown && !m_CurrentJoyPadButtons[i])
                m_JoyPadButtonsPressedThisFrame[i] = true;
            else if (!isDown && m_CurrentJoyPadButtons[i])
                m_JoyPadButtonsReleasedThisFrame[i] = true;
            m_CurrentJoyPadButtons[i] = isDown;
        }
        // axes
        for (std::size_t i = 0; i < MAX_JOYPAD_AXES; ++i)
            m_CurrentJoyPadAxes[i] = state.axes[i];
    }
    else
    {
        // Gamepad not connected
        m_CurrentJoyPadButtons.fill(false);
        m_CurrentJoyPadAxes.fill(0.0f);
    }
}

} // namespace HuntEngine