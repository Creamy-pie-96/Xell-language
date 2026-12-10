--> [WINDOW](../Window/README.md) 

--> [INPUT_MANAGER](../InputManager/README.md) 

--> [SHADER](../Shaders/README.md) 

--> [MESH](../Mesh/README.md)

--> [CAMERA](../Camera/README.md)

--> [RENDERER](../Renderer/README.md)

--> [SIGNAL](../Signal/README.md)

--> [TIMER](../Timer/README.md)

--> [TEXTURE](../Texture/README.md)



# Shader GUIDE

## Header File
```cpp
#include "Shader.hpp"
```

## Class Definition
```cpp
namespace HuntEngine {

class Shader
{
public:
    Shader(const std::string& vertexShader, const std::string& fragmentShader, bool fromFile = true);
    ~Shader();

    // Rule of 5: Prevent copying, allow moving
    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;
    Shader(Shader&& other) noexcept;
    Shader& operator=(Shader&& other) noexcept;

    void use();
    void unuse();

    uint32_t getID() const { return id; }
    bool isValid() const { return m_Valid; }

    void setBool(const std::string& name, bool value) const;
    void setInt(const std::string& name, int value) const;
    void setFloat(const std::string& name, float value) const;
    void setVec3(const std::string& name, float x, float y, float z) const;
    void setVec3(const std::string& name, const glm::vec3& v) const;
    void setVec4(const std::string& name, float x, float y, float z, float w) const;
    void setVec4(const std::string& name, const glm::vec4& v) const;
    void setMat3(const std::string& name, const glm::mat3& mat) const;
    void setMat4(const std::string& name, const glm::mat4& mat) const;

private:
    uint32_t id = 0;
    bool m_Valid = false;
    mutable std::unordered_map<std::string, int32_t> m_UniformLocationCache;

    int32_t getUniformLocation(const std::string& name) const;

    uint32_t compileShader(uint32_t shaderType, const char* shaderSource, const std::string& shaderName);
    void checkCompileErrors(uint32_t shader, const std::string& type);
    void loadShader(const std::string& vertexShaderPath, const std::string& fragmentShaderPath);
    void compileShaderSource(const std::string& vertexShaderSrc, const std::string& fragmentShaderSrc);
};

} // namespace HuntEngine
```

## Private Members

| Member | Type | Description |
|:-------|:-----|:------------|
| `id` | `uint32_t` | OpenGL program object handle. Created in the constructor, destroyed in the destructor. |
| `m_Valid` | `bool` | Indicates whether the shader program was successfully linked. Used by `isValid()` and checked in `use()` and uniform setters. |
| `m_UniformLocationCache` | `mutable std::unordered_map<std::string, int32_t>` | Caches uniform locations for fast lookup. Mutable so it can be updated in const uniform setters. |
| `getUniformLocation` | `int32_t (const std::string&) const` | Internal helper that returns a uniform location, caching it on first access. |
| `compileShader` | `uint32_t (uint32_t, const char*, const std::string&)` | Compiles a single shader stage (vertex/fragment) and returns the shader object. Calls `checkCompileErrors`. |
| `checkCompileErrors` | `void (uint32_t, const std::string&)` | Checks compilation or linking status and logs errors to `std::cerr`. The `type` string determines the context ("VERTEX", "FRAGMENT", or "PROGRAM"). |
| `loadShader` | `void (const std::string&, const std::string&)` | Reads vertex and fragment shader source from files, then calls `compileShaderSource`. Used when `fromFile = true`. |
| `compileShaderSource` | `void (const std::string&, const std::string&)` | Compiles the provided source strings, links them into a program, and sets `m_Valid` based on link success. Deletes intermediate shader objects after linking. |

## Public APIs

| API | Parameters | Description | Return Type |
|:----|:-----------|:------------|:-----------:|
| `Shader(const std::string& vertexShader, const std::string& fragmentShader, bool fromFile = true)` | `vertexShader` – path to vertex shader file (or source string when `fromFile = false`).<br>`fragmentShader` – path to fragment shader file (or source string).<br>`fromFile` – if `true` (default), treats the arguments as file paths; if `false`, treats them as raw source code strings. | Constructs a shader program. Compiles and links the shader. Throws no exceptions on error (only logs to `std::cerr`). | — |
| `~Shader()` | none | Destroys the OpenGL program object if `id` is non‑zero. | `void` |
| `Shader(Shader&& other) noexcept` | `other` – rvalue reference. | Move constructor: transfers the OpenGL program and cache, leaving the source in a valid but empty state. | — |
| `Shader& operator=(Shader&& other) noexcept` | `other` – rvalue reference. | Move assignment: releases the current program, transfers resources from `other`. | `Shader&` |
| `void use()` | none | Activates the shader program for rendering. Does nothing if `m_Valid` is `false`. | `void` |
| `void unuse()` | none | Deactivates the currently active shader program by calling `glUseProgram(0)`. | `void` |
| `uint32_t getID() const` | none | Returns the OpenGL program object handle. | `uint32_t` |
| `bool isValid() const` | none | Returns `true` if the shader program was successfully linked. | `bool` |
| `void setBool(const std::string& name, bool value) const` | `name` – uniform name.<br>`value` – boolean value. | Sets a boolean uniform. Does nothing if `!m_Valid` or `id == 0`. | `void` |
| `void setInt(const std::string& name, int value) const` | `name` – uniform name.<br>`value` – integer value. | Sets an integer uniform. | `void` |
| `void setFloat(const std::string& name, float value) const` | `name` – uniform name.<br>`value` – float value. | Sets a float uniform. | `void` |
| `void setVec3(const std::string& name, float x, float y, float z) const` | `name` – uniform name.<br>`x, y, z` – components. | Sets a `vec3` uniform from individual components. | `void` |
| `void setVec3(const std::string& name, const glm::vec3& v) const` | `name` – uniform name.<br>`v` – vector. | Sets a `vec3` uniform from a `glm::vec3`. | `void` |
| `void setVec4(const std::string& name, float x, float y, float z, float w) const` | `name` – uniform name.<br>`x, y, z, w` – components. | Sets a `vec4` uniform from individual components. | `void` |
| `void setVec4(const std::string& name, const glm::vec4& v) const` | `name` – uniform name.<br>`v` – vector. | Sets a `vec4` uniform from a `glm::vec4`. | `void` |
| `void setMat3(const std::string& name, const glm::mat3& mat) const` | `name` – uniform name.<br>`mat` – 3x3 matrix. | Sets a `mat3` uniform. | `void` |
| `void setMat4(const std::string& name, const glm::mat4& mat) const` | `name` – uniform name.<br>`mat` – 4x4 matrix. | Sets a `mat4` uniform. | `void` |

