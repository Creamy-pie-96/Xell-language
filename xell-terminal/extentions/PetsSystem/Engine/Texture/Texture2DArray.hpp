#pragma once

#include "Texture.hpp"
#include <vector>
#include <string>

namespace HuntEngine {

class Texture2DArray : public Texture {
public:
    Texture2DArray(int width, int height, int maxLayers, TextureFormat format = TextureFormat::RGBA8);
    ~Texture2DArray() override;

    void bind(uint32_t slot = 0) const override;
    void unbind(uint32_t slot = 0) const override;
    uint32_t getRendererID() const override { return m_RendererID; }
    int getWidth() const override { return m_Width; }
    int getHeight() const override { return m_Height; }
    TextureType getType() const override { return TextureType::Texture2DArray; }
    
    void bindImage(uint32_t unit, uint32_t access, uint32_t format) const override;
    uint64_t getBindlessHandle() override { return 0; }
    void makeBindlessResident() override {}
    void makeBindlessNonResident() override {}

    // Add a texture. Returns the layer index, and populates uvScale with the scaling needed if padded.
    int addTexture(const std::string& filepath, glm::vec2& uvScale);
    int addTexture(int width, int height, const unsigned char* data, glm::vec2& uvScale);
    int addTextureFromGLTexture(uint32_t srcTexID, int srcWidth, int srcHeight, glm::vec2& uvScale);

    static Texture2DArray* GetGlobalFallbackArray();
    static void InitGlobalFallbackArray(int size = 1024, int layers = 256);
    static void ShutdownGlobalFallbackArray();

protected:
    uint32_t getTarget() const override;

private:
    int m_Width;
    int m_Height;
    int m_MaxLayers;
    int m_CurrentLayer = 0;
    TextureFormat m_Format;
};

}
