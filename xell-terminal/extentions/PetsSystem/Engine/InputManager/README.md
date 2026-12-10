--> [WINDOW](../Window/README.md) 

--> [INPUT_MANAGER](../InputManager/README.md) 

--> [SHADER](../Shaders/README.md) 

--> [MESH](../Mesh/README.md)

--> [CAMERA](../Camera/README.md)

--> [RENDERER](../Renderer/README.md)

--> [SIGNAL](../Signal/README.md)

--> [TIMER](../Timer/README.md)

--> [TEXTURE](../Texture/README.md)



# InputManager GUIDE

## Header File

```cpp
#include "InputManager.hpp"
```

## Class Definition

```cpp
class InputManager
{
public:
    InputManager() = default;
    ~InputManager() = default;

    // Called at the beginning of every frame — MUST be called before any input queries
    void BeginFrame();

    // Called by the Window's GLFW callbacks — do not call directly
    void HandleKey(Key key, int action);
    void HandleMouse(MouseKey key, int action);
    void HandleMouseMove(double x, double y);
    void HandleScroll(double x, double y);

    // --- Keyboard Queries ---
    bool IsKeyPressed(Key key) const;    // True only on the frame the key was pressed
    bool IsKeyReleased(Key key) const;   // True only on the frame the key was released
    bool IsKeyHeld(Key key) const;       // True while the key is held down

    // --- Mouse Button Queries ---
    bool IsMousePressed(MouseKey key) const;
    bool IsMouseReleased(MouseKey key) const;
    bool IsMouseHeld(MouseKey key) const;

    // --- Gamepad Queries ---
    bool IsJoyPadButtonPressed(JoyPadButton button) const;
    bool IsJoyPadButtonReleased(JoyPadButton button) const;
    bool IsJoyPadButtonHeld(JoyPadButton button) const;
    float GetJoyPadAxis(JoyPadAxis axis) const;

    // --- Mouse State ---
    glm::dvec2 GetMousePosition() const;  // Current absolute cursor position
    glm::dvec2 GetMouseDelta() const;     // Delta since last frame (resets each frame)
    glm::dvec2 GetScrollDelta() const;    // Scroll wheel delta since last frame (resets each frame)
    void SetMousePosition(double x, double y); // Set position without affecting delta
};
```

## Keys.hpp — Helper Enums

The following enum classes are defined in `Keys.hpp` and are used throughout the InputManager:

### Key Enum

```cpp
enum class Key
{
    Unknown = GLFW_KEY_UNKNOWN,
    Space = GLFW_KEY_SPACE,
    // ... (all GLFW keys) ...
    Menu = GLFW_KEY_MENU
};
```

### MouseKey Enum

```cpp
enum class MouseKey
{
    Left = GLFW_MOUSE_BUTTON_LEFT,
    Right = GLFW_MOUSE_BUTTON_RIGHT,
    Middle = GLFW_MOUSE_BUTTON_MIDDLE,
    Button4 = GLFW_MOUSE_BUTTON_4,
    Button5 = GLFW_MOUSE_BUTTON_5,
    Button6 = GLFW_MOUSE_BUTTON_6,
    Button7 = GLFW_MOUSE_BUTTON_7,
    Button8 = GLFW_MOUSE_BUTTON_8,
};
```

### JoyPadButton Enum

```cpp
enum class JoyPadButton
{
    A = GLFW_GAMEPAD_BUTTON_A,
    B = GLFW_GAMEPAD_BUTTON_B,
    X = GLFW_GAMEPAD_BUTTON_X,
    Y = GLFW_GAMEPAD_BUTTON_Y,
    LeftBumper = GLFW_GAMEPAD_BUTTON_LEFT_BUMPER,
    RightBumper = GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER,
    Select = GLFW_GAMEPAD_BUTTON_BACK,
    Start = GLFW_GAMEPAD_BUTTON_START,
    Guide = GLFW_GAMEPAD_BUTTON_GUIDE,
    LeftThumb = GLFW_GAMEPAD_BUTTON_LEFT_THUMB,
    RightThumb = GLFW_GAMEPAD_BUTTON_RIGHT_THUMB,
    DPadUp = GLFW_GAMEPAD_BUTTON_DPAD_UP,
    DPadRight = GLFW_GAMEPAD_BUTTON_DPAD_RIGHT,
    DPadDown = GLFW_GAMEPAD_BUTTON_DPAD_DOWN,
    DPadLeft = GLFW_GAMEPAD_BUTTON_DPAD_LEFT,
};
```

