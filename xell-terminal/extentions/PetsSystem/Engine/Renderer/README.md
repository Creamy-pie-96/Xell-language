--> [WINDOW](../Window/README.md) 

--> [INPUT_MANAGER](../InputManager/README.md) 

--> [SHADER](../Shaders/README.md) 

--> [MESH](../Mesh/README.md)

--> [CAMERA](../Camera/README.md)

--> [RENDERER](../Renderer/README.md)

--> [SIGNAL](../Signal/README.md)

--> [TIMER](../Timer/README.md)

--> [TEXTURE](../Texture/README.md)



# Rendering Subsystem GUIDE

This guide covers the low‑level rendering components: **Buffers** (vertex/index), **VertexArray**, **RenderCommand**, and the **Renderer**.

## Header Files

```cpp
#include "Buffer.hpp"
#include "VertexArray.hpp"
#include "RenderCommand.hpp"
#include "Renderer.hpp"
```

---

## 1. Buffer Classes

### 1.1 ShaderDataType and BufferElement

```cpp
namespace HuntEngine {

enum class ShaderDataType
{
    None = 0, Float, Float2, Float3, Float4, Mat3, Mat4,
    Int, Int2, Int3, Int4, Bool
};

static uint32_t ShaderDataTypeSize(ShaderDataType type);

struct BufferElement
{
    std::string Name;
    ShaderDataType Type;
    uint32_t Size;
    size_t Offset;
    bool Normalized;

    BufferElement(ShaderDataType type, const std::string& name, bool normalized = false);
    uint32_t GetComponentCount() const;
};

} // namespace HuntEngine
```

### 1.2 BufferLayout

```cpp
namespace HuntEngine {

class BufferLayout
{
public:
    BufferLayout();
    BufferLayout(std::initializer_list<BufferElement> elements);

    uint32_t GetStride() const;
    const std::vector<BufferElement>& GetElements() const;

    // Iterators
    std::vector<BufferElement>::iterator begin();
    std::vector<BufferElement>::iterator end();
    std::vector<BufferElement>::const_iterator begin() const;
    std::vector<BufferElement>::const_iterator end() const;

private:
    void CalculateOffsetsAndStride();

    std::vector<BufferElement> m_Elements;
    uint32_t m_Stride = 0;
};

} // namespace HuntEngine
```

### 1.3 VertexBuffer

```cpp
namespace HuntEngine {

class VertexBuffer
{
public:
    VertexBuffer(const void* vertices, uint32_t size);
    ~VertexBuffer();

    // Copy disabled, move enabled
    VertexBuffer(const VertexBuffer&) = delete;
    VertexBuffer& operator=(const VertexBuffer&) = delete;
    VertexBuffer(VertexBuffer&& other) noexcept;
    VertexBuffer& operator=(VertexBuffer&& other) noexcept;

    void Bind() const;
    void Unbind() const;

    uint32_t GetRendererID() const;
    const BufferLayout& GetLayout() const;
    void SetLayout(const BufferLayout& layout);

    static std::shared_ptr<VertexBuffer> Create(const void* vertices, uint32_t size);

private:
    uint32_t m_RendererID;
    BufferLayout m_Layout;
};

} // namespace HuntEngine
```

### 1.4 IndexBuffer

```cpp
namespace HuntEngine {

class IndexBuffer
{
public:
    IndexBuffer(const uint32_t* indices, uint32_t count);
    ~IndexBuffer();

    // Copy disabled, move enabled
    IndexBuffer(const IndexBuffer&) = delete;
    IndexBuffer& operator=(const IndexBuffer&) = delete;
    IndexBuffer(IndexBuffer&& other) noexcept;
    IndexBuffer& operator=(IndexBuffer&& other) noexcept;

    void Bind() const;
    void Unbind() const;

    uint32_t GetRendererID() const;
    uint32_t GetCount() const;

    static std::shared_ptr<IndexBuffer> Create(const uint32_t* indices, uint32_t count);

private:
    uint32_t m_RendererID;
    uint32_t m_Count;
};

} // namespace HuntEngine
```

---

## 2. VertexArray

