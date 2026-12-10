--> [WINDOW](../Window/README.md) 

--> [INPUT_MANAGER](../InputManager/README.md) 

--> [SHADER](../Shaders/README.md) 

--> [MESH](../Mesh/README.md)

--> [CAMERA](../Camera/README.md)

--> [RENDERER](../Renderer/README.md)

--> [SIGNAL](../Signal/README.md)

--> [TIMER](../Timer/README.md)

--> [TEXTURE](../Texture/README.md)



# Signal GUIDE

## Header File

```cpp
#include "Signal.hpp"
```

## Class Definitions

### 1. `Signal` – Dynamic, self‑cleaning signal

```cpp
namespace HuntEngine {

template <typename... Args>
class Signal
{
public:
    using Callback = std::function<bool(Args...)>;

    void Connect(Callback callback);
    template <typename T, typename... MemberArgs>
    void Connect(std::shared_ptr<T> obj, void (T::*member)(Args...));

    void Emit(Args... args) const;

private:
    mutable std::vector<Callback> m_Callbacks;
};

} // namespace HuntEngine
```

### 2. `FastSignal` – Fixed‑capacity, low‑overhead signal

```cpp
namespace HuntEngine {

template <size_t MaxListeners, typename... Args>
class FastSignal
{
public:
    using Callback = void(*)(Args...);

    bool Connect(Callback callback);
    void Emit(Args... args) const;

private:
    std::array<Callback, MaxListeners> m_Callbacks{};
    size_t m_Count = 0;
};

} // namespace HuntEngine
```

---

## Private Members

### `Signal`

- `mutable std::vector<Callback> m_Callbacks` – stores the list of registered callbacks. The `mutable` keyword allows `Emit()` (which is `const`) to modify the vector by erasing dead listeners.

### `FastSignal`

- `std::array<Callback, MaxListeners> m_Callbacks` – fixed‑size array of function pointers.
- `size_t m_Count` – number of currently registered callbacks.

---

## Public APIs

### `Signal`

| API                                                           | Parameters                                                                                                             | Description                                                                                                                                                                                                                                                 | Return Type | Purpose                                           |
| :------------------------------------------------------------ | :--------------------------------------------------------------------------------------------------------------------- | :---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :---------: | :------------------------------------------------ |
| `Connect(Callback callback)`                                  | `callback` – a `std::function<bool(Args...)>` that returns `true` to keep the listener alive, or `false` to remove it. | Registers a callback. The callback will be invoked when the signal is emitted. The return value controls whether the callback is kept for future emissions.                                                                                                 |   `void`    | Connect a callable.                               |
| `Connect(std::shared_ptr<T> obj, void (T::*member)(Args...))` | `obj` – shared pointer to an object.<br>`member` – pointer to a member function that takes `Args...`.                  | Registers a member function as a callback. The signal internally stores a `std::weak_ptr` to the object, so if the object is destroyed, the callback is automatically removed. No explicit return value – the callback is kept as long as the object lives. |   `void`    | Connect a member function with automatic cleanup. |
| `Emit(Args... args)`                                          | `args` – the arguments to pass to each callback.                                                                       | Invokes all registered callbacks in order. After each callback, if it returns `false` (or the weak_ptr is expired), the callback is removed from the list. This allows automatic cleanup of disconnected listeners.                                         |   `void`    | Emit the signal.                                  |

### `FastSignal`

| API                          | Parameters                                            | Description                                                                                                          | Return Type | Purpose                                  |
| :--------------------------- | :---------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------- | :---------: | :--------------------------------------- |
| `Connect(Callback callback)` | `callback` – a function pointer (`void(*)(Args...)`). | Registers a function pointer. Returns `true` if there was space (i.e., `m_Count < MaxListeners`), `false` otherwise. |   `bool`    | Connect a function pointer (no cleanup). |
| `Emit(Args... args)`         | `args` – arguments to pass.                           | Invokes all registered callbacks in order. There is no cleanup; the list is fixed.                                   |   `void`    | Emit the signal.                         |

---

## Notes

1. **`Signal` – automatic cleanup**: The `Signal` class uses a clever self‑cleanup mechanism:
   - Each callback returns a `bool` – `true` means "keep me", `false` means "remove me".
   - For the `std::shared_ptr` + member function overload, the internal lambda returns `false` when the weak pointer cannot be locked (i.e., the object has been destroyed). This automatically removes stale listeners.
   - The `Emit()` method erases any callbacks that return `false` **after** invoking them, so the vector stays clean without requiring manual disconnection.

2. **`Signal` – thread safety**: Neither class is thread‑safe. All `Connect` and `Emit` calls should be made from the same thread (typically the main thread). If you need multi‑threaded signals, you would need to add synchronization.

3. **`Signal` – const‑correctness**: `Emit()` is `const` because it only reads the stored callbacks (and may erase expired ones, but that is considered internal state management). The callbacks themselves are invoked with the provided arguments.

