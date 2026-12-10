#pragma once

#include <glm/glm.hpp>
#include <string>

struct GLFWwindow;
struct GLFWmonitor;
#include "InputManager/InputManager.hpp"
#include "Signal/Signal.hpp"
namespace HuntEngine {

class Window
{
public:
    
    // constructor
    Window(int width,
           int height,
           const std::string& title,
           InputManager& inputManager,
           GLFWmonitor* monitor = nullptr,
           GLFWwindow* sharedWindow = nullptr
        );

    // Fullscreen constructor: automatically detects native monitor resolution
    Window(const std::string& title,
           InputManager& inputManager,
           bool fullscreen = true
        );

    ~Window();

    // Rule of 5: Prevent copying to avoid double-freeing GLFW window, allow moving
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;
    Window(Window&& other) noexcept;
    Window& operator=(Window&& other) noexcept;

    void swapBuffers();
    void pollEvents();
    void setVsync(bool enabled);

    bool shouldClose() const;
    void close();

    // Getters
    GLFWwindow* getWindow() const;
    glm::ivec2 getSize() const;
    glm::ivec2 getFramebufferSize() const;
    glm::ivec2 getPos() const;
    glm::dvec2 getCursorPos() const;
    std::string getTitle() const;
    GLFWmonitor* getMonitor() const;
    bool isFullscreen() const;
    
    // Setters
    void setSize(const glm::ivec2& size);
    void setSize(int width, int height);
    void setPos(const glm::ivec2& pos);
    void setPos(int x, int y);
    void setTitle(const std::string& title);
    void setFullscreen(bool fullscreen);

    // Utility functions
    void hideMouse();
    void showMouse();
    void disableMouse();
    void enableMouse();
    void toggleMouse();
    bool IsMouseDisabled() const;
    void setCursorPos(const glm::dvec2& pos);
    void setCursorPos(double x, double y);

    Signal<glm::dvec2> CursorWarped;
    Signal<int, int> WindowResized;

private:
    GLFWwindow* m_Window = nullptr;
    glm::ivec2 m_WindowedPos{100, 100};
    glm::ivec2 m_WindowedSize{1280, 720};

    std::string m_Title;

    InputManager& m_InputManager;

    static int s_WindowCount;

    static void FramebufferSizeCallback(GLFWwindow* window,
                                          int width,
                                          int height);

    static void CursorPositionCallback(GLFWwindow* window,
                                         double xpos,
                                         double ypos);

    static void ScrollCallback(GLFWwindow* window,
                                double xoffset,
                                double yoffset);

    static void KeyCallback(GLFWwindow* window,
                             int key,
                             int scancode,
                             int action,
                             int mods);

    static void MouseButtonCallback(GLFWwindow* window,
                                 int button,
                                 int action,
                                 int mods);
};

} // namespace HuntEngine