```cpp
namespace HuntEngine {

class VertexArray
{
public:
    VertexArray();
    ~VertexArray();

    // Copy disabled, move enabled
    VertexArray(const VertexArray&) = delete;
    VertexArray& operator=(const VertexArray&) = delete;
    VertexArray(VertexArray&& other) noexcept;
    VertexArray& operator=(VertexArray&& other) noexcept;

    void Bind() const;
    void Unbind() const;

    void AddVertexBuffer(const std::shared_ptr<VertexBuffer>& vertexBuffer);
    void SetIndexBuffer(const std::shared_ptr<IndexBuffer>& indexBuffer);

    const std::vector<std::shared_ptr<VertexBuffer>>& GetVertexBuffers() const;
    const std::shared_ptr<IndexBuffer>& GetIndexBuffer() const;

    static std::shared_ptr<VertexArray> Create();

private:
    uint32_t m_RendererID;
    uint32_t m_VertexBufferIndex = 0;
    std::vector<std::shared_ptr<VertexBuffer>> m_VertexBuffers;
    std::shared_ptr<IndexBuffer> m_IndexBuffer;
};

} // namespace HuntEngine
```

---

## 3. RenderCommand

```cpp
namespace HuntEngine {

class RenderCommand
{
public:
    static void Init();
    static void SetViewport(uint32_t x, uint32_t y, uint32_t width, uint32_t height);
    static void SetClearColor(const glm::vec4& color);
    static void Clear();

    static void Draw(const std::shared_ptr<VertexArray>& vertexArray, uint32_t vertexCount);
    static void DrawIndexed(const std::shared_ptr<VertexArray>& vertexArray, uint32_t indexCount = 0);
};

} // namespace HuntEngine
```

---

## 4. Renderer

```cpp
namespace HuntEngine {

class Renderer
{
public:
    static void Init();
    static void OnWindowResize(uint32_t width, uint32_t height);

    static void BeginScene(const Camera& camera);
    static void EndScene();

    static void Submit(const std::shared_ptr<Shader>& shader,
                       const std::shared_ptr<VertexArray>& vertexArray,
                       const glm::mat4& transform = glm::mat4(1.0f));

private:
    struct SceneData
    {
        glm::mat4 ViewProjectionMatrix;
    };
    static SceneData s_SceneData;
};

extern uint32_t g_VertexCountHack;

} // namespace HuntEngine
```

---

## Private Members

### VertexBuffer
- `uint32_t m_RendererID` – OpenGL buffer object handle.
- `BufferLayout m_Layout` – describes the vertex attribute layout.

### IndexBuffer
- `uint32_t m_RendererID` – OpenGL buffer object handle.
- `uint32_t m_Count` – number of indices.

### VertexArray
- `uint32_t m_RendererID` – OpenGL vertex array object handle.
- `uint32_t m_VertexBufferIndex` – tracks the next available attribute index.
- `std::vector<std::shared_ptr<VertexBuffer>> m_VertexBuffers` – list of attached vertex buffers.
- `std::shared_ptr<IndexBuffer> m_IndexBuffer` – optional index buffer.

### RenderCommand
- All methods are static; no instance data.

### Renderer
- `static SceneData s_SceneData` – holds the current view‑projection matrix for the scene.
- `extern uint32_t g_VertexCountHack` – a global variable used in `Submit` for non‑indexed draws; its value must be set before calling `Submit` (typically the vertex count of the mesh).

---

## Public APIs

### BufferElement
- `BufferElement(ShaderDataType type, const std::string& name, bool normalized = false)` – constructs an element with the given type, name, and normalization flag.
- `uint32_t GetComponentCount() const` – returns the number of components (e.g., 3 for `Float3`, 4 for `Mat4`).

### BufferLayout
- `BufferLayout()` – empty layout.
- `BufferLayout(std::initializer_list<BufferElement> elements)` – constructs from a list of elements and computes offsets/stride.
- `uint32_t GetStride() const` – returns the total stride in bytes.
- `const std::vector<BufferElement>& GetElements() const` – returns the element list.

### VertexBuffer
- `VertexBuffer(const void* vertices, uint32_t size)` – creates a VBO and uploads `size` bytes of vertex data.
- `~VertexBuffer()` – deletes the OpenGL buffer.
- `void Bind() const` – binds the buffer to `GL_ARRAY_BUFFER`.
- `void Unbind() const` – binds 0 to `GL_ARRAY_BUFFER`.
- `uint32_t GetRendererID() const` – returns the OpenGL handle.
- `const BufferLayout& GetLayout() const` – returns the current layout.
- `void SetLayout(const BufferLayout& layout)` – sets the layout (must be done before attaching to a VAO).
- `static std::shared_ptr<VertexBuffer> Create(...)` – factory function.

### IndexBuffer
- `IndexBuffer(const uint32_t* indices, uint32_t count)` – creates an EBO with the given index data.
- `~IndexBuffer()` – deletes the OpenGL buffer.
- `void Bind() const` – binds to `GL_ELEMENT_ARRAY_BUFFER`.
- `void Unbind() const` – binds 0 to `GL_ELEMENT_ARRAY_BUFFER`.
- `uint32_t GetRendererID() const` – OpenGL handle.
- `uint32_t GetCount() const` – number of indices.
- `static std::shared_ptr<IndexBuffer> Create(...)` – factory.

