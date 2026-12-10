--> [WINDOW](../Window/README.md) 

--> [INPUT_MANAGER](../InputManager/README.md) 

--> [SHADER](../Shaders/README.md) 

--> [MESH](../Mesh/README.md)

--> [CAMERA](../Camera/README.md)

--> [RENDERER](../Renderer/README.md)

--> [SIGNAL](../Signal/README.md)

--> [TIMER](../Timer/README.md)

--> [TEXTURE](../Texture/README.md)

# Camera GUIDE

## Header File
```cpp
#include "Camera.hpp"
```

## Class Definition

```cpp
namespace HuntEngine {

class Camera
{
public:
    Camera(const glm::vec3& position = glm::vec3(0.0f, 0.0f, 0.0f),
           const glm::quat& orientation = glm::quat(1, 0, 0, 0),
           float FoV = 45.0f,
           float aspectRatio = 1.0f,
           float Near = 0.1f,
           float Far = 100.0f);

    // Getters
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

    // Setters
    void setPosition(const glm::vec3& position);
    void setOrientation(const glm::quat& orientation);
    void setFoV(float FoV);
    void setAspectRatio(float aspectRatio);
    void setNear(float Near);
    void setFar(float Far);

    // World‑space transforms
    void translate(const glm::vec3& deltaPos);
    void rotate(const glm::quat& deltaRot);
    void rotate(float angleDegrees, const glm::vec3& axis);

    // Local‑space transforms
    void translateLocal(const glm::vec3& deltaPos);
    void rotateLocal(const glm::quat& deltaRot);
    void rotateLocal(float angleDegrees, const glm::vec3& axis);

    void lookAt(const glm::vec3& target);

private:
    glm::vec3 m_Position;
    glm::quat m_Orientation;
    float m_FoV, m_AspectRatio, m_Near, m_Far;
};

} // namespace HuntEngine
```

## CameraController – Base Class for Controllers

```cpp
namespace HuntEngine {

class CameraController
{
public:
    virtual ~CameraController() = default;
    virtual void Update(float deltaTime) = 0;
};

template <typename T, typename... Args>
std::shared_ptr<T> CreateCameraController(Args&&... args)
{
    static_assert(std::is_base_of_v<CameraController, T>,
                  "T must derive from CameraController");
    return std::make_shared<T>(std::forward<Args>(args)...);
}

} // namespace HuntEngine
```

## FPSCameraController – First‑Person Controller

**Header:** `#include "FPSCameraController.hpp"`

```cpp
namespace HuntEngine {

class FPSCameraController : public CameraController,
                            public std::enable_shared_from_this<FPSCameraController>
{
public:
    FPSCameraController(std::shared_ptr<Camera> camera,
                        std::shared_ptr<InputActionMap> actionMap,
                        std::shared_ptr<Window> window);

    void Update(float deltaTime) override;

    void OnWindowResized(int width, int height);
    void ConnectSignals();

private:
    std::shared_ptr<Camera> m_Camera;
    std::shared_ptr<InputActionMap> m_ActionMap;
    std::shared_ptr<Window> m_Window;
    glm::quat m_InitialOrientation;

    glm::quat m_InitialOrientation;
    float m_MoveSpeed = 5.0f;
    float m_MouseSensitivity = 0.2f;

    float m_Yaw = 0.0f;
    float m_Pitch = 0.0f;
};

} // namespace HuntEngine
```

## Private Members

### Camera
- `glm::vec3 m_Position` – the camera's position in world space.
- `glm::quat m_Orientation` – the camera's orientation as a unit quaternion. Rotates from local space to world space.
- `float m_FoV` – vertical field of view in degrees.
- `float m_AspectRatio` – viewport width / height.
- `float m_Near` – near clipping plane distance.
- `float m_Far` – far clipping plane distance.

### CameraController
- No data members; pure abstract interface.

