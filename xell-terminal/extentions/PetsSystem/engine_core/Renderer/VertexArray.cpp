#include "VertexArray.hpp"
#include <glad/glad.h>
#include <SDL3/SDL_video.h>
#define g_IsContextActive (SDL_GL_GetCurrentContext() != nullptr)
#include <iostream>

namespace HuntEngine {

static GLenum ShaderDataTypeToOpenGLBaseType(ShaderDataType type)
{
    switch (type)
    {
        case ShaderDataType::Float:    return GL_FLOAT;
        case ShaderDataType::Float2:   return GL_FLOAT;
        case ShaderDataType::Float3:   return GL_FLOAT;
        case ShaderDataType::Float4:   return GL_FLOAT;
        case ShaderDataType::Mat3:     return GL_FLOAT;
        case ShaderDataType::Mat4:     return GL_FLOAT;
        case ShaderDataType::Int:      return GL_INT;
        case ShaderDataType::Int2:     return GL_INT;
        case ShaderDataType::Int3:     return GL_INT;
        case ShaderDataType::Int4:     return GL_INT;
        case ShaderDataType::Bool:     return GL_BOOL;
        case ShaderDataType::None:     return 0;
    }
    return 0;
}

VertexArray::VertexArray()
{
    glCreateVertexArrays(1, &m_RendererID);
}

VertexArray::~VertexArray()
{
    if (g_IsContextActive && m_RendererID) glDeleteVertexArrays(1, &m_RendererID);
}

VertexArray::VertexArray(VertexArray&& other) noexcept
    : m_RendererID(other.m_RendererID), 
      m_VertexBufferIndex(other.m_VertexBufferIndex),
      m_VertexBuffers(std::move(other.m_VertexBuffers)),
      m_IndexBuffer(std::move(other.m_IndexBuffer))
{
    other.m_RendererID = 0;
}

VertexArray& VertexArray::operator=(VertexArray&& other) noexcept
{
    if (this != &other)
    {
        if (g_IsContextActive && m_RendererID) glDeleteVertexArrays(1, &m_RendererID);
        m_RendererID = other.m_RendererID;
        m_VertexBufferIndex = other.m_VertexBufferIndex;
        m_VertexBuffers = std::move(other.m_VertexBuffers);
        m_IndexBuffer = std::move(other.m_IndexBuffer);
        other.m_RendererID = 0;
    }
    return *this;
}

void VertexArray::Bind() const
{
    glBindVertexArray(m_RendererID);
}

void VertexArray::Unbind() const
{
    glBindVertexArray(0);
}

void VertexArray::AddVertexBuffer(const std::shared_ptr<VertexBuffer>& vertexBuffer)
{
    if (vertexBuffer->GetLayout().GetElements().empty())
    {
        std::cerr << "Vertex Buffer has no layout!" << std::endl;
        return;
    }

    // Modern OpenGL 4.5+ DSA setup for vertex arrays
    uint32_t bindingIndex = m_VertexBuffers.size();
    glVertexArrayVertexBuffer(m_RendererID, bindingIndex, vertexBuffer->GetRendererID(), 0, vertexBuffer->GetLayout().GetStride());

    const auto& layout = vertexBuffer->GetLayout();
    
    // Check if any element in the layout is instanced
    bool isInstanced = false;
    for (const auto& element : layout) {
        if (element.Instanced) {
            isInstanced = true;
            break;
        }
    }
    
    if (isInstanced) {
        glVertexArrayBindingDivisor(m_RendererID, bindingIndex, 1);
    }
    for (const auto& element : layout)
    {
        switch (element.Type)
        {
            case ShaderDataType::Float:
            case ShaderDataType::Float2:
            case ShaderDataType::Float3:
            case ShaderDataType::Float4:
            {
                glEnableVertexArrayAttrib(m_RendererID, m_VertexBufferIndex);
                glVertexArrayAttribFormat(m_RendererID, m_VertexBufferIndex,
                    element.GetComponentCount(),
                    ShaderDataTypeToOpenGLBaseType(element.Type),
                    element.Normalized ? GL_TRUE : GL_FALSE,
                    element.Offset);
                glVertexArrayAttribBinding(m_RendererID, m_VertexBufferIndex, bindingIndex);
                m_VertexBufferIndex++;
                break;
            }
            case ShaderDataType::Int:
            case ShaderDataType::Int2:
            case ShaderDataType::Int3:
            case ShaderDataType::Int4:
            case ShaderDataType::Bool:
            {
                glEnableVertexArrayAttrib(m_RendererID, m_VertexBufferIndex);
                glVertexArrayAttribIFormat(m_RendererID, m_VertexBufferIndex,
                    element.GetComponentCount(),
                    ShaderDataTypeToOpenGLBaseType(element.Type),
                    element.Offset);
                glVertexArrayAttribBinding(m_RendererID, m_VertexBufferIndex, bindingIndex);
                m_VertexBufferIndex++;
                break;
            }
            case ShaderDataType::Mat3:
            case ShaderDataType::Mat4:
            {
                uint8_t count = element.GetComponentCount();
                for (uint8_t i = 0; i < count; i++)
                {
                    glEnableVertexArrayAttrib(m_RendererID, m_VertexBufferIndex);
                    glVertexArrayAttribFormat(m_RendererID, m_VertexBufferIndex,
                        count,
                        ShaderDataTypeToOpenGLBaseType(element.Type),
                        element.Normalized ? GL_TRUE : GL_FALSE,
                        element.Offset + sizeof(float) * count * i);
                    glVertexArrayAttribBinding(m_RendererID, m_VertexBufferIndex, bindingIndex);
                    m_VertexBufferIndex++;
                }
                break;
            }
            default:
                std::cerr << "Unknown ShaderDataType!" << std::endl;
                break;
        }
    }

    m_VertexBuffers.push_back(vertexBuffer);
}

void VertexArray::SetIndexBuffer(const std::shared_ptr<IndexBuffer>& indexBuffer)
{
    glVertexArrayElementBuffer(m_RendererID, indexBuffer->GetRendererID());
    m_IndexBuffer = indexBuffer;
}

std::shared_ptr<VertexArray> VertexArray::Create()
{
    return std::make_shared<VertexArray>();
}

} // namespace HuntEngine
