#pragma once

#include "VertexArray.hpp"
#include <glm/glm.hpp>
#include <memory>

namespace HuntEngine {

class RenderCommand
{
public:
    static void Init();
    static void SetViewport(uint32_t x, uint32_t y, uint32_t width, uint32_t height);
    static void SetClearColor(const glm::vec4& color);
    static void Clear();
    
    static void Draw(const std::shared_ptr<VertexArray>& vertexArray, uint32_t vertexCount);
    static void DrawIndexed(const std::shared_ptr<VertexArray>& vertexArray, uint32_t indexCount = 0);
    static void DrawIndexedInstanced(const std::shared_ptr<VertexArray>& vertexArray, uint32_t instanceCount, uint32_t indexCount = 0);
};

} // namespace HuntEngine
