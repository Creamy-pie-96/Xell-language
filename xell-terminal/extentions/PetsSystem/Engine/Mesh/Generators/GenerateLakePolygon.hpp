#pragma once
#include "Mesh/Mesh.hpp"
#include <memory>
#include <vector>
#include <glm/glm.hpp>

namespace HuntEngine {
    // Generate a flat polygonal mesh with Y=0. Vertices are arranged in the XZ plane.
    std::shared_ptr<Mesh> GenerateLakePolygonMesh(const std::vector<glm::vec2>& verticesXZ, float uvTiling = 0.1f);
}
