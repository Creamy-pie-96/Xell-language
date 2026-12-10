#pragma once
#include <cstdint>
#include <memory>
#include <vector>

namespace HuntEngine {

class ShaderStorageBuffer {
public:
    ShaderStorageBuffer(uint32_t size, uint32_t binding);
    ~ShaderStorageBuffer();

    // Prevent copying
    ShaderStorageBuffer(const ShaderStorageBuffer&) = delete;
    ShaderStorageBuffer& operator=(const ShaderStorageBuffer&) = delete;

    void Bind() const;
    void BindRangeAbsolute(uint32_t absoluteOffset, uint32_t size) const;
    void BindRangeRelative(uint32_t relativeOffset, uint32_t size) const;
    void Unbind() const;

    void SetData(const void* data, uint32_t size, uint32_t offset = 0);
    uint32_t SetDataDynamic(const void* data, uint32_t size);
    
    void NextFrame(); // Call once per frame boundary

    uint32_t GetRendererID() const { return m_RendererID; }
    uint32_t GetCapacity() const { return m_Capacity; }

    static std::shared_ptr<ShaderStorageBuffer> Create(uint32_t size, uint32_t binding);

private:
    void AllocateBuffer(uint32_t capacity);
    void RetireCurrentBuffer();
    void CleanupRetiredBuffers();

    uint32_t m_RendererID = 0;
    uint32_t m_Capacity = 0; // Per-frame capacity
    uint32_t m_Binding = 0;
    int m_Alignment = 256;

    // Persistent Mapping and Ring Buffer
    void* m_MappedData = nullptr;
    uint32_t m_CurrentFrame = 0;
    static constexpr uint32_t MAX_FRAMES_IN_FLIGHT = 3;
    void* m_Fences[MAX_FRAMES_IN_FLIGHT] = {nullptr, nullptr, nullptr};
    uint32_t m_CurrentFrameOffset = 0;
    
    // Shrinking Logic
    uint32_t m_HighWatermark = 0;
    uint32_t m_FramesSinceResize = 0;

    struct RetiredBuffer {
        uint32_t ID;
        void* Fence;
    };
    std::vector<RetiredBuffer> m_RetiredBuffers;
};

} // namespace HuntEngine
