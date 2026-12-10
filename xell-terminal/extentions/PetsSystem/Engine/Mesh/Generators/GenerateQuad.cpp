#include "GenerateQuad.hpp"
#include <vector>

std::shared_ptr<HuntEngine::Mesh> GenerateQuad(
    float width,
    float height,
    bool centered,
    const glm::vec2& uvTiling,
    const glm::vec4& color)
{
    std::vector<HuntEngine::Vertex> vertices;
    std::vector<uint32_t> indices;

    float minX = centered ? -width * 0.5f : 0.0f;
    float maxX = minX + width;
    float minY = centered ? -height * 0.5f : 0.0f;
    float maxY = minY + height;

    glm::vec3 normal(0.0f, 0.0f, 1.0f);
    glm::vec3 tangent(1.0f, 0.0f, 0.0f);

    vertices.push_back({ glm::vec3(minX, minY, 0.0f), normal, glm::vec2(0.0f, 0.0f) * uvTiling, color, tangent });
    vertices.push_back({ glm::vec3(maxX, minY, 0.0f), normal, glm::vec2(1.0f, 0.0f) * uvTiling, color, tangent });
    vertices.push_back({ glm::vec3(maxX, maxY, 0.0f), normal, glm::vec2(1.0f, 1.0f) * uvTiling, color, tangent });
    vertices.push_back({ glm::vec3(minX, maxY, 0.0f), normal, glm::vec2(0.0f, 1.0f) * uvTiling, color, tangent });

    indices = { 0, 1, 2, 0, 2, 3 };

    return std::make_shared<HuntEngine::Mesh>(vertices, indices);
}
