#pragma once
#include "Mesh/Mesh.hpp"
#include <memory>
#include <glm/glm.hpp>

std::shared_ptr<HuntEngine::Mesh> GenerateCylinder(
    float radius = 0.5f,
    float height = 1.0f,
    uint32_t sectors = 32,
    uint32_t rings = 1,
    bool capped = true,
    const glm::vec2& uvTiling = glm::vec2(1.0f),
    const glm::vec4& color = glm::vec4(1.0f)
);
