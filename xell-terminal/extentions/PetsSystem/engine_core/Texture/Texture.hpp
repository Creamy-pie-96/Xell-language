#pragma once
#include <glm/glm.hpp>
#include <string>
#include <memory>
#include <array>
#include <iostream>
#include <cstdint>

namespace HuntEngine {

// ---- Enums ----
enum class TextureFilter {
    Nearest,
    Linear,
    NearestMipmapNearest,
    LinearMipmapNearest,
    NearestMipmapLinear,
    LinearMipmapLinear,
};

enum class TextureWrap {
    Repeat,
    ClampToEdge,
    ClampToBorder,
    MirroredRepeat,
};

enum class TextureFormat {
    RGB8,
    RGBA8,
    RGBA16F,
    SRGB,
    SRGBA,
    Depth,
    DepthStencil,
};

enum class TextureType {
    None,
    Texture2D,
    TextureCube,
    Texture3D,
    Texture2DArray,
    TextureCubeArray,
};

// ---- Base class ----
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
    
    // Compute shader support
    virtual void bindImage(uint32_t unit, uint32_t access, uint32_t format) const = 0;
    
    // Bindless Texture support
    virtual uint64_t getBindlessHandle() { return 0; }
    virtual void makeBindlessResident() {}
    virtual void makeBindlessNonResident() {}
    
    // Common parameter setters (non‑virtual)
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

    // Helper to set texture parameters
    void setParameter(uint32_t target, uint32_t pname, int32_t value) const;
    void setParameter(uint32_t target, uint32_t pname, float value) const;
};


class Texture2D : public Texture {
public:
    // Constructors
    explicit Texture2D(const std::string& filepath, bool generateMipmaps = true);
    Texture2D(int width, int height, const unsigned char* data, 
              TextureFormat format = TextureFormat::RGBA8,
              bool generateMipmaps = true);
    Texture2D(int width, int height, TextureFormat format = TextureFormat::RGBA8); // empty
    
    ~Texture2D() override;
    Texture2D(const Texture2D&) = delete;
    Texture2D& operator=(const Texture2D&) = delete;
    Texture2D(Texture2D&& other) noexcept;
    Texture2D& operator=(Texture2D&& other) noexcept;
    
    // Overrides
    void bind(uint32_t slot = 0) const override;
    void unbind(uint32_t slot = 0) const override;
    uint32_t getRendererID() const override { return m_RendererID; }
    int getWidth() const override { return m_Width; }
    int getHeight() const override { return m_Height; }
    TextureType getType() const override { return TextureType::Texture2D; }
    
    void bindImage(uint32_t unit, uint32_t access, uint32_t format) const override;
    
    // Bindless
    uint64_t getBindlessHandle() override;
    void makeBindlessResident() override;
    void makeBindlessNonResident() override;
    
    // Fallback Texture Array caching
    int getFallbackLayer(glm::vec2& outUvScale);
    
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
    
    uint64_t m_BindlessHandle = 0;
    bool m_IsResident = false;
    
    int m_FallbackLayer = -1;
    glm::vec2 m_FallbackUvScale = glm::vec2(1.0f);
    
    void init2D(const unsigned char* data, bool generateMipmaps);
};

class TextureCube : public Texture {
public:
    TextureCube(const std::array<std::string, 6>& facePaths, bool generateMipmaps = true);
    TextureCube(int size, const std::array<const unsigned char*, 6>& faceData,
                TextureFormat format = TextureFormat::RGBA8,
                bool generateMipmaps = true);
    ~TextureCube() override;
    
    // Rule of 5
    TextureCube(const TextureCube&) = delete;
    TextureCube& operator=(const TextureCube&) = delete;
    TextureCube(TextureCube&& other) noexcept;
    TextureCube& operator=(TextureCube&& other) noexcept;
    
    // Overrides
    void bind(uint32_t slot = 0) const override;
    void unbind(uint32_t slot = 0) const override;
    uint32_t getRendererID() const override { return m_RendererID; }
    int getWidth() const override { return m_Size; }
    int getHeight() const override { return m_Size; }
    TextureType getType() const override { return TextureType::TextureCube; }
    
    void bindImage(uint32_t unit, uint32_t access, uint32_t format) const override;
    
    // Cube-specific
    void setWrapR(TextureWrap wrap);
    void setFaceData(int face, const unsigned char* data);
    int getSize() const { return m_Size; }

protected:
    uint32_t getTarget() const override;
    
private:
    int m_Size = 0;
    TextureFormat m_Format = TextureFormat::RGBA8;
    void initCube(const std::array<const unsigned char*, 6>& faceData, bool generateMipmaps);
};

class Texture3D : public Texture {
public:
    Texture3D(int width, int height, int depth, const unsigned char* data,
              TextureFormat format = TextureFormat::RGBA8,
              bool generateMipmaps = true);
    ~Texture3D() override;
    
    // Rule of 5
    Texture3D(const Texture3D&) = delete;
    Texture3D& operator=(const Texture3D&) = delete;
    Texture3D(Texture3D&& other) noexcept;
    Texture3D& operator=(Texture3D&& other) noexcept;
    
    // Overrides
    void bind(uint32_t slot = 0) const override;
    void unbind(uint32_t slot = 0) const override;
    uint32_t getRendererID() const override { return m_RendererID; }
    int getWidth() const override { return m_Width; }
    int getHeight() const override { return m_Height; }
    int getDepth() const { return m_Depth; }
    TextureType getType() const override { return TextureType::Texture3D; }
    
    void bindImage(uint32_t unit, uint32_t access, uint32_t format) const override;
    
    // 3D-specific
    void setWrapR(TextureWrap wrap);
    void updateData(const unsigned char* data);
    void updateRegion(int x, int y, int z, int w, int h, int d, const unsigned char* data);
    void setSliceData(int slice, const unsigned char* data);
    
protected:
    uint32_t getTarget() const override;
private:
    int m_Width = 0, m_Height = 0, m_Depth = 0;
    TextureFormat m_Format = TextureFormat::RGBA8;
    void init3D(const unsigned char* data, bool generateMipmaps);
};

} // namespace HuntEngine