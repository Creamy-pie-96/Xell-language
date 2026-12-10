#pragma once
#include "Mesh/Mesh.hpp"
#include <memory>
#include <glm/glm.hpp>

std::shared_ptr<HuntEngine::Mesh> GenerateIcosphere(
    float radius = 1.0f,
    uint32_t subdivisions = 2,
    const glm::vec2& uvTiling = glm::vec2(1.0f),
    const glm::vec4& color = glm::vec4(1.0f)
);
