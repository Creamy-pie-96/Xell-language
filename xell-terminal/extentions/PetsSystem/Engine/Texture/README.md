--> [WINDOW](../Window/README.md) 

--> [INPUT_MANAGER](../InputManager/README.md) 

--> [SHADER](../Shaders/README.md) 

--> [MESH](../Mesh/README.md)

--> [CAMERA](../Camera/README.md)

--> [RENDERER](../Renderer/README.md)

--> [SIGNAL](../Signal/README.md)

--> [TIMER](../Timer/README.md)

--> [TEXTURE](../Texture/README.md)



# Texture Subsystem GUIDE

This guide covers the **texture loading** and **texture object** classes: `TextureLoader`, the abstract `Texture` base, and the concrete `Texture2D` implementation. The `TextureCube` and `Texture3D` classes are declared but not yet implemented (they are stubs).

## Header Files

```cpp
#include "TextureLoader.hpp"
#include "Texture.hpp"
```

---

## 1. TextureLoader

### Class Definition

```cpp
namespace HuntEngine {

struct ImageData
{
    std::vector<unsigned char> data;
    int width = 0, height = 0, channels = 0;
    bool isLoaded() const;
};

class TextureLoader
{
public:
    static ImageData LoadTexture(const std::string& path, bool flipY = true);
    static void FreeImageData(ImageData& imageData);
};

} // namespace HuntEngine
```

### Private Members
None – all methods are static.

### Public APIs

| API | Parameters | Description | Return Type | Purpose |
|:---|:---|:---|:---:|:---|
| `LoadTexture(path, flipY)` | `path` – file path.<br>`flipY` – whether to flip vertically (default `true`). | Loads an image from disk using stb_image. It does **not** use `stbi_set_flip_vertically_on_load` to avoid global state; instead it manually flips the row data if `flipY` is `true`. Returns an `ImageData` struct containing the raw pixel data and dimensions. | `ImageData` | Load image into CPU memory. |
| `FreeImageData(imageData)` | `imageData` – reference to an `ImageData` struct. | Frees the internal data vector and resets the struct to zero. | `void` | Release CPU memory. |

### Notes on TextureLoader

- The loader uses **stb_image.h** (implemented via `#define STB_IMAGE_IMPLEMENTATION` in the `.cpp` file).
- The function **does not** flip the image using the global stb flag; instead it performs a manual row‑by‑row flip if `flipY` is `true`. This avoids race conditions when loading multiple textures from different threads (though OpenGL still requires a single context).
- The returned `ImageData` contains `channels`: 3 for RGB, 4 for RGBA, etc. The `Texture2D` constructor chooses the format based on this.

---

## 2. Texture Base and Derived Classes

### Enumerations

```cpp
enum class TextureFilter {
    Nearest, Linear, NearestMipmapNearest, LinearMipmapNearest,
    NearestMipmapLinear, LinearMipmapLinear
};

enum class TextureWrap {
    Repeat, ClampToEdge, ClampToBorder, MirroredRepeat
};

enum class TextureFormat {
    RGB8, RGBA8, SRGB, SRGBA, Depth, DepthStencil
};

enum class TextureType {
    None, Texture2D, TextureCube, Texture3D, Texture2DArray, TextureCubeArray
};
```

### Base Class – Texture

```cpp
class Texture {
public:
    virtual ~Texture() = default;

    // Core interface
    virtual void bind(uint32_t slot = 0) const = 0;
    virtual void unbind(uint32_t slot = 0) const = 0;
    virtual uint32_t getRendererID() const = 0;
    virtual int getWidth() const = 0;
    virtual int getHeight() const = 0;
    virtual TextureType getType() const = 0;
    virtual bool isValid() const { return m_RendererID != 0; }

    // Common parameter setters
    void setMinFilter(TextureFilter filter);
    void setMagFilter(TextureFilter filter);
    void setWrapS(TextureWrap wrap);
    void setWrapT(TextureWrap wrap);
    void setAnisotropy(float level);
    void generateMipmaps();

protected:
    uint32_t m_RendererID = 0;
    bool m_HasMipmaps = false;
    virtual uint32_t getTarget() const = 0;

    void setParameter(uint32_t target, uint32_t pname, int32_t value) const;
    void setParameter(uint32_t target, uint32_t pname, float value) const;
};
```

