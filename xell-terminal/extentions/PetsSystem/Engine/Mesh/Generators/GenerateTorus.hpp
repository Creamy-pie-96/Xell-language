#pragma once
#include "Mesh/Mesh.hpp"
#include <memory>
#include <glm/glm.hpp>

std::shared_ptr<HuntEngine::Mesh> GenerateTorus(
    float mainRadius = 1.0f,
    float tubeRadius = 0.3f,
    uint32_t mainSegments = 32,
    uint32_t tubeSegments = 16,
    const glm::vec2& uvTiling = glm::vec2(1.0f),
    const glm::vec4& color = glm::vec4(1.0f)
);
