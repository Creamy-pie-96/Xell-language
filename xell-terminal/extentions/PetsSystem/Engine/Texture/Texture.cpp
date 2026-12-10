#include "Texture.hpp"
#include "TextureLoader.hpp"
#include <glad/glad.h>
#include <iostream>
#include "Renderer/Renderer.hpp"
#include <stdexcept>
#include <cmath>
#include <algorithm>
#include "Texture2DArray.hpp"

// Manual bindless texture definitions if glad doesn't have them
#include <GLFW/glfw3.h>
#ifndef GL_ARB_bindless_texture
#define GL_ARB_bindless_texture 1
typedef uint64_t GLuint64;
typedef GLuint64 (APIENTRYP PFNGLGETTEXTUREHANDLEARBPROC) (GLuint texture);
typedef void (APIENTRYP PFNGLMAKETEXTUREHANDLERESIDENTARBPROC) (GLuint64 handle);
typedef void (APIENTRYP PFNGLMAKETEXTUREHANDLENONRESIDENTARBPROC) (GLuint64 handle);
#endif

// We need to fetch these pointers manually since glad didn't
static PFNGLGETTEXTUREHANDLEARBPROC glGetTextureHandleARB = nullptr;
static PFNGLMAKETEXTUREHANDLERESIDENTARBPROC glMakeTextureHandleResidentARB = nullptr;
static PFNGLMAKETEXTUREHANDLENONRESIDENTARBPROC glMakeTextureHandleNonResidentARB = nullptr;
static bool s_BindlessProcsLoaded = false;
static bool GLAD_GL_ARB_bindless_texture = false;

static void LoadBindlessProcs() {
    if (s_BindlessProcsLoaded) return;
    glGetTextureHandleARB = (PFNGLGETTEXTUREHANDLEARBPROC)glfwGetProcAddress("glGetTextureHandleARB");
    glMakeTextureHandleResidentARB = (PFNGLMAKETEXTUREHANDLERESIDENTARBPROC)glfwGetProcAddress("glMakeTextureHandleResidentARB");
    glMakeTextureHandleNonResidentARB = (PFNGLMAKETEXTUREHANDLENONRESIDENTARBPROC)glfwGetProcAddress("glMakeTextureHandleNonResidentARB");
    
    if (glGetTextureHandleARB && glMakeTextureHandleResidentARB && glMakeTextureHandleNonResidentARB) {
        GLAD_GL_ARB_bindless_texture = true;
    }
    s_BindlessProcsLoaded = true;
}


