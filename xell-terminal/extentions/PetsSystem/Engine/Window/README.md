--> [WINDOW](../Window/README.md)

--> [INPUT_MANAGER](../InputManager/README.md)

--> [SHADER](../Shaders/README.md)

--> [MESH](../Mesh/README.md)

--> [CAMERA](../Camera/README.md)

--> [RENDERER](../Renderer/README.md)

--> [SIGNAL](../Signal/README.md)

--> [TIMER](../Timer/README.md)

--> [TEXTURE](../Texture/README.md)



# Window GUIDE

## Header File

```cpp
#include "Window.hpp"
```

## Class Definition

```cpp
namespace HuntEngine {

class Window
{
public:
    // Constructor
    Window(int width,
           int height,
           const std::string& title,
           InputManager& inputManager,
           GLFWmonitor* monitor = nullptr,
           GLFWwindow* sharedWindow = nullptr);

    ~Window();

    // Rule of 5: Prevent copying, allow moving
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;
    Window(Window&& other) noexcept;
    Window& operator=(Window&& other) noexcept;

    // Frame management
    void swapBuffers();
    void pollEvents();
    void setVsync(bool enabled);

    bool shouldClose() const;
    void close();

    // Getters
    GLFWwindow* getWindow() const;
    glm::ivec2 getSize() const;
    glm::ivec2 getPos() const;
    glm::dvec2 getCursorPos() const;
    std::string getTitle() const;
    GLFWmonitor* getMonitor() const;

    // Setters
    void setSize(const glm::ivec2& size);
    void setSize(int width, int height);
    void setPos(const glm::ivec2& pos);
    void setPos(int x, int y);
    void setTitle(const std::string& title);

    // Mouse cursor control
    void hideMouse();
    void showMouse();
    void disableMouse();
    void enableMouse();
    void toggleMouse();
    bool IsMouseDisabled() const;
    void setCursorPos(const glm::dvec2& pos);
    void setCursorPos(double x, double y);

    // Signals
    Signal<glm::dvec2> CursorWarped;
    Signal<int, int> WindowResized;

private:
    GLFWwindow* m_Window = nullptr;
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
```

## Private Members

| Member                    | Type                                            | Description                                                                                                                                   |
| :------------------------ | :---------------------------------------------- | :-------------------------------------------------------------------------------------------------------------------------------------------- |
| `m_Window`                | `GLFWwindow*`                                   | Raw handle to the underlying GLFW window.                                                                                                     |
| `m_Title`                 | `std::string`                                   | Cached title string; kept in sync with the actual window title via `setTitle`.                                                                |
| `m_InputManager`          | `InputManager&`                                 | Reference to the `InputManager` that receives all input events from this window’s callbacks. The referenced object must outlive the `Window`. |
| `s_WindowCount`           | `static int`                                    | Tracks the number of live `Window` instances. The first instance calls `glfwInit()`, the last calls `glfwTerminate()`.                        |
| `FramebufferSizeCallback` | `static void (GLFWwindow*, int, int)`           | GLFW callback that emits `WindowResized` with the new framebuffer dimensions.                                                                 |
| `CursorPositionCallback`  | `static void (GLFWwindow*, double, double)`     | Forwards absolute mouse position changes to `InputManager::HandleMouseMove`.                                                                  |
| `ScrollCallback`          | `static void (GLFWwindow*, double, double)`     | Forwards scroll deltas to `InputManager::HandleScroll`.                                                                                       |
| `KeyCallback`             | `static void (GLFWwindow*, int, int, int, int)` | Forwards key events (press/repeat/release) to `InputManager::HandleKey`.                                                                      |
| `MouseButtonCallback`     | `static void (GLFWwindow*, int, int, int)`      | Forwards mouse button events to `InputManager::HandleMouse`.                                                                                  |

## Public APIs

### Constructor & Destructor