### FPSCameraController
- `std::shared_ptr<Camera> m_Camera` – the camera being controlled.
- `std::shared_ptr<InputActionMap> m_ActionMap` – the action map used for input queries.
- `std::shared_ptr<Window> m_Window` – the window used to connect signals.
- `glm::quat m_InitialOrientation` – the camera's orientation at construction time, used as a base for yaw/pitch accumulation.
- `float m_MoveSpeed` – movement speed in units per second.
- `float m_MouseSensitivity` – sensitivity factor for mouse look (degrees per pixel).
- `float m_Yaw` – accumulated yaw angle in degrees (world‑up rotation).
- `float m_Pitch` – accumulated pitch angle in degrees (local‑right rotation), clamped to ±89°.

## Public APIs

### Camera

| API | Parameters | Description | Return Type | Purpose |
|:---|:---|:---|:---:|:---|
| `Camera(...)` | `position` – initial world position.<br>`orientation` – initial unit quaternion (default identity).<br>`FoV` – vertical field of view in degrees (default 45°).<br>`aspectRatio` – width/height (default 1.0).<br>`Near` – near plane (default 0.1).<br>`Far` – far plane (default 100.0). | Constructs a camera with the given parameters. All parameters have defaults. | `Camera` | Create a camera instance. |
| `getPosition()` | None | Returns the current world position. | `glm::vec3` | Get position. |
| `getOrientation()` | None | Returns the orientation quaternion. | `glm::quat` | Get orientation. |
| `getForward()` | None | Returns the forward direction (unit vector). Local -Z rotated to world. | `glm::vec3` | Get forward vector. |
| `getRight()` | None | Returns the right direction (unit vector). Local +X rotated to world. | `glm::vec3` | Get right vector. |
| `getUp()` | None | Returns the up direction (unit vector). Local +Y rotated to world. | `glm::vec3` | Get up vector. |
| `getViewMatrix()` | None | Computes view matrix using `glm::lookAt` with position and forward/up derived from orientation. | `glm::mat4` | Generate view matrix. |
| `getProjectionMatrix()` | None | Computes perspective matrix using current FoV, aspect, near, far. | `glm::mat4` | Generate projection matrix. |
| `getViewProjectionMatrix()` | None | Returns `projection * view`. | `glm::mat4` | Combined matrix for shaders. |
| `getFoV()` | None | Returns vertical FoV in degrees. | `float` | Get FoV. |
| `getAspectRatio()` | None | Returns aspect ratio. | `float` | Get aspect ratio. |
| `getNear()` | None | Returns near plane distance. | `float` | Get near plane. |
| `getFar()` | None | Returns far plane distance. | `float` | Get far plane. |
| `setPosition()` | `position` – new world position. | Sets the camera's position. | `void` | Set position. |
| `setOrientation()` | `orientation` – new quaternion (will be normalized by caller; not automatically normalized). | Sets the orientation. | `void` | Set orientation. |
| `setFoV()` | `FoV` – vertical FoV in degrees. | Sets the field of view. | `void` | Set FoV. |
| `setAspectRatio()` | `aspectRatio` – new aspect ratio. | Updates aspect ratio (call on window resize). | `void` | Set aspect ratio. |
| `setNear()` | `Near` – new near plane distance. | Sets near plane. | `void` | Set near plane. |
| `setFar()` | `Far` – new far plane distance. | Sets far plane. | `void` | Set far plane. |
| `translate()` | `deltaPos` – world‑space displacement. | Moves the camera by a world‑space vector. | `void` | Move in world space. |
| `rotate()` (quat) | `deltaRot` – world‑space rotation quaternion. | Applies rotation in world space: `orientation = deltaRot * orientation`. | `void` | Rotate around world axes. |
| `rotate()` (angle‑axis) | `angleDegrees` – rotation in degrees.<br>`axis` – world‑space axis (will be normalized). | Convenience overload using angle‑axis. | `void` | Rotate around world axis. |
| `translateLocal()` | `deltaPos` – local‑space displacement. | Moves camera relative to its own axes: `position += orientation * deltaPos`. | `void` | Move in local space. |
| `rotateLocal()` (quat) | `deltaRot` – local‑space rotation quaternion. | Applies rotation in local space: `orientation = orientation * deltaRot`. | `void` | Rotate around local axes. |
| `rotateLocal()` (angle‑axis) | `angleDegrees` – rotation in degrees.<br>`axis` – local‑space axis. | Convenience overload using angle‑axis. | `void` | Rotate around local axis. |
| `lookAt()` | `target` – world‑space point to look at. | Orients the camera to face the target using `glm::lookAt` and extracts the orientation via `glm::quat_cast`. | `void` | Point camera at a target. |

