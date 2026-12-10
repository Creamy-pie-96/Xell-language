#include "Buffer.hpp"
#include <glad/glad.h>
#include <SDL3/SDL_video.h>
#include <utility>
#define g_IsContextActive (SDL_GL_GetCurrentContext() != nullptr)

namespace HuntEngine {

// --- VertexBuffer ---

VertexBuffer::VertexBuffer(const void* vertices, uint32_t size)
{
    glCreateBuffers(1, &m_RendererID);
    glNamedBufferData(m_RendererID, size, vertices, GL_STATIC_DRAW);
}

VertexBuffer::~VertexBuffer()
{
    if (g_IsContextActive && m_RendererID) glDeleteBuffers(1, &m_RendererID);
}

VertexBuffer::VertexBuffer(VertexBuffer&& other) noexcept
    : m_RendererID(other.m_RendererID), m_Layout(std::move(other.m_Layout))
{
    other.m_RendererID = 0;
}

VertexBuffer& VertexBuffer::operator=(VertexBuffer&& other) noexcept
{
    if (this != &other)
    {
        if (g_IsContextActive && m_RendererID) glDeleteBuffers(1, &m_RendererID);
        m_RendererID = other.m_RendererID;
        m_Layout = std::move(other.m_Layout);
        other.m_RendererID = 0;
    }
    return *this;
}

void VertexBuffer::Bind() const
{
    glBindBuffer(GL_ARRAY_BUFFER, m_RendererID);
}

void VertexBuffer::Unbind() const
{
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

std::shared_ptr<VertexBuffer> VertexBuffer::Create(const void* vertices, uint32_t size)
{
    return std::make_shared<VertexBuffer>(vertices, size);
}

VertexBuffer::VertexBuffer(uint32_t size)
{
    glCreateBuffers(1, &m_RendererID);
    glNamedBufferData(m_RendererID, size, nullptr, GL_DYNAMIC_DRAW);
}

void VertexBuffer::SetData(const void* data, uint32_t size)
{
    glNamedBufferSubData(m_RendererID, 0, size, data);
}

void VertexBuffer::SetDataDynamic(const void* data, uint32_t size)
{
    // Buffer orphaning + upload
    glNamedBufferData(m_RendererID, size, data, GL_DYNAMIC_DRAW);
}

std::shared_ptr<VertexBuffer> VertexBuffer::Create(uint32_t size)
{
    return std::make_shared<VertexBuffer>(size);
}

// --- IndexBuffer ---

IndexBuffer::IndexBuffer(const uint32_t* indices, uint32_t count)
    : m_Count(count)
{
    glCreateBuffers(1, &m_RendererID);
    // GL_ELEMENT_ARRAY_BUFFER is not strictly necessary for glNamedBufferData
    glNamedBufferData(m_RendererID, count * sizeof(uint32_t), indices, GL_STATIC_DRAW);
}

IndexBuffer::~IndexBuffer()
{
    if (g_IsContextActive && m_RendererID) glDeleteBuffers(1, &m_RendererID);
}

IndexBuffer::IndexBuffer(IndexBuffer&& other) noexcept
    : m_RendererID(other.m_RendererID), m_Count(other.m_Count)
{
    other.m_RendererID = 0;
    other.m_Count = 0;
}

IndexBuffer& IndexBuffer::operator=(IndexBuffer&& other) noexcept
{
    if (this != &other)
    {
        if (g_IsContextActive && m_RendererID) glDeleteBuffers(1, &m_RendererID);
        m_RendererID = other.m_RendererID;
        m_Count = other.m_Count;
        other.m_RendererID = 0;
        other.m_Count = 0;
    }
    return *this;
}

void IndexBuffer::Bind() const
{
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_RendererID);
}

void IndexBuffer::Unbind() const
{
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
}

std::shared_ptr<IndexBuffer> IndexBuffer::Create(const uint32_t* indices, uint32_t count)
{
    return std::make_shared<IndexBuffer>(indices, count);
}

} // namespace HuntEngine