| API                                                                                                                                                       | Parameters                                                                                                                                                                                                                                                                                                                                                   | Description                                                                                                         |
| :-------------------------------------------------------------------------------------------------------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------ |
| `Window(int width, int height, const std::string& title, InputManager& inputManager, GLFWmonitor* monitor = nullptr, GLFWwindow* sharedWindow = nullptr)` | `width`, `height` – window size in pixels.<br>`title` – initial window title.<br>`inputManager` – reference to an `InputManager` instance that will receive all input events.<br>`monitor` – if non‑null, creates a fullscreen window on that monitor.<br>`sharedWindow` – an existing GLFW window to share OpenGL resources (textures, buffers, etc.) with. | Creates an OS window and its OpenGL context. Initializes GLFW and GLAD if needed. Sets up all input callbacks.      |
| `~Window()`                                                                                                                                               | none                                                                                                                                                                                                                                                                                                                                                         | Destroys the GLFW window, decrements `s_WindowCount`, and calls `glfwTerminate()` if this was the last live window. |

> **Copy/move semantics**: Copying is deleted to prevent double destruction. Move is implemented – it transfers ownership of the GLFW window and moves the `Signal` objects. The `InputManager` reference is copied (the reference itself is copied, not the object).

### Frame Management

| API                           | Parameters                                                     | Description                                                                                                                                    |
| :---------------------------- | :------------------------------------------------------------- | :--------------------------------------------------------------------------------------------------------------------------------------------- |
| `void swapBuffers()`          | none                                                           | Swaps the front and back buffers, presenting the rendered frame to the screen. Call once per frame after all drawing.                          |
| `void pollEvents()`           | none                                                           | Processes all pending OS events (mouse movement, key presses, window resizes, etc.), triggering the registered callbacks. Call once per frame. |
| `void setVsync(bool enabled)` | `enabled` – `true` enables vertical sync, `false` disables it. | Controls whether buffer swaps are synchronized to the monitor’s refresh rate.                                                                  |
| `bool shouldClose() const`    | none                                                           | Returns `true` if the window has received a close request (user clicked X, or `close()` was called). Used as the loop condition.               |
| `void close()`                | none                                                           | Sets the internal close flag. The window is not destroyed until the destructor runs; this merely signals the loop to exit.                     |

### Getters

| API                               | Return Type    | Description                                                               |
| :-------------------------------- | :------------- | :------------------------------------------------------------------------ |
| `GLFWwindow* getWindow() const`   | `GLFWwindow*`  | Returns the raw GLFW window handle for direct GLFW API calls when needed. |
| `glm::ivec2 getSize() const`      | `glm::ivec2`   | Current window size (width, height) in screen coordinates.                |
| `glm::ivec2 getPos() const`       | `glm::ivec2`   | Current window position (x, y) on the desktop.                            |
| `glm::dvec2 getCursorPos() const` | `glm::dvec2`   | Current mouse cursor position relative to the window’s client area.       |
| `std::string getTitle() const`    | `std::string`  | The window’s current title.                                               |
| `GLFWmonitor* getMonitor() const` | `GLFWmonitor*` | The monitor this window is fullscreen on, or `nullptr` if windowed.       |

### Setters

| API                                       | Parameters                          | Description                                          |
| :---------------------------------------- | :---------------------------------- | :--------------------------------------------------- |
| `void setSize(const glm::ivec2& size)`    | `size` – new dimensions.            | Changes the window size (if not fullscreen).         |
| `void setSize(int width, int height)`     | `width`, `height` – new dimensions. | Same as above, separate parameters.                  |
| `void setPos(const glm::ivec2& pos)`      | `pos` – new position.               | Moves the window on the desktop (if not fullscreen). |
| `void setPos(int x, int y)`               | `x`, `y` – new position.            | Same as above, separate parameters.                  |
| `void setTitle(const std::string& title)` | `title` – new window title.         | Updates the window title bar and caches the string.  |

### Mouse Control