### Texture2D – Concrete 2D Texture

```cpp
class Texture2D : public Texture {
public:
    // Constructors
    explicit Texture2D(const std::string& filepath, bool generateMipmaps = true);
    Texture2D(int width, int height, const unsigned char* data,
              TextureFormat format = TextureFormat::RGBA8,
              bool generateMipmaps = true);
    Texture2D(int width, int height, TextureFormat format = TextureFormat::RGBA8); // empty

    ~Texture2D() override;
    // Copy disabled, move enabled
    Texture2D(const Texture2D&) = delete;
    Texture2D& operator=(const Texture2D&) = delete;
    Texture2D(Texture2D&& other) noexcept;
    Texture2D& operator=(Texture2D&& other) noexcept;

    // Overrides
    void bind(uint32_t slot = 0) const override;
    void unbind(uint32_t slot = 0) const override;
    uint32_t getRendererID() const override;
    int getWidth() const override;
    int getHeight() const override;
    TextureType getType() const override;

    // 2D-specific
    void resize(int width, int height);
    void updateData(const unsigned char* data);
    void updateRegion(int x, int y, int width, int height, const unsigned char* data);
    TextureFormat getFormat() const { return m_Format; }

protected:
    uint32_t getTarget() const override;

private:
    int m_Width = 0, m_Height = 0;
    TextureFormat m_Format = TextureFormat::RGBA8;
    void init2D(const unsigned char* data, bool generateMipmaps);
};
```

### TextureCube and Texture3D

These classes are **declared but not implemented** – their constructors and methods are empty stubs. They are not usable in the current codebase. Do not attempt to use them; they will be implemented in a future version.

---

## Private Members

### Texture (base)
- `uint32_t m_RendererID` – OpenGL texture handle.
- `bool m_HasMipmaps` – indicates whether mipmaps have been generated.
- `virtual uint32_t getTarget() const` – returns the OpenGL texture target (e.g., `GL_TEXTURE_2D`).

### Texture2D
- `int m_Width, m_Height` – texture dimensions.
- `TextureFormat m_Format` – internal format (used for storage and update calls).
- `void init2D(const unsigned char* data, bool generateMipmaps)` – internal initialisation that creates the OpenGL texture and sets default parameters.

---

## Public APIs (Detailed)

### Texture (base)

| API | Parameters | Description | Return Type | Purpose |
|:---|:---|:---|:---:|:---|
| `bind(slot)` | `slot` – texture unit (default 0). | Binds the texture to the specified unit using `glBindTextureUnit`. | `void` | Activate texture for shader sampling. |
| `unbind(slot)` | `slot` – texture unit. | Binds 0 to that unit. | `void` | Unbind texture (rarely needed). |
| `getRendererID()` | None | Returns the OpenGL texture handle. | `uint32_t` | Get handle. |
| `getWidth()` / `getHeight()` | None | Returns dimensions (for 2D, width/height; for cube, size). | `int` | Get size. |
| `getType()` | None | Returns the `TextureType` enum. | `TextureType` | Identify texture type. |
| `isValid()` | None | Returns `true` if the texture handle is non‑zero. | `bool` | Check if texture was created. |
| `setMinFilter(filter)` | `filter` – minification filter. | Sets `GL_TEXTURE_MIN_FILTER`. | `void` | Control minification quality. |
| `setMagFilter(filter)` | `filter` – magnification filter. | Sets `GL_TEXTURE_MAG_FILTER`. | `void` | Control magnification quality. |
| `setWrapS(wrap)` / `setWrapT(wrap)` | `wrap` – wrap mode. | Sets `GL_TEXTURE_WRAP_S` / `GL_TEXTURE_WRAP_T`. | `void` | Set addressing mode. |
| `setAnisotropy(level)` | `level` – anisotropy level (≥1.0). | Sets `GL_TEXTURE_MAX_ANISOTROPY`. Requires extension support. | `void` | Improve angled texture quality. |
| `generateMipmaps()` | None | Generates mipmaps for the texture using `glGenerateTextureMipmap`. Sets `m_HasMipmaps = true`. | `void` | Create mipmap chain. |

