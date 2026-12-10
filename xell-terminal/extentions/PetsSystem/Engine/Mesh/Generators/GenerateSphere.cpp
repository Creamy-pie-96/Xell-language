#include "GenerateSphere.hpp"
#include <cmath>
#include <algorithm>
#include <vector>

std::shared_ptr<HuntEngine::Mesh> GenerateSphere(
    float radius,
    uint32_t sectors,
    uint32_t rings,
    const glm::vec2& uvTiling,
    const glm::vec4& color)
{
    std::vector<HuntEngine::Vertex> vertices;
    std::vector<uint32_t> indices;

    sectors = std::max(3u, sectors);
    rings = std::max(2u, rings);

    const float PI = 3.14159265358979323846f;

    for (uint32_t y = 0; y <= rings; ++y) {
        float v = static_cast<float>(y) / static_cast<float>(rings);
        float phi = v * PI; // [0, PI]
        float sinPhi = std::sin(phi);
        float cosPhi = std::cos(phi);

        for (uint32_t x = 0; x <= sectors; ++x) {
            float u = static_cast<float>(x) / static_cast<float>(sectors);
            float theta = u * 2.0f * PI; // [0, 2*PI]
            float sinTheta = std::sin(theta);
            float cosTheta = std::cos(theta);

            float xPos = cosTheta * sinPhi;
            float yPos = cosPhi;
            float zPos = sinTheta * sinPhi;

            glm::vec3 normal(xPos, yPos, zPos);
            glm::vec3 pos = normal * radius;
            glm::vec2 texCoord(u * uvTiling.x, v * uvTiling.y);
            glm::vec3 tangent(-sinTheta, 0.0f, cosTheta);

            vertices.push_back({ pos, normal, texCoord, color, tangent });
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
            indices.push_back(i1);
            indices.push_back(i2);

            indices.push_back(i1);
            indices.push_back(i3);
            indices.push_back(i2);
        }
    }

    return std::make_shared<HuntEngine::Mesh>(vertices, indices);
}

std::shared_ptr<HuntEngine::Mesh> GenerateSphere(float radius, int segments, const glm::vec4& color)
{
    uint32_t s = static_cast<uint32_t>(std::max(3, segments));
    return GenerateSphere(radius, s, s, glm::vec2(1.0f), color);
}