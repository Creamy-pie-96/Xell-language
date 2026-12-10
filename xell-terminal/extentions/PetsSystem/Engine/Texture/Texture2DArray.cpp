#include "Texture2DArray.hpp"
#include <glad/glad.h>
#include <iostream>
#include <stdexcept>
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include <stb_image_resize2.h>
#include "TextureLoader.hpp"

// We must declare HuntToGLDataFormat and HuntToGLTextureFormat. 
// Since they are in Texture.cpp but not exported, let's redeclare locally or expose them.
// A better way is to move them to Texture.hpp or just re-implement here.
namespace HuntEngine {

static GLenum HuntToGLTextureFormat(TextureFormat format) {
    switch (format) {
        case TextureFormat::RGB8:  return GL_RGB8;
        case TextureFormat::RGBA8: return GL_RGBA8;
        case TextureFormat::SRGB:  return GL_SRGB8;
        case TextureFormat::SRGBA: return GL_SRGB8_ALPHA8;
        case TextureFormat::Depth: return GL_DEPTH_COMPONENT32F;
        default: return GL_RGBA8;
    }
}

static GLenum HuntToGLDataFormat(TextureFormat format) {
    switch (format) {
        case TextureFormat::RGB8:
        case TextureFormat::SRGB:  return GL_RGB;
        case TextureFormat::RGBA8:
        case TextureFormat::SRGBA: return GL_RGBA;
        case TextureFormat::Depth: return GL_DEPTH_COMPONENT;
        default: return GL_RGBA;
    }
}

Texture2DArray::Texture2DArray(int width, int height, int maxLayers, TextureFormat format)
    : m_Width(width), m_Height(height), m_MaxLayers(maxLayers), m_Format(format)
{
    glCreateTextures(GL_TEXTURE_2D_ARRAY, 1, &m_RendererID);
    
    glTextureStorage3D(m_RendererID, 1, HuntToGLTextureFormat(format), width, height, maxLayers);
    
    setParameter(getTarget(), GL_TEXTURE_WRAP_S, static_cast<int32_t>(GL_REPEAT));
    setParameter(getTarget(), GL_TEXTURE_WRAP_T, static_cast<int32_t>(GL_REPEAT));
    glTextureParameteri(m_RendererID, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(m_RendererID, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
}

uint32_t Texture2DArray::getTarget() const {
    return GL_TEXTURE_2D_ARRAY;
}

Texture2DArray::~Texture2DArray() {
    if (m_RendererID) {
        glDeleteTextures(1, &m_RendererID);
    }
}

void Texture2DArray::bind(uint32_t slot) const {
    glBindTextureUnit(slot, m_RendererID);
}

void Texture2DArray::unbind(uint32_t slot) const {
    glBindTextureUnit(slot, 0);
}

void Texture2DArray::bindImage(uint32_t unit, uint32_t access, uint32_t format) const {
    glBindImageTexture(unit, m_RendererID, 0, GL_TRUE, 0, access, format);
}

int Texture2DArray::addTexture(const std::string& filepath, glm::vec2& uvScale) {
    auto imgData = TextureLoader::LoadTexture(filepath, true);
    if (!imgData.data.empty()) {
        int layer = addTexture(imgData.width, imgData.height, imgData.data.data(), uvScale);
        TextureLoader::FreeImageData(imgData);
        return layer;
    }
    return -1;
}

int Texture2DArray::addTexture(int width, int height, const unsigned char* data, glm::vec2& uvScale) {
    if (m_CurrentLayer >= m_MaxLayers) {
        std::cerr << "Texture2DArray is full! Cannot add more textures." << std::endl;
        return -1;
    }

    int layer = m_CurrentLayer++;
    
    if (width == m_Width && height == m_Height) {
        glTextureSubImage3D(m_RendererID, 0, 0, 0, layer, width, height, 1, 
                            HuntToGLDataFormat(m_Format), GL_UNSIGNED_BYTE, data);
        uvScale = glm::vec2(1.0f);
    } else {
        // Create a temporary texture
        GLuint tempTex;
        glCreateTextures(GL_TEXTURE_2D, 1, &tempTex);
        glTextureStorage2D(tempTex, 1, HuntToGLTextureFormat(m_Format), width, height);
        glTextureSubImage2D(tempTex, 0, 0, 0, width, height, HuntToGLDataFormat(m_Format), GL_UNSIGNED_BYTE, data);
        
        layer = addTextureFromGLTexture(tempTex, width, height, uvScale);
        
        glDeleteTextures(1, &tempTex);
        
        // Since addTextureFromGLTexture advanced the layer, we revert the manual increment above
        m_CurrentLayer = layer + 1; // It's already handled inside
        return layer;
    }
    
    return layer;
}

int Texture2DArray::addTextureFromGLTexture(uint32_t srcTexID, int srcWidth, int srcHeight, glm::vec2& uvScale) {
    if (m_CurrentLayer >= m_MaxLayers) {
        std::cerr << "Texture2DArray is full! Cannot add more textures." << std::endl;
        return -1;
    }

    int layer = m_CurrentLayer++;
    
    float aspectSrc = (float)srcWidth / srcHeight;
    float aspectDst = (float)m_Width / m_Height;
    
    int targetW = m_Width;
    int targetH = m_Height;
    
    if (aspectSrc > aspectDst) {
        targetH = (int)(m_Width / aspectSrc);
    } else {
        targetW = (int)(m_Height * aspectSrc);
    }
    
    uvScale = glm::vec2((float)targetW / m_Width, (float)targetH / m_Height);
    
    GLuint fboRead, fboDraw;
    glCreateFramebuffers(1, &fboRead);
    glCreateFramebuffers(1, &fboDraw);
    
    glNamedFramebufferTexture(fboRead, GL_COLOR_ATTACHMENT0, srcTexID, 0);
    glNamedFramebufferTextureLayer(fboDraw, GL_COLOR_ATTACHMENT0, m_RendererID, 0, layer);
    
    glBlitNamedFramebuffer(fboRead, fboDraw,
                           0, 0, srcWidth, srcHeight,
                           0, 0, targetW, targetH,
                           GL_COLOR_BUFFER_BIT, GL_LINEAR);
                           
    glDeleteFramebuffers(1, &fboRead);
    glDeleteFramebuffers(1, &fboDraw);
    
    return layer;
}

static std::unique_ptr<Texture2DArray> s_GlobalFallbackArray;

Texture2DArray* Texture2DArray::GetGlobalFallbackArray() {
    return s_GlobalFallbackArray.get();
}

void Texture2DArray::InitGlobalFallbackArray(int size, int layers) {
    if (!s_GlobalFallbackArray) {
        s_GlobalFallbackArray = std::make_unique<Texture2DArray>(size, size, layers, TextureFormat::RGBA8);
    }
}

void Texture2DArray::ShutdownGlobalFallbackArray() {
    s_GlobalFallbackArray.reset();
}

}
