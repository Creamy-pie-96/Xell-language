#include "GenerateGizmo.hpp"
#include <cmath>
#include <vector>

namespace {

void AppendTube(
    std::vector<HuntEngine::Vertex>& vertices,
    std::vector<uint32_t>& indices,
    const glm::vec3& start,
    const glm::vec3& end,
    float radius,
    uint32_t sectors,
    const glm::vec4& color)
{
    glm::vec3 dir = end - start;
    float len = glm::length(dir);
    if (len < 0.0001f) return;
    glm::vec3 forward = dir / len;

    glm::vec3 up = (std::abs(forward.y) < 0.99f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
    glm::vec3 right = glm::normalize(glm::cross(forward, up));
    up = glm::cross(right, forward);

    uint32_t baseIdx = static_cast<uint32_t>(vertices.size());
    const float PI = 3.14159265358979323846f;

    for (uint32_t ring = 0; ring <= 1; ++ring) {
        glm::vec3 center = (ring == 0) ? start : end;
        for (uint32_t s = 0; s <= sectors; ++s) {
            float theta = (static_cast<float>(s) / static_cast<float>(sectors)) * 2.0f * PI;
            glm::vec3 radial = right * std::cos(theta) + up * std::sin(theta);
            glm::vec3 pos = center + radial * radius;
            glm::vec3 tangent = -right * std::sin(theta) + up * std::cos(theta);

            vertices.push_back({
                pos,
                radial,
                glm::vec2(static_cast<float>(s) / sectors, static_cast<float>(ring)),
                color,
                tangent
            });
        }
    }

    uint32_t stride = sectors + 1;
    for (uint32_t s = 0; s < sectors; ++s) {
        uint32_t i0 = baseIdx + s;
        uint32_t i1 = i0 + 1;
        uint32_t i2 = baseIdx + stride + s;
        uint32_t i3 = i2 + 1;

        indices.push_back(i0);
        indices.push_back(i1);
        indices.push_back(i2);

        indices.push_back(i1);
        indices.push_back(i3);
        indices.push_back(i2);
    }
}

void AppendCone(
    std::vector<HuntEngine::Vertex>& vertices,
    std::vector<uint32_t>& indices,
    const glm::vec3& base,
    const glm::vec3& tip,
    float radius,
    uint32_t sectors,
    const glm::vec4& color)
{
    glm::vec3 dir = tip - base;
    float len = glm::length(dir);
    if (len < 0.0001f) return;
    glm::vec3 forward = dir / len;

    glm::vec3 up = (std::abs(forward.y) < 0.99f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
    glm::vec3 right = glm::normalize(glm::cross(forward, up));
    up = glm::cross(right, forward);

    uint32_t baseIdx = static_cast<uint32_t>(vertices.size());
    const float PI = 3.14159265358979323846f;

    for (uint32_t s = 0; s <= sectors; ++s) {
        float theta = (static_cast<float>(s) / static_cast<float>(sectors)) * 2.0f * PI;
        glm::vec3 radial = right * std::cos(theta) + up * std::sin(theta);
        glm::vec3 pos = base + radial * radius;
        glm::vec3 tangent = -right * std::sin(theta) + up * std::cos(theta);
        glm::vec3 normal = glm::normalize(radial + forward * (radius / len));

        // Tip vertex
        vertices.push_back({ tip, normal, glm::vec2(static_cast<float>(s) / sectors, 1.0f), color, tangent });
        // Base rim vertex
        vertices.push_back({ pos, normal, glm::vec2(static_cast<float>(s) / sectors, 0.0f), color, tangent });
    }

    for (uint32_t s = 0; s < sectors; ++s) {
        uint32_t tipIdx = baseIdx + s * 2;
        uint32_t rimIdx = tipIdx + 1;
        uint32_t nextRim = tipIdx + 3;

        indices.push_back(tipIdx);
        indices.push_back(rimIdx);
        indices.push_back(nextRim);
    }
}

} // namespace

std::shared_ptr<HuntEngine::Mesh> GenerateLine(
    const glm::vec3& start,
    const glm::vec3& end,
    const glm::vec4& color)
{
    std::vector<HuntEngine::Vertex> vertices;
    std::vector<uint32_t> indices;

    AppendTube(vertices, indices, start, end, 0.015f, 8, color);

    return std::make_shared<HuntEngine::Mesh>(vertices, indices);
}

std::shared_ptr<HuntEngine::Mesh> GenerateArrow(
    const glm::vec3& from,
    const glm::vec3& to,
    float shaftRadius,
    float headRadius,
    float headLength,
    const glm::vec4& color)
{
    std::vector<HuntEngine::Vertex> vertices;
    std::vector<uint32_t> indices;

    glm::vec3 dir = to - from;
    float len = glm::length(dir);
    if (len > headLength) {
        glm::vec3 headBase = to - glm::normalize(dir) * headLength;
        AppendTube(vertices, indices, from, headBase, shaftRadius, 16, color);
        AppendCone(vertices, indices, headBase, to, headRadius, 16, color);
    } else {
        AppendCone(vertices, indices, from, to, headRadius, 16, color);
    }

    return std::make_shared<HuntEngine::Mesh>(vertices, indices);
}

std::shared_ptr<HuntEngine::Mesh> GenerateAxisGizmo(float length)
{
    std::vector<HuntEngine::Vertex> vertices;
    std::vector<uint32_t> indices;

    float shaftR = length * 0.02f;
    float headR = length * 0.06f;
    float headL = length * 0.2f;

    glm::vec4 red(1.0f, 0.15f, 0.15f, 1.0f);
    glm::vec4 green(0.15f, 1.0f, 0.15f, 1.0f);
    glm::vec4 blue(0.15f, 0.35f, 1.0f, 1.0f);

    glm::vec3 origin(0.0f);
    glm::vec3 targetX = glm::vec3(length, 0.0f, 0.0f);
    glm::vec3 targetY = glm::vec3(0.0f, length, 0.0f);
    glm::vec3 targetZ = glm::vec3(0.0f, 0.0f, length);

    // X Axis
    AppendTube(vertices, indices, origin, targetX - glm::vec3(headL, 0.0f, 0.0f), shaftR, 12, red);
    AppendCone(vertices, indices, targetX - glm::vec3(headL, 0.0f, 0.0f), targetX, headR, 12, red);

    // Y Axis
    AppendTube(vertices, indices, origin, targetY - glm::vec3(0.0f, headL, 0.0f), shaftR, 12, green);
    AppendCone(vertices, indices, targetY - glm::vec3(0.0f, headL, 0.0f), targetY, headR, 12, green);

    // Z Axis
    AppendTube(vertices, indices, origin, targetZ - glm::vec3(0.0f, 0.0f, headL), shaftR, 12, blue);
    AppendCone(vertices, indices, targetZ - glm::vec3(0.0f, 0.0f, headL), targetZ, headR, 12, blue);

    return std::make_shared<HuntEngine::Mesh>(vertices, indices);
}