### VertexArray
- `VertexArray()` – creates an OpenGL VAO.
- `~VertexArray()` – deletes the VAO.
- `void Bind() const` – binds the VAO.
- `void Unbind() const` – binds 0.
- `void AddVertexBuffer(const std::shared_ptr<VertexBuffer>& vertexBuffer)` – attaches a vertex buffer and sets up its attributes according to its layout. The buffer’s layout must be set beforehand.
- `void SetIndexBuffer(const std::shared_ptr<IndexBuffer>& indexBuffer)` – attaches an index buffer.
- `const std::vector<std::shared_ptr<VertexBuffer>>& GetVertexBuffers() const` – returns attached vertex buffers.
- `const std::shared_ptr<IndexBuffer>& GetIndexBuffer() const` – returns the attached index buffer.
- `static std::shared_ptr<VertexArray> Create()` – factory.

### RenderCommand
- `static void Init()` – enables blending and depth testing, sets blend function.
- `static void SetViewport(uint32_t x, uint32_t y, uint32_t width, uint32_t height)` – calls `glViewport`.
- `static void SetClearColor(const glm::vec4& color)` – sets the clear color.
- `static void Clear()` – clears color and depth buffers.
- `static void Draw(const std::shared_ptr<VertexArray>& vertexArray, uint32_t vertexCount)` – binds the VAO and issues `glDrawArrays(GL_TRIANGLES, 0, vertexCount)`.
- `static void DrawIndexed(const std::shared_ptr<VertexArray>& vertexArray, uint32_t indexCount = 0)` – binds the VAO and issues `glDrawElements(GL_TRIANGLES, indexCount, GL_UNSIGNED_INT, nullptr)`. If `indexCount` is 0, uses the index buffer’s count.

### Renderer
- `static void Init()` – calls `RenderCommand::Init()`.
- `static void OnWindowResize(uint32_t width, uint32_t height)` – calls `RenderCommand::SetViewport(0, 0, width, height)`.
- `static void BeginScene(const Camera& camera)` – stores the camera’s view‑projection matrix in `s_SceneData`.
- `static void EndScene()` – currently does nothing.
- `static void Submit(const std::shared_ptr<Shader>& shader, const std::shared_ptr<VertexArray>& vertexArray, const glm::mat4& transform = glm::mat4(1.0f))` – binds the shader, sets the `uViewProj` and `uModel` uniforms, binds the VAO, and draws it (indexed if an index buffer is present, otherwise non‑indexed using `g_VertexCountHack`).

---

## Notes

1. **OpenGL 4.5+ Direct State Access (DSA)**: The code uses modern DSA functions (`glCreateVertexArrays`, `glVertexArrayVertexBuffer`, `glVertexArrayAttribFormat`, etc.) which are available in OpenGL 4.5 and later. This avoids the need to bind the VAO to set up attributes.

2. **Vertex layout**: Each `VertexBuffer` must have a `BufferLayout` set before being added to a `VertexArray`. The layout defines the element types, names, and normalization. The `AddVertexBuffer` call automatically sets up the vertex attribute bindings.

3. **Indexed vs Non‑indexed**: The `Renderer::Submit` decides based on `vertexArray->GetIndexBuffer()` – if present, it uses `DrawIndexed`, otherwise `Draw` with `g_VertexCountHack`. The global `g_VertexCountHack` must be set to the number of vertices before calling `Submit` for non‑indexed meshes.

4. **Global vertex count hack**: The `g_VertexCountHack` is a temporary solution for non‑indexed rendering. In a production system, the vertex count would be stored in the `VertexArray` or the `Mesh` class.

5. **Shader uniforms**: The `Renderer::Submit` assumes the shader has two uniforms: `uViewProj` (mat4) and `uModel` (mat4). It does not set any other uniforms; the caller must set additional ones before calling `Submit`.

6. **Scene management**: `BeginScene` takes a `Camera` reference and extracts its view‑projection matrix. `EndScene` is a placeholder for future per‑scene cleanup (e.g., flushing batched draws).

7. **Blending and depth test**: `RenderCommand::Init` enables blending (with standard alpha blending) and depth testing. These are global state settings.

---

## How to Use

### 1. Creating vertex and index buffers

