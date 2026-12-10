#include "ShaderStorageBuffer.hpp"
#include <glad/glad.h>
#include <algorithm>
#include <cstring>

namespace HuntEngine {

ShaderStorageBuffer::ShaderStorageBuffer(uint32_t size, uint32_t binding)
    : m_Binding(binding)
{
    glGetIntegerv(GL_SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT, &m_Alignment);
    AllocateBuffer(size);
}

ShaderStorageBuffer::~ShaderStorageBuffer()
{
    RetireCurrentBuffer();
    
    // Clean up all retired buffers immediately
    for (auto& rb : m_RetiredBuffers) {
        if (rb.Fence) {
            glClientWaitSync((GLsync)rb.Fence, GL_SYNC_FLUSH_COMMANDS_BIT, GL_TIMEOUT_IGNORED);
            glDeleteSync((GLsync)rb.Fence);
        }
        glDeleteBuffers(1, &rb.ID);
    }
    m_RetiredBuffers.clear();
    
    for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        if (m_Fences[i]) {
            glClientWaitSync((GLsync)m_Fences[i], GL_SYNC_FLUSH_COMMANDS_BIT, GL_TIMEOUT_IGNORED);
            glDeleteSync((GLsync)m_Fences[i]);
            m_Fences[i] = nullptr;
        }
    }
}

void ShaderStorageBuffer::AllocateBuffer(uint32_t capacity)
{
    // Ensure capacity is aligned
    m_Capacity = (capacity + m_Alignment - 1) & ~(m_Alignment - 1);
    uint32_t totalSize = m_Capacity * MAX_FRAMES_IN_FLIGHT;
    
    glGenBuffers(1, &m_RendererID);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, m_RendererID);
    
    GLbitfield flags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
    glBufferStorage(GL_SHADER_STORAGE_BUFFER, totalSize, nullptr, flags);
    
    m_MappedData = glMapBufferRange(GL_SHADER_STORAGE_BUFFER, 0, totalSize, flags);
}

void ShaderStorageBuffer::RetireCurrentBuffer()
{
    if (m_RendererID != 0) {
        GLsync fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        m_RetiredBuffers.push_back({ m_RendererID, fence });
        
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, m_RendererID);
        glUnmapBuffer(GL_SHADER_STORAGE_BUFFER);
        m_RendererID = 0;
        m_MappedData = nullptr;
    }
}

void ShaderStorageBuffer::CleanupRetiredBuffers()
{
    for (auto it = m_RetiredBuffers.begin(); it != m_RetiredBuffers.end(); ) {
        GLenum status = glClientWaitSync((GLsync)it->Fence, 0, 0);
        if (status == GL_ALREADY_SIGNALED || status == GL_CONDITION_SATISFIED) {
            glDeleteBuffers(1, &it->ID);
            glDeleteSync((GLsync)it->Fence);
            it = m_RetiredBuffers.erase(it);
        } else {
            ++it;
        }
    }
}

void ShaderStorageBuffer::NextFrame()
{
    if (m_Fences[m_CurrentFrame]) {
        glDeleteSync((GLsync)m_Fences[m_CurrentFrame]);
    }
    m_Fences[m_CurrentFrame] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);

    m_CurrentFrame = (m_CurrentFrame + 1) % MAX_FRAMES_IN_FLIGHT;

    if (m_Fences[m_CurrentFrame]) {
        glClientWaitSync((GLsync)m_Fences[m_CurrentFrame], GL_SYNC_FLUSH_COMMANDS_BIT, GL_TIMEOUT_IGNORED);
    }
    
    m_CurrentFrameOffset = m_CurrentFrame * m_Capacity;
    
    CleanupRetiredBuffers();
    
    // Shrink logic
    m_FramesSinceResize++;
    if (m_FramesSinceResize >= 600) {
        if (m_HighWatermark > 0 && m_HighWatermark < (m_Capacity / 4)) {
            uint32_t newCapacity = std::max((uint32_t)1024, m_Capacity / 2);
            RetireCurrentBuffer();
            AllocateBuffer(newCapacity);
            m_CurrentFrame = 0;
            m_CurrentFrameOffset = 0;
        }
        m_HighWatermark = 0;
        m_FramesSinceResize = 0;
    }
}

