#include "GenerateLakePolygon.hpp"
#include <algorithm>
#include <iostream>

namespace HuntEngine {

static bool PointInTriangle(const glm::vec2& p, const glm::vec2& a, const glm::vec2& b, const glm::vec2& c) {
    auto sign = [](const glm::vec2& p1, const glm::vec2& p2, const glm::vec2& p3) {
        return (p1.x - p3.x) * (p2.y - p3.y) - (p2.x - p3.x) * (p1.y - p3.y);
    };
    bool b1 = sign(p, a, b) < 0.0f;
    bool b2 = sign(p, b, c) < 0.0f;
    bool b3 = sign(p, c, a) < 0.0f;
    return ((b1 == b2) && (b2 == b3));
}

static bool IsEar(const std::vector<glm::vec2>& poly, const std::vector<int>& remaining, int i_idx, int prev_idx, int next_idx) {
    const glm::vec2& a = poly[prev_idx];
    const glm::vec2& b = poly[i_idx];
    const glm::vec2& c = poly[next_idx];

    // Must be convex (cross product Z > 0 for CCW)
    if ((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x) <= 0.0001f) {
        return false; // Concave or collinear
    }

    // No other remaining vertex can be inside this triangle
    for (int k_idx : remaining) {
        if (k_idx == i_idx || k_idx == prev_idx || k_idx == next_idx) continue;
        if (PointInTriangle(poly[k_idx], a, b, c)) {
            return false;
        }
    }
    return true;
}

std::shared_ptr<Mesh> GenerateLakePolygonMesh(const std::vector<glm::vec2>& verticesXZ, float uvTiling) {
    if (verticesXZ.size() < 3) return nullptr;

    std::vector<glm::vec2> poly = verticesXZ;

    // 1. Calculate Signed Area to check winding
    float area = 0.0f;
    for (size_t i = 0; i < poly.size(); i++) {
        size_t j = (i + 1) % poly.size();
        area += (poly[i].x * poly[j].y) - (poly[j].x * poly[i].y);
    }
    area *= 0.5f;

    // Reverse to ensure Counter-Clockwise (CCW) winding (area > 0)
    if (area < 0.0f) {
        std::reverse(poly.begin(), poly.end());
    }

    std::vector<Vertex> meshVertices;
    std::vector<uint32_t> meshIndices;
    
    glm::vec3 minBounds( 1e10f);
    glm::vec3 maxBounds(-1e10f);

    for (const auto& v : poly) {
        Vertex vert;
        vert.Position = glm::vec3(v.x, 0.0f, v.y);
        vert.Normal = glm::vec3(0.0f, 1.0f, 0.0f);
        vert.Tangent = glm::vec3(1.0f, 0.0f, 0.0f);
        vert.TexCoord = v * uvTiling;
        vert.Color = glm::vec4(1.0f);
        meshVertices.push_back(vert);

        minBounds = glm::min(minBounds, vert.Position);
        maxBounds = glm::max(maxBounds, vert.Position);
    }

    // Apply vertical AABB padding (min 1.5 * amplitude, e.g. 10.0f)
    minBounds.y -= 10.0f;
    maxBounds.y += 10.0f;

    // Ear clipping indices
    std::vector<int> remainingIndices;
    for (int i = 0; i < poly.size(); ++i) {
        remainingIndices.push_back(i);
    }

    int maxIterations = poly.size() * poly.size();
    int iterations = 0;

    bool earFound = false;
    while (remainingIndices.size() >= 3 && iterations < maxIterations) {
        earFound = false;
        for (size_t i = 0; i < remainingIndices.size(); ++i) {
            size_t prev = (i + remainingIndices.size() - 1) % remainingIndices.size();
            size_t next = (i + 1) % remainingIndices.size();

            int currIdx = remainingIndices[i];
            int prevIdx = remainingIndices[prev];
            int nextIdx = remainingIndices[next];

            if (IsEar(poly, remainingIndices, currIdx, prevIdx, nextIdx)) {
                meshIndices.push_back(prevIdx);
                meshIndices.push_back(currIdx);
                meshIndices.push_back(nextIdx);

                remainingIndices.erase(remainingIndices.begin() + i);
                earFound = true;
                break;
            }
        }
        
        if (!earFound) {
            std::cerr << "[GenerateLakePolygon] WARNING: Failed to find ear. Polygon might be self-intersecting or degenerate.\n";
            break;
        }
        iterations++;
    }

    // fallback for the last triangle if left
    if (remainingIndices.size() == 3 && !earFound) {
         meshIndices.push_back(remainingIndices[0]);
         meshIndices.push_back(remainingIndices[1]);
         meshIndices.push_back(remainingIndices[2]);
    }

    auto mesh = std::make_shared<Mesh>(meshVertices, meshIndices);
    mesh->SetBounds(minBounds, maxBounds);
    return mesh;
}

}
