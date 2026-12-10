#include "UniformBuffer.hpp"
#include <glad/glad.h>

namespace HuntEngine {

UniformBuffer::UniformBuffer(uint32_t size, uint32_t binding) {
    glGenBuffers(1, &m_RendererID);
    glBindBuffer(GL_UNIFORM_BUFFER, m_RendererID);
    glBufferData(GL_UNIFORM_BUFFER, size, nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, binding, m_RendererID);
}

UniformBuffer::~UniformBuffer() {
    glDeleteBuffers(1, &m_RendererID);
}

void UniformBuffer::SetData(const void* data, uint32_t size, uint32_t offset) {
    glBindBuffer(GL_UNIFORM_BUFFER, m_RendererID);
    glBufferSubData(GL_UNIFORM_BUFFER, offset, size, data);
}

void UniformBuffer::Bind(uint32_t binding) const {
    glBindBufferBase(GL_UNIFORM_BUFFER, binding, m_RendererID);
}

} // namespace HuntEngine