4. **`FastSignal` – fixed capacity**: `MaxListeners` is a compile‑time constant. This makes `FastSignal` very lightweight: no dynamic allocation, no `std::function` overhead, just a plain array of function pointers. Use it when you know the maximum number of listeners and need maximum performance.

5. **`FastSignal` – no cleanup**: There is no way to remove a listener once connected; the list is fixed. The intended use is for short‑lived or static systems where all listeners are known at compile time.

6. **Usage in the engine**: The `Window` class uses `Signal` for `CursorWarped` and `WindowResized`. `FPSCameraController` connects to these signals using the `shared_ptr` + member function overload, enabling automatic disconnection when the controller is destroyed.

---

## How to Use

### 1. Using `Signal` with a lambda

```cpp
#include "Signal.hpp"

// Create a signal that passes a float
HuntEngine::Signal<float> onValueChanged;

// Connect a lambda that keeps itself alive
onValueChanged.Connect([](float value) -> bool {
    std::cout << "Value changed to: " << value << std::endl;
    return true; // keep listening
});

// Emit the signal
onValueChanged.Emit(42.0f);
```

### 2. Connecting a member function with automatic cleanup

```cpp
class MyListener : public std::enable_shared_from_this<MyListener>
{
public:
    void OnEvent(int eventID)
    {
        std::cout << "Event " << eventID << " received!" << std::endl;
    }
};

// Create signal
HuntEngine::Signal<int> eventSignal;

// Create listener as shared_ptr
auto listener = std::make_shared<MyListener>();

// Connect member function – the signal stores a weak_ptr
eventSignal.Connect(listener, &MyListener::OnEvent);

// Emit – works as long as listener is alive
eventSignal.Emit(1);

// When listener is destroyed, the callback is automatically removed
listener.reset();
eventSignal.Emit(2); // nothing happens; the expired callback is removed during emission
```

### 3. Removing a callback manually

If you need to manually remove a callback, you can have the callback return `false` at any time:

```cpp
bool keepAlive = true;
onValueChanged.Connect([&keepAlive](float value) -> bool {
    std::cout << "Value: " << value << std::endl;
    // Some condition to stop listening
    if (value > 100.0f) {
        keepAlive = false;
        return false; // remove this callback
    }
    return true;
});

// Emitting with value > 100 will remove the callback after invoking it
onValueChanged.Emit(150.0f);
// Now the callback is gone
```

### 4. Using `FastSignal` for high‑performance events

```cpp
// A signal that can have at most 8 listeners, passing two floats
HuntEngine::FastSignal<8, float, float> onMove;

// Define a function to be called
void LogMovement(float x, float y)
{
    std::cout << "Moved to (" << x << ", " << y << ")" << std::endl;
}

// Connect
if (!onMove.Connect(LogMovement)) {
    std::cerr << "Signal listener limit reached!" << std::endl;
}

// Emit
onMove.Emit(10.0f, 20.0f);
```

### 5. Using `Signal` in a Window (as in the engine)

```cpp
// In Window.hpp:
class Window
{
public:
    Signal<glm::dvec2> CursorWarped;
    Signal<int, int> WindowResized;
    // ...
};

// In FPSCameraController::ConnectSignals():
void FPSCameraController::ConnectSignals()
{
    m_Window->CursorWarped.Connect(
        shared_from_this(),
        &FPSCameraController::ResetLastMousePosition
    );
    m_Window->WindowResized.Connect(
        shared_from_this(),
        &FPSCameraController::OnWindowResized
    );
}
```

---

## When to Use Which Signal

| Scenario                                                                        | Recommended Signal                                      |
| :------------------------------------------------------------------------------ | :------------------------------------------------------ |
| You need dynamic number of listeners (unknown at compile time).                 | `Signal`                                                |
| Listeners may come and go (e.g., scene objects, controllers).                   | `Signal` (automatic cleanup with `shared_ptr` + member) |
| You need to manually disconnect (or use the `false` return trick).              | `Signal`                                                |
| You have a fixed, known maximum number of listeners (e.g., exactly one or two). | `FastSignal`                                            |
| You need maximum performance and minimal overhead (no `std::function`).         | `FastSignal`                                            |
| You are connecting a simple free function or static method.                     | Both work; `FastSignal` is faster.                      |

---

## Important Notes

- The `Signal` class uses `std::function`, which has some overhead. For critical paths, consider using `FastSignal` if the listener count is small and fixed.
- The `Signal::Connect` overload for member functions requires the object to be managed by `std::shared_ptr`. If you try to connect a raw pointer, it won't work (the overload is not provided). This ensures automatic cleanup.
- `Signal` callbacks that return `false` are removed **during** the `Emit` call. This means if a callback removes itself, it will not be invoked again in the same emission (obviously, since it's invoked and then removed).
- `FastSignal` does not allow removing listeners; if you need dynamic cleanup, use `Signal`.
- Both signal types are intended for intra‑thread communication; they are not safe for cross‑thread signaling without external synchronization.
