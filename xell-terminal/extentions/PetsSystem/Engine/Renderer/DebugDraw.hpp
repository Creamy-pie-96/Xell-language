#pragma once

#include <cstddef>
#include <vector>
#include <glm/glm.hpp>

namespace HuntEngine {

/**
 * @brief Vertex layout for immediate-mode debug line rendering.
 */
struct DebugVertex
{
    glm::vec3 Position;
    glm::vec4 Color;
};

/**
 * @brief Lightweight immediate-mode GL_LINES batch renderer.
 *
 * CPU-side line accumulation (DrawLine, DrawBox, Clear, GetLineCount, GetVertices)
 * is safe to call without an OpenGL context or prior Init() for headless testing.
 */
class DebugDraw
{
public:
    static void Init();
    static void Shutdown();
    static bool IsInitialized();

    static void DrawLine(const glm::vec3& from, const glm::vec3& to, const glm::vec4& color);
    static void DrawBox(
        const glm::vec3& min,
        const glm::vec3& max,
        const glm::vec4& color,
        const glm::mat4& transform = glm::mat4(1.0f));

    static void Flush(const glm::mat4& viewProj, bool depthTest = true);
    static void Clear();

    static size_t GetLineCount();
    static const std::vector<DebugVertex>& GetVertices();
};

} // namespace HuntEngine