### JoyPadAxis Enum

```cpp
enum class JoyPadAxis
{
    LeftX = GLFW_GAMEPAD_AXIS_LEFT_X,
    LeftY = GLFW_GAMEPAD_AXIS_LEFT_Y,
    RightX = GLFW_GAMEPAD_AXIS_RIGHT_X,
    RightY = GLFW_GAMEPAD_AXIS_RIGHT_Y,
    LeftTrigger = GLFW_GAMEPAD_AXIS_LEFT_TRIGGER,
    RightTrigger = GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER,
};
```

## Public APIs

| API                                                 | PARAMETERS                                            | DESCRIPTION                                                                                                                                                                     | Return Type  | Purpose                                     |
| :-------------------------------------------------- | :---------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | :----------: | :------------------------------------------ |
| `BeginFrame()`                                      | None                                                  | Must be called **once per frame** at the very start of your game loop. Clears the pressed/released event flags, resets the scroll/mouse delta, and polls gamepads.              |    `void`    | Update input state for current frame        |
| `HandleKey(Key key, int action)`                    | `Key key`<br>`int action` (GLFW_PRESS/RELEASE/REPEAT) | Internal: called by the Window's GLFW key callback. Updates `m_CurrentKeys` and sets the appropriate event flag.                                                                |    `void`    | Process keyboard events                     |
| `HandleMouse(MouseKey key, int action)`             | `MouseKey key`<br>`int action`                        | Internal: called by the Window's mouse button callback. Updates mouse state and event flags.                                                                                    |    `void`    | Process mouse button events                 |
| `HandleMouseMove(double x, double y)`               | `double x, double y`                                  | Internal: called by the Window's cursor position callback. Updates `m_MousePos` and accumulates `m_MouseDelta`.                                                                 |    `void`    | Update cursor position and delta            |
| `HandleScroll(double x, double y)`                  | `double x, double y`                                  | Internal: called by the Window's scroll callback. Accumulates scroll delta.                                                                                                     |    `void`    | Accumulate scroll input                     |
| `IsKeyPressed(Key key) const`                       | `Key key`                                             | Returns `true` **only on the exact frame** the key transitions from up → down.                                                                                                  |    `bool`    | Detect single key press events              |
| `IsKeyReleased(Key key) const`                      | `Key key`                                             | Returns `true` **only on the exact frame** the key transitions from down → up.                                                                                                  |    `bool`    | Detect single key release events            |
| `IsKeyHeld(Key key) const`                          | `Key key`                                             | Returns `true` while the key is held down (across multiple frames).                                                                                                             |    `bool`    | Check if a key is currently down            |
| `IsMousePressed(MouseKey key) const`                | `MouseKey key`                                        | Returns `true` **only on the exact frame** the mouse button transitions from up → down.                                                                                         |    `bool`    | Detect single mouse button press events     |
| `IsMouseReleased(MouseKey key) const`               | `MouseKey key`                                        | Returns `true` **only on the exact frame** the mouse button transitions from down → up.                                                                                         |    `bool`    | Detect single mouse button release events   |
| `IsMouseHeld(MouseKey key) const`                   | `MouseKey key`                                        | Returns `true` while the mouse button is held down (across multiple frames).                                                                                                    |    `bool`    | Check if a mouse button is currently down   |
| `IsJoyPadButtonPressed(JoyPadButton button) const`  | `JoyPadButton button`                                 | Returns `true` **only on the exact frame** the gamepad button transitions from up → down.                                                                                       |    `bool`    | Detect single gamepad button press events   |
| `IsJoyPadButtonReleased(JoyPadButton button) const` | `JoyPadButton button`                                 | Returns `true` **only on the exact frame** the gamepad button transitions from down → up.                                                                                       |    `bool`    | Detect single gamepad button release events |
| `IsJoyPadButtonHeld(JoyPadButton button) const`     | `JoyPadButton button`                                 | Returns `true` while the gamepad button is held down (across multiple frames).                                                                                                  |    `bool`    | Check if a gamepad button is currently down |
| `GetJoyPadAxis(JoyPadAxis axis) const`              | `JoyPadAxis axis`                                     | Returns the current value of the specified gamepad axis (range: -1.0 to 1.0).                                                                                                   |   `float`    | Read analog stick / trigger values          |
| `GetMousePosition() const`                          | None                                                  | Returns the current absolute mouse cursor position in screen coordinates.                                                                                                       | `glm::dvec2` | Get cursor position                         |
| `GetMouseDelta() const`                             | None                                                  | Returns the mouse delta since the last frame (resets each frame).                                                                                                               | `glm::dvec2` | Get mouse movement delta                    |
| `GetScrollDelta() const`                            | None                                                  | Returns the total scroll wheel delta **since the last frame** (resets to 0 at the start of each frame).                                                                         | `glm::dvec2` | Get scroll wheel input                      |
| `SetMousePosition(double x, double y)`              | `double x, double y`                                  | Updates `m_MousePos` to `(x, y)` without accumulating `m_MouseDelta`. Used when warping the cursor.                                                                             |    `void`    | Set cursor position implicitly              |

