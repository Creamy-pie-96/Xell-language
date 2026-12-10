#include "GenerateTorus.hpp"
#include <cmath>
#include <algorithm>
#include <vector>

std::shared_ptr<HuntEngine::Mesh> GenerateTorus(
    float mainRadius,
    float tubeRadius,
    uint32_t mainSegments,
    uint32_t tubeSegments,
    const glm::vec2& uvTiling,
    const glm::vec4& color)
{
    std::vector<HuntEngine::Vertex> vertices;
    std::vector<uint32_t> indices;

    mainSegments = std::max(3u, mainSegments);
    tubeSegments = std::max(3u, tubeSegments);

    const float PI = 3.14159265358979323846f;

    for (uint32_t i = 0; i <= mainSegments; ++i) {
        float u = static_cast<float>(i) / static_cast<float>(mainSegments);
        float theta = u * 2.0f * PI;
        float cosTheta = std::cos(theta);
        float sinTheta = std::sin(theta);

        for (uint32_t j = 0; j <= tubeSegments; ++j) {
            float v = static_cast<float>(j) / static_cast<float>(tubeSegments);
            float phi = v * 2.0f * PI;
            float cosPhi = std::cos(phi);
            float sinPhi = std::sin(phi);

            float x = (mainRadius + tubeRadius * cosPhi) * cosTheta;
            float y = tubeRadius * sinPhi;
            float z = (mainRadius + tubeRadius * cosPhi) * sinTheta;

            glm::vec3 pos(x, y, z);
            glm::vec3 normal(cosPhi * cosTheta, sinPhi, cosPhi * sinTheta);
            glm::vec2 uv(u * uvTiling.x, v * uvTiling.y);
            glm::vec3 tangent(-sinTheta, 0.0f, cosTheta);

            vertices.push_back({ pos, normal, uv, color, tangent });
        }
    }

    uint32_t stride = tubeSegments + 1;
    for (uint32_t i = 0; i < mainSegments; ++i) {
        for (uint32_t j = 0; j < tubeSegments; ++j) {
            uint32_t i0 = i * stride + j;
            uint32_t i1 = (i + 1) * stride + j;
            uint32_t i2 = (i + 1) * stride + (j + 1);
            uint32_t i3 = i * stride + (j + 1);

            indices.push_back(i0);
            indices.push_back(i2);
            indices.push_back(i1);

            indices.push_back(i0);
            indices.push_back(i3);
            indices.push_back(i2);
        }
    }

    return std::make_shared<HuntEngine::Mesh>(vertices, indices);
}
