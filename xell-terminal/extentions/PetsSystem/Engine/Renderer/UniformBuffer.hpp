#pragma once
#include <cstdint>

namespace HuntEngine {

class UniformBuffer {
public:
    UniformBuffer(uint32_t size, uint32_t binding);
    ~UniformBuffer();

    // Prevent copying
    UniformBuffer(const UniformBuffer&) = delete;
    UniformBuffer& operator=(const UniformBuffer&) = delete;

    void SetData(const void* data, uint32_t size, uint32_t offset = 0);
    void Bind(uint32_t binding) const;

private:
    uint32_t m_RendererID = 0;
};

} // namespace HuntEngine