## WHY `BeginFrame()` MUST Be Called Before `pollEvents()`

The `InputManager` relies on **per‑frame event flags** (`*PressedThisFrame` and `*ReleasedThisFrame`) that are set during `HandleKey`/`HandleMouse` callbacks and **cleared** at the start of each frame in `BeginFrame()`. If you call `pollEvents()` **before** `BeginFrame()`, the following happens:

1. `pollEvents()` triggers GLFW callbacks, which call `HandleKey` / `HandleMouse` and set the corresponding `PressedThisFrame` flag to `true`.
2. Then you call `BeginFrame()`, which clears all those flags — erasing the very events you just processed.

The result: `IsKeyPressed()` / `IsKeyReleased()` will always return `false`, because the flags are cleared before you query them.

**Correct order:**

```cpp
inputManager.BeginFrame();   // clear old flags
window.pollEvents();         // process new events → set flags
// Now query flags — they reflect events from this frame
if (inputManager.IsKeyPressed(Key::Space)) { /* ... */ }
```

---

# InputActionMap GUIDE (Modifier-Chain Pipeline)

## Header Files

```cpp
#include "InputActionMap.hpp"
#include "InputTypes.hpp"
```

## The Pipeline Architecture

The `InputActionMap` is built on a **Modifier-Chain Pipeline**. It unifies digital keys, analog sticks, and mouse deltas into a single flexible evaluation system.

1. **Actions** are defined with an expected `ValueType` (`Bool`, `Float`, `Vec2`, `Vec3`) and a `pressThreshold`.
2. **Raw Sources** (like `Key::W`, `JoyPadAxis::RightTrigger`, or `MouseDeltaX`) emit a 1D scalar.
3. **Modifiers** (like `NegateModifier`, `SwizzleModifier`) process that scalar, potentially converting it to a 2D or 3D vector.
4. **Evaluation**: When queried, all bindings for an action are passed through their modifiers, accumulated, clamped/normalized, and returned as a single unified `InputValue`.

### Raw Source Types
```cpp
enum class RawSourceType {
    Key, MouseKey, JoyPadButton, JoyPadAxis,
    MouseDeltaX, MouseDeltaY, MouseScrollX, MouseScrollY
};
```
*Note: The `RawSource` struct implicitly converts `Key`, `MouseKey`, etc., so you can just pass `Key::W` directly to bindings.*

### Built-in Modifiers
- `NegateModifier(bool x = true, bool y = true, bool z = true)`: Inverts the sign of the value.
- `DeadzoneModifier(float deadzone = 0.15f)`: Zeros out the value if its magnitude is below the threshold.
- `SwizzleModifier(Axis x, Axis y = None, Axis z = None)`: Rearranges axes (e.g., mapping a 1D scalar to the Y-axis of a 2D vector).

## Class Definition

```cpp
class InputActionMap
{
public:
    explicit InputActionMap(InputManager& inputManager);

    // Call once per frame (after pollEvents) to cache boolean states for Pressed/Released queries
    void Update();

    // Define the type of action
    void DefineAction(const std::string& action, ValueType type, float threshold = 0.5f, bool clampOrNormalize = true);

    // Add a binding to an action and optionally chain modifiers
    ActionBinding& BindAction(const std::string& action, RawSource source);

    InputValue GetValue(const std::string& action) const;

    // Helper wrappers
    bool IsActionHeld(const std::string& action) const;
    bool IsActionPressed(const std::string& action) const;
    bool IsActionReleased(const std::string& action) const;

    float GetAxisValue(const std::string& action) const;
    glm::vec2 GetAxis2DValue(const std::string& action) const;
    glm::vec3 GetAxis3DValue(const std::string& action) const;
};
```

