#include "GenerateCube.hpp"
#include <vector>
#include <algorithm>

std::shared_ptr<HuntEngine::Mesh> GenerateCube(
    const glm::vec3& size,
    uint32_t subdivisions,
    const glm::vec2& uvTiling,
    const glm::vec4& color)
{
    std::vector<HuntEngine::Vertex> vertices;
    std::vector<uint32_t> indices;

    subdivisions = std::max(1u, subdivisions);

    struct FaceDef {
        glm::vec3 normal;
        glm::vec3 tangent;
        glm::vec3 bitangent;
        glm::vec3 origin;
        float width;
        float height;
    };

    glm::vec3 half = size * 0.5f;

    FaceDef faces[6] = {
        // Front (+Z)
        { glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f),
          glm::vec3(-half.x, -half.y, half.z), size.x, size.y },
        // Back (-Z)
        { glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(-1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f),
          glm::vec3(half.x, -half.y, -half.z), size.x, size.y },
        // Right (+X)
        { glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(0.0f, 1.0f, 0.0f),
          glm::vec3(half.x, -half.y, half.z), size.z, size.y },
        // Left (-X)
        { glm::vec3(-1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(0.0f, 1.0f, 0.0f),
          glm::vec3(-half.x, -half.y, -half.z), size.z, size.y },
        // Top (+Y)
        { glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, -1.0f),
          glm::vec3(-half.x, half.y, half.z), size.x, size.z },
        // Bottom (-Y)
        { glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f),
          glm::vec3(-half.x, -half.y, -half.z), size.x, size.z }
    };

    for (int f = 0; f < 6; ++f) {
        const auto& face = faces[f];
        uint32_t baseIdx = static_cast<uint32_t>(vertices.size());

        for (uint32_t y = 0; y <= subdivisions; ++y) {
            float v = static_cast<float>(y) / static_cast<float>(subdivisions);
            for (uint32_t x = 0; x <= subdivisions; ++x) {
                float u = static_cast<float>(x) / static_cast<float>(subdivisions);

                glm::vec3 pos = face.origin + (u * face.width) * face.tangent + (v * face.height) * face.bitangent;
                glm::vec2 uv = glm::vec2(u * uvTiling.x, v * uvTiling.y);

                vertices.push_back({ pos, face.normal, uv, color, face.tangent });
            }
        }

        uint32_t stride = subdivisions + 1;
        for (uint32_t y = 0; y < subdivisions; ++y) {
            for (uint32_t x = 0; x < subdivisions; ++x) {
                uint32_t i0 = baseIdx + y * stride + x;
                uint32_t i1 = i0 + 1;
                uint32_t i2 = baseIdx + (y + 1) * stride + x;
                uint32_t i3 = i2 + 1;

                indices.push_back(i0);
                indices.push_back(i1);
                indices.push_back(i2);

                indices.push_back(i1);
                indices.push_back(i3);
                indices.push_back(i2);
            }
        }
    }

    return std::make_shared<HuntEngine::Mesh>(vertices, indices);
}

std::shared_ptr<HuntEngine::Mesh> GenerateCube(const glm::vec4& color)
{
    return GenerateCube(glm::vec3(1.0f), 1, glm::vec2(1.0f), color);
}