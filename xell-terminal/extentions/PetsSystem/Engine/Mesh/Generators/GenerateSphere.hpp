#pragma once
#include "Mesh/Mesh.hpp"
#include <memory>
#include <glm/glm.hpp>

std::shared_ptr<HuntEngine::Mesh> GenerateSphere(
    float radius = 1.0f,
    uint32_t sectors = 32,
    uint32_t rings = 16,
    const glm::vec2& uvTiling = glm::vec2(1.0f),
    const glm::vec4& color = glm::vec4(0.9f, 0.9f, 0.9f, 1.0f)
);

std::shared_ptr<HuntEngine::Mesh> GenerateSphere(
    float radius,
    int segments,
    const glm::vec4& color = glm::vec4(0.9f, 0.9f, 0.9f, 1.0f)
);