### Texture2D

In addition to all base methods:

| API | Parameters | Description | Return Type | Purpose |
|:---|:---|:---|:---:|:---|
| `Texture2D(filepath, generateMipmaps)` | `filepath` – image file path.<br>`generateMipmaps` – auto‑generate mipmaps (default `true`). | Loads an image via `TextureLoader`, creates a 2D texture with appropriate format, and optionally generates mipmaps. Throws `std::runtime_error` on load failure. | `Texture2D` | Create texture from file. |
| `Texture2D(width, height, data, format, generateMipmaps)` | `width`, `height` – dimensions.<br>`data` – raw pixel data (must be in the format specified).<br>`format` – internal format (default `RGBA8`).<br>`generateMipmaps` – auto‑generate mipmaps. | Creates a texture from CPU pixel data. | `Texture2D` | Create texture from memory. |
| `Texture2D(width, height, format)` | `width`, `height` – dimensions.<br>`format` – internal format. | Creates an **empty** texture (data = `nullptr`). Useful for render targets. | `Texture2D` | Allocate uninitialized texture. |
| `resize(width, height)` | New dimensions. | Deletes the old texture and re‑creates it with new size (data is lost). | `void` | Resize texture (e.g., for dynamic resolution). |
| `updateData(data)` | `data` – new pixel data (same format as construction). | Updates the entire texture with new data. | `void` | Replace all pixels. |
| `updateRegion(x, y, width, height, data)` | `x`, `y` – top‑left corner.<br>`width`, `height` – region size.<br>`data` – pixel data for the region. | Updates a sub‑rectangle of the texture. | `void` | Partial texture update. |
| `getFormat()` | None | Returns the `TextureFormat` used. | `TextureFormat` | Query internal format. |

---

## Notes

1. **OpenGL 4.5+ DSA**: All texture operations use Direct State Access (`glCreateTextures`, `glTextureStorage2D`, `glTextureSubImage2D`, etc.). This requires an OpenGL 4.5 context (or ARB_direct_state_access extension).

2. **Format inference from files**: When loading from a file, the constructor checks the number of channels from `ImageData`:
   - 4 channels → `TextureFormat::RGBA8`
   - 3 channels → `TextureFormat::RGB8`
   - Otherwise → `RGBA8` (fallback).

3. **Mipmap generation**: By default, mipmaps are generated for textures loaded from files. The `Texture2D` constructor uses `glTextureStorage2D` with a full mipmap level count. The `generateMipmaps()` method can be called later if needed.

4. **Empty textures**: The constructor `Texture2D(width, height, format)` does **not** upload any data; it only allocates storage. You must later call `updateData()` or `updateRegion()` to fill it. This is useful for framebuffer attachments.

5. **TextureCube and Texture3D**: These classes exist in the header but the implementation is **empty** (stubs). They cannot be used at the moment. The code compiles but `bind()` and other methods do nothing. This is intentional for future expansion.

6. **Validation**: The `isValid()` method checks `m_RendererID != 0`. It is safe to call even if the texture was moved from.

7. **Move semantics**: `Texture2D` is moveable but not copyable. Moving transfers the OpenGL handle; the source becomes invalid.

8. **Texture units**: `bind()` uses `glBindTextureUnit(slot, m_RendererID)` (DSA style) to bind directly to a unit without changing the active texture state.

