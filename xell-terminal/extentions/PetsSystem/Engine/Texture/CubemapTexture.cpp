#include "CubemapTexture.hpp"
#include <glad/glad.h>
#include <stb_image.h>
#include <iostream>
#include <utility>

namespace HuntEngine {

CubemapTexture::CubemapTexture(const std::vector<std::string>& faces)
{
    glGenTextures(1, &m_RendererID);
    glBindTexture(GL_TEXTURE_CUBE_MAP, m_RendererID);

    int width, height, nrChannels;
    stbi_set_flip_vertically_on_load(false); // Cubemaps usually aren't flipped

    for (unsigned int i = 0; i < faces.size(); i++)
    {
        unsigned char* data = stbi_load(faces[i].c_str(), &width, &height, &nrChannels, 0);
        if (data)
        {
            GLenum format = GL_RGB;
            if (nrChannels == 1)
                format = GL_RED;
            else if (nrChannels == 3)
                format = GL_RGB;
            else if (nrChannels == 4)
                format = GL_RGBA;

            glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, 
                         0, format, width, height, 0, format, GL_UNSIGNED_BYTE, data);
            stbi_image_free(data);
        }
        else
        {
            std::cerr << "Cubemap texture failed to load at path: " << faces[i] << std::endl;
            stbi_image_free(data);
            
            // Error handling: if a face fails, throw runtime error
            throw std::runtime_error("Failed to load cubemap face: " + faces[i]);
        }
    }
    
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
}

CubemapTexture::~CubemapTexture()
{
    if (m_RendererID) glDeleteTextures(1, &m_RendererID);
}

CubemapTexture::CubemapTexture(CubemapTexture&& other) noexcept
    : m_RendererID(other.m_RendererID)
{
    other.m_RendererID = 0;
}

CubemapTexture& CubemapTexture::operator=(CubemapTexture&& other) noexcept
{
    if (this != &other)
    {
        if (m_RendererID) glDeleteTextures(1, &m_RendererID);
        m_RendererID = other.m_RendererID;
        other.m_RendererID = 0;
    }
    return *this;
}

void CubemapTexture::Bind(uint32_t slot) const
{
    glActiveTexture(GL_TEXTURE0 + slot);
    glBindTexture(GL_TEXTURE_CUBE_MAP, m_RendererID);
}

void CubemapTexture::Unbind() const
{
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
}

std::shared_ptr<CubemapTexture> CubemapTexture::Create(const std::vector<std::string>& faces)
{
    return std::make_shared<CubemapTexture>(faces);
}

} // namespace HuntEngine