namespace HuntEngine {

// Helpers
static GLenum HuntToGLTextureFilter(TextureFilter filter) {
    switch (filter) {
        case TextureFilter::Nearest:              return GL_NEAREST;
        case TextureFilter::Linear:               return GL_LINEAR;
        case TextureFilter::NearestMipmapNearest: return GL_NEAREST_MIPMAP_NEAREST;
        case TextureFilter::LinearMipmapNearest:  return GL_LINEAR_MIPMAP_NEAREST;
        case TextureFilter::NearestMipmapLinear:  return GL_NEAREST_MIPMAP_LINEAR;
        case TextureFilter::LinearMipmapLinear:   return GL_LINEAR_MIPMAP_LINEAR;
    }
    return GL_LINEAR;
}

static GLenum HuntToGLTextureWrap(TextureWrap wrap) {
    switch (wrap) {
        case TextureWrap::Repeat:         return GL_REPEAT;
        case TextureWrap::ClampToEdge:    return GL_CLAMP_TO_EDGE;
        case TextureWrap::ClampToBorder:  return GL_CLAMP_TO_BORDER;
        case TextureWrap::MirroredRepeat: return GL_MIRRORED_REPEAT;
    }
    return GL_REPEAT;
}

static GLenum HuntToGLTextureFormat(TextureFormat format) {
    switch (format) {
        case TextureFormat::RGB8:         return GL_RGB8;
        case TextureFormat::RGBA8:        return GL_RGBA8;
        case TextureFormat::RGBA16F:      return GL_RGBA16F;
        case TextureFormat::SRGB:         return GL_SRGB;
        case TextureFormat::SRGBA:        return GL_SRGB8_ALPHA8;
        case TextureFormat::Depth:        return GL_DEPTH_COMPONENT;
        case TextureFormat::DepthStencil: return GL_DEPTH_STENCIL;
    }
    return GL_RGBA8;
}

static GLenum HuntToGLDataFormat(TextureFormat format) {
    switch (format) {
        case TextureFormat::RGB8:
        case TextureFormat::SRGB:         return GL_RGB;
        case TextureFormat::RGBA8:
        case TextureFormat::RGBA16F:
        case TextureFormat::SRGBA:        return GL_RGBA;
        case TextureFormat::Depth:        return GL_DEPTH_COMPONENT;
        case TextureFormat::DepthStencil: return GL_DEPTH_STENCIL;
    }
    return GL_RGBA;
}

// ---- Texture Base ----
void Texture::setMinFilter(TextureFilter filter) {
    setParameter(getTarget(), GL_TEXTURE_MIN_FILTER, static_cast<int32_t>(HuntToGLTextureFilter(filter)));
}

void Texture::setMagFilter(TextureFilter filter) {
    setParameter(getTarget(), GL_TEXTURE_MAG_FILTER, static_cast<int32_t>(HuntToGLTextureFilter(filter)));
}

void Texture::setWrapS(TextureWrap wrap) {
    setParameter(getTarget(), GL_TEXTURE_WRAP_S, static_cast<int32_t>(HuntToGLTextureWrap(wrap)));
}

void Texture::setWrapT(TextureWrap wrap) {
    setParameter(getTarget(), GL_TEXTURE_WRAP_T, static_cast<int32_t>(HuntToGLTextureWrap(wrap)));
}

void Texture::setAnisotropy(float level) {
    setParameter(getTarget(), GL_TEXTURE_MAX_ANISOTROPY, level);
}

void Texture::generateMipmaps() {
    if (m_RendererID) {
        glGenerateTextureMipmap(m_RendererID);
        m_HasMipmaps = true;
    }
}

void Texture::setParameter(uint32_t target, uint32_t pname, int32_t value) const {
    glTextureParameteri(m_RendererID, pname, value);
}

void Texture::setParameter(uint32_t target, uint32_t pname, float value) const {
    glTextureParameterf(m_RendererID, pname, value);
}

// ---- Texture2D ----
Texture2D::Texture2D(const std::string& filepath, bool generateMipmaps)
{
    ImageData img = TextureLoader::LoadTexture(filepath, true);
    if (!img.isLoaded()) {
        throw std::runtime_error("Failed to load texture: " + filepath);
    }
    
    m_Width = img.width;
    m_Height = img.height;
    
    if (img.channels == 4) {
        m_Format = TextureFormat::RGBA8;
    } else if (img.channels == 3) {
        m_Format = TextureFormat::RGB8;
    } else {
        m_Format = TextureFormat::RGBA8; // Fallback
    }

    init2D(img.data.data(), generateMipmaps);
    TextureLoader::FreeImageData(img);
}

Texture2D::Texture2D(int width, int height, const unsigned char* data, TextureFormat format, bool generateMipmaps)
    : m_Width(width), m_Height(height), m_Format(format)
{
    init2D(data, generateMipmaps);
}

Texture2D::Texture2D(int width, int height, TextureFormat format)
    : m_Width(width), m_Height(height), m_Format(format)
{
    init2D(nullptr, false);
}

Texture2D::~Texture2D()
{
    if (g_IsContextActive && m_RendererID) glDeleteTextures(1, &m_RendererID);
}

Texture2D::Texture2D(Texture2D&& other) noexcept
{
    m_RendererID = other.m_RendererID;
    m_Width = other.m_Width;
    m_Height = other.m_Height;
    m_Format = other.m_Format;
    m_HasMipmaps = other.m_HasMipmaps;
    other.m_RendererID = 0;
}

Texture2D& Texture2D::operator=(Texture2D&& other) noexcept
{
    if (this != &other) {
        if (g_IsContextActive && m_RendererID) glDeleteTextures(1, &m_RendererID);
        m_RendererID = other.m_RendererID;
        m_Width = other.m_Width;
        m_Height = other.m_Height;
        m_Format = other.m_Format;
        m_HasMipmaps = other.m_HasMipmaps;
        other.m_RendererID = 0;
    }
    return *this;
}

void Texture2D::init2D(const unsigned char* data, bool generateMipmaps)
{
    glCreateTextures(GL_TEXTURE_2D, 1, &m_RendererID);
    
    uint32_t levels = generateMipmaps ? 1 + std::floor(std::log2(std::max(m_Width, m_Height))) : 1;
    glTextureStorage2D(m_RendererID, levels, HuntToGLTextureFormat(m_Format), m_Width, m_Height);
    
    setWrapS(TextureWrap::Repeat);
    setWrapT(TextureWrap::Repeat);
    setMinFilter(generateMipmaps ? TextureFilter::LinearMipmapLinear : TextureFilter::Linear);
    setMagFilter(TextureFilter::Linear);

    if (data) {
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTextureSubImage2D(m_RendererID, 0, 0, 0, m_Width, m_Height, HuntToGLDataFormat(m_Format), GL_UNSIGNED_BYTE, data);
        if (generateMipmaps) {
            this->generateMipmaps();
        }
    }
}

void Texture2D::bind(uint32_t slot) const
{
    glBindTextureUnit(slot, m_RendererID);
}

void Texture2D::unbind(uint32_t slot) const
{
    glBindTextureUnit(slot, 0); 
}

void Texture2D::resize(int width, int height)
{
    if (g_IsContextActive && m_RendererID) glDeleteTextures(1, &m_RendererID);
    m_Width = width;
    m_Height = height;
    init2D(nullptr, false);
}

void Texture2D::updateData(const unsigned char* data)
{
    updateRegion(0, 0, m_Width, m_Height, data);
}

void Texture2D::updateRegion(int x, int y, int width, int height, const unsigned char* data)
{
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTextureSubImage2D(m_RendererID, 0, x, y, width, height, HuntToGLDataFormat(m_Format), GL_UNSIGNED_BYTE, data);
}

uint32_t Texture2D::getTarget() const
{
    return GL_TEXTURE_2D;
}

void Texture2D::bindImage(uint32_t unit, uint32_t access, uint32_t format) const {
    glBindImageTexture(unit, m_RendererID, 0, GL_FALSE, 0, access, format);
}

uint64_t Texture2D::getBindlessHandle() {
    LoadBindlessProcs();
    if (m_BindlessHandle == 0 && GLAD_GL_ARB_bindless_texture) {
        m_BindlessHandle = glGetTextureHandleARB(m_RendererID);
    }
    return m_BindlessHandle;
}

void Texture2D::makeBindlessResident() {
    LoadBindlessProcs();
    if (!m_IsResident && m_BindlessHandle != 0 && GLAD_GL_ARB_bindless_texture) {
        glMakeTextureHandleResidentARB(m_BindlessHandle);
        m_IsResident = true;
    }
}

void Texture2D::makeBindlessNonResident() {
    LoadBindlessProcs();
    if (m_IsResident && m_BindlessHandle != 0 && GLAD_GL_ARB_bindless_texture) {
        glMakeTextureHandleNonResidentARB(m_BindlessHandle);
        m_IsResident = false;
    }
}

int Texture2D::getFallbackLayer(glm::vec2& outUvScale) {
    if (m_FallbackLayer < 0) {
        Texture2DArray* fallbackArray = Texture2DArray::GetGlobalFallbackArray();
        if (fallbackArray) {
            m_FallbackLayer = fallbackArray->addTextureFromGLTexture(m_RendererID, m_Width, m_Height, m_FallbackUvScale);
        }
    }
    outUvScale = m_FallbackUvScale;
    return m_FallbackLayer;
}


// ----------------- TextureCube stubs -------------------
TextureCube::TextureCube(const std::array<std::string, 6>& facePaths, bool generateMipmaps) {}
TextureCube::TextureCube(int size, const std::array<const unsigned char*, 6>& faceData, TextureFormat format, bool generateMipmaps) {}
TextureCube::~TextureCube() { if (g_IsContextActive && m_RendererID) glDeleteTextures(1, &m_RendererID); }
TextureCube::TextureCube(TextureCube&& other) noexcept { m_RendererID = other.m_RendererID; other.m_RendererID = 0; }
TextureCube& TextureCube::operator=(TextureCube&& other) noexcept { return *this; }
void TextureCube::bind(uint32_t slot) const {}
void TextureCube::unbind(uint32_t slot) const {}
void TextureCube::bindImage(uint32_t unit, uint32_t access, uint32_t format) const {}
void TextureCube::setWrapR(TextureWrap wrap) {}
void TextureCube::setFaceData(int face, const unsigned char* data) {}
uint32_t TextureCube::getTarget() const { return GL_TEXTURE_CUBE_MAP; }
void TextureCube::initCube(const std::array<const unsigned char*, 6>& faceData, bool generateMipmaps) {}

// ----------------- Texture3D Implementation -------------------
Texture3D::Texture3D(int width, int height, int depth, const unsigned char* data, TextureFormat format, bool generateMipmaps)
    : m_Width(width), m_Height(height), m_Depth(depth), m_Format(format)
{
    init3D(data, generateMipmaps);
}

Texture3D::~Texture3D() { if (g_IsContextActive && m_RendererID) glDeleteTextures(1, &m_RendererID); }

Texture3D::Texture3D(Texture3D&& other) noexcept { 
    m_RendererID = other.m_RendererID; 
    m_Width = other.m_Width;
    m_Height = other.m_Height;
    m_Depth = other.m_Depth;
    m_Format = other.m_Format;
    m_HasMipmaps = other.m_HasMipmaps;
    other.m_RendererID = 0; 
}

Texture3D& Texture3D::operator=(Texture3D&& other) noexcept { 
    if (this != &other) {
        if (g_IsContextActive && m_RendererID) glDeleteTextures(1, &m_RendererID);
        m_RendererID = other.m_RendererID; 
        m_Width = other.m_Width;
        m_Height = other.m_Height;
        m_Depth = other.m_Depth;
        m_Format = other.m_Format;
        m_HasMipmaps = other.m_HasMipmaps;
        other.m_RendererID = 0;
    }
    return *this; 
}

void Texture3D::bind(uint32_t slot) const {
    glBindTextureUnit(slot, m_RendererID);
}

void Texture3D::unbind(uint32_t slot) const {
    glBindTextureUnit(slot, 0);
}

void Texture3D::bindImage(uint32_t unit, uint32_t access, uint32_t format) const {
    glBindImageTexture(unit, m_RendererID, 0, GL_TRUE, 0, access, format);
}

void Texture3D::setWrapR(TextureWrap wrap) {
    setParameter(getTarget(), GL_TEXTURE_WRAP_R, static_cast<int32_t>(HuntToGLTextureWrap(wrap)));
}

void Texture3D::updateData(const unsigned char* data) {
    updateRegion(0, 0, 0, m_Width, m_Height, m_Depth, data);
}

void Texture3D::updateRegion(int x, int y, int z, int w, int h, int d, const unsigned char* data) {
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTextureSubImage3D(m_RendererID, 0, x, y, z, w, h, d, HuntToGLDataFormat(m_Format), GL_UNSIGNED_BYTE, data);
}

void Texture3D::setSliceData(int slice, const unsigned char* data) {
    updateRegion(0, 0, slice, m_Width, m_Height, 1, data);
}

uint32_t Texture3D::getTarget() const { return GL_TEXTURE_3D; }

void Texture3D::init3D(const unsigned char* data, bool generateMipmaps) {
    glCreateTextures(GL_TEXTURE_3D, 1, &m_RendererID);
    
    uint32_t levels = generateMipmaps ? 1 + std::floor(std::log2(std::max(std::max(m_Width, m_Height), m_Depth))) : 1;
    glTextureStorage3D(m_RendererID, levels, HuntToGLTextureFormat(m_Format), m_Width, m_Height, m_Depth);
    
    setWrapS(TextureWrap::Repeat);
    setWrapT(TextureWrap::Repeat);
    setWrapR(TextureWrap::Repeat);
    setMinFilter(generateMipmaps ? TextureFilter::LinearMipmapLinear : TextureFilter::Linear);
    setMagFilter(TextureFilter::Linear);

    if (data) {
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTextureSubImage3D(m_RendererID, 0, 0, 0, 0, m_Width, m_Height, m_Depth, HuntToGLDataFormat(m_Format), GL_UNSIGNED_BYTE, data);
        if (generateMipmaps) {
            this->generateMipmaps();
        }
    }
}

} // namespace HuntEngine
