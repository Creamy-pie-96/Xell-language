--> [WINDOW](../Window/README.md) 

--> [INPUT_MANAGER](../InputManager/README.md) 

--> [SHADER](../Shaders/README.md) 

--> [MESH](../Mesh/README.md)

--> [CAMERA](../Camera/README.md)

--> [RENDERER](../Renderer/README.md)

--> [SIGNAL](../Signal/README.md)

--> [TIMER](../Timer/README.md)

--> [TEXTURE](../Texture/README.md)



# Mesh GUIDE

## Header File
```cpp
#include "Mesh.hpp"
```

## Class Definition
```cpp
namespace HuntEngine {

class Mesh
{
public:
    Mesh(const std::shared_ptr<VertexArray>& vertexArray);
    ~Mesh() = default;

    // Rule of 5: Prevent copying, allow moving
    Mesh(const Mesh&) = delete;
    Mesh& operator=(const Mesh&) = delete;
    Mesh(Mesh&& other) noexcept = default;
    Mesh& operator=(Mesh&& other) noexcept = default;

    const std::shared_ptr<VertexArray>& GetVertexArray() const { return m_VertexArray; }

private:
    std::shared_ptr<VertexArray> m_VertexArray;
};

} // namespace HuntEngine
```

## Private Members

| Member | Type | Description |
|:-------|:-----|:------------|
| `m_VertexArray` | `std::shared_ptr<VertexArray>` | Shared pointer to a `VertexArray` object that holds the actual OpenGL vertex data (VAO, VBO, EBO, attribute layout). The mesh owns a reference to it, but the `VertexArray` may be shared among multiple meshes. |

## Public APIs

| API | Parameters | Description | Return Type |
|:----|:-----------|:------------|:-----------:|
| `Mesh(const std::shared_ptr<VertexArray>& vertexArray)` | `vertexArray` – a shared pointer to a `VertexArray` containing the geometry data. | Constructs a `Mesh` that holds a reference to the provided `VertexArray`. The mesh does not create or manage its own OpenGL resources; it delegates that to the `VertexArray`. | — |
| `~Mesh() = default` | none | Default destructor; the `shared_ptr` automatically releases the `VertexArray` when the last reference is destroyed. | `void` |
| `Mesh(const Mesh&) = delete` | — | Copy constructor is deleted; meshes are not copyable. | — |
| `Mesh& operator=(const Mesh&) = delete` | — | Copy assignment is deleted. | — |
| `Mesh(Mesh&& other) noexcept = default` | `other` – rvalue reference. | Default move constructor; transfers ownership of the `shared_ptr`. | — |
| `Mesh& operator=(Mesh&& other) noexcept = default` | `other` – rvalue reference. | Default move assignment. | `Mesh&` |
| `const std::shared_ptr<VertexArray>& GetVertexArray() const` | none | Returns a const reference to the stored `VertexArray` shared pointer. Useful for passing the geometry to a renderer. | `const std::shared_ptr<VertexArray>&` |

## Important Notes

1. **Separation of concerns**  
   The `Mesh` class is a lightweight container that holds a `VertexArray`. It does **not** manage OpenGL objects directly, nor does it provide `Draw`, `Bind`, or `Unbind` methods. Rendering is performed by a separate `Renderer` or rendering system that takes a `VertexArray` (or `Mesh`) and handles the draw calls.

2. **Ownership and sharing**  
   Because `Mesh` uses a `std::shared_ptr<VertexArray>`, multiple meshes can share the same vertex data (e.g., instancing or different materials on the same geometry). The `VertexArray` is automatically destroyed when the last `Mesh` referencing it is destroyed.

3. **No vertex data in Mesh**  
   The `Mesh` does not store vertex count, primitive type, or any other rendering parameters. Those are properties of the `VertexArray` and the `Renderer`'s draw command. The `VertexArray` class (not shown here) is expected to encapsulate all geometry data (vertices, indices, attribute layout, and possibly draw mode).

4. **Move semantics**  
   Copy is disabled to prevent accidental duplication of references (though a shallow copy via `shared_ptr` would be safe, we still delete copy for semantic clarity – prefer explicit sharing via the constructor). Move is defaulted and works as expected.

5. **Context lifetime**  
   The `VertexArray` and its OpenGL resources must be created in a valid OpenGL context and destroyed before the context is destroyed. The `Mesh` does not manage context lifetime; that is the responsibility of the application.

## How to Use

### Creating a Mesh with a VertexArray

Assume you have a `VertexArray` class that can be constructed from vertex data:

```cpp
#include "Mesh.hpp"
#include "Renderer/VertexArray.hpp" // hypothetical header

// Create vertex data (e.g., a triangle)
float vertices[] = {
    -0.5f, -0.5f, 0.0f,
     0.5f, -0.5f, 0.0f,
     0.0f,  0.5f, 0.0f
};

// Create a VertexArray (this would set up the VAO, VBO, attributes)
auto vertexArray = std::make_shared<VertexArray>(vertices, 3); // assuming such constructor

// Create a Mesh that owns a reference to this VertexArray
HuntEngine::Mesh mesh(vertexArray);
```

### Sharing Geometry Between Meshes

```cpp
auto sharedVertexArray = std::make_shared<VertexArray>(/* ... */);

HuntEngine::Mesh mesh1(sharedVertexArray);
HuntEngine::Mesh mesh2(sharedVertexArray); // shares the same geometry
```

### Rendering

Since `Mesh` does not have a `Draw()` method, rendering is delegated to a renderer. For example:

```cpp
// In your render loop:
void RenderMesh(const HuntEngine::Mesh& mesh, const Shader& shader) {
    // Bind the vertex array (assuming VertexArray has a Bind() method)
    mesh.GetVertexArray()->Bind();
    // Set uniforms, then draw
    glDrawArrays(GL_TRIANGLES, 0, mesh.GetVertexArray()->GetVertexCount());
    // Optionally unbind
}
```

The exact rendering details depend on the `VertexArray` interface and the renderer design. The `Mesh` class itself does not participate in the draw call.

## When to Use

The `Mesh` class serves as a high‑level representation of a geometric object in your scene. Use it when you want to:

- Group a `VertexArray` with additional data (e.g., material, transform) in the future.
- Have multiple objects that share the same geometry via a single `VertexArray`.
- Organize your scene graph with meshes as leaf nodes.

Currently, it is a simple wrapper, but it provides a foundation for adding more properties (like material ID, bounding volume, etc.) without modifying the `VertexArray` class.

---

*This documentation is accurate as of the current implementation. For details on `VertexArray`, refer to its own documentation.*