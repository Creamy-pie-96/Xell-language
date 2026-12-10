#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include "Window.hpp"
#include <glm/glm.hpp>

#include <string>
#include <iostream>
#include <stdexcept>

namespace HuntEngine {

int Window::s_WindowCount = 0;

Window::Window(int width,
               int height,
               const std::string& title,
               InputManager& inputManager,
               GLFWmonitor* monitor,
               GLFWwindow* sharedWindow)
      : m_InputManager(inputManager),
        m_Title(title)
{
    if (s_WindowCount == 0)
    {
        if (!glfwInit())
            throw std::runtime_error("Failed to initialize GLFW.");

        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_DEPTH_BITS, 24);
        glfwWindowHint(GLFW_STENCIL_BITS, 8);
    }

    GLFWmonitor* targetMonitor = monitor;
    if (width <= 0 || height <= 0)
    {
        targetMonitor = glfwGetPrimaryMonitor();
        if (targetMonitor)
        {
            const GLFWvidmode* mode = glfwGetVideoMode(targetMonitor);
            if (mode)
            {
                width = mode->width;
                height = mode->height;
                glfwWindowHint(GLFW_RED_BITS, mode->redBits);
                glfwWindowHint(GLFW_GREEN_BITS, mode->greenBits);
                glfwWindowHint(GLFW_BLUE_BITS, mode->blueBits);
                glfwWindowHint(GLFW_REFRESH_RATE, mode->refreshRate);
            }
        }
    }

    m_Window = glfwCreateWindow(
        width,
        height,
        title.c_str(),
        targetMonitor,
        sharedWindow);

    if (!m_Window)
        throw std::runtime_error("Failed to create GLFW window.");

    if (targetMonitor)
    {
        m_WindowedSize = glm::ivec2(int(width * 0.75f), int(height * 0.75f));
        m_WindowedPos = glm::ivec2(int(width * 0.125f), int(height * 0.125f));
    }
    else
    {
        m_WindowedSize = glm::ivec2(width, height);
        m_WindowedPos = glm::ivec2(100, 100);
    }

    glfwMakeContextCurrent(m_Window);

    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress))
        throw std::runtime_error("Failed to initialize GLAD.");

    glfwSetWindowUserPointer(m_Window, this);

    glfwSetFramebufferSizeCallback(m_Window, FramebufferSizeCallback);
    glfwSetMouseButtonCallback(m_Window, MouseButtonCallback);
    glfwSetCursorPosCallback(m_Window, CursorPositionCallback);
    glfwSetScrollCallback(m_Window, ScrollCallback);
    glfwSetKeyCallback(m_Window, KeyCallback);

    glm::dvec2 initialPos;
    glfwGetCursorPos(m_Window, &initialPos.x, &initialPos.y);
    m_InputManager.SetMousePosition(initialPos.x, initialPos.y);

    ++s_WindowCount;
}

Window::Window(const std::string& title,
               InputManager& inputManager,
               bool fullscreen)
      : Window(fullscreen ? 0 : 1280, fullscreen ? 0 : 720, title, inputManager)
{
}

Window::~Window()
{
    if (m_Window)
    {
        glfwDestroyWindow(m_Window);
        --s_WindowCount;
        if (s_WindowCount == 0)
            glfwTerminate();
    }
}

Window::Window(Window&& other) noexcept
    : m_Window(other.m_Window), m_Title(std::move(other.m_Title)), m_InputManager(other.m_InputManager), CursorWarped(std::move(other.CursorWarped)), WindowResized(std::move(other.WindowResized))
{
    other.m_Window = nullptr;
    if (m_Window) glfwSetWindowUserPointer(m_Window, this);
}

Window& Window::operator=(Window&& other) noexcept
{
    if (this != &other)
    {
        if (m_Window) 
        {
            glfwDestroyWindow(m_Window);
            --s_WindowCount;
            if (s_WindowCount == 0)
                glfwTerminate();
        }
        m_Window = other.m_Window;
        m_Title = std::move(other.m_Title);
        // m_InputManager is a reference, can't easily reassign, but window usually isn't reassigned after creation
        CursorWarped = std::move(other.CursorWarped);
        WindowResized = std::move(other.WindowResized);
        
        other.m_Window = nullptr;
        if (m_Window) glfwSetWindowUserPointer(m_Window, this);
    }
    return *this;
}

void Window::swapBuffers()
{
    glfwSwapBuffers(m_Window);
}

void Window::setVsync(bool enabled)
{
    glfwSwapInterval(enabled ? 1 : 0);
}

void Window::pollEvents()
{
    glfwPollEvents();
}

bool Window::shouldClose() const
{
    return glfwWindowShouldClose(m_Window);
}

GLFWwindow* Window::getWindow() const
{
    return m_Window;
}

void Window::close()
{
    glfwSetWindowShouldClose(m_Window, true);
}