```cpp
#include "Buffer.hpp"
#include "VertexArray.hpp"
#include "Renderer.hpp"

// Define vertex data (position + color, for example)
struct Vertex
{
    glm::vec3 position;
    glm::vec3 color;
};

std::vector<Vertex> vertices = {
    { {-0.5f, -0.5f, 0.0f}, {1.0f, 0.0f, 0.0f} },
    { { 0.5f, -0.5f, 0.0f}, {0.0f, 1.0f, 0.0f} },
    { { 0.0f,  0.5f, 0.0f}, {0.0f, 0.0f, 1.0f} }
};

// Create vertex buffer
auto vertexBuffer = VertexBuffer::Create(vertices.data(), vertices.size() * sizeof(Vertex));

// Define layout
BufferLayout layout = {
    { ShaderDataType::Float3, "aPosition" },
    { ShaderDataType::Float3, "aColor" }
};
vertexBuffer->SetLayout(layout);

// Index data (optional)
std::vector<uint32_t> indices = { 0, 1, 2 };
auto indexBuffer = IndexBuffer::Create(indices.data(), indices.size());
```

### 2. Creating a VertexArray

```cpp
auto vertexArray = VertexArray::Create();
vertexArray->AddVertexBuffer(vertexBuffer);
vertexArray->SetIndexBuffer(indexBuffer); // omit if non‑indexed
```

### 3. Setting up the renderer

```cpp
// In your application initialization:
Renderer::Init();
Renderer::OnWindowResize(windowWidth, windowHeight); // call on resize

// In the render loop, before any Submit calls:
Renderer::BeginScene(camera);

// Set the clear color and clear
RenderCommand::SetClearColor({0.1f, 0.1f, 0.1f, 1.0f});
RenderCommand::Clear();

// Submit draws
shader->use(); // optional, Renderer::Submit will call use() anyway
// Set additional uniforms if needed
shader->setVec3("uLightColor", glm::vec3(1.0f));

glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, -5.0f));

// For non‑indexed: set the global vertex count hack
g_VertexCountHack = 3; // number of vertices
Renderer::Submit(shader, vertexArray, model);

// For indexed: no hack needed, index buffer provides count
// Renderer::Submit(shader, vertexArray, model);

Renderer::EndScene();
window->swapBuffers();
```

### 4. Handling window resizing

```cpp
void framebufferSizeCallback(GLFWwindow* window, int width, int height)
{
    Renderer::OnWindowResize(width, height);
    // Also update camera aspect ratio if needed
}
```

### 5. Complete minimal example

```cpp
#include "Window.hpp"
#include "Renderer.hpp"
#include "Shader.hpp"
#include "Camera.hpp"
#include <glm/gtc/matrix_transform.hpp>

int main()
{
    // Create window, input manager, etc.
    // ... (omitted for brevity)

    // Init renderer
    Renderer::Init();
    Renderer::OnWindowResize(800, 600);

    // Create shader
    auto shader = std::make_shared<Shader>("assets/shaders/basic.vert", "assets/shaders/basic.frag");

    // Create geometry
    float vertices[] = {
        -0.5f, -0.5f, 0.0f,
         0.5f, -0.5f, 0.0f,
         0.0f,  0.5f, 0.0f
    };
    auto vb = VertexBuffer::Create(vertices, sizeof(vertices));
    BufferLayout layout = { { ShaderDataType::Float3, "aPos" } };
    vb->SetLayout(layout);

    auto va = VertexArray::Create();
    va->AddVertexBuffer(vb);

    // Camera
    Camera camera(glm::vec3(0, 0, 3));
    camera.setAspectRatio(800.0f / 600.0f);

    // Main loop
    while (!window->shouldClose())
    {
        // Input
        inputManager.BeginFrame();
        window->pollEvents();

        // Render
        Renderer::BeginScene(camera);
        RenderCommand::SetClearColor({0.2f, 0.3f, 0.3f, 1.0f});
        RenderCommand::Clear();

        glm::mat4 model = glm::mat4(1.0f);
        g_VertexCountHack = 3; // because we have 3 vertices
        Renderer::Submit(shader, va, model);

        Renderer::EndScene();
        window->swapBuffers();
    }

    return 0;
}
```

---

## Important Notes

- **Shader uniforms**: The shader must have `uViewProj` and `uModel` uniforms for `Renderer::Submit` to work.
- **Global hack**: The global `g_VertexCountHack` is used for non‑indexed draws. In a proper design, the vertex count would be stored in the `VertexArray` or `Mesh`. This is a temporary solution.
- **State changes**: `RenderCommand` methods directly modify OpenGL state. The `Renderer` does not cache state; it issues calls each frame.
- **Move semantics**: All buffer and VAO classes are moveable but not copyable, preventing accidental double deletion of OpenGL objects.
- **Context**: All OpenGL calls require a valid context (e.g., from a `Window`). Ensure the context is current before using these classes.
