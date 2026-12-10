--> [WINDOW](../Window/README.md) 

--> [INPUT_MANAGER](../InputManager/README.md) 

--> [SHADER](../Shaders/README.md) 

--> [MESH](../Mesh/README.md)

--> [CAMERA](../Camera/README.md)

--> [RENDERER](../Renderer/README.md)

--> [SIGNAL](../Signal/README.md)

--> [TIMER](../Timer/README.md)

--> [TEXTURE](../Texture/README.md)



# Timer GUIDE

## Header File
```cpp
#include "Timer.hpp"
```

## Class Definition
```cpp
namespace HuntEngine {

class Timer
{
public:
    explicit Timer(float maxDeltaTime = 0.05f);

    float Tick();

private:
    float m_LastFrameTime = 0.0f;
    float m_MaxDeltaTime = 0.05f;
};

} // namespace HuntEngine
```

## Private Members
- `float m_LastFrameTime` – stores the time (in seconds) of the previous frame, as returned by `glfwGetTime()`.
- `float m_MaxDeltaTime` – the maximum allowed delta time per frame. The `Tick()` method clamps the returned delta to this value to avoid large jumps (e.g., after a debugger break or window dragging).

## Public APIs

| API | Parameters | Description | Return Type | Purpose |
|:---|:---|:---|:---:|:---|
| `Timer(float maxDeltaTime = 0.05f)` | `maxDeltaTime` – the maximum delta time allowed (default 0.05s, i.e. 20 FPS equivalent). | Constructor. Initializes the timer by recording the current time (via `glfwGetTime()`) and storing the max delta value. | `Timer` | Create a timer instance. |
| `Tick()` | None | Returns the time elapsed since the last call to `Tick()`, clamped to `m_MaxDeltaTime`. It updates the internal last‑frame time to the current time. | `float` | Get clamped delta time for this frame. |

## Notes

1. **Time source**: The timer uses `glfwGetTime()`, which returns a double in seconds since GLFW was initialized. Therefore, GLFW must be initialized **before** constructing a `Timer` object (i.e., after `glfwInit()` has been called). The `Window` class already initializes GLFW, so in practice you can create a `Timer` after the `Window` exists.

2. **Delta time clamping**: The `Tick()` method applies `std::min(deltaTime, m_MaxDeltaTime)`. This prevents large time steps that could cause physics or movement to "jump" if the application stalls (e.g., during loading, debugging breakpoints, or window resizing). The default `0.05f` corresponds to 20 FPS – a reasonable cap for most games.

3. **First call**: The first call to `Tick()` computes the delta from the constructor call to that point. If you call `Tick()` immediately after construction, the delta will be nearly zero. It is intended to be called once per frame, at the start of the game loop.

4. **No automatic update**: The timer does not automatically update; you must call `Tick()` manually each frame to advance the internal state.

5. **Thread safety**: The timer is not thread‑safe; all calls should be made from the main thread (where GLFW is running).

## How to Use

### Basic usage in a game loop

```cpp
#include "Timer.hpp"
#include "Window.hpp"

// Create a timer (with default 0.05s max delta)
HuntEngine::Timer timer;

// In your main loop:
while (!window.shouldClose())
{
    // Get the clamped delta time for this frame
    float deltaTime = timer.Tick();

    // Use deltaTime for movement, physics, animations, etc.
    player.Update(deltaTime);
    physicsSystem.Step(deltaTime);

    // ... render ...
}
```

### Custom max delta time

```cpp
// Allow a maximum of 0.1s per frame (≈10 FPS minimum)
HuntEngine::Timer timer(0.1f);

// If your game is more sensitive to large time steps, you can lower it:
HuntEngine::Timer timer(0.033f); // cap at ~30 FPS
```

### Using delta time with movement

```cpp
float speed = 5.0f; // units per second
glm::vec3 velocity = glm::vec3(0.0f, 0.0f, -1.0f);

void Update(float deltaTime)
{
    // Movement is frame‑rate independent
    position += velocity * speed * deltaTime;
}
```

### Avoiding jitter with very low delta times

If your game runs at a very high frame rate (e.g., 500 FPS), `deltaTime` will be very small. The timer does **not** enforce a lower bound, so you can still get sub‑millisecond values. If your simulation requires a minimum time step, you can clamp it yourself:

```cpp
float rawDelta = timer.Tick();
float fixedDelta = std::max(rawDelta, 0.001f); // at least 1ms
```

## Important Notes

- The timer's constructor calls `glfwGetTime()`; ensure GLFW is initialized before constructing a `Timer`.
- The `Tick()` method should be called **once per frame** to keep the delta consistent.
- If you need a fixed‑time‑step update, you can accumulate the returned delta and call fixed‑step updates when the accumulator reaches your target step.
- The `Timer` class is lightweight and suitable for use in most game projects.