| API                                        | Parameters                   | Description                                                                                                                                                                                                                                                             |
| :----------------------------------------- | :--------------------------- | :---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `void hideMouse()`                         | none                         | **Legacy**: Warps the cursor to the window center, disables the cursor (GLFW_CURSOR_DISABLED), and updates the `InputManager` state.                                                                                                                                    |
| `void showMouse()`                         | none                         | **Legacy**: Enables the cursor (GLFW_CURSOR_NORMAL), warps it to the window center, and updates `InputManager` without emitting `CursorWarped`.                                                                                                                         |
| `void disableMouse()`                      | none                         | **Recommended for FPS style**: Warps the cursor to the window center, disables the cursor, updates `InputManager`, and **emits** `CursorWarped(center)`. This is the correct way to lock the mouse to the window while preserving consistent camera delta calculations. |
| `void enableMouse()`                       | none                         | **Recommended**: Enables the cursor (GLFW_CURSOR_NORMAL), warps to center, updates `InputManager`, and **emits** `CursorWarped(center)`.                                                                                                                                |
| `void toggleMouse()`                       | none                         | Toggles between `disableMouse()` and `enableMouse()` based on the current cursor mode.                                                                                                                                                                                  |
| `bool IsMouseDisabled() const`             | none                         | Returns `true` if the cursor is currently disabled (GLFW_CURSOR_DISABLED).                                                                                                                                                                                              |
| `void setCursorPos(const glm::dvec2& pos)` | `pos` – new cursor position. | Sets the cursor position and updates `InputManager` via `HandleMouseMove`.                                                                                                                                                                                              |
| `void setCursorPos(double x, double y)`    | `x`, `y` – new position.     | Same as above, separate coordinates.                                                                                                                                                                                                                                    |

### Signals

| Signal          | Signature          | Emitted when                                                                                                                                                                                                                               |
| :-------------- | :----------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `CursorWarped`  | `void(glm::dvec2)` | The cursor position is explicitly set by `disableMouse()`, `enableMouse()`, or (indirectly) by `hideMouse()`? (Note: `hideMouse` does not emit, but `disableMouse` does.) It is also emitted in the move assignment to forward the signal. |
| `WindowResized` | `void(int, int)`   | The window’s framebuffer is resized (via the GLFW framebuffer size callback). The parameters are the new width and height.                                                                                                                 |

> **Important**: The `CursorWarped` signal is intended to be used by camera or input systems to reset the mouse delta accumulation after a forced warp, preventing a large jump on the next frame.

## How to Use

```cpp
#include "Window.hpp"
#include "InputManager.hpp"

int main() {
    // Create an InputManager instance (must outlive the Window)
    HuntEngine::InputManager inputManager;

    // Create a window with the given size, title, and input manager
    HuntEngine::Window window(800, 600, "My Engine Window", inputManager);

    // Enable VSync (optional)
    window.setVsync(true);

    // Subscribe to the window resize signal if needed
    window.WindowResized.Connect([](int width, int height) {
        // Update projection matrices or viewport here
        glViewport(0, 0, width, height);
    });

    // Main loop
    while (!window.shouldClose()) {
        // VERY IMPORTANT: snapshot previous input state before polling events
        inputManager.beginFrame();

        // Process all pending OS events
        window.pollEvents();

        // ---- Your rendering code goes here ----

        // Swap buffers to present the frame
        window.swapBuffers();
    }

    // The window is automatically destroyed when it goes out of scope.
    return 0;
}
```

### Mouse Locking Example (FPS Camera)

```cpp
// To lock the mouse to the window (disable cursor and warp to center):
window.disableMouse();

// To release the mouse (e.g., when opening a menu):
window.enableMouse();

// To toggle between locked and unlocked:
window.toggleMouse();

// Check the current state:
if (window.IsMouseDisabled()) {
    // Handle camera rotation based on mouse delta
}
```

### Using the CursorWarped Signal for Camera

When you call `disableMouse()` or `enableMouse()`, the `CursorWarped` signal is emitted with the new cursor position (the window center). Connect to this signal to reset your camera’s accumulated delta:

```cpp
window.CursorWarped.Connect([](glm::dvec2 newPos) {
    // Reset the internal last mouse position to avoid a sudden jump
    camera->ResetMousePosition(newPos);
});
```

## Why `InputManager::BeginFrame()` Must Be Called Before `pollEvents()`

The `InputManager` implements per‑frame state tracking for keys (pressed/held/released) by comparing the current frame’s key state against the previous frame’s state. To correctly detect a key that _just_ became pressed or released, it must snapshot the old state **before** processing new events. The recommended order is:

1. `inputManager.beginFrame();` // copies `current` → `previous`
2. `window.pollEvents();` // updates `current` with new GLFW events

If you reverse the order, the snapshot will happen _after_ the new events have already updated `current`, so `previous` will equal `current` on the very frame a key changes, breaking all transition detection (`IsKeyPressed`, `IsKeyReleased`, etc.).

**Always** call `beginFrame()` immediately before `pollEvents()` at the start of each frame.
