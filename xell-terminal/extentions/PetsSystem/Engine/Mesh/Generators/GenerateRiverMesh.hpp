#pragma once
#include "Mesh/Mesh.hpp"
#include "Object/WaterComponents.hpp"
#include <memory>
#include <vector>

namespace HuntEngine {
    // Generate a ribbon mesh along a river spline.
    // The UV layout: y = flow along spline, x = -0.5 to 0.5 across width.
    // Color.g = flowSpeed, Color.b = depth.
    std::shared_ptr<Mesh> GenerateRiverMesh(const RiverSplineComponent& spline, float tessellationFactor = 1.0f);

    // Generate a flow map for a river. Returns a GL_TEXTURE_2D ID in RG16F format.
    uint32_t GenerateRiverFlowMap(const RiverSplineComponent& spline, int width = 512, int height = 512, glm::vec3 boundsMin = glm::vec3(0), glm::vec3 boundsMax = glm::vec3(0));
}
