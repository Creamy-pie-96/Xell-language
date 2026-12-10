#pragma once

#include <array>

#include "Keys.hpp"
#include <glm/glm.hpp>
namespace HuntEngine {
class InputManager
{
public:
    InputManager() = default;
    ~InputManager() = default;

    // Called at the beginning of every frame
    void BeginFrame();

    // Called by the Window's GLFW callback
    void HandleKey(Key key, int action);
    void HandleMouse(MouseKey key, int action);
    void HandleMouseMove(double x, double y);
    void HandleScroll(double x, double y);



    // Queries
    bool IsKeyPressed(Key key) const;
    bool IsKeyReleased(Key key) const;
    bool IsKeyHeld(Key key) const;
    bool IsMousePressed(MouseKey key) const;
    bool IsMouseReleased(MouseKey key) const;
    bool IsMouseHeld(MouseKey key) const;
    bool IsJoyPadButtonPressed(JoyPadButton button) const;
    bool IsJoyPadButtonReleased(JoyPadButton button) const;
    bool IsJoyPadButtonHeld(JoyPadButton button) const;
    float GetJoyPadAxis(JoyPadAxis axis) const;

    
    glm::dvec2 GetMousePosition() const;
    glm::dvec2 GetMouseDelta() const;
    glm::dvec2 GetScrollDelta() const;
    void SetMousePosition(double x, double y);

private:
    static constexpr std::size_t MAX_KEYS = 512;
    static constexpr std::size_t MAX_MOUSE_BUTTONS = 8;
    static constexpr std::size_t MAX_JOYPAD_AXES = 6;
    static constexpr std::size_t MAX_JOYPAD_BUTTONS = 15;


    glm::dvec2 m_MousePos{0.0, 0.0};
    glm::dvec2 m_MouseDelta{0.0, 0.0};
    glm::dvec2 m_ScrollDelta{0.0, 0.0};
    bool m_FirstMouse = true;

    std::array<bool, MAX_KEYS> m_CurrentKeys{};
    std::array<bool, MAX_KEYS> m_KeysPressedThisFrame{};
    std::array<bool, MAX_KEYS> m_KeysReleasedThisFrame{};

    std::array<bool, MAX_MOUSE_BUTTONS> m_CurrentMouseButtons{};
    std::array<bool, MAX_MOUSE_BUTTONS> m_MouseButtonsPressedThisFrame{};
    std::array<bool, MAX_MOUSE_BUTTONS> m_MouseButtonsReleasedThisFrame{};

    std::array<bool, MAX_JOYPAD_BUTTONS> m_CurrentJoyPadButtons{};
    std::array<bool, MAX_JOYPAD_BUTTONS> m_JoyPadButtonsPressedThisFrame{};
    std::array<bool, MAX_JOYPAD_BUTTONS> m_JoyPadButtonsReleasedThisFrame{};

    std::array<float, MAX_JOYPAD_AXES> m_CurrentJoyPadAxes{};
    void PollGamepad(int joypadId);
};
} // namespace HuntEngine