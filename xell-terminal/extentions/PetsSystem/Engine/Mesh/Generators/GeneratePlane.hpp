#pragma once
#include "Mesh/Mesh.hpp"
#include <memory>
#include <glm/glm.hpp>

std::shared_ptr<HuntEngine::Mesh> GeneratePlane(
    float width = 10.0f,
    float depth = 10.0f,
    uint32_t subdivisionsX = 10,
    uint32_t subdivisionsZ = 10,
    const glm::vec2& uvTiling = glm::vec2(1.0f),
    const glm::vec4& color = glm::vec4(1.0f),
    bool continuousUV = true
);

std::shared_ptr<HuntEngine::Mesh> GenerateCheckerboard(float size, int divisions);