void ShaderStorageBuffer::Bind() const
{
    glBindBufferRange(GL_SHADER_STORAGE_BUFFER, m_Binding, m_RendererID, m_CurrentFrame * m_Capacity, m_Capacity);
}

void ShaderStorageBuffer::BindRangeAbsolute(uint32_t absoluteOffset, uint32_t size) const
{
    glBindBufferRange(GL_SHADER_STORAGE_BUFFER, m_Binding, m_RendererID, absoluteOffset, size);
}

void ShaderStorageBuffer::BindRangeRelative(uint32_t relativeOffset, uint32_t size) const
{
    glBindBufferRange(GL_SHADER_STORAGE_BUFFER, m_Binding, m_RendererID, (m_CurrentFrame * m_Capacity) + relativeOffset, size);
}

void ShaderStorageBuffer::Unbind() const
{
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, m_Binding, 0);
}

void ShaderStorageBuffer::SetData(const void* data, uint32_t size, uint32_t offset)
{
    if (offset + size > m_Capacity)
    {
        // Out of bounds for basic SetData, fallback
        SetDataDynamic(data, size);
        return;
    }
    
    uint8_t* dest = static_cast<uint8_t*>(m_MappedData) + (m_CurrentFrame * m_Capacity) + offset;
    memcpy(dest, data, size);
}

uint32_t ShaderStorageBuffer::SetDataDynamic(const void* data, uint32_t size)
{
    uint32_t alignedSize = (size + m_Alignment - 1) & ~(m_Alignment - 1);
    
    if (m_CurrentFrameOffset + alignedSize > (m_CurrentFrame + 1) * m_Capacity)
    {
        uint32_t oldFrameStartOffset = m_CurrentFrame * m_Capacity;
        uint32_t dataWrittenThisFrame = m_CurrentFrameOffset - oldFrameStartOffset;
        
        uint32_t requiredPerFrame = dataWrittenThisFrame + alignedSize;
        uint32_t newCapacity = std::max(static_cast<uint32_t>(m_Capacity * 1.5f), requiredPerFrame);
        
        // Save current frame's data before retiring the buffer
        std::vector<uint8_t> tempData(dataWrittenThisFrame);
        if (dataWrittenThisFrame > 0) {
            memcpy(tempData.data(), static_cast<uint8_t*>(m_MappedData) + oldFrameStartOffset, dataWrittenThisFrame);
        }
        
        RetireCurrentBuffer();
        AllocateBuffer(newCapacity);
        
        // Reset offset and copy data back to new buffer
        uint32_t newFrameStartOffset = m_CurrentFrame * m_Capacity;
        if (dataWrittenThisFrame > 0) {
            memcpy(static_cast<uint8_t*>(m_MappedData) + newFrameStartOffset, tempData.data(), dataWrittenThisFrame);
        }
        
        m_CurrentFrameOffset = newFrameStartOffset + dataWrittenThisFrame;
    }

    if (data) {
        uint8_t* dest = static_cast<uint8_t*>(m_MappedData) + m_CurrentFrameOffset;
        memcpy(dest, data, size);
    }
    
    uint32_t startOffset = m_CurrentFrameOffset;
    glBindBufferRange(GL_SHADER_STORAGE_BUFFER, m_Binding, m_RendererID, startOffset, size);
    
    m_CurrentFrameOffset += alignedSize;
    m_HighWatermark = std::max(m_HighWatermark, m_CurrentFrameOffset - (m_CurrentFrame * m_Capacity));
    
    return startOffset - (m_CurrentFrame * m_Capacity);
}

std::shared_ptr<ShaderStorageBuffer> ShaderStorageBuffer::Create(uint32_t size, uint32_t binding)
{
    return std::make_shared<ShaderStorageBuffer>(size, binding);
}

} // namespace HuntEngine