### CameraController

| API | Parameters | Description | Return Type | Purpose |
|:---|:---|:---|:---:|:---|
| `~CameraController()` | None | Virtual destructor. | `void` | Clean up derived controller. |
| `Update(float deltaTime)` | `deltaTime` – time step in seconds. | Pure virtual; called each frame to update the camera. | `void` | Update camera state. |
| `CreateCameraController<T>(Args&&...)` | `T` – concrete controller type (must derive from `CameraController`).<br>`args` – forwarded constructor arguments. | Factory function that creates a `std::shared_ptr<T>` and ensures `T` is a valid controller type. | `std::shared_ptr<T>` | Create a controller instance. |

### FPSCameraController

| API | Parameters | Description | Return Type | Purpose |
|:---|:---|:---|:---:|:---|
| `FPSCameraController(...)` | `camera` – shared pointer to the Camera.<br>`actionMap` – shared pointer to an InputActionMap.<br>`window` – shared pointer to the Window. | Constructor stores references and captures the initial camera orientation. | `FPSCameraController` | Create an FPS controller. |
| `Update(float deltaTime)` | `deltaTime` – time step in seconds. | Reads `MoveForward`, `MoveRight`, `LookRight`, and `LookUp` values from the action map to update camera position and orientation. | `void` | Update camera each frame. |
| `OnWindowResized(int width, int height)` | `width`, `height` – new window dimensions. | Updates the camera's aspect ratio. | `void` | Handle window resize. |
| `ConnectSignals()` | None | Connects this controller to the Window's `WindowResized` signal, so that `OnWindowResized` is called automatically. Must be called after construction. | `void` | Connect to window signals. |

## Notes

1. **Orientation representation**: The `Camera` stores its orientation as a quaternion. All rotation methods normalize the quaternion to prevent drift. When setting orientation directly via `setOrientation()`, the caller should provide a unit quaternion (the method does not normalize automatically).

2. **View matrix construction**: `getViewMatrix()` uses `glm::lookAt` with:
   - Eye = `m_Position`
   - Target = `m_Position + getForward()`
   - Up = `getUp()`
   This ensures a consistent view matrix.

3. **Local vs World transforms**:
   - `translate()` and `rotate()` operate in world space.
   - `translateLocal()` and `rotateLocal()` operate in local (camera) space.
   - For first‑person controls, use `rotateLocal()` for pitch (around local X) and `rotate()` for yaw (around world Y), which avoids gimbal lock.

4. **FPSCameraController details**:
   - Movement uses `InputActionMap` actions `"MoveForward"` and `"MoveRight"`. The forward axis is mapped to local -Z (since -Z is forward).
   - Look uses actions `"LookRight"` and `"LookUp"`. Note: define these actions with `clampOrNormalize = false` in the action map for unbounded mouse delta movement.
   - The controller accumulates `m_Yaw` (world Y‑axis rotation) and `m_Pitch` (local X‑axis rotation) and combines them with the initial orientation:  
     `orientation = normalize(yawQuat * m_InitialOrientation * pitchQuat)`.  
     This preserves the initial orientation as a base, allowing the controller to work even if the camera starts with a non‑identity orientation.
   - `m_Pitch` is clamped to ±89° to prevent flipping.
   - The controller does **not** automatically connect to signals; you must call `ConnectSignals()` after construction if you want automatic resize handling.

5. **Creating controllers**: Use `CreateCameraController<FPSCameraController>(camera, actionMap, window)` to get a `shared_ptr` to the controller. This ensures the controller lives as long as needed and can be used with `shared_from_this` for signal connections.

