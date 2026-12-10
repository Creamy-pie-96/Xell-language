#include "GenerateCone.hpp"
#include <cmath>
#include <algorithm>
#include <vector>

std::shared_ptr<HuntEngine::Mesh> GenerateCone(
    float radius,
    float height,
    uint32_t sectors,
    bool capped,
    const glm::vec2& uvTiling,
    const glm::vec4& color)
{
    std::vector<HuntEngine::Vertex> vertices;
    std::vector<uint32_t> indices;

    sectors = std::max(3u, sectors);
    const float PI = 3.14159265358979323846f;
    float halfHeight = height * 0.5f;

    // Conical side: apex and base rim
    // Slanted normal: normal has component along radius and +Y (since cone slopes outward towards base)
    // Slope length = sqrt(radius^2 + height^2)
    float slopeLen = std::sqrt(radius * radius + height * height);
    float normalY = radius / slopeLen;
    float normalXZScale = height / slopeLen;

    // Apex vertex (we create one per sector or share, creating per sector allows distinct UVs)
    for (uint32_t x = 0; x <= sectors; ++x) {
        float u = static_cast<float>(x) / static_cast<float>(sectors);
        float theta = u * 2.0f * PI;
        float cosT = std::cos(theta);
        float sinT = std::sin(theta);

        glm::vec3 normal = glm::normalize(glm::vec3(cosT * normalXZScale, normalY, sinT * normalXZScale));
        glm::vec3 tangent(-sinT, 0.0f, cosT);

        // Apex
        vertices.push_back({
            glm::vec3(0.0f, halfHeight, 0.0f),
            normal,
            glm::vec2(u * uvTiling.x, 1.0f * uvTiling.y),
            color,
            tangent
        });

        // Base rim
        vertices.push_back({
            glm::vec3(cosT * radius, -halfHeight, sinT * radius),
            normal,
            glm::vec2(u * uvTiling.x, 0.0f),
            color,
            tangent
        });
    }

    // Side triangles
    for (uint32_t x = 0; x < sectors; ++x) {
        uint32_t apexIdx = x * 2;
        uint32_t rimIdx = x * 2 + 1;
        uint32_t nextApex = (x + 1) * 2;
        uint32_t nextRim = (x + 1) * 2 + 1;

        indices.push_back(apexIdx);
        indices.push_back(nextRim);
        indices.push_back(rimIdx);
    }

    if (capped) {
        // Bottom Base Cap (-Y)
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