## Public APIs

| API | Parameters | Description | Return Type |
|:---|:---|:---|:---:|
| `Update()` | None | Caches the current evaluated state of all actions. **Crucial** for `IsActionPressed` and `IsActionReleased` to work correctly. | `void` |
| `DefineAction(...)` | `action` — name<br>`type` — expected `ValueType`<br>`threshold` — boolean threshold<br>`clampOrNormalize` — if true, clamps floats to `[-1,1]` and limits vectors to length 1.0. | Defines the format of the action output. Default for un-defined actions is `Bool`. | `void` |
| `BindAction(...)` | `action` — name<br>`source` — `Key`, `MouseKey`, etc. | Appends a raw source to an action. Returns a reference to `ActionBinding` to chain `.AddModifier<T>()`. | `ActionBinding&` |
| `GetValue(...)` | `action` — name | Evaluates the entire pipeline and returns the final `InputValue`. | `InputValue` |
| `IsActionHeld(...)` | `action` — name | Evaluates the pipeline and checks if the magnitude exceeds the defined `pressThreshold`. | `bool` |
| `IsActionPressed(...)` | `action` — name | Checks if the action transitioned from false -> true this frame. **Requires `Update()`** to be called every frame. | `bool` |
| `IsActionReleased(...)` | `action` — name | Checks if the action transitioned from true -> false this frame. **Requires `Update()`** to be called every frame. | `bool` |
| `GetAxisValue(...)` | `action` — name | Evaluates the pipeline and returns a 1D float. | `float` |
| `GetAxis2DValue(...)` | `action` — name | Evaluates the pipeline and returns a 2D vector. | `glm::vec2` |

## How to Use the Action Map

```cpp
#include "InputActionMap.hpp"
#include "InputManager.hpp"

// 1. Create InputManager and InputActionMap
InputManager inputManager;
InputActionMap actionMap(inputManager);

// 2. Define Actions
// By default, float/vec actions clamp/normalize their output. Set to 'false' for mouse deltas.
actionMap.DefineAction("Move", ValueType::Vec2, 0.5f, true);
actionMap.DefineAction("LookRight", ValueType::Float, 0.5f, false);
actionMap.DefineAction("LookUp", ValueType::Float, 0.5f, false);
actionMap.DefineAction("Fire", ValueType::Bool, 0.2f); // Low threshold for hair-triggers

// 3. Bind Movement (WASD to a 2D Vec)
// D = +X
actionMap.BindAction("Move", Key::D).AddModifier<SwizzleModifier>(SwizzleModifier::X);
// A = -X
actionMap.BindAction("Move", Key::A).AddModifier<SwizzleModifier>(SwizzleModifier::X)
                                    .AddModifier<NegateModifier>();
// W = +Y
actionMap.BindAction("Move", Key::W).AddModifier<SwizzleModifier>(SwizzleModifier::None, SwizzleModifier::Y);
// S = -Y
actionMap.BindAction("Move", Key::S).AddModifier<SwizzleModifier>(SwizzleModifier::None, SwizzleModifier::Y)
                                    .AddModifier<NegateModifier>();

// 4. Bind Gamepad to the same "Move" action
// LeftX maps directly to X
actionMap.BindAction("Move", JoyPadAxis::LeftX).AddModifier<SwizzleModifier>(SwizzleModifier::X);
// LeftY maps to Y, but gamepad Y is usually inverted, so we negate it!
actionMap.BindAction("Move", JoyPadAxis::LeftY).AddModifier<SwizzleModifier>(SwizzleModifier::None, SwizzleModifier::Y)
                                               .AddModifier<NegateModifier>();

// 5. Bind Look & Fire
actionMap.BindAction("LookRight", RawSourceType::MouseDeltaX);
actionMap.BindAction("LookUp", RawSourceType::MouseDeltaY);
actionMap.BindAction("Fire", MouseKey::Left);
actionMap.BindAction("Fire", JoyPadAxis::RightTrigger); // Threshold 0.2 handles this!

// 6. Game Loop
while (running)
{
    inputManager.BeginFrame();
    window.pollEvents();
    
    // CRITICAL: Update the action map so Pressed/Released tracking works!
    actionMap.Update();

    // Query 2D Movement
    glm::vec2 movement = actionMap.GetAxis2DValue("Move");
    
    // Query Action State
    if (actionMap.IsActionPressed("Fire")) {
        // Boom
    }
}
```