6. **Signal connections**: `FPSCameraController` inherits from `std::enable_shared_from_this`, so `ConnectSignals()` uses `shared_from_this()` to connect to the Window's signals. This requires that the controller is managed by a `shared_ptr` (which the factory provides).

## How to Use

### 1. Basic camera setup

```cpp
#include "Camera.hpp"
#include "FPSCameraController.hpp"

// Create a camera
auto camera = std::make_shared<Camera>(
    glm::vec3(0.0f, 1.6f, 5.0f),        // position
    glm::identity<glm::quat>(),          // orientation
    60.0f,                               // FoV
    800.0f / 600.0f,                     // aspect ratio
    0.1f, 100.0f                         // near/far
);

// Create an input action map (see InputManager guide for full setup)
auto actionMap = std::make_shared<InputActionMap>(inputManager);
actionMap->DefineAction("MoveForward", ValueType::Float);
actionMap->DefineAction("MoveRight", ValueType::Float);
actionMap->DefineAction("LookRight", ValueType::Float, 0.5f, false);
actionMap->DefineAction("LookUp", ValueType::Float, 0.5f, false);
actionMap->BindAction("MoveForward", Key::W);
actionMap->BindAction("MoveRight", Key::D);
actionMap->BindAction("LookRight", RawSourceType::MouseDeltaX);
actionMap->BindAction("LookUp", RawSourceType::MouseDeltaY);

// Create a window
auto window = std::make_shared<Window>(800, 600, "My Game", inputManager);

// Create the FPS controller
auto controller = CreateCameraController<FPSCameraController>(
    camera,
    actionMap,
    window
);

// Connect signals (automatically handles resize)
controller->ConnectSignals();
```

### 2. Main game loop

```cpp
while (!window->shouldClose())
{
    // --- Input processing ---
    inputManager.BeginFrame();
    window->pollEvents();
    actionMap->Update();

    // --- Update controller ---
    float deltaTime = getDeltaTime(); // your own timing
    controller->Update(deltaTime);

    // --- Rendering ---
    shader.use();
    shader.setMat4("uViewProj", camera->getViewProjectionMatrix());

    // Draw objects...

    window->swapBuffers();
}
```

### 3. Adjusting movement speed and sensitivity

The controller exposes public member variables (by default they are private, but you can add getters/setters or make them public). In the current implementation, they are private. If you need to change them, you can either modify the source or derive a custom controller. For a quick test, you can add setters, but the documentation reflects the code as‑is:

```cpp
// Not directly available in current version — you'd need to expose them.
// We recommend adding public methods in your own derived class if needed.
```

### 4. Responding to window resize manually

If you don't use `ConnectSignals()`, you can manually update the aspect ratio on resize:

```cpp
void framebufferSizeCallback(GLFWwindow* window, int width, int height)
{
    // ... get camera pointer ...
    camera->setAspectRatio((float)width / (float)height);
    glViewport(0, 0, width, height);
}
```

But with `ConnectSignals()`, the controller's `OnWindowResized` is called automatically.

### 5. Custom controller

Derive from `CameraController` and implement `Update`:

```cpp
class MyCustomController : public CameraController
{
public:
    MyCustomController(std::shared_ptr<Camera> cam, InputManager& input)
        : m_Camera(cam), m_Input(input) {}

    void Update(float deltaTime) override
    {
        // Your custom logic (e.g., orbit, cinematic, etc.)
    }

private:
    std::shared_ptr<Camera> m_Camera;
    InputManager& m_Input;
};

// Create using factory:
auto myCtrl = CreateCameraController<MyCustomController>(camera, inputManager);
```

## Important Notes

- The `Camera` class is independent of input; it only stores state and generates matrices.
- Controllers are responsible for modifying the camera's state based on input.
- The `FPSCameraController` uses `std::shared_ptr` for all dependencies; ensure they outlive the controller.
- Signal connections require the controller to be managed by `shared_ptr` (enabled by the factory).
- Always call `BeginFrame()` and `pollEvents()` **before** `Update()` to have fresh input.