---

## How to Use

### 1. Loading a texture from file

```cpp
#include "Texture.hpp"
#include "Shader.hpp"

// Load from file (auto‑generates mipmaps)
auto texture = std::make_shared<Texture2D>("assets/textures/diffuse.png");

// Use in a shader
shader->use();
shader->setInt("uTexture", 0);      // tell shader to use texture unit 0
texture->bind(0);                    // bind to unit 0

// Later, draw...
```

### 2. Creating a texture from CPU data

```cpp
// Assume we have raw RGBA8 data
int width = 256, height = 256;
std::vector<unsigned char> pixels(width * height * 4);
// fill pixels with your data ...

auto texture = std::make_shared<Texture2D>(width, height, pixels.data(), TextureFormat::RGBA8, true);
```

### 3. Creating an empty texture (e.g., for render target)

```cpp
auto renderTarget = std::make_shared<Texture2D>(1024, 768, TextureFormat::RGBA8);

// Later, fill it via OpenGL framebuffer operations
// (not covered here)
```

### 4. Updating texture data (dynamic textures)

```cpp
// Update entire texture
std::vector<unsigned char> newData(newWidth * newHeight * 4);
texture->updateData(newData.data());

// Update a sub‑region
int regionX = 10, regionY = 20, regionW = 50, regionH = 50;
std::vector<unsigned char> regionData(regionW * regionH * 4);
// fill regionData ...
texture->updateRegion(regionX, regionY, regionW, regionH, regionData.data());
```

### 5. Resizing a texture (loss of data)

```cpp
texture->resize(512, 512); // old data is discarded; texture is re‑allocated empty
```

### 6. Changing texture parameters

```cpp
texture->setWrapS(TextureWrap::ClampToEdge);
texture->setWrapT(TextureWrap::ClampToEdge);
texture->setMinFilter(TextureFilter::LinearMipmapLinear);
texture->setMagFilter(TextureFilter::Linear);
texture->setAnisotropy(8.0f);
```

### 7. Checking validity and moving

```cpp
auto tex1 = std::make_shared<Texture2D>("test.png");
auto tex2 = std::move(tex1);  // tex1 is now empty, tex2 owns the texture
if (!tex1->isValid()) { /* tex1 is invalid */ }
if (tex2->isValid()) { /* tex2 is valid */ }
```

### Complete example with shader integration

```cpp
#include "Window.hpp"
#include "Renderer.hpp"
#include "Shader.hpp"
#include "Texture.hpp"

int main() {
    // ... setup window, renderer, input ...

    auto shader = std::make_shared<Shader>("assets/shaders/texture.vert", "assets/shaders/texture.frag");
    auto texture = std::make_shared<Texture2D>("assets/textures/container.jpg");

    // In render loop:
    while (!window->shouldClose()) {
        // ... input ...

        Renderer::BeginScene(camera);
        RenderCommand::Clear();

        shader->use();
        shader->setInt("uTexture", 0);
        texture->bind(0);

        // Assume a mesh with texture coordinates exists
        g_VertexCountHack = 6; // e.g. 2 triangles
        Renderer::Submit(shader, vertexArray, modelMatrix);

        Renderer::EndScene();
        window->swapBuffers();
    }
}
```

---

## Important Notes

- **TextureCube and Texture3D** are not implemented – do not use them.
- The loader uses stb_image; it is compiled only once in the `.cpp` file.
- All textures are created with **immutable storage** (`glTextureStorage2D`), so the format and size cannot be changed after creation (except by deleting and recreating via `resize`).
- For sRGB textures, use `TextureFormat::SRGB` or `SRGBA` when creating; the loader does not automatically detect sRGB.
- The `flipY` parameter in `TextureLoader::LoadTexture` defaults to `true` because OpenGL expects the origin at the bottom‑left, while most image formats store top‑left. The manual flip is applied after loading.
