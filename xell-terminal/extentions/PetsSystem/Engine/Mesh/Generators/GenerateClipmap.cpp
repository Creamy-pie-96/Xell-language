#include "GenerateClipmap.hpp"
#include <cmath>

static void AddGrid(
    std::vector<HuntEngine::Vertex>& vertices,
    std::vector<uint32_t>& indices,
    int resolution,
    bool hasHole,
    int level,
    float scale)
{
    int startIdx = vertices.size();
    int vertsPerRow = resolution + 1;
    
    int holeStart = hasHole ? (resolution / 4) : -1;
    int holeEnd = hasHole ? (3 * resolution / 4) : -1;

    for (int z = 0; z <= resolution; ++z) {
        for (int x = 0; x <= resolution; ++x) {
            HuntEngine::Vertex v{};
            float px = (x - resolution / 2.0f) * scale;
            float pz = (z - resolution / 2.0f) * scale;
            
            v.Position = glm::vec3(px, 0.0f, pz);
            v.Normal = glm::vec3(0.0f, 1.0f, 0.0f);
            v.Color = glm::vec4((float)level, 0.0f, 0.0f, 1.0f);
            
            vertices.push_back(v);
        }
    }

    for (int z = 0; z < resolution; ++z) {
        for (int x = 0; x < resolution; ++x) {
            bool inHole = hasHole && (x >= holeStart && x < holeEnd && z >= holeStart && z < holeEnd);
            if (inHole) continue;

            uint32_t topLeft = startIdx + z * vertsPerRow + x;
            uint32_t topRight = topLeft + 1;
            uint32_t bottomLeft = startIdx + (z + 1) * vertsPerRow + x;
            uint32_t bottomRight = bottomLeft + 1;

            indices.push_back(topLeft);
            indices.push_back(bottomLeft);
            indices.push_back(topRight);

            indices.push_back(topRight);
            indices.push_back(bottomLeft);
            indices.push_back(bottomRight);
        }
    }
}

std::shared_ptr<HuntEngine::Mesh> GenerateClipmap(int levels, int resolution, float baseGridSize) {
    std::vector<HuntEngine::Vertex> vertices;
    std::vector<uint32_t> indices;

    for (int i = 0; i < levels; ++i) {
        float scale = baseGridSize * std::pow(2.0f, i);
        AddGrid(vertices, indices, resolution, i > 0, i, scale);
    }

    auto mesh = std::make_shared<HuntEngine::Mesh>(vertices, indices);
    return mesh;
}