void Window::hideMouse()
{
    glm::dvec2 center = glm::dvec2(getSize()) * 0.5;
    glfwSetCursorPos(m_Window, center.x, center.y);
    m_InputManager.SetMousePosition(center.x, center.y);
    glfwSetInputMode(m_Window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
}

std::string Window::getTitle() const
{
    return m_Title;
}

void Window::setTitle(const std::string& title)
{
    glfwSetWindowTitle(m_Window, title.c_str());
    m_Title = title;
}

void Window::showMouse()
{
    glfwSetInputMode(m_Window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    glm::dvec2 center = glm::dvec2(getSize()) * 0.5;
    glfwSetCursorPos(m_Window, center.x, center.y);
    m_InputManager.SetMousePosition(center.x, center.y);
}

void Window::setCursorPos(double xpos, double ypos)
{
    glfwSetCursorPos(m_Window, xpos, ypos);
    m_InputManager.SetMousePosition(xpos, ypos);
}

void Window::setCursorPos(const glm::dvec2& pos)
{
    glfwSetCursorPos(m_Window, pos.x, pos.y);
    m_InputManager.SetMousePosition(pos.x, pos.y);
}

glm::dvec2 Window::getCursorPos() const
{
    glm::dvec2 pos;
    glfwGetCursorPos(m_Window, &pos.x, &pos.y);
    return pos;
}

glm::ivec2 Window::getSize() const
{
    glm::ivec2 size;
    glfwGetWindowSize(m_Window, &size.x, &size.y);
    return size;
}

void Window::setSize(int width, int height)
{
    glfwSetWindowSize(m_Window, width, height);
}

void Window::setSize(const glm::ivec2& size)
{
    glfwSetWindowSize(m_Window, size.x, size.y);
}

glm::ivec2 Window::getPos() const
{
    glm::ivec2 pos;
    glfwGetWindowPos(m_Window, &pos.x, &pos.y);
    return pos;
}

void Window::setPos(int xpos, int ypos)
{
    glfwSetWindowPos(m_Window, xpos, ypos);
}

void Window::setPos(const glm::ivec2& pos)
{
    glfwSetWindowPos(m_Window, pos.x, pos.y);
}

GLFWmonitor* Window::getMonitor() const
{
    return glfwGetWindowMonitor(m_Window);
}

glm::ivec2 Window::getFramebufferSize() const
{
    glm::ivec2 size(0);
    if (m_Window)
    {
        glfwGetFramebufferSize(m_Window, &size.x, &size.y);
    }
    return size;
}

bool Window::isFullscreen() const
{
    return m_Window && (glfwGetWindowMonitor(m_Window) != nullptr);
}

void Window::setFullscreen(bool fullscreen)
{
    if (!m_Window || isFullscreen() == fullscreen) return;

    GLFWmonitor* monitor = glfwGetPrimaryMonitor();
    const GLFWvidmode* mode = monitor ? glfwGetVideoMode(monitor) : nullptr;

    if (fullscreen && monitor && mode) {
        glfwGetWindowPos(m_Window, &m_WindowedPos.x, &m_WindowedPos.y);
        glfwGetWindowSize(m_Window, &m_WindowedSize.x, &m_WindowedSize.y);
        glfwSetWindowMonitor(m_Window, monitor, 0, 0, mode->width, mode->height, mode->refreshRate);
    } else {
        glfwSetWindowMonitor(m_Window, nullptr, m_WindowedPos.x, m_WindowedPos.y, m_WindowedSize.x, m_WindowedSize.y, 0);
    }

    glm::ivec2 fb = getFramebufferSize();
    WindowResized.Emit(fb.x, fb.y);
}

void Window::disableMouse()
{
    glm::dvec2 center = glm::dvec2(getSize()) * 0.5;
    
    // 1. Ask the OS to warp the cursor back to the center of our window
    glfwSetCursorPos(m_Window, center.x, center.y);
    
    // 2. Lock the cursor
    glfwSetInputMode(m_Window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
    
    // 3. Force the InputManager to instantly sync to this new centered coordinate!
    // If we don't do this, it will wait until the next pollEvents() to catch up, causing a 1-frame snap.
    m_InputManager.SetMousePosition(center.x, center.y);
    
    // 4. Tell the camera to treat the center as the new origin.
    CursorWarped.Emit(center);
}

void Window::enableMouse()
{
    glfwSetInputMode(m_Window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    
    // Optionally center the cursor when a menu opens
    glm::dvec2 center = glm::dvec2(getSize()) * 0.5;
    glfwSetCursorPos(m_Window, center.x, center.y);
    CursorWarped.Emit(center);
}

void Window::toggleMouse()
{
    if (glfwGetInputMode(m_Window, GLFW_CURSOR) == GLFW_CURSOR_DISABLED)
        enableMouse();
    else
        disableMouse();
}

bool Window::IsMouseDisabled() const
{
    return glfwGetInputMode(m_Window, GLFW_CURSOR) == GLFW_CURSOR_DISABLED;
}

// ------------------------------------------------------------
// Callbacks
// ------------------------------------------------------------

void Window::FramebufferSizeCallback(GLFWwindow* window,
                                       int width,
                                       int height)
{
    Window* self = static_cast<Window*>(glfwGetWindowUserPointer(window));
    if (self) self->WindowResized.Emit(width, height);
}

void Window::CursorPositionCallback(GLFWwindow* window, double xpos, double ypos)
{
    Window* self = static_cast<Window*>(glfwGetWindowUserPointer(window));
    if (!self) return;
    self->m_InputManager.HandleMouseMove(xpos, ypos);
}

void Window::ScrollCallback(GLFWwindow* window, double xoffset, double yoffset)
{
    Window* self = static_cast<Window*>(glfwGetWindowUserPointer(window));
    if (!self) return;
    self->m_InputManager.HandleScroll(xoffset, yoffset);
}
void Window::KeyCallback(GLFWwindow* window,
                          int key,
                          int scancode,
                          int action,
                          int mods)
{
    Window* self = static_cast<Window*>(glfwGetWindowUserPointer(window));

    if (!self)
        return;

    self->m_InputManager.HandleKey(
        static_cast<Key>(key),
        action);
}

void Window::MouseButtonCallback(GLFWwindow* window,
                                 int button,
                                 int action,
                                 int mods)
{
    Window* self = static_cast<Window*>(glfwGetWindowUserPointer(window));
    if (!self) return;
    self->m_InputManager.HandleMouse(static_cast<MouseKey>(button), action);
}

} // namespace HuntEngine
