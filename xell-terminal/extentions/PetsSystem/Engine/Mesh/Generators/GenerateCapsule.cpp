#include "GenerateCapsule.hpp"
#include <cmath>
#include <algorithm>
#include <vector>

std::shared_ptr<HuntEngine::Mesh> GenerateCapsule(
    float radius,
    float cylinderHeight,
    uint32_t sectors,
    uint32_t ringsPerCap,
    const glm::vec2& uvTiling,
    const glm::vec4& color)
{
    std::vector<HuntEngine::Vertex> vertices;
    std::vector<uint32_t> indices;

    sectors = std::max(3u, sectors);
    ringsPerCap = std::max(2u, ringsPerCap);

    const float PI = 3.14159265358979323846f;
    float halfCylinder = cylinderHeight * 0.5f;

    // Total latitude bands = ringsPerCap (top) + 1 (cylinder) + ringsPerCap (bottom)
    uint32_t totalRings = ringsPerCap * 2 + 1;

    for (uint32_t r = 0; r <= totalRings; ++r) {
        float phi;
        float offsetY;

        if (r <= ringsPerCap) {
            // Top hemisphere: phi from 0 to PI/2, offset at +halfCylinder
            float factor = static_cast<float>(r) / static_cast<float>(ringsPerCap);
            phi = factor * (PI * 0.5f);
            offsetY = halfCylinder;
        } else {
            // Bottom hemisphere: phi from PI/2 to PI, offset at -halfCylinder
            float factor = static_cast<float>(r - (ringsPerCap + 1)) / static_cast<float>(ringsPerCap);
            phi = (PI * 0.5f) + factor * (PI * 0.5f);
            offsetY = -halfCylinder;
        }

        float sinPhi = std::sin(phi);
        float cosPhi = std::cos(phi);

        float v = static_cast<float>(r) / static_cast<float>(totalRings);

        for (uint32_t x = 0; x <= sectors; ++x) {
            float u = static_cast<float>(x) / static_cast<float>(sectors);
            float theta = u * 2.0f * PI;
            float sinTheta = std::sin(theta);
            float cosTheta = std::cos(theta);

            glm::vec3 sphereNormal(cosTheta * sinPhi, cosPhi, sinTheta * sinPhi);
            glm::vec3 pos = sphereNormal * radius + glm::vec3(0.0f, offsetY, 0.0f);
            glm::vec2 uv(u * uvTiling.x, v * uvTiling.y);
            glm::vec3 tangent(-sinTheta, 0.0f, cosTheta);

            vertices.push_back({ pos, sphereNormal, uv, color, tangent });
        }
    }

    uint32_t stride = sectors + 1;
    for (uint32_t r = 0; r < totalRings; ++r) {
        for (uint32_t x = 0; x < sectors; ++x) {
            uint32_t i0 = r * stride + x;
            uint32_t i1 = i0 + 1;
            uint32_t i2 = (r + 1) * stride + x;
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
