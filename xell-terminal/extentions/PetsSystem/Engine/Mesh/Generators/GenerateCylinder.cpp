#include "GenerateCylinder.hpp"
#include <cmath>
#include <algorithm>
#include <vector>

std::shared_ptr<HuntEngine::Mesh> GenerateCylinder(
    float radius,
    float height,
    uint32_t sectors,
    uint32_t rings,
    bool capped,
    const glm::vec2& uvTiling,
    const glm::vec4& color)
{
    std::vector<HuntEngine::Vertex> vertices;
    std::vector<uint32_t> indices;

    sectors = std::max(3u, sectors);
    rings = std::max(1u, rings);

    const float PI = 3.14159265358979323846f;
    float halfHeight = height * 0.5f;

    // Side surface
    for (uint32_t y = 0; y <= rings; ++y) {
        float v = static_cast<float>(y) / static_cast<float>(rings);
        float posY = -halfHeight + v * height;

        for (uint32_t x = 0; x <= sectors; ++x) {
            float u = static_cast<float>(x) / static_cast<float>(sectors);
            float theta = u * 2.0f * PI;
            float cosT = std::cos(theta);
            float sinT = std::sin(theta);

            glm::vec3 normal(cosT, 0.0f, sinT);
            glm::vec3 pos(cosT * radius, posY, sinT * radius);
            glm::vec2 uv(u * uvTiling.x, v * uvTiling.y);
            glm::vec3 tangent(-sinT, 0.0f, cosT);

            vertices.push_back({ pos, normal, uv, color, tangent });
        }
    }

    uint32_t stride = sectors + 1;
    for (uint32_t y = 0; y < rings; ++y) {
        for (uint32_t x = 0; x < sectors; ++x) {
            uint32_t i0 = y * stride + x;
            uint32_t i1 = i0 + 1;
            uint32_t i2 = (y + 1) * stride + x;
            uint32_t i3 = i2 + 1;

            indices.push_back(i0);
            indices.push_back(i2);
            indices.push_back(i1);

            indices.push_back(i1);
            indices.push_back(i2);
            indices.push_back(i3);
        }
    }

    if (capped) {
        // Top Cap (+Y)
        uint32_t topCenterIdx = static_cast<uint32_t>(vertices.size());
        glm::vec3 topNormal(0.0f, 1.0f, 0.0f);
        glm::vec3 topTangent(1.0f, 0.0f, 0.0f);
        vertices.push_back({ glm::vec3(0.0f, halfHeight, 0.0f), topNormal, glm::vec2(0.5f, 0.5f), color, topTangent });

        for (uint32_t x = 0; x <= sectors; ++x) {
            float u = static_cast<float>(x) / static_cast<float>(sectors);
            float theta = u * 2.0f * PI;
            float cosT = std::cos(theta);
            float sinT = std::sin(theta);
            glm::vec3 pos(cosT * radius, halfHeight, sinT * radius);
            glm::vec2 uv(0.5f + 0.5f * cosT, 0.5f + 0.5f * sinT);
            vertices.push_back({ pos, topNormal, uv * uvTiling, color, topTangent });
        }

        for (uint32_t x = 0; x < sectors; ++x) {
            indices.push_back(topCenterIdx);
            indices.push_back(topCenterIdx + 2 + x);
            indices.push_back(topCenterIdx + 1 + x);
        }

        // Bottom Cap (-Y)
        uint32_t botCenterIdx = static_cast<uint32_t>(vertices.size());
        glm::vec3 botNormal(0.0f, -1.0f, 0.0f);
        glm::vec3 botTangent(-1.0f, 0.0f, 0.0f);
        vertices.push_back({ glm::vec3(0.0f, -halfHeight, 0.0f), botNormal, glm::vec2(0.5f, 0.5f), color, botTangent });

        for (uint32_t x = 0; x <= sectors; ++x) {
            float u = static_cast<float>(x) / static_cast<float>(sectors);
            float theta = u * 2.0f * PI;
            float cosT = std::cos(theta);
            float sinT = std::sin(theta);
            glm::vec3 pos(cosT * radius, -halfHeight, sinT * radius);
            glm::vec2 uv(0.5f + 0.5f * cosT, 0.5f + 0.5f * sinT);
            vertices.push_back({ pos, botNormal, uv * uvTiling, color, botTangent });
        }

        for (uint32_t x = 0; x < sectors; ++x) {
            indices.push_back(botCenterIdx);
            indices.push_back(botCenterIdx + 1 + x);
            indices.push_back(botCenterIdx + 2 + x);
        }
    }

    return std::make_shared<HuntEngine::Mesh>(vertices, indices);
}
