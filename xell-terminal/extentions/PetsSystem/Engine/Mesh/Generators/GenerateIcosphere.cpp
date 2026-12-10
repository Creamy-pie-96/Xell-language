#include "GenerateIcosphere.hpp"
#include <cmath>
#include <vector>
#include <unordered_map>
#include <algorithm>

namespace {

uint64_t GetEdgeKey(uint32_t a, uint32_t b) {
    uint32_t mn = std::min(a, b);
    uint32_t mx = std::max(a, b);
    return (static_cast<uint64_t>(mn) << 32) | static_cast<uint64_t>(mx);
}

uint32_t GetOrCreateMidpoint(
    uint32_t a, uint32_t b,
    std::vector<glm::vec3>& positions,
    std::unordered_map<uint64_t, uint32_t>& edgeCache)
{
    uint64_t key = GetEdgeKey(a, b);
    auto it = edgeCache.find(key);
    if (it != edgeCache.end()) {
        return it->second;
    }

    glm::vec3 mid = glm::normalize((positions[a] + positions[b]) * 0.5f);
    uint32_t newIdx = static_cast<uint32_t>(positions.size());
    positions.push_back(mid);
    edgeCache[key] = newIdx;
    return newIdx;
}

} // namespace

std::shared_ptr<HuntEngine::Mesh> GenerateIcosphere(
    float radius,
    uint32_t subdivisions,
    const glm::vec2& uvTiling,
    const glm::vec4& color)
{
    const float PI = 3.14159265358979323846f;
    const float t = (1.0f + std::sqrt(5.0f)) * 0.5f;

    std::vector<glm::vec3> positions = {
        glm::normalize(glm::vec3(-1.0f,  t,  0.0f)),
        glm::normalize(glm::vec3( 1.0f,  t,  0.0f)),
        glm::normalize(glm::vec3(-1.0f, -t,  0.0f)),
        glm::normalize(glm::vec3( 1.0f, -t,  0.0f)),

        glm::normalize(glm::vec3( 0.0f, -1.0f,  t)),
        glm::normalize(glm::vec3( 0.0f,  1.0f,  t)),
        glm::normalize(glm::vec3( 0.0f, -1.0f, -t)),
        glm::normalize(glm::vec3( 0.0f,  1.0f, -t)),

        glm::normalize(glm::vec3(  t,  0.0f, -1.0f)),
        glm::normalize(glm::vec3(  t,  0.0f,  1.0f)),
        glm::normalize(glm::vec3( -t,  0.0f, -1.0f)),
        glm::normalize(glm::vec3( -t,  0.0f,  1.0f))
    };

    std::vector<uint32_t> currentIndices = {
        0, 11, 5,   0, 5, 1,    0, 1, 7,    0, 7, 10,   0, 10, 11,
        1, 5, 9,    5, 11, 4,   11, 10, 2,  10, 7, 6,   7, 1, 8,
        3, 9, 4,    3, 4, 2,    3, 2, 6,    3, 6, 8,    3, 8, 9,
        4, 9, 5,    2, 4, 11,   6, 2, 10,   8, 6, 7,    9, 8, 1
    };

    std::unordered_map<uint64_t, uint32_t> edgeCache;

    for (uint32_t sub = 0; sub < subdivisions; ++sub) {
        edgeCache.clear();
        std::vector<uint32_t> newIndices;
        newIndices.reserve(currentIndices.size() * 4);

        for (size_t i = 0; i < currentIndices.size(); i += 3) {
            uint32_t v0 = currentIndices[i];
            uint32_t v1 = currentIndices[i + 1];
            uint32_t v2 = currentIndices[i + 2];

            uint32_t a = GetOrCreateMidpoint(v0, v1, positions, edgeCache);
            uint32_t b = GetOrCreateMidpoint(v1, v2, positions, edgeCache);
            uint32_t c = GetOrCreateMidpoint(v2, v0, positions, edgeCache);

            newIndices.push_back(v0); newIndices.push_back(a); newIndices.push_back(c);
            newIndices.push_back(v1); newIndices.push_back(b); newIndices.push_back(a);
            newIndices.push_back(v2); newIndices.push_back(c); newIndices.push_back(b);
            newIndices.push_back(a);  newIndices.push_back(b); newIndices.push_back(c);
        }

        currentIndices = std::move(newIndices);
    }

    std::vector<HuntEngine::Vertex> vertices;
    vertices.reserve(positions.size());

    for (const auto& p : positions) {
        glm::vec3 normal = p;
        glm::vec3 pos = normal * radius;

        float u = 0.5f + std::atan2(p.z, p.x) / (2.0f * PI);
        float v = 0.5f - std::asin(std::clamp(p.y, -1.0f, 1.0f)) / PI;
        glm::vec2 uv(u * uvTiling.x, v * uvTiling.y);

        float theta = std::atan2(p.z, p.x);
        glm::vec3 tangent(-std::sin(theta), 0.0f, std::cos(theta));

        vertices.push_back({ pos, normal, uv, color, tangent });
    }

    return std::make_shared<HuntEngine::Mesh>(vertices, currentIndices);
}
