#include "GeneratePlane.hpp"
#include <vector>
#include <algorithm>

std::shared_ptr<HuntEngine::Mesh> GeneratePlane(
    float width,
    float depth,
    uint32_t subdivisionsX,
    uint32_t subdivisionsZ,
    const glm::vec2& uvTiling,
    const glm::vec4& color,
    bool continuousUV)
{
    std::vector<HuntEngine::Vertex> vertices;
    std::vector<uint32_t> indices;

    subdivisionsX = std::max(1u, subdivisionsX);
    subdivisionsZ = std::max(1u, subdivisionsZ);

    float halfWidth = width * 0.5f;
    float halfDepth = depth * 0.5f;
    float stepX = width / static_cast<float>(subdivisionsX);
    float stepZ = depth / static_cast<float>(subdivisionsZ);

    glm::vec3 normal(0.0f, 1.0f, 0.0f);
    glm::vec3 tangent(1.0f, 0.0f, 0.0f);

    // Shared vertices: (subdivisionsX + 1) * (subdivisionsZ + 1)
    vertices.reserve((subdivisionsX + 1) * (subdivisionsZ + 1));
    for (uint32_t z = 0; z <= subdivisionsZ; ++z) {
        float posZ = -halfDepth + static_cast<float>(z) * stepZ;
        float v = continuousUV 
            ? (static_cast<float>(z) / static_cast<float>(subdivisionsZ)) * uvTiling.y 
            : static_cast<float>(z) * uvTiling.y;

        for (uint32_t x = 0; x <= subdivisionsX; ++x) {
            float posX = -halfWidth + static_cast<float>(x) * stepX;
            float u = continuousUV 
                ? (static_cast<float>(x) / static_cast<float>(subdivisionsX)) * uvTiling.x 
                : static_cast<float>(x) * uvTiling.x;

            vertices.push_back({
                glm::vec3(posX, 0.0f, posZ),
                normal,
                glm::vec2(u, v),
                color,
                tangent
            });
        }
    }

    // Shared indices
    uint32_t stride = subdivisionsX + 1;
    indices.reserve(subdivisionsX * subdivisionsZ * 6);
    for (uint32_t z = 0; z < subdivisionsZ; ++z) {
        uint32_t row1 = z * stride;
        uint32_t row2 = (z + 1) * stride;
        for (uint32_t x = 0; x < subdivisionsX; ++x) {
            uint32_t i00 = row1 + x;
            uint32_t i01 = row2 + x;
            uint32_t i10 = row1 + x + 1;
            uint32_t i11 = row2 + x + 1;

            indices.push_back(i00);
            indices.push_back(i01);
            indices.push_back(i10);

            indices.push_back(i10);
            indices.push_back(i01);
            indices.push_back(i11);
        }
    }

    return std::make_shared<HuntEngine::Mesh>(vertices, indices);
}

std::shared_ptr<HuntEngine::Mesh> GenerateCheckerboard(float size, int divisions)
{
    uint32_t divs = static_cast<uint32_t>(std::max(1, divisions));
    return GeneratePlane(size, size, divs, divs, glm::vec2(1.0f), glm::vec4(1.0f), true);
}