## Important Notes

1. **Constructor modes**  
   - `fromFile = true` (default): the constructor reads the two file paths, loads their contents, and compiles.  
   - `fromFile = false`: the arguments are treated as raw GLSL source strings. This is useful for embedded shaders or dynamic generation.

2. **Error handling**  
   All compilation and linking errors are written to `std::cerr` via `checkCompileErrors`. The class **does not throw exceptions**. You can check the success state with `isValid()` after construction.

3. **Uniform location caching**  
   The first call to any `set*` method for a given uniform name triggers a `glGetUniformLocation` call and stores the result in `m_UniformLocationCache`. Subsequent calls use the cached location, avoiding repeated string lookups. The cache is mutable, so it works even in const contexts.

4. **Validity checks**  
   `use()` and all uniform setters check `m_Valid` and `id` before making OpenGL calls. If the program is invalid, they simply return without doing anything. Always call `use()` after construction; the shader is **not** automatically active.

5. **Move semantics**  
   Copying is disabled to prevent accidental double‑free of the OpenGL program. Move is implemented and transfers ownership cleanly. After a move, the source object’s `id` is set to `0` and `m_Valid` to `false`.

6. **OpenGL context requirement**  
   All methods require a valid OpenGL context (created via `Window` or manually). The shader program is created in the current context at construction time and is tied to that context.

## How to Use

### Example 1: Loading from files (default)

```cpp
#include "Shader.hpp"

// Assume files "shaders/vertex.glsl" and "shaders/fragment.glsl" exist.
HuntEngine::Shader shader("shaders/vertex.glsl", "shaders/fragment.glsl");

if (!shader.isValid()) {
    // Handle error – logs already printed to std::cerr
}

// Later in the render loop:
shader.use();
shader.setMat4("uProjection", projectionMatrix);
shader.setMat4("uView", viewMatrix);
shader.setMat4("uModel", modelMatrix);
shader.setVec3("uColor", 1.0f, 0.5f, 0.2f);
// Draw something...
shader.unuse(); // optional
```

### Example 2: Loading from raw source strings

```cpp
const char* vertexSrc = R"(
    #version 460 core
    layout (location = 0) in vec3 aPos;
    void main() {
        gl_Position = vec4(aPos, 1.0);
    }
)";

const char* fragmentSrc = R"(
    #version 460 core
    out vec4 FragColor;
    uniform vec3 uColor;
    void main() {
        FragColor = vec4(uColor, 1.0);
    }
)";

HuntEngine::Shader shader(vertexSrc, fragmentSrc, false); // fromFile = false
```

### Example 3: Using multiple shaders

```cpp
HuntEngine::Shader shaderA("shaders/object.vert", "shaders/object.frag");
HuntEngine::Shader shaderB("shaders/skybox.vert", "shaders/skybox.frag");

while (!window.shouldClose()) {
    // ...
    shaderA.use();
    // Set uniforms and draw object
    shaderA.setMat4("uModel", modelA);
    // Draw meshA...

    shaderB.use();
    // Set uniforms and draw skybox
    shaderB.setMat4("uView", viewMatrix);
    // Draw skybox...
}
```

### Example 4: Checking validity and caching

```cpp
HuntEngine::Shader shader("shaders/main.vert", "shaders/main.frag");
if (!shader.isValid()) {
    // Possibly fallback to a default shader or abort
}

// Uniform locations are cached automatically on first use:
shader.setFloat("uTime", 0.5f); // glGetUniformLocation called once
shader.setFloat("uTime", 0.8f); // cached location reused
```

### Example 5: Move semantics

```cpp
HuntEngine::Shader shader1("shaders/a.vert", "shaders/a.frag");
HuntEngine::Shader shader2 = std::move(shader1); // shader1 is now empty
// shader2 is valid and owns